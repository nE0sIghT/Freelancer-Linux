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
