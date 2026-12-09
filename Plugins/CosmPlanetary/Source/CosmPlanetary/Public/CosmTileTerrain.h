#pragma once

#include "CoreMinimal.h"
#include "CosmTileTerrain.generated.h"

class UCosmHexGrid;
class UCosmPlanetGeography;
class UCosmTerrainSampler;
class UPlanetDefinition;

/**
 * Read-only terrain/climate summary of one hex cell.
 *
 * Sampling never touches the terrain height function, PQS or collision: it
 * only asks the existing sampler and geography for values at the cell center
 * and corners. Colony attributes are derived from this struct.
 */
USTRUCT(BlueprintType)
struct FCosmTileTerrainSample
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	int32 CellIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	FVector CenterDir = FVector(0.0, 0.0, 1.0);

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double SpanM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double AreaM2 = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double MeanHeightM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double MinHeightM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double MaxHeightM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double MeanSlopeDeg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	bool bWater = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	bool bCoast = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	bool bIce = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double TempC = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double Moisture = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	FName BiomeId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double RadiusM = 0.0;
};

/**
 * Sample one cell of the shared hex grid. Returns false when the planet or
 * cell is invalid. The sample is deterministic for a given planet definition.
 */
COSMPLANETARY_API bool CosmSampleTileTerrain(
	const UPlanetDefinition& Planet,
	const UCosmTerrainSampler& Sampler,
	const UCosmPlanetGeography* Geography,
	const UCosmHexGrid& Grid,
	int32 CellIndex,
	FCosmTileTerrainSample& Out);