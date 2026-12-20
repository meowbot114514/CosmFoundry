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
## Update 2026-12-19: what the 183-day scale needs

The 183 scale was applied again (all four planet orbits, star SOI, Ember's retrograde
spin corrected to 12 h) and measures **50 of 51** gameplay tests. Only
`InterplanetaryWindow` fails, and it is a transfer-flow problem, not a scale problem:

```
heartbeat phase=2 nodeValid=1 nodeValidTime... waiting=0 warpToTarget=0 autoBurn=0 warpIdx=0
CosmAutoDiag: coast node valid=1 nodeTime=37775903 now=37775843 waiting=0 warpToTarget=0 autoBurn=0 stale=-60
```

The maneuver node is re-armed **every frame** at exactly `Now + 60`: `nodeTime` and
`now` advance together while `stale` stays at -60, so the ignition never falls due and
the coast sits at 1x forever.

Ruled out this round:

- `StartAutoLeg` re-entry: instrumented, it is called **once** per leg (`StartAutoLeg call #1`).
- The speculative sibling mid-course block: removed entirely, failure unchanged.
- A stale node whose time has passed: the watchdog for that never fired, because the
  node time is always in the future.

Still open: which site rebuilds the node at `Now + 60` each frame. The remaining
suspects are the sibling centre-branch in `UpdateAutoTransfer` (`DepOffsets[0] = 60`,
`BestDep = Now + 60`) and the capture-arm path (`TryRaiseCapturePeriapsis` /
`BeginCapture`, `NodeTime = Now + 30`). Next instrument: log a counter per
`RebuildManeuverNode` call site, or dump a stack trace the first time the armed node
time equals `Now + 60`.

Numbers for the scaled system (all solar days now within 0.3 percent of the spin):

| Body | Orbit | Spin | Rotations/orbit | Solar day |
|---|---|---|---|---|
| Foundry-1 | 6.1925e9 m (183.0 d) | 86,400 s | 183.0 | 86,875 s (24.1 h) |
| Ember | 3.468e9 m (76.7 d) | 43,200 s | 153.4 | 43,483 s (12.1 h) |
| Ceria | 1.1147e10 m (442.0 d) | 72,000 s | 530.4 | 72,136 s (20.1 h) |
| Cinder | 1.610e10 m (767.2 d) | no surface | - | - |

**Resolved 2026-12-20**: the 183-day scale is the default configuration and the
interplanetary leg now flies end to end. Three defects were in the way, each hidden
behind the one before it:

1. The centre branch re-armed its node at `Now + 60` on every frame, so the ignition
   never fell due. The branch now refuses to run while a node is armed.
2. An expired node (ignition 4.6 million seconds in the past, never fired) still
   counted as armed and blocked that branch, so the leg flew the escape burn alone
   and missed the destination by nine million kilometres. Expired nodes are dropped.
3. `GetWarpCap` returned 1x for the whole target sphere, making a capture burn
   scheduled at the next apsis unreachable; and when the destination orbit was
   already circular, the circularise step rebuilt the route instead of finishing the
   leg, which stopped the transfer outright. The cap now scales with altitude above
   200 km, and a no-burn circularise finishes the leg.

`CosmFoundry.Flight.InterplanetaryWindow` asserts the capture again (no limitation
escape hatch), and the suite is green: editor 161/161, gameplay 51/51.