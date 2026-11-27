# Freelancer: HD Edition — compatibility plan

Status: research and plan (2026-10-15); only what is listed in the section
"What the port has" is implemented. Goal: the port runs Freelancer: HD Edition data and behaves like
an HD installation **without loading plugin DLLs and without byte patches** — every HD change is
rewritten as plain C++ in the module that owns the retail function, behind a compile-time switch, so
the vanilla build stays retail-exact. That is why `jflp.dll` and `HudShift.dll` are not added to
`bin/DACOM.INI`: they patch hardcoded addresses and crash the client.

The HD v0.7.1 installation was studied together with the plugin sources (FLHDE/flplusplus, FLSharp,
adoxa, jflp v1.27). The installed plugins are **older** than the public sources: FLSharp 0.8.0
(the sources are 0.9.2), flplusplus without touchpad/confine_cursor/vsync/max_fps/direct_ips. The
behaviour of the installed versions is what gets ported. The patch address tables and the plugin
ini files are in the git history of this file (commits before the cut-down); when working on an item
they must be re-checked against the listing.

## Native Linux implementation checkpoint (2026-11-27)

The current Linux target is i686; amd64 remains experimental. The active work
plan lives outside this repository in `/workspace/PLAN.md`. The older inventory
below describes candidates, not accepted native implementations.

The HD data source used for this checkpoint is
[`45145d95bf1c675772373e510e1d535eedfdee37`](https://github.com/FLHDE/freelancer-hd-edition/tree/45145d95bf1c675772373e510e1d535eedfdee37).
Its [README](https://github.com/FLHDE/freelancer-hd-edition/blob/45145d95bf1c675772373e510e1d535eedfdee37/README.md)
and [changelog](https://github.com/FLHDE/freelancer-hd-edition/blob/45145d95bf1c675772373e510e1d535eedfdee37/CHANGELOG.md)
identify these directions. A source pin for the data repository does not pin
its separate plugin source repositories or establish their licenses.

| Candidate | Native implementation owner and dependencies | Acceptance and current boundary |
|---|---|---|
| AA | RP8 device creation and render targets; DXVK device capabilities. Native RP8 accepts optional `MULTI_SAMPLE_TYPE`, default off. | Supported color/depth sample selection, reset, fallback and resolved readback are implemented. Actual i686 DXVK checks cover off, 4×, and request 16× clamped to device-supported 4×. The launcher persists a requested sample count and passes it to RP8. Native in-game controls and game image-quality acceptance remain open. |
| AF | RP8 texture-stage state and material/filter selection. | Apply an optional setting consistently, clamp to device capabilities, and preserve it across reset and material switches. Native RP8 accepts TEXTURE_MAX_ANISOTROPY and a live native quality face. The Linux PerfOptions registry persists texture_max_anisotropy (fraction of 16) in XDG config. Real-device enable/disable, material-state preservation and old/new profile roundtrips pass. The launcher exposes the saved AF selection; native in-game controls and image-quality acceptance remain open. |
| Draw distance | Separate DATA LOD settings from runtime scaling of ships, particles, characters and asteroids. | Compare the same scene and measure frame/load cost; retain an original-distance option. Exact source pins and plugin licenses remain to be examined before code adaptation. |
| Widescreen scenes and HUD | Existing native Hor+ cameras and HUD camera shift, plus scene-specific DATA changes. | Confirm cursor alignment after live mode changes and inspect cinematic entrances/exits at 16:9 and ultrawide. Existing Hor+ does not prove all scene scripts work. |
| PNG screenshots | Linux screenshot command now selects PNG through the existing RP8/SDL3_image encoder; Windows keeps BMP. | Save correct pixels, dimensions and unique filenames in windowed/fullscreen modes. Client command builds; windowed/fullscreen capture remains to be checked. Plugin implementation has not been imported. |
| HD textures, interiors, models and fonts | Optional installer download into the user's DATA installation, with pinned versions and file verification. | Do not package these assets in Git or AppImage. Validate selected packs and localization separately; replacing all HD DATA is not accepted yet. |
| HD movies | Optional `--install-data --hd-movies` download already implemented. | Preserve the initial New Disc/MGS movie; DA logo can be replaced. Russian main intro now remuxes HD video with original Russian audio during ISO import or optional HD Movies pack install, without re-encoding; removal restores originals. Full playback/sync acceptance is pending. |

The root tree at this pin contains no general license file. Retain upstream
credits and check the particular component's permission/license before importing
its code or offering additional asset packs. The README's reuse permission for
its specifically listed related packs must not be generalized to every bundled
component. No external plugin code was copied for this checkpoint.

## Full HD scope retained (2026-11-27)

The scope includes postprocessing, HQ music, draw distances, AA/AF,
widescreen, JFLP, flplusplus, FLSharp, and the remaining fixes and gameplay
improvements. The table above is a partial implementation checkpoint, not a
replacement for this scope. Credits identify contributors, not blanket reuse
permission or evidence that a feature has been implemented in this port.

The pinned [ReShade preset](https://github.com/FLHDE/freelancer-hd-edition/blob/45145d95bf1c675772373e510e1d535eedfdee37/EXE/ReShadePreset.ini)
contains settings and sorting entries for Colourfulness, FakeHDR, MagicBloom,
Tonemap, CAS and Deband. Its `Techniques=` entry is empty: these entries do not
prove any effect is enabled by default. Native i686 postprocessing remains
open: establish individual shader provenance/licenses and choose an integration
that preserves the intended effects, order, HUD/movie treatment and reset
behavior. FakeHDR is an effect name, not proof of HDR display output.

The upstream README explicitly permits reuse of five related packs: HD Base
Interiors and Planetscapes; HD Character Models; HD Icons and HUD Backgrounds;
Maximized Draw Distances; Text Strings Revision. Offer selected packs as
optional installer downloads, with pinned content, credits, localization checks
and restoration of original files. Keep assets outside Git and AppImage.
HQ Music and the other credited packs require their own provenance/permission
record; do not extend this five-pack permission to them.

Build a per-change ledger for the rest of the credits: cutscene/THN/ALE fixes,
lighting and animation, audio, navigation, HUD/input/text/save improvements,
and optional gameplay changes (including regenerating NPC shields, loot,
loadouts, patrol paths and sun death zones). Record the source version/SHA,
native owning function or DATA pack, dependencies, attribution, implementation
status and acceptance criterion. Existing native fixes must be recognized
before porting overlapping patches. Gameplay changes need an explicit option
or decision rather than silently becoming compatibility fixes.

## Native ReShade runtime candidate

A candidate for the existing RP8 → native DXVK path is the Vulkan layer
[vkBasalt at 4f97f09ffe91900e6ca136cc26cf7966f8f6970d](https://github.com/DadSchoorse/vkBasalt/tree/4f97f09ffe91900e6ca136cc26cf7966f8f6970d).
Its [pinned README](https://github.com/DadSchoorse/vkBasalt/blob/4f97f09ffe91900e6ca136cc26cf7966f8f6970d/README.md)
documents native 32-bit builds, DXVK use and ReShade FX support. It also records
limits: multiple techniques are unsupported, depth capture is experimental,
and its keyboard toggle uses X11 rather than pure Wayland. This makes it a
candidate, not proof that the HD preset works in our i686 AppImage.

The next implementation gate is a reproducible i686 build and a real native
DXVK present/capture check, then all six pinned HD effects with their preset
parameters. Verify multi-pass targets, MagicBloom's persistent adaptation
history, resize/reset, uniform controls and effects on HUD/movies. A successful
CAS-only run must not be presented as complete HD postprocessing support.

The layer's [license](https://github.com/DadSchoorse/vkBasalt/blob/4f97f09ffe91900e6ca136cc26cf7966f8f6970d/LICENSE)
is zlib; the embedded compiler and individual shader notices still need their
own redistribution records. No vkBasalt code, shader files or layer binary
have been included in the project or AppImage at this checkpoint. A launcher
postprocessing switch remains absent until its runtime is functional.

## Native AF interface contract

The Linux RP8 component answers `Iids::RPTextureAniso` (`RP8_IRPTextureAniso`)
with the separate `IRPTextureAniso` face declared in
`src/include/render/IRPTextureAniso.h`. The existing `IRenderPipeline` vtable is
unchanged. The inner face retains/releases the same outer object and forwards
queries for other interfaces to its owner; actual pipeline identity is checked.

`SetTextureMaxAnisotropy` accepts 0/1 as off and requests up to 16, folded with
device capabilities. It changes only anisotropy and min/mag filter states;
texture bindings, transforms, address and coordinate state remain intact.
The renderer records raw filter requests separately from effective device
state: disabling the override restores requested LINEAR, retains explicit
ANISOTROPIC on capable axes, and preserves POINT/NONE. Device reset initializes
that history from its default stage state. `GetTextureMaxAnisotropy` reports
effective and optional device-maximum values; the effective output is required.

Persistence belongs to the client: `texture_max_anisotropy` is appended to the
Linux PerfOptions registry, stored as a fraction of 16 in
`$XDG_CONFIG_HOME/freelancer/PerfOptions.ini`. Existing profiles without that
row remain readable. The interface itself performs no file I/O. This is new
native code, not a reconstructed retail interface or an imported HD plugin.

## Optional DATA pack installer backend

`linux/tools/install_hd_pack.py` supplies installation/removal with pinned
Git-blob identities, download-before-replace, original-file backups and receipts
under the user's game installation. A pack can apply shared visual assets to
both the base DATA and installed localized DATA variants. Resource-string
containers need a separate conversion step and are not handled as executable
modules by this DATA-only backend.

Five synthetic functional fixtures cover install/restore, download failure,
rollback after a replacement failure, recovery of an interrupted transaction,
and restoring overlapping packs in reverse order. This proves the backend operations on small synthetic files,
not HD pack compatibility or game image quality. The native GTK pack-selection UI is implemented and its two-job install/remove
path passes against synthetic assets through this backend. The real catalog
remains pending; no HD assets were added to this repository.

## What HD changes

| Layer | What | Impact on the port |
|---|---|---|
| DATA | hundreds of INI files converted from BINI to text; new models, ALE, THN, fonts | data only; the reader accepts text. New plugin ini files: `HudShift.ini`, `ranks.ini`, `Territory.ini`, `storyfactions.ini`, `MultiIntro.ini` |
| Resource DLLs | changed texts; new `Controls.dll` (`.rsrc` only) in `[Resources]`, IDS `0x7xxxx` | data |
| Static byte patches | ready-made patched exe/DLLs (Freelancer.exe, Common, Server, rendcomp, rp8, DALib, ebueula) | rewrite as C++ in the corresponding functions |
| Plugin DLLs | `jflp.dll` and 17 plugins in `dacom.ini [Libraries]`, `callsign.dll` in `[Initial SP DLLs]` | rewrite as C++ |
| External wrappers and postprocessing | Windows compatibility wrappers; ReShade preset and shaders | Native DXVK replaces the wrapper role; postprocessing requires a separate native implementation/integration. Not implemented. |
| Server-side | `FLHook.dll` and plugins | multiplayer, after the beta |

## Change groups

**jflp (widescreen, statistics, small things).** Widescreen recalculation of FOV/proportions/UI width
on every mode change, a mode list without the 4:3 filter and a default mode equal to the desktop, THN
cameras; Power/Engine/Scanner/Tractor/Armor statistics in the dealer infocards; "C4" sectors instead
of "4C"; Alt+Enter; roll in mouse-flight; 8-way strafe; the first weapon group active on start; a
number of FDUMP suppressions.

**Byte patches.** Gamma `slider + 0.75`, texture group limit, chat pool/length, IDS replacements on
`Controls.dll`, HUD thresholds (ContactList "Far", cruise speed), group update period on NavMap, FPS
limit from RTC, removed EULA/ESRB/mutex, VRAM check; in the DLLs — IVP damping, docking cancel
distance of 50 km, explosions without distance falloff, saves without encryption, AA/AF as
configuration values (not constants).

**flplusplus.** `lod_scale`, `pbubble_scale`, `character_detail_scale`, `asteroid_dist_scale`,
save and screenshot folders (PNG via WIC), private fonts from `fonts.ini [FontFiles]` (**required by
the HD data**), `Restart.fl` regeneration.

**FLSharp 0.8.0.** Improved object synchronisation (`CheckForSync` intervals/thresholds), waypoint
fixes, sound and weapon animation fixes, flashes on every barrel, copy/paste in `RichTextEditWin`,
a resolution list of up to 127 modes, test sounds in the settings, display of the required
reputation, crash fixes.

**Other plugins.** DelayDisplay (delay/ammo in the weapon list), HudShift (shift of ≈385 HUD
coordinates for widescreen; keyed by retail addresses), numeric, ranks, storyfactions, Territory,
TurretZoom, MultiIntro, WheelScroll, Zone, rus_chat/cyrillic_chat, HUDless, Hail, callsign, MPRep,
gls_workaround.

## Implementation principles (plan)

- One compile-time switch per function, `#if` rather than `#ifdef`; every place is marked with a
  `// HD:` comment; by default the vanilla build contains no HD code.
- Numeric parameters (lod_scale, TurretZoom arguments, HudShift positions) are read at start-up from
  the same HD files the plugins use, so the existing HD configuration works as is. The presence of
  a plugin in `dacom.ini` served as the on/off switch; in the port such an entry must be recognised
  together with the arguments of its line, while an unknown name must still fail loudly.
- Constants that retail reads from the shared `.rdata` are separate literals per reader in the port;
  the HD value has to be applied to each reader explicitly. HudShift needs a layer of named
  constants instead of literals.
- HD branches are intentional functions, not retail debt: they are not listed in `deviations.md` and
  do not change the vanilla function's status in the tracker. An item whose hook function is not yet
  `ready_verified` is first brought to vanilla accuracy.

## Owner decisions (2026-10-15)

1. HD bugs are carried over by meaning, not byte for byte: the enemy-targeting hint (J1) stays
   working (only the FDUMP is removed); the 0.85 factor applies only to `HUD_Core::DrawBars`, not
   to the Sun corona or the engine sound; the frame limiter stays `Sleep(1)` (if needed, a wait on a
   high-resolution timer, not a busy-wait); Cyrillic input only for real cp1251, Latin-1 is not
   broken; `%Z` in `FmtStrSprintf` is changed globally only if the Zone texts require it.
2. Patches that only produce log strings are not carried over.
3. FLSharp 0.8.0 behaviour as installed; 0.9.2 goes to the backlog.
4. Multiplayer items (synchronisation, chat, server list, MPRep, FLHook) — after the beta.

## What the port has

- The "Hor+" widescreen mode — `FREELANCER_WIDESCREEN_SUPPORT` (the `FreelancerWidescreenSupport`
  property in `src/Directory.Build.props`, enabled by default): cameras widen the frustum
  horizontally, the Win3D interface stays 4:3, the corner HUD windows are moved towards the screen
  edges by a camera shift (`widescreen.h`, `hud_widescreen.*`). This is the port's own mechanism that
  replaces the jflp recalculation and HudShift; it does not repeat them byte for byte. It is described
  in [re/freelancer.md](re/freelancer.md), the deviations in [re/deviations.md](re/deviations.md).
- The plugin/configuration framework (`hd_edition.h`, `FL_HD_*`, the `FreelancerEdition` property, the `binhd\`
  directory, `FHdConfig`, plugin recognition in dacom) is **not implemented**.
  The native improvements listed above do not imply support for all HD plugins.

## Backlog outside the installed version

FLSharp 0.9.2 (fixes for the dealer crash and the server filter, waypoint names, group relations,
cursor, camera, light limit, etc.) and the new flplusplus keys (`touchpad_support`,
`confine_cursor`, `vsync`, `max_fps`, `direct_ips`). Installer options not applied in the
installation (LevelRequirements, AdvWideHUD, SkippableCutscenes, TopDownTargetView,
Windowed/Borderless, DoNotPauseOnAltTab) are candidates for runtime settings.

## DLSS feasibility checkpoint (2026-11-27)

This is an integration assessment, not implemented DLSS support. The examined
public SDK is NVIDIA DLSS `v310.9.16`, commit
[`9981c6350dc58c0ce21f024fd65e31e851c31689`](https://github.com/NVIDIA/DLSS/tree/9981c6350dc58c0ce21f024fd65e31e851c31689).
The SDK tree supplies Linux x86_64 and aarch64 libraries, not Linux i686
libraries. Our main client and its native DXVK are i686. A 64-bit SDK library
cannot be loaded into that process; a separate graphics process or an amd64
client would be an architectural change. Neither has been selected, and the
amd64 pause remains in force.

Separate the features rather than treating the DLSS name as one switch:

| Feature | Engine/backend work and evidence |
|---|---|
| Super Resolution / DLAA | The public Vulkan helper accepts color/output images, depth, motion vectors, jitter and reset state. RP8 currently presents D3D8 rendering through DXVK and has no NGX resource bridge or motion-vector pass. Implement previous-frame camera/object/skinning data, jitter, history resets and a Vulkan resource/queue lifetime contract before evaluating image quality. |
| Frame Generation | A distinct integration, with presentation timing and UI composition requirements; Super Resolution integration would not prove this works. The examined SDK includes separate `dlssg` interfaces/libraries. |
| Ray Reconstruction | Separate `dlssd` interfaces/libraries; the existing raster lighting path does not supply a ray-tracing denoiser integration. |
| DLSS 5 neural rendering | NVIDIA's September 22 article describes frame color, engine motion vectors and per-scene controls. The examined public SDK tag does not contain a `dlssnr` library or neural-rendering helper. Availability of a separate supported Linux package and its contract remain unverified. |

Sources: [Vulkan helper at the pinned SDK commit](https://github.com/NVIDIA/DLSS/blob/9981c6350dc58c0ce21f024fd65e31e851c31689/include/nvsdk_ngx_helpers_vk.h),
[NVIDIA DLSS 5 integration overview](https://developer.nvidia.com/blog/whats-new-for-game-developers-dlss-5-with-3d-guided-neural-rendering-nvidia-ace-updates-and-new-rtx-kit-capabilities/).

The SDK is distributed under the [NVIDIA RTX SDKs license](https://github.com/NVIDIA/DLSS/blob/9981c6350dc58c0ce21f024fd65e31e851c31689/LICENSE.txt),
not the project's own license. Redistribution and source notices must follow
that agreement if an integration is selected. No SDK source or binaries were
added to this repository or AppImage for this assessment.

Next deliverable: identify the supported neural-rendering SDK package, then
choose a process architecture before writing an SDK-loading prototype. A menu
checkbox, DLL replacement, or Vulkan presentation alone would not implement
these engine inputs. Preserve native rendering as the fallback.

### Native fix inventory: first FLSharp candidates

Upstream logic is mapped onto ordinary native functions; Windows hooks and
retail addresses are references, not a runtime dependency.

| Behavior | Pinned FLSharp change | Native landing/status |
|---|---|---|
| Closest Enemy skips hostile player group members | `fa0894c229e20e1b1901bada32d1c76163e3e6d1` | Adapted in `FClientShipGameobj::PickNextTarget`; Common hostility unchanged. i686 object compiled; multiplayer scenario awaits player verification. |
| Formation list hotkey uses live behavior state | `78f5b1f2490e31600b810f00cb0e8209460a823d` | `HudTarget::OnEvent` case `0x59` opens the formation list directly; reconcile with native followers/leader handling before changing. |
| Third-person switch/tradelane stutter | `607fb19004774d5afa5d632d5ecda8c1e2c01577` | `ThirdPersonCameraAttach` / `ThirdPersonCameraSolve`; pending adaptation. |
| Third-person camera motion depends on FPS | `03056fdc711b88102c3ddf43fde40d55c9457333` | Adapted: solver scales angular growth/interpolation limits by `60 * dt`; camera configuration and reset path preserved. i686 compilation checked; visual behavior awaits player verification. |
| Long pilot names | `d662526c610222bbc5641482eac64424f0a25204` | Native `GetShipPilotName` already copies to dynamic `FHudWideText`; trace underlying reputation name generation before declaring the retail 24-character defect present. |

Source repository: https://github.com/BC46/FLSharp . Adapted code retains the
MIT notice in `third_party/flsharp/LICENSE`. This is a first batch, not the full
JFLP/flplusplus/FLSharp inventory. Binary-only JFLP features require individual
behavior specifications; no plugin DLLs are executed or shipped.

### English text revision

The launcher installs seven client Text Strings Revision modules from
`FLHDE/freelancer-text-strings-revision@ab65087e4efcf7ec95d7ae4471331f0cfc82f8f3`
by compiling the downloaded `.frc` text into existing native `.flres` packs.
The converter implements FRC text syntax used by that pinned corpus; it is not
a replacement for arbitrary PE resource compilation. IDs remain in their
original module indices. English string slots and RDL entries are overlaid;
other resources and language packs are retained, with backups for removal.
Server and HD-only resource modules are excluded until their consumers exist.

FRC format reference is Jason Hood's `external/frc_readme.txt`, pinned blob
`84184f4204d420913de999a7178fffb0dc3d3df7`. Native output follows
`linux/src/resource_pack.cpp`. No upstream compiler source/binary was imported.
The actual pinned source corpus was installed into a temporary real-resource
copy, parsed by native resource/RDL readers, and removed with original hashes
restored. Visual text layout remains player acceptance.
