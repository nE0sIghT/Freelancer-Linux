#!/usr/bin/env bash
set -euo pipefail

arch=$1
artifact=$2
commit=$3
case "$arch" in
    i686) preset=linux-core; triplet=i386-linux-gnu ;;
    amd64) preset=linux-core-x64; triplet=x86_64-linux-gnu ;;
    *) exit 2 ;;
esac

src=$(cd -- "$(dirname -- "$0")/../.." && pwd)
work=$PWD
jobs=$(nproc)
git_config=(-c gc.auto=0 -c maintenance.auto=false)
checkout() {
    git "${git_config[@]}" init -q "$3"
    git "${git_config[@]}" -C "$3" fetch --depth 1 "$1" "$2"
    git "${git_config[@]}" -C "$3" checkout --detach FETCH_HEAD
}

checkout https://github.com/libsdl-org/SDL.git \
    877399b2b2cf21e67554ed9046410f268ce1d1b2 sdl-source
checkout https://github.com/libsdl-org/SDL_image.git \
    11154afb7855293159588b245b446a4ef09e574f sdl-image-source
checkout https://github.com/FFmpeg/FFmpeg.git \
    3a0867c2bfda4a4d4309ca1a8cbdc6175e67f587 ffmpeg-source
checkout https://github.com/doitsujin/dxvk.git \
    9e57fa0b2c5b495ba1c890017d659935e5f1df65 dxvk-source
git "${git_config[@]}" -C dxvk-source submodule update --init --recursive --depth 1

tools="$src/linux/tools"
bash "$src/linux/appimage/build-libdecor.sh" "$arch" "$work/libdecor"
bash "$src/linux/appimage/stage-atspi.sh" "$arch" "$work/atspi"
if ! python3 "$tools/build_sdl3.py" --architecture "$arch" --jobs "$jobs" \
    --sdl3-source sdl-source --sdl3-image-source sdl-image-source --work-dir sdl; then
    tail -n 40 sdl/*.log
    exit 1
fi
if ! python3 "$tools/build_ffmpeg.py" --architecture "$arch" --jobs "$jobs" \
    --source ffmpeg-source --work-dir ffmpeg; then
    tail -n 40 ffmpeg/*.log
    exit 1
fi
if ! python3 "$tools/build_dxvk.py" --arch "$arch" --jobs "$jobs" \
    --source dxvk-source --sdl3-root sdl/install --work-dir dxvk; then
    tail -n 40 dxvk/*.log
    exit 1
fi

bash "$src/linux/appimage/build-vkbasalt.sh" "$arch" "$work/vkbasalt" \
    "$work/dxvk/source/include/vulkan/include" "$work/dxvk/source/include/spirv/include"

cd "$src"
cmake --preset "$preset" -B "$work/client" -DBUILD_TESTING=OFF \
    -DCMAKE_C_COMPILER=clang-19 -DCMAKE_CXX_COMPILER=clang++-19 \
    -DFL_FFMPEG_ROOT="$work/ffmpeg/install" \
    -DFL_DXVK_D3D8_LIBRARY="$work/dxvk/install/lib/libdxvk_d3d8.so" \
    -DFL_PKG_CONFIG_LIBDIR="$work/sdl/install/lib/pkgconfig:/usr/lib/$triplet/pkgconfig:/usr/share/pkgconfig"
cmake --build "$work/client" --target appimage-payload --parallel "$jobs"
cmake --install "$work/client" --component appimage --prefix "$work/client-install"
cd "$work"

python3 "$tools/bookworm_appimage_inputs.py" --architecture "$arch" \
    --sdl sdl/install --ffmpeg ffmpeg/install --dxvk dxvk/install \
    --dxvk-source dxvk/source --libdecor libdecor/install \
    --atspi atspi/install --vkbasalt vkbasalt/install > dependencies.json
allowlist="$src/linux/appimage/bookworm-host-libraries.txt"
python3 "$tools/stage_appimage.py" --architecture "$arch" \
    --project-install client-install --output stage --debug-output symbols --source-sha "$commit" \
    --dependencies dependencies.json --host-allowlist "$allowlist" \
    --max-glibc-version 2.36
APPIMAGE_EXTRACT_AND_RUN=1 python3 "$tools/build_appimage.py" \
    --architecture "$arch" --stage stage --appimagetool appimagetool \
    --runtime runtime --icon "$src/linux/appimage/icon.png" \
    --output "output/$artifact.AppImage" \
    --host-allowlist "$allowlist" --max-glibc-version 2.36
APPIMAGE_EXTRACT_AND_RUN=1 "output/$artifact.AppImage" --version
python3 - <<'PY'
import json
from pathlib import Path

symbols = json.loads(Path("symbols/SYMBOLS.json").read_text())
if "freelancer" not in symbols["files"]:
    raise SystemExit("freelancer is missing from the debug symbol archive")
PY
tar -C symbols -czf "output/$artifact-symbols.tar.gz" .
