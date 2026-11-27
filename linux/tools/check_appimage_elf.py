#!/usr/bin/env python3
"""Check the AppImage bin directory using ELF metadata and an explicit host policy."""

import argparse
import os
from pathlib import Path
import re
import subprocess


ELF_ARCHITECTURES = {"i686": (1, 3), "x86_64": (2, 62)}
DYNAMIC_TAG = re.compile(r"\((NEEDED|SONAME|RUNPATH|RPATH)\).*?\[([^\]]*)\]")
GLIBC_NEED = re.compile(r"\bName:\s+GLIBC_([0-9]+(?:\.[0-9]+)+)\b")


def glibc_version(text):
    if not re.fullmatch(r"[0-9]+(?:\.[0-9]+)+", text):
        raise argparse.ArgumentTypeError(f"invalid glibc version: {text}")
    return tuple(map(int, text.split(".")))


def read_host_allowlist(path):
    if path is None:
        return set()
    names = set()
    for line in path.read_text().splitlines():
        name = line.partition("#")[0].strip()
        if name:
            if "/" in name or any(char.isspace() for char in name):
                raise ValueError(f"{path}: expected a library name, got {name!r}")
            names.add(name)
    return names


def readelf(path, flag):
    return subprocess.check_output(
        ["readelf", "--wide", flag, str(path)], text=True,
        env={**os.environ, "LC_ALL": "C"})


def elf_architecture(path):
    with path.open("rb") as stream:
        header = stream.read(20)
    if not header.startswith(b"\x7fELF"):
        return None
    if len(header) != 20 or header[5] != 1:
        raise ValueError(f"invalid or non-little-endian ELF: {path.name}")
    return header[4], int.from_bytes(header[18:20], "little")


def audit_elf_stage(stage, architecture, host_allowed, max_glibc):
    """Audit the flat bin directory used by AppRun and return the ELF count."""
    stage = stage.resolve(strict=True)
    bin_dir = stage / "bin"
    if not bin_dir.is_dir() or bin_dir.is_symlink():
        raise ValueError(f"expected a real bin directory in {stage}")
    names = set()
    binaries = set()
    expected_arch = ELF_ARCHITECTURES[architecture]
    for path in sorted(bin_dir.iterdir()):
        if path.is_symlink() and path.readlink().is_absolute():
            raise ValueError(f"expected a relative symlink in bin: {path.name}")
        target = path.resolve(strict=True)
        if target.parent != bin_dir or not target.is_file():
            raise ValueError(f"bin entries must resolve to files in bin: {path.name}")
        found_arch = elf_architecture(target)
        if found_arch is None:
            continue
        if found_arch != expected_arch:
            raise ValueError(f"{path.name}: expected {architecture} ELF, got {found_arch}")
        names.add(path.name)
        binaries.add(target)

    problems = []
    highest = None
    available = names | host_allowed
    for path in sorted(binaries):
        tags = DYNAMIC_TAG.findall(readelf(path, "--dynamic"))
        runpaths = [value for tag, value in tags if tag == "RUNPATH"]
        if runpaths != ["$ORIGIN"] or any(tag == "RPATH" for tag, _ in tags):
            problems.append(f"{path.name}: expected literal DT_RUNPATH $ORIGIN")
        for tag, needed in tags:
            if tag != "NEEDED":
                continue
            # The loader searches for this filename in bin. An unrelated
            # filename declaring that SONAME cannot satisfy this lookup.
            if "/" in needed or needed not in available:
                problems.append(f"{path.name}: unresolved DT_NEEDED {needed}")

        version_output = readelf(path, "--version-info")
        needs = version_output.partition("Version needs section")[2]
        needs = re.split(r"\nVersion (?:symbols|definition) section", needs, maxsplit=1)[0]
        for value in GLIBC_NEED.findall(needs):
            version = glibc_version(value)
            highest = version if highest is None else max(highest, version)
            if version > max_glibc:
                problems.append(f"{path.name}: requires GLIBC_{value}")

    if not binaries:
        raise ValueError("no ELF files in bin")
    if problems:
        limit = ".".join(map(str, max_glibc))
        raise ValueError(f"ELF stage check failed (glibc limit {limit}):\n"
                         + "\n".join(problems))
    version = ".".join(map(str, highest)) if highest else "none"
    print(f"Checked {len(binaries)} {architecture} ELF files. Highest GLIBC need: {version}.")
    return len(binaries)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--architecture", choices=("i686", "amd64", "x86_64"), required=True)
    parser.add_argument("--host-allowlist", type=Path, help="File with one host library name per line")
    parser.add_argument("--max-glibc-version", type=glibc_version, required=True)
    args = parser.parse_args()
    architecture = "x86_64" if args.architecture == "amd64" else args.architecture
    try:
        audit_elf_stage(args.stage, architecture, read_host_allowlist(args.host_allowlist),
                        args.max_glibc_version)
    except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"{exc}\n")


if __name__ == "__main__":
    main()
