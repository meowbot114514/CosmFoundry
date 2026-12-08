#pragma once

#include "CoreMinimal.h"
#include "CosmTileTypes.h"

class ACosmPlanetActor;
class UCosmHexGrid;
class UCosmTileRuleset;

/**
 * Evaluate one district from the planet's read-only terrain sample plus a
 * ruleset. Deterministic for (planet seed, generator version, ruleset).
 */
COSMCOLONY_API bool CosmEvaluateTileAttributes(
	const ACosmPlanetActor& Planet,
	const UCosmHexGrid& Grid,
	int32 CellIndex,
	const UCosmTileRuleset& Ruleset,
	FCosmTileAttributes& Out);

/** Stable per-planet seed used by tile attribute generation. */
COSMCOLONY_API int32 CosmGetPlanetSeed(const ACosmPlanetActor& Planet);