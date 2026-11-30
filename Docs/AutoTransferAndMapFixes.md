# Target Auto Transfer, Map Orbits and Surface Fixes

## Target-driven auto transfer

The 3D map body menu now has an **ENABLE AUTO TRANSFER** button next to
**SET AS TARGET**. It uses the same `NavigationTarget` as Target/AntiTarget
SAS.

- `StartAutoTransferTo(Target)` builds a patched-conic route and starts the
  first leg.
- Legs are executed only with `StartNodeBurn` and time acceleration; the
  generic route types are Local, Sibling and ParentReturn.
- The generic state machine is `UpdateAutoTransfer`.
- `[7]` toggles the same automatic transfer for the current target.
- The old `[1]`/`[2]` lunar mission remains a shortcut, and `[2]` now creates
  a capture node instead of writing a circular state.

Interplanetary escape legs search successive departure windows until the
parking-orbit tangent and the heliocentric VInf agree (dot >= 0.8). Local
moon transfers use the existing numeric departure targeter.

## Map orbit display

Two separate causes:

1. A hyperbolic vessel conic was still fed to `SampleEllipse` in
   `DrawVessel`. `SampleEllipse` rejects it and the orbit disappears. The
   vessel branch now checks `A > 0 && e < 1`; hyperbolic states use
   `SampleHyperbola`.
2. At some zoom/angles a thin line can be hidden by a body silhouette or the
   map bloom. The vessel orbit now also draws a foreground companion line
   and a sparse ring of foreground dots, and the map camera has bloom
   disabled.

The live vessel orbit is additionally painted as a **screen-space 2D
polyline** by `ACosmSystemMapHUD::DrawVesselOrbit2D`. This is independent of
scene depth, so the line stays visible when the 3D orbit is edge-on or passes
behind a body. Ellipses sample mean anomaly; hyperbolas walk true anomaly from
asymptote to asymptote. The map info panel shows `Pe` and `e (escape)` for a
hyperbolic conic instead of a negative `Ap` and a NaN period.

`ACosmSystemMapHUD::DrawBodyOrbits2D` now paints every body orbit with the
same screen-space method. The focused body's orbit is at full colour and
thickness; other bodies are dimmed. This removes the disappearing/broken
planet orbit rings that the depth-tested debug lines produced at system zoom.

## Maneuver node auto-warp

`AUTO BURN` no longer warps to the node by itself. The node panel and the
CONTROLS panel now have an **AUTO WARP** toggle, default **OFF**. With it off,
pressing AUTO BURN while the node is still far away only prints
`Node is T-... away. Press WARP or enable AUTO WARP.` The explicit `WARP`
button always works.

`NODE+` is available from the node panel, the CONTROLS panel and the `;` key.
The map keeps a chain of the previous `NODE+` stages: previous stage markers
and their predicted orbits are drawn dim purple, the active stage is bright,
and each marker is labelled `NODE n`.

### Editing any stage

`[` / `]` (or the `STAGE-` / `STAGE+` buttons) select an earlier stage of the
chain. The node panel shows `STAGE n/m` and all T+/T-/P/N/R edits apply to the
selected stage. Moving a stage shifts the following node times by the same
amount; changing its dV rebuilds the following stages on the new predicted
orbit. The map highlights the selected stage in cyan with an `EDIT NODE n`
label. `EXEC` / `WARP` / burns use the selected stage; executing a stage
consumes the chain.

Map clicking is no longer limited to the first orbit. Every stage base orbit
(stage 0 = live vessel orbit, stage n = the previous stage's predicted orbit)
is hit-tested; clicking one selects that stage and moves its node point to the
clicked time. Clicking the final preview orbit, when no base orbit is near,
appends the next stage at that point.

### Multi-stage ignition planning

Each node has its own `AUTO BURN`. The selected stage is the burn target; the
panel shows its own countdown and ignition time. The `NEXT 1` line is only the
suggested head of the queue.

```text
EDIT 2/2  T0.4h  dV 50 m/s
P 50  N 0  R 0  BURN 1.0s  IGN T0 4s  AUTO WARP OFF
NEXT 1  dV 50
```

With `AUTO WARP OFF`, pressing `AUTO BURN` **arms** the burn and waits at 1x
until the ignition time; it no longer aborts just because the node is far away.
`WARP` can jump manually, and `AUTO WARP ON` makes the same button warp. Before
arming, the controller verifies that the selected node's base state matches
the current trajectory; if it does not, the burn is rejected with
`execute the previous stage first`.

The map paints the selected burn stage cyan (`EDIT n`) and the queue head green
(`NEXT n`). `EXEC` (or `\`) executes the selected node, rebases the remaining
stages onto the actual post-burn orbit, and selects the new head. A completed
finite `AUTO BURN` restores the stages after the burned node the same way.


Deep space is defined as a vessel whose rail parent is the root star
(heliocentric conic). On that orbit the auto coast requests the x100000 preset
(the safety cap still applies), instead of stopping at x1000. Two caps keep
large steps safe:

- The per-frame safety cap slows the warp as the vessel closes on the target
  SOI (`UpdateWarpSafety`, `ToSoiSec * 20`).
- Phase 2 drops to 1x as soon as the capture SOI is reached, before the rail
  re-root and capture node are built. Otherwise a single x100000 frame crosses
  the whole SOI and the universe-time retry window expires instantly.

Near a planet/moon the existing proximity cap (x4 inside the near zone) is
unchanged.

## Surface display

- The EVA local tile was anchored at the planet sea-level datum. A landing
  below that datum (Dustmoon craters can be -1 km or lower) put the character
  under the terrain. Dry/airless sites now use `bAlignToPlanetSeaLevel=false`,
  so the tile is anchored at the local patch minimum and the landing site is
  above the mesh.
- The initial EVA view used a fixed world-space `FRotator(-18,45,0)`, which
  looked at the sky when the local up was not world +Z. It now looks along
  the local east/down tangent frame.
- Night fill light is raised from 0.04 to 0.11 so the regolith is readable
  without turning night into day.
- High-detail chunk meshes no longer cast self-shadows (they produced a
  dense grid of shadow-acne lines). Skirt colors match the terrain palette
  instead of near-black.

## Testing

All tests after this change launch with:

```text
-CosmInfiniteFuel
```

`GetNodeBurnTiming` also budgets the full burn duration when infinite fuel is
active, instead of clamping to the nominal tank capacity.

## Planet-to-planet auto transfer (C433/C434)

The sibling route no longer relies on the escape conic for heliocentric
phasing. After the origin SOI transition:

1. The centre leg scans departure times over the next day and time-of-flight
   around the Hohmann value, solving Lambert's problem from the actual
   heliocentric state.
2. Each Lambert solution is offset from the target centre by the required
   impact parameter, so the flyby periapsis starts at the parking radius.
   This is required for small SOIs such as Cinder (150 km).
3. `DesignLunarDepartureNode` refines the residual periapsis error.
4. The node is executed at its predicted state, then the normal coast and
   target-SOI capture run.

`TryRaiseCapturePeriapsis` runs at target SOI entry. If the actual conic
still impacts (for example because the heliocentric phase is a few hundred
kilometres off), a tangential node at the entry state raises the periapsis
to the parking radius before the circularisation node. This is a normal
manoeuvre node; nothing writes the vessel state directly.

Map orbit display: `ACosmSystemMapHUD::DrawVesselOrbit2D` now paints the live
orbit as a screen-space polyline. Ellipses sample mean anomaly; hyperbolas
walk true anomaly between the asymptotes. The line remains visible when the
3D debug line is edge-on, depth-occluded or bloomed out.

5. The arrival capture now inserts into a **transfer ellipse** (Pe at the
   parking radius, Ap up to 0.85 SOI or 4x Pe), then a second circularization
   node at periapsis lowers the apoapsis. The old single burn skipped the
   orbit-change/circularization process.
6. The centre Lambert scan was widened to departure offsets up to three days
   and 0.35-2.4x Hohmann time of flight, which makes reverse/inbound phasing
   more reliable.

Validated results (infinite fuel):

```text
Foundry-1 -> Dustmoon  final Pe/Ap  80 km, e 0.000 (local Lambert)
Foundry-1 -> Ceria     final Pe/Ap 202 km, e 0.000 (ellipse capture + circularize)
Ceria -> Foundry-1     final Pe/Ap 200 km, e 0.000 (reverse, same process)
Foundry-1 -> Ember     final Pe/Ap  80 km, e 0.000 (airless)
Foundry-1 -> Cinder    final Pe/Ap  71 km, e 0.000
Foundry-1 -> Ceria -> Vesper  final Pe/Ap 218 km, e 0.000
```

C440 re-ran Foundry-1 -> Ceria with the deep-space coast at x100000. The
150,819 s centre leg completed in about 2 s of real time, entered the Ceria
SOI exactly at 16,827 km, and captured at Pe/Ap 198 km.

The local leg now uses the same Lambert scan when the phase-window Hohmann
guess cannot reach a small SOI. `DesignLocalLambertNode` scans one parking
orbit of departure times, offsets the aim point by the target impact
parameter, and rejects any post-node conic that would hit the origin body.
The old numeric departure targeter remains as a fallback.

## No-teleport guarantee

The target auto transfer is node/throttle-only:

- `ExecuteAutoNode` calls `StartNodeBurnNode`: it warps to the ignition time,
  aligns with SAS NODE and burns the planned dV with the normal engine.
- The old `ExecuteNodeData` (universe-time jump + direct state assignment) was
  removed. The automatic path contains no `SetUniverseTime`,
  `InitializeInUniverse` or `ForceRailsState` call.
- The departure/window search no longer jumps universe time; the vessel waits
  in its parking orbit and the node burn warps to the departure.
- The legacy `EXEC [8]` transfer teleport was disabled with a message pointing
  at the automatic transfer. Remaining direct state writes are explicit
  debug/test shortcuts (`HOME 200`, `CosmEscape`, `MissionCircularize`, the
  legacy `CosmTransferWarp`/`MissionMoonTransfer`), not the auto transfer.
- Capture, raise, circularization, local, escape and centre nodes all use the
  same finite node-burn executor. Subsequent nodes are planned from the actual
  post-burn state, so finite-burn errors are corrected by the next node.

## Runtime architecture debugger

C456+ adds a Blueprint-Debugger-style in-game architecture window (Docs/RuntimeArchitectureDebugger.md). It records live COSM_ARCH_SCOPE call trees for user operations and auto-transfer phases, lays them out as a call graph, and lists reflection-discovered Cosm modules/classes. Open with F10 or CosmArchOn; tabs can also be selected with CosmArchTab 0/1/2. This is developer tooling only and does not mutate simulation state.


### Input conflict found by the architecture debugger

The debugger's call trace showed that plain 7 was bound to both AutoTransfer and the legacy WarpTransfer time jump. The legacy window jump is now debug-only on Shift+7; plain 7 runs the node-only auto transfer and no longer calls SetUniverseTime. The legacy WINDOW/EXEC control-panel buttons were removed from the default control panel.

