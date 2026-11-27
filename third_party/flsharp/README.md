# FLSharp behavior adaptations

Source: https://github.com/BC46/FLSharp
License: MIT; copyright notice retained in LICENSE.

Closest Enemy excludes hostile player group members, adapted from
`fa0894c229e20e1b1901bada32d1c76163e3e6d1` into the native client scanner
selection (`FClientShipGameobj::PickNextTarget`). Windows hooks and layouts
are not imported. Common's reputation/AI predicate remains unchanged.
