# S9 · Scaled system (365 days per year) — investigation record

Status: **not shipped**. The shipped system keeps `a = 2.5e8 m`, a 1.48-day
year and a 24-hour day. This file records what the scaled configuration
needs so a future pass does not have to rediscover it.

## Target configuration (option B)

| Body | semi-major axis | rotation |
|---|---|---|
| Foundry-1 | 9.812e9 m (365.0 d year) | 86,400 s (24 h) |
| Ember | 5.494e9 m | unchanged |
| Ceria | 1.766e10 m | unchanged |
| Cinder | 2.551e10 m | unchanged |
| Foundry SOI | 6.0e10 m | — |

Result: **365.0 self-rotations per orbit** with the surface co-rotation speed
unchanged at 145 m/s, so landing guidance needs no retuning. This is the only
configuration found that satisfies both.

Rejected alternatives:

| Option | Day | Orbit | Rotations | Cost |
|---|---|---|---|---|
| A (KSP-like) | 6 h | x15.6 | 365 | co-rotation 582 m/s, breaks 3 landing tests |
| 12 h compromise | 12 h | x24.7 | 365 | co-rotation 291 m/s, breaks 4 landing tests |
| C | 24 h | x10 | 47 | only ephemeris tests break |

## What already works under the scaled configuration

- `EphemerisAndRebase` — passes after re-recording the stock epoch
  (periapsis 9.71388e9 m, speed 1974.604 m/s).
- `AutoTransferToDustmoon`, `PadToDustmoon` — pass.
- Capture design against the executed finite burn (RK4 over the burn window)
  and the 0.85/0.70 SOI bound on the capture apogee.
- Whole-trip delta-v gate with an Oberth-aware capture cost
  (`v_arrival = sqrt(Vinf^2 + 2 mu/r_p)`, `dv = v_arrival - v_circular`).

## Remaining blockers

### 1. `BackgroundTransferAfterSwitch` — capture ends outside Dustmoon's SOI

Last measured: capture guard need 1060 vs available 2332 m/s (passes), the
burn delivers its full 1063 m/s (`delivered=1`), and the final orbit is still
Pe 161.8 / Ap 1062.3 km against a 1478 km SOI. The capture node itself is
bounded, so the excess is added *after* it — the arrival circularise /
periapsis-raise chain — or the raise bisection's vis-viva estimate diverges at
this scale.

Next instrument: log the captured elements at each stage (post-capture,
post-raise, post-circularise) rather than only the final orbit.

### 2. `InterplanetaryWindow` — times out after the arrival jump

The jump fires (`jumped 23905996 s to the arrival`, 239.1 s of wall clock
saved) and the departure is solved; the timeout is in the end game, where the
220 s step budget is consumed by SOI entry, capture and circularisation.

Next step: allow the same clock jump for the end-game waits, or give that step
a budget appropriate to the scale.

## Fixes found while doing this (shipped, useful at any scale)

- The transfer now warps for a burn it armed itself: warp ownership is held by
  the player controller and is false during automatic legs, so every
  `RequestWarp` was a no-op and long legs advanced at roughly 1x.
- Long coasts jump the clock to shortly before the planned arrival instead of
  warping across millions of seconds.
- `CosmBurnDiag` logs every node burn's ignition (target dv, direction, thrust,
  mass, stage, fuel) and completion (delivered, elapsed), and
  `CosmAutoDiag` reports the capture aim, the trip budget and the capture guard
  inputs.
- `CosmMemDiag` reports RAM, peak, built terrain chunks, fleet records, live
  vessels and live UObjects once a minute.