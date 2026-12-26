#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmTypes.h"
#include "CosmTileTypes.h"
#include "CosmColonyTypes.h"
#include "CosmColonyState.h"
#include "CosmColonySubsystem.generated.h"

class ACosmConstructionSite;
class ACosmPlanetActor;
class UBuildingDefinition;
class UCosmHexGrid;
class UCosmTileRuleset;
class UCosmTileRulesetRegistry;

/**
 * Owns colony districts: shared hex grid, derived attributes, claimed tile
 * state, free-placement validation, route connectivity and background survey.
 *
 * Nothing here writes terrain or the planet definition. One first building
 * founds a colony, adjacency expands it, routes connect colonies, and claimed
 * districts passively reveal adjacent wilderness over universe time.
 */
UCLASS()
class COSMCOLONY_API UCosmColonySubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem

	//~ Begin FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	//~ End FTickableGameObject

	// ---- grid + attributes ------------------------------------------------

	UCosmHexGrid* GetGrid(const ACosmPlanetActor* Planet);
	int32 FindTileAtDir(const ACosmPlanetActor* Planet, const FVector& PlanetLocalDir);
	bool GetTileIdAtDir(
		const ACosmPlanetActor* Planet,
		const FVector& PlanetLocalDir,
		FCosmTileId& OutTileId);

	bool GetTileAttributes(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		FCosmTileAttributes& Out);

	bool GetTileAttributesAtDir(
		const ACosmPlanetActor* Planet,
		const FVector& PlanetLocalDir,
		FCosmTileAttributes& Out);

	UCosmTileRuleset* GetRuleset();
	/** Per-planet ruleset resolved from UPlanetDefinition::ColonyRulesetId. */
	UCosmTileRuleset* GetRulesetForPlanet(const ACosmPlanetActor* Planet);
	void SetRuleset(UCosmTileRuleset* InRuleset);
	void ClearCache();

	// ---- ruleset content / mod registration --------------------------------

	UCosmTileRulesetRegistry* GetRulesetRegistry() const { return Registry; }

	/**
	 * Runtime registration seam for mods and content packs. Replaces an existing
	 * ruleset when bReplaceExisting is true and invalidates cached attributes.
	 */
	UFUNCTION(BlueprintCallable, Category = "Cosm|Colony|Ruleset")
	bool RegisterRuleset(UCosmTileRuleset* InRuleset, bool bReplaceExisting = false);

	// ---- planet / body binding -------------------------------------------


	void RegisterPlanet(FCosmBodyHandle Body, ACosmPlanetActor& Planet);
	/** Name-only binding for worlds without a body handle (tests, tools). */
	void RegisterPlanet(ACosmPlanetActor& Planet);
	ACosmPlanetActor* FindPlanet(FCosmBodyHandle Body) const;
	ACosmPlanetActor* FindPlanetByName(FName BodyName) const;
	/** Public catalog lookup for UI placement. */
	const UBuildingDefinition* GetBuildingDefinition(FName DefinitionId) const
	{
		return FindBuildingDefinition(DefinitionId);
	}
	FName GetBodyName(const ACosmPlanetActor* Planet) const;

	// ---- claimed state ----------------------------------------------------

	FCosmBodyColonyState* FindBodyState(FName BodyName);
	const FCosmBodyColonyState* FindBodyState(FName BodyName) const;

	FCosmTileState* GetTileState(const ACosmPlanetActor* Planet, int32 CellIndex);
	const FCosmColony* FindColony(const ACosmPlanetActor* Planet, FName ColonyId) const;
	/** Publish a received orbital survey on the colony map without claiming land. */
	bool RecordOrbitalSurvey(const ACosmPlanetActor* Planet, const FCosmTileId& Site);
	/** The mission owns this temporary hold. Passing an invalid site clears it. */
	void SetExpeditionSite(FName BodyName, const FCosmTileId& Site);

	/** First building on an unclaimed district; the building becomes the core. */
	bool FoundColony(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		const FGuid& CoreBuildingId,
		FName& OutColonyId,
		FString& OutError,
		bool bUsesWorkforce = true);

	/** Claim an adjacent district for an existing colony (no resource cost yet). */
	bool ClaimTile(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		FName ColonyId,
		FString& OutError);

	/** A pre-funded landing kit creates one independent, staffed district. */
	bool DeployDistrict(const ACosmPlanetActor* Planet, const FCosmTileId& Site,
		const TArray<const UBuildingDefinition*>& Kit, int32 Residents,
		FName& OutColonyId, FString& OutError);

	// ---- governance / workforce ------------------------------------------

	const UBuildingDefinition* FindBuildingDefinition(FName DefinitionId) const;
	void GatherProject(FCosmBodyColonyState& Body);
	bool EnableIndustrialEconomy(FName BodyName, FName ColonyId, bool bHome);
	bool SetIndustrialPolicy(FName BodyName, FName ColonyId, const FCosmIndustrialPolicy& Policy, FString& OutError);
	bool CanExpandBuilding(FName BodyName, const FGuid& BuildingId, FString& OutError);
	bool ExpandBuilding(FName BodyName, const FGuid& BuildingId, FString& OutError);
	static TMap<FName,double> IndustryCost(const UBuildingDefinition& Definition, int32 CurrentScale, double& OutDurationSec);
	bool StartIndustry(const ACosmPlanetActor* Planet, int32 CellIndex, FName DefinitionId, FString& OutError);
	bool PreviewProductionMethod(FName BodyName, const FGuid& BuildingId, FName MethodId, FCosmMethodPreview& Out) const;
	static const TArray<FCosmCommodity>& Commodities();
	/** kg per unit, zero for non-cargo goods. */
	static double ResourceMassKg(FName ResourceId);
	double GetExportableStock(FName BodyName, const FCosmTileId& Site, FName ResourceId) const;
	bool TryDepotShift(FName BodyName, const FCosmTileId& Site);
	bool HasStaffedDepot(FName BodyName, const FCosmTileId& Site) const;
	/** Last common absolute universe time (seconds) with every industrial ledger settled. */
	double SettledUniverseSec() const;

	bool SetColonyDesignation(FName BodyName, FName ColonyId,
		ECosmColonyDesignation Designation, FString& OutError);
	bool SetDistrictSpecialization(const ACosmPlanetActor* Planet, int32 CellIndex,
		ECosmDistrictSpecialization Specialization, FString& OutError);
	bool SetDistrictReserveFloor(const ACosmPlanetActor* Planet, int32 CellIndex,
		FName ResourceId, double FloorUnits, FString& OutError);
	bool RecordDelegationVerification(FName BodyName, ECosmDelegationDomain Domain,
		FName ScopeKey, const FGuid& EvidenceId);
	bool IsDelegationVerified(FName BodyName, ECosmDelegationDomain Domain, FName ScopeKey) const;
	bool SetColonyDelegation(FName BodyName, FName ColonyId, ECosmDelegationDomain Domain,
		bool bEnabled, FString& OutError);

	int32 GetColonyHousingCapacity(FName BodyName, FName ColonyId) const;
	bool SetColonyPopulation(FName BodyName, FName ColonyId, int32 ResidentPop,
		int32 EmployablePop, FString& OutError);
	bool ReserveArrivalBerths(FName BodyName, FName ColonyId, int32 Count, FString& OutError);
	bool ReleaseArrivalBerths(FName BodyName, FName ColonyId, int32 Count);
	bool AdmitCrewBatch(FName BodyName, FName ColonyId, int32 Residents, int32 Employable, FString& OutError)
	{
		return AdmitCrewBatch(BodyName, ColonyId, Residents, Employable, false, OutError);
	}
	bool AdmitCrewBatch(FName BodyName, FName ColonyId, int32 Residents, int32 Employable,
		bool bConsumeReservedBerths, FString& OutError);

	bool SetBuildingProductionMethod(FName BodyName, const FGuid& BuildingId,
		FName MethodId, FString& OutError);
	bool SetBuildingJobPolicy(FName BodyName, const FGuid& BuildingId, int32 Priority,
		int32 LockedWorkers, int32 MaxWorkersCap, FString& OutError);

	bool EvaluateNextDelegatedBuild(const ACosmPlanetActor* Planet, FName ColonyId,
		FCosmTileId& OutTileId, FName& OutBuildingId, ECosmBlockReason& OutBlockReason) const;

	// ---- placement --------------------------------------------------------

	bool ValidateBuildingPlacement(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		const UBuildingDefinition& Definition,
		FString& OutError);

	/** True when all four footprint corners resolve to the same district. */
	bool IsFootprintInsideDistrict(
		const ACosmPlanetActor* Planet,
		const FCosmSurfaceSample& Surface,
		const FVector& FootprintM,
		int32 CellIndex);

	/** Validate + found/claim + register the building in its district. */
	bool PlaceBuilding(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		const FGuid& BuildingId,
		const UBuildingDefinition& Definition,
		FName& OutColonyId,
		FString& OutError);

	/** Validate, reserve and settle the cost of placing a building. */
	bool SubmitBuildingPlacement(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		const FGuid& BuildingId,
		const UBuildingDefinition& Definition,
		FName& OutColonyId,
		FString& OutError);

	void UnregisterBuilding(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		const FGuid& BuildingId);

	// ---- economy / logistics ----------------------------------------------

	/**
	 * Register/refresh one building for the economy. Called on placement and
	 * save restore; the actor remains the view while this record drives sim.
	 */
	void RegisterBuildingRecord(
		FName BodyName,
		const FCosmTileId& TileId,
		const FGuid& InstanceId,
		const UBuildingDefinition& Definition,
		EConstructionState State = EConstructionState::Active,
		double ProgressSec = 0.0);

	void RegisterBuilding(const ACosmConstructionSite& Site, FName BodyName);
	void UpdateBuildingState(
		const FGuid& InstanceId, EConstructionState State, double ProgressSec);
	void ClearBuildingRuntimes();

	/** Advance production, consumption and route transport in fixed universe seconds. */
	void SimulateEconomy(double DeltaUniverseSec, int32 MaxStepsPerBody = MAX_int32);
	static constexpr double FixedEconomyStepSec = 1.0;
	uint64 GetStateRevision() const { return StateRevision; }

	/** Capacity for one resource in a district (base + active building storage). */
	double GetTileStorageCapacity(
		const ACosmPlanetActor* Planet, int32 CellIndex, FName ResourceId) const;

	/** Sum of all claimed district inventories for a body. */
	void GetBodyResourceTotals(FName BodyName, TMap<FName, double>& OutTotals) const;

	int32 GetStarvedBuildingCount(FName BodyName) const;

	double GetTileHeldStock(FName BodyName, const FCosmTileId& TileId, FName ResourceId) const;
	double GetTileAvailableStock(FName BodyName, const FCosmTileId& TileId, FName ResourceId) const;
	bool ReserveStock(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		const FGuid& RequestId,
		FName Purpose,
		const TMap<FName, double>& Amounts,
		FString& OutError);
	/** Settle stock and any workers departing from the same colony atomically. Retrying is idempotent. */
	bool CommitReservation(FName BodyName, const FGuid& RequestId, FString& OutError, int32 DepartingCrew = 0);
	bool ReleaseReservation(FName BodyName, const FGuid& RequestId);

	bool CanAffordBuilding(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		const UBuildingDefinition& Definition,
		FString& OutError) const;

	/** Deduct BuildCost from the district inventory. Call after placement succeeds. */
	bool ConsumeBuildingCost(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		const UBuildingDefinition& Definition,
		FString& OutError);

	// ---- routes / connectivity -------------------------------------------

	bool CreateRoute(
		const ACosmPlanetActor* Planet,
		const TArray<FCosmTileId>& Path,
		FGuid& OutRouteId,
		FString& OutError);

	bool RemoveRoute(const ACosmPlanetActor* Planet, const FGuid& RouteId);
	/** Freight timing uses the destination and source body's shared economy clock. */
	bool CreateFreightLane(const ACosmPlanetActor* Planet, const FCosmTileId& From,
		const FCosmTileId& To, FName ResourceId, double BatchSize, double LatencySec,
		double CooldownSec, double SourceReserveFloor, FGuid& OutLaneId, FString& OutError);
	bool SetFreightLaneAuto(FName BodyName, const FGuid& LaneId, bool bAutoEnabled, FString& OutError);
	bool DispatchFreightBatch(FName BodyName, const FGuid& LaneId, bool bManual,
		FGuid& OutBatchId, ECosmBlockReason& OutBlockReason, FString& OutError);

	bool AreConnected(
		const ACosmPlanetActor* Planet,
		const FCosmTileId& A,
		const FCosmTileId& B);

	/** Edge count of the shortest route; -1 when disconnected. */
	int32 GetHopCount(
		const ACosmPlanetActor* Planet,
		const FCosmTileId& A,
		const FCosmTileId& B);

	TArray<FCosmTileId> GetNetworkTiles(
		const ACosmPlanetActor* Planet,
		const FCosmTileId& Start);

	// ---- background simulation --------------------------------------------

	/**
	 * Advance every body by universe seconds: reveal adjacent wilderness for
	 * each colony at the planet ruleset's SurveyIntervalSec. Safe to call while
	 * the player is in space, on the surface, or in the colony view.
	 */
	void AdvanceBackgroundSimulation(double DeltaUniverseSec);

	FCosmColonySummary GetBodySummary(FName BodyName) const;
	TArray<FCosmColonySummary> GetAllBodySummaries() const;
	/** Body totals, selected colony governance, and selected district resource flows. */
	bool GetColonyDashboardView(const ACosmPlanetActor* Planet, int32 SelectedCellIndex,
		FCosmColonyDashboardView& OutView) const;

	// ---- persistence / cross-scene handoff --------------------------------

	const TMap<FName, FCosmBodyColonyState>& GetBodyStates() const { return Bodies; }
	void RestoreBodyStates(const TArray<FCosmBodyColonyState>& InStates);
	void ClearColonyState();

	FCosmColonySnapshot CaptureSnapshot() const;
	void RestoreSnapshot(const FCosmColonySnapshot& Snapshot, bool bReplaceExisting = true);

	/** Cap per planet; attributes are cheap to recompute. */
	static constexpr int32 MaxCachedAttributesPerPlanet = 16384;

private:
	friend struct FCosmProjectLedger;
	friend class UCosmInterbodySubsystem;
	FName ExpeditionBody;
	FCosmTileId ExpeditionSite;
	bool CanSettleDistrict(FName BodyName, const FCosmTileId& Site, FString& OutError) const;

	struct FCachedPlanetTiles
	{
		TMap<int32, FCosmTileAttributes> Attributes;
	};

	struct FCosmBuildingRuntime
	{
		FGuid InstanceId;
		FName DefinitionId;
		FName BodyName;
		FCosmTileId TileId;
		EConstructionState State = EConstructionState::Active;
		double ProgressSec = 0.0;
		bool bStarved = false;
		int32 AssignedWorkers = 0;
		int32 RequiredWorkers = 0;
		int32 AssignedTechnicians = 0;
		int32 RequiredTechnicians = 0;
		TMap<FName, double> LastConsumedPerSec;
		double StaffingRatio = 1.0;
		ECosmBlockReason BlockReason = ECosmBlockReason::None;
		TMap<FName, double> LastDemandPerSec;
		TMap<FName, double> LastOutputPerSec;
	};

	struct FCosmLogisticsEdge
	{
		FCosmTileId From;
		FCosmTileId To;
		double CapacityPerSec = 0.0;
		double LatencySec = 0.0;
		FGuid RouteId;
	};

	/** Per-tick capacity cache: tile -> resource -> units. */
	using FCosmStorageCache = TMap<FCosmTileId, TMap<FName, double>>;

	FCachedPlanetTiles& GetOrCreateCache(const ACosmPlanetActor* Planet);
	void PruneInvalidCaches();

	FCosmBodyColonyState& GetOrCreateBodyState(FName BodyName);

	void MarkNetworkDirty(FName BodyName);

	double GetCurrentUniverseTimeSec() const;

	/** One colony reveals one adjacent wilderness district. */
	bool SurveyNextAdjacentTile(
		FCosmBodyColonyState& Body,
		const UCosmHexGrid& Grid,
		const FCosmColony& Colony);

	/** Seed DepositRemaining from the read-only tile attributes (once). */
	void InitializeTileDeposits(
		const ACosmPlanetActor* Planet, int32 CellIndex, FCosmTileState& Tile);

	/** Resolve an affordable payer in the placement colony. A free placement has no payer. */
	bool FindCostSourceTile(
		const ACosmPlanetActor* Planet,
		int32 CellIndex,
		const UBuildingDefinition& Definition,
		FCosmTileState*& OutSource,
		FString& OutError);
	bool HasAvailableStock(
		FName BodyName,
		const FCosmTileId& TileId,
		const TMap<FName, double>& Amounts,
		FString& OutError) const;

	const UBuildingDefinition* FindOrCreateDelegatedBuildingDefinition(FName DefinitionId);
	void RestoreDelegatedBuildingRecords(const FCosmBodyColonyState& Body);
	void AllocateColonyJobs(const FCosmBodyColonyState& Body, const TArray<FGuid>& BuildingIds);

	void ConsumeResidentSupplies(FCosmBodyColonyState& Body, double DeltaSec);
	void AdvanceDemographics(FCosmBodyColonyState& Body, double ElapsedSec);
	void AssignIndustrialJobs(const FCosmBodyColonyState& Body, const FCosmColony& Colony);
	bool EvaluateIndustrialBuild(const FCosmBodyColonyState& Body, const FCosmColony& Colony,
		FCosmTileId& Site, FName& DefinitionId, ECosmBlockReason& Reason) const;
	double DistrictTarget(const FCosmBodyColonyState& Body, const FCosmTileState& Tile, FName Resource) const;
	double IncomingUnits(const FCosmBodyColonyState& Body, const FCosmTileId& TileId, FName Resource) const;
	bool DispatchIndustrialCargo(FCosmBodyColonyState& Body, FCosmFreightLane& Lane, bool bManual,
		FGuid& OutBatchId, ECosmBlockReason& Reason, FString& Error);

	void BuildStorageCache(
		const FCosmBodyColonyState& Body,
		FName BodyName,
		FCosmStorageCache& OutCache) const;

	double GetStorageFromCache(
		const FCosmStorageCache& Cache,
		const FCosmTileId& TileId,
		FName ResourceId) const;

	void ProcessShipments(
		FCosmBodyColonyState& Body, double NowSec, const FCosmStorageCache& Cache);
	void ProcessFreightArrivals(FCosmBodyColonyState& Body, const FCosmStorageCache& Cache);
	bool DispatchFreightBatch(FCosmBodyColonyState& Body, FCosmFreightLane& Lane, bool bManual,
		FGuid& OutBatchId, ECosmBlockReason& OutBlockReason, FString& OutError);

	void RunProduction(
		FCosmBodyColonyState& Body,
		const TArray<FGuid>& BuildingIds,
		double DeltaSec,
		const FCosmStorageCache& Cache);

	void BuildLogisticsEdges(
		const FCosmBodyColonyState& Body,
		const UCosmHexGrid& Grid,
		TArray<FCosmLogisticsEdge>& OutEdges) const;

	void TransferEdge(
		FCosmBodyColonyState& Body,
		const FCosmLogisticsEdge& Edge,
		double MaxUnits,
		double NowSec,
		double ReserveFraction,
		const FCosmStorageCache& Cache);

	int32 SimulateBodyEconomy(
		FCosmBodyColonyState& Body, FName BodyName, double DeltaSec, int32 MaxSteps, double BarrierSec = MAX_dbl);
	double IntegrateStableRates(FCosmBodyColonyState& Body, const FCosmStorageCache& Cache, double LimitSec);
	void UpdateIndustrialConstruction(FCosmBodyColonyState& Body, double DeltaSec, TArray<FGuid>& Active, FCosmStorageCache& Cache);

	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<UCosmHexGrid>> GridsByFrequency;

	UPROPERTY(Transient)
	TObjectPtr<UCosmTileRuleset> DefaultRuleset;

	UPROPERTY(Transient)
	TObjectPtr<UCosmTileRulesetRegistry> Registry;

	UPROPERTY(Transient)
	TMap<FName, FCosmBodyColonyState> Bodies;

	TMap<const ACosmPlanetActor*, FCachedPlanetTiles> PlanetCache;

	/** Body handle -> planet actor mapping, registered by the game layer. */
	TMap<int32, TWeakObjectPtr<ACosmPlanetActor>> PlanetsByBody;

	/** Stable body name -> planet actor, used by background simulation/map UI. */
	TMap<FName, TWeakObjectPtr<ACosmPlanetActor>> PlanetsByName;

	/** Missing content ids are logged once per world, not once per tile query. */
	TSet<FName> ReportedMissingRulesets;

	/** Runtime building mirror. Actors remain the scene representation. */
	TMap<FGuid, FCosmBuildingRuntime> BuildingRuntimes;

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UBuildingDefinition>> BuildingDefinitions;

	/** Universe time of the previous background tick; negative until primed. */
	double LastBackgroundUniverseSec = -1.0;
	uint64 StateRevision = 0;
};
