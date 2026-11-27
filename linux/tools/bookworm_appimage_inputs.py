#!/usr/bin/env python3
"""Generate the release dependency manifest from the Bookworm build inputs."""

import argparse
import json
from pathlib import Path
import re

from check_appimage_elf import readelf


DEBIAN_LIBRARIES = {
    "libbrotlicommon.so.1": "libbrotli1",
    "libbrotlidec.so.1": "libbrotli1",
    "libexpat.so.1": "libexpat1",
    "libfontconfig.so.1": "libfontconfig1",
    "libfreetype.so.6": "libfreetype6",
    "libmpg123.so.0": "libmpg123-0",
    "libpng16.so.16": "libpng16-16",
    "libz.so.1": "zlib1g",
}

DXVK_NOTICES = (
    "LICENSE",
    "FREELANCER-PATCHES.txt",
    "include/native/directx/COPYING.MinGW-w64.txt",
    "include/openvr/LICENSE",
    "include/spirv/LICENSE",
    "include/vulkan/LICENSE.md",
    "subprojects/dxbc-spirv/LICENSE",
    "subprojects/dxbc-spirv/submodules/spirv_headers/LICENSE",
    "subprojects/libdisplay-info/LICENSE",
)


def manifest(args):
    triplet = {"amd64": "x86_64-linux-gnu", "i686": "i386-linux-gnu"}[args.architecture]
    root = args.debian_root.absolute()
    libraries = {
        name: str(root / "usr/lib" / triplet / name)
        for name in DEBIAN_LIBRARIES
    }
    notices = {
        f"{package}/copyright": str(root / "usr/share/doc" / package / "copyright")
        for package in sorted(set(DEBIAN_LIBRARIES.values()))
    }
    for prefix, names in (
        (args.sdl, ("SDL3", "SDL3_image")),
        (args.ffmpeg, ("avcodec", "avformat", "avutil", "swresample", "swscale")),
        (args.dxvk, ("dxvk_d3d8", "dxvk_d3d9")),
    ):
        for name in names:
            lib = prefix.absolute() / "lib" / f"lib{name}.so"
            soname = re.search(r"\(SONAME\).*\[([^\]]+)\]", readelf(lib, "--dynamic"))
            if soname is None:
                raise ValueError(f"{lib}: missing ELF SONAME")
            libraries[soname[1]] = str(lib)
    for prefix, names in (
        (args.sdl, ("SDL3/LICENSE.txt", "SDL3_image/LICENSE.txt", "SDL3_image/stb_image.LICENSE")),
        (args.ffmpeg, ("ffmpeg/COPYING.LGPLv2.1",)),
    ):
        for name in names:
            notices[name] = str(prefix.absolute() / "share/licenses" / name)
    for name in DXVK_NOTICES:
        notices[f"dxvk/{name}"] = str(args.dxvk_source.absolute() / name)
    for path in (*libraries.values(), *notices.values()):
        if not Path(path).is_file():
            raise ValueError(f"missing release dependency input: {path}")
    return {"libraries": libraries, "licenses": notices}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--architecture", choices=("amd64", "i686"), required=True)
    parser.add_argument("--debian-root", type=Path, default=Path("/"))
    parser.add_argument("--sdl", type=Path, required=True)
    parser.add_argument("--ffmpeg", type=Path, required=True)
    parser.add_argument("--dxvk", type=Path, required=True)
    parser.add_argument("--dxvk-source", type=Path, required=True)
    args = parser.parse_args()
    try:
        print(json.dumps(manifest(args), indent=2, sort_keys=True))
    except (OSError, ValueError) as exc:
        parser.exit(1, f"{exc}\n")


if __name__ == "__main__":
    main()
