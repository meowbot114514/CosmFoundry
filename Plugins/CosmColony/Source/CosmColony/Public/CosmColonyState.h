#pragma once

#include "CoreMinimal.h"
#include "CosmColonyTypes.h"
#include "CosmTileTypes.h"
#include "CosmColonyState.generated.h"

USTRUCT(BlueprintType)
struct FCosmIndustrialPolicy
{
	GENERATED_BODY()

	/** Ordered policy levels. 0 = maintain/restrict/low/basic, 1 = default. */
	UPROPERTY()
	uint8 Growth = 1;

	UPROPERTY()
	uint8 Migration = 1;

	UPROPERTY()
	uint8 Reserve = 1;

	UPROPERTY()
	uint8 Education = 1;

	UPROPERTY()
	TMap<FName, ECosmTradePolicy> Trade;
};

USTRUCT()
struct FCosmDelegationReceipt
{
	GENERATED_BODY()

	UPROPERTY()
	ECosmDelegationDomain Domain = ECosmDelegationDomain::Construction;

	UPROPERTY()
	FName ScopeKey;

	UPROPERTY()
	FGuid EvidenceId;

	UPROPERTY()
	double VerifiedAtUniverseSec = 0.0;
};

USTRUCT(BlueprintType)
struct FCosmColonyPopulation
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Technicians = 0;

	UPROPERTY()
	uint8 LivingStandard = 2;

	UPROPERTY()
	double TrainingProgress = 0.0;

	UPROPERTY()
	double SupplyScore = 1.0;

	UPROPERTY()
	double ComfortScore = 0.0;

	UPROPERTY()
	double RecruitmentProgress = 0.0;

	UPROPERTY()
	int32 Recruited = 0;

	UPROPERTY()
	double BirthProgress = 0.0;

	UPROPERTY()
	TArray<double> MaturityEconomySec;


	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	int32 ResidentPop = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	int32 EmployablePop = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	int32 InTransitPop = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	int32 ReservedArrivalBerths = 0;
};

USTRUCT()
struct FCosmBuildingPolicy
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Scale = 1;

	UPROPERTY()
	double ExpansionRemainingSec = 0.0;

	UPROPERTY()
	double DemandSec = 0.0;


	UPROPERTY()
	FGuid BuildingId;

	UPROPERTY()
	FName ProductionMethodId;

	UPROPERTY()
	int32 Priority = 0;

	UPROPERTY()
	int32 LockedWorkers = 0;

	/** -1 allows the full job requirement of the active production method. */
	UPROPERTY()
	int32 MaxWorkersCap = -1;
};

USTRUCT()
struct FCosmFreightLane
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid LaneId;

	UPROPERTY()
	FName ColonyId;

	UPROPERTY()
	FCosmTileId From;

	UPROPERTY()
	FCosmTileId To;

	UPROPERTY()
	FName ResourceId;

	UPROPERTY()
	double BatchSize = 20.0;

	UPROPERTY()
	double LatencySec = 10.0;

	UPROPERTY()
	double CooldownSec = 10.0;

	UPROPERTY()
	double LastDispatchEconomySec = -1.0e9;

	UPROPERTY()
	double SourceReserveFloor = 0.0;

	UPROPERTY()
	bool bAutoEnabled = false;

	UPROPERTY()
	bool bVerifiedManualDelivery = false;

	/** Running total of automatically shipped cargo actually unloaded, in resource units. */
	UPROPERTY()
	double AutomaticDeliveryUnits = 0.0;

	UPROPERTY()
	ECosmBlockReason LastBlockReason = ECosmBlockReason::None;
};

USTRUCT()
struct FCosmFreightBatch
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid BatchId;

	UPROPERTY()
	FGuid LaneId;

	UPROPERTY()
	FCosmTileId From;

	UPROPERTY()
	FCosmTileId To;

	UPROPERTY()
	FName ResourceId;

	UPROPERTY()
	double Amount = 0.0;

	UPROPERTY()
	double DepartEconomySec = 0.0;

	UPROPERTY()
	double ArriveEconomySec = 0.0;

	UPROPERTY()
	bool bManual = false;
};

/** Mutable state of one claimed/exploited district. Saved. */
USTRUCT(BlueprintType)
struct FCosmTileState
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<FName, double> ProjectDemand;

	// Provenance is a subset of existing stock. Workshops take returned ore first.
	UPROPERTY() double LunarOre = 0.;
	UPROPERTY() double LunarPrecision = 0.;
	UPROPERTY() double ProjectLunarPrecision = 0.;

	void ProcessReturnedOre(double Used, double Produced)
	{
		if (Used <= 0. || LunarOre <= 0.) { return; }
		const double FromMoon = FMath::Min(Used, FMath::Min(LunarOre, Inventory.FindRef(TEXT("RareMinerals"))));
		LunarOre = FMath::Max(0., LunarOre - FromMoon);
		LunarPrecision = FMath::Min(LunarPrecision, Inventory.FindRef(TEXT("PrecisionParts"))) + Produced * FromMoon / Used;
	}

	UPROPERTY()
	TMap<FName, double> ProjectStock;

	UPROPERTY()
	FGuid ProjectId;

	UPROPERTY()
	TMap<FName, double> ConsumedUnits;

	UPROPERTY()
	TMap<FName, double> DepositGrade;

	UPROPERTY()
	bool bBreathable = false;

	UPROPERTY()
	TMap<FName, double> ResidentDemandPerSec;

	UPROPERTY()
	TMap<FName, double> ResidentConsumptionPerSec;

	UPROPERTY()
	double DepotShiftUntilSec = 0.0;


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

	/** Cumulative output by resource, excludes imports and initial stock. */
	UPROPERTY()
	TMap<FName, double> ProducedUnits;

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

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	ECosmDistrictSpecialization Specialization = ECosmDistrictSpecialization::None;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	TMap<FName, double> LocalReserveFloors;

	/** Definitions of economy-owned buildings restored without construction actors. */
	UPROPERTY()
	TMap<FGuid, FName> DelegatedBuildingDefinitions;
};

USTRUCT(BlueprintType)
struct FCosmColony
{
	GENERATED_BODY()

	UPROPERTY()
	bool bIndustrialEconomy = false;

	UPROPERTY()
	bool bHomeRecruitment = false;

	UPROPERTY()
	FCosmIndustrialPolicy Industry;

	UPROPERTY()
	bool bLifeSupportShortage = false;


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

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	ECosmColonyDesignation Designation = ECosmColonyDesignation::None;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	bool bDelegateConstruction = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	bool bDelegateJobs = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	bool bDelegateFreight = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	bool bDelegateMigration = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	FCosmColonyPopulation Population;

	/** Older colonies retain unstaffed production until workforce management begins. */
	UPROPERTY()
	bool bUsesWorkforce = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|State")
	double LastDelegatedBuildEconomySec = -1.0e9;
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

UENUM()
enum class ECosmReservationState : uint8
{
	Held,
	Committed,
	Released
};

USTRUCT()
struct FCosmStockReservation
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid RequestId;

	UPROPERTY()
	FCosmTileId TileId;

	UPROPERTY()
	FName Purpose;

	UPROPERTY()
	TMap<FName, double> Amounts;

	UPROPERTY()
	ECosmReservationState State = ECosmReservationState::Held;

	/** Actual holds for amounts accepted within the affordability tolerance. */
	UPROPERTY()
	TMap<FName, double> HeldAmountOverrides;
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
	double SettledUniverseTimeSec = -1.0;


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

	/** Unsettled universe seconds carried into the next economy step. */
	UPROPERTY()
	double EconomyRemainderSec = 0.0;

	UPROPERTY()
	TArray<FCosmStockReservation> Reservations;

	UPROPERTY()
	TArray<FCosmDelegationReceipt> VerificationReceipts;

	UPROPERTY()
	TMap<FGuid, FCosmBuildingPolicy> BuildingPolicies;

	UPROPERTY()
	TArray<FCosmFreightLane> FreightLanes;

	UPROPERTY()
	TArray<FCosmFreightBatch> FreightBatches;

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

USTRUCT(BlueprintType)
struct FCosmResourceFlowView
{
	GENERATED_BODY()

	UPROPERTY()
	double ActualConsumptionPerSec = 0.0;


	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FName ResourceId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double DemandPerSec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double ActualOutputPerSec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double OnHand = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double Held = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double Available = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double Capacity = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double InTransit = 0.0;
};

USTRUCT(BlueprintType)
struct FCosmBuildingStatusView
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Scale = 1;

	UPROPERTY()
	int32 AssignedTechnicians = 0;

	UPROPERTY()
	int32 RequiredTechnicians = 0;

	UPROPERTY()
	int32 Priority = 0;

	UPROPERTY()
	double ExpansionRemainingSec = 0.0;


	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FGuid BuildingId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FName DefinitionId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FText DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	EConstructionState State = EConstructionState::Active;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FName ActiveMethodId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	TArray<FName> AvailableMethodIds;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 AssignedWorkers = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 RequiredWorkers = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 LockedWorkers = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 MaxWorkersCap = -1;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	ECosmBlockReason BlockReason = ECosmBlockReason::None;
};

USTRUCT(BlueprintType)
struct FCosmFreightLaneView
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FGuid LaneId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FCosmTileId From;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FCosmTileId To;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FName ResourceId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double BatchSize = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double LatencySec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double SourceReserveFloor = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	bool bVerified = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	bool bAutoEnabled = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double InTransitAmount = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	ECosmBlockReason LastBlockReason = ECosmBlockReason::None;
};

USTRUCT(BlueprintType)
struct FCosmColonyDashboardView
{
	GENERATED_BODY()

	UPROPERTY()
	FCosmIndustrialPolicy Industry;

	UPROPERTY()
	bool bMigrationVerified = false;

	UPROPERTY()
	bool bMigrationDelegated = false;

	UPROPERTY()
	bool bIndustrialEconomy = false;

	UPROPERTY()
	bool bLifeSupportShortage = false;


	UPROPERTY()
	uint64 StateRevision = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FName BodyName;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FCosmTileId SelectedTile;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FName SelectedColonyId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	ECosmColonyDesignation Designation = ECosmColonyDesignation::None;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	ECosmDistrictSpecialization DistrictSpecialization = ECosmDistrictSpecialization::None;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FCosmColonyPopulation Population;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 HousingCapacity = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 AssignedWorkers = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 FreeWorkers = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 TotalJobSlots = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	bool bConstructionVerified = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	bool bConstructionDelegated = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	bool bJobsVerified = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	bool bJobsDelegated = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	bool bFreightVerified = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	bool bFreightDelegated = false;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	FName NextDelegatedBuildId;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	ECosmBlockReason NextBuildBlockReason = ECosmBlockReason::None;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	TArray<FCosmResourceFlowView> ResourceFlows;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	TArray<FCosmBuildingStatusView> DistrictBuildings;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	TArray<FCosmFreightLaneView> FreightLanes;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 ColonyCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 DistrictCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 SurveyedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 BuildingCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 RouteCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	int32 StarvedBuildings = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Colony|Dashboard")
	double TotalInTransitUnits = 0.0;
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
