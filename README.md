# Freelancer for Linux

A native Linux port of [Freelancer-Decomp][original], an open-source project
released under [The Unlicense](LICENSE). The main build targets **i686**
(32-bit). The **amd64** build is experimental.

You need your own copy of Freelancer for the game data.

[Русский](README.ru.md) · [Documentation](docs/README.md)

## Run with AppImage

Download `Freelancer-Linux-i686.AppImage` for regular play. It requires a
Vulkan driver with 32-bit support. The release also includes
`Freelancer-Linux-amd64-experimental.AppImage` for 64-bit testing.
[GitHub Releases](https://github.com/nE0sIghT/Freelancer-Linux/releases).

```sh
chmod +x Freelancer-Linux-i686.AppImage
./Freelancer-Linux-i686.AppImage
```

In the launcher, choose **Install game data from ISO…** or use **Browse…**
to select your existing `DATA` directory. Choose your language and display
settings, then start the game. See the [game data setup guide](docs/building-linux.md#prepare-game-data-and-launch)
for installer dependencies and command-line options.

## Screenshots

<img src="docs/screenshots/main.png" alt="Freelancer main menu" width="49%"> <img src="docs/screenshots/fly.png" alt="Flying past a planet" width="49%">

<img src="docs/screenshots/launcher.png" alt="Freelancer for Linux launcher settings" width="320">

## Key features

- **Native Linux client and engine:** ELF binaries, SDL3 window/input and
  Vulkan rendering through native DXVK, without Wine or retail game DLLs.
- **Desktop launcher.** Import game data from an original ISO, then choose
  the language, resolution, window mode, MSAA, anisotropic filtering, VSync
  and frame limit.
- **Widescreen and ultrawide support.** The camera and HUD adapt to the
  display, resolution can change in-game, and side bars preserve the
  framing of in-engine cutscenes on ultrawide screens.
- **Optional HD components.** Download the HD Edition 0.7.1 graphics pack from
  the launcher. HQ music, HD movies, the Gas Miner menu scene fix,
  draw-distance data and English text corrections are separate choices.
  Disabled components stay cached for reuse
  and can be deleted from the launcher. Game assets live outside the AppImage.
- **Native postprocessing.** Apply the adapted HD Edition shader preset with
  vkBasalt and adjust individual effects, including bloom and CAS sharpening.
- **Draw distance and detail.** The launcher exposes separate flplusplus-based
  controls for draw distance and level of detail.
- **Optional FLSharp improvements.** Enable waypoint labels, reputation
  requirements, clipboard shortcuts, group and trade-request cursor colors,
  improved audio previews, player ship lights, mounted weapon animations,
  and multi-barrel muzzle flashes and firing sounds.
  [All FLSharp options](docs/hd_edition.md#flsharp).
- **English and Russian data:** resource text is loaded as data; the optional
  HD main intro retains the original Russian audio for Russian installations.
- **Engine and usability fixes.** Frame-time-aware camera motion, smoother
  stereo audio, and fixes to HUD text layout and navigation.
- **LAN multiplayer and dedicated Linux server.** Join a server from the game
  or host one without a graphical interface using `flserverd`.
  [Dedicated server guide](docs/building-linux.md#dedicated-server).
- **AppImage distribution.** Includes game runtime dependencies and window
  decorations on GNOME Wayland.

See the [HD feature guide](docs/hd_edition.md) for sources and attribution.

## Build from source

Install CMake 3.27+, Ninja, Clang, multilib C/C++, pkg-config, Python 3, LLVM
RC/LLD, MinGW resource headers and Zenity. Install the **i386** development
packages for SDL3, SDL3_image, GTK3, Expat, FreeType, Fontconfig, mpg123 and FFmpeg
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

- Giperion — author of [Freelancer-Decomp][original], the upstream project
  this port was forked from.
- [Mike Kozlov (Maclay74)][maclay74] — portable replacements for assembly code.
- [Ray Hague (darkoned12000)][darkoned12000] — Linux platform and build work.
- [Rik Schreurs (Cellcote)][cellcote] — build improvements and amd64
  adaptations.
- [Freelancer: HD Edition contributors](https://github.com/FLHDE/freelancer-hd-edition)
  — optional HD assets and upstream fixes.
- [BC46 (FLSharp)](https://github.com/BC46/FLSharp) and
  [Callum McGing and contributors (flplusplus)](https://github.com/TheStarport/flplusplus)
  — features adapted for the native client. [Sources and attribution](docs/hd_edition.md).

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
