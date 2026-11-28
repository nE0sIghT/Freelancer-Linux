# Sources for HD components and native enhancements

The [HD feature guide](hd_edition.md) explains how to use these features.
The tables below distinguish downloaded data, native adaptations and
features evaluated for this port.

## Freelancer: HD Edition and Jason's Freelancer Patch

[HD Edition 0.7.1][hd] is maintained by BC46 and contributors.
The [pack manifest](../linux/tools/hd_packs.json) records the source
repository, full commit, attribution and expected file identity of each
download. The HD Edition release does not carry a blanket license.
The base interior, character, interface, draw-distance and text packs
list their grants and third-party credits individually in the manifest.

| Feature | Source | Native consumer and disposition |
| --- | --- | --- |
| 0.7.1 graphics and standalone textures | HD Edition graphics and separate pack pins in the manifest | `install_hd_pack.py` overlays enumerated DATA entries. The full graphics set supersedes the earlier interior, character and interface texture packs. |
| HQ Music and HD Movies | FLHQmusics Remaster and HD Edition, pinned in the manifest | `install_hd_pack.py` installs the selected tracks or movies. The movie installer preserves the New Disc publisher logo and muxes the original Russian soundtrack into the HD main intro. |
| Data draw distances and English text | Separate draw-distance and Text Strings Revision pack pins. The first credits Jason Hood's patch. | `install_hd_pack.py` overlays the selected DATA records and converts the text updates to native resource data. |
| Shader preset | HD Edition [ReShade preset][preset] and the [pinned shader manifest](../linux/tools/hd_shader_files.json) | The launcher configures equivalent effects for the native [vkBasalt build](../linux/appimage/build-vkbasalt.sh). Original shader notices accompany their sources. |
| MSAA, AF, VSync, frame limit and screenshots | Native port implementations | RP8 selects supported color/depth sample counts and consumes the AF setting. DXVK handles presentation settings. The Linux renderer saves screenshots as PNG. |
| Widescreen FOV, HUD positioning and display mode | HD Edition credits Jason Hood's JFLP, HudShift and Freelancer Advanced Widescreen HUD | The port implements aspect-aware camera and HUD behavior in `hud_widescreen` and live display changes in the client. |
| NPC shields, loot, storyline loadouts, patrols and sun death zones | [HD Edition changelog][changes] and [installer options][options] | Host loadouts, mission spawns, `LoadLootProps` and `ZONE::GetDamage` consume these records. The changes are documented in the [gameplay scope](hd_edition.md#gameplay-options-in-hd-edition) and excluded from the graphics download. |
| THN scenes and ALE effects | [HD Edition changelog][changes] and the [Gas Miner menu scene][gasminer] in 0.7.1 | The optional HD Menu Scene Fix downloads the Gas Miner scene for Thorn to play. The graphics pack selects all 37 ALE files in the pinned DATA tree for Alchemy. THN scripts are managed separately. |
| JFLP scene and other runtime fixes | JFLP documentation and HD Edition credits. Individual source revisions and redistribution terms are unverified. | The native client and Thorn play the scenes. Individual JFLP fixes require a verified source or an observable per-scene specification. |

HD Edition 0.7.1 contains `EXE/jflp.dll` (Git blob
`77ab0614c01d3516d07a089f0f127f412a303b4b`). There is no verified source
build for this binary. JFLP is credited to [Jason Hood][jflp]. The port
downloads the selected assets and uses its native engine and client code.

## flplusplus

The native references use [flplusplus at e7a8593][flpp], by Callum McGing
and contributors, under the [BSD 3-Clause license](../third_party/flplusplus/LICENSE).
HD Edition 0.7.1 contains `EXE/flplusplus.dll` (Git blob
`6e522ef16ee9882953ab9bdae37c34087041af08`). Its exact source revision is
unverified.

| Behavior | Native consumer and disposition |
| --- | --- |
| `lod_scale` and `pbubble_scale` | Optional launcher controls feed the small-object draw list in `space_scene_obj_draw.cpp` and detail checks in `particle_effect.cpp` and `beam_effect.cpp`. |
| Save directory and `Restart.fl` policies | The native user-path and server account code manage these files. Changing the account root and restart-save lifecycle was evaluated separately and the original policies are retained. |
| HUD scale and dealer preview zoom | The client uses aspect-aware HUD positioning and the existing `PlaceCamera` path in `ship_view_control.cpp`. The extra scaling and dealer zoom options are outside the current adaptations. |
| Standalone THN command, startup and Windows fixes | The port has its own launcher, native movie and sound backends, and THN scene loader. The standalone Windows THN launcher and platform-specific hooks are outside this port's adaptations. |

## FLSharp

The references below are to [FLSharp by BC46][fsl], under the
[MIT license](../third_party/flsharp/LICENSE). The HD Edition 0.7.1
payload identifies `EXE/FLSharp.dll` as Git blob
`57ff47b98cfacf8bc0a4f656b045a8b39381ca9e`. The published
[v0.8 source tag][fsv08] documents that version. The native adaptations
are pinned independently. See also the
[FLSharp notices and source links](../third_party/flsharp/README.md).

| Behavior | Source | Native consumer and disposition |
| --- | --- | --- |
| Closest enemy skips group members | [Group targeting revision][fsgroup] | Optional check in `FClientShipGameobj::PickNextTarget`. |
| Formation-list hotkey | [Formation revision][fsformation] | `HudTarget::OnEvent` has a formation command. The upstream live-leader rule has no verified native adaptation. |
| Third-person camera switches and tradelane stutter | [607fb19][fs607] | Native third-person solver uses one-frame displacement during reset and measured tradelane travel direction. |
| Frame-rate-aware third-person motion | [Camera revision][fscamera] | Native third-person solver scales angular limits by frame time. |
| Long pilot names | [Pilot-name revision][fspilot] | Optional full captions in client info, communications and cargo-demand displays. |
| Waypoint arrival, map snapping and maneuver refresh | [607fb19][fs607], `waypoint.cpp` and `maneuver_frame.cpp` | `HUD_Waypoint` checks the system. `nn_navmap_input.cpp` filters the player marker in both route commands. `HUD_Maneuvers::UpdateInactive` updates the buttons when shown after undocking. |
| Waypoint captions and mission goals | [607fb19][fs607], `waypoint_names.cpp` | Optional labels and numbering in the waypoint HUD and mission caption resolution in the client. |
| Base info, mission-solar cards and required reputation | [607fb19][fs607], `base_info.cpp`, `infocards.cpp`, `rep_requirements.cpp` | Optional presentation changes in `nn_help.cpp` and `nn_dealer.cpp`. |
| Clipboard and factionless captions | [607fb19][fs607], `copy_paste.cpp` and `blank_faction.cpp` | Optional native shortcuts in the shared text editor and a localized caption in Current Information. |
| Audio previews | [f58ed01][fsf58], `test_sounds.cpp` | `nn_preferences.cpp` manages preview lifetime and optionally pauses and restores the other background audio channel. |
| Muzzle flashes and firing sounds | [f58ed01][fsf58], `flash_particles.cpp` and `projectiles.cpp` | Optional per-barrel particle flashes and one sound emitter per contributing launcher in `cli_projectile_fx.cpp`. |
| Group and trade cursor colors | [f58ed01][fsf58], `cursor_colors.cpp` | Optional uses of the contact-list colors in the targeting HUD. |
| Player ship and tradelane ring lights | [f58ed01][fsf58], `player_lights.cpp` and `trade_lane_lights.cpp` | Optional player ship ownership check in `FCliLightEquipFx::Activate`. `TradeLaneSolarLaneSwitch` restores existing lane equipment lights after disruption. |
| Save fixes, hidden sub-target hotkeys and trade button | [f58ed01][fsf58], `save_crash.cpp`. [607fb19][fs607], `sub_target.cpp` and `target_trade.cpp`. | The native save parser/browser handle missing ship archetypes. The target HUD respects sub-target visibility and draws the trade button once. |
| Equipment infocards | [607fb19][fs607], `equip_stats.cpp` | `NnInventory::RefreshItemList` derives the infocard from the settled selection. |
| Mounted weapon animations | [f58ed01][fsf58], `weapon_anim.cpp` | Optional launcher FX opens `use_animation` on the mounted model, or on the ship for a name prefixed by `_`. EngBase resolves tracks on the selected instance and ticks them with the owning root. |
| Shield capacity display and light cap | [f58ed01][fsf58], `shield_capacity.cpp` and `light_limit.cpp` | The inventory and RP8 are the relevant display and lighting consumers. These upstream changes have no native launcher options. |
| Other Windows patch hooks | [f58ed01][fsf58] | The native client owns input, resolution selection and multiplayer transport. Synchronization, server filtering, UI animation and Windows-specific crash patches require separate behavior evidence before adaptation. |

[hd]: https://github.com/FLHDE/freelancer-hd-edition/tree/45145d95bf1c675772373e510e1d535eedfdee37
[preset]: https://github.com/FLHDE/freelancer-hd-edition/blob/45145d95bf1c675772373e510e1d535eedfdee37/EXE/ReShadePreset.ini
[changes]: https://github.com/FLHDE/freelancer-hd-edition/blob/45145d95bf1c675772373e510e1d535eedfdee37/CHANGELOG.md
[options]: https://github.com/FLHDE/freelancer-hd-edition-installer/blob/4ebc926e4dad6ffa8143c11e1251ba89644d5ff8/mod_options.iss
[gasminer]: https://github.com/FLHDE/freelancer-hd-edition/blob/45145d95bf1c675772373e510e1d535eedfdee37/DATA/SCRIPTS/INTRO/gasminer3.thn
[jflp]: http://adoxa.altervista.org/freelancer/
[flpp]: https://github.com/TheStarport/flplusplus/tree/e7a859301978e40fb915ac1d08384d437868e177
[fsl]: https://github.com/BC46/FLSharp
[fsv08]: https://github.com/BC46/FLSharp/tree/5851eff3a1493dd73cfd871e456bbeb5c8c3711b
[fs607]: https://github.com/BC46/FLSharp/tree/607fb19004774d5afa5d632d5ecda8c1e2c01577/src
[fsf58]: https://github.com/BC46/FLSharp/tree/f58ed01823ab9bee9edf5ffe8ded54cf11780007/src
[fsgroup]: https://github.com/BC46/FLSharp/commit/fa0894c229e20e1b1901bada32d1c76163e3e6d1
[fsformation]: https://github.com/BC46/FLSharp/commit/78f5b1f2490e31600b810f00cb0e8209460a823d
[fscamera]: https://github.com/BC46/FLSharp/commit/03056fdc711b88102c3ddf43fde40d55c9457333
[fspilot]: https://github.com/BC46/FLSharp/commit/d662526c610222bbc5641482eac64424f0a25204
