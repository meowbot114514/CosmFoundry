#pragma once

#include "CoreMinimal.h"
#include "CosmTileTerrain.h"
#include "CosmTileTypes.generated.h"

class UCosmTileRuleset;
class UPlanetDefinition;

/** Stable identifier of one colony district on one planet. */
USTRUCT(BlueprintType)
struct FCosmTileId
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Colony|Tile")
	int32 Frequency = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Colony|Tile")
	int32 CellIndex = INDEX_NONE;

	bool IsValid() const { return Frequency > 0 && CellIndex >= 0; }

	bool operator==(const FCosmTileId& Other) const
	{
		return Frequency == Other.Frequency && CellIndex == Other.CellIndex;
	}

	bool operator!=(const FCosmTileId& Other) const
	{
		return !(*this == Other);
	}
};

FORCEINLINE uint32 GetTypeHash(const FCosmTileId& Id)
{
	return HashCombine(::GetTypeHash(Id.Frequency), ::GetTypeHash(Id.CellIndex));
}

UENUM(BlueprintType)
enum class ECosmTileTerrain : uint8
{
	Ocean,
	Coast,
	Land,
	Ice
};

/** One deterministic resource deposit inside a tile. */
USTRUCT(BlueprintType)
struct FCosmResourceDeposit
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Resource")
	FName ResourceId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Resource")
	double ReserveUnits = 0.0;

	/** 0..1 concentration, scales extraction rate. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|Resource")
	double Grade = 0.0;

	/** 0..1 extraction modifier from slope/water/ice. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|Resource")
	double Accessibility = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Resource")
	bool bRenewable = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Resource")
	double RenewalPerSec = 0.0;
};

/**
 * Derived, read-only attributes of one colony district.
 *
 * Recomputed from (planet seed, ruleset, terrain sample) on demand and never
 * saved. Gameplay (buildings, networks, UI) reads this struct and must not
 * write terrain or planet definitions from it.
 */
USTRUCT(BlueprintType)
struct FCosmTileAttributes
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	FCosmTileId Id;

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
	double ReliefM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double MeanSlopeDeg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	ECosmTileTerrain Terrain = ECosmTileTerrain::Land;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double TempC = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double Moisture = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	FName BiomeId;

	/** 0..1, combined climate/altitude comfort for habitats. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double Habitability = 0.0;

	/** 0..1, fraction of the tile where a building may be placed. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double BuildableFraction = 0.0;

	/** 0..1, data-driven site-selection score for UI and AI. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	double ColonyScore = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	TArray<FCosmResourceDeposit> Deposits;

	/** Normalized 0..1 potential, e.g. Solar/Wind/Water. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	TMap<FName, double> RenewablePotential;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Tile")
	int32 GeneratorVersion = 0;
};

/** Read-only inputs for ruleset evaluation. */
USTRUCT()
struct FCosmTileContext
{
	GENERATED_BODY()

	UPROPERTY()
	FCosmTileTerrainSample Terrain;

	UPROPERTY()
	int32 PlanetSeed = 0;

	/** Object refs are not serialized; rules treat them as read-only. */
	const UPlanetDefinition* Planet = nullptr;
	const UCosmTileRuleset* Ruleset = nullptr;
};