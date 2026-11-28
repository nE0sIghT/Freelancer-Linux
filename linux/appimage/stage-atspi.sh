#!/usr/bin/env bash
set -euo pipefail

case "$1" in
    i686)
        deb_arch=i386
        hashes=(543117a2fb8b85b1a43a36b04a01290c2bcf8ddd05eb96da4437396be368a7d7
                97d8533c0c9612f74a48565d972abab49f790b0ef2db94f9c89deee204ffe0d6
                d106e88187f96229f9a899bbe3f638e48d077223c2c98434c1988fc6b7032fd5)
        ;;
    amd64)
        deb_arch=amd64
        hashes=(d49439b6a7fd7006d0cd5067079710dae18d3b516511deccb9b845047d062606
                5f16c86572b47b2ba4f218672f53e7c299a1bb068db1ea3a3bdec51e4fced730
                99d20c0e2a37acd5aaff086daf2ff2792fff347322b3906717e61454d357ae67)
        ;;
    *) exit 2 ;;
esac

work=$2
version=2.56.2-1+deb13u1~bpo12+1
mirror=https://deb.debian.org/debian/pool/main/a/at-spi2-core
packages=(libatk1.0-0 libatk-bridge2.0-0 libatspi2.0-0)
mkdir -p "$work"
cd "$work"
for i in "${!packages[@]}"; do
    archive="${packages[i]}_${version}_${deb_arch}.deb"
    if [ ! -f "$archive" ]; then
        curl --fail --location --retry 3 --output "$archive.tmp" "$mirror/$archive"
        mv "$archive.tmp" "$archive"
    fi
    printf '%s  %s\n' "${hashes[i]}" "$archive" | sha256sum --check
    dpkg-deb --extract "$archive" install
done
printf '%s\n' "AT-SPI from Debian Bookworm backports: $version" \
    "$mirror/at-spi2-core_$version.dsc" \
    "$mirror/at-spi2-core_2.56.2.orig.tar.xz" \
    "$mirror/at-spi2-core_$version.debian.tar.xz" > install/SOURCE.txt
