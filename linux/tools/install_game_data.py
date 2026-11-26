#!/usr/bin/env python3
"""Prepare a local Linux installation from a Freelancer ISO or mounted disc."""

import argparse
import ctypes as c
import ctypes.util
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import subprocess
import tempfile

from generate_eula_text import convert
from prepare_game_resources import MODULES


CABINETS = {"data1.cab", "data1.hdr", "data2.cab"}
NON_DATA = {".exe", ".dll", ".ax", ".ocx", ".sys", ".drv", ".com", ".scr",
            ".bat", ".cmd", ".ps1", ".msi", ".msp"}
ROOT_FILES = {"eula.rtf"}
GAME_FONTS = {"agencyb.ttf", "agencyr.ttf", "arialuni.ttf"}
EXE_FILES = {"newplayer.fl", "mpnewcharacter.fl", *(f"{name}.dll" for name in MODULES)}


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
    try:
        require(archive.read_support_format_iso9660(reader))
        require(archive.read_open_filename(reader, os.fsencode(image), 64 * 1024))
        entry = p()
        while (status := archive.read_next_header(reader, c.byref(entry))) != 1:
            require(status)
            path = PurePosixPath(os.fsdecode(archive.entry_pathname(entry)))
            name = path.name.lower()
            if len(path.parts) != 1 or name not in CABINETS:
                continue
            if name in found or not stat.S_ISREG(archive.entry_mode(entry)):
                raise RuntimeError(f"Unexpected disc entry: {path}")
            with (output / name).open("xb") as stream:
                require(archive.read_data_into_fd(reader, stream.fileno()))
            found.add(name)
            if found == CABINETS:
                break
    finally:
        archive.read_free(reader)
    if found != CABINETS:
        raise RuntimeError("ISO root must contain data1.cab, data1.hdr and data2.cab")


def extract_cabinet(cabinet, game, work):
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
    required = {"data/characters/animations/facialmale.anm",
                "exe/newplayer.fl", "exe/mpnewcharacter.fl", "eula.rtf"}
    required.update(f"exe/{name}.dll" for name in MODULES)
    missing = required - {"/".join(parts) for parts in seen}
    if missing:
        raise RuntimeError("Missing disc files: " + ", ".join(sorted(missing)))


def default_installation():
    data = Path(os.environ.get("XDG_DATA_HOME", ""))
    if not data.is_absolute():
        data = Path.home() / ".local/share"
    return data / "freelancer/game"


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
    args = parser.parse_args()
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
            if source.is_dir():
                for path in source.iterdir():
                    if path.name.lower() in CABINETS and path.is_file():
                        with path.open("rb") as source_file, (work / path.name.lower()).open("xb") as target:
                            shutil.copyfileobj(source_file, target)
                if any(not (work / name).is_file() for name in CABINETS):
                    raise RuntimeError("Disc folder must contain data1.cab, data1.hdr and data2.cab")
            else:
                copy_iso_cabinets(source, work)
            extract_cabinet(work / "data1.cab", game, work)
            (game / "EULA.txt").write_text(convert(work / "eula.rtf", "unrtf"), encoding="utf-8")
            (game / "RESOURCES").mkdir()
            for module in MODULES:
                subprocess.run([importer, work / f"{module}.dll",
                                game / "RESOURCES" / f"{module}.flres"], check=True)
            game.rename(destination)
        print(f"Freelancer data installed in {destination / 'DATA'}")
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Freelancer data import: {error}\n")


if __name__ == "__main__":
    main()
