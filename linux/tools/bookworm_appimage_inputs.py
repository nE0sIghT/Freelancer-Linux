#!/usr/bin/env python3
"""Generate the release dependency manifest from the Bookworm build inputs."""

import argparse
import json
from pathlib import Path
import re
import subprocess

from check_appimage_elf import DYNAMIC_TAG, read_host_allowlist, readelf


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
    libdecor = args.libdecor.absolute()
    libraries["libdecor-0.so.0"] = str(libdecor / "lib/libdecor-0.so.0")
    for name in ("libdecor-gtk.so", "libdecor-cairo.so"):
        libraries[name] = str(libdecor / "lib/libdecor/plugins-1" / name)
    notices["libdecor/LICENSE"] = str(libdecor / "share/licenses/libdecor/LICENSE")

    if args.atspi:
        prefix = args.atspi.absolute()
        for name, package in (
            ("libatk-1.0.so.0", "libatk1.0-0"),
            ("libatk-bridge-2.0.so.0", "libatk-bridge2.0-0"),
            ("libatspi.so.0", "libatspi2.0-0"),
        ):
            libraries[name] = str(prefix / "usr/lib" / triplet / name)
            notices[f"{package}/copyright"] = str(prefix / "usr/share/doc" / package / "copyright")
        notices["atspi/SOURCE.txt"] = str(prefix / "SOURCE.txt")

    if args.vkbasalt:
        prefix = args.vkbasalt.absolute()
        libraries["libvkbasalt.so"] = str(prefix / "lib/libvkbasalt.so")
        for name in ("LICENSE", "ReShade-LICENSE.md", "source.tar.gz", "SOURCE.txt"):
            notices["vkbasalt/" + name] = str(prefix / "share/licenses/vkbasalt" / name)

    # GTK and GIO find these via runtime module discovery, not ELF NEEDED.
    for name, package, relative in (
        ("libcanberra-gtk-module.so", "libcanberra-gtk3-module",
         "gtk-3.0/modules/libcanberra-gtk-module.so"),
        ("libdconfsettings.so", "dconf-gsettings-backend",
         "gio/modules/libdconfsettings.so"),
    ):
        libraries[name] = str(root / "usr/lib" / triplet / relative)
        notices[f"{package}/copyright"] = str(root / "usr/share/doc" / package / "copyright")
    libraries["libpixbufloader-svg.so"] = str(root / "usr/lib" / triplet /
        "gdk-pixbuf-2.0/2.10.0/loaders/libpixbufloader-svg.so")
    notices["librsvg2-common/copyright"] = str(root / "usr/share/doc/librsvg2-common/copyright")
    notices["libx11-data/copyright"] = str(root / "usr/share/doc/libx11-data/copyright")

    host = read_host_allowlist(args.host_allowlist)
    pending = list(libraries.values())
    while pending:
        for tag, name in DYNAMIC_TAG.findall(readelf(pending.pop(), "--dynamic")):
            if tag != "NEEDED" or name in libraries or name in host:
                continue
            source = root / "usr/lib" / triplet / name
            if not source.is_file():
                raise ValueError(f"missing Bookworm library: {source}")
            libraries[name] = str(source)
            pending.append(str(source))
            soname_path = f"/{source.relative_to(root)}"
            base_path = f"/{source.resolve().relative_to(root)}"
            command = ["dpkg-query", f"--admindir={root / 'var/lib/dpkg'}", "-S"]
            for candidate in dict.fromkeys((soname_path, soname_path.removeprefix("/usr"),
                                            base_path, base_path.removeprefix("/usr"))):
                result = subprocess.run(command + [candidate], text=True, capture_output=True)
                if result.returncode == 0:
                    package = result.stdout.partition(": ")[0].split(":")[0]
                    break
            else:
                raise ValueError(f"cannot identify Debian package owning {name}")
            notices[f"{package}/copyright"] = str(root / "usr/share/doc" / package / "copyright")

    fonts = root / "etc/fonts"
    fontconfig = {"fonts.conf": str(fonts / "fonts.conf")}
    fontconfig.update({f"conf.d/{path.name}": str(path) for path in (fonts / "conf.d").glob("*.conf")})
    locale_root = root / "usr/share/X11/locale"
    xlocale = {path.relative_to(locale_root).as_posix(): str(path)
               for path in sorted(locale_root.rglob("*")) if path.is_file()}
    if not xlocale or "compose.dir" not in xlocale:
        raise ValueError(f"missing X locale data: {locale_root}")
    for path in (*libraries.values(), *notices.values(), *fontconfig.values(), *xlocale.values()):
        if not Path(path).is_file():
            raise ValueError(f"missing release dependency input: {path}")
    return {"libraries": libraries, "licenses": notices, "fontconfig": fontconfig,
            "xlocale": xlocale}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--architecture", choices=("amd64", "i686"), required=True)
    parser.add_argument("--debian-root", type=Path, default=Path("/"))
    parser.add_argument("--sdl", type=Path, required=True)
    parser.add_argument("--ffmpeg", type=Path, required=True)
    parser.add_argument("--dxvk", type=Path, required=True)
    parser.add_argument("--dxvk-source", type=Path, required=True)
    parser.add_argument("--libdecor", type=Path, required=True)
    parser.add_argument("--atspi", type=Path)
    parser.add_argument("--vkbasalt", type=Path)
    parser.add_argument("--host-allowlist", type=Path,
                        default=Path(__file__).resolve().parents[1] / "appimage/bookworm-host-libraries.txt")
    args = parser.parse_args()
    try:
        print(json.dumps(manifest(args), indent=2, sort_keys=True))
    except (OSError, ValueError) as exc:
        parser.exit(1, f"{exc}\n")


if __name__ == "__main__":
    main()
