# Node-Only Lunar Mission

This document describes the C402 lunar flight path: every orbital change is a
maneuver node executed by the normal burn/warp machinery. There is no
`SetUniverseState`, `ForceRailsState`, or direct circular-orbit helper in the
mission flow.

## Flow

1. **Departure node** (`MissionMoonTransfer`, key `1`)
   - Builds the Hohmann/phase-window plan around Foundry-1.
   - The base Hohmann plan arrives at the moon's centre (an impact). A small
     coordinate-descent targeter perturbs the node's prograde/normal/radial
     delta-v until the patched-conic encounter has a safe periapsis
     (default 120 km above Dustmoon).
   - The node is executed by `StartNodeBurn(true)`: warp to ignition, SAS
     align, auto throttle, stop at the planned delta-v.
   - Time is advanced to T-120 s before the window; this is only a time jump,
     not an orbit write.

2. **Transfer coast**
   - The vessel returns to analytic rails and coasts at x1000.
   - The normal patched-conic SOI transition re-roots the conic from
     Foundry-1 to Dustmoon.

3. **Capture node** (created automatically on moon SOI entry, or by key `2`)
   - Reads the actual hyperbolic moon-relative elements.
   - Places a node at periapsis and sets a retrograde delta-v equal to
     `v_periapsis - v_circular`.
   - `StartNodeBurn(true)` warps to the node and burns. The resulting orbit
     is bound and near-circular; the C402 run produced
     `Pe 116 km / Ap 127 km / e 0.008`.

4. **Landing**
   - The existing `L` landing transition is used from the low lunar orbit.
     This is the game's surface handoff, not an orbit-changing tool.

## Reference-frame audit

The following frame bugs were found and fixed:

- **Target capture while still outside the target SOI.** `CaptureRouteTarget`
  used `Vessel->GetUniverseVelMps()` as if it were target-relative, but it is
  relative to the vessel's current SOI body. It now converts through absolute
  velocity (`current SOI velocity + body-relative velocity - target velocity`).
  Target captures also no longer fire on the arrival clock alone; the vessel
  must actually be inside the target SOI.
- **Parent capture velocity.** `CaptureRouteParent` now uses the same absolute
  conversion instead of assuming the vessel's current SOI is the centre.
- **Warp safety closing speed.** `ComputeSafetyWarpCap` mixed body-relative
  vessel velocity with absolute body velocity. It now adds the current SOI
  body's velocity first.
- **`GetBodyRelativeState` for a non-current body.** It now converts the
  stored body-relative velocity into the requested body's frame. The old code
  returned a velocity containing the moon/planet orbital speed.
- **Hyperbolic rails.** `CosmKepler` previously rejected every hyperbolic
  state (`StateToElements` returned false and `SolveState` only handled
  ellipses). A lunar flyby therefore dropped to the manual integrator, which
  cannot time-warp. `SolveState` and `StateToElements` now support
  `a < 0, e > 1` with the hyperbolic anomaly formulation, so the vessel can
  coast and place a capture node inside the moon SOI.
- **Node elements on a hyperbolic arc.** `RebuildManeuverNode` now accepts a
  negative semi-major axis, uses `|a|` for its planning horizon, and reports
  hyperbolic results instead of rejecting them.

## C402 validation

- `CosmMission: lunar node tuned dP=300.0 dN=-307.0 dR=-200.0 Pe=720 km`
- `CosmMission: lunar departure node dV=1415.1 m/s`
- `CosmVessel: SOI transition Foundry-1 -> Dustmoon at 1478 km, v 1657 m/s`
- `CosmMission: capture node T-794 s dV=994 m/s Pe=121 km r=721 km`
- `CosmMission: node-only lunar capture complete Pe=116 km Ap=127 km e=0.008`
- `CosmLand: landing body=Dustmoon ... alt=121.3 km ... sharedEVA=1`

## Notes

- The near-body warp safety cap is 4x inside a body's near zone; the node
  warp request itself is capped at x1000 (`kMaxAutoNodeWarpIndex = 6`).
- The departure window is reached with a time jump to T-120 s; the remaining
  wait still uses the normal node warp.
- A physical powered descent below the landing gate is not implemented as a
  node sequence yet; `L` hands off to the shared surface world.
