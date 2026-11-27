#!/usr/bin/env python3
"""Prepare a local Linux installation from a Freelancer ISO or mounted disc."""

import argparse
import ctypes as c
import ctypes.util
import hashlib
import os
from pathlib import Path, PurePosixPath
import shutil
import signal
import sys
import stat
import subprocess
import tempfile
from urllib.request import urlopen

from generate_eula_text import convert
from prepare_game_resources import MODULES


CABINETS = {"data1.cab", "data1.hdr", "data2.cab"}
RUS_CABINETS = CABINETS | {"data3.cab"}
NON_DATA = {".exe", ".dll", ".ax", ".ocx", ".sys", ".drv", ".com", ".scr",
            ".bat", ".cmd", ".ps1", ".msi", ".msp"}
ROOT_FILES = {"eula.rtf"}
GAME_FONTS = {"agencyb.ttf", "agencyr.ttf", "arialuni.ttf", "arialnew.ttf"}
EXE_FILES = {"newplayer.fl", "mpnewcharacter.fl", *(f"{name}.dll" for name in MODULES)}

# Freelancer: HD Edition v0.7.1. Sizes and Git blob IDs are from DATA/MOVIES.
HD_MOVIE_SOURCE = (
    "https://raw.githubusercontent.com/FLHDE/freelancer-hd-edition/"
    "45145d95bf1c675772373e510e1d535eedfdee37/DATA/MOVIES/"
)
HD_MOVIES = (
    ("mgs_logo_final.wmv", "MGS_Logo_Final.wmv", 24069540,
     "e5577fc02a7279006c922e6e1f48463f078a2bdd", True),
    ("da_logo_final.wmv", "DA_Logo_Final.wmv", 52005576,
     "378379c4f2d07615cac1239f02910099502c0c64", True),
    ("fl_intro_en_hd.wmv", "FL_Intro.wmv", 103798818,
     "04a4654f105816001b2e4d119be6242c8b294214", False),
)


def api(library, prefix, functions):
    soname = ctypes.util.find_library(library)
    if not soname:
        raise RuntimeError(f"Install lib{library} to import game data")
    lib = c.CDLL(soname)
    for name, (result, *arguments) in functions.items():
        function = getattr(lib, prefix + name)
        function.restype, function.argtypes = result, arguments
        setattr(lib, name, function)
    return lib


def copy_iso_cabinets(image, output):
    p, i, s = c.c_void_p, c.c_int, c.c_char_p
    archive = api("archive", "archive_", {
        "read_new": (p,), "read_support_format_iso9660": (i, p),
        "read_open_filename": (i, p, s, c.c_size_t), "read_free": (i, p),
        "read_next_header": (i, p, c.POINTER(p)), "entry_pathname": (s, p),
        "entry_mode": (c.c_uint, p), "read_data_into_fd": (i, p, i),
        "error_string": (s, p),
    })
    reader = archive.read_new()
    if not reader:
        raise RuntimeError("Cannot create ISO reader")

    def require(result):
        if result != 0:
            message = archive.error_string(reader)
            raise RuntimeError(os.fsdecode(message) if message else "Cannot read ISO")

    found = set()
    russian = set()
    try:
        require(archive.read_support_format_iso9660(reader))
        require(archive.read_open_filename(reader, os.fsencode(image), 64 * 1024))
        entry = p()
        while (status := archive.read_next_header(reader, c.byref(entry))) != 1:
            require(status)
            path = PurePosixPath(os.fsdecode(archive.entry_pathname(entry)))
            parts = tuple(part.lower() for part in path.parts)
            name = path.name.lower()
            if len(parts) == 1 and name in CABINETS:
                directory, seen = output, found
            elif len(parts) == 2 and parts[0] == "rus" and name in RUS_CABINETS:
                directory, seen = output / "rus", russian
                directory.mkdir(exist_ok=True)
            else:
                continue
            if name in seen or not stat.S_ISREG(archive.entry_mode(entry)):
                raise RuntimeError(f"Unexpected disc entry: {path}")
            with (directory / name).open("xb") as stream:
                require(archive.read_data_into_fd(reader, stream.fileno()))
            seen.add(name)
            if found == CABINETS and russian == RUS_CABINETS:
                break
    finally:
        archive.read_free(reader)
    if found != CABINETS:
        raise RuntimeError("ISO root must contain data1.cab, data1.hdr and data2.cab")
    if russian and russian != RUS_CABINETS:
        raise RuntimeError("The RUS directory contains an incomplete set of cabinets")
    return bool(russian)


def copy_mounted_cabinets(source, output):
    for path in source.iterdir():
        name = path.name.lower()
        if name in CABINETS and path.is_file():
            with path.open("rb") as original, (output / name).open("xb") as target:
                shutil.copyfileobj(original, target)
        elif name == "rus" and path.is_dir():
            russian = output / "rus"
            russian.mkdir()
            for item in path.iterdir():
                filename = item.name.lower()
                if filename in RUS_CABINETS and item.is_file():
                    with item.open("rb") as original, (russian / filename).open("xb") as target:
                        shutil.copyfileobj(original, target)
    if any(not (output / name).is_file() for name in CABINETS):
        raise RuntimeError("Disc folder must contain data1.cab, data1.hdr and data2.cab")
    russian = output / "rus"
    if russian.is_dir() and any(not (russian / name).is_file() for name in RUS_CABINETS):
        raise RuntimeError("The RUS directory contains an incomplete set of cabinets")
    return russian.is_dir()


def variant_path(root, relative):
    for part in relative.parts:
        if root.is_dir() and not (root / part).exists():
            part = next((entry.name for entry in root.iterdir()
                         if entry.name.lower() == part.lower()), part)
        root = root / part
    return root


def extract_cabinet(cabinet, game, work, *, overlay=False):
    p, i, s = c.c_void_p, c.c_int, c.c_char_p
    unshield = api("unshield", "unshield_", {
        "set_log_level": (None, i), "open": (p, s), "close": (None, p), "file_count": (i, p),
        "file_name": (s, p, i), "file_directory": (i, p, i),
        "directory_name": (s, p, i), "file_is_valid": (c.c_bool, p, i),
        "file_save": (c.c_bool, p, i, s),
    })
    unshield.set_log_level(1)
    handle = unshield.open(os.fsencode(cabinet))
    if not handle:
        raise RuntimeError("Cannot open InstallShield cabinet")
    seen = set()
    try:
        for index in range(unshield.file_count(handle)):
            if not unshield.file_is_valid(handle, index):
                continue
            name = unshield.file_name(handle, index)
            directory = unshield.directory_name(handle, unshield.file_directory(handle, index))
            if name is None or directory is None:
                continue
            filename = os.fsdecode(name)
            folder = os.fsdecode(directory).replace("\\", "/")
            rel = PurePosixPath(folder) / filename
            parts = tuple(part.lower() for part in rel.parts)
            if (not parts or rel.is_absolute() or ".." in parts or "/" in filename
                    or "\\" in filename or any(ord(ch) < 32 for ch in str(rel))):
                raise RuntimeError(f"Invalid cabinet path: {rel}")
            if parts[0] == "data" and len(parts) > 1 and rel.suffix.lower() not in NON_DATA:
                dest = game / "DATA" / Path(*rel.parts[1:])
            elif parts[-1] in GAME_FONTS and (len(parts) == 1 or parts[:-1] == ("fonts",)):
                dest = game / "DATA" / "FONTS" / parts[-1]
            elif len(parts) == 2 and parts[0] == "exe" and parts[1] in EXE_FILES:
                dest = work / parts[1] if rel.suffix.lower() == ".dll" else game / "EXE" / parts[1]
            elif len(parts) == 1 and parts[0] in ROOT_FILES:
                dest = work / parts[0]
            else:
                continue
            if parts in seen:
                raise RuntimeError(f"Duplicate cabinet entry: {rel}")
            seen.add(parts)
            if overlay and dest.is_relative_to(game):
                dest = variant_path(game, dest.relative_to(game))
                # The shared English files are hard links. Replace this link
                # before Unshield opens the localized destination for writing.
                dest.unlink(missing_ok=True)
            dest.parent.mkdir(parents=True, exist_ok=True)
            if not unshield.file_save(handle, index, os.fsencode(dest)):
                raise RuntimeError(f"Cannot extract {rel}")
            if dest.is_relative_to(game / "DATA"):
                with dest.open("rb") as stream:
                    signature = stream.read(4)
                if signature.startswith(b"MZ") or signature == b"\x7fELF":
                    raise RuntimeError(f"Unexpected executable in DATA: {rel}")
    finally:
        unshield.close(handle)
    required = set() if overlay else {"data/characters/animations/facialmale.anm",
                                     "exe/newplayer.fl", "exe/mpnewcharacter.fl", "eula.rtf"}
    required.update(f"exe/{name}.dll" for name in MODULES)
    missing = required - {"/".join(parts) for parts in seen}
    if missing:
        raise RuntimeError("Missing disc files: " + ", ".join(sorted(missing)))


def import_resources(importer, work, game):
    (game / "RESOURCES").mkdir(exist_ok=True)
    for module in MODULES:
        output = game / "RESOURCES" / f"{module}.flres"
        output.unlink(missing_ok=True)
        subprocess.run([importer, work / f"{module}.dll", output], check=True)


def default_installation():
    data = Path(os.environ.get("XDG_DATA_HOME", ""))
    if not data.is_absolute():
        data = Path.home() / ".local/share"
    return data / "freelancer/game"


def install_hd_movies(game, work, remuxer):
    print("Downloading Freelancer: HD Edition v0.7.1 movies", flush=True)
    russian = game / "languages" / "ru"
    new_disc = russian.is_dir()
    for source, target, size, blob_id, localized in HD_MOVIES:
        # The New Disc release includes its publisher bumper before the MGS
        # logo in the same clip in both languages.
        if new_disc and target == "MGS_Logo_Final.wmv":
            continue
        movie = work / source
        digest = hashlib.sha1(f"blob {size}\0".encode("ascii"), usedforsecurity=False)
        remaining = size
        with urlopen(HD_MOVIE_SOURCE + source, timeout=30) as response, movie.open("xb") as output:
            while chunk := response.read(min(remaining + 1, 1024 * 1024)):
                remaining -= len(chunk)
                if remaining < 0:
                    break
                digest.update(chunk)
                output.write(chunk)
        if remaining != 0 or digest.hexdigest() != blob_id:
            raise RuntimeError(f"Freelancer: HD Edition movie failed verification: {source}")
        relative = Path("DATA", "MOVIES", target)
        english_movie = variant_path(game, relative)
        movie.replace(english_movie)
        if new_disc and not localized:
            russian_movie = variant_path(russian, relative)
            combined = work / "fl_intro_ru_hd.wmv"
            print("Combining HD intro video with original Russian audio", flush=True)
            subprocess.run([remuxer, english_movie, russian_movie, combined], check=True)
            combined.replace(russian_movie)
        if localized and new_disc:
            russian_movie = variant_path(russian, relative)
            russian_movie.unlink(missing_ok=True)
            os.link(english_movie, russian_movie)


def choose_source():
    mode = subprocess.run(["zenity", "--list", "--title=Freelancer game data",
                           "--text=Insert the original disc or select an ISO image.",
                           "--column=Source", "ISO image", "Mounted disc folder"],
                          text=True, capture_output=True)
    if mode.returncode == 1:
        return None
    mode.check_returncode()
    args = ["zenity", "--file-selection", "--title=Select Freelancer media"]
    if mode.stdout.strip() == "Mounted disc folder":
        args.append("--directory")
    else:
        args.append("--file-filter=Disc image (*.iso) | *.iso *.ISO")
    result = subprocess.run(args, text=True, capture_output=True)
    if result.returncode == 1:
        return None
    result.check_returncode()
    return Path(result.stdout.rstrip("\n"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, nargs="?")
    parser.add_argument("--destination", type=Path, default=default_installation())
    parser.add_argument("--importer", type=Path, required=True)
    parser.add_argument("--hd-movies", action="store_true",
                        help="download HD movies; preserve New Disc logo and original Russian intro audio")
    args = parser.parse_args()
    # Unwind TemporaryDirectory on cancellation from the native launcher.
    def cancelled(signum, frame):
        sys.exit(130)
    signal.signal(signal.SIGTERM, cancelled)

    try:
        source = args.source if args.source is not None else choose_source()
        if source is None:
            return
        source = source.resolve(strict=True)
        importer = args.importer.resolve(strict=True)
        destination = args.destination.absolute()
        if destination.exists() or destination.is_symlink():
            raise RuntimeError(f"Installation already exists: {destination}")
        destination.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=".fl-install-", dir=destination.parent) as directory:
            work = Path(directory)
            game = work / "game"
            russian = (copy_mounted_cabinets(source, work) if source.is_dir()
                       else copy_iso_cabinets(source, work))
            extract_cabinet(work / "data1.cab", game, work)
            (game / "EULA.txt").write_text(convert(work / "eula.rtf", "unrtf"), encoding="utf-8")
            import_resources(importer, work, game)
            if russian:
                variant = work / "localized"
                russian_work = work / "rus"
                shutil.copytree(game, variant, copy_function=os.link)
                extract_cabinet(russian_work / "data1.cab", variant, russian_work, overlay=True)
                import_resources(importer, russian_work, variant)
                (game / "languages").mkdir()
                variant.rename(game / "languages" / "ru")
            if args.hd_movies:
                install_hd_movies(game, work, importer.with_name("remux-intro"))
            game.rename(destination)
        print(f"Freelancer data installed in {destination / 'DATA'}")
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Freelancer data import: {error}\n")


if __name__ == "__main__":
    main()
