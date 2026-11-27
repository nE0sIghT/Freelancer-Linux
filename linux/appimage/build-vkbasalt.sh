#!/usr/bin/env bash
set -euo pipefail
arch=$1
out=$2
vulkan_headers=$3
spirv_headers=$4
case "$arch" in
  i686) arch_flags=-m32; triplet=i386-linux-gnu ;;
  amd64) arch_flags=-m64; triplet=x86_64-linux-gnu ;;
  *) exit 2 ;;
esac
pin=4f97f09ffe91900e6ca136cc26cf7966f8f6970d
archive_hash=07bad26a0a432cb110c95cb3c4d11efceb4dd9e60f3c086ab92256e79d7696bc
mkdir -p "$out"
out=$(cd "$out" && pwd)
archive="$out/source.tar.gz"
if [ ! -f "$archive" ]; then
  curl --fail --location --retry 2 "https://codeload.github.com/DadSchoorse/vkBasalt/tar.gz/$pin" -o "$archive"
fi
printf '%s  %s\n' "$archive_hash" "$archive" | sha256sum --check --status
if [ ! -d "$out/source" ]; then
  mkdir "$out/source"
  tar -xzf "$archive" --strip-components=1 -C "$out/source"
fi
export CC=${CC:-gcc} CXX=${CXX:-g++}
export CFLAGS="$arch_flags" CXXFLAGS="$arch_flags -I$vulkan_headers -I$spirv_headers" LDFLAGS="$arch_flags"
export PKG_CONFIG_LIBDIR="/usr/lib/$triplet/pkgconfig:/usr/share/pkgconfig"
options=(--prefix="$out/install" --libdir=lib --buildtype=release)
if [ -f "$out/build/build.ninja" ]; then
  meson setup --reconfigure "$out/build" "$out/source" "${options[@]}"
else
  meson setup "$out/build" "$out/source" "${options[@]}"
fi
ninja -C "$out/build" -j"${JOBS:-4}"
meson install -C "$out/build"
notices="$out/install/share/licenses/vkbasalt"
mkdir -p "$notices"
cp "$out/source/LICENSE" "$notices/LICENSE"
cp "$out/source/src/reshade/LICENSE.md" "$notices/ReShade-LICENSE.md"
# Preserve all embedded AMD/SMAA/stb notices together with the exact source.
cp "$archive" "$notices/source.tar.gz"
printf 'vkBasalt https://github.com/DadSchoorse/vkBasalt/tree/%s\nArchive SHA256 %s\n' "$pin" "$archive_hash" > "$notices/SOURCE.txt"
