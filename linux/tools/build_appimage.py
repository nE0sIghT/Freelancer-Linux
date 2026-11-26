#!/usr/bin/env python3
"""Build a Freelancer-Linux Type 2 AppImage from a verified staged tree."""

import argparse
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile


PROJECT_ROOT = Path(__file__).resolve().parents[2]
APPIMAGE_FILES = PROJECT_ROOT / "linux" / "appimage"


def parse_args():
    parser = argparse.ArgumentParser()
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--architecture", choices=("i686", "x86_64"), required=True)
    parser.add_argument("--appimagetool", type=Path, required=True)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--icon", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    return parser.parse_args()


def require_file(path, description):
    path = path.resolve()
    if not path.is_file():
        raise SystemExit(f"missing {description}: {path}")
    return path


def main():
    args = parse_args()
    stage = args.stage.resolve()
    if not stage.is_dir():
        raise SystemExit(f"missing staged tree: {stage}")
    for relative in ("bin/freelancer", "bin/import-game-resources",
                     "tools/install_game_data.py", "tools/generate_eula_text.py",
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

    appimagetool = require_file(args.appimagetool, "appimagetool")
    runtime = require_file(args.runtime, "Type 2 runtime")
    icon = require_file(args.icon, "PNG icon")
    if icon.suffix.lower() != ".png":
        raise SystemExit("the AppImage icon must be a PNG file")

    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="freelancer-linux-appdir-") as temporary:
        appdir = Path(temporary) / "Freelancer-Linux.AppDir"
        payload = appdir / "usr" / "lib" / "freelancer-linux"
        shutil.copytree(stage, payload, symlinks=True)

        apprun = appdir / "AppRun"
        shutil.copy2(APPIMAGE_FILES / "AppRun", apprun)
        apprun.chmod(apprun.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)

        desktop_name = "freelancer-linux.desktop"
        shutil.copy2(APPIMAGE_FILES / desktop_name, appdir / desktop_name)
        desktop_dir = appdir / "usr" / "share" / "applications"
        desktop_dir.mkdir(parents=True)
        shutil.copy2(APPIMAGE_FILES / desktop_name, desktop_dir / desktop_name)

        root_icon = appdir / "freelancer-linux.png"
        shutil.copy2(icon, root_icon)
        icon_dir = appdir / "usr" / "share" / "icons" / "hicolor" / "256x256" / "apps"
        icon_dir.mkdir(parents=True)
        shutil.copy2(icon, icon_dir / root_icon.name)
        (appdir / ".DirIcon").symlink_to(root_icon.name)

        environment = os.environ.copy()
        environment["ARCH"] = args.architecture
        command = [
            str(appimagetool),
            "--runtime-file", str(runtime),
            "--comp", "zstd",
            str(appdir), str(output),
        ]
        subprocess.run(command, check=True, env=environment)

    output.chmod(output.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    print(output)


if __name__ == "__main__":
    main()
