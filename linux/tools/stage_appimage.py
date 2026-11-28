#!/usr/bin/env python3
"""Stage an installed Freelancer client and explicitly selected release libraries."""

import argparse
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from check_appimage_elf import (
    audit_elf_stage, elf_architecture, glibc_version, read_host_allowlist, readelf,
)


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def copy_inputs(manifest_path, stage):
    manifest_path = manifest_path.resolve(strict=True)
    manifest = json.loads(manifest_path.read_text())
    if (not isinstance(manifest, dict) or not {"libraries", "licenses"} <= set(manifest)
            or set(manifest) - {"libraries", "licenses", "fontconfig", "xlocale"}):
        raise ValueError(f"{manifest_path}: expected libraries and licenses mappings with optional fontconfig/xlocale")
    libraries = manifest["libraries"]
    licenses = manifest["licenses"]
    fontconfig = manifest.get("fontconfig", {})
    xlocale = manifest.get("xlocale", {})
    if not all(isinstance(group, dict) for group in (libraries, licenses, fontconfig, xlocale)):
        raise ValueError(f"{manifest_path}: expected dependency mappings")
    if libraries and not licenses:
        raise ValueError(f"{manifest_path}: libraries require license notices")

    for group, directory in ((libraries, "bin"), (licenses, "licenses"),
                             (fontconfig, "fontconfig"), (xlocale, "xlocale")):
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
            if directory == "xlocale" and target.name == "Compose":
                # Debian locale tables include their shared table by an absolute
                # host path. %S resolves through XLOCALEDIR inside the AppImage.
                contents = dest.read_bytes()
                dest.write_bytes(contents.replace(b'"/usr/share/X11/locale/', b'"%S/'))
            if directory == "bin":
                subprocess.run(["patchelf", "--set-rpath", "$ORIGIN", str(dest)], check=True)


def strip_debug_symbols(bin_dir, debug_dir=None):
    files = {}
    for binary in sorted(bin_dir.iterdir()):
        if binary.is_symlink() or elf_architecture(binary) is None:
            continue
        sections = readelf(binary, "--section-headers")
        if not re.search(r"\s\.(?:z)?debug_info\s", sections):
            continue
        if debug_dir is None:
            subprocess.run(["objcopy", "--strip-debug", str(binary)], check=True)
            continue
        match = re.search(r"Build ID: ([0-9a-f]{4,})\b", readelf(binary, "--notes"))
        if match is None:
            raise ValueError(f"{binary.name}: debug information requires an ELF build ID")
        build_id = match[1]
        relative = Path(".build-id") / build_id[:2] / (build_id[2:] + ".debug")
        symbols = debug_dir / relative
        if symbols.exists():
            raise ValueError(f"{binary.name}: duplicate build ID {build_id}")
        symbols.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["objcopy", "--only-keep-debug", str(binary), str(symbols)], check=True)
        subprocess.run(["objcopy", "--strip-debug", str(binary)], check=True)
        files[binary.name] = {"build_id": build_id, "file": relative.as_posix(),
                              "sha256": sha256(symbols)}
    return files


def stage_appimage(args):
    project_install = args.project_install.resolve(strict=True)
    output = args.output.absolute()
    if output.exists() or output.is_symlink():
        raise FileExistsError(f"stage already exists: {output}")
    if output.resolve().is_relative_to(project_install):
        raise ValueError("stage must be outside the project install")
    output.parent.mkdir(parents=True, exist_ok=True)
    debug_output = args.debug_output.resolve() if args.debug_output else None
    if debug_output:
        if debug_output.exists() or args.debug_output.is_symlink():
            raise FileExistsError(f"debug output already exists: {debug_output}")
        if (debug_output.is_relative_to(output.resolve()) or output.resolve().is_relative_to(debug_output)
                or debug_output.is_relative_to(project_install)):
            raise ValueError("debug output must be separate from the stage and project install")
        debug_output.parent.mkdir(parents=True, exist_ok=True)
    architecture = "x86_64" if args.architecture == "amd64" else args.architecture
    host_allowed = read_host_allowlist(args.host_allowlist)
    with ExitStack() as stack:
        stage = Path(stack.enter_context(tempfile.TemporaryDirectory(
            prefix=".freelancer-stage-", dir=output.parent))) / "payload"
        shutil.copytree(project_install, stage, symlinks=True)
        for manifest in args.dependencies:
            copy_inputs(manifest, stage)

        for name in ("libdecor-gtk.so", "libdecor-cairo.so"):
            if (stage / "bin" / name).is_file():
                plugins = stage / "libdecor-plugins"
                plugins.mkdir(exist_ok=True)
                (plugins / name).symlink_to(Path("..") / "bin" / name)

        for name, relative_dir in (
            ("libcanberra-gtk-module.so", "gtk-3.0/modules"),
            ("libdconfsettings.so", "gio-modules"),
        ):
            if (stage / "bin" / name).is_file():
                directory = stage / relative_dir
                directory.mkdir(parents=True, exist_ok=True)
                target = Path("../.." if relative_dir.startswith("gtk-") else "..") / "bin" / name
                (directory / name).symlink_to(target)

        if (stage / "bin/libvkbasalt.so").is_file():
            layers = stage / "vulkan/explicit_layer.d"
            layers.mkdir(parents=True)
            layer = {"file_format_version": "1.0.0", "layer": {
                "name": "VK_LAYER_VKBASALT_post_processing", "type": "GLOBAL",
                "library_path": "../../bin/libvkbasalt.so", "api_version": "1.3.223",
                "implementation_version": "1", "description": "Freelancer postprocessing",
                "functions": {"vkGetInstanceProcAddr": "vkBasalt_GetInstanceProcAddr",
                              "vkGetDeviceProcAddr": "vkBasalt_GetDeviceProcAddr"}}}
            (layers / "vkBasalt.json").write_text(json.dumps(layer, indent=2) + "\n")

        provenance = {
            "source_sha": args.source_sha,
            "architecture": args.architecture,
            "max_glibc": ".".join(map(str, args.max_glibc_version)),
            "host_libraries": sorted(host_allowed),
            "dependency_manifests": [sha256(manifest) for manifest in args.dependencies],
        }
        if debug_output:
            debug_stage = Path(stack.enter_context(tempfile.TemporaryDirectory(
                prefix=".freelancer-debug-", dir=debug_output.parent))) / "symbols"
            debug_stage.mkdir()
            symbols = strip_debug_symbols(stage / "bin", debug_stage)
            (debug_stage / "SYMBOLS.json").write_text(
                json.dumps({"source_sha": args.source_sha, "files": symbols}, indent=2) + "\n")
            provenance["debug_symbols"] = symbols
        elif args.strip_debug:
            strip_debug_symbols(stage / "bin")
        audit_elf_stage(stage, architecture, host_allowed, args.max_glibc_version)
        (stage / "PROVENANCE.json").write_text(json.dumps(provenance, indent=2) + "\n")
        checksum_path = stage / "CHECKSUMS.json"
        checksums = {}
        for path in sorted(stage.rglob("*")):
            if path != checksum_path and path.is_file():
                checksums[path.relative_to(stage).as_posix()] = sha256(path)
        checksum_path.write_text(json.dumps({"files": checksums}, indent=2) + "\n")
        if debug_output:
            debug_stage.rename(debug_output)
        try:
            stage.rename(output)
        except OSError:
            if debug_output:
                debug_output.rename(debug_stage)
            raise
    print(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project-install", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    debug = parser.add_mutually_exclusive_group()
    debug.add_argument("--debug-output", type=Path, help="Separate GDB build-ID directory")
    debug.add_argument("--strip-debug", action="store_true", help="Remove DWARF from staged binaries")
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
