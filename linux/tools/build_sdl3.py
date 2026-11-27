#!/usr/bin/env python3
"""Build pinned SDL3 and SDL3_image shared libraries for Linux release stages."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from check_appimage_elf import ELF_ARCHITECTURES, elf_architecture, readelf


GIT = ("git", "-c", "gc.auto=0", "-c", "maintenance.auto=false")
PINS = {
    "SDL3": "877399b2b2cf21e67554ed9046410f268ce1d1b2",  # release-3.2.10
    "SDL3_image": "11154afb7855293159588b245b446a4ef09e574f",  # release-3.2.4
}
SDL_OPTIONS = {
    "SDL_SHARED": "ON", "SDL_STATIC": "OFF", "SDL_RPATH": "OFF",
    "SDL_DEPS_SHARED": "ON", "SDL_X11": "ON", "SDL_WAYLAND": "ON",
    "SDL_WAYLAND_LIBDECOR": "ON", "SDL_VULKAN": "ON", "SDL_RENDER_VULKAN": "ON",
    "SDL_ALSA": "ON", "SDL_PULSEAUDIO": "ON", "SDL_PIPEWIRE": "ON",
    "SDL_SNDIO": "OFF", "SDL_TESTS": "OFF", "SDL_TEST_LIBRARY": "OFF",
    "SDL_EXAMPLES": "OFF",
}
IMAGE_OPTIONS = {
    "BUILD_SHARED_LIBS": "ON", "SDLIMAGE_VENDORED": "OFF", "SDLIMAGE_STRICT": "ON",
    "SDLIMAGE_BACKEND_STB": "ON", "SDLIMAGE_PNG": "ON", "SDLIMAGE_JPG": "ON",
    "SDLIMAGE_PNG_SAVE": "OFF", "SDLIMAGE_JPG_SAVE": "OFF",
    "SDLIMAGE_AVIF": "OFF", "SDLIMAGE_JXL": "OFF",
    "SDLIMAGE_TIF": "OFF", "SDLIMAGE_WEBP": "OFF",
    "SDLIMAGE_SAMPLES": "OFF", "SDLIMAGE_TESTS": "OFF",
}
REQUIRED_SDL_FEATURES = (
    "SDL_VIDEO_DRIVER_X11", "SDL_VIDEO_DRIVER_WAYLAND", "SDL_VIDEO_VULKAN",
    "SDL_AUDIO_DRIVER_ALSA", "SDL_AUDIO_DRIVER_PULSEAUDIO", "SDL_AUDIO_DRIVER_PIPEWIRE",
)


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def build(args):
    work = args.work_dir.resolve()
    sources = {name: source.resolve(strict=True) for name, source in
               (("SDL3", args.sdl3_source), ("SDL3_image", args.sdl3_image_source))}
    if work.exists() and (not work.is_dir() or any(work.iterdir())):
        raise ValueError("work directory must be empty or absent")
    for name, source in sources.items():
        if source == work or work in source.parents or source in work.parents:
            raise ValueError("source checkouts and work directory must be separate")
        actual = subprocess.check_output([*GIT, "-C", str(source), "rev-parse", "HEAD"],
                                         text=True).strip()
        if actual != PINS[name]:
            raise ValueError(f"{name}: expected {PINS[name]}, got {actual}")

    work.mkdir(parents=True, exist_ok=True)
    prefix = work / "install"
    bits, triplet, architecture = (("32", "i386-linux-gnu", "i686")
                                   if args.architecture == "i686"
                                   else ("64", "x86_64-linux-gnu", "x86_64"))
    env = dict(os.environ, PKG_CONFIG_LIBDIR=f"/usr/lib/{triplet}/pkgconfig:/usr/share/pkgconfig")
    env.pop("PKG_CONFIG_PATH", None)
    manifest = {"architecture": args.architecture, "sources": {}, "commands": []}
    manifest_path = work / "manifest.json"

    def save():
        manifest_path.write_text(json.dumps(manifest, indent=2) + "\n")

    def run(command, log):
        with (work / log).open("wb") as output:
            result = subprocess.run(command, stdout=output, stderr=subprocess.STDOUT, env=env)
        manifest["commands"].append({"argv": command, "exit_code": result.returncode, "log": log})
        save()
        result.check_returncode()

    flags = f"-m{bits} -g -fno-omit-frame-pointer"
    for name, options in (("SDL3", SDL_OPTIONS), ("SDL3_image", IMAGE_OPTIONS)):
        source = work / f"{name}-source"
        source.mkdir()
        archive = work / f"{name}.tar"
        with archive.open("wb") as output:
            subprocess.run([*GIT, "-C", str(sources[name]), "archive", PINS[name]],
                           stdout=output, check=True)
        manifest["sources"][name] = {"commit": PINS[name], "archive_sha256": sha256(archive)}
        run(["tar", "--extract", "--file", str(archive), "--directory", str(source),
             "--no-same-owner", "--no-same-permissions"], f"{name}-extract.log")
        directory = work / f"{name}-build"
        run(["cmake", "-S", str(source), "-B", str(directory), "-G", "Ninja",
             "-DCMAKE_BUILD_TYPE=RelWithDebInfo", "-DCMAKE_INSTALL_LIBDIR=lib",
             f"-DCMAKE_INSTALL_PREFIX={prefix}", f"-DCMAKE_PREFIX_PATH={prefix}",
             f"-DCMAKE_C_FLAGS={flags}", f"-DCMAKE_CXX_FLAGS={flags}",
             *(f"-D{key}={value}" for key, value in options.items())], f"{name}-configure.log")
        if name == "SDL3":
            config = next(directory.glob("include-config-*/build_config/SDL_build_config.h"))
            features = set(re.findall(r"^#define (\w+) 1$", config.read_text(), re.MULTILINE))
            missing = set(REQUIRED_SDL_FEATURES) - features
            if missing or "SDL_AUDIO_DRIVER_SNDIO" in features:
                raise ValueError(f"unexpected SDL3 features, missing={sorted(missing)}, "
                                 f"sndio={'SDL_AUDIO_DRIVER_SNDIO' in features}")
        run(["cmake", "--build", str(directory), "--parallel", str(args.jobs)], f"{name}-build.log")
        run(["cmake", "--install", str(directory)], f"{name}-install.log")
        notice = prefix / "share" / "licenses" / name / "LICENSE.txt"
        if not notice.is_file():
            raise ValueError(f"missing installed license: {notice}")

    stb = (work / "SDL3_image-source" / "src" / "stb_image.h").read_text()
    license_text = stb.rsplit("ALTERNATIVE A - MIT License", 1)[1]
    license_text = license_text.partition("ALTERNATIVE B - Public Domain")[0]
    (prefix / "share/licenses/SDL3_image/stb_image.LICENSE").write_text(
        license_text.strip().rstrip("-").rstrip() + "\n")

    manifest["libraries"] = {}
    for name, pkg in (("SDL3", "sdl3"), ("SDL3_image", "sdl3-image")):
        file = (prefix / "lib" / f"lib{name}.so.0").resolve(strict=True)
        if elf_architecture(file) != ELF_ARCHITECTURES[architecture]:
            raise ValueError(f"wrong ELF architecture: {file}")
        if not re.search(r"\s\.debug_info\s", readelf(file, "--section-headers")):
            raise ValueError(f"missing DWARF: {file}")
        if not (prefix / "lib/pkgconfig" / f"{pkg}.pc").is_file():
            raise ValueError(f"missing pkg-config file for {pkg}")
        manifest["libraries"][file.name] = sha256(file)
    save()
    print(prefix)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdl3-source", type=Path, required=True)
    parser.add_argument("--sdl3-image-source", type=Path, required=True)
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--architecture", choices=("amd64", "i686"), required=True)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    try:
        build(args)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"{exc}\n")


if __name__ == "__main__":
    main()
