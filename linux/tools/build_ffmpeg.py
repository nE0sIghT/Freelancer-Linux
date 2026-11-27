#!/usr/bin/env python3
"""Build the pinned minimal FFmpeg shared runtime from an existing checkout.

The regular project build uses distribution FFmpeg libraries. This builder is
for self-contained release artifacts: it archives an exact source commit into
a separate work tree, enables only Freelancer's ASF/WMV/WMA playback surface,
and installs replaceable shared libraries plus the upstream LGPL notice.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess


PIN = "3a0867c2bfda4a4d4309ca1a8cbdc6175e67f587"  # n7.1.5
GIT = ["git", "-c", "gc.auto=0", "-c", "maintenance.auto=false"]
LIBRARIES = ("avformat", "avcodec", "avutil", "swscale", "swresample")
SYSTEM_RUNTIME_LIBRARIES = {
    "libc.so.6", "libm.so.6", "libpthread.so.0", "libdl.so.2",
    "librt.so.1", "libgcc_s.so.1",
}


def file_sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, type=Path,
                        help="FFmpeg Git checkout at the pinned commit")
    parser.add_argument("--work-dir", required=True, type=Path,
                        help="new, empty build destination")
    parser.add_argument("--architecture", choices=("i686", "amd64"), default="i686")
    parser.add_argument("--jobs", type=int, default=4)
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
    count = int(env.get("GIT_CONFIG_COUNT", "0"))
    for key, value in (("gc.auto", "0"), ("maintenance.auto", "false")):
        env[f"GIT_CONFIG_KEY_{count}"] = key
        env[f"GIT_CONFIG_VALUE_{count}"] = value
        count += 1
    env["GIT_CONFIG_COUNT"] = str(count)
    actual = subprocess.check_output(
        GIT + ["-C", str(source), "rev-parse", "HEAD"], text=True, env=env).strip()
    if actual != PIN:
        parser.error(f"expected FFmpeg {PIN}, got {actual}")

    work.mkdir(parents=True, exist_ok=True)
    extracted = work / "source"
    extracted.mkdir()
    archive = work / "source.tar"
    with archive.open("wb") as output:
        subprocess.run(GIT + ["-C", str(source), "archive", PIN],
                       stdout=output, env=env, check=True)
    install = work / "install"
    bits = "-m32" if args.architecture == "i686" else "-m64"
    ff_arch = "x86_32" if args.architecture == "i686" else "x86_64"
    cpu = "i686" if args.architecture == "i686" else "x86-64"
    configure = [
        str(extracted / "configure"),
        f"--prefix={install}", f"--libdir={install / 'lib'}",
        f"--shlibdir={install / 'lib'}", f"--incdir={install / 'include'}",
        "--target-os=linux", f"--arch={ff_arch}", f"--cpu={cpu}",
        "--cc=gcc", "--cxx=g++", f"--extra-cflags={bits} -g -fno-omit-frame-pointer",
        f"--extra-ldflags={bits}", "--enable-shared", "--disable-static",
        "--enable-debug=3", "--disable-stripping",
        "--disable-programs", "--disable-doc", "--disable-network",
        "--disable-avdevice", "--disable-avfilter", "--disable-postproc",
        "--disable-autodetect", "--disable-everything", "--disable-hwaccels",
        "--disable-libdrm", "--disable-vaapi", "--disable-vdpau",
        "--disable-vulkan", "--disable-xlib", "--enable-pthreads",
        "--enable-avcodec", "--enable-avformat", "--enable-avutil",
        "--enable-swscale", "--enable-swresample", "--enable-protocol=file",
        "--enable-demuxer=asf", "--enable-muxer=asf",
        "--enable-decoder=wmv1,wmv2,wmv3,wmav1,wmav2,wmapro,wmavoice",
    ]
    manifest = {
        "source": {"commit": PIN, "tag": "n7.1.5",
                   "archive_sha256": file_sha256(archive)},
        "architecture": args.architecture,
        "configuration": configure[1:],
        "commands": [],
        "debug_symbols": True,
        "frame_pointers": True,
        "shared_only": True,
    }

    def run(command, log, cwd=None):
        with (work / log).open("wb") as output:
            result = subprocess.run(command, cwd=cwd, stdout=output,
                                    stderr=subprocess.STDOUT, env=env)
        manifest["commands"].append({"argv": command, "cwd": str(cwd or work),
                                     "exit_code": result.returncode, "log": log})
        (work / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        result.check_returncode()

    run(["tar", "--extract", "--file", str(archive), "--directory", str(extracted),
         "--no-same-owner", "--no-same-permissions"], "extract.log")
    run(["gcc", "--version"], "compiler.log")
    run(configure, "configure.log", work)
    run(["make", "-C", str(work), "-j", str(args.jobs)], "build.log")
    run(["make", "-C", str(work), "install"], "install.log")

    license_dir = install / "share" / "licenses" / "ffmpeg"
    license_dir.mkdir(parents=True, exist_ok=True)
    license_file = extracted / "COPYING.LGPLv2.1"
    (license_dir / license_file.name).write_bytes(license_file.read_bytes())
    manifest["libraries"] = {}
    expected_class = 1 if args.architecture == "i686" else 2
    expected_machine = b"\x03\x00" if args.architecture == "i686" else b"\x3e\x00"
    for name in LIBRARIES:
        candidates = sorted((install / "lib").glob(f"lib{name}.so.*"))
        candidates = [path for path in candidates if not path.is_symlink()]
        if len(candidates) != 1:
            raise RuntimeError(f"expected one versioned lib{name}, got {candidates}")
        data = candidates[0].read_bytes()
        if data[:4] != b"\x7fELF" or data[4] != expected_class or data[18:20] != expected_machine:
            raise RuntimeError(f"wrong ELF architecture: {candidates[0]}")
        sections = subprocess.check_output(["readelf", "-SW", str(candidates[0])], text=True)
        if (".debug_info" not in sections or ".debug_line" not in sections or
                ".symtab" not in sections):
            raise RuntimeError(f"debug information missing: {candidates[0]}")
        notes = subprocess.check_output(
            ["readelf", "-n", str(candidates[0])], text=True)
        if "Build ID:" not in notes:
            raise RuntimeError(f"build ID missing: {candidates[0]}")
        manifest["libraries"][candidates[0].name] = file_sha256(candidates[0])

    installed_families = {
        path.name.split(".so", 1)[0].removeprefix("lib")
        for path in (install / "lib").glob("lib*.so*")
    }
    unexpected = sorted(installed_families - set(LIBRARIES))
    missing = sorted(set(LIBRARIES) - installed_families)
    if unexpected or missing:
        raise RuntimeError(
            f"unexpected shared-library set: missing={missing}, extra={unexpected}")

    closure = {}
    runtime_env = env.copy()
    runtime_env["LD_LIBRARY_PATH"] = str(install / "lib")
    for filename in manifest["libraries"]:
        library = install / "lib" / filename
        output = subprocess.check_output(
            ["ldd", str(library)], text=True, env=runtime_env)
        closure[filename] = output.splitlines()
        for line in output.splitlines():
            stripped = line.strip()
            if not stripped or stripped.startswith(("linux-gate.so", "linux-vdso.so")):
                continue
            if "=> not found" in stripped:
                raise RuntimeError(f"unresolved runtime dependency: {stripped}")
            soname = stripped.split()[0]
            if soname.startswith("libav") or soname.startswith("libsw"):
                resolved = stripped.split("=>", 1)[1].strip().split()[0]
                if not Path(resolved).is_relative_to(install):
                    raise RuntimeError(
                        f"FFmpeg dependency escaped bundle: {stripped}")
            elif soname not in SYSTEM_RUNTIME_LIBRARIES and not stripped.startswith("/"):
                raise RuntimeError(f"unexpected external runtime dependency: {stripped}")
    manifest["runtime_closure"] = closure
    manifest["license"] = {
        "path": str((license_dir / license_file.name).relative_to(install)),
        "sha256": file_sha256(license_dir / license_file.name),
    }
    (work / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Minimal {args.architecture} FFmpeg installed in {install}")


if __name__ == "__main__":
    main()
