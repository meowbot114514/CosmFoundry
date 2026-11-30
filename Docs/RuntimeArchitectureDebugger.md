# Runtime Architecture Debugger

`CosmArchTrace` + `SCosmArchWindow` add an in-game, Blueprint-Debugger-style
window that shows the live program structure behind each operation.

It is development tooling, not gameplay state. Capture starts the first time the
window is opened. Closing the window hides it but keeps recording, so operations
performed while flying are available when it is reopened. Use `PAUSE` (or
`CosmArchFreeze`) to stop recording explicitly; the trace is a bounded ring
buffer.

## Open / control

| Input | Action |
|---|---|
| `F10` | Toggle the architecture window |
| `CosmArchOn` | Show the window |
| `CosmArchOff` | Hide it (capture continues) |
| `CosmArch` | Toggle |
| `CosmArchClear` | Clear all captured spans |
| `CosmArchFreeze` | Freeze/resume capture |
| `CosmArchTab 0/1/2` | Operations / Call Graph / Structure |
| `CosmArchFocus` | Re-apply the debugger input mode |
| `CosmArchDump` | Write `Saved/CosmArchitecture.txt` |

The window is intentionally non-modal: game actions keep working while it is
open, so the user can press `M`, `6`, `7`, etc. and watch the resulting call
tree update. When the cursor is over the architecture panel, flight mouse-look,
colony-placement clicks and map-wheel zoom are suppressed so UI clicks do not
rotate the camera or trigger game actions; moving the cursor outside the panel
restores normal look/drag behavior.

## Pages

### 1. Operations

The left column lists recent top-level operations (newest first), with
category, span count, duration and an ACTIVE marker. Selecting a row shows its
execution stack on the right.

`FOLLOW` keeps the most informative recent operation selected (auto transfer
and node categories are weighted above tiny wrappers). Clicking a row turns
FOLLOW off so an older operation can be inspected.

### 2. Call Graph

The selected operation's spans are laid out by call depth. Each card shows the
function/scope name, count and total time. Edges are caller -> callee; the
active path is highlighted cyan.

### 3. Structure

Uses `TObjectIterator<UClass>` filtered to `/Script/Cosm*`. It lists modules,
classes, parent classes, function counts and `Exec` counts. New Cosm classes
appear automatically after a build; no separate architecture file is needed.

## Instrumentation

Add one line at the start of a function:

```cpp
COSM_ARCH_SCOPE_CAT(TEXT("MyOperation"), TEXT("AutoTransfer"));
```

or for an anonymous/general scope:

```cpp
COSM_ARCH_SCOPE(TEXT("MyOperation"));
```

Zero-duration markers (state transitions, ignition, capture, etc.):

```cpp
COSM_ARCH_EVENT(TEXT("NodeBurn/Ignition"), TEXT("Node"));
```

The current build instruments:

- PlayerController input/exec operations, map, VAB, landing/EVA, node chain,
  transfer planner and auto-transfer state machine.
- Auto-transfer phase markers: departure, coast, capture, circularize,
  mid-course, complete.
- Node burn ignition/complete.
- `CosmKepler::SolveState/StateToElements`, `UCosmOrbitSubsystem::RegisterBody/
  FindSOIBody/UpdatePositionsNow`.
- Vessel rails/manual transitions (`ToggleManual`, `ForceRailsState`,
  `SetUniverseState`, `SetDeepSpacePointMass`).
- `UCosmTimeSubsystem::SetUniverseTime/SetWarpIndex/SetWarpRateCap` (so any
  legacy time jump is visible).
- Origin `InitializeOriginAt/ApplyRebase`, planet/shell/global-map builds,
  VAB enter/exit/launch/save/load, colony placement, map open/close/select.

Low-level solver scopes are only recorded as children of a user operation;
they do not create root operations and cannot flood the list.

## Why this is "auto-changing"

Two independent discovery mechanisms keep the view current:

1. **Reflection structure**: classes/functions come from loaded UObjects, so
   new Cosm classes appear automatically.
2. **Live trace scopes**: every `COSM_ARCH_*` call creates nodes/edges from the
   actual execution path; new instrumentation appears in the graph without
   editing a layout or a static diagram.

## Limits

- C++ calls that are not instrumented are not visible. The window shows the
  program structure at the granularity of the scope macros.
- The trace is a bounded development buffer (96 operations, 3000 spans per
  operation). Old data is discarded.
- Only game-thread Slate reads snapshots; trace writers use a critical section,
  so worker-thread scopes are safe but add locking overhead while enabled.
- The graph is a presentation layer; it never mutates simulation state.
