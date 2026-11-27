#!/usr/bin/env python3
"""Stage an installed Freelancer client and explicitly selected release libraries."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from check_appimage_elf import audit_elf_stage, glibc_version, read_host_allowlist


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def copy_inputs(manifest_path, stage):
    manifest_path = manifest_path.resolve(strict=True)
    manifest = json.loads(manifest_path.read_text())
    if not isinstance(manifest, dict) or set(manifest) != {"libraries", "licenses"}:
        raise ValueError(f"{manifest_path}: expected libraries and licenses mappings")
    libraries = manifest["libraries"]
    licenses = manifest["licenses"]
    if not isinstance(libraries, dict) or not isinstance(licenses, dict):
        raise ValueError(f"{manifest_path}: expected libraries and licenses mappings")
    if libraries and not licenses:
        raise ValueError(f"{manifest_path}: libraries require license notices")

    for group, directory in ((libraries, "bin"), (licenses, "licenses")):
        for name, relative in group.items():
            target = Path(name)
            if (target.is_absolute() or not target.parts or ".." in target.parts
                    or (directory == "bin" and len(target.parts) != 1)):
                raise ValueError(f"{manifest_path}: invalid {directory} destination {name!r}")
            if not isinstance(relative, str) or not relative:
                raise ValueError(f"{manifest_path}: expected a source path for {name!r}")
            source = manifest_path.parent / relative
            dest = stage / directory / target
            if dest.exists() or dest.is_symlink():
                raise ValueError(f"duplicate staged file: {directory}/{target}")
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, dest)
            if directory == "bin":
                subprocess.run(["patchelf", "--set-rpath", "$ORIGIN", str(dest)], check=True)


def stage_appimage(args):
    project_install = args.project_install.resolve(strict=True)
    output = args.output.absolute()
    if output.exists() or output.is_symlink():
        raise FileExistsError(f"stage already exists: {output}")
    if output.resolve().is_relative_to(project_install):
        raise ValueError("stage must be outside the project install")
    output.parent.mkdir(parents=True, exist_ok=True)
    architecture = "x86_64" if args.architecture == "amd64" else args.architecture
    host_allowed = read_host_allowlist(args.host_allowlist)
    with tempfile.TemporaryDirectory(prefix=".freelancer-stage-", dir=output.parent) as temporary:
        stage = Path(temporary) / "payload"
        shutil.copytree(project_install, stage, symlinks=True)
        for manifest in args.dependencies:
            copy_inputs(manifest, stage)

        audit_elf_stage(stage, architecture, host_allowed, args.max_glibc_version)
        provenance = {
            "source_sha": args.source_sha,
            "architecture": args.architecture,
            "max_glibc": ".".join(map(str, args.max_glibc_version)),
            "host_libraries": sorted(host_allowed),
            "dependency_manifests": [sha256(manifest) for manifest in args.dependencies],
        }
        (stage / "PROVENANCE.json").write_text(json.dumps(provenance, indent=2) + "\n")
        checksums = {}
        for path in sorted(stage.rglob("*")):
            if path.is_file():
                checksums[path.relative_to(stage).as_posix()] = sha256(path)
        (stage / "CHECKSUMS.json").write_text(json.dumps({"files": checksums}, indent=2) + "\n")
        stage.rename(output)
    print(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project-install", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--architecture", choices=("i686", "amd64"), required=True)
    parser.add_argument("--source-sha", required=True, help="Full Git SHA of the installed build")
    parser.add_argument("--dependencies", action="append", type=Path, default=[],
                        metavar="MANIFEST", help="Explicit library and license manifest, repeatable")
    parser.add_argument("--host-allowlist", type=Path, help="File listing host library names")
    parser.add_argument("--max-glibc-version", type=glibc_version, required=True)
    args = parser.parse_args()
    if not re.fullmatch(r"(?:[0-9a-f]{40}|[0-9a-f]{64})", args.source_sha):
        parser.error("--source-sha requires a full Git SHA")
    try:
        stage_appimage(args)
    except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"{exc}\n")


if __name__ == "__main__":
    main()
