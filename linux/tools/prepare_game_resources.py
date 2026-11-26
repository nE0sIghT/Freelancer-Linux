#!/usr/bin/env python3
"""Extract the resource data needed by the Linux client from InstallShield media."""

import argparse
from pathlib import Path
import subprocess
import tempfile


MODULES = (
    "resources", "nameresources", "infocards", "misctext", "misctextinfo2",
    "equipresources", "offerbriberesources",
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cabinet", type=Path, required=True)
    parser.add_argument("--data", type=Path, required=True)
    importer = parser.add_mutually_exclusive_group(required=True)
    importer.add_argument("--importer", type=Path)
    importer.add_argument("--appimage", type=Path)
    args = parser.parse_args()
    data = args.data.resolve(strict=True)
    if not data.is_dir():
        parser.error("--data must be a directory")
    command = ([args.importer.resolve(strict=True)] if args.importer else
               [args.appimage.resolve(strict=True), "--import-resource"])
    names = [f"{module}.dll" for module in MODULES]
    destination = data.parent / "RESOURCES"
    with tempfile.TemporaryDirectory(prefix=".fl-resource-import-", dir=data.parent) as directory:
        work = Path(directory)
        subprocess.run(["unshield", "-j", "-L", "-d", work, "x",
                        args.cabinet.resolve(strict=True), *names], check=True)
        for module, name in zip(MODULES, names):
            sources = list(work.rglob(name))
            if len(sources) != 1:
                raise SystemExit(f"Expected one {name} on the disc, found {len(sources)}")
            subprocess.run([*command, sources[0], work / f"{module}.flres"], check=True)
        destination.mkdir(exist_ok=True)
        for module in MODULES:
            pack = f"{module}.flres"
            (work / pack).replace(destination / pack)


if __name__ == "__main__":
    main()
