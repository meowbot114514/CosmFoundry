#include "CosmColonySubsystem.h"

#include "CosmBuildManager.h"
#include "CosmInterbodySubsystem.h"
#include "CosmConstructionSite.h"
#include "CosmGlobalSurfaceMap.h"
#include "CosmHexGrid.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "CosmTileAttributes.h"
#include "CosmTileRuleset.h"
#include "CosmTileRulesetRegistry.h"
#include "CosmTimeSubsystem.h"
#include "Stats/Stats.h"

namespace
{
	constexpr double StockTolerance = 1.0e-6;
	constexpr double StockDust = 1.0e-9;
	constexpr double DelegatedBuildCooldownSec = 10.0;

	template <typename BodyType>
	auto* FindColonyById(BodyType* Body, FName ColonyId)
	{
		return Body && !ColonyId.IsNone() ? Body->Colonies.FindByPredicate(
			[ColonyId](const FCosmColony& Colony) { return Colony.ColonyId == ColonyId; }) : nullptr;
	}

	FName GetActiveMethodId(const UBuildingDefinition& Definition, const FCosmBuildingPolicy* Policy)
	{
		return Policy && Definition.FindProductionMethod(Policy->ProductionMethodId)
			? Policy->ProductionMethodId : Definition.DefaultMethodId;
	}

	FName GetFreightLaneScope(const FGuid& LaneId)
	{
		return FName(*LaneId.ToString(EGuidFormats::Digits));
	}

	FCosmFreightLane* FindFreightLane(FCosmBodyColonyState* Body, const FGuid& LaneId)
	{
		return Body && LaneId.IsValid() ? Body->FreightLanes.FindByPredicate(
			[&LaneId](const FCosmFreightLane& Lane) { return Lane.LaneId == LaneId; }) : nullptr;
	}

	uint64 GetEconomyTimeSeed(double EconomyTimeSec)
	{
		uint64 Seed;
		FMemory::Memcpy(&Seed, &EconomyTimeSec, sizeof(Seed));
		return Seed;
	}

	FCosmStockReservation* FindReservation(FCosmBodyColonyState* Body, const FGuid& RequestId)
	{
		return Body ? Body->Reservations.FindByPredicate(
			[&RequestId](const FCosmStockReservation& Entry) { return Entry.RequestId == RequestId; })
			: nullptr;
	}

	double GetReservedAmount(const FCosmStockReservation& Entry, FName ResourceId)
	{
		const double* Override = Entry.HeldAmountOverrides.Find(ResourceId);
		return Override ? *Override : Entry.Amounts.FindRef(ResourceId);
	}

	void DebitStock(FCosmTileState& Tile, FName ResourceId, double Amount, double Held)
	{
		if (double* Stock = Tile.Inventory.Find(ResourceId))
		{
			*Stock = FMath::Max(Held, *Stock - Amount);
			if (*Stock <= StockDust && Held == 0.0)
			{
				Tile.Inventory.Remove(ResourceId);
			}
		}
	}

	bool IsAdjacent(const UCosmHexGrid& Grid, const FCosmTileId& A, const FCosmTileId& B)
	{
		if (!A.IsValid() || !B.IsValid() || A.Frequency != B.Frequency)
		{
			return false;
		}
		for (int32 Slot = 0; Slot < Grid.GetNeighborCount(A.CellIndex); ++Slot)
		{
			if (Grid.GetNeighbor(A.CellIndex, Slot) == B.CellIndex)
			{
				return true;
			}
		}
		return false;
	}

	FName FindAdjacentColony(
		const FCosmBodyColonyState& Body,
		const UCosmHexGrid& Grid,
		const FCosmTileId& TileId)
	{
		for (int32 Slot = 0; Slot < Grid.GetNeighborCount(TileId.CellIndex); ++Slot)
		{
			const FCosmTileId Neighbor{ TileId.Frequency, Grid.GetNeighbor(TileId.CellIndex, Slot) };
			if (const FCosmTileState* Other = Body.Tiles.Find(Neighbor))
			{
				if (!Other->ColonyId.IsNone())
				{
					return Other->ColonyId;
				}
			}
		}
		return NAME_None;
	}

	void BuildConnectivityGraph(
		const FCosmBodyColonyState& Body,
		const UCosmHexGrid& Grid,
		TMap<FCosmTileId, TArray<FCosmTileId>>& OutGraph)
	{
		OutGraph.Reset();

		auto AddEdge = [&OutGraph](const FCosmTileId& A, const FCosmTileId& B)
		{
			OutGraph.FindOrAdd(A).AddUnique(B);
			OutGraph.FindOrAdd(B).AddUnique(A);
		};

		for (const TPair<FCosmTileId, FCosmTileState>& Pair : Body.Tiles)
		{
			if (Pair.Value.ColonyId.IsNone())
			{
				continue;
			}
			OutGraph.FindOrAdd(Pair.Key);
			for (int32 Slot = 0; Slot < Grid.GetNeighborCount(Pair.Key.CellIndex); ++Slot)
			{
				const FCosmTileId Neighbor{
					Pair.Key.Frequency, Grid.GetNeighbor(Pair.Key.CellIndex, Slot) };
				if (const FCosmTileState* Other = Body.Tiles.Find(Neighbor))
				{
					if (!Other->ColonyId.IsNone())
					{
						AddEdge(Pair.Key, Neighbor);
					}
				}
			}
		}

		for (const FCosmRoute& Route : Body.Routes)
		{
			if (!Route.bEnabled)
			{
				continue;
			}
			for (int32 Index = 0; Index + 1 < Route.Path.Num(); ++Index)
			{
				AddEdge(Route.Path[Index], Route.Path[Index + 1]);
			}
			if (Route.Path.Num() == 1)
			{
				OutGraph.FindOrAdd(Route.Path[0]);
			}
		}
	}
}

void UCosmColonySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	DefaultRuleset = nullptr;
	GridsByFrequency.Reset();
	PlanetCache.Reset();
	Bodies.Reset();
	PlanetsByBody.Reset();
	PlanetsByName.Reset();
	ReportedMissingRulesets.Reset();
	BuildingRuntimes.Reset();
	BuildingDefinitions.Reset();
	LastBackgroundUniverseSec = -1.0;

	Registry = NewObject<UCosmTileRulesetRegistry>(this);
	Registry->LoadContentRulesets();
}

void UCosmColonySubsystem::Deinitialize()
{
	GridsByFrequency.Reset();
	PlanetCache.Reset();
	Bodies.Reset();
	PlanetsByBody.Reset();
	PlanetsByName.Reset();
	ReportedMissingRulesets.Reset();
	BuildingRuntimes.Reset();
	BuildingDefinitions.Reset();
	DefaultRuleset = nullptr;
	Registry = nullptr;
	Super::Deinitialize();
}

void UCosmColonySubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	const UCosmTimeSubsystem* Time = GetWorld()
		? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Time)
	{
		return;
	}

	const double NowSec = Time->GetUniverseTime();
	if (LastBackgroundUniverseSec < 0.0 || NowSec < LastBackgroundUniverseSec)
	{
		LastBackgroundUniverseSec = NowSec;
		return;
	}

	const double DeltaSec = NowSec - LastBackgroundUniverseSec;
	LastBackgroundUniverseSec = NowSec;
	if (DeltaSec > 0.0)
	{
		AdvanceBackgroundSimulation(DeltaSec);
	}
	constexpr int32 MaxEconomyStepsPerBodyPerTick = 64;
	SimulateEconomy(DeltaSec, MaxEconomyStepsPerBodyPerTick);
}

TStatId UCosmColonySubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmColonySubsystem, STATGROUP_Tickables);
}

UCosmTileRuleset* UCosmColonySubsystem::GetRuleset()
{
	if (!DefaultRuleset)
	{
		DefaultRuleset = Registry
			? Registry->FindOrCreateStockRuleset(TEXT("default"))
			: nullptr;
		if (!DefaultRuleset)
		{
			DefaultRuleset = UCosmTileRuleset::CreateStock(this);
			if (Registry && DefaultRuleset)
			{
				Registry->RegisterRuleset(DefaultRuleset, false);
			}
		}
	}
	return DefaultRuleset;
}

UCosmTileRuleset* UCosmColonySubsystem::GetRulesetForPlanet(const ACosmPlanetActor* Planet)
{
	const UPlanetDefinition* Definition = Planet ? Planet->GetPlanetDefinition() : nullptr;
	FName RulesetId = Definition ? Definition->ColonyRulesetId : NAME_None;
	if (RulesetId.IsNone())
	{
		RulesetId = TEXT("default");
	}

	if (Registry)
	{
		if (UCosmTileRuleset* Registered = Registry->FindRuleset(RulesetId))
		{
			return Registered;
		}
		if (UCosmTileRuleset* Stock = Registry->FindOrCreateStockRuleset(RulesetId))
		{
			return Stock;
		}
	}
	else
	{
		UCosmTileRuleset* Stock = UCosmTileRuleset::CreateStockVariant(this, RulesetId);
		if (Stock)
		{
			return Stock;
		}
	}

	// Unknown ruleset id: keep the save loadable and fall back to the default.
	if (!ReportedMissingRulesets.Contains(RulesetId))
	{
		ReportedMissingRulesets.Add(RulesetId);
		UE_LOG(LogTemp, Warning,
			TEXT("CosmColony: planet '%s' references unknown ruleset '%s'; using default"),
			*GetBodyName(Planet).ToString(), *RulesetId.ToString());
	}
	return GetRuleset();
}

void UCosmColonySubsystem::SetRuleset(UCosmTileRuleset* InRuleset)
{
	DefaultRuleset = InRuleset;
	if (Registry && InRuleset)
	{
		Registry->RegisterRuleset(InRuleset, true);
	}
	ClearCache();
}

bool UCosmColonySubsystem::RegisterRuleset(
	UCosmTileRuleset* InRuleset, bool bReplaceExisting)
{
	if (!Registry || !InRuleset)
	{
		return false;
	}
	const bool bRegistered = Registry->RegisterRuleset(InRuleset, bReplaceExisting);
	if (bRegistered)
	{
		// Only the "default" id changes the planet fallback. Mods registering
		// their own ids must not silently become the default ruleset.
		if (InRuleset->RulesetId == FName(TEXT("default")))
		{
			DefaultRuleset = InRuleset;
		}
		ClearCache();
	}
	return bRegistered;
}

void UCosmColonySubsystem::ClearCache()
{
	PlanetCache.Reset();
}

UCosmHexGrid* UCosmColonySubsystem::GetGrid(const ACosmPlanetActor* Planet)
{
	if (!Planet || !Planet->GetPlanetDefinition())
	{
		return nullptr;
	}

	const UPlanetDefinition& Definition = *Planet->GetPlanetDefinition();
	if (!Definition.bColonizable)
	{
		return nullptr;
	}
	// Prefer the map's frequency so HUD/map cell IDs and colony districts agree
	// even when the map was loaded from a baked asset.
	int32 Frequency = 0;
	if (const UCosmGlobalSurfaceMap* SurfaceMap = Planet->GetSurfaceMap())
	{
		Frequency = SurfaceMap->GetHexFrequency();
	}
	if (Frequency <= 0)
	{
		Frequency = UCosmHexGrid::ComputeFrequency(
			Definition.RadiusMeters, Definition.ColonyTileSpanM);
	}

	if (const TObjectPtr<UCosmHexGrid>* Existing = GridsByFrequency.Find(Frequency))
	{
		if (*Existing && (*Existing)->IsBuilt())
		{
			return *Existing;
		}
	}

	UCosmHexGrid* Grid = NewObject<UCosmHexGrid>(this);
	Grid->Build(Frequency);
	GridsByFrequency.Add(Frequency, Grid);
	return Grid;
}

int32 UCosmColonySubsystem::FindTileAtDir(
	const ACosmPlanetActor* Planet,
	const FVector& PlanetLocalDir)
{
	const UCosmHexGrid* Grid = GetGrid(Planet);
	return Grid ? Grid->FindCellAtDir(PlanetLocalDir) : INDEX_NONE;
}

bool UCosmColonySubsystem::GetTileIdAtDir(
	const ACosmPlanetActor* Planet,
	const FVector& PlanetLocalDir,
	FCosmTileId& OutTileId)
{
	const UCosmHexGrid* Grid = GetGrid(Planet);
	if (!Grid)
	{
		OutTileId = FCosmTileId();
		return false;
	}
	const int32 CellIndex = Grid->FindCellAtDir(PlanetLocalDir);
	if (CellIndex == INDEX_NONE)
	{
		OutTileId = FCosmTileId();
		return false;
	}
	OutTileId = FCosmTileId{ Grid->GetFrequency(), CellIndex };
	return true;
}

bool UCosmColonySubsystem::GetTileAttributes(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	FCosmTileAttributes& Out)
{
	Out = FCosmTileAttributes();
	UCosmHexGrid* Grid = GetGrid(Planet);
	if (!Grid || CellIndex < 0 || CellIndex >= Grid->GetCellCount())
	{
		return false;
	}

	FCachedPlanetTiles& Cache = GetOrCreateCache(Planet);
	if (const FCosmTileAttributes* Cached = Cache.Attributes.Find(CellIndex))
	{
		Out = *Cached;
		return true;
	}

	if (!CosmEvaluateTileAttributes(*Planet, *Grid, CellIndex, *GetRulesetForPlanet(Planet), Out))
	{
		return false;
	}

	if (Cache.Attributes.Num() >= MaxCachedAttributesPerPlanet)
	{
		Cache.Attributes.Reset();
	}
	Cache.Attributes.Add(CellIndex, Out);
	return true;
}

bool UCosmColonySubsystem::GetTileAttributesAtDir(
	const ACosmPlanetActor* Planet,
	const FVector& PlanetLocalDir,
	FCosmTileAttributes& Out)
{
	const int32 CellIndex = FindTileAtDir(Planet, PlanetLocalDir);
	return CellIndex != INDEX_NONE && GetTileAttributes(Planet, CellIndex, Out);
}

void UCosmColonySubsystem::RegisterPlanet(FCosmBodyHandle Body, ACosmPlanetActor& Planet)
{
	RegisterPlanet(Planet);
	if (Body.IsValid())
	{
		PlanetsByBody.Add(Body.Handle, &Planet);
	}
}

void UCosmColonySubsystem::RegisterPlanet(ACosmPlanetActor& Planet)
{
	const FName BodyName = GetBodyName(&Planet);
	if (!BodyName.IsNone())
	{
		PlanetsByName.Add(BodyName, &Planet);
	}
}

ACosmPlanetActor* UCosmColonySubsystem::FindPlanet(FCosmBodyHandle Body) const
{
	const TWeakObjectPtr<ACosmPlanetActor>* Found = PlanetsByBody.Find(Body.Handle);
	return Found ? Found->Get() : nullptr;
}

ACosmPlanetActor* UCosmColonySubsystem::FindPlanetByName(FName BodyName) const
{
	const TWeakObjectPtr<ACosmPlanetActor>* Found = PlanetsByName.Find(BodyName);
	return Found ? Found->Get() : nullptr;
}

FName UCosmColonySubsystem::GetBodyName(const ACosmPlanetActor* Planet) const
{
	if (!Planet || !Planet->GetPlanetDefinition())
	{
		return NAME_None;
	}
	return FName(*Planet->GetPlanetDefinition()->DisplayName.ToString());
}

FCosmBodyColonyState* UCosmColonySubsystem::FindBodyState(FName BodyName)
{
	return BodyName.IsNone() ? nullptr : Bodies.Find(BodyName);
}

const FCosmBodyColonyState* UCosmColonySubsystem::FindBodyState(FName BodyName) const
{
	return BodyName.IsNone() ? nullptr : Bodies.Find(BodyName);
}

FCosmBodyColonyState& UCosmColonySubsystem::GetOrCreateBodyState(FName BodyName)
{
	if (FCosmBodyColonyState* Existing = Bodies.Find(BodyName))
	{
		return *Existing;
	}
	FCosmBodyColonyState State;
	State.BodyName = BodyName;
	State.bNetworkDirty = true;
	return Bodies.Add(BodyName, MoveTemp(State));
}

FCosmTileState* UCosmColonySubsystem::GetTileState(
	const ACosmPlanetActor* Planet, int32 CellIndex)
{
	const UCosmHexGrid* Grid = GetGrid(Planet);
	FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet));
	if (!Grid || !Body || CellIndex < 0 || CellIndex >= Grid->GetCellCount())
	{
		return nullptr;
	}
	return Body->Tiles.Find(FCosmTileId{ Grid->GetFrequency(), CellIndex });
}

const FCosmColony* UCosmColonySubsystem::FindColony(
	const ACosmPlanetActor* Planet, FName ColonyId) const
{
	return FindColonyById(FindBodyState(GetBodyName(Planet)), ColonyId);
}

double UCosmColonySubsystem::GetCurrentUniverseTimeSec() const
{
	const UCosmTimeSubsystem* Time = GetWorld()
		? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	return Time ? Time->GetUniverseTime() : 0.0;
}

bool UCosmColonySubsystem::FoundColony(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const FGuid& CoreBuildingId,
	FName& OutColonyId,
	FString& OutError,
	bool bUsesWorkforce)
{
	OutColonyId = NAME_None;
	const UCosmHexGrid* Grid = GetGrid(Planet);
	const FName BodyName = GetBodyName(Planet);
	if (!Grid || BodyName.IsNone() || CellIndex < 0 || CellIndex >= Grid->GetCellCount())
	{
		OutError = TEXT("Invalid planet or district");
		return false;
	}

	FCosmBodyColonyState& Body = GetOrCreateBodyState(BodyName);
	const FCosmTileId TileId{ Grid->GetFrequency(), CellIndex };
	if (!CanSettleDistrict(BodyName, TileId, OutError)) { return false; }
	if (const FCosmTileState* Existing = Body.Tiles.Find(TileId))
	{
		if (!Existing->ColonyId.IsNone())
		{
			OutError = TEXT("District is already claimed");
			return false;
		}
	}

	const int32 ColonyNumber = Body.Colonies.Num() + 1;
	const FName ColonyId(*FString::Printf(TEXT("%s_C%d"), *BodyName.ToString(), ColonyNumber));

	FCosmColony& Colony = Body.Colonies.AddDefaulted_GetRef();
	Colony.ColonyId = ColonyId;
	Colony.DisplayName = FText::FromString(FString::Printf(
		TEXT("%s Colony %d"), *BodyName.ToString(), ColonyNumber));
	Colony.BodyName = BodyName;
	Colony.CoreBuildingId = CoreBuildingId;
	Colony.bUsesWorkforce = bUsesWorkforce;
	Colony.FoundedAtUniverseSec = GetCurrentUniverseTimeSec();
	Colony.Tiles.Add(TileId);

	FCosmTileState& Tile = Body.Tiles.FindOrAdd(TileId);
	Tile.Id = TileId;
	Tile.ColonyId = ColonyId;
	Tile.bSurveyed = true;
	Tile.ClaimedAtUniverseSec = Colony.FoundedAtUniverseSec;
	InitializeTileDeposits(Planet, CellIndex, Tile);
	Body.MarkNetworkDirty();
	++StateRevision;

	OutColonyId = ColonyId;
	return true;
}

bool UCosmColonySubsystem::ClaimTile(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	FName ColonyId,
	FString& OutError)
{
	const UCosmHexGrid* Grid = GetGrid(Planet);
	FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet));
	if (!Grid || !Body)
	{
		OutError = TEXT("No colony state for this body");
		return false;
	}
	FCosmColony* Colony = Body->Colonies.FindByPredicate(
		[ColonyId](const FCosmColony& Candidate) { return Candidate.ColonyId == ColonyId; });
	if (!Colony)
	{
		OutError = TEXT("Unknown colony");
		return false;
	}

	const FCosmTileId TileId{ Grid->GetFrequency(), CellIndex };
	if (!CanSettleDistrict(Body->BodyName, TileId, OutError)) { return false; }
	if (const FCosmTileState* Existing = Body->Tiles.Find(TileId))
	{
		if (!Existing->ColonyId.IsNone())
		{
			OutError = TEXT("District is already claimed");
			return false;
		}
	}

	bool bAdjacent = false;
	for (int32 Slot = 0; Slot < Grid->GetNeighborCount(CellIndex); ++Slot)
	{
		const FCosmTileId Neighbor{ Grid->GetFrequency(), Grid->GetNeighbor(CellIndex, Slot) };
		const FCosmTileState* Other = Body->Tiles.Find(Neighbor);
		if (Other && Other->ColonyId == ColonyId)
		{
			bAdjacent = true;
			break;
		}
	}
	if (!bAdjacent)
	{
		OutError = TEXT("District must be adjacent to the colony");
		return false;
	}

	FCosmTileState& Tile = Body->Tiles.FindOrAdd(TileId);
	Tile.Id = TileId;
	Tile.ColonyId = ColonyId;
	Tile.bSurveyed = true;
	Tile.ClaimedAtUniverseSec = GetCurrentUniverseTimeSec();
	InitializeTileDeposits(Planet, CellIndex, Tile);
	Colony->Tiles.AddUnique(TileId);
	Body->MarkNetworkDirty();
	++StateRevision;
	return true;
}


bool UCosmColonySubsystem::SetColonyDesignation(
	FName BodyName, FName ColonyId, ECosmColonyDesignation Designation, FString& OutError)
{
	OutError.Reset();
	FCosmColony* Colony = FindColonyById(FindBodyState(BodyName), ColonyId);
	if (!Colony || Designation > ECosmColonyDesignation::SpaceIndustry)
	{
		OutError = TEXT("Unknown colony or invalid designation");
		return false;
	}
	if (Colony->Designation != Designation)
	{
		Colony->Designation = Designation;
		++StateRevision;
	}
	return true;
}

bool UCosmColonySubsystem::SetDistrictSpecialization(
	const ACosmPlanetActor* Planet, int32 CellIndex, ECosmDistrictSpecialization Specialization,
	FString& OutError)
{
	OutError.Reset();
	FCosmTileState* Tile = GetTileState(Planet, CellIndex);
	if (!Tile || Tile->ColonyId.IsNone() || Specialization > ECosmDistrictSpecialization::Industry)
	{
		OutError = TEXT("District must be claimed and specialization must be valid");
		return false;
	}
	if (Tile->Specialization != Specialization)
	{
		Tile->Specialization = Specialization;
		++StateRevision;
	}
	return true;
}

bool UCosmColonySubsystem::SetDistrictReserveFloor(
	const ACosmPlanetActor* Planet, int32 CellIndex, FName ResourceId, double FloorUnits,
	FString& OutError)
{
	OutError.Reset();
	FCosmTileState* Tile = GetTileState(Planet, CellIndex);
	if (!Tile || Tile->ColonyId.IsNone() || ResourceId.IsNone()
		|| !FMath::IsFinite(FloorUnits) || FloorUnits < 0.0)
	{
		OutError = TEXT("A claimed district, resource and nonnegative reserve are required");
		return false;
	}
	if (Tile->LocalReserveFloors.FindRef(ResourceId) != FloorUnits)
	{
		if (FloorUnits == 0.0)
		{
			Tile->LocalReserveFloors.Remove(ResourceId);
		}
		else
		{
			Tile->LocalReserveFloors.Add(ResourceId, FloorUnits);
		}
		++StateRevision;
	}
	return true;
}

bool UCosmColonySubsystem::RecordDelegationVerification(
	FName BodyName, ECosmDelegationDomain Domain, FName ScopeKey, const FGuid& EvidenceId)
{
	FCosmBodyColonyState* Body = FindBodyState(BodyName);
	if (!Body || Domain > ECosmDelegationDomain::Migration || ScopeKey.IsNone() || !EvidenceId.IsValid())
	{
		return false;
	}
	if (!IsDelegationVerified(BodyName, Domain, ScopeKey))
	{
		FCosmDelegationReceipt& Receipt = Body->VerificationReceipts.AddDefaulted_GetRef();
		Receipt.Domain = Domain;
		Receipt.ScopeKey = ScopeKey;
		Receipt.EvidenceId = EvidenceId;
		Receipt.VerifiedAtUniverseSec = Body->SettledUniverseTimeSec >= 0.
			? Body->SettledUniverseTimeSec : GetCurrentUniverseTimeSec();
		++StateRevision;
	}
	return true;
}

bool UCosmColonySubsystem::IsDelegationVerified(
	FName BodyName, ECosmDelegationDomain Domain, FName ScopeKey) const
{
	const FCosmBodyColonyState* Body = FindBodyState(BodyName);
	// Administrative knowledge travels with the civilization. Per-lane scopes
	// still require their own completed manual delivery.
	const auto* Colony = FindColonyById(Body, ScopeKey);
	if (Colony && Colony->bIndustrialEconomy)
	{
		for (const auto& Pair : Bodies)
		{
			for (const auto& Receipt : Pair.Value.VerificationReceipts)
			{
				if (Receipt.Domain == Domain && FindColonyById(&Pair.Value, Receipt.ScopeKey)) { return true; }
			}
		}
	}
	return Body && !ScopeKey.IsNone() && Body->VerificationReceipts.ContainsByPredicate(
		[Domain, ScopeKey](const FCosmDelegationReceipt& Receipt)
		{
			return Receipt.Domain == Domain && Receipt.ScopeKey == ScopeKey;
		});
}

bool UCosmColonySubsystem::SetColonyDelegation(
	FName BodyName, FName ColonyId, ECosmDelegationDomain Domain, bool bEnabled, FString& OutError)
{
	OutError.Reset();
	FCosmColony* Colony = FindColonyById(FindBodyState(BodyName), ColonyId);
	if (!Colony || Domain > ECosmDelegationDomain::Migration)
	{
		OutError = TEXT("Unknown colony or delegation domain");
		return false;
	}
	if (bEnabled && !IsDelegationVerified(BodyName, Domain, ColonyId))
	{
		OutError = TEXT("Complete a manual operation before enabling delegation");
		return false;
	}

	bool* bDelegated = nullptr;
	switch (Domain)
	{
	case ECosmDelegationDomain::Construction: bDelegated = &Colony->bDelegateConstruction; break;
	case ECosmDelegationDomain::Jobs: bDelegated = &Colony->bDelegateJobs; break;
	case ECosmDelegationDomain::Freight: bDelegated = &Colony->bDelegateFreight; break;
	case ECosmDelegationDomain::Migration: bDelegated = &Colony->bDelegateMigration; break;
	}
	if (bDelegated && *bDelegated != bEnabled)
	{
		*bDelegated = bEnabled;
		++StateRevision;
	}
	return true;
}

int32 UCosmColonySubsystem::GetColonyHousingCapacity(FName BodyName, FName ColonyId) const
{
	const FCosmBodyColonyState* Body = FindBodyState(BodyName);
	const FCosmColony* Colony = FindColonyById(Body, ColonyId);
	int64 Capacity = 0;
	if (Colony)
	{
		for (const FCosmTileId& TileId : Colony->Tiles)
		{
			const FCosmTileState* Tile = Body->Tiles.Find(TileId);
			if (!Tile || Tile->ColonyId != ColonyId)
			{
				continue;
			}
			for (const FGuid& BuildingId : Tile->Buildings)
			{
				const FCosmBuildingRuntime* Runtime = BuildingRuntimes.Find(BuildingId);
				if (Runtime && Runtime->BodyName == BodyName && Runtime->TileId == TileId
					&& Runtime->State == EConstructionState::Active)
				{
					if (const UBuildingDefinition* Definition = FindBuildingDefinition(Runtime->DefinitionId))
					{
						Capacity += int64(FMath::Max(0, Definition->HousingCapacity)) * Body->BuildingPolicies.FindRef(BuildingId).Scale;
					}
				}
			}
		}
	}
	return static_cast<int32>(FMath::Min<int64>(Capacity, MAX_int32));
}

bool UCosmColonySubsystem::SetColonyPopulation(
	FName BodyName, FName ColonyId, int32 ResidentPop, int32 EmployablePop, FString& OutError)
{
	OutError.Reset();
	FCosmColony* Colony = FindColonyById(FindBodyState(BodyName), ColonyId);
	if (!Colony || ResidentPop < 0 || EmployablePop < 0 || EmployablePop > ResidentPop)
	{
		OutError = TEXT("A valid colony and an employable population within the resident count are required");
		return false;
	}

	FCosmColonyPopulation& Population = Colony->Population;
	if (!Colony->bUsesWorkforce || Population.ResidentPop != ResidentPop || Population.EmployablePop != EmployablePop)
	{
		Colony->bUsesWorkforce = true;
		Population.ResidentPop = ResidentPop;
		Population.EmployablePop = EmployablePop;
		Population.Technicians = FMath::Min(Population.Technicians, EmployablePop);
		++StateRevision;
	}
	return true;
}

bool UCosmColonySubsystem::ReserveArrivalBerths(
	FName BodyName, FName ColonyId, int32 Count, FString& OutError)
{
	OutError.Reset();
	FCosmColony* Colony = FindColonyById(FindBodyState(BodyName), ColonyId);
	if (!Colony || Count <= 0)
	{
		OutError = TEXT("A valid colony and a positive berth count are required");
		return false;
	}

	FCosmColonyPopulation& Population = Colony->Population;
	if (static_cast<int64>(Population.ResidentPop) + Population.ReservedArrivalBerths + Count
		> GetColonyHousingCapacity(BodyName, ColonyId))
	{
		OutError = TEXT("Insufficient housing for arrival berths");
		return false;
	}
	Population.ReservedArrivalBerths += Count;
	++StateRevision;
	return true;
}

bool UCosmColonySubsystem::ReleaseArrivalBerths(FName BodyName, FName ColonyId, int32 Count)
{
	FCosmColony* Colony = FindColonyById(FindBodyState(BodyName), ColonyId);
	if (!Colony || Count <= 0)
	{
		return false;
	}

	int32& Reserved = Colony->Population.ReservedArrivalBerths;
	const int32 Released = FMath::Min(Reserved, Count);
	if (Released > 0)
	{
		Reserved -= Released;
		++StateRevision;
	}
	return true;
}

bool UCosmColonySubsystem::AdmitCrewBatch(
	FName BodyName, FName ColonyId, int32 Residents, int32 Employable,
	bool bConsumeReservedBerths, FString& OutError)
{
	OutError.Reset();
	FCosmColony* Colony = FindColonyById(FindBodyState(BodyName), ColonyId);
	if (!Colony || Residents <= 0 || Employable < 0 || Employable > Residents)
	{
		OutError = TEXT("A valid colony and crew counts are required");
		return false;
	}

	FCosmColonyPopulation& Population = Colony->Population;
	const int32 ConsumedBerths = bConsumeReservedBerths ? Residents : 0;
	if (ConsumedBerths > Population.ReservedArrivalBerths)
	{
		OutError = TEXT("Insufficient reserved berths for this crew");
		return false;
	}

	const int32 RemainingBerths = Population.ReservedArrivalBerths - ConsumedBerths;
	if (static_cast<int64>(Population.ResidentPop) + Residents + RemainingBerths
		> GetColonyHousingCapacity(BodyName, ColonyId))
	{
		OutError = TEXT("Insufficient housing for this crew");
		return false;
	}
	Colony->bUsesWorkforce = true;
	Population.ResidentPop += Residents;
	Population.EmployablePop += Employable;
	Population.ReservedArrivalBerths = RemainingBerths;
	++StateRevision;
	return true;
}

bool UCosmColonySubsystem::SetBuildingProductionMethod(
	FName BodyName, const FGuid& BuildingId, FName MethodId, FString& OutError)
{
	OutError.Reset();
	FCosmBodyColonyState* Body = FindBodyState(BodyName);
	const FCosmBuildingRuntime* Runtime = BuildingRuntimes.Find(BuildingId);
	const UBuildingDefinition* Definition = Runtime && Runtime->BodyName == BodyName
		? FindBuildingDefinition(Runtime->DefinitionId) : nullptr;
	if (!Body || !Definition || !Definition->FindProductionMethod(MethodId))
	{
		OutError = TEXT("Unknown building or production method");
		return false;
	}

	FCosmMethodPreview Preview;
	PreviewProductionMethod(BodyName, BuildingId, MethodId, Preview);
	if (Preview.BlockReason == ECosmBlockReason::InsufficientResearch)
	{
		OutError = FString::Printf(TEXT("Automation requires %.1f more lifetime research (no points spent)"),
			Preview.ResearchRequired - Preview.ResearchAvailable);
		return false;
	}
	if (Preview.BlockReason == ECosmBlockReason::InvalidTerrain)
	{
		OutError = TEXT("This method needs a breathable atmosphere");
		return false;
	}
	FCosmBuildingPolicy& Policy = Body->BuildingPolicies.FindOrAdd(BuildingId);
	if (Policy.ProductionMethodId != MethodId)
	{
		Policy.BuildingId = BuildingId;
		Policy.ProductionMethodId = MethodId;
		++StateRevision;
	}
	return true;
}

bool UCosmColonySubsystem::SetBuildingJobPolicy(
	FName BodyName, const FGuid& BuildingId, int32 Priority, int32 LockedWorkers, int32 MaxWorkersCap,
	FString& OutError)
{
	OutError.Reset();
	FCosmBodyColonyState* Body = FindBodyState(BodyName);
	const FCosmBuildingRuntime* Runtime = BuildingRuntimes.Find(BuildingId);
	if (!Body || !Runtime || Runtime->BodyName != BodyName || LockedWorkers < 0 || MaxWorkersCap < -1)
	{
		OutError = TEXT("Unknown building or invalid worker lock or cap");
		return false;
	}

	const FCosmBuildingPolicy Current = Body->BuildingPolicies.FindRef(BuildingId);
	if (Current.Priority != Priority || Current.LockedWorkers != LockedWorkers
		|| Current.MaxWorkersCap != MaxWorkersCap)
	{
		FCosmBuildingPolicy& Policy = Body->BuildingPolicies.FindOrAdd(BuildingId);
		Policy.BuildingId = BuildingId;
		Policy.Priority = Priority;
		Policy.LockedWorkers = LockedWorkers;
		Policy.MaxWorkersCap = MaxWorkersCap;
		const auto* Tile = Body->Tiles.Find(Runtime->TileId);
		auto* Colony = Tile ? FindColonyById(Body, Tile->ColonyId) : nullptr;
		if (Colony && Colony->bIndustrialEconomy)
		{
			RecordDelegationVerification(BodyName, ECosmDelegationDomain::Jobs, Colony->ColonyId, BuildingId);
			AssignIndustrialJobs(*Body, *Colony);
		}
		++StateRevision;
	}
	return true;
}


bool UCosmColonySubsystem::EvaluateNextDelegatedBuild(
	const ACosmPlanetActor* Planet, FName ColonyId, FCosmTileId& OutTileId,
	FName& OutBuildingId, ECosmBlockReason& OutBlockReason) const
{
	OutTileId = FCosmTileId();
	OutBuildingId = NAME_None;
	OutBlockReason = ECosmBlockReason::None;
	const FName BodyName = GetBodyName(Planet);
	const FCosmBodyColonyState* Body = FindBodyState(BodyName);
	const FCosmColony* Colony = FindColonyById(Body, ColonyId);
	if (!Colony)
	{
		return false;
	}

	if (Colony->bIndustrialEconomy)
	{
		return EvaluateIndustrialBuild(*Body, *Colony, OutTileId, OutBuildingId, OutBlockReason);
	}
	UCosmColonySubsystem* MutableThis = const_cast<UCosmColonySubsystem*>(this);
	const UCosmHexGrid* Grid = MutableThis->GetGrid(Planet);
	if (!Grid)
	{
		return false;
	}
	const int32 Housing = GetColonyHousingCapacity(BodyName, ColonyId);
	const int32 Residents = Colony->Population.ResidentPop;
	bool bPowerStarved = false;
	bool bExtraction = false;
	bool bIndustry = false;
	TArray<const FCosmTileState*, TInlineAllocator<8>> Tiles;
	for (const FCosmTileId& TileId : Colony->Tiles)
	{
		const FCosmTileState* Tile = Body->Tiles.Find(TileId);
		if (!Tile || Tile->ColonyId != ColonyId || TileId.Frequency != Grid->GetFrequency())
		{
			continue;
		}
		Tiles.Add(Tile);
		bExtraction |= Tile->Specialization == ECosmDistrictSpecialization::Extraction;
		bIndustry |= Tile->Specialization == ECosmDistrictSpecialization::Industry;
		for (const FGuid& BuildingId : Tile->Buildings)
		{
			const FCosmBuildingRuntime* Runtime = BuildingRuntimes.Find(BuildingId);
			bPowerStarved |= Runtime && Runtime->State == EConstructionState::Active
				&& Runtime->BodyName == BodyName && Runtime->TileId == TileId
				&& Runtime->BlockReason == ECosmBlockReason::InsufficientPower;
		}
	}

	ECosmDistrictSpecialization Preferred = ECosmDistrictSpecialization::None;
	if (Residents > Housing || (Housing > 0 && Residents == Housing))
	{
		OutBuildingId = TEXT("Habitat");
	}
	else if (bPowerStarved)
	{
		OutBuildingId = TEXT("Solar");
	}
	else if (Colony->Designation == ECosmColonyDesignation::MiningOutpost || bExtraction)
	{
		OutBuildingId = TEXT("MetalMine");
		Preferred = ECosmDistrictSpecialization::Extraction;
	}
	else if (Colony->Designation == ECosmColonyDesignation::IndustrialColony || bIndustry)
	{
		OutBuildingId = TEXT("ProductionZone");
		Preferred = ECosmDistrictSpecialization::Industry;
	}
	else
	{
		return false;
	}

	Tiles.Sort([Preferred](const FCosmTileState& A, const FCosmTileState& B)
	{
		const bool bPreferredA = Preferred != ECosmDistrictSpecialization::None
			&& A.Specialization == Preferred;
		const bool bPreferredB = Preferred != ECosmDistrictSpecialization::None
			&& B.Specialization == Preferred;
		return bPreferredA != bPreferredB ? bPreferredA : A.Id.CellIndex < B.Id.CellIndex;
	});

	const UBuildingDefinition* Definition = MutableThis->FindOrCreateDelegatedBuildingDefinition(
		OutBuildingId);
	FString Error;
	for (const FCosmTileState* Tile : Tiles)
	{
		if (!MutableThis->ValidateBuildingPlacement(Planet, Tile->Id.CellIndex, *Definition, Error))
		{
			continue;
		}
		if (CanAffordBuilding(Planet, Tile->Id.CellIndex, *Definition, Error))
		{
			OutTileId = Tile->Id;
			OutBlockReason = ECosmBlockReason::None;
			return true;
		}
		if (!OutTileId.IsValid())
		{
			OutTileId = Tile->Id;
			OutBlockReason = ECosmBlockReason::InsufficientBuildStock;
		}
	}
	return false;
}

bool UCosmColonySubsystem::IsFootprintInsideDistrict(
	const ACosmPlanetActor* Planet,
	const FCosmSurfaceSample& Surface,
	const FVector& FootprintM,
	int32 CellIndex)
{
	const UCosmHexGrid* Grid = GetGrid(Planet);
	if (!Grid || CellIndex < 0 || CellIndex >= Grid->GetCellCount())
	{
		return false;
	}
	const FVector Up = Surface.GetRadialUp();
	if (Up.IsNearlyZero())
	{
		return false;
	}
	const FVector Ref = FMath::Abs(Up.Z) > 0.9
		? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
	const FVector East = FVector::CrossProduct(Up, Ref).GetSafeNormal();
	const FVector North = FVector::CrossProduct(Up, East).GetSafeNormal();
	const double RadiusM = FMath::Max(Surface.DatumRadiusM, 1.0);
	const double HalfX = FMath::Max(FootprintM.X, 0.0) * 0.5;
	const double HalfY = FMath::Max(FootprintM.Y, 0.0) * 0.5;

	for (int32 SignY = -1; SignY <= 1; SignY += 2)
	{
		for (int32 SignX = -1; SignX <= 1; SignX += 2)
		{
			const FVector Offset = East * (HalfX * SignX) + North * (HalfY * SignY);
			const FVector Dir = (Up + Offset / RadiusM).GetSafeNormal();
			if (FindTileAtDir(Planet, Dir) != CellIndex)
			{
				return false;
			}
		}
	}
	return true;
}

bool UCosmColonySubsystem::ValidateBuildingPlacement(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const UBuildingDefinition& Definition,
	FString& OutError)
{
	const UCosmHexGrid* Grid = GetGrid(Planet);
	FCosmTileAttributes Attributes;
	if (!Grid || !GetTileAttributes(Planet, CellIndex, Attributes))
	{
		OutError = TEXT("Invalid district");
		return false;
	}

	if (!CanSettleDistrict(GetBodyName(Planet), Attributes.Id, OutError)) { return false; }
	const FCosmTileState* Tile = GetTileState(Planet, CellIndex);
	const bool bClaimed = Tile && !Tile->ColonyId.IsNone();
	if (!bClaimed && !Definition.bFoundsColony)
	{
		OutError = TEXT("District is not part of a colony");
		return false;
	}

	if (Definition.bRequiresLand && Attributes.Terrain == ECosmTileTerrain::Ocean)
	{
		OutError = TEXT("Building requires land");
		return false;
	}
	if (Definition.bRequiresCoast && Attributes.Terrain != ECosmTileTerrain::Coast)
	{
		OutError = TEXT("Building requires a coast");
		return false;
	}
	if (!Definition.RequiredBiome.IsNone()
		&& Definition.RequiredBiome != TEXT("None")
		&& Definition.RequiredBiome != Attributes.BiomeId)
	{
		OutError = FString::Printf(
			TEXT("Requires biome '%s'"), *Definition.RequiredBiome.ToString());
		return false;
	}
	if (Attributes.BuildableFraction <= 0.0)
	{
		OutError = TEXT("District has no buildable ground");
		return false;
	}

	double UsedArea = 0.0;
	if (Tile)
	{
		for (const TPair<FGuid, double>& Pair : Tile->BuildingAreaM2)
		{
			UsedArea += Pair.Value;
		}
	}
	const double Limit = Attributes.AreaM2 * Attributes.BuildableFraction * 0.6;
	if (UsedArea + Definition.GetEffectiveAreaM2() > Limit)
	{
		OutError = TEXT("District building area is full");
		return false;
	}
	return true;
}

bool UCosmColonySubsystem::PlaceBuilding(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const FGuid& BuildingId,
	const UBuildingDefinition& Definition,
	FName& OutColonyId,
	FString& OutError)
{
	OutColonyId = NAME_None;
	if (!ValidateBuildingPlacement(Planet, CellIndex, Definition, OutError))
	{
		return false;
	}

	const UCosmHexGrid* Grid = GetGrid(Planet);
	if (!Grid)
	{
		OutError = TEXT("Invalid planet");
		return false;
	}
	FCosmBodyColonyState& Body = GetOrCreateBodyState(GetBodyName(Planet));
	const FCosmTileId TileId{ Grid->GetFrequency(), CellIndex };

	FCosmTileState* Tile = Body.Tiles.Find(TileId);
	if (!Tile || Tile->ColonyId.IsNone())
	{
		// A founding building next to an existing colony expands it; an
		// isolated site starts a new colony.
		const FName AdjacentColony = FindAdjacentColony(Body, *Grid, TileId);
		if (!AdjacentColony.IsNone())
		{
			if (!ClaimTile(Planet, CellIndex, AdjacentColony, OutError))
			{
				return false;
			}
		}
		else
		{
			FName NewColonyId;
			if (!FoundColony(Planet, CellIndex, BuildingId, NewColonyId, OutError))
			{
				return false;
			}
		}
		Tile = Body.Tiles.Find(TileId);
	}
	if (!Tile)
	{
		OutError = TEXT("District state was not created");
		return false;
	}

	Tile->Buildings.AddUnique(BuildingId);
	Tile->BuildingAreaM2.Add(BuildingId, Definition.GetEffectiveAreaM2());
	OutColonyId = Tile->ColonyId;
	++StateRevision;
	return true;
}

bool UCosmColonySubsystem::SubmitBuildingPlacement(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const FGuid& BuildingId,
	const UBuildingDefinition& Definition,
	FName& OutColonyId,
	FString& OutError)
{
	OutColonyId = NAME_None;
	OutError.Reset();
	if (!ValidateBuildingPlacement(Planet, CellIndex, Definition, OutError))
	{
		return false;
	}
	if (!BuildingId.IsValid())
	{
		OutError = TEXT("Invalid building id");
		return false;
	}

	FCosmTileState* Payer = nullptr;
	if (!FindCostSourceTile(Planet, CellIndex, Definition, Payer, OutError))
	{
		return false;
	}
	const bool bReserved = Payer != nullptr;
	if (bReserved && !ReserveStock(
		Planet, Payer->Id.CellIndex, BuildingId, TEXT("Build"), Definition.BuildCost, OutError))
	{
		return false;
	}

	const FName BodyName = GetBodyName(Planet);
	if (!PlaceBuilding(Planet, CellIndex, BuildingId, Definition, OutColonyId, OutError))
	{
		if (bReserved)
		{
			ReleaseReservation(BodyName, BuildingId);
		}
		return false;
	}

	// The hold and its already claimed payer remain valid throughout placement.
	return !bReserved || CommitReservation(BodyName, BuildingId, OutError);
}

void UCosmColonySubsystem::UnregisterBuilding(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const FGuid& BuildingId)
{
	int32 Removed = BuildingRuntimes.Remove(BuildingId);
	if (FCosmTileState* Tile = GetTileState(Planet, CellIndex))
	{
		Removed += Tile->Buildings.Remove(BuildingId);
		Removed += Tile->BuildingAreaM2.Remove(BuildingId);
		Removed += Tile->DelegatedBuildingDefinitions.Remove(BuildingId);
		if (FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet)))
		{
			Removed += Body->BuildingPolicies.Remove(BuildingId);
		}
	}
	if (Removed > 0)
	{
		++StateRevision;
	}
}

void UCosmColonySubsystem::InitializeTileDeposits(
	const ACosmPlanetActor* Planet, int32 CellIndex, FCosmTileState& Tile)
{
	if (Tile.bDepositsInitialized)
	{
		return;
	}
	Tile.bDepositsInitialized = true;

	FCosmTileAttributes Attributes;
	if (!GetTileAttributes(Planet, CellIndex, Attributes))
	{
		return;
	}
	Tile.bBreathable = Planet && Planet->GetPlanetDefinition()
		&& Planet->GetPlanetDefinition()->Atmosphere.bHasAtmosphere
		&& Planet->GetPlanetDefinition()->ColonyRulesetId != TEXT("airless");
	for (const FCosmResourceDeposit& Deposit : Attributes.Deposits)
	{
		if (!Deposit.ResourceId.IsNone())
		{
			Tile.DepositRemaining.Add(Deposit.ResourceId, Deposit.ReserveUnits);
			Tile.DepositGrade.Add(Deposit.ResourceId, Deposit.Grade * Deposit.Accessibility);
		}
	}
}

void UCosmColonySubsystem::RegisterBuildingRecord(
	FName BodyName,
	const FCosmTileId& TileId,
	const FGuid& InstanceId,
	const UBuildingDefinition& Definition,
	EConstructionState State,
	double ProgressSec)
{
	if (BodyName.IsNone() || !TileId.IsValid() || !InstanceId.IsValid())
	{
		return;
	}

	BuildingDefinitions.Add(Definition.BuildingId, const_cast<UBuildingDefinition*>(&Definition));

	FCosmBuildingRuntime& Runtime = BuildingRuntimes.FindOrAdd(InstanceId);
	Runtime.InstanceId = InstanceId;
	Runtime.DefinitionId = Definition.BuildingId;
	Runtime.BodyName = BodyName;
	Runtime.TileId = TileId;
	Runtime.State = State;
	Runtime.ProgressSec = FMath::Max(0.0, ProgressSec);
	if (auto* Body = FindBodyState(BodyName))
	{
		const auto* Tile = Body->Tiles.Find(TileId);
		const auto* Colony = Tile ? FindColonyById(Body, Tile->ColonyId) : nullptr;
		if (Colony && Colony->bIndustrialEconomy)
		{
			auto& Policy = Body->BuildingPolicies.FindOrAdd(InstanceId);
			if (!Policy.BuildingId.IsValid())
			{
				Policy.BuildingId = InstanceId;
				Policy.LockedWorkers = Definition.BaseJobSlots;
				if (State == EConstructionState::Constructing && Definition.BuildTimeSec > Runtime.ProgressSec)
				{
					Policy.Scale = 0;
					Policy.ExpansionRemainingSec = Definition.BuildTimeSec - Runtime.ProgressSec;
				}
			}
			// A newly projected scene actor may arrive already marked active. The
			// industrial construction ledger owns the completion time across scenes.
			Runtime.State = Policy.Scale == 0 ? EConstructionState::Constructing : EConstructionState::Active;
		}
	}
	if (State != EConstructionState::Active)
	{
		Runtime.bStarved = false;
	}
	++StateRevision;
}

void UCosmColonySubsystem::RegisterBuilding(
	const ACosmConstructionSite& Site, FName BodyName)
{
	if (Site.BuildingDef && Site.GetTileId().IsValid())
	{
		RegisterBuildingRecord(
			BodyName, Site.GetTileId(), Site.GetPersistentId(), *Site.BuildingDef,
			Site.State, Site.GetBuildProgress());
	}
}

void UCosmColonySubsystem::UpdateBuildingState(
	const FGuid& InstanceId, EConstructionState State, double ProgressSec)
{
	if (FCosmBuildingRuntime* Runtime = BuildingRuntimes.Find(InstanceId))
	{
		ProgressSec = FMath::Max(0.0, ProgressSec);
		if (Runtime->State == State && Runtime->ProgressSec == ProgressSec)
		{
			return;
		}
		Runtime->State = State;
		Runtime->ProgressSec = ProgressSec;
		if (State != EConstructionState::Active)
		{
			Runtime->bStarved = false;
		}
		++StateRevision;
	}
}

void UCosmColonySubsystem::ClearBuildingRuntimes()
{
	if (!BuildingRuntimes.IsEmpty() || !BuildingDefinitions.IsEmpty())
	{
		++StateRevision;
	}
	BuildingRuntimes.Reset();
	BuildingDefinitions.Reset();
}

const UBuildingDefinition* UCosmColonySubsystem::FindBuildingDefinition(
	FName DefinitionId) const
{
	const TObjectPtr<UBuildingDefinition>* Found = BuildingDefinitions.Find(DefinitionId);
	return Found ? Found->Get() : nullptr;
}

const UBuildingDefinition* UCosmColonySubsystem::FindOrCreateDelegatedBuildingDefinition(
	FName DefinitionId)
{
	if (const UBuildingDefinition* Definition = GetBuildingDefinition(DefinitionId))
	{
		return Definition;
	}
	UBuildingDefinition* Definition = UCosmBuildManager::CreateStockBuilding(this, DefinitionId);
	BuildingDefinitions.Add(DefinitionId, Definition);
	return Definition;
}

void UCosmColonySubsystem::RestoreDelegatedBuildingRecords(const FCosmBodyColonyState& Body)
{
	for (const TPair<FCosmTileId, FCosmTileState>& Tile : Body.Tiles)
	{
		for (const TPair<FGuid, FName>& Building : Tile.Value.DelegatedBuildingDefinitions)
		{
			if (Tile.Value.Buildings.Contains(Building.Key) && !Building.Value.IsNone())
			{
				RegisterBuildingRecord(Body.BodyName, Tile.Key, Building.Key,
					*FindOrCreateDelegatedBuildingDefinition(Building.Value),
					Body.BuildingPolicies.FindRef(Building.Key).Scale == 0
						? EConstructionState::Constructing : EConstructionState::Active);
			}
		}
	}
}

double UCosmColonySubsystem::GetTileStorageCapacity(
	const ACosmPlanetActor* Planet, int32 CellIndex, FName ResourceId) const
{
	const UCosmHexGrid* Grid = const_cast<UCosmColonySubsystem*>(this)->GetGrid(Planet);
	if (!Grid || CellIndex < 0 || CellIndex >= Grid->GetCellCount())
	{
		return 0.0;
	}
	const FName BodyName = GetBodyName(Planet);
	const FCosmTileId TileId{ Grid->GetFrequency(), CellIndex };
	FCosmBodyColonyState* Body = const_cast<UCosmColonySubsystem*>(this)->FindBodyState(BodyName);
	if (!Body)
	{
		return 0.0;
	}

	FCosmStorageCache Cache;
	BuildStorageCache(*Body, BodyName, Cache);
	return GetStorageFromCache(Cache, TileId, ResourceId);
}

void UCosmColonySubsystem::BuildStorageCache(
	const FCosmBodyColonyState& Body,
	FName BodyName,
	FCosmStorageCache& OutCache) const
{
	OutCache.Reset();

	const UCosmTileRuleset* Ruleset = nullptr;
	if (const ACosmPlanetActor* Planet = FindPlanetByName(BodyName))
	{
		Ruleset = const_cast<UCosmColonySubsystem*>(this)->GetRulesetForPlanet(Planet);
	}
	const double BaseStorage = Ruleset ? Ruleset->BaseStorageUnits : 1000.0;

	for (const TPair<FCosmTileId, FCosmTileState>& Pair : Body.Tiles)
	{
		if (!Pair.Value.ColonyId.IsNone())
		{
			OutCache.FindOrAdd(Pair.Key).FindOrAdd(TEXT("*")) += BaseStorage;
		}
	}

	for (const TPair<FGuid, FCosmBuildingRuntime>& Pair : BuildingRuntimes)
	{
		const FCosmBuildingRuntime& Runtime = Pair.Value;
		if (Runtime.BodyName != BodyName || Runtime.State != EConstructionState::Active)
		{
			continue;
		}
		const UBuildingDefinition* Definition =
			FindBuildingDefinition(Runtime.DefinitionId);
		if (!Definition)
		{
			continue;
		}
		TMap<FName, double>& Caps = OutCache.FindOrAdd(Runtime.TileId);
		for (const TPair<FName, double>& Storage : Definition->StorageCapacity)
		{
			Caps.FindOrAdd(Storage.Key) += FMath::Max(0.0, Storage.Value) * Body.BuildingPolicies.FindRef(Pair.Key).Scale;
		}
	}
}

double UCosmColonySubsystem::GetStorageFromCache(
	const FCosmStorageCache& Cache,
	const FCosmTileId& TileId,
	FName ResourceId) const
{
	const TMap<FName, double>* Caps = Cache.Find(TileId);
	if (!Caps)
	{
		return 0.0;
	}
	return FMath::Max(0.0, Caps->FindRef(TEXT("*")) + Caps->FindRef(ResourceId));
}

void UCosmColonySubsystem::GetBodyResourceTotals(
	FName BodyName, TMap<FName, double>& OutTotals) const
{
	OutTotals.Reset();
	const FCosmBodyColonyState* Body = FindBodyState(BodyName);
	if (!Body)
	{
		return;
	}
	for (const TPair<FCosmTileId, FCosmTileState>& Pair : Body->Tiles)
	{
		if (Pair.Value.ColonyId.IsNone())
		{
			continue;
		}
		for (const TPair<FName, double>& Resource : Pair.Value.Inventory)
		{
			OutTotals.FindOrAdd(Resource.Key) += FMath::Max(0.0, Resource.Value);
		}
	}
}

int32 UCosmColonySubsystem::GetStarvedBuildingCount(FName BodyName) const
{
	int32 Count = 0;
	for (const TPair<FGuid, FCosmBuildingRuntime>& Pair : BuildingRuntimes)
	{
		if (Pair.Value.BodyName == BodyName
			&& Pair.Value.State == EConstructionState::Active
			&& Pair.Value.bStarved)
		{
			++Count;
		}
	}
	return Count;
}

double UCosmColonySubsystem::GetTileHeldStock(
	FName BodyName, const FCosmTileId& TileId, FName ResourceId) const
{
	const FCosmBodyColonyState* Body = FindBodyState(BodyName);
	double Held = 0.0;
	if (Body)
	{
		for (const FCosmStockReservation& Entry : Body->Reservations)
		{
			if (Entry.State == ECosmReservationState::Held && Entry.TileId == TileId)
			{
				Held += GetReservedAmount(Entry, ResourceId);
			}
		}
	}
	return Held;
}

double UCosmColonySubsystem::GetTileAvailableStock(
	FName BodyName, const FCosmTileId& TileId, FName ResourceId) const
{
	const FCosmBodyColonyState* Body = FindBodyState(BodyName);
	const FCosmTileState* Tile = Body ? Body->Tiles.Find(TileId) : nullptr;
	return Tile ? FMath::Max(0.0,
		Tile->Inventory.FindRef(ResourceId) - GetTileHeldStock(BodyName, TileId, ResourceId)) : 0.0;
}

bool UCosmColonySubsystem::HasAvailableStock(
	FName BodyName,
	const FCosmTileId& TileId,
	const TMap<FName, double>& Amounts,
	FString& OutError) const
{
	for (const TPair<FName, double>& Amount : Amounts)
	{
		if (!FMath::IsFinite(Amount.Value) || Amount.Value < 0.0)
		{
			OutError = TEXT("Stock amounts must be finite and nonnegative");
			return false;
		}
		if (GetTileAvailableStock(BodyName, TileId, Amount.Key) + StockTolerance < Amount.Value)
		{
			OutError = FString::Printf(
				TEXT("Not enough %s (need %.1f)"), *Amount.Key.ToString(), Amount.Value);
			return false;
		}
	}
	return true;
}

bool UCosmColonySubsystem::ReserveStock(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const FGuid& RequestId,
	FName Purpose,
	const TMap<FName, double>& Amounts,
	FString& OutError)
{
	OutError.Reset();
	if (!RequestId.IsValid())
	{
		OutError = TEXT("Invalid stock reservation id");
		return false;
	}
	const FName BodyName = GetBodyName(Planet);
	FCosmTileState* Tile = GetTileState(Planet, CellIndex);
	if (!Tile || Tile->ColonyId.IsNone())
	{
		OutError = TEXT("Stock can only be reserved in a claimed district");
		return false;
	}

	FCosmBodyColonyState* Body = FindBodyState(BodyName);
	if (const FCosmStockReservation* Existing = FindReservation(Body, RequestId))
	{
		if (Existing->State != ECosmReservationState::Held
			|| Existing->TileId != Tile->Id || !Existing->Amounts.OrderIndependentCompareEqual(Amounts))
		{
			OutError = TEXT("Stock reservation id is already in use");
			return false;
		}
		return true;
	}
	if (Body->SettledUniverseTimeSec >= 0. && Body->EconomyRemainderSec >= 1.
		&& Body->SettledUniverseTimeSec + 1. < GetCurrentUniverseTimeSec() && Purpose != TEXT("Expansion"))
	{
		OutError = TEXT("Waiting for the district ledger to catch up");
		return false;
	}
	if (!HasAvailableStock(BodyName, Tile->Id, Amounts, OutError))
	{
		return false;
	}

	FCosmStockReservation Entry;
	Entry.RequestId = RequestId;
	Entry.TileId = Tile->Id;
	Entry.Purpose = Purpose;
	Entry.Amounts = Amounts;
	for (const TPair<FName, double>& Amount : Amounts)
	{
		const double Available = GetTileAvailableStock(BodyName, Tile->Id, Amount.Key);
		if (Available < Amount.Value)
		{
			Entry.HeldAmountOverrides.Add(Amount.Key, Available);
		}
	}
	Body->Reservations.Add(MoveTemp(Entry));
	++StateRevision;
	return true;
}

bool UCosmColonySubsystem::CommitReservation(
	FName BodyName, const FGuid& RequestId, FString& OutError, int32 DepartingCrew)
{
	OutError.Reset();
	FCosmBodyColonyState* Body = FindBodyState(BodyName);
	FCosmStockReservation* Entry = FindReservation(Body, RequestId);
	if (!Entry || Entry->State == ECosmReservationState::Released)
	{
		OutError = TEXT("Stock reservation is unknown or released");
		return false;
	}
	if (Entry->State == ECosmReservationState::Committed)
	{
		return true;
	}
	FCosmTileState* Tile = Body->Tiles.Find(Entry->TileId);
	if (!Tile || Tile->ColonyId.IsNone())
	{
		OutError = TEXT("Reserved district is no longer claimed");
		return false;
	}

	if (DepartingCrew != 0)
	{
		FCosmColony* Colony = FindColonyById(Body, Tile->ColonyId);
		if (!Colony || DepartingCrew < 0 || Colony->Population.EmployablePop < DepartingCrew
			|| Colony->Population.ResidentPop < DepartingCrew)
		{
			OutError = TEXT("Not enough residents available to board");
			return false;
		}
		Colony->Population.ResidentPop -= DepartingCrew;
		Colony->Population.EmployablePop -= DepartingCrew;
		Colony->Population.Technicians = FMath::Min(Colony->Population.Technicians, Colony->Population.EmployablePop);
	}
	Entry->State = ECosmReservationState::Committed;
	for (const TPair<FName, double>& Amount : Entry->Amounts)
	{
		const double Reserved = GetReservedAmount(*Entry, Amount.Key);
		if (Reserved > 0.0)
		{
			DebitStock(*Tile, Amount.Key, Reserved, GetTileHeldStock(BodyName, Tile->Id, Amount.Key));
		}
	}
	++StateRevision;
	return true;
}

bool UCosmColonySubsystem::ReleaseReservation(FName BodyName, const FGuid& RequestId)
{
	FCosmStockReservation* Entry = FindReservation(FindBodyState(BodyName), RequestId);
	if (!Entry || Entry->State == ECosmReservationState::Committed)
	{
		return false;
	}
	if (Entry->State == ECosmReservationState::Held)
	{
		Entry->State = ECosmReservationState::Released;
		++StateRevision;
	}
	return true;
}

bool UCosmColonySubsystem::FindCostSourceTile(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const UBuildingDefinition& Definition,
	FCosmTileState*& OutSource,
	FString& OutError)
{
	OutSource = nullptr;
	OutError.Reset();
	const UCosmHexGrid* Grid = GetGrid(Planet);
	const FName BodyName = GetBodyName(Planet);
	if (!Grid || BodyName.IsNone() || CellIndex < 0 || CellIndex >= Grid->GetCellCount())
	{
		OutError = TEXT("Invalid planet or district");
		return false;
	}

	FCosmBodyColonyState* Body = FindBodyState(BodyName);
	const FCosmTileId TargetId{ Grid->GetFrequency(), CellIndex };
	FCosmTileState* Target = Body ? Body->Tiles.Find(TargetId) : nullptr;
	const bool bClaimed = Target && !Target->ColonyId.IsNone();
	const FName ExpectedColonyId = bClaimed ? Target->ColonyId
		: Body ? FindAdjacentColony(*Body, *Grid, TargetId) : NAME_None;
	if (Definition.BuildCost.IsEmpty())
	{
		const auto* Owner = FindColonyById(Body, ExpectedColonyId);
		if (Owner && Owner->bIndustrialEconomy)
		{
			OutError = TEXT("Industrial construction requires a materials quote");
			return false;
		}
		return true;
	}
	if (ExpectedColonyId.IsNone())
	{
		if (Definition.bFoundsColony)
		{
			return true;
		}
		OutError = TEXT("District is not part of a colony");
		return false;
	}
	if (!bClaimed && !FindColony(Planet, ExpectedColonyId))
	{
		OutError = TEXT("Unknown colony");
		return false;
	}

	auto CanPay = [&](FCosmTileState* Tile)
	{
		return Tile && Tile->ColonyId == ExpectedColonyId
			&& HasAvailableStock(BodyName, Tile->Id, Definition.BuildCost, OutError);
	};
	if (CanPay(Target))
	{
		OutSource = Target;
		OutError.Reset();
		return true;
	}

	for (int32 Slot = 0; Slot < Grid->GetNeighborCount(CellIndex); ++Slot)
	{
		const FCosmTileId NeighborId{
			Grid->GetFrequency(), Grid->GetNeighbor(CellIndex, Slot) };
		if (FCosmTileState* Neighbor = Body->Tiles.Find(NeighborId); CanPay(Neighbor))
		{
			OutSource = Neighbor;
			OutError.Reset();
			return true;
		}
	}
	return false;
}

bool UCosmColonySubsystem::CanAffordBuilding(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const UBuildingDefinition& Definition,
	FString& OutError) const
{
	FCosmTileState* Source = nullptr;
	return const_cast<UCosmColonySubsystem*>(this)->FindCostSourceTile(
		Planet, CellIndex, Definition, Source, OutError);
}

bool UCosmColonySubsystem::ConsumeBuildingCost(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const UBuildingDefinition& Definition,
	FString& OutError)
{
	FCosmTileState* Source = nullptr;
	if (!FindCostSourceTile(Planet, CellIndex, Definition, Source, OutError))
	{
		return false;
	}
	if (Source)
	{
		const FName BodyName = GetBodyName(Planet);
		for (const TPair<FName, double>& Cost : Definition.BuildCost)
		{
			if (Cost.Value > 0.0)
			{
				DebitStock(*Source, Cost.Key, Cost.Value,
					GetTileHeldStock(BodyName, Source->Id, Cost.Key));
			}
		}
		++StateRevision;
	}
	return true;
}

void UCosmColonySubsystem::ProcessShipments(
	FCosmBodyColonyState& Body, double NowSec, const FCosmStorageCache& Cache)
{
	for (int32 Index = Body.Shipments.Num() - 1; Index >= 0; --Index)
	{
		FCosmShipment& Shipment = Body.Shipments[Index];
		if (Shipment.Amount <= 1.0e-9)
		{
			Body.Shipments.RemoveAt(Index);
			continue;
		}
		if (NowSec + 1.0e-9 < Shipment.ArriveUniverseSec)
		{
			continue;
		}

		FCosmTileState* Destination = Body.Tiles.Find(Shipment.To);
		if (!Destination || Destination->ColonyId.IsNone())
		{
			// The destination disappeared while the cargo was in transit. Put it
			// back at the source when possible instead of deleting mass.
			if (FCosmTileState* Source = Body.Tiles.Find(Shipment.From))
			{
				if (!Source->ColonyId.IsNone())
				{
					Source->Inventory.FindOrAdd(Shipment.ResourceId) += Shipment.Amount;
				}
			}
			Body.Shipments.RemoveAt(Index);
			continue;
		}

		const double Capacity = GetStorageFromCache(
			Cache, Shipment.To, Shipment.ResourceId);
		const double Current = Destination->Inventory.FindRef(Shipment.ResourceId);
		const double Room = FMath::Max(0.0, Capacity - Current);
		const double Delivered = FMath::Min(Room, Shipment.Amount);
		if (Delivered > 0.0)
		{
			Destination->Inventory.FindOrAdd(Shipment.ResourceId) += Delivered;
			Shipment.Amount -= Delivered;
		}
		if (Shipment.Amount <= 1.0e-9)
		{
			Body.Shipments.RemoveAt(Index);
		}
	}
}


void UCosmColonySubsystem::ProcessFreightArrivals(
	FCosmBodyColonyState& Body, const FCosmStorageCache& Cache)
{
	if (Body.FreightBatches.IsEmpty())
	{
		return;
	}

	TSet<FGuid> BlockedLanes;
	for (FCosmFreightBatch& Batch : Body.FreightBatches)
	{
		if (Batch.Amount <= 0.0 || Body.EconomyTimeSec + StockDust < Batch.ArriveEconomySec)
		{
			continue;
		}

		FCosmTileState* Destination = Body.Tiles.Find(Batch.To);
		const double Room = Destination && !Destination->ColonyId.IsNone()
			? GetStorageFromCache(Cache, Batch.To, Batch.ResourceId)
				- Destination->Inventory.FindRef(Batch.ResourceId)
			: 0.0;
		if (Room <= StockDust)
		{
			BlockedLanes.Add(Batch.LaneId);
			continue;
		}

		const double Delivered = FMath::Min(Room, Batch.Amount);
		Destination->Inventory.FindOrAdd(Batch.ResourceId) += Delivered;
		if (!Batch.bManual)
		{
			if (FCosmFreightLane* Lane = FindFreightLane(&Body, Batch.LaneId))
			{
				if (Lane->ResourceId == Batch.ResourceId)
				{
					Lane->AutomaticDeliveryUnits += Delivered;
				}
			}
		}
		Batch.Amount -= Delivered;
		if (Batch.Amount > StockDust)
		{
			BlockedLanes.Add(Batch.LaneId);
			continue;
		}

		Batch.Amount = 0.0;
		if (Batch.bManual)
		{
			if (FCosmFreightLane* Lane = FindFreightLane(&Body, Batch.LaneId))
			{
				Lane->bVerifiedManualDelivery = true;
				Lane->LastBlockReason = ECosmBlockReason::None;
				RecordDelegationVerification(Body.BodyName, ECosmDelegationDomain::Freight,
					GetFreightLaneScope(Lane->LaneId), Batch.BatchId);
				RecordDelegationVerification(Body.BodyName, ECosmDelegationDomain::Freight,
					Lane->ColonyId, Batch.BatchId);
			}
		}
	}
	Body.FreightBatches.RemoveAll([](const FCosmFreightBatch& Batch)
	{
		return Batch.Amount <= 0.0;
	});

	for (FCosmFreightLane& Lane : Body.FreightLanes)
	{
		if (BlockedLanes.Contains(Lane.LaneId))
		{
			Lane.LastBlockReason = ECosmBlockReason::DestinationFull;
		}
		else if (Lane.LastBlockReason == ECosmBlockReason::DestinationFull)
		{
			Lane.LastBlockReason = ECosmBlockReason::None;
		}
	}
}

void UCosmColonySubsystem::AllocateColonyJobs(
	const FCosmBodyColonyState& Body, const TArray<FGuid>& BuildingIds)
{
	struct FJobCandidate
	{
		FCosmBuildingRuntime* Runtime = nullptr;
		int32 Cap = 0;
		int32 Priority = 0;
		int32 Locked = 0;
		int32 SpecializationScore = 0;
		bool bLifeSupport = false;
	};

	TMap<FName, TArray<FJobCandidate>> JobsByColony;
	for (const FGuid& BuildingId : BuildingIds)
	{
		FCosmBuildingRuntime& Runtime = BuildingRuntimes.FindChecked(BuildingId);
		const UBuildingDefinition* Definition = FindBuildingDefinition(Runtime.DefinitionId);
		const FCosmBuildingPolicy* Policy = Body.BuildingPolicies.Find(BuildingId);
		const FCosmTileState* Tile = Body.Tiles.Find(Runtime.TileId);
		const FCosmColony* Colony = Tile ? FindColonyById(&Body, Tile->ColonyId) : nullptr;
		if (Colony && Colony->bIndustrialEconomy) { continue; }
		const bool bRequiresWorkforce = Colony && (Colony->bUsesWorkforce || Colony->Population.ResidentPop > 0);
		Runtime.AssignedWorkers = 0;
		Runtime.RequiredWorkers = Definition && bRequiresWorkforce ? FMath::Max(0,
			Definition->GetEffectiveRequiredJobs(GetActiveMethodId(*Definition, Policy))) : 0;
		Runtime.StaffingRatio = Runtime.RequiredWorkers == 0 ? 1.0 : 0.0;
		if (Runtime.RequiredWorkers == 0 || !Tile || Tile->ColonyId.IsNone())
		{
			continue;
		}

		FJobCandidate& Job = JobsByColony.FindOrAdd(Tile->ColonyId).AddDefaulted_GetRef();
		Job.Runtime = &Runtime;
		Job.Cap = Policy && Policy->MaxWorkersCap >= 0
			? FMath::Min(Runtime.RequiredWorkers, Policy->MaxWorkersCap) : Runtime.RequiredWorkers;
		Job.Priority = Policy ? Policy->Priority : 0;
		Job.Locked = Policy ? Policy->LockedWorkers : 0;
		Job.bLifeSupport = Definition->bLifeSupportPriority;

		const ECosmColonyDesignation Designation = Colony
			? Colony->Designation : ECosmColonyDesignation::None;
		if (Runtime.DefinitionId == TEXT("MetalMine") || Runtime.DefinitionId == TEXT("Mine"))
		{
			Job.SpecializationScore = (Designation == ECosmColonyDesignation::MiningOutpost)
				+ (Tile->Specialization == ECosmDistrictSpecialization::Extraction);
		}
		else if (Runtime.DefinitionId == TEXT("ProductionZone") || Runtime.DefinitionId == TEXT("ResearchLab")
			|| Runtime.DefinitionId == TEXT("ConcretePlant"))
		{
			Job.SpecializationScore = (Designation == ECosmColonyDesignation::IndustrialColony)
				+ (Tile->Specialization == ECosmDistrictSpecialization::Industry);
		}
	}

	for (const FCosmColony& Colony : Body.Colonies)
	{
		if (Colony.bIndustrialEconomy)
		{
			AssignIndustrialJobs(Body, Colony);
			continue;
		}
		TArray<FJobCandidate>* Jobs = JobsByColony.Find(Colony.ColonyId);
		if (!Jobs || Colony.Population.EmployablePop <= 0)
		{
			continue;
		}

		int32 FreeWorkers = Colony.Population.EmployablePop;
		auto Assign = [&FreeWorkers](const FJobCandidate& Job, int32 Target)
		{
			const int32 Added = FMath::Min(FreeWorkers, FMath::Max(0, Target - Job.Runtime->AssignedWorkers));
			Job.Runtime->AssignedWorkers += Added;
			FreeWorkers -= Added;
		};
		Jobs->Sort([](const FJobCandidate& A, const FJobCandidate& B)
		{
			return A.Priority != B.Priority ? A.Priority > B.Priority
				: A.Runtime->InstanceId < B.Runtime->InstanceId;
		});
		for (const FJobCandidate& Job : *Jobs)
		{
			if (Job.bLifeSupport)
			{
				Assign(Job, Job.Cap);
			}
		}
		for (const FJobCandidate& Job : *Jobs)
		{
			if (Job.Locked > 0)
			{
				Assign(Job, FMath::Min(Job.Cap, Job.Locked));
			}
		}

		// Life support and explicit worker locks apply in both modes. Delegation
		// fills remaining jobs from the pool using policy and specialization.
		if (Colony.bDelegateJobs && FreeWorkers > 0)
		{
			Jobs->Sort([](const FJobCandidate& A, const FJobCandidate& B)
			{
				if (A.Priority != B.Priority)
				{
					return A.Priority > B.Priority;
				}
				if (A.SpecializationScore != B.SpecializationScore)
				{
					return A.SpecializationScore > B.SpecializationScore;
				}
				return A.Runtime->InstanceId < B.Runtime->InstanceId;
			});
			for (const FJobCandidate& Job : *Jobs)
			{
				Assign(Job, Job.Cap);
			}
		}
		for (const FJobCandidate& Job : *Jobs)
		{
			Job.Runtime->StaffingRatio = static_cast<double>(Job.Runtime->AssignedWorkers)
				/ Job.Runtime->RequiredWorkers;
		}
	}
}

void UCosmColonySubsystem::RunProduction(
	FCosmBodyColonyState& Body,
	const TArray<FGuid>& BuildingIds,
	double DeltaSec,
	const FCosmStorageCache& Cache)
{
	for (const FGuid& BuildingId : BuildingIds)
	{
		FCosmBuildingRuntime& Runtime = BuildingRuntimes.FindChecked(BuildingId);
		const UBuildingDefinition* Definition = FindBuildingDefinition(Runtime.DefinitionId);
		FCosmTileState* Tile = Body.Tiles.Find(Runtime.TileId);
		Runtime.bStarved = false;
		Runtime.BlockReason = ECosmBlockReason::None;
		Runtime.LastDemandPerSec.Reset();
		Runtime.LastOutputPerSec.Reset();
		Runtime.LastConsumedPerSec.Reset();
		if (!Definition || !Tile || Tile->ColonyId.IsNone())
		{
			continue;
		}
		const auto* Colony = FindColonyById(&Body, Tile->ColonyId);
		const bool bIndustrial = Colony && Colony->bIndustrialEconomy;
		const auto Policy = Body.BuildingPolicies.FindRef(BuildingId);
		if (bIndustrial && Policy.MaxWorkersCap == 0)
		{
			Runtime.BlockReason = ECosmBlockReason::InsufficientWorkers;
			continue;
		}
		if (bIndustrial && Colony->bLifeSupportShortage && !Definition->bLifeSupportPriority
			&& Runtime.DefinitionId != TEXT("Solar"))
		{
			Runtime.BlockReason = ECosmBlockReason::LifeSupport;
			continue;
		}
		if (Runtime.RequiredTechnicians > 0 && !Runtime.AssignedTechnicians)
		{
			Runtime.bStarved = true;
			Runtime.BlockReason = ECosmBlockReason::InsufficientTechnicians;
			continue;
		}
		if (Runtime.RequiredWorkers > 0 && Runtime.StaffingRatio <= StockDust)
		{
			Runtime.bStarved = true;
			Runtime.BlockReason = ECosmBlockReason::InsufficientWorkers;
			continue;
		}

		const FName MethodId = GetActiveMethodId(*Definition, Body.BuildingPolicies.Find(BuildingId));
		const TMap<FName, double>& Production = Definition->GetEffectiveProduction(MethodId);
		const TMap<FName, double>& Consumption = Definition->GetEffectiveConsumption(MethodId);
		TArray<TPair<FName, double>, TInlineAllocator<4>> Outputs;
		const bool bHasOutputs = !Production.IsEmpty();
		bool bHasFeasibleOutput = false;
		bool bDepositDepleted = false;
		double MaxEffectiveRatio = bHasOutputs ? 0.0 : 1.0;
		const double StaffedSec = Runtime.StaffingRatio * DeltaSec * Policy.Scale;
		for (const TPair<FName, double>& Produce : Production)
		{
			double Desired = Produce.Value * StaffedSec;
			if (bIndustrial && Tile->bBreathable && Produce.Key == TEXT("Air")
				&& (Runtime.DefinitionId == TEXT("Habitat") || Runtime.DefinitionId == TEXT("CommandCenter")))
			{
				continue;
			}
			if (bIndustrial && Produce.Key == TEXT("RareMinerals"))
			{
				Desired *= FMath::Max(0.05, Tile->DepositGrade.FindRef(Produce.Key));
			}
			if (bIndustrial && !Tile->DepositRemaining.Contains(Produce.Key)
				&& (Produce.Key == TEXT("Metal") || Produce.Key == TEXT("RareMinerals")
					|| Produce.Key == TEXT("Concrete") || (Produce.Key == TEXT("Water") && !Tile->bBreathable)))
			{
				bDepositDepleted = true;
				continue;
			}
			if (!FMath::IsFinite(Desired) || Desired <= 0.0)
			{
				continue;
			}
			const double Capacity = GetStorageFromCache(Cache, Runtime.TileId, Produce.Key);
			const double Room = FMath::Max(0.0, Capacity - Tile->Inventory.FindRef(Produce.Key));
			double Effective = FMath::Min(Desired, Room);
			if (const double* Remaining = Tile->DepositRemaining.Find(Produce.Key))
			{
				bDepositDepleted |= Room > StockDust && *Remaining <= StockDust;
				Effective = FMath::Min(Effective, FMath::Max(0.0, *Remaining));
			}
			if (Effective > 0.0)
			{
				Outputs.Emplace(Produce.Key, Effective);
				bHasFeasibleOutput |= Effective > StockDust;
				MaxEffectiveRatio = FMath::Max(MaxEffectiveRatio, Effective / Desired);
			}
		}

		if (bHasOutputs && !bHasFeasibleOutput)
		{
			Runtime.BlockReason = bDepositDepleted ? ECosmBlockReason::DepositDepleted
				: ECosmBlockReason::OutputFull;
			continue;
		}
		const double InputScale = StaffedSec * FMath::Clamp(MaxEffectiveRatio, 0.0, 1.0);
		double InputFraction = 1.0;
		for (const TPair<FName, double>& Consume : Consumption)
		{
			if (!FMath::IsFinite(Consume.Value) || Consume.Value <= 0.0)
			{
				continue;
			}
			const double Required = Consume.Value * InputScale;
			Runtime.LastDemandPerSec.Add(Consume.Key, Required / DeltaSec);
			double Available = GetTileAvailableStock(Body.BodyName, Runtime.TileId, Consume.Key);
			if (bIndustrial && !Definition->bLifeSupportPriority)
			{
				Available = FMath::Max(0., Available - Tile->ResidentDemandPerSec.FindRef(Consume.Key) * 60.);
			}
			if (Available + (bIndustrial ? StockDust : StockTolerance) < Required)
			{
				Runtime.bStarved = true;
				InputFraction = FMath::Min(InputFraction, Available / Required);
				if (Consume.Key == TEXT("Power"))
				{
					Runtime.BlockReason = ECosmBlockReason::InsufficientPower;
				}
				else if (Runtime.BlockReason == ECosmBlockReason::None)
				{
					Runtime.BlockReason = ECosmBlockReason::InsufficientInputs;
				}
			}
		}
		if (Runtime.bStarved && (!bIndustrial || InputFraction <= StockDust))
		{
			continue;
		}

		if (Tile->LunarOre > 0.)
		{
			const auto* Precision = Outputs.FindByPredicate([](const auto& Item) { return Item.Key == TEXT("PrecisionParts"); });
			Tile->ProcessReturnedOre(Runtime.LastDemandPerSec.FindRef(TEXT("RareMinerals")) * InputFraction * DeltaSec,
				Precision ? Precision->Value * InputFraction : 0.);
		}
		for (const TPair<FName, double>& Consume : Runtime.LastDemandPerSec)
		{
			const double Rate = Consume.Value * InputFraction;
			Tile->ConsumedUnits.FindOrAdd(Consume.Key) += Rate * DeltaSec;
			Runtime.LastConsumedPerSec.Add(Consume.Key, Rate);
			DebitStock(*Tile, Consume.Key, Rate * DeltaSec,
				GetTileHeldStock(Body.BodyName, Runtime.TileId, Consume.Key));
		}

		for (const TPair<FName, double>& Output : Outputs)
		{
			double& Stock = Tile->Inventory.FindOrAdd(Output.Key);
			const double Previous = Stock;
			Stock += Output.Value * InputFraction;
			Tile->ProducedUnits.FindOrAdd(Output.Key) += Stock - Previous;
			Runtime.LastOutputPerSec.Add(Output.Key, (Stock - Previous) / DeltaSec);
			if (double* Remaining = Tile->DepositRemaining.Find(Output.Key))
			{
				*Remaining = FMath::Max(0.0, *Remaining - (Stock - Previous));
			}
		}
	}
}

void UCosmColonySubsystem::BuildLogisticsEdges(
	const FCosmBodyColonyState& Body,
	const UCosmHexGrid& Grid,
	TArray<FCosmLogisticsEdge>& OutEdges) const
{
	OutEdges.Reset();
	const ACosmPlanetActor* Planet = FindPlanetByName(Body.BodyName);
	const UCosmTileRuleset* Ruleset = Planet
		? const_cast<UCosmColonySubsystem*>(this)->GetRulesetForPlanet(Planet) : nullptr;
	const double AdjacentCapacity = Ruleset ? Ruleset->AdjacentTransferPerSec : 10.0;

	for (const TPair<FCosmTileId, FCosmTileState>& Pair : Body.Tiles)
	{
		if (Pair.Value.ColonyId.IsNone() || Pair.Key.Frequency != Grid.GetFrequency())
		{
			continue;
		}
		for (int32 Slot = 0; Slot < Grid.GetNeighborCount(Pair.Key.CellIndex); ++Slot)
		{
			const int32 NeighborCell = Grid.GetNeighbor(Pair.Key.CellIndex, Slot);
			if (NeighborCell <= Pair.Key.CellIndex)
			{
				continue;
			}
			const FCosmTileId Neighbor{ Grid.GetFrequency(), NeighborCell };
			const FCosmTileState* Other = Body.Tiles.Find(Neighbor);
			if (!Other || Other->ColonyId.IsNone())
			{
				continue;
			}
			FCosmLogisticsEdge& Edge = OutEdges.AddDefaulted_GetRef();
			Edge.From = Pair.Key;
			Edge.To = Neighbor;
			Edge.CapacityPerSec = AdjacentCapacity;
			Edge.LatencySec = 0.0;
		}
	}

	for (const FCosmRoute& Route : Body.Routes)
	{
		if (!Route.bEnabled || Route.Path.Num() < 2
			|| Route.CapacityPerSec <= 0.0)
		{
			continue;
		}
		const FCosmTileState* From = Body.Tiles.Find(Route.Path[0]);
		const FCosmTileState* To = Body.Tiles.Find(Route.Path.Last());
		if (!From || !To || From->ColonyId.IsNone() || To->ColonyId.IsNone()
			|| Route.Path[0] == Route.Path.Last())
		{
			continue;
		}
		FCosmLogisticsEdge& Edge = OutEdges.AddDefaulted_GetRef();
		Edge.From = Route.Path[0];
		Edge.To = Route.Path.Last();
		Edge.CapacityPerSec = Route.CapacityPerSec;
		Edge.LatencySec = FMath::Max(0.0, Route.LatencySec);
		Edge.RouteId = Route.PersistentId;
	}

	OutEdges.Sort([](const FCosmLogisticsEdge& A, const FCosmLogisticsEdge& B)
	{
		if (A.From.CellIndex != B.From.CellIndex)
		{
			return A.From.CellIndex < B.From.CellIndex;
		}
		if (A.To.CellIndex != B.To.CellIndex)
		{
			return A.To.CellIndex < B.To.CellIndex;
		}
		return A.RouteId < B.RouteId;
	});
}

void UCosmColonySubsystem::TransferEdge(
	FCosmBodyColonyState& Body,
	const FCosmLogisticsEdge& Edge,
	double MaxUnits,
	double NowSec,
	double ReserveFraction,
	const FCosmStorageCache& Cache)
{
	if (MaxUnits <= 0.0 || Edge.From == Edge.To)
	{
		return;
	}
	FCosmTileState* A = Body.Tiles.Find(Edge.From);
	FCosmTileState* B = Body.Tiles.Find(Edge.To);
	if (!A || !B || A->ColonyId.IsNone() || B->ColonyId.IsNone())
	{
		return;
	}

	const auto* Colony = FindColonyById(&Body, A->ColonyId);
	if (Colony && Colony->bIndustrialEconomy)
	{
		// Adjacency is internal distribution only. Independent settlements need a lane.
		if (A->ColonyId != B->ColonyId) { return; }
		TArray<FCosmCommodity> Goods = Commodities();
		Goods.Sort([](const auto& X, const auto& Y)
		{
			return X.Priority != Y.Priority ? X.Priority > Y.Priority : X.Id.LexicalLess(Y.Id);
		});
		double Kg = MaxUnits * ResourceMassKg(TEXT("Metal"));
		for (const auto& Good : Goods)
		{
			if (!Good.CanTransport() || Kg <= StockDust
				|| Colony->Industry.Trade.FindRef(Good.Id) == ECosmTradePolicy::Forbidden) { continue; }
			for (int32 Direction = 0; Direction < 2; ++Direction)
			{
				const auto* Source = Direction ? B : A;
				const auto* Destination = Direction ? A : B;
				const double Inbound = IncomingUnits(Body, Destination->Id, Good.Id);
				const double Gap = DistrictTarget(Body, *Destination, Good.Id)
					- GetTileAvailableStock(Body.BodyName, Destination->Id, Good.Id) - Inbound;
				const double Free = GetStorageFromCache(Cache, Destination->Id, Good.Id)
					- Destination->Inventory.FindRef(Good.Id) - Inbound;
				// A food or water deficit stops external exports but must not
				// prevent suppliers inside this colony from feeding the residential district.
				const double Surplus = GetTileAvailableStock(Body.BodyName, Source->Id, Good.Id)
					- DistrictTarget(Body, *Source, Good.Id);
				const double Units = FMath::Min(FMath::Min3(Gap, Free, Kg / Good.MassKg), Surplus);
				if (Units <= StockDust) { continue; }
				auto& Dispatch = Body.Shipments.AddDefaulted_GetRef();
				Dispatch.ShipmentId = FGuid::NewDeterministicGuid(FString::Printf(TEXT("%s/%d/%d/%s"),
					*Edge.RouteId.ToString(), Source->Id.CellIndex, Destination->Id.CellIndex, *Good.Id.ToString()),
					GetEconomyTimeSeed(NowSec));
				Dispatch.RouteId = Edge.RouteId;
				Dispatch.From = Source->Id;
				Dispatch.To = Destination->Id;
				Dispatch.ResourceId = Good.Id;
				Dispatch.Amount = Units;
				Dispatch.DepartUniverseSec = NowSec;
				Dispatch.ArriveUniverseSec = NowSec + FMath::Max(1., Edge.LatencySec);
				Body.Tiles.FindChecked(Source->Id).Inventory.FindChecked(Good.Id) -= Units;
				Kg -= Units * Good.MassKg;
				break;
			}
		}
		return;
	}
	TSet<FName> ResourceSet;
	TArray<FName> SourceKeys;
	A->Inventory.GetKeys(SourceKeys);
	for (FName Key : SourceKeys)
	{
		ResourceSet.Add(Key);
	}
	for (const TPair<FName, double>& Resource : B->Inventory)
	{
		ResourceSet.Add(Resource.Key);
	}
	TArray<FName> Resources = ResourceSet.Array();
	Resources.Sort([](const FName& X, const FName& Y)
	{
		return X.ToString() < Y.ToString();
	});

	double Budget = MaxUnits;
	for (FName ResourceId : Resources)
	{
		if (Budget <= 0.0)
		{
			break;
		}
		const double AAvail = GetTileAvailableStock(Body.BodyName, A->Id, ResourceId);
		const double BAvail = GetTileAvailableStock(Body.BodyName, B->Id, ResourceId);
		if (FMath::Abs(AAvail - BAvail) <= StockTolerance)
		{
			continue;
		}

		FCosmTileState* Source = AAvail > BAvail ? A : B;
		FCosmTileState* Destination = AAvail > BAvail ? B : A;
		const double SourceStock = Source->Inventory.FindRef(ResourceId);
		const double DestinationStock = Destination->Inventory.FindRef(ResourceId);
		const double DestinationCap =
			GetStorageFromCache(Cache, Destination->Id, ResourceId);
		const double Reserve = FMath::Max(SourceStock * ReserveFraction,
			Source->LocalReserveFloors.FindRef(ResourceId));
		const double Movable = FMath::Min(FMath::Max(AAvail, BAvail),
			FMath::Max(0.0, SourceStock - Reserve));
		const double Room = FMath::Max(0.0, DestinationCap - DestinationStock);
		const double Amount = FMath::Min3(Budget, Movable, Room);
		if (Amount <= 1.0e-9)
		{
			continue;
		}

		DebitStock(*Source, ResourceId, Amount,
			GetTileHeldStock(Body.BodyName, Source->Id, ResourceId));
		Budget -= Amount;

		if (Edge.LatencySec > 0.01)
		{
			FCosmShipment& Shipment = Body.Shipments.AddDefaulted_GetRef();
			// A route dispatches at most one shipment per resource per quantum.
			Shipment.ShipmentId = FGuid::NewDeterministicGuid(FString::Printf(
				TEXT("%s/%s"), *Edge.RouteId.ToString(EGuidFormats::Digits),
				*ResourceId.ToString()), GetEconomyTimeSeed(NowSec));
			Shipment.RouteId = Edge.RouteId;
			Shipment.From = Source->Id;
			Shipment.To = Destination->Id;
			Shipment.ResourceId = ResourceId;
			Shipment.Amount = Amount;
			Shipment.DepartUniverseSec = NowSec;
			Shipment.ArriveUniverseSec = NowSec + Edge.LatencySec;
		}
		else
		{
			Destination->Inventory.FindOrAdd(ResourceId) =
				FMath::Min(DestinationCap, DestinationStock + Amount);
		}
	}
}

int32 UCosmColonySubsystem::SimulateBodyEconomy(
	FCosmBodyColonyState& Body, FName BodyName, double DeltaSec, int32 MaxSteps, double BarrierSec)
{
	const bool bIndustrial = Body.SettledUniverseTimeSec >= 0.;
	TArray<FGuid> BuildingIds;
	bool bHasOngoingWork = bIndustrial || !Body.Routes.IsEmpty() || !Body.FreightLanes.IsEmpty()
		|| Body.Colonies.ContainsByPredicate(
			[](const FCosmColony& Colony) { return Colony.bDelegateConstruction; });
	for (const TPair<FGuid, FCosmBuildingRuntime>& Pair : BuildingRuntimes)
	{
		if (Pair.Value.BodyName == BodyName)
		{
			bHasOngoingWork = true;
			if (Pair.Value.State == EConstructionState::Active)
			{
				BuildingIds.Add(Pair.Key);
			}
		}
	}
	if (!bHasOngoingWork && Body.Shipments.IsEmpty() && Body.FreightBatches.IsEmpty())
	{
		return 0;
	}

	Body.EconomyRemainderSec += DeltaSec;
	if (!bIndustrial && Body.EconomyRemainderSec < FixedEconomyStepSec - 1.0e-9)
	{
		if (DeltaSec > 0.0)
		{
			++StateRevision;
		}
		return 0;
	}

	BuildingIds.Sort();
	FCosmStorageCache Cache;
	BuildStorageCache(Body, BodyName, Cache);

	TArray<FCosmLogisticsEdge> Edges;
	TArray<FCosmFreightLane*> FreightLanes;
	for (FCosmFreightLane& Lane : Body.FreightLanes)
	{
		if (Lane.bAutoEnabled && Lane.bVerifiedManualDelivery)
		{
			FreightLanes.Add(&Lane);
		}
	}
	FreightLanes.Sort([](const FCosmFreightLane& A, const FCosmFreightLane& B)
	{
		return A.LaneId < B.LaneId;
	});

	double ReserveFraction = 0.10;
	const ACosmPlanetActor* Planet = FindPlanetByName(BodyName);
	if (Planet)
	{
		if (const UCosmTileRuleset* Ruleset = GetRulesetForPlanet(Planet))
		{
			ReserveFraction = FMath::Clamp(Ruleset->TransportReserveFraction, 0.0, 0.9);
		}
		if (const UCosmHexGrid* Grid = GetGrid(Planet))
		{
			BuildLogisticsEdges(Body, *Grid, Edges);
		}
		for (TPair<FCosmTileId, FCosmTileState>& Pair : Body.Tiles)
		{
			if (!Pair.Value.ColonyId.IsNone() && !Pair.Value.bDepositsInitialized)
			{
				InitializeTileDeposits(Planet, Pair.Key.CellIndex, Pair.Value);
			}
		}
	}

	auto SortSupply = [this, &BuildingIds]()
	{
		// Stable supply order is independent of random placement GUIDs.
		BuildingIds.StableSort([this](const FGuid& A, const FGuid& B)
		{
			auto Order = [this](const FGuid& Id)
			{
				const auto* Def = FindBuildingDefinition(BuildingRuntimes.FindChecked(Id).DefinitionId);
				if (!Def) { return 5; }
				if (Def->BuildingId == TEXT("Solar")) { return -2; }
				if (Def->BuildingId == TEXT("AirRecycler")) { return -1; }
				if (Def->ProductionPerSec.Contains(TEXT("Power"))) { return 0; }
				if (Def->bLifeSupportPriority) { return 1; }
				if (Def->ProductionPerSec.Contains(TEXT("Metal")) || Def->ProductionPerSec.Contains(TEXT("RareMinerals"))) { return 2; }
				return Def->ProductionPerSec.Contains(TEXT("Parts")) ? 3 : 4;
			};
			const int32 First = Order(A), Second = Order(B);
			return First != Second ? First < Second : A < B;
		});
	};
	if (bIndustrial) { SortSupply(); }
	int32 Used = 0;
	while (Used < MaxSteps)
	{
		double StepSec = FixedEconomyStepSec;
		if (bIndustrial)
		{
			StepSec = FMath::Min(StepSec - FMath::Fmod(Body.EconomyTimeSec, 1.), BarrierSec - Body.SettledUniverseTimeSec);
			if (StepSec <= StockDust)
			{
				if (BarrierSec <= Body.SettledUniverseTimeSec + StockDust) { break; }
				Body.EconomyTimeSec = FMath::CeilToDouble(Body.EconomyTimeSec);
				continue;
			}
		}
		if (Body.EconomyRemainderSec + StockDust < StepSec) { break; }
		++Used;
		if (!bIndustrial)
		{
			Body.EconomyTimeSec += StepSec;
			ProcessShipments(Body, Body.EconomyTimeSec, Cache);
			ProcessFreightArrivals(Body, Cache);
			GatherProject(Body);
		}
		else
		{
			ConsumeResidentSupplies(Body, StepSec);
		}
		AllocateColonyJobs(Body, BuildingIds);
		RunProduction(Body, BuildingIds, StepSec, Cache);
		GatherProject(Body);
		if (bIndustrial)
		{
			const double Start = Body.EconomyTimeSec;
			const double Pulse = Edges.IsEmpty() && FreightLanes.IsEmpty() ? 60. : 10.;
			const double UntilPulse = Pulse - FMath::Fmod(Start, Pulse);
			if (StepSec == 1. && Body.EconomyRemainderSec >= 2.)
			{
				const double Limit = FMath::Min3(UntilPulse, Body.EconomyRemainderSec, BarrierSec - Body.SettledUniverseTimeSec);
				StepSec += IntegrateStableRates(Body, Cache, Limit - StepSec);
			}
			Body.EconomyTimeSec += StepSec;
			Body.SettledUniverseTimeSec += StepSec;
			const int32 BeforeBuild = BuildingIds.Num();
			UpdateIndustrialConstruction(Body, StepSec, BuildingIds, Cache);
			if (BuildingIds.Num() != BeforeBuild) { SortSupply(); }
			ProcessShipments(Body, Body.EconomyTimeSec, Cache);
			ProcessFreightArrivals(Body, Cache);
			GatherProject(Body);
			if (FMath::Fmod(Body.EconomyTimeSec, 60.) < StockDust)
			{
				AdvanceDemographics(Body, 60.);
			}
		}
		Body.EconomyRemainderSec = FMath::Max(0., Body.EconomyRemainderSec - StepSec);
		if (Body.EconomyRemainderSec < StockDust) { Body.EconomyRemainderSec = 0.; }
		++StateRevision;
		if (bIndustrial && FMath::Fmod(Body.EconomyTimeSec, 10.) > StockDust) { continue; }
		for (const FCosmLogisticsEdge& Edge : Edges)
		{
			TransferEdge(Body, Edge, Edge.CapacityPerSec * (bIndustrial ? 10. : FixedEconomyStepSec),
				Body.EconomyTimeSec, ReserveFraction, Cache);
		}
		for (FCosmFreightLane* Lane : FreightLanes)
		{
			const FCosmColony* Colony = FindColonyById(&Body, Lane->ColonyId);
			if (Colony && Colony->bDelegateFreight)
			{
				FGuid BatchId;
				ECosmBlockReason Reason;
				FString Error;
				DispatchFreightBatch(Body, *Lane, false, BatchId, Reason, Error);
			}
		}

		bool bBuilt = false;
		for (FCosmColony& Colony : Body.Colonies)
		{
			if (!Planet || !Colony.bDelegateConstruction
				|| Body.EconomyTimeSec - Colony.LastDelegatedBuildEconomySec + StockDust
					< DelegatedBuildCooldownSec
				|| !IsDelegationVerified(BodyName, ECosmDelegationDomain::Construction, Colony.ColonyId))
			{
				continue;
			}

			FCosmTileId TileId;
			FName DefinitionId;
			ECosmBlockReason Reason;
			if (EvaluateNextDelegatedBuild(Planet, Colony.ColonyId, TileId, DefinitionId, Reason))
			{
				if (Colony.bIndustrialEconomy)
				{
					for (const auto& Id : Body.Tiles.FindChecked(TileId).Buildings)
					{
						const auto* Candidate = BuildingRuntimes.Find(Id);
						if (Candidate && Candidate->DefinitionId == DefinitionId)
						{
							FString Detail;
							if (ExpandBuilding(BodyName, Id, Detail)) { Colony.LastDelegatedBuildEconomySec = Body.EconomyTimeSec; }
							break;
						}
					}
					continue;
				}
				const UBuildingDefinition* Definition = FindOrCreateDelegatedBuildingDefinition(DefinitionId);
				const FGuid BuildingId = FGuid::NewDeterministicGuid(FString::Printf(
					TEXT("%s/%s/DelegatedBuild"), *BodyName.ToString(), *Colony.ColonyId.ToString()),
					GetEconomyTimeSeed(Body.EconomyTimeSec));
				FName PlacedColonyId;
				FString Error;
				if (SubmitBuildingPlacement(Planet, TileId.CellIndex, BuildingId, *Definition,
					PlacedColonyId, Error))
				{
					Body.Tiles.FindChecked(TileId).DelegatedBuildingDefinitions.Add(BuildingId, DefinitionId);
					RegisterBuildingRecord(BodyName, TileId, BuildingId, *Definition);
					Colony.LastDelegatedBuildEconomySec = Body.EconomyTimeSec;
					BuildingIds.Add(BuildingId);
					bBuilt = true;
				}
			}
		}
		if (bBuilt)
		{
			BuildingIds.Sort();
			BuildStorageCache(Body, BodyName, Cache);
		}
		++StateRevision;

		// A body that only had cargo in transit may become idle between quanta.
		if (!bHasOngoingWork && Body.Shipments.IsEmpty() && Body.FreightBatches.IsEmpty())
		{
			Body.EconomyRemainderSec = 0.0;
			break;
		}
	}
	return Used;
}

double UCosmColonySubsystem::SettledUniverseSec() const
{
	double Common = MAX_dbl;
	for (const auto& Pair : Bodies)
	{
		if (Pair.Value.SettledUniverseTimeSec >= 0.) { Common = FMath::Min(Common, Pair.Value.SettledUniverseTimeSec); }
	}
	return Common == MAX_dbl ? GetCurrentUniverseTimeSec() : Common;
}

void UCosmColonySubsystem::SimulateEconomy(double DeltaUniverseSec, int32 MaxStepsPerBody)
{
	if (!FMath::IsFinite(DeltaUniverseSec) || DeltaUniverseSec < 0.0 || MaxStepsPerBody <= 0)
	{
		return;
	}

	TArray<FName> BodyNames;
	Bodies.GetKeys(BodyNames);
	BodyNames.Sort([](const FName& A, const FName& B)
	{
		return A.ToString() < B.ToString();
	});
	TArray<FName> Industrial;
	for (FName BodyName : BodyNames)
	{
		auto& Body = Bodies.FindChecked(BodyName);
		if (Body.SettledUniverseTimeSec < 0.)
		{
			SimulateBodyEconomy(Body, BodyName, DeltaUniverseSec, MaxStepsPerBody);
		}
		else
		{
			Industrial.Add(BodyName);
			Body.EconomyRemainderSec += DeltaUniverseSec;
		}
	}
	if (Industrial.IsEmpty()) { return; }
	auto* Lines = GetWorld() ? GetWorld()->GetSubsystem<UCosmInterbodySubsystem>() : nullptr;
	if (Lines && Lines->NextEventSec(SettledUniverseSec()) <= SettledUniverseSec())
	{
		Lines->ProcessEvents(SettledUniverseSec());
	}
	int32 Remaining = MaxStepsPerBody;
	while (Remaining > 0)
	{
		const double Barrier = Lines ? Lines->NextEventSec(SettledUniverseSec()) : MAX_dbl;
		int32 Used = 0;
		for (FName Name : Industrial)
		{
			auto& Body = Bodies.FindChecked(Name);
			Used = FMath::Max(Used, SimulateBodyEconomy(Body, Name, 0., Remaining, Barrier));
		}
		Remaining -= Used;
		if (!Lines || Used == 0 || SettledUniverseSec() < Barrier) { break; }
		Lines->ProcessEvents(Barrier);
		for (FName Name : Industrial) { GatherProject(Bodies.FindChecked(Name)); }
	}
}

bool UCosmColonySubsystem::CreateFreightLane(
	const ACosmPlanetActor* Planet, const FCosmTileId& From, const FCosmTileId& To,
	FName ResourceId, double BatchSize, double LatencySec, double CooldownSec,
	double SourceReserveFloor, FGuid& OutLaneId, FString& OutError)
{
	OutLaneId.Invalidate();
	OutError.Reset();
	const UCosmHexGrid* Grid = GetGrid(Planet);
	FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet));
	const FCosmTileState* Source = Body ? Body->Tiles.Find(From) : nullptr;
	const FCosmTileState* Destination = Body ? Body->Tiles.Find(To) : nullptr;
	if (!Grid || From == To || From.Frequency != Grid->GetFrequency()
		|| To.Frequency != Grid->GetFrequency() || !From.IsValid() || !To.IsValid()
		|| From.CellIndex >= Grid->GetCellCount() || To.CellIndex >= Grid->GetCellCount()
		|| !Source || !Destination || Source->ColonyId.IsNone() || Destination->ColonyId.IsNone())
	{
		OutError = TEXT("Freight requires two distinct claimed districts on this body");
		return false;
	}
	if (ResourceId.IsNone() || !FMath::IsFinite(BatchSize) || BatchSize <= 0.0
		|| !FMath::IsFinite(LatencySec) || LatencySec < 0.0
		|| !FMath::IsFinite(CooldownSec) || CooldownSec < 0.0
		|| !FMath::IsFinite(SourceReserveFloor) || SourceReserveFloor < 0.0)
	{
		OutError = TEXT("Invalid freight resource, batch size, timing or reserve");
		return false;
	}

	const auto* Colony = FindColonyById(Body, Source->ColonyId);
	if (Colony && Colony->bIndustrialEconomy)
	{
		if (ResourceMassKg(ResourceId) <= 0.)
		{
			OutError = TEXT("Only physical cargo can be shipped");
			return false;
		}
		for (const auto& Existing : Body->FreightLanes)
		{
			if (Existing.From == From && Existing.To == To && Existing.ResourceId == ResourceId)
			{
				OutLaneId = Existing.LaneId;
				return true;
			}
		}
	}
	FCosmFreightLane& Lane = Body->FreightLanes.AddDefaulted_GetRef();
	Lane.LaneId = FGuid::NewGuid();
	Lane.ColonyId = Source->ColonyId;
	Lane.From = From;
	Lane.To = To;
	Lane.ResourceId = ResourceId;
	Lane.BatchSize = BatchSize;
	Lane.LatencySec = LatencySec;
	Lane.CooldownSec = CooldownSec;
	Lane.SourceReserveFloor = SourceReserveFloor;
	OutLaneId = Lane.LaneId;
	++StateRevision;
	return true;
}

bool UCosmColonySubsystem::SetFreightLaneAuto(
	FName BodyName, const FGuid& LaneId, bool bAutoEnabled, FString& OutError)
{
	OutError.Reset();
	FCosmBodyColonyState* Body = FindBodyState(BodyName);
	FCosmFreightLane* Lane = FindFreightLane(Body, LaneId);
	if (!Lane)
	{
		OutError = TEXT("Unknown freight lane");
		return false;
	}

	FCosmColony* Colony = FindColonyById(Body, Lane->ColonyId);
	if (bAutoEnabled && (!Colony || !Lane->bVerifiedManualDelivery
		|| !IsDelegationVerified(BodyName, ECosmDelegationDomain::Freight, GetFreightLaneScope(LaneId))
		|| !IsDelegationVerified(BodyName, ECosmDelegationDomain::Freight, Lane->ColonyId)))
	{
		OutError = TEXT("Deliver a manual batch before enabling automatic freight");
		return false;
	}

	const bool bEnableDelegation = bAutoEnabled && !Colony->bDelegateFreight;
	if (Lane->bAutoEnabled != bAutoEnabled || bEnableDelegation)
	{
		Lane->bAutoEnabled = bAutoEnabled;
		if (bEnableDelegation)
		{
			Colony->bDelegateFreight = true;
		}
		++StateRevision;
	}
	return true;
}

bool UCosmColonySubsystem::DispatchFreightBatch(
	FName BodyName, const FGuid& LaneId, bool bManual, FGuid& OutBatchId,
	ECosmBlockReason& OutBlockReason, FString& OutError)
{
	FCosmBodyColonyState* Body = FindBodyState(BodyName);
	if (FCosmFreightLane* Lane = FindFreightLane(Body, LaneId))
	{
		return DispatchFreightBatch(*Body, *Lane, bManual, OutBatchId, OutBlockReason, OutError);
	}
	OutBatchId.Invalidate();
	OutBlockReason = ECosmBlockReason::None;
	OutError = TEXT("Unknown freight lane");
	return false;
}

bool UCosmColonySubsystem::DispatchFreightBatch(
	FCosmBodyColonyState& Body, FCosmFreightLane& Lane, bool bManual, FGuid& OutBatchId,
	ECosmBlockReason& OutBlockReason, FString& OutError)
{
	OutBatchId.Invalidate();
	OutBlockReason = ECosmBlockReason::None;
	OutError.Reset();

	auto SetDispatchStatus = [&](ECosmBlockReason Reason)
	{
		OutBlockReason = Reason;
		// An arrived batch waiting for space takes precedence until it unloads.
		if (Lane.LastBlockReason != ECosmBlockReason::DestinationFull
			&& Lane.LastBlockReason != Reason)
		{
			Lane.LastBlockReason = Reason;
			++StateRevision;
		}
	};

	const double NowSec = Body.EconomyTimeSec;
	if (!bManual)
	{
		const FCosmColony* Colony = FindColonyById(&Body, Lane.ColonyId);
		if (!Lane.bAutoEnabled || !Lane.bVerifiedManualDelivery || !Colony || !Colony->bDelegateFreight
			|| !IsDelegationVerified(Body.BodyName, ECosmDelegationDomain::Freight, Lane.ColonyId)
			|| !IsDelegationVerified(Body.BodyName, ECosmDelegationDomain::Freight,
				GetFreightLaneScope(Lane.LaneId)))
		{
			SetDispatchStatus(ECosmBlockReason::DelegationLocked);
			OutError = TEXT("Freight delegation is disabled or unverified");
			return false;
		}
		if (NowSec - Lane.LastDispatchEconomySec + StockDust < Lane.CooldownSec)
		{
			SetDispatchStatus(ECosmBlockReason::LaneCapacityFull);
			OutError = TEXT("Freight lane is waiting for its next departure");
			return false;
		}
	}

	FCosmTileState* Source = Body.Tiles.Find(Lane.From);
	const FCosmTileState* Destination = Body.Tiles.Find(Lane.To);
	if (!Source || Source->ColonyId != Lane.ColonyId || !Destination || Destination->ColonyId.IsNone())
	{
		OutError = TEXT("Freight lane endpoints must still be claimed");
		return false;
	}

	const auto* Owner = FindColonyById(&Body, Lane.ColonyId);
	if (Owner && Owner->bIndustrialEconomy)
	{
		return DispatchIndustrialCargo(Body, Lane, bManual, OutBatchId, OutBlockReason, OutError);
	}
	const double Movable = GetTileAvailableStock(Body.BodyName, Lane.From, Lane.ResourceId)
		- Lane.SourceReserveFloor;
	if (Movable <= 0.0 || Movable + StockTolerance < Lane.BatchSize)
	{
		SetDispatchStatus(ECosmBlockReason::InsufficientInputs);
		OutError = TEXT("Insufficient available freight above the source reserve");
		return false;
	}

	const double Amount = FMath::Min(Lane.BatchSize, Movable);
	const FString LaneKey = Lane.LaneId.ToString(EGuidFormats::Digits);
	const uint64 TimeSeed = GetEconomyTimeSeed(NowSec);
	OutBatchId = FGuid::NewDeterministicGuid(LaneKey, TimeSeed);
	// Multiple manual orders can depart the same lane in one economy second.
	for (int32 Suffix = 1; Body.FreightBatches.ContainsByPredicate(
		[&OutBatchId](const FCosmFreightBatch& Batch) { return Batch.BatchId == OutBatchId; }); ++Suffix)
	{
		OutBatchId = FGuid::NewDeterministicGuid(FString::Printf(TEXT("%s/%d"), *LaneKey, Suffix), TimeSeed);
	}

	DebitStock(*Source, Lane.ResourceId, Amount, GetTileHeldStock(Body.BodyName, Lane.From, Lane.ResourceId));
	Lane.LastDispatchEconomySec = NowSec;
	FCosmFreightBatch& Batch = Body.FreightBatches.AddDefaulted_GetRef();
	Batch.BatchId = OutBatchId;
	Batch.LaneId = Lane.LaneId;
	Batch.From = Lane.From;
	Batch.To = Lane.To;
	Batch.ResourceId = Lane.ResourceId;
	Batch.Amount = Amount;
	Batch.DepartEconomySec = NowSec;
	Batch.ArriveEconomySec = NowSec + Lane.LatencySec;
	Batch.bManual = bManual;
	SetDispatchStatus(ECosmBlockReason::None);
	++StateRevision;
	return true;
}

bool UCosmColonySubsystem::CreateRoute(
	const ACosmPlanetActor* Planet,
	const TArray<FCosmTileId>& Path,
	FGuid& OutRouteId,
	FString& OutError)
{
	OutRouteId.Invalidate();
	const UCosmHexGrid* Grid = GetGrid(Planet);
	FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet));
	if (!Grid || !Body)
	{
		OutError = TEXT("No colony state for this body");
		return false;
	}
	if (Path.Num() < 2)
	{
		OutError = TEXT("A route needs at least two districts");
		return false;
	}

	for (int32 Index = 0; Index < Path.Num(); ++Index)
	{
		if (!Path[Index].IsValid()
			|| Path[Index].Frequency != Grid->GetFrequency()
			|| Path[Index].CellIndex < 0
			|| Path[Index].CellIndex >= Grid->GetCellCount())
		{
			OutError = TEXT("Route contains an invalid district");
			return false;
		}
		if (Index > 0 && !IsAdjacent(*Grid, Path[Index - 1], Path[Index]))
		{
			OutError = TEXT("Route districts must be adjacent");
			return false;
		}
	}

	const FCosmTileState* FromTile = Body->Tiles.Find(Path[0]);
	if (!FromTile || FromTile->ColonyId.IsNone())
	{
		OutError = TEXT("Route must start in a claimed district");
		return false;
	}
	for (const FCosmRoute& Existing : Body->Routes)
	{
		if (Existing.bEnabled && Existing.Path == Path)
		{
			OutError = TEXT("Route already exists");
			return false;
		}
	}

	FCosmRoute& Route = Body->Routes.AddDefaulted_GetRef();
	Route.PersistentId = FGuid::NewGuid();
	Route.ColonyId = FromTile->ColonyId;
	Route.From = Path[0];
	Route.To = Path.Last();
	Route.Path = Path;
	Route.bEnabled = true;
	const UCosmTileRuleset* Ruleset = GetRulesetForPlanet(Planet);
	Route.CapacityPerSec = Ruleset ? Ruleset->RouteCapacityPerSec : 20.0;
	Route.LatencySec = (Ruleset ? Ruleset->RouteLatencyPerHopSec : 2.0)
		* FMath::Max(0, Path.Num() - 1);
	Body->MarkNetworkDirty();
	++StateRevision;

	OutRouteId = Route.PersistentId;
	return true;
}

bool UCosmColonySubsystem::RemoveRoute(
	const ACosmPlanetActor* Planet, const FGuid& RouteId)
{
	FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet));
	if (!Body)
	{
		return false;
	}
	const int32 Removed = Body->Routes.RemoveAll(
		[RouteId](const FCosmRoute& Route) { return Route.PersistentId == RouteId; });
	if (Removed > 0)
	{
		// Cancel cargo still travelling on the removed route instead of letting
		// it arrive from a link that no longer exists. The source gets it back.
		for (int32 Index = Body->Shipments.Num() - 1; Index >= 0; --Index)
		{
			const FCosmShipment& Shipment = Body->Shipments[Index];
			if (Shipment.RouteId != RouteId)
			{
				continue;
			}
			if (FCosmTileState* Source = Body->Tiles.Find(Shipment.From))
			{
				if (!Source->ColonyId.IsNone())
				{
					Source->Inventory.FindOrAdd(Shipment.ResourceId) += Shipment.Amount;
				}
			}
			Body->Shipments.RemoveAt(Index);
		}
		Body->MarkNetworkDirty();
		++StateRevision;
		return true;
	}
	return false;
}

bool UCosmColonySubsystem::AreConnected(
	const ACosmPlanetActor* Planet,
	const FCosmTileId& A,
	const FCosmTileId& B)
{
	const UCosmHexGrid* Grid = GetGrid(Planet);
	const FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet));
	if (!Grid || !Body)
	{
		return false;
	}

	TMap<FCosmTileId, TArray<FCosmTileId>> Graph;
	BuildConnectivityGraph(*Body, *Grid, Graph);
	if (!Graph.Contains(A) || !Graph.Contains(B))
	{
		return false;
	}
	if (A == B)
	{
		return true;
	}

	TSet<FCosmTileId> Visited;
	TArray<FCosmTileId> Stack;
	Stack.Add(A);
	Visited.Add(A);
	while (!Stack.IsEmpty())
	{
		const FCosmTileId Current = Stack.Pop();
		if (Current == B)
		{
			return true;
		}
		if (const TArray<FCosmTileId>* Neighbors = Graph.Find(Current))
		{
			for (const FCosmTileId& Neighbor : *Neighbors)
			{
				if (!Visited.Contains(Neighbor))
				{
					Visited.Add(Neighbor);
					Stack.Add(Neighbor);
				}
			}
		}
	}
	return false;
}

int32 UCosmColonySubsystem::GetHopCount(
	const ACosmPlanetActor* Planet,
	const FCosmTileId& A,
	const FCosmTileId& B)
{
	const UCosmHexGrid* Grid = GetGrid(Planet);
	const FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet));
	if (!Grid || !Body)
	{
		return -1;
	}
	TMap<FCosmTileId, TArray<FCosmTileId>> Graph;
	BuildConnectivityGraph(*Body, *Grid, Graph);
	if (!Graph.Contains(A) || !Graph.Contains(B))
	{
		return -1;
	}
	if (A == B)
	{
		return 0;
	}

	TMap<FCosmTileId, int32> Distance;
	TArray<FCosmTileId> Queue;
	Queue.Add(A);
	Distance.Add(A, 0);
	for (int32 Head = 0; Head < Queue.Num(); ++Head)
	{
		const FCosmTileId Current = Queue[Head];
		const int32 CurrentDistance = Distance.FindChecked(Current);
		if (const TArray<FCosmTileId>* Neighbors = Graph.Find(Current))
		{
			for (const FCosmTileId& Neighbor : *Neighbors)
			{
				if (!Distance.Contains(Neighbor))
				{
					Distance.Add(Neighbor, CurrentDistance + 1);
					if (Neighbor == B)
					{
						return CurrentDistance + 1;
					}
					Queue.Add(Neighbor);
				}
			}
		}
	}
	return -1;
}

TArray<FCosmTileId> UCosmColonySubsystem::GetNetworkTiles(
	const ACosmPlanetActor* Planet, const FCosmTileId& Start)
{
	TArray<FCosmTileId> Result;
	const UCosmHexGrid* Grid = GetGrid(Planet);
	const FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet));
	if (!Grid || !Body)
	{
		return Result;
	}
	TMap<FCosmTileId, TArray<FCosmTileId>> Graph;
	BuildConnectivityGraph(*Body, *Grid, Graph);
	if (!Graph.Contains(Start))
	{
		return Result;
	}

	TSet<FCosmTileId> Visited;
	Visited.Add(Start);
	Result.Add(Start);
	for (int32 Index = 0; Index < Result.Num(); ++Index)
	{
		if (const TArray<FCosmTileId>* Neighbors = Graph.Find(Result[Index]))
		{
			for (const FCosmTileId& Neighbor : *Neighbors)
			{
				if (!Visited.Contains(Neighbor))
				{
					Visited.Add(Neighbor);
					Result.Add(Neighbor);
				}
			}
		}
	}
	return Result;
}

bool UCosmColonySubsystem::SurveyNextAdjacentTile(
	FCosmBodyColonyState& Body,
	const UCosmHexGrid& Grid,
	const FCosmColony& Colony)
{
	TSet<int32> CandidateCells;
	for (const FCosmTileId& ColonyTile : Colony.Tiles)
	{
		if (!ColonyTile.IsValid() || ColonyTile.Frequency != Grid.GetFrequency())
		{
			continue;
		}
		for (int32 Slot = 0; Slot < Grid.GetNeighborCount(ColonyTile.CellIndex); ++Slot)
		{
			const int32 Neighbor = Grid.GetNeighbor(ColonyTile.CellIndex, Slot);
			if (Neighbor != INDEX_NONE)
			{
				CandidateCells.Add(Neighbor);
			}
		}
	}

	TArray<int32> Candidates = CandidateCells.Array();
	Candidates.Sort();
	for (int32 CellIndex : Candidates)
	{
		const FCosmTileId TileId{ Grid.GetFrequency(), CellIndex };
		const FCosmTileState* Existing = Body.Tiles.Find(TileId);
		if (Existing && (!Existing->ColonyId.IsNone() || Existing->bSurveyed))
		{
			continue;
		}

		FCosmTileState& Tile = Body.Tiles.FindOrAdd(TileId);
		Tile.Id = TileId;
		Tile.bSurveyed = true;
		return true;
	}
	return false;
}

void UCosmColonySubsystem::AdvanceBackgroundSimulation(double DeltaUniverseSec)
{
	if (DeltaUniverseSec <= 0.0)
	{
		return;
	}

	TArray<FName> BodyNames;
	Bodies.GetKeys(BodyNames);
	BodyNames.Sort([](const FName& A, const FName& B)
	{
		return A.ToString() < B.ToString();
	});

	for (FName BodyName : BodyNames)
	{
		FCosmBodyColonyState* Body = Bodies.Find(BodyName);
		if (!Body)
		{
			continue;
		}
		Body->SimulatedUniverseSec += DeltaUniverseSec;
		++StateRevision;

		if (Body->Colonies.IsEmpty())
		{
			continue;
		}
		ACosmPlanetActor* Planet = FindPlanetByName(BodyName);
		if (!Planet)
		{
			// Without a loaded planet there is no district grid to reveal; the
			// colony state (including elapsed simulated time) is still kept.
			continue;
		}

		UCosmHexGrid* Grid = GetGrid(Planet);
		UCosmTileRuleset* Ruleset = GetRulesetForPlanet(Planet);
		if (!Grid || !Ruleset || !Ruleset->bAutoSurveyAdjacent
			|| Ruleset->SurveyIntervalSec <= 0.0)
		{
			continue;
		}

		for (FCosmColony& Colony : Body->Colonies)
		{
			Colony.SurveyProgressSec += DeltaUniverseSec;
			int32 Surveys = 0;
			while (Colony.SurveyProgressSec >= Ruleset->SurveyIntervalSec && Surveys < 8)
			{
				if (!SurveyNextAdjacentTile(*Body, *Grid, Colony))
				{
					Colony.SurveyProgressSec = FMath::Min(
						Colony.SurveyProgressSec, Ruleset->SurveyIntervalSec);
					break;
				}
				Colony.SurveyProgressSec -= Ruleset->SurveyIntervalSec;
				++Surveys;
			}
			if (Surveys >= 8)
			{
				Colony.SurveyProgressSec = FMath::Min(
					Colony.SurveyProgressSec, Ruleset->SurveyIntervalSec);
			}
		}
	}
}

FCosmColonySummary UCosmColonySubsystem::GetBodySummary(FName BodyName) const
{
	FCosmColonySummary Summary;
	Summary.BodyName = BodyName;
	const FCosmBodyColonyState* Body = FindBodyState(BodyName);
	if (!Body)
	{
		return Summary;
	}

	for (const TPair<FCosmTileId, FCosmTileState>& Pair : Body->Tiles)
	{
		if (!Pair.Value.ColonyId.IsNone())
		{
			++Summary.DistrictCount;
			Summary.BuildingCount += Pair.Value.Buildings.Num();
			for (const TPair<FName, double>& Resource : Pair.Value.Inventory)
			{
				Summary.Inventory.FindOrAdd(Resource.Key) +=
					FMath::Max(0.0, Resource.Value);
			}
		}
		if (Pair.Value.bSurveyed)
		{
			++Summary.SurveyedCount;
		}
	}
	for (const FCosmShipment& Shipment : Body->Shipments)
	{
		Summary.InTransitUnits += FMath::Max(0.0, Shipment.Amount);
	}
	for (const FCosmFreightBatch& Batch : Body->FreightBatches)
	{
		Summary.InTransitUnits += FMath::Max(0.0, Batch.Amount);
	}
	Summary.StarvedBuildings = GetStarvedBuildingCount(BodyName);

	Summary.ColonyCount = Body->Colonies.Num();
	bool bHaveFoundedTime = false;
	for (const FCosmColony& Colony : Body->Colonies)
	{
		if (!bHaveFoundedTime
			|| Colony.FoundedAtUniverseSec < Summary.FirstFoundedUniverseSec)
		{
			Summary.FirstFoundedUniverseSec = Colony.FoundedAtUniverseSec;
			bHaveFoundedTime = true;
		}
	}
	for (const FCosmRoute& Route : Body->Routes)
	{
		if (Route.bEnabled)
		{
			++Summary.RouteCount;
		}
	}
	Summary.SimulatedUniverseSec = Body->SimulatedUniverseSec;
	return Summary;
}


bool UCosmColonySubsystem::GetColonyDashboardView(
	const ACosmPlanetActor* Planet, int32 SelectedCellIndex, FCosmColonyDashboardView& OutView) const
{
	OutView = FCosmColonyDashboardView();
	const FName BodyName = GetBodyName(Planet);
	const UCosmHexGrid* Grid = const_cast<UCosmColonySubsystem*>(this)->GetGrid(Planet);
	if (BodyName.IsNone() || !Grid || SelectedCellIndex < INDEX_NONE
		|| SelectedCellIndex >= Grid->GetCellCount())
	{
		return false;
	}

	OutView.StateRevision = StateRevision;
	OutView.BodyName = BodyName;
	const FCosmColonySummary Summary = GetBodySummary(BodyName);
	OutView.ColonyCount = Summary.ColonyCount;
	OutView.DistrictCount = Summary.DistrictCount;
	OutView.SurveyedCount = Summary.SurveyedCount;
	OutView.BuildingCount = Summary.BuildingCount;
	OutView.RouteCount = Summary.RouteCount;
	OutView.StarvedBuildings = Summary.StarvedBuildings;
	OutView.TotalInTransitUnits = Summary.InTransitUnits;

	if (SelectedCellIndex == INDEX_NONE)
	{
		return true;
	}
	OutView.SelectedTile = FCosmTileId{ Grid->GetFrequency(), SelectedCellIndex };
	const FCosmBodyColonyState* Body = FindBodyState(BodyName);
	const FCosmTileState* SelectedTile = Body ? Body->Tiles.Find(OutView.SelectedTile) : nullptr;
	const FCosmColony* Colony = SelectedTile ? FindColonyById(Body, SelectedTile->ColonyId) : nullptr;
	if (!Colony)
	{
		return true;
	}

	OutView.SelectedColonyId = Colony->ColonyId;
	OutView.Designation = Colony->Designation;
	OutView.DistrictSpecialization = SelectedTile->Specialization;
	OutView.Population = Colony->Population;
	OutView.Industry = Colony->Industry;
	OutView.bIndustrialEconomy = Colony->bIndustrialEconomy;
	OutView.bLifeSupportShortage = Colony->bLifeSupportShortage;
	OutView.bMigrationDelegated = Colony->bDelegateMigration;
	OutView.bMigrationVerified = IsDelegationVerified(BodyName, ECosmDelegationDomain::Migration, Colony->ColonyId);
	OutView.HousingCapacity = GetColonyHousingCapacity(BodyName, Colony->ColonyId);
	OutView.bConstructionDelegated = Colony->bDelegateConstruction;
	OutView.bJobsDelegated = Colony->bDelegateJobs;
	OutView.bFreightDelegated = Colony->bDelegateFreight;
	OutView.bConstructionVerified = IsDelegationVerified(BodyName,
		ECosmDelegationDomain::Construction, Colony->ColonyId);
	OutView.bJobsVerified = IsDelegationVerified(BodyName, ECosmDelegationDomain::Jobs, Colony->ColonyId);
	OutView.bFreightVerified = IsDelegationVerified(BodyName, ECosmDelegationDomain::Freight, Colony->ColonyId);
	FCosmTileId NextBuildTile;
	EvaluateNextDelegatedBuild(Planet, Colony->ColonyId, NextBuildTile,
		OutView.NextDelegatedBuildId, OutView.NextBuildBlockReason);

	FCosmStorageCache Cache;
	BuildStorageCache(*Body, BodyName, Cache);
	TMap<FName, FCosmResourceFlowView> Flows;
	if (Colony->bIndustrialEconomy)
	{
		for (const auto& Good : Commodities())
		{
			auto& Flow = Flows.FindOrAdd(Good.Id);
			Flow.DemandPerSec = SelectedTile->ResidentDemandPerSec.FindRef(Good.Id);
			Flow.ActualConsumptionPerSec = SelectedTile->ResidentConsumptionPerSec.FindRef(Good.Id);
		}
	}
	for (const TPair<FName, double>& Resource : SelectedTile->Inventory)
	{
		Flows.FindOrAdd(Resource.Key).OnHand = Resource.Value;
	}
	if (const TMap<FName, double>* Capacity = Cache.Find(OutView.SelectedTile))
	{
		for (const TPair<FName, double>& Resource : *Capacity)
		{
			if (Resource.Key != TEXT("*"))
			{
				Flows.FindOrAdd(Resource.Key);
			}
		}
	}
	for (const FCosmStockReservation& Reservation : Body->Reservations)
	{
		if (Reservation.State == ECosmReservationState::Held && Reservation.TileId == OutView.SelectedTile)
		{
			for (const TPair<FName, double>& Resource : Reservation.Amounts)
			{
				Flows.FindOrAdd(Resource.Key).Held += GetReservedAmount(Reservation, Resource.Key);
			}
		}
	}

	int64 TotalJobSlots = 0;
	for (const TPair<FGuid, FCosmBuildingRuntime>& Pair : BuildingRuntimes)
	{
		const FCosmBuildingRuntime& Runtime = Pair.Value;
		const FCosmTileState* Tile = Body->Tiles.Find(Runtime.TileId);
		if (Runtime.BodyName != BodyName || !Tile || Tile->ColonyId != Colony->ColonyId)
		{
			continue;
		}

		const UBuildingDefinition* Definition = FindBuildingDefinition(Runtime.DefinitionId);
		if (!Definition)
		{
			continue;
		}
		const FCosmBuildingPolicy* Policy = Body->BuildingPolicies.Find(Pair.Key);
		const FName MethodId = GetActiveMethodId(*Definition, Policy);
		const bool bActive = Runtime.State == EConstructionState::Active;
		const int32 Scale = Policy ? Policy->Scale : 1;
		const int32 Required = FMath::Max(0, Definition->GetEffectiveRequiredJobs(MethodId)) * Scale;
		if (bActive)
		{
			TotalJobSlots += Required;
			OutView.AssignedWorkers += Runtime.AssignedWorkers;
		}
		if (Runtime.TileId != OutView.SelectedTile)
		{
			continue;
		}

		FCosmBuildingStatusView& Status = OutView.DistrictBuildings.AddDefaulted_GetRef();
		Status.BuildingId = Pair.Key;
		Status.DefinitionId = Runtime.DefinitionId;
		Status.DisplayName = Definition->DisplayName;
		Status.State = Runtime.State;
		Status.ActiveMethodId = MethodId;
		Status.RequiredWorkers = Required;
		Status.AssignedTechnicians = Runtime.AssignedTechnicians;
		Status.RequiredTechnicians = Runtime.RequiredTechnicians;
		Status.Scale = Scale;
		Status.Priority = Policy ? Policy->Priority : 0;
		Status.ExpansionRemainingSec = Policy ? Policy->ExpansionRemainingSec : 0.;
		Status.AssignedWorkers = bActive ? Runtime.AssignedWorkers : 0;
		Status.BlockReason = bActive ? Runtime.BlockReason : ECosmBlockReason::None;
		if (Policy)
		{
			Status.LockedWorkers = Policy->LockedWorkers;
			Status.MaxWorkersCap = Policy->MaxWorkersCap;
		}
		for (const FCosmProductionMethod& Method : Definition->ProductionMethods)
		{
			Status.AvailableMethodIds.Add(Method.MethodId);
		}
		if (!bActive)
		{
			continue;
		}
		for (const TPair<FName, double>& Demand : Definition->GetEffectiveConsumption(MethodId))
		{
			Flows.FindOrAdd(Demand.Key).DemandPerSec += Runtime.LastDemandPerSec.FindRef(Demand.Key);
			Flows.FindOrAdd(Demand.Key).ActualConsumptionPerSec += Runtime.LastConsumedPerSec.FindRef(Demand.Key);
		}
		for (const TPair<FName, double>& Output : Definition->GetEffectiveProduction(MethodId))
		{
			Flows.FindOrAdd(Output.Key).ActualOutputPerSec += Runtime.LastOutputPerSec.FindRef(Output.Key);
		}
	}
	OutView.TotalJobSlots = static_cast<int32>(FMath::Min<int64>(TotalJobSlots, MAX_int32));
	OutView.FreeWorkers = FMath::Max(0, Colony->Population.EmployablePop - OutView.AssignedWorkers);
	OutView.DistrictBuildings.Sort([](const FCosmBuildingStatusView& A, const FCosmBuildingStatusView& B)
	{
		return A.BuildingId < B.BuildingId;
	});

	for (const FCosmShipment& Shipment : Body->Shipments)
	{
		if (Shipment.To == OutView.SelectedTile)
		{
			Flows.FindOrAdd(Shipment.ResourceId).InTransit += Shipment.Amount;
		}
	}
	TMap<FGuid, double> InTransitByLane;
	for (const FCosmFreightBatch& Batch : Body->FreightBatches)
	{
		InTransitByLane.FindOrAdd(Batch.LaneId) += Batch.Amount;
		if (Batch.To == OutView.SelectedTile)
		{
			Flows.FindOrAdd(Batch.ResourceId).InTransit += Batch.Amount;
		}
	}
	for (const FCosmFreightLane& Lane : Body->FreightLanes)
	{
		const FCosmTileState* Destination = Body->Tiles.Find(Lane.To);
		if (Lane.ColonyId != Colony->ColonyId && (!Destination || Destination->ColonyId != Colony->ColonyId))
		{
			continue;
		}

		FCosmFreightLaneView& LaneView = OutView.FreightLanes.AddDefaulted_GetRef();
		LaneView.LaneId = Lane.LaneId;
		LaneView.From = Lane.From;
		LaneView.To = Lane.To;
		LaneView.ResourceId = Lane.ResourceId;
		LaneView.BatchSize = Lane.BatchSize;
		LaneView.LatencySec = Lane.LatencySec;
		LaneView.SourceReserveFloor = Lane.SourceReserveFloor;
		LaneView.bVerified = Lane.bVerifiedManualDelivery && IsDelegationVerified(BodyName,
			ECosmDelegationDomain::Freight, GetFreightLaneScope(Lane.LaneId));
		LaneView.bAutoEnabled = Lane.bAutoEnabled;
		LaneView.InTransitAmount = InTransitByLane.FindRef(Lane.LaneId);
		LaneView.LastBlockReason = Lane.LastBlockReason;
	}
	OutView.FreightLanes.Sort([](const FCosmFreightLaneView& A, const FCosmFreightLaneView& B)
	{
		return A.LaneId < B.LaneId;
	});

	for (TPair<FName, FCosmResourceFlowView>& Pair : Flows)
	{
		FCosmResourceFlowView& Flow = Pair.Value;
		Flow.ResourceId = Pair.Key;
		Flow.Available = FMath::Max(0.0, Flow.OnHand - Flow.Held);
		Flow.Capacity = GetStorageFromCache(Cache, OutView.SelectedTile, Pair.Key);
		OutView.ResourceFlows.Add(MoveTemp(Flow));
	}
	OutView.ResourceFlows.Sort([](const FCosmResourceFlowView& A, const FCosmResourceFlowView& B)
	{
		return A.ResourceId.LexicalLess(B.ResourceId);
	});
	return true;
}

TArray<FCosmColonySummary> UCosmColonySubsystem::GetAllBodySummaries() const
{
	TArray<FName> BodyNames;
	Bodies.GetKeys(BodyNames);
	BodyNames.Sort([](const FName& A, const FName& B)
	{
		return A.ToString() < B.ToString();
	});

	TArray<FCosmColonySummary> Summaries;
	Summaries.Reserve(BodyNames.Num());
	for (FName BodyName : BodyNames)
	{
		Summaries.Add(GetBodySummary(BodyName));
	}
	return Summaries;
}

FCosmColonySnapshot UCosmColonySubsystem::CaptureSnapshot() const
{
	FCosmColonySnapshot Snapshot;
	Snapshot.UniverseTimeSec = GetCurrentUniverseTimeSec();
	Bodies.GenerateValueArray(Snapshot.BodyStates);
	Snapshot.BodyStates.Sort([](const FCosmBodyColonyState& A, const FCosmBodyColonyState& B)
	{
		return A.BodyName.ToString() < B.BodyName.ToString();
	});
	return Snapshot;
}

void UCosmColonySubsystem::RestoreSnapshot(
	const FCosmColonySnapshot& Snapshot, bool bReplaceExisting)
{
	if (bReplaceExisting)
	{
		RestoreBodyStates(Snapshot.BodyStates);
	}
	else
	{
		for (const FCosmBodyColonyState& State : Snapshot.BodyStates)
		{
			if (State.BodyName.IsNone() || Bodies.Contains(State.BodyName))
			{
				continue;
			}
			FCosmBodyColonyState Copy = State;
			Copy.bNetworkDirty = true;
			Copy.NetworkParent.Reset();
		for (auto& Pair : Copy.Tiles)
		{
			if (double* Old = Pair.Value.DepositRemaining.Find(TEXT("RareMetal")))
			{
				const double Units = *Old;
				Pair.Value.DepositRemaining.Remove(TEXT("RareMetal"));
				Pair.Value.DepositRemaining.FindOrAdd(TEXT("RareMinerals")) += Units;
			}
		}
			RestoreDelegatedBuildingRecords(Bodies.Add(Copy.BodyName, MoveTemp(Copy)));
			++StateRevision;
		}
	}
	// Prime the background clock against the current universe time so a
	// restored snapshot does not suddenly fast-forward offline survey progress.
	LastBackgroundUniverseSec = -1.0;
}

void UCosmColonySubsystem::MarkNetworkDirty(FName BodyName)
{
	if (FCosmBodyColonyState* Body = FindBodyState(BodyName))
	{
		Body->MarkNetworkDirty();
	}
}

void UCosmColonySubsystem::RestoreBodyStates(
	const TArray<FCosmBodyColonyState>& InStates)
{
	SetExpeditionSite(NAME_None, {});
	Bodies.Reset();
	BuildingRuntimes.Reset();
	BuildingDefinitions.Reset();
	for (const FCosmBodyColonyState& State : InStates)
	{
		if (State.BodyName.IsNone())
		{
			continue;
		}
		FCosmBodyColonyState Copy = State;
		Copy.bNetworkDirty = true;
		Copy.NetworkParent.Reset();
		for (auto& Pair : Copy.Tiles)
		{
			if (double* Old = Pair.Value.DepositRemaining.Find(TEXT("RareMetal")))
			{
				const double Units = *Old;
				Pair.Value.DepositRemaining.Remove(TEXT("RareMetal"));
				Pair.Value.DepositRemaining.FindOrAdd(TEXT("RareMinerals")) += Units;
			}
		}
		for (FCosmRoute& Route : Copy.Routes)
		{
			// Keep an explicit zero-capacity route (used to pause departures);
			// only clamp invalid negative latency from old/hand-edited data.
			if (Route.LatencySec < 0.0)
			{
				Route.LatencySec = 0.0;
			}
		}
		RestoreDelegatedBuildingRecords(Bodies.Add(Copy.BodyName, MoveTemp(Copy)));
	}
	++StateRevision;
}

void UCosmColonySubsystem::ClearColonyState()
{
	SetExpeditionSite(NAME_None, {});
	if (!Bodies.IsEmpty() || !BuildingRuntimes.IsEmpty() || !BuildingDefinitions.IsEmpty())
	{
		++StateRevision;
	}
	Bodies.Reset();
	BuildingRuntimes.Reset();
	BuildingDefinitions.Reset();
}

UCosmColonySubsystem::FCachedPlanetTiles& UCosmColonySubsystem::GetOrCreateCache(
	const ACosmPlanetActor* Planet)
{
	PruneInvalidCaches();
	if (FCachedPlanetTiles* Existing = PlanetCache.Find(Planet))
	{
		return *Existing;
	}
	return PlanetCache.Add(Planet, FCachedPlanetTiles());
}

void UCosmColonySubsystem::PruneInvalidCaches()
{
	for (auto It = PlanetCache.CreateIterator(); It; ++It)
	{
		if (!IsValid(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
}
