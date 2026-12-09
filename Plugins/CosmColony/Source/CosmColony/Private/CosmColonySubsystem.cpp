#include "CosmColonySubsystem.h"

#include "CosmColonyTypes.h"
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
		SimulateEconomy(DeltaSec);
	}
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
	const FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet));
	if (!Body || ColonyId.IsNone())
	{
		return nullptr;
	}
	return Body->Colonies.FindByPredicate(
		[ColonyId](const FCosmColony& Colony) { return Colony.ColonyId == ColonyId; });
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
	FString& OutError)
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
	Colony.FoundedAtUniverseSec = GetCurrentUniverseTimeSec();
	Colony.Tiles.Add(TileId);

	FCosmTileState& Tile = Body.Tiles.FindOrAdd(TileId);
	Tile.Id = TileId;
	Tile.ColonyId = ColonyId;
	Tile.bSurveyed = true;
	Tile.ClaimedAtUniverseSec = Colony.FoundedAtUniverseSec;
	InitializeTileDeposits(Planet, CellIndex, Tile);
	Body.MarkNetworkDirty();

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
	return true;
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
	return true;
}

void UCosmColonySubsystem::UnregisterBuilding(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const FGuid& BuildingId)
{
	if (FCosmTileState* Tile = GetTileState(Planet, CellIndex))
	{
		Tile->Buildings.Remove(BuildingId);
		Tile->BuildingAreaM2.Remove(BuildingId);
	}
	BuildingRuntimes.Remove(BuildingId);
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
	for (const FCosmResourceDeposit& Deposit : Attributes.Deposits)
	{
		if (!Deposit.ResourceId.IsNone())
		{
			Tile.DepositRemaining.Add(Deposit.ResourceId, Deposit.ReserveUnits);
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
	if (State != EConstructionState::Active)
	{
		Runtime.bStarved = false;
	}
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
		Runtime->State = State;
		Runtime->ProgressSec = FMath::Max(0.0, ProgressSec);
		if (State != EConstructionState::Active)
		{
			Runtime->bStarved = false;
		}
	}
}

void UCosmColonySubsystem::ClearBuildingRuntimes()
{
	BuildingRuntimes.Reset();
	BuildingDefinitions.Reset();
}

const UBuildingDefinition* UCosmColonySubsystem::FindBuildingDefinition(
	FName DefinitionId) const
{
	const TObjectPtr<UBuildingDefinition>* Found = BuildingDefinitions.Find(DefinitionId);
	return Found ? Found->Get() : nullptr;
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
			Caps.FindOrAdd(Storage.Key) += FMath::Max(0.0, Storage.Value);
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

FCosmTileState* UCosmColonySubsystem::FindCostSourceTile(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const UBuildingDefinition& Definition)
{
	const UCosmHexGrid* Grid = GetGrid(Planet);
	FCosmBodyColonyState* Body = FindBodyState(GetBodyName(Planet));
	if (!Grid || !Body)
	{
		return nullptr;
	}

	auto CanPay = [&Definition](const FCosmTileState& Tile)
	{
		if (Tile.ColonyId.IsNone())
		{
			return false;
		}
		for (const TPair<FName, double>& Cost : Definition.BuildCost)
		{
			const double Required = FMath::Max(0.0, Cost.Value);
			if (Required > 0.0
				&& Tile.Inventory.FindRef(Cost.Key) + 1.0e-6 < Required)
			{
				return false;
			}
		}
		return true;
	};

	FCosmTileState* Fallback = nullptr;
	const FCosmTileId TargetId{ Grid->GetFrequency(), CellIndex };
	if (FCosmTileState* Target = Body->Tiles.Find(TargetId))
	{
		if (CanPay(*Target))
		{
			return Target;
		}
		if (!Target->ColonyId.IsNone())
		{
			Fallback = Target;
		}
	}

	// Expansion into an unclaimed district pays from an adjacent claimed
	// district, so placing a building across the frontier still costs stock.
	for (int32 Slot = 0; Slot < Grid->GetNeighborCount(CellIndex); ++Slot)
	{
		const FCosmTileId NeighborId{
			Grid->GetFrequency(), Grid->GetNeighbor(CellIndex, Slot) };
		if (FCosmTileState* Neighbor = Body->Tiles.Find(NeighborId))
		{
			if (CanPay(*Neighbor))
			{
				return Neighbor;
			}
			if (!Fallback && !Neighbor->ColonyId.IsNone())
			{
				Fallback = Neighbor;
			}
		}
	}
	return Fallback;
}

bool UCosmColonySubsystem::CanAffordBuilding(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const UBuildingDefinition& Definition,
	FString& OutError) const
{
	OutError.Reset();
	if (Definition.BuildCost.IsEmpty())
	{
		return true;
	}
	FCosmTileState* Source = const_cast<UCosmColonySubsystem*>(this)
		->FindCostSourceTile(Planet, CellIndex, Definition);
	if (!Source)
	{
		// Isolated founding: the seed building is free.
		return true;
	}
	for (const TPair<FName, double>& Cost : Definition.BuildCost)
	{
		const double Required = FMath::Max(0.0, Cost.Value);
		if (Required <= 0.0)
		{
			continue;
		}
		if (Source->Inventory.FindRef(Cost.Key) + 1.0e-6 < Required)
		{
			OutError = FString::Printf(
				TEXT("Not enough %s (need %.1f)"), *Cost.Key.ToString(), Required);
			return false;
		}
	}
	return true;
}

bool UCosmColonySubsystem::ConsumeBuildingCost(
	const ACosmPlanetActor* Planet,
	int32 CellIndex,
	const UBuildingDefinition& Definition,
	FString& OutError)
{
	if (!CanAffordBuilding(Planet, CellIndex, Definition, OutError))
	{
		return false;
	}
	FCosmTileState* Source = FindCostSourceTile(Planet, CellIndex, Definition);
	if (!Source)
	{
		return true;
	}
	for (const TPair<FName, double>& Cost : Definition.BuildCost)
	{
		const double Required = FMath::Max(0.0, Cost.Value);
		if (Required <= 0.0)
		{
			continue;
		}
		double& Stock = Source->Inventory.FindOrAdd(Cost.Key);
		Stock = FMath::Max(0.0, Stock - Required);
		if (Stock <= 1.0e-9)
		{
			Source->Inventory.Remove(Cost.Key);
		}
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

void UCosmColonySubsystem::RunProduction(
	FCosmBodyColonyState& Body,
	FName BodyName,
	double DeltaSec,
	const FCosmStorageCache& Cache)
{
	if (DeltaSec <= 0.0)
	{
		return;
	}

	ACosmPlanetActor* Planet = FindPlanetByName(BodyName);
	if (Planet)
	{
		for (TPair<FCosmTileId, FCosmTileState>& Pair : Body.Tiles)
		{
			if (!Pair.Value.ColonyId.IsNone() && !Pair.Value.bDepositsInitialized)
			{
				InitializeTileDeposits(Planet, Pair.Key.CellIndex, Pair.Value);
			}
		}
	}

	TArray<FGuid> BuildingIds;
	BuildingIds.Reserve(BuildingRuntimes.Num());
	for (const TPair<FGuid, FCosmBuildingRuntime>& Pair : BuildingRuntimes)
	{
		if (Pair.Value.BodyName == BodyName)
		{
			BuildingIds.Add(Pair.Key);
		}
	}
	BuildingIds.Sort([](const FGuid& A, const FGuid& B)
	{
		return A.ToString(EGuidFormats::Digits) < B.ToString(EGuidFormats::Digits);
	});

	for (const FGuid& BuildingId : BuildingIds)
	{
		FCosmBuildingRuntime* Runtime = BuildingRuntimes.Find(BuildingId);
		if (!Runtime || Runtime->State != EConstructionState::Active)
		{
			continue;
		}
		const UBuildingDefinition* Definition =
			FindBuildingDefinition(Runtime->DefinitionId);
		FCosmTileState* Tile = Body.Tiles.Find(Runtime->TileId);
		if (!Definition || !Tile || Tile->ColonyId.IsNone())
		{
			continue;
		}

		bool bCanRun = true;
		for (const TPair<FName, double>& Consume : Definition->ConsumptionPerSec)
		{
			const double Required = FMath::Max(0.0, Consume.Value) * DeltaSec;
			if (Required > 0.0
				&& Tile->Inventory.FindRef(Consume.Key) + 1.0e-6 < Required)
			{
				bCanRun = false;
				break;
			}
		}
		if (!bCanRun)
		{
			Runtime->bStarved = true;
			continue;
		}
		Runtime->bStarved = false;

		for (const TPair<FName, double>& Consume : Definition->ConsumptionPerSec)
		{
			const double Required = FMath::Max(0.0, Consume.Value) * DeltaSec;
			if (Required <= 0.0)
			{
				continue;
			}
			double& Stock = Tile->Inventory.FindOrAdd(Consume.Key);
			Stock = FMath::Max(0.0, Stock - Required);
			if (Stock <= 1.0e-9)
			{
				Tile->Inventory.Remove(Consume.Key);
			}
		}

		for (const TPair<FName, double>& Produce : Definition->ProductionPerSec)
		{
			double Amount = FMath::Max(0.0, Produce.Value) * DeltaSec;
			if (Amount <= 0.0)
			{
				continue;
			}
			if (double* Remaining = Tile->DepositRemaining.Find(Produce.Key))
			{
				Amount = FMath::Min(Amount, FMath::Max(0.0, *Remaining));
				*Remaining = FMath::Max(0.0, *Remaining - Amount);
			}
			if (Amount <= 0.0)
			{
				continue;
			}
			const double Capacity = GetStorageFromCache(
				Cache, Runtime->TileId, Produce.Key);
			const double Current = Tile->Inventory.FindRef(Produce.Key);
			const double Room = FMath::Max(0.0, Capacity - Current);
			if (Room > 0.0)
			{
				Tile->Inventory.FindOrAdd(Produce.Key) += FMath::Min(Amount, Room);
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
		return A.RouteId.ToString(EGuidFormats::Digits)
			< B.RouteId.ToString(EGuidFormats::Digits);
	});
}

void UCosmColonySubsystem::TransferEdge(
	FCosmBodyColonyState& Body,
	const FCosmLogisticsEdge& Edge,
	double MaxUnits,
	double NowSec,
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

	const ACosmPlanetActor* Planet = FindPlanetByName(Body.BodyName);
	const UCosmTileRuleset* Ruleset = Planet
		? GetRulesetForPlanet(Planet) : nullptr;
	const double ReserveFraction = Ruleset
		? FMath::Clamp(Ruleset->TransportReserveFraction, 0.0, 0.9) : 0.10;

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
		const double AStock = A->Inventory.FindRef(ResourceId);
		const double BStock = B->Inventory.FindRef(ResourceId);
		if (FMath::Abs(AStock - BStock) <= 1.0e-6)
		{
			continue;
		}

		FCosmTileState* Source = AStock > BStock ? A : B;
		FCosmTileState* Destination = AStock > BStock ? B : A;
		const double SourceStock = FMath::Max(AStock, BStock);
		const double DestinationStock = FMath::Min(AStock, BStock);
		const double DestinationCap =
			GetStorageFromCache(Cache, Destination->Id, ResourceId);
		const double Movable = FMath::Max(
			0.0, SourceStock * (1.0 - ReserveFraction));
		const double Room = FMath::Max(0.0, DestinationCap - DestinationStock);
		const double Amount = FMath::Min3(Budget, Movable, Room);
		if (Amount <= 1.0e-9)
		{
			continue;
		}

		Source->Inventory.FindOrAdd(ResourceId) = FMath::Max(0.0, SourceStock - Amount);
		if (Source->Inventory[ResourceId] <= 1.0e-9)
		{
			Source->Inventory.Remove(ResourceId);
		}
		Budget -= Amount;

		if (Edge.LatencySec > 0.01)
		{
			FCosmShipment& Shipment = Body.Shipments.AddDefaulted_GetRef();
			Shipment.ShipmentId = FGuid::NewGuid();
			Shipment.RouteId = Edge.RouteId;
			Shipment.From = Edge.From;
			Shipment.To = Edge.To;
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

void UCosmColonySubsystem::RunTransport(
	FCosmBodyColonyState& Body,
	double DeltaSec,
	double NowSec,
	const FCosmStorageCache& Cache)
{
	if (DeltaSec <= 0.0)
	{
		return;
	}
	ACosmPlanetActor* Planet = FindPlanetByName(Body.BodyName);
	if (!Planet)
	{
		return;
	}
	UCosmHexGrid* Grid = GetGrid(Planet);
	if (!Grid)
	{
		return;
	}

	TArray<FCosmLogisticsEdge> Edges;
	BuildLogisticsEdges(Body, *Grid, Edges);
	for (const FCosmLogisticsEdge& Edge : Edges)
	{
		TransferEdge(
			Body, Edge, Edge.CapacityPerSec * DeltaSec, NowSec, Cache);
	}
}

void UCosmColonySubsystem::SimulateBodyEconomy(
	FCosmBodyColonyState& Body, FName BodyName, double DeltaSec)
{
	if (DeltaSec <= 0.0)
	{
		return;
	}

	bool bHasWork = !Body.Routes.IsEmpty() || !Body.Shipments.IsEmpty();
	if (!bHasWork)
	{
		for (const TPair<FGuid, FCosmBuildingRuntime>& Pair : BuildingRuntimes)
		{
			if (Pair.Value.BodyName == BodyName)
			{
				bHasWork = true;
				break;
			}
		}
	}
	if (!bHasWork)
	{
		return;
	}

	Body.EconomyTimeSec += DeltaSec;
	const double NowSec = Body.EconomyTimeSec;

	FCosmStorageCache Cache;
	BuildStorageCache(Body, BodyName, Cache);
	ProcessShipments(Body, NowSec, Cache);
	RunProduction(Body, BodyName, DeltaSec, Cache);
	RunTransport(Body, DeltaSec, NowSec, Cache);
}

void UCosmColonySubsystem::SimulateEconomy(double DeltaUniverseSec)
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
		if (FCosmBodyColonyState* Body = Bodies.Find(BodyName))
		{
			SimulateBodyEconomy(*Body, BodyName, DeltaUniverseSec);
		}
	}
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
			Bodies.Add(Copy.BodyName, MoveTemp(Copy));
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
		for (FCosmRoute& Route : Copy.Routes)
		{
			// Keep an explicit zero-capacity route (used to pause departures);
			// only clamp invalid negative latency from old/hand-edited data.
			if (Route.LatencySec < 0.0)
			{
				Route.LatencySec = 0.0;
			}
		}
		Bodies.Add(Copy.BodyName, MoveTemp(Copy));
	}
}

void UCosmColonySubsystem::ClearColonyState()
{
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