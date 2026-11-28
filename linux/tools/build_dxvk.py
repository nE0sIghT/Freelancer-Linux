#!/usr/bin/env python3
"""Build the pinned native D3D8 dependency from an existing Git checkout.

Only committed source is archived; the input checkout is never modified.
No network access or Git maintenance is performed by this script.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess


PINS = {
    ".": "9e57fa0b2c5b495ba1c890017d659935e5f1df65",
    "include/native/directx": "9df86f2341616ef1888ae59919feaa6d4fad693d",
    "include/spirv": "04f10f650d514df88b76d25e83db360142c7b174",
    "include/vulkan": "6802bb4733b63ed5efd3adb308a6c885ef180ea1",
    "subprojects/dxbc-spirv": "6196cc6c62b7b04acb4f3e713ff3bb1a7e7950fd",
    "subprojects/dxbc-spirv/submodules/spirv_headers":
        "c8ad050fcb29e42a2f57d9f59e97488f465c436d",
    "subprojects/libdisplay-info": "e31831929007a7b46c4150a43597a2ba73d0db76",
}
GIT = ["git", "-c", "gc.auto=0", "-c", "maintenance.auto=false"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, type=Path,
                        help="DXVK Git checkout with initialized pinned submodules")
    parser.add_argument("--work-dir", required=True, type=Path,
                        help="new, empty build destination; never reuses source")
    parser.add_argument("--sdl3-root", type=Path,
                        help="SDL3 install prefix for the target architecture")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--arch", choices=("i686", "amd64"), default="i686")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    source = args.source.resolve(strict=True)
    work = args.work_dir.resolve()
    if work == source or source in work.parents or work in source.parents:
        parser.error("source checkout and build destination must be separate trees")
    if work.exists() and any(work.iterdir()):
        parser.error("--work-dir must be empty or absent")

    env = os.environ.copy()
    # These also apply to Meson's read-only `git describe` fallback.
    count = int(env.get("GIT_CONFIG_COUNT", "0"))
    for key, value in (("gc.auto", "0"), ("maintenance.auto", "false")):
        env[f"GIT_CONFIG_KEY_{count}"] = key
        env[f"GIT_CONFIG_VALUE_{count}"] = value
        count += 1
    env["GIT_CONFIG_COUNT"] = str(count)
    if args.arch == "i686":
        triplet, cpu_family, cpu, bits = "i386-linux-gnu", "x86", "i686", 32
        elf_class, machine = 1, 3
    else:
        triplet, cpu_family, cpu, bits = "x86_64-linux-gnu", "x86_64", "x86_64", 64
        elf_class, machine = 2, 62
    env["PKG_CONFIG_LIBDIR"] = f"/usr/lib/{triplet}/pkgconfig:/usr/share/pkgconfig"
    # Resolve SDL development packages for the selected target.
    env.pop("PKG_CONFIG_PATH", None)
    if args.sdl3_root:
        sdl3_pc = args.sdl3_root.resolve() / "lib" / "pkgconfig"
        if not (sdl3_pc / "sdl3.pc").is_file():
            parser.error(f"missing SDL3 pkg-config input: {sdl3_pc / 'sdl3.pc'}")
        env["PKG_CONFIG_LIBDIR"] = f"{sdl3_pc}:{env['PKG_CONFIG_LIBDIR']}"
    for relative, expected in PINS.items():
        actual = subprocess.check_output(
            GIT + ["-C", str(source / relative), "rev-parse", "HEAD"],
            text=True, env=env).strip()
        if actual != expected:
            parser.error(f"{relative}: expected {expected}, got {actual}")

    work.mkdir(parents=True, exist_ok=True)
    extracted = work / "source"
    extracted.mkdir()
    manifest = {"pins": [], "commands": [], "architecture": args.arch,
                "debug_symbols": True, "frame_pointers": True}
    if args.sdl3_root:
        manifest["sdl3_pc_sha256"] = hashlib.sha256((sdl3_pc / "sdl3.pc").read_bytes()).hexdigest()

    def run(command, log):
        with (work / log).open("wb") as output:
            result = subprocess.run(command, stdout=output,
                                    stderr=subprocess.STDOUT, env=env)
        manifest["commands"].append({"argv": command, "exit_code": result.returncode,
                                     "log": log})
        (work / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        result.check_returncode()

    for index, (relative, commit) in enumerate(PINS.items()):
        archive = work / f"source-{index}.tar"
        with archive.open("wb") as output:
            subprocess.run(GIT + ["-C", str(source / relative), "archive", commit],
                           stdout=output, env=env, check=True)
        manifest["pins"].append({"path": relative, "commit": commit,
                                 "archive_sha256": hashlib.sha256(
                                     archive.read_bytes()).hexdigest()})
        destination = extracted / relative
        destination.mkdir(parents=True, exist_ok=True)
        run(["tar", "--extract", "--file", str(archive),
             "--directory", str(destination),
             "--no-same-owner", "--no-same-permissions"], f"extract-{index}.log")

    patches = Path(__file__).resolve().parents[1] / "patches" / "dxvk"
    manifest["patches"] = []
    for name in ("d3d9-factory-reference.patch", "native-shared-runtime.patch",
                 "sdl3-live-fullscreen-mode.patch", "quiet-default-render-states.patch"):
        patch = patches / name
        manifest["patches"].append({"name": name, "sha256": hashlib.sha256(
            patch.read_bytes()).hexdigest()})
        run(["patch", "--batch", "--fuzz=0", "--strip=1",
             "--directory", str(extracted), "--input", str(patch)], name + ".log")
    # Preserve original notices and identify the locally altered source build.
    (extracted / "FREELANCER-PATCHES.txt").write_text(
        (patches / "README.txt").read_text())

    cross = work / f"{args.arch}.ini"
    cross.write_text(f"""[binaries]
c = 'gcc'
cpp = 'g++'
pkgconfig = 'pkg-config'

[host_machine]
system = 'linux'
cpu_family = '{cpu_family}'
cpu = '{cpu}'
endian = 'little'

[properties]
needs_exe_wrapper = false

[built-in options]
c_args = ['-m{bits}', '-g', '-fno-omit-frame-pointer']
cpp_args = ['-m{bits}', '-g', '-fno-omit-frame-pointer']
c_link_args = ['-m{bits}']
cpp_link_args = ['-m{bits}']
""")
    run(["gcc", "--version"], "compiler.log")
    run(["meson", "--version"], "meson.log")
    run(["pkg-config", "--modversion", "sdl3"], "sdl3-version.log")
    run(["meson", "setup", str(work / "build"), str(extracted),
         "--cross-file", str(cross), "--prefix", str(work / "install"),
         "--libdir", "lib", "--buildtype", "release", "--wrap-mode=nodownload",
         "-Ddebug=true", "-Dstrip=false", "-Denable_d3d8=true", "-Denable_d3d9=true", "-Denable_d3d10=false",
         "-Denable_d3d11=false", "-Denable_dxgi=false", "-Dnative_sdl3=enabled",
         "-Dnative_sdl2=disabled", "-Dnative_xcb=disabled", "-Dnative_wayland=disabled",
         "-Dnative_glfw=disabled"], "configure.log")
    run(["meson", "compile", "-C", str(work / "build"), "-j", str(args.jobs)],
        "build.log")
    run(["meson", "install", "-C", str(work / "build")], "install.log")
    manifest["libraries"] = {}
    for name in ("d3d8", "d3d9"):
        library = (work / "install" / "lib" / f"libdxvk_{name}.so").resolve(strict=True)
        data = library.read_bytes()
        if (data[:6] != b"\x7fELF" + bytes((elf_class, 1)) or
                int.from_bytes(data[18:20], "little") != machine):
            raise RuntimeError(f"not an {args.arch} ELF{bits} dependency: {library}")
        manifest["libraries"][str(library)] = hashlib.sha256(data).hexdigest()
    (work / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Native {args.arch} DXVK installed in {work / 'install'}")


if __name__ == "__main__":
    main()
