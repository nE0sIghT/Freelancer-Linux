# Freelancer Decomp for Linux

A native Linux port of the reverse-engineered **Freelancer** (2003) client and
engine. The main build targets **i686** (32-bit). The **amd64** build is
experimental. GitHub Actions packages it as
`Freelancer-Linux-amd64-experimental.AppImage`.

You need your own copy of Freelancer for the game data.

[Русский](README.ru.md) · [Documentation](docs/README.md)

## Run with AppImage

Use a Vulkan-compatible driver with 32-bit Vulkan support for the i686 build.
Import the game from its original ISO or a mounted disc. The installer requires
Python 3, libarchive, libunshield and GNU UnRTF. The license dialog uses
Zenity.

```sh
chmod +x Freelancer-Linux-i686.AppImage
./Freelancer-Linux-i686.AppImage --install-data /path/to/Freelancer.iso
./Freelancer-Linux-i686.AppImage
```

For an existing installation, pass `--data /path/to/game/DATA`.

On GNOME Wayland, install the libdecor GTK plugin for the game's architecture
to get desktop-style window borders. On Debian 13, the i686 package is
`libdecor-0-plugin-1-gtk:i386`.

## Build from source

Install CMake 3.27+, Ninja, Clang, multilib C/C++, pkg-config, Python 3, LLVM
RC/LLD, MinGW resource headers and Zenity. Install the **i386** development
packages for SDL3, SDL3_image, Expat, FreeType, Fontconfig, mpg123 and FFmpeg
(`libavformat`, `libavcodec`, `libavutil`, `libswscale`, `libswresample`).

[Build native DXVK](docs/building-linux.md#build-dxvk), then build the client
with CMake.

```sh
dxvk_lib="$PWD/build/dxvk-native-i686/install/lib"
cmake --preset linux-core -DBUILD_TESTING=OFF \
  -DFL_DXVK_D3D8_LIBRARY="$dxvk_lib/libdxvk_d3d8.so"
cmake --build --preset linux-core --parallel
```

See the [Linux build guide](docs/building-linux.md) for source-build launch,
game data setup and developer checks.

## Credits

- Giperion — author of [Freelancer Decomp][original], the upstream project
  this port was forked from.
- [Mike Kozlov (Maclay74)][maclay74] — portable replacements for assembly code.
- [Ray Hague (darkoned12000)][darkoned12000] — Linux platform and build work.
- [Rik Schreurs (Cellcote)][cellcote] — build improvements and amd64
  adaptations.

## License

[The Unlicense](LICENSE). Third-party components retain their own licenses.

## Support this port

- BTC — `bc1q3qmyy5wx8antx2e44lrr4fv9h3z8hs4x7jlnat`
- EVM — `0x6b513f6853003726502ec258351fcf6b82336d49`
- [Boosty](https://boosty.to/ne0sight/donate)

[original]: https://github.com/FreelancerDecomp/Freelancer-Decomp
[maclay74]: https://github.com/Maclay74/freelancer-remaster
[darkoned12000]: https://github.com/darkoned12000/Freelancer-Native-Linux
[cellcote]: https://github.com/Cellcote/Freelancer-Decomp
