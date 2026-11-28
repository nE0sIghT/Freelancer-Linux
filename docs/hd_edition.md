# HD components and native enhancements

The launcher installs optional HD assets into an existing game-data installation
and configures native graphics features. Game data is not included in the
AppImage. Windows plugin DLLs are not used: selected fixes are adapted to the
native engine source.

## Available features

| Feature | Controls and behavior |
|---|---|
| Anti-aliasing | Launcher MSAA selector; requested samples are clamped to color/depth support, with a fallback to no MSAA. |
| Anisotropic filtering | Launcher AF selector; device limits are respected across material changes and display resets. |
| Presentation | Launcher VSync and FPS-limit controls; explicit DXVK configuration takes precedence. |
| Draw distance | **Draw distance…** in the launcher controls small objects and particle or beam detail independently. |
| Postprocessing | Separate switches for colour saturation, Fake HDR, bloom, tonemap, CAS sharpening and debanding. |
| Widescreen | Aspect-aware cameras/HUD and live resolution changes. Individual scene assets can have their own aspect-ratio limits. |
| HD assets | Optional interiors, character models, icons/HUD backgrounds, draw-distance data, music, movies and English text revision. |
| Screenshots | Native PNG output through the Linux renderer. |

These are selected enhancements, not the complete Windows HD Edition bundle.
Each component retains its own license and attribution; upstream credits do not
imply permission to redistribute every asset or plugin.

## Draw distance

Choose **Draw distance…** to increase either distance up to 200%. The default
uses the original ranges. Small object distance expands the camera's draw
list within the current view distance, including fog limits. The particle
and beam setting scales the distance at which effects qualify for detail.
The in-game detail slider, camera far plane and asteroid simulation keep
their existing behavior. The launcher saves these options when you select
**Play**.

These controls are inspired by `lod_scale` and `pbubble_scale` in
[flplusplus by Callum McGing and contributors](https://github.com/TheStarport/flplusplus/tree/e7a859301978e40fb915ac1d08384d437868e177).
See the BSD license in `third_party/flplusplus`.

## Native postprocessing runtime

Open **Postprocessing** in the launcher to select **HD Edition preset**,
**CAS only**, or **Off**. Individual changes are shown as **Custom**. The
dialog links to the original HD Edition release.

The i686 AppImage bundles the Vulkan layer
[vkBasalt at 4f97f09ffe91900e6ca136cc26cf7966f8f6970d](https://github.com/DadSchoorse/vkBasalt/tree/4f97f09ffe91900e6ca136cc26cf7966f8f6970d).
HD shader sources and their original notices download on demand into the user's
graphics cache. The AppImage includes the layer and embedded compiler notices
alongside its exact source archive.

The selected effects run in the order Colourfulness, FakeHDR, MagicBloom,
Tonemap, built-in AMD CAS and Deband. Deband uses 8-bit color. MagicBloom
retains its adaptation passes and skips the upstream zero-intensity dirt
texture. CAS on its own works without downloading the HD shaders.

The adapted profile does not promise visual parity with the Windows injector.
Depth effects and multiple techniques are not supported;
Wayland does not gain vkBasalt's X11 hotkey handling. These limits do not prevent
the launcher from selecting a profile before game startup.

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

## Optional pack installer

`linux/tools/install_hd_pack.py` implements pinned downloads, original-file
backups, receipts and restoration. The launcher offers HD Edition graphics,
HQ Music, HD Movies, draw-distance data and English text corrections. Shared visual/music assets
also update installed language DATA trees; the English text revision overlays
only root native `.flres` resources, preserving other languages and non-text
entries. Movies retain localized intro audio through native remuxing and keep
the New Disc publisher bumper.

**HD Edition 0.7.1 graphics** downloads the pinned upstream archive and
installs its texture, model, material and effect files. This includes
starfields, planets, nebulae, bases, ships, cockpits, characters and interface
textures. Previously installed or downloaded standalone base, character and
icon packs appear under **Earlier texture packs**. The launcher keeps these
downloads when switching to the full graphics set. This option
uses graphics files under DATA. Windows programs, plugins, rule and mission
configuration, music and movies stay outside this option. See the
[HD Edition 0.7.1 release and credits](https://github.com/FLHDE/freelancer-hd-edition/releases/tag/0.7.1).

Uncheck a component to restore the original files and keep the disabled
component on disk. Checking it again uses the saved files if the game data
and pack version still match. **Delete cached files** removes the disabled
copy and frees its disk space.

Installation, cancellation/error recovery and restoration use the same backend.
Assets are downloaded on request rather than bundled with the client. Per-pack source pins
and attribution/license text are kept in `hd_packs.json` and installed receipts.

### Gameplay options in HD Edition

The graphics download leaves the game's rules and missions as installed.
The following changes affect gameplay and have no switch in the Linux
launcher today. The game host controls these rules in multiplayer.

| Change | Scope for an optional installation | Native consumers |
|---|---|---|
| Regenerating NPC shields and their loot | Keep Bidza's regenerating shields and Caenen's matching loot fix together. The HD installer selects `SHIPS/loadouts_regen.ini` in place of `SHIPS/loadouts.ini` and changes the drop chance from 6% to zero for the affected shield records in `MISSIONS/lootprops.ini`. The two loadout variants keep the same nickname set. Unrelated drops stay under the original loot rules. | The data configuration reads the active loadouts. Content's `LoadLootProps` and `SpaceSupport` apply the host's drop rules. |
| Storyline loadouts | Limit the change to the confirmed mission fixes, including the Mission 8 Tekagi Transport and Mission 11 Osiris. Keep the referenced mission and loadout IDs in sync. Apply a storyline loadout correction to both versions of a loadout when it overlaps the NPC shield option. | The data configuration loads ship and solar loadouts. The server resolves the mission's loadout when spawning a ship. |
| California patrol paths and sun death zones | Change the affected path and zone records together where they share a system file. Caenen's solar-zone fixes cover Bering, Hudson, Manchester, Leeds and California. Other story-specific damage and patrol changes belong with the missions that use them. | Content uses the system paths for traffic. The server applies `ZONE::GetDamage`, while both host and client read zone data. |

The references are the [HD Edition 0.7.1 changelog](https://github.com/FLHDE/freelancer-hd-edition/blob/45145d95bf1c675772373e510e1d535eedfdee37/CHANGELOG.md)
and the [0.7.1 installer options](https://github.com/FLHDE/freelancer-hd-edition-installer/blob/4ebc926e4dad6ffa8143c11e1251ba89644d5ff8/mod_options.iss).
These release snapshots do not provide a blanket license for their gameplay
files. The scope above is based on upstream behavior and the native consumers.

## What HD changes

| Layer | What | Impact on the port |
|---|---|---|
| DATA | hundreds of INI files converted from BINI to text; new models, ALE, THN, fonts | data only; the reader accepts text. New plugin ini files: `HudShift.ini`, `ranks.ini`, `Territory.ini`, `storyfactions.ini`, `MultiIntro.ini` |
| Resource DLLs | changed texts; new `Controls.dll` (`.rsrc` only) in `[Resources]`, IDS `0x7xxxx` | data |
| Static byte patches | ready-made patched exe/DLLs (Freelancer.exe, Common, Server, rendcomp, rp8, DALib, ebueula) | rewrite as C++ in the corresponding functions |
| Plugin DLLs | `jflp.dll` and 17 plugins in `dacom.ini [Libraries]`, `callsign.dll` in `[Initial SP DLLs]` | rewrite as C++ |
| External wrappers and postprocessing | Windows compatibility wrappers; ReShade preset and shaders | Native DXVK replaces the wrapper role; optional native vkBasalt postprocessing is integrated as described above. |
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

## Compatibility choices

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

Remaining candidates include the FLSharp 0.9.2 server filter, group relations,
light limit and the flplusplus keys `touchpad_support`, `confine_cursor` and
`direct_ips`. VSync and an FPS limit are available in the native launcher.
Installer options not applied in the
installation (LevelRequirements, AdvWideHUD, SkippableCutscenes, TopDownTargetView,
Windowed/Borderless, DoNotPauseOnAltTab) are candidates for runtime settings.

## DLSS support

This is an integration assessment, not implemented DLSS support. The examined
public SDK is NVIDIA DLSS `v310.9.16`, commit
[`9981c6350dc58c0ce21f024fd65e31e851c31689`](https://github.com/NVIDIA/DLSS/tree/9981c6350dc58c0ce21f024fd65e31e851c31689).
The [SDK library tree](https://github.com/NVIDIA/DLSS/tree/9981c6350dc58c0ce21f024fd65e31e851c31689/lib)
supplies Linux x86_64 and aarch64 libraries, not Linux i686 libraries. Our main client and its native DXVK are i686. A 64-bit SDK library
cannot be loaded into that process; a separate graphics process or an amd64
client would be an architectural change. The integration decision for the
supported i686 runtime is to leave DLSS unavailable: the official SDK does not
supply its required native library for that architecture. Graphics settings
continue to use the implemented DXVK and postprocessing controls.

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

There is no DLSS toggle or bundled NVIDIA SDK in the current build.

### Native fix inventory: first FLSharp candidates

Upstream logic is mapped onto ordinary native functions; Windows hooks and
retail addresses are references, not a runtime dependency.

| Behavior | Pinned FLSharp change | Native landing/status |
|---|---|---|
| Closest Enemy skips hostile player group members | `fa0894c229e20e1b1901bada32d1c76163e3e6d1` | Adapted in `FClientShipGameobj::PickNextTarget`; Common hostility unchanged. Display-side targeting behavior only; Common hostility is unchanged. |
| Formation list hotkey uses live behavior state | `78f5b1f2490e31600b810f00cb0e8209460a823d` | `HudTarget::OnEvent` case `0x59` opens the formation list directly; reconcile with native followers/leader handling before changing. |
| Third-person switch/tradelane stutter | `607fb19004774d5afa5d632d5ecda8c1e2c01577` | Adapted: reset solve receives one-frame displacement; observed lane movement supplies direction. Native cinematic guard, target watcher, low-FPS guard; camera configuration remains unchanged. |
| Third-person camera motion depends on FPS | `03056fdc711b88102c3ddf43fde40d55c9457333` | Adapted: solver scales angular growth/interpolation limits by `60 * dt`; camera configuration and reset path preserved. initialization remains unscaled. |
| Long pilot names | `d662526c610222bbc5641482eac64424f0a25204` | Vibe stores a 23-character display name. Information/comms/cargo-demand windows now use the full caption builder with short-name fallback; short-name fallback is retained. |
| Muzzle flash on every barrel | `f58ed01823ab9bee9edf5ffe8ded54cf11780007` | Optional in the launcher. `CliLauncherPlayMuzzleFx` plays a particle at each bound barrel. The cockpit uses its original point light. |
| Group and trade-request cursor colors | `f58ed01823ab9bee9edf5ffe8ded54cf11780007` | Optional in the launcher. The targeting HUD uses the same pink and purple palette colors as the contact list. |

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
restored.

### FLSharp

Open **FLSharp…** in the launcher to enable waypoint labels, alignment of base
information, mission object cards, reputation percentages, copy and paste,
full pilot names, group exclusions when targeting the closest enemy, the
“No faction” caption, improved music and ambience previews, muzzle flashes on
every barrel, or group and trade-request cursor colors.
Each option starts off and is saved when you select **Play**. Subsequent
launches with `--no-launcher` use the saved options.

These features are adapted from [FLSharp by BC46](https://github.com/BC46/FLSharp).
The project uses the MIT license. See the notices in `third_party/flsharp`.

### Navigation and maneuver-panel fixes

Native adaptations of FLSharp at
`607fb19004774d5afa5d632d5ecda8c1e2c01577`:

- `HUD_Waypoint::Render` only checks arrival against records in the current
  star system, preserving waypoints at matching coordinates elsewhere.
- Nav-map waypoint/best-path actions do not snap to the player's own marker;
  ordinary clicked map positions remain valid destinations.
- `HUD_Maneuvers::UpdateInactive` refreshes button state when showing the
  maneuver panel after undocking, before its next normal update.
- Waypoint targets and information cards show their names instead of
  “Unknown Object”; mission waypoints use the mission caption. Player waypoint
  numbers follow the saved waypoint record and include the missing space.
- Random-mission waypoint information uses the first space objective, with
  the original selected objective as fallback.
- Base information cards keep bold formatting on category titles only, so
  the first ship, commodity or equipment entry aligns with the remaining rows.
- Mission-created solar information cards resolve descriptions from
  `MissionCreatedSolars.ini` by base or object nickname, without requiring
  coordinates. Missing descriptions fall back to the solar archetype.

Equipment and ship dealers show the required reputation as a percentage when
an item is locked. Text Strings Revision's percentage placeholder is supported;
original translations retain their text with the percentage appended. The
selected ship's requirement follows the displayed row after sorting.

Shared waypoint storage and camera/HUD layouts stay unchanged. Source notices
are in `third_party/flsharp`.

### Edit shortcuts and audio previews

Linux RichTextEditWin-based controls support Ctrl+C/Ctrl+V through SDL, with
existing input rules preserved. Copying preserves Unicode; pasting follows the same case, filter and length
rules as typed input.

Interface/ambience slider previews already had start triggers. They now stop on
release, page exit and revert/apply paths. Missing optional test archetypes are
skipped after a single lookup rather than repeatedly requested while dragging.

**Improved music and ambience previews** uses the live background track when
available. If it has ended, the slider can play its preview sample once. The
other background channel is muted for the preview and regains its current
volume when the sample ends or you release the slider or leave the page.
The original DATA includes a music sample. An ambience sample is only played
if the installed DATA defines it.

### HD HUD DDS compatibility

The native DDS reader accepts unit-depth 2D headers used by the HD
`backgroundpattern.tga` texture. Compressed surface uploads also accept whole
2x2 and 1x1 terminal mip levels; interior rectangles retain block alignment.
Without these fixes the menu background texture failed and buttons appeared
with a light opaque fill, while `HUD_targetingelement` failed at mip 10.

Both texture types support their complete mip chains through 1x1.

### Save-directory compatibility

The server save parser and client save-details window tolerate a ship archetype
missing from current DATA, following FLSharp's save_crash_fix. The parser skips
collision-group initialization for that missing ship and the details show an
empty ship name. This prevents null dereferences while browsing; it does not
restore missing mod content or guarantee that such a save can be played.


### Hidden target-view hotkeys

Next/previous sub-target commands are consumed without changing selection or
captions when their target-view button is hidden or inactive. This follows
FLSharp's sub_target_fix and keeps target/sub-target captions out of the
contact-list view. An open target view keeps its normal cycling behavior.


### Trade-request button animation

FLSharp's target_trade_blink_fix is adapted to the native HudTarget::Draw.
Manual trade-button rendering occurs only alongside the animated background
when normal HUD drawing is bypassed, preventing a duplicate draw during the
opening transition. Visibility checks remain.

### Trade-lane lights

The FLSharp equipment-light fix toggles existing ring light equips on shield
state transitions. It replaces the failing clear/recreate path, while keeping
initial effect creation and ring runtime updates.

### Equipment infocard refresh

After an inventory page rebuild recurses, only the settled nested pass writes
its infocard. Buying the last copy clears the vanished dealer-row selection,
so its neighbour is not implicitly selected by the rebuild. This adapts
FLSharp's equip_stats behavior without instruction patches, extra window
fields or a fixed refresh-count delay.
