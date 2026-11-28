# Building Freelancer for Linux

See the [project README](../README.md) for dependencies and basic build commands. Game data is needed at runtime. The source build and its synthetic tests run without it.

## Build DXVK

Native D3D8 rendering uses DXVK with SDL3 WSI. Install Python 3.12+, Meson, Ninja, pkg-config, GCC/G++ with multilib, and SDL3 development libraries for the target architecture. Use a Vulkan driver that supports the architecture of the executable.

From the repository root, fetch the pinned revision and build its native libraries:

```sh
git -c gc.auto=0 -c maintenance.auto=false clone --no-checkout \
  https://github.com/doitsujin/dxvk.git build/dxvk-source
git -c gc.auto=0 -c maintenance.auto=false -C build/dxvk-source \
  checkout --detach 9e57fa0b2c5b495ba1c890017d659935e5f1df65
git -c gc.auto=0 -c maintenance.auto=false -C build/dxvk-source \
  submodule update --init --recursive
python3.12 linux/tools/build_dxvk.py --source build/dxvk-source \
  --work-dir build/dxvk-native-i686 --arch i686
```

The builder verifies the pinned submodule revisions and records logs and hashes in its work directory. See the [DXVK patch notes](../linux/patches/dxvk/README.txt).

The main client build is i686. To build dependencies for the experimental
amd64 client, use `--arch amd64`, target amd64 SDL3, and choose a separate
work directory. Configure with `linux-core-x64` and point
`FL_DXVK_D3D8_LIBRARY` at that build.

## Prepare game data and launch

The AppImage's `--install-data` command and the source installer accept an ISO or a mounted disc directory. Install Python 3, libarchive for ISO input, libunshield, and GNU UnRTF. Zenity is used by the graphical media picker when the source path is omitted.

From a source build:

```sh
python3 linux/tools/install_game_data.py /path/to/Freelancer.iso \
  --importer build/linux-core/linux/import-game-resources
DXVK_WSI_DRIVER=SDL3 build/linux-core/bin/freelancer
```

The installer defaults to `${XDG_DATA_HOME:-$HOME/.local/share}/freelancer/game`. Pass `--destination /path/to/game` to use a new location. Launch a custom installation with `--data /path/to/game/DATA`.

The installation contains `DATA/`, the generated `RESOURCES/*.flres`, the disc's `EXE/newplayer.fl` and the converted `EULA.txt`. Character creation in multiplayer also requires the disc's `EXE/mpnewcharacter.fl`. Game data stays outside the source tree and package. Linux reads data and resource packs at runtime.

Add `--hd-movies` to a new `--install-data` installation to download the
English intro and two logos from [Freelancer: HD Edition v0.7.1](https://github.com/FLHDE/freelancer-hd-edition/releases/tag/0.7.1).
The installer downloads about 180 MB from the pinned HD Edition commit
`45145d95bf1c675772373e510e1d535eedfdee37` and verifies the three files before
moving the installation into place. The New Disc edition installs about 156 MB
and keeps its combined publisher and Microsoft logo in both languages. Both
languages use the HD Digital Anvil logo. Russian installations combine the HD
intro video with the original disc's Russian audio using the bundled native
`remux-intro` tool. Neither stream is re-encoded; timestamps are retained relative
to each source start. The importer rejects different edits whose container
lengths differ by more than one second. No external ffmpeg command is needed. Existing installations can select
**HD Movies** in the launcher's HD components dialog. This uses the same pinned
files and remux helper, backs up existing EN/localized movies and restores them
when deselected. It does not require another ISO import.

If you already have a copy of the installation and only need to extract the resources, install Unshield and keep `data1.hdr` and `data2.cab` alongside `data1.cab`:

```sh
python3 linux/tools/prepare_game_resources.py --cabinet /path/to/data1.cab \
  --data /path/to/game/DATA --importer build/linux-core/linux/import-game-resources
python3 linux/tools/generate_eula_text.py --input /path/to/EULA.RTF \
  --output /path/to/game/EULA.txt --unrtf "$(command -v unrtf)"
```

Use `--appimage /path/to/Freelancer-Linux-i686.AppImage` in place of `--importer` for an AppImage. The New Disc edition installs both English and Russian when its media includes the `RUS/` cabinets. The graphical client offers a language picker. Use `--language en` or `--language ru` to select directly.

The data path uses `--data`, `FREELANCER_DATA` and a custom `data path` in `freelancer.ini` in that order. With the stock INI it checks the XDG user directory, the optional CMake default `FL_SYSTEM_GAME_DATA_ROOT` and `XDG_DATA_DIRS`. It also recognizes `DATA/` beside `bin/`. Use `--check-data` to verify the installation without starting the game.

The client defaults to `FREELANCER_LOG_LEVEL=warn`. Use `info`, `debug` or
`trace` to show more detail, or `error` to show only errors from the port and
DXVK. Explicit `DXVK_LOG_LEVEL` and `DXVK_LOG_PATH` override the client's
defaults for DXVK. Use `FREELANCER_TRACE_LOADING=1` for startup timings.

## Developer builds and tests

Tests also need LAME. Graphical tests need Xvfb, Xauth and X11/XTest libraries.

```sh
cmake --preset linux-core -DBUILD_TESTING=ON \
  -DFL_DXVK_D3D8_LIBRARY="$PWD/build/dxvk-native-i686/install/lib/libdxvk_d3d8.so"
cmake --build --preset linux-core --parallel
ctest --preset linux-core --output-on-failure
```

For an ASan/UBSan build, use the `linux-core-asan` configure, build and test presets. To check the renderer specifically, run `ctest --preset linux-core -R 'native-(dxvk-device|rp8-frame)' --output-on-failure`. For the original Windows tool, see [MemoryDiagnostics](memory_diagnostics.md).

To check real single-player startup without a display, build the opt-in
`native-headless-sp-probe` target with `BUILD_TESTING=ON`.

```sh
cmake --build --preset linux-core --target native-headless-sp-probe
timeout 30s build/linux-core/tests/native-headless-sp-probe \
  build/linux-core/bin /path/to/game/DATA build/linux-core/bin/freelancer.ini
```

The probe prints the loaded systems and bases and checks connect, login and
shutdown through the native local server. It creates a temporary profile so
the test account stays separate from your saves.

## Dedicated server

Build and run the headless server from the native i686 build directory.

```sh
cmake --build --preset linux-core --target flserverd
build/linux-core/bin/flserverd --data /path/to/game/DATA --name "My server"
```

The server listens on IPv4 UDP port 14041 by default. Use `--help` for
options including the port, player limit, description and password. Stop the
server with Ctrl+C or SIGTERM. The server uses the build's bundled
`freelancer.ini` by default. Use `--ini FILE` for a different configuration.

In the client, open **Multiplayer** and choose the LAN server list. To add a
specific server to the list, pass its address and port when starting the client.
For a dedicated server on the same machine, use the following command.

```sh
./Freelancer-Linux-i686.AppImage +S127.0.0.1:14041
```

## Component checks

To check character transform lifetime with installed game data, run the
component fixture with the optional character directory. It checks twelve
paired actor lifecycles and a bone reparented outside its original character.
It does not load a saved game or validate menu interaction.

```sh
cmake --build --preset linux-core --target native-engine-facet-lifetime
FL_TEST_CHARACTER_DATA=/path/to/game/DATA/CHARACTERS SDL_AUDIODRIVER=dummy \
  build/linux-core/tests/native-engine-facet-lifetime build/linux-core/bin
```

Native builds keep debug symbols and frame pointers by default, including Release (`FL_NATIVE_DEBUG_INFO=ON`). When preparing diagnostic artifacts, check the DWARF sections with `readelf -S` and the build ID with `readelf -n`.

## FFmpeg for release bundles

The default source build links the system FFmpeg libraries. For portable bundles, build the pinned minimal shared FFmpeg configuration:

```sh
git -c gc.auto=0 -c maintenance.auto=false clone --no-checkout \
  https://git.ffmpeg.org/ffmpeg.git build/ffmpeg-source
git -c gc.auto=0 -c maintenance.auto=false -C build/ffmpeg-source \
  checkout --detach 3a0867c2bfda4a4d4309ca1a8cbdc6175e67f587
python3 linux/tools/build_ffmpeg.py --source build/ffmpeg-source \
  --work-dir build/ffmpeg-minimal-i686 --architecture i686 --jobs 4
```

Pass `-DFL_FFMPEG_ROOT="$PWD/build/ffmpeg-minimal-i686/install"` when configuring the bundle build. The dependency recipe preserves the upstream LGPL notice and records the source revision and library hashes.

## AppImage ELF requirements

The release toolchain is defined in `linux/appimage/Containerfile`. Its
Debian 12 base supports amd64 and i686 builds with a glibc 2.36 limit.
Use `linux/tools/build_sdl3.py` with the pinned SDL and SDL_image checkouts
for each architecture. Point `build_dxvk.py --sdl3-root` at that SDL install
prefix.

Select the architecture and build the AppImage payload. This CMake target
builds the client and the runtime modules included in the install component.
Use the dependency prefixes for the architecture you selected.

```sh
arch=i686
preset=linux-core
triplet=i386-linux-gnu
build_dir="$PWD/build/appimage-$triplet"
cmake --preset "$preset" -B "$build_dir" -DBUILD_TESTING=OFF \
  -DFL_FFMPEG_ROOT="$FFMPEG_PREFIX" \
  -DFL_DXVK_D3D8_LIBRARY="$DXVK_PREFIX/lib/libdxvk_d3d8.so" \
  -DFL_PKG_CONFIG_LIBDIR="$SDL_PREFIX/lib/pkgconfig:/usr/lib/$triplet/pkgconfig:/usr/share/pkgconfig"
cmake --build "$build_dir" --target appimage-payload --parallel
cmake --install "$build_dir" --component appimage --prefix "$build_dir/project-install"
```

`linux/tools/stage_appimage.py` combines the project's installed payload with
explicit lists of libraries and their license notices. Pass each list using
`--dependencies`. Paths are relative to the manifest file.

For a Bookworm release, generate the dependency list from the installed
prefixes. Use the matching architecture for each prefix and pass the source
tree prepared by `build_dxvk.py` for the DXVK notices. The container provides
GTK 3 development libraries for both architectures. The manifest follows the
ELF dependencies of the built libraries and includes the Bookworm Fontconfig
configuration. Runtime-discovered GTK canberra and GIO dconf modules are
included explicitly, together with their dependencies. The bundle uses the
matched ATK and AT-SPI client libraries from Debian Bookworm backports to
connect to the desktop accessibility service. Matching Bookworm X
locale/Compose data accompanies xkbcommon. AppRun sets module lookup paths and
uses the bundled X locale directory unless `XLOCALEDIR` is already set; custom
`XCOMPOSEFILE` and user Compose files keep their normal precedence.

```sh
bash linux/appimage/build-libdecor.sh "$arch" "$build_dir/libdecor"
bash linux/appimage/stage-atspi.sh "$arch" "$build_dir/atspi"
python3 linux/tools/bookworm_appimage_inputs.py --architecture "$arch" \
  --sdl "$SDL_PREFIX" --ffmpeg "$FFMPEG_PREFIX" \
  --dxvk "$DXVK_PREFIX" --dxvk-source "$DXVK_SOURCE" \
  --libdecor "$build_dir/libdecor/install" --atspi "$build_dir/atspi/install" \
  > appimage-dependencies.json
```

The AppImage opens a GTK3 launcher before starting the game. It saves DATA,
language, fullscreen/windowed mode and resolution in
`$XDG_CONFIG_HOME/freelancer/launcher.ini` (default `~/.config/freelancer/`).
The resolution list includes actual primary-display fullscreen modes, practical
windowed sizes and a valid saved custom geometry. For fullscreen, select a mode
offered by the display. A manually supplied mode outside that list can use a
different drawable size, even when the game keeps the requested back buffer.
SDL enumeration finishes and
releases its process state before GTK opens the launcher window.
Explicit `--data`, `--language` and retail display switches retain priority.
`--no-launcher` starts with saved selections; `--help`, `--version`,
`--check-data` and headless invocations bypass the window. The launcher is a
separate native process and exits into the game, so it does not share the
game's event loop. GTK3 build headers are required; its runtime libraries
are already included in the desktop dependency closure.

The launcher can import an original ISO through the existing data installer,
including the optional HD movie download. Installation runs asynchronously;
Cancel terminates its process group and the importer unwinds its temporary
work directory. The base game destination must not already exist. The
**HD components** dialog offers HD Edition graphics, HQ Music, HD Movies,
draw-distance data and English text revisions. Earlier texture packs appear
only if they are installed or cached. Disable a component to keep its files
for reuse, or use **Delete cached files** to reclaim disk space.
The download bar updates received bytes while the installer is running and
shows the component's position in the queue. Operations without a byte count
keep an activity indicator. Cancellation stays asynchronous.
Downloads are pinned to source commits and verified against Git blob IDs;
original files are backed up for removal. Texture packs also update existing
language DATA overlays. HQ Music replaces 88 shared tracks in each language tree, preserving music.ini,
voices and effects. English Text Strings Revision downloads pinned `.frc` source
files and overlays seven native `.flres` modules. It preserves resource IDs,
untouched string slots, non-text resources and all localized resource packs.
No Windows resource compiler or resource DLL is installed. Deselecting the pack
restores original files.
The anti-aliasing, anisotropic-filtering, VSync, FPS-limit and log-level
selectors persist their selections; warnings are the default verbosity.
VSync defaults to the game request; FPS 0 leaves the limiter disabled. The
launcher uses the bundled DXVK presentation controls. Explicit `DXVK_CONFIG`,
`DXVK_CONFIG_FILE`, or a `dxvk.conf` in the working directory takes priority and
disables these two launcher controls. `FREELANCER_VSYNC` (-1/0/1) and
`FREELANCER_MAX_FPS` (0..1000) override saved launcher values when DXVK is not
configured separately. Compositor/driver presentation behavior is still subject
to the desktop environment.

Postprocessing offers individual switches for the effects in the HD preset.
The native i686 vkBasalt layer is bundled with its licenses. HD shader sources
are downloaded on demand into `$XDG_DATA_HOME/freelancer/graphics/hd-45145d95`
(default `~/.local/share/`) and retain their original notices. Choose among
colour saturation, Fake HDR, bloom, tonemap, CAS sharpening and debanding.
CAS alone works without the downloaded shaders. Fake HDR is a postprocessing
effect for SDR output.

Native RP8 has an optional `[RenderPipeline]` key in `DACOM.INI`:
`TEXTURE_MAX_ANISOTROPY = 1` keeps original filtering; values such as 2, 4, 8
or 16 select the default anisotropy limit, clamped to the device capabilities.
Linear min/mag filters use anisotropic filtering where supported; point filters
are retained. The setting survives device resets. The launcher exposes AF
Off/2×/4×/8×/16× and reads the latest game profile value. Its selection is
applied through `FREELANCER_ANISOTROPY` after profile/default loading and saved
in XDG config `PerfOptions.ini` as `texture_max_anisotropy` (fraction of 16).
An explicit environment value takes priority. An in-game control remains open.

Native RP8 also accepts `MULTI_SAMPLE_TYPE = 0` (off) in that section.
Values 2/4/8/16 request MSAA; the renderer selects the highest supported
power-of-two count no larger than the request, checking both color and depth.
Device creation/reset retries without MSAA if the optional configuration fails.
Readback resolves the multisampled backbuffer before copying pixels to CPU
memory. Windows keeps its existing presentation behavior. This is a backend
setting also exposed by the launcher anti-aliasing selector. The saved
`multisample` selection is passed as `FREELANCER_MSAA`; an explicit environment
value takes priority. Configure MSAA in the launcher.

Pass `--host-allowlist linux/appimage/bookworm-host-libraries.txt` and
`--max-glibc-version 2.36` to both staging and packaging. The system supplies
glibc, compiler runtimes and the Wayland libraries shared with its graphics
drivers. SDL loads the desktop's video and audio backends at runtime.

An example of a hand-written dependency list follows.

```json
{
  "libraries": {"libavformat.so.61": "ffmpeg/lib/libavformat.so.61"},
  "licenses": {"ffmpeg/COPYING.LGPLv2.1": "ffmpeg/share/licenses/ffmpeg/COPYING.LGPLv2.1"}
}
```

Select the architecture with `--architecture` and record the full source
commit with `--source-sha`. The stager checks the ELF dependencies, then
writes the stage with its provenance and file hashes. Adding shared libraries
requires `patchelf` to set their `$ORIGIN` RUNPATH.
Use `--debug-output` to move DWARF into a separate build-ID directory using
GNU `objcopy`. Keep that directory for the corresponding AppImage. Point
GDB's `debug-file-directory` setting at it when debugging a release build.
The AppImage workflow publishes the matching `-symbols` archive with
`SYMBOLS.json` and the `.build-id` directory. The i686 job also publishes a
source archive of the same commit.

`linux/tools/build_appimage.py` takes a prepared stage whose ELF executables
and libraries are in `bin/` with `$ORIGIN` RUNPATHs. Pass the build's glibc
baseline as `--max-glibc-version`. Supply the libraries intentionally left
to the system with `--host-allowlist`, one library filename per line.
Dependencies outside this list must be present in the stage under the
filenames the ELF loader requests. GNU `readelf` is required.

Supply `APPIMAGETOOL`, the Type 2 `APPIMAGE_RUNTIME` for the selected
architecture, and the PNG `APPIMAGE_ICON`. Run these commands from the root
of the checkout used to build the client.

The GitHub Actions workflow **Linux AppImages** runs for version tags and
can also be started manually. It produces `Freelancer-Linux-i686.AppImage`
and `Freelancer-Linux-amd64-experimental.AppImage`. Artifact names match
the files without the `.AppImage` extension. Pushing the `v0.9` tag publishes
both builds as a GitHub pre-release with debug symbols, source and checksums.

```sh
allowlist=linux/appimage/bookworm-host-libraries.txt
artifact=Freelancer-Linux-i686
# Use artifact=Freelancer-Linux-amd64-experimental for amd64 builds.
python3 linux/tools/stage_appimage.py --architecture "$arch" \
  --project-install "$build_dir/project-install" --output "$build_dir/stage" \
  --debug-output "$build_dir/symbols" --source-sha "$(git rev-parse HEAD)" \
  --dependencies appimage-dependencies.json \
  --host-allowlist "$allowlist" --max-glibc-version 2.36
APPIMAGE_EXTRACT_AND_RUN=1 python3 linux/tools/build_appimage.py \
  --architecture "$arch" --stage "$build_dir/stage" \
  --appimagetool "$APPIMAGETOOL" --runtime "$APPIMAGE_RUNTIME" \
  --icon "$APPIMAGE_ICON" --output "$build_dir/$artifact.AppImage" \
  --host-allowlist "$allowlist" --max-glibc-version 2.36
```

Shared native edit controls support Ctrl+C (copy current field) and Ctrl+V
(paste at caret), using the desktop clipboard. Pasting follows the same case,
character-filter and maximum-length rules as typing. Selection editing is not
added by this change.

Compose tables in the AppImage rewrite `/usr/share/X11/locale/` includes to
`%S/`, which xkbcommon resolves using the bundled XLOCALEDIR. This keeps
Russian and other locale tables from including newer incompatible host
Compose definitions. Explicit user Compose overrides remain supported.
