# Freelancer Decomp for Linux

A Linux port of the reverse-engineered **Freelancer** (2003) game client and engine.
Our goal is a fully functional native Linux build and runtime, adapted for **amd64**.

You need your own copy of Freelancer: the game data (`DATA`) is not part of this repository.

Russian: [README.ru.md](README.ru.md). Documentation: [docs/README.md](docs/README.md).

## Native Linux development build

CMake 3.27+, Ninja, Python 3, Clang, multilib C/C++, LLVM RC/LLD,
SDL3, SDL3_image, Expat, FreeType, Fontconfig, libmpg123 and FFmpeg
(`libavformat`, `libavcodec`, `libavutil`, `libswscale`, `libswresample`)
development packages are needed. Tests also need the LAME command-line encoder.
Install the native libraries for i386 when using the current Linux presets.
Resource generation needs MinGW headers. The license dialog needs Zenity.
Preparing the original license document needs GNU UnRTF. GUI tests also need
Xvfb, Xauth and host X11/XTest libraries.

```sh
cmake --preset linux-core
cmake --build --preset linux-core -j 4
ctest --preset linux-core --output-on-failure
build/linux-core/bin/freelancer --help
build/linux-core/bin/freelancer --data /path/to/DATA --check-data
```

Use `linux-core-asan` for ASan/UBSan checks. The ELF client and core modules
link; renderer/audio integration and full game startup remain in progress.
`--check-data` checks configuration and required file availability, without
starting a game. Linux uses game data only, without retail EXE/DLL components.

For normal startup, use an installation directory containing `DATA/`,
`EXE/newplayer.fl`, and `EULA.txt`. Copy the save template from the original
installer's `EXE/` directory. Also copy `EXE/mpnewcharacter.fl` for multiplayer
character creation. File names are matched case-insensitively. Convert the
original installation's `EULA.RTF` once:

```sh
python3 linux/tools/generate_eula_text.py --input /path/to/EULA.RTF \
  --output /path/to/installation/EULA.txt --unrtf "$(command -v unrtf)"
```

Pass `--data /path/to/installation/DATA` to the native client or AppImage.

Prepare the game's string tables, infocards and UI resources from the original
installer using Unshield. Keep `data1.hdr` and `data2.cab` alongside `data1.cab`.

```sh
python3 linux/tools/prepare_game_resources.py --cabinet /path/to/data1.cab \
  --data /path/to/installation/DATA \
  --importer build/linux-core/linux/import-game-resources
```

For a packaged build, replace `--importer …` with
`--appimage /path/to/Freelancer-Linux-i686.AppImage`. The command writes
`RESOURCES/*.flres` beside `DATA/`. Only resource entries are extracted.
The generated packs are installation data and are kept outside the AppImage.

To prepare the entire installation at once, use the AppImage's installer:

```sh
./Freelancer-Linux-i686.AppImage --install-data /path/to/Freelancer.iso
```

Pass a mounted disc directory instead of the ISO, or omit the path for a
Zenity picker. The installer uses Python 3, libarchive for ISO input,
libunshield and GNU UnRTF. The default destination is
`${XDG_DATA_HOME:-$HOME/.local/share}/freelancer/game`. Use
`--destination /path/to/game` to select a new installation directory.
With a source build, run `python3 linux/tools/install_game_data.py SOURCE
--importer build/linux-core/linux/import-game-resources`.

The New Disc edition installs both English and Russian data when its disc
includes the `RUS/` cabinets. The client offers a language picker at graphical
startup. Pass `--language en` or `--language ru` to select the language directly.
For an existing English-only installation, import the disc into a new
destination and point `--data` at that installation's `DATA/`.

The client honors `--data`, then `FREELANCER_DATA`, then a custom
`data path` in `freelancer.ini`. With the stock INI value it searches
`freelancer/game/DATA` under `XDG_DATA_HOME`, the optional runtime
installation root `-DFL_SYSTEM_GAME_DATA_ROOT=/path/to/game`, and then
`XDG_DATA_DIRS`. A directory named `DATA` beside `bin/` is also supported.
The build only records the configured path as a runtime default.

The native PCM library uses SDL3's device callback for playback and native
events for ring-buffer notifications, independently of rendering.
The narrow pthread/std backend has no WinPR/FreeRDP dependency. Thread waits
include TLS destruction; event leases and atomic WaitAll preserve notification
ownership. Named/interprocess synchronization is unsupported. CPU/audio
tests use synthetic PCM and SDL's disk driver; they do not prove audible game
sound. DirectSound interfaces now use the shared PCM runtime and explicit COM
factory activation. The separate synchronous ACM provider uses the system
libmpg123 feed decoder. Synthetic tests verify MP3 input byte by byte and PCM
draining through small buffers, without automatic gapless trimming; original
consumers own encoder-delay/fact trimming. Asynchronous conversion and resampling
are unsupported. SoundManager/SoundStreamer now build and link against the
shared native PCM/ACM providers; both module load orders and ordinary teardown
pass with local/global symbol scopes. Actual consumer device and worker startup
and PCM/MP3-in-RIFF formats, exact frame counts and trim/fact lengths are tested.
The native client starts the audio backend after DATA/EULA validation and keeps
it alive through original client exit cleanup. Missing host devices follow the
existing DALib no-sound policy. Tests linked with the complete original client
verify Source, Source3D and StreamedSource playback using synthetic PCM/MP3,
captured stereo channels and the spatial range boundary. Streaming seek/loops,
spatial movement and sound during actual gameplay remain unverified.
The standalone WAV decoder needs no audio device; direct ALSA development
packages are optional and a direct PulseAudio SDK is not required.

Startup movies use a native SDL3/FFmpeg backend for ASF with WMV2/WMV3 and
WMA audio. Development and distribution builds use the system FFmpeg shared
libraries by default. The self-contained release bundle will use the same API
against a minimal pinned shared-library build; it does not require FFmpeg CLI
programs at runtime.

Prepare that release-only dependency from the pinned FFmpeg checkout:

```sh
git -c gc.auto=0 -c maintenance.auto=false clone --no-checkout \
  https://git.ffmpeg.org/ffmpeg.git build/ffmpeg-source
git -c gc.auto=0 -c maintenance.auto=false -C build/ffmpeg-source \
  checkout --detach 3a0867c2bfda4a4d4309ca1a8cbdc6175e67f587
python3 linux/tools/build_ffmpeg.py --source build/ffmpeg-source \
  --work-dir build/ffmpeg-minimal-i686 --architecture i686 --jobs 4
cmake --preset linux-core \
  -DFL_FFMPEG_ROOT="$PWD/build/ffmpeg-minimal-i686/install"
```

The builder enables shared libraries only, preserves debug information and the
upstream LGPL notice, and records the source archive, commands, exit codes and
library hashes in `manifest.json`. Omit `FL_FFMPEG_ROOT` for the normal
distribution build.

### DXVK source dependency

The native D3D8 path uses [DXVK](https://github.com/doitsujin/dxvk), built from
source with SDL3 WSI. Install Meson, GCC/G++ multilib, pkg-config and i386 SDL3
development/runtime packages. Vulkan and a compatible Vulkan driver are needed
at runtime. Python 3.12+ is required for the dependency builder.

Prepare its pinned Git checkout and submodules outside tracked source:

```sh
git -c gc.auto=0 -c maintenance.auto=false clone --no-checkout \
  https://github.com/doitsujin/dxvk.git build/dxvk-source
git -c gc.auto=0 -c maintenance.auto=false -C build/dxvk-source \
  checkout --detach 9e57fa0b2c5b495ba1c890017d659935e5f1df65
git -c gc.auto=0 -c maintenance.auto=false -C build/dxvk-source \
  submodule update --init --recursive
python3 linux/tools/build_dxvk.py --source build/dxvk-source \
  --work-dir build/dxvk-native-i686 --jobs 4
```

Native CMake builds keep debug information and frame pointers by default,
including optimized Release builds (`FL_NATIVE_DEBUG_INFO=ON`). The pinned
DXVK recipe also retains symbols and frame pointers. Keep experimental ELF
packages unstripped: `readelf -S` should show `.debug_info` and `.debug_line`,
and `readelf -n` should show a build ID.

The builder verifies all seven source revisions, archives committed files into
a fresh directory and builds native D3D8/D3D9 libraries without downloads or
changes to the checkout. It defaults to ELF32 for i686. Use `--arch amd64`
with the x86-64 SDL3 development package and a separate work directory for
ELF64. Logs, exit codes and source/library hashes are written
to the build directory. Dependencies retain their upstream license files.
The builder applies two local, licensed patches for factory COM ownership and
shared native C++ runtime linkage. See [patch notes](linux/patches/dxvk/README.txt).
To run the actual SDK/SDL/Vulkan device test with these source-built libraries:

```sh
cmake --preset linux-core \
  -DFL_DXVK_D3D8_LIBRARY="$PWD/build/dxvk-native-i686/install/lib/libdxvk_d3d8.so"
cmake --build --preset linux-core -j 4
ctest --preset linux-core -R 'native-(dxvk-device|rp8-frame)' --output-on-failure
```

This opt-in GPU test checks state blocks, GPU clear/readback, Present and Reset.
The amd64 device boundary can be checked before the full amd64 client is ready.
Configure with `--preset linux-core-x64` and point `FL_DXVK_D3D8_LIBRARY` at
the amd64 build, then build and run only `native-dxvk-device`.
On i686 this setting also builds `libRP8.so` with strict symbol resolution and
checks its DACOM factory, interface facets and object lifetime. The bounded
D3DX adapter handles DDS/BMP/TGA/PPM and PNG/JPEG through SDL3_image.
PNG/JPEG tests check independent pixel fixtures, source alpha-channel identity,
default texture format selection and a PNG save/reload round trip. Complete
scene/menu startup and audio integration are still unfinished. A separate
`native-rp8-frame` test exercises actual RP8 texture upload, alpha test/blend,
depth, vertex fog, world/view/projection transforms, GPU readback, Present and
resize/reset, without game assets. The GPU shutdown sanitizer gate remains
open: RP8/device checks report Mesa-related allocations, and the codec GPU
fixture reports an additional unattributed allocation after teardown.
Allocation origins alone do not establish ownership; no
blanket factory or driver suppression is applied.

## Historical upstream Windows build instructions

This fork targets Linux. The upstream Windows projects expected the original
resource sources, which are no longer maintained in this tree.

1. **Clone** this repository.
2. **Add the game data:** copy the `DATA` folder of an installed Freelancer (or of a mod) into
   the repository root, next to `src`, so that `DATA\` and `DATA_EXTRA\` sit side by side.
3. **Add the DirectX 8.1 SDK:** download the
   [DirectX 8.1 SDK (Final)](https://archive.org/details/dx81sdk_full), install or extract it, and
   copy its `include` and `lib` folders into a `dx8` folder at the repository root (so that
   `dx8\include\d3d8.h` and `dx8\lib\d3d8.lib` exist). Only the headers and libraries are used;
   another location can be given with `/p:Dx8SdkDir=<path>`.
4. **Build the Release configuration** of `src\Freelancer.sln` (`Release|Win32`) in Visual Studio,
   or from a Developer Command Prompt:

   ```
   msbuild src\Freelancer.sln -t:Build -p:Configuration=Release -p:Platform=Win32
   ```

The output goes to `bin\`, which already holds the runtime configuration (`DACOM.INI`,
`freelancer.ini`, `FLConfigDatabase.txt`). For the Windows reference build,
supply `NewPlayer.fl` and `MPNewCharacter.fl` in `bin\`, `EBUEula.dll` and
`EULA.RTF` in the repository root, and `gundll.dll` in `EXE\` for the GUN server list.
Run
`bin\freelancer.exe` **from the `bin` directory** (the library and data paths are relative to it).

### Requirements

- Visual Studio 2022 (platform toolset v143) with the *Desktop development with C++* workload,
  the *C++ MFC for latest v143 build tools (x86 & x64)* component (used by `FLServer`) and a
  Windows 10/11 SDK. Everything builds as 32-bit (`Win32`).
- Debug builds (`bin_debug\`) also need Python 3 on `PATH`: a post-build step copies the runtime
  configuration from `bin\`.

### Optional features

Port-only features are build switches in `src/Freelancer.Diagnostics.props` (also on the VS
property page *Freelancer diagnostics*), or `/p:<Name>=0|1` on the MSBuild command line:

| Property | Default | What it does |
|---|---|---|
| `FreelancerWidescreenSupport` | 1 | Widescreen (Hor+) display modes and HUD layout |
| `FreelancerWalkMode` | 1 | Walking through base rooms as Trent ([docs/walk_mode.md](docs/walk_mode.md)) |
| `FreelancerRp9` | 0 | `RP9.dll`, a Direct3D 9 renderer with volumetric nebulae ([docs/re/rp9.md](docs/re/rp9.md)); needs the [DirectX SDK (June 2010)](https://www.microsoft.com/en-us/download/details.aspx?id=6812) and `DirectX9` in `bin\DACOM.INI` |
| `FreelancerBetaLabel` | 0 | The "Beta" label in the corner of the screen |
| `FreelancerEnableTickProfile` | 0 | On-screen frame profiler |

## Repository layout

```
src\          Visual Studio solution (Freelancer.sln) — all source code
bin\          Release output + the runtime configuration files
DATA_EXTRA\   the port's own data (RP9 shaders, volumetric.ini), next to the game's DATA
docs\         documentation (English; Russian translation in docs\ru)
```

## License

The source code of Freelancer Decomp is released into the public domain under
[The Unlicense](LICENSE). This does not cover third-party code and files in the repository:
the vendored libraries under `src\` (`src\zlib\vendor`, `src\qhull\vendor`) keep their own
licenses. Retail files and game data are supplied separately by the user.

The bundled [MinGW DirectX headers](third_party/directx-headers) retain their original
copyright notices and LGPL-2.1-or-later license; see the license files in that directory.

## Credits

- [FreelancerDecomp/Freelancer-Decomp](https://github.com/FreelancerDecomp/Freelancer-Decomp)
  — the original reverse-engineered game and engine.
- [Maclay74/freelancer-remaster](https://github.com/Maclay74/freelancer-remaster)
  ([upstream PR #5](https://github.com/FreelancerDecomp/Freelancer-Decomp/pull/5))
  — portable replacements for assembly code.
- [darkoned12000/Freelancer-Native-Linux](https://github.com/darkoned12000/Freelancer-Native-Linux)
  — Linux platform and build work.
- [Cellcote/Freelancer-Decomp](https://github.com/Cellcote/Freelancer-Decomp)
  — build improvements, portable libraries and amd64 adaptations.
- [Librelancer](https://github.com/Librelancer/Librelancer) — architectural reference.
- [mpg123](https://www.mpg123.de/) — system library for incremental MPEG audio
  decoding, dynamically linked under LGPL-2.1.
- [FFmpeg](https://ffmpeg.org/) — system shared libraries for native ASF/WMV/WMA
  startup movie playback; the release bundle uses a minimal pinned build.
- [dr_libs](https://github.com/mackron/dr_libs) — pinned dr_mp3 source under
  MIT-0, retained for decoder evaluation; production ACM uses libmpg123.

## Support the upstream project

If you would like to support the work on Freelancer Decomp, donations are welcome:

| Currency (network) | Address |
|---|---|
| USDT (BEP20) | `0x3bedb75137d850b8f24a42f488459a6a94489105` |
| USDT (TRC20) | `TZA2s2A7m8rCuXgDsMJs7XhyoZmX7BBc6j` |
| Bitcoin (BTC) | `1JooBx2a86hNhqdU7uYiKAfxaHVHBqD1wV` |
| ETH (ERC20) | `0x3bedb75137d850b8f24a42f488459a6a94489105` |

Send only the currency listed on a line, over the network listed next to it.

## Upstream contacts

- Discord: `@Giperion`
- Email: [gipdereline@gmail.com](mailto:gipdereline@gmail.com)
