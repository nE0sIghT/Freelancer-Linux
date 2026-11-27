#!/usr/bin/env bash
set -euo pipefail

arch=$1
work=$2
case "$arch" in
    i686) triplet=i386-linux-gnu; cpu=i686; family=x86; flags="-m32" ;;
    amd64) triplet=x86_64-linux-gnu; cpu=x86_64; family=x86_64; flags="-m64" ;;
    *) exit 2 ;;
esac

mkdir -p "$work"
cd "$work"
work=$PWD
archive=libdecor-0_0.2.2.orig.tar.gz
if [ ! -f "$archive" ]; then
    curl --fail --location --retry 3 --output "$archive.tmp" \
      "https://deb.debian.org/debian/pool/main/libd/libdecor-0/$archive"
    mv "$archive.tmp" "$archive"
fi
printf '%s  %s\n' 40a1d8be07d8b1f66e8fb98a1f4a84549ca6bf992407198a5055952be80a8525 \
    "$archive" | sha256sum --check
mkdir -p source
tar -xzf "$archive" -C source --strip-components=1

cat > cross.ini <<EOF
[binaries]
c = '${CC:-cc}'
pkgconfig = 'pkg-config'

[built-in options]
c_args = ['$flags']
c_link_args = ['$flags']
pkg_config_path = []

[properties]
pkg_config_libdir = ['/usr/lib/$triplet/pkgconfig', '/usr/share/pkgconfig']

[host_machine]
system = 'linux'
cpu_family = '$family'
cpu = '$cpu'
endian = 'little'
EOF

meson setup build source --cross-file cross.ini --prefix "$work/install" \
    --libdir lib --buildtype release -Ddemo=false -Dgtk=enabled
meson compile -C build
meson install -C build
install -Dm644 source/LICENSE install/share/licenses/libdecor/LICENSE
