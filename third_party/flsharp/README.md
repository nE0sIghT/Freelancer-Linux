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
