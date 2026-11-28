#!/usr/bin/env python3
"""Build a Freelancer-Linux Type 2 AppImage from a verified staged tree."""

import argparse
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile

from check_appimage_elf import (
    ELF_ARCHITECTURES, audit_elf_stage, glibc_version, read_host_allowlist,
)


PROJECT_ROOT = Path(__file__).resolve().parents[2]
APPIMAGE_FILES = PROJECT_ROOT / "linux" / "appimage"
APP_ID = "io.github.ne0sight.FreelancerLinux"


def parse_args():
    parser = argparse.ArgumentParser()
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--architecture", choices=("i686", "amd64", "x86_64"), required=True)
    parser.add_argument("--appimagetool", type=Path, required=True)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--icon", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--host-allowlist", type=Path, help="File listing host library names")
    parser.add_argument("--max-glibc-version", type=glibc_version, required=True)
    return parser.parse_args()


def require_file(path, description):
    path = path.resolve()
    if not path.is_file():
        raise SystemExit(f"missing {description}: {path}")
    return path


def require_elf_architecture(path, architecture, *, appimage=False):
    with path.open("rb") as stream:
        header = stream.read(20)
    if len(header) != 20 or header[:4] != b"\x7fELF" or header[5] != 1:
        raise SystemExit(f"expected a little-endian ELF file: {path}")
    machine = int.from_bytes(header[18:20], "little")
    if (header[4], machine) != ELF_ARCHITECTURES[architecture]:
        raise SystemExit(f"expected {architecture} ELF architecture: {path}")
    if appimage and header[8:11] != b"AI\x02":
        raise SystemExit(f"expected a Type 2 AppImage header: {path}")

def main():
    args = parse_args()
    architecture = "x86_64" if args.architecture == "amd64" else args.architecture
    stage = args.stage.resolve()
    if not stage.is_dir():
        raise SystemExit(f"missing staged tree: {stage}")
    for relative in ("bin/freelancer", "bin/import-game-resources", "bin/remux-intro"):
        path = require_file(stage / relative, "verified stage executable")
        require_elf_architecture(path, architecture)
    for relative in ("tools/install_game_data.py", "tools/generate_eula_text.py",
                     "tools/prepare_game_resources.py",
                     "PROVENANCE.json", "CHECKSUMS.json"):
        require_file(stage / relative, "verified stage input")
    retail_names = {"eula.rtf", "eula.txt", "newplayer.fl",
                    "mpnewcharacter.fl", "newcharacter.fl", "ebueula.dll", "gundll.dll",
                    "resources.dll", "serverresources.dll", "nameresources.dll",
                    "infocards.dll", "misctext.dll", "misctextinfo2.dll",
                    "equipresources.dll", "offerbriberesources.dll"}
    for path in stage.rglob("*"):
        name = path.name.casefold()
        if (name in retail_names or path.suffix.casefold() == ".flres"
                or (path.parent == stage and name == "data")):
            raise SystemExit(f"retail files must remain outside the AppImage: {path}")
    try:
        audit_elf_stage(stage, architecture, read_host_allowlist(args.host_allowlist),
                        args.max_glibc_version)
    except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as exc:
        raise SystemExit(str(exc)) from exc

    runtime_env = os.environ.copy()
    runtime_env["LD_LIBRARY_PATH"] = str(stage / "bin")
    subprocess.run([str(stage / "bin/remux-intro"), "--check-runtime"],
                   env=runtime_env, check=True)

    appimagetool = require_file(args.appimagetool, "appimagetool")
    runtime = require_file(args.runtime, "Type 2 runtime")
    require_elf_architecture(runtime, architecture, appimage=True)
    icon = require_file(args.icon, "PNG icon")
    if icon.suffix.lower() != ".png":
        raise SystemExit("the AppImage icon must be a PNG file")

    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".freelancer-linux-appimage-",
                                     dir=output.parent) as temporary:
        appdir = Path(temporary) / "Freelancer-Linux.AppDir"
        payload = appdir / "usr" / "lib" / "freelancer-linux"
        shutil.copytree(stage, payload, symlinks=True)

        apprun = appdir / "AppRun"
        shutil.copy2(APPIMAGE_FILES / "AppRun", apprun)
        apprun.chmod(apprun.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)

        desktop_name = f"{APP_ID}.desktop"
        shutil.copy2(APPIMAGE_FILES / desktop_name, appdir / desktop_name)
        desktop_dir = appdir / "usr" / "share" / "applications"
        desktop_dir.mkdir(parents=True)
        shutil.copy2(APPIMAGE_FILES / desktop_name, desktop_dir / desktop_name)

        metadata_dir = appdir / "usr" / "share" / "metainfo"
        metadata_dir.mkdir(parents=True)
        # appimagetool locates this metadata by the desktop ID and .appdata suffix.
        shutil.copy2(APPIMAGE_FILES / f"{APP_ID}.metainfo.xml",
                     metadata_dir / f"{APP_ID}.appdata.xml")

        root_icon = appdir / f"{APP_ID}.png"
        shutil.copy2(icon, root_icon)
        icon_dir = appdir / "usr" / "share" / "icons" / "hicolor" / "256x256" / "apps"
        icon_dir.mkdir(parents=True)
        shutil.copy2(icon, icon_dir / root_icon.name)
        (appdir / ".DirIcon").symlink_to(root_icon.name)

        environment = os.environ.copy()
        environment["ARCH"] = architecture
        image = Path(temporary) / output.name
        command = [
            str(appimagetool),
            "--runtime-file", str(runtime),
            "--comp", "zstd",
            str(appdir), str(image),
        ]
        subprocess.run(command, check=True, env=environment)
        require_elf_architecture(image, architecture, appimage=True)
        image.chmod(image.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
        image.replace(output)

    print(output)


if __name__ == "__main__":
    main()
