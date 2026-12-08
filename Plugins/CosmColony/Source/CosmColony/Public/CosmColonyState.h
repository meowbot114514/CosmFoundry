#pragma once

#include "CoreMinimal.h"
#include "CosmTileTypes.h"
#include "CosmColonyState.generated.h"

/** Mutable state of one claimed/exploited district. Saved. */
USTRUCT(BlueprintType)
struct FCosmTileState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	FCosmTileId Id;

	/** Empty = unclaimed. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	FName ColonyId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	bool bSurveyed = false;

	/** Deposits were seeded from the read-only tile attributes. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	bool bDepositsInitialized = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	TMap<FName, double> Inventory;

	/** Remaining reserve per resource; absent = untouched deposit. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	TMap<FName, double> DepositRemaining;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	TArray<FGuid> Buildings;

	/** Footprint area per building instance, for occupancy checks. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	TMap<FGuid, double> BuildingAreaM2;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	double ClaimedAtUniverseSec = 0.0;
};

USTRUCT(BlueprintType)
struct FCosmColony
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	FName ColonyId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	FText DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	FName BodyName;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	FGuid CoreBuildingId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	TArray<FCosmTileId> Tiles;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	double FoundedAtUniverseSec = 0.0;

	/** Accumulated universe time toward the next automatic district survey. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	double SurveyProgressSec = 0.0;
};

/**
 * A designed connection between two colonies. Middle tiles may be wilderness;
 * v1 only needs a legal adjacent path (no power, no capacity, no flow).
 */
USTRUCT(BlueprintType)
struct FCosmRoute
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Route")
	FGuid PersistentId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Route")
	FName ColonyId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Route")
	FCosmTileId From;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Route")
	FCosmTileId To;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Route")
	TArray<FCosmTileId> Path;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Route")
	bool bEnabled = true;

	/** Total cargo units per second (all resources share this budget). */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|Route")
	double CapacityPerSec = 20.0;

	/** Cargo travel time from Path[0] to Path.Last(). 0 = instant. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|Route")
	double LatencySec = 4.0;
};

/**
 * Cargo already deducted from the source district and travelling on a route.
 * Arrives after the route latency; destination capacity is checked on arrival.
 */
USTRUCT(BlueprintType)
struct FCosmShipment
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Logistics")
	FGuid ShipmentId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Logistics")
	FGuid RouteId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Logistics")
	FCosmTileId From;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Logistics")
	FCosmTileId To;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Logistics")
	FName ResourceId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Logistics")
	double Amount = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Logistics")
	double DepartUniverseSec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Logistics")
	double ArriveUniverseSec = 0.0;
};

/**
 * All colony state for one celestial body.
 *
 * Network caches are runtime-only and rebuilt from Tiles + Routes whenever the
 * graph changes; they are never serialized.
 */
USTRUCT()
struct FCosmBodyColonyState
{
	GENERATED_BODY()

	UPROPERTY()
	FName BodyName;

	UPROPERTY()
	TMap<FCosmTileId, FCosmTileState> Tiles;

	UPROPERTY()
	TArray<FCosmColony> Colonies;

	UPROPERTY()
	TArray<FCosmRoute> Routes;

	/** Cargo in transit between districts. Saved so a reload cannot duplicate it. */
	UPROPERTY()
	TArray<FCosmShipment> Shipments;

	/** Last universe time this body's background colony simulation was advanced. */
	UPROPERTY()
	double SimulatedUniverseSec = 0.0;

	/** Monotonic logistics clock; shipments use this so direct test steps work. */
	UPROPERTY()
	double EconomyTimeSec = 0.0;

	/** Runtime union-find / BFS cache. */
	TMap<FCosmTileId, FCosmTileId> NetworkParent;
	bool bNetworkDirty = true;

	void MarkNetworkDirty() { bNetworkDirty = true; }
};

/** Aggregated, read-only colony facts for the system map and UI. */
USTRUCT(BlueprintType)
struct FCosmColonySummary
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	FName BodyName;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	int32 ColonyCount = 0;

	/** Claimed districts only; surveyed wilderness is not a district yet. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	int32 DistrictCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	int32 SurveyedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	int32 BuildingCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	int32 RouteCount = 0;

	/** Sum of district inventories, per resource. */
	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	TMap<FName, double> Inventory;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	double InTransitUnits = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	int32 StarvedBuildings = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	double FirstFoundedUniverseSec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Summary")
	double SimulatedUniverseSec = 0.0;

	bool HasColony() const { return ColonyCount > 0 || DistrictCount > 0; }
};

/**
 * Session/scene handoff payload for colony state.
 *
 * The owning world remains authoritative while it is loaded; a surface scene
 * applies this snapshot read-only, and the space world restores it on return.
 */
USTRUCT()
struct FCosmColonySnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	double UniverseTimeSec = 0.0;

	UPROPERTY()
	TArray<FCosmBodyColonyState> BodyStates;
};