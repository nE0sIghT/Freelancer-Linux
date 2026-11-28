# FLSharp behavior adaptations

Source: https://github.com/BC46/FLSharp
License: MIT; copyright notice retained in LICENSE.

Closest Enemy excludes hostile player group members, adapted from
`fa0894c229e20e1b1901bada32d1c76163e3e6d1` into the native client scanner
selection (`FClientShipGameobj::PickNextTarget`). Windows hooks and layouts
are not imported. Common's reputation/AI predicate remains unchanged.

Third-person angular acceleration/interpolation limits are scaled by frame time
relative to 60 FPS, adapted from `03056fdc711b88102c3ddf43fde40d55c9457333`
(`camera_motion_fix`, BC46; upstream credits the FLUF camera acceleration fix
by Aingar). The native solver uses local scaled limits rather than hooks or
mutating/restoring camera configuration. Initialization remains unscaled.

Pilot names in information, comms and cargo-demand windows use the full native
caption builder, falling back to the short display name and clearing the shared
caption scratch buffers afterwards. Adapted from
`d662526c610222bbc5641482eac64424f0a25204` (BC46); target-panel fallback is kept.

Third-person camera switching compensates one frame of ship displacement, with
trade-lane direction from observed movement and lane speed. Adapted from
`607fb19004774d5afa5d632d5ecda8c1e2c01577` (BC46). The native port uses an explicit
reset-solve argument, lifetime-aware target watcher and the existing cinematic
letterbox guard, without patching camera vtables or layouts.

Waypoint fixes require the waypoint's system to match before arrival/removal,
and ignore the player marker when snapping a waypoint/best-path target.
Maneuver buttons refresh as the frame becomes visible after undocking. These
behaviors are adapted from `607fb19004774d5afa5d632d5ecda8c1e2c01577`,
`src/waypoint.cpp` and `src/maneuver_frame.cpp` (BC46).

Linux Ctrl+C/Ctrl+V in shared edit controls uses SDL clipboard APIs and the
existing typed-character path (case/filter/length rules). Counterpart of
`src/copy_paste.cpp` at `607fb19004774d5afa5d632d5ecda8c1e2c01577`; no Win32
clipboard allocation or hook code imported.

Optional interface/ambience audio previews stop on slider release and options
exit; unavailable test archetypes are checked once instead of retried each
slider update. Adapted from `src/test_sounds.cpp` at
`f58ed01823ab9bee9edf5ffe8ded54cf11780007` (BC46).
The optional native music and ambience preview behavior follows the same source.
The mixer applies temporary output muting and clears it on one-shot completion
or an explicit stop.

Missing ship archetypes in saves no longer dereference null during server
save-directory scanning or client save-detail selection. Adapted from
`src/save_crash.cpp` at `f58ed01823ab9bee9edf5ffe8ded54cf11780007` (BC46).
Valid archetypes keep the existing group-list fills and display-name path.

Sub-target next/previous hotkeys require the corresponding target-view button
to be active and visible before refreshing target captions. Adapted from
`src/sub_target.cpp` at `607fb19004774d5afa5d632d5ecda8c1e2c01577` (BC46).

The Request to Trade button is drawn manually only while the target-panel
scale animation bypasses normal HUD rendering, avoiding a duplicate draw.
Adapted from `src/target_trade.cpp` at
`607fb19004774d5afa5d632d5ecda8c1e2c01577` (BC46).

Current Information substitutes localized None (IDS3022) for the empty
fc_uk_grp display name (IDS197510), without changing faction identities.
Adapted from `src/blank_faction.cpp` at
`607fb19004774d5afa5d632d5ecda8c1e2c01577` (BC46).

Trade-lane disruption/restoration toggles the ring solar's CELightEquip
objects through their existing Activate notifications, instead of clearing
and attempting to recreate their effects. Adapted from `src/trade_lane_lights.cpp`
at `f58ed01823ab9bee9edf5ffe8ded54cf11780007` (BC46). Shield-state counter updates,
initial lane effects and ring-runtime tail remain unchanged.

Equipment infocard refresh suppresses the stale outer pass after inventory
pagination recurses. When a purchase exhausts dealer stock, the removed row's
selection is cleared immediately. Adapted from `src/equip_stats.cpp` at
`607fb19004774d5afa5d632d5ecda8c1e2c01577` (BC46). The native implementation
uses list/selection state instead of upstream's timed two-pass dealer gate.

The optional muzzle-flash setting plays a particle at each bound barrel in
external views. Adapted from `src/flash_particles.cpp` at
`f58ed01823ab9bee9edf5ffe8ded54cf11780007` (BC46). The port uses the native
particle lifecycle and keeps the cockpit point light.

The optional targeting cursor colors use the contact palette for group
members and incoming trade requests. Adapted from `src/cursor_colors.cpp`
at `f58ed01823ab9bee9edf5ffe8ded54cf11780007` (BC46). The tint is applied
while drawing the selected cursor sprite.

The optional multi-barrel firing sound fix counts one emitter per launcher
when averaging firing positions and setting attenuation. Adapted from
`src/projectiles.cpp` at `f58ed01823ab9bee9edf5ffe8ded54cf11780007` (BC46).
