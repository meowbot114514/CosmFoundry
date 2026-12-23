CosmFoundry baked planet assets
================================

These files are generated once and then loaded at startup instead of rebuilding
the procedural planet every run.

* `<Planet>_hex<f>_v6.cosmplanet`
  Complete orbit-layer planet: coarse geodesic hex cells + subdivided landform
  mesh (directions, heights, linear colors, RGBA terrain weights, triangle indices). Loaded by
  UCosmGlobalSurfaceMap::BuildHexCached. The ground layer uses the same planet
  seed / plate / sea-level / climate parameters, and the landing tile records
  the shared cube-sphere tile id, so the ground and orbit layers are aligned.

* `Ground/<Planet>_<tile>_<hash>.cosmhydro`
  Local ground-layer hydrology/erosion grid for one 49.1 km tile: eroded
  heights, water surface, flow, river/lake masks and the river channel field.
  Generated from the same planet geography and tile frame used by the orbit
  layer.

Regeneration:
  UnrealEditor.exe <project> -game -CosmRebakePlanets
or delete the relevant file(s) and launch once. Normal launches only read the
assets (logs: "loaded baked planet asset" / "loaded baked ground asset").

Versioning is built into the binary header (magic + version + source hash +
planet name + frequency); a mismatch falls back to procedural generation and
overwrites the stale asset.
