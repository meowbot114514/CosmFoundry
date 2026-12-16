#include "CosmBuildManager.h"
#include "Performance/CosmLive.h"

#include "CosmArchTrace.h"

#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "CosmColonySubsystem.h"
#include "CosmConstructionSite.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmosEventBus.h"
#include "Performance/CosmPerf.h"
#include "Stats/Stats.h"

namespace
{
	struct FColonyPerfMetrics
	{
		CosmPerf::FCosmPerfMetricHandle TickMs = CosmPerf::RegisterMetric(
			TEXT("cosm.colony.build.tick_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Colony.Build"));
		CosmPerf::FCosmPerfMetricHandle TickCount = CosmPerf::RegisterMetric(
			TEXT("cosm.colony.build.tick_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Colony.Build"));
		CosmPerf::FCosmPerfMetricHandle BuildingCount = CosmPerf::RegisterMetric(
			TEXT("cosm.colony.build.building_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Colony.Build"));
		CosmPerf::FCosmPerfMetricHandle PlacementMs = CosmPerf::RegisterMetric(
			TEXT("cosm.colony.build.placement_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Colony.Build"));
		CosmPerf::FCosmPerfMetricHandle PlacementCount = CosmPerf::RegisterMetric(
			TEXT("cosm.colony.build.placement_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Colony.Build"));
		CosmPerf::FCosmPerfMetricHandle PlacementFailedCount = CosmPerf::RegisterMetric(
			TEXT("cosm.colony.build.placement_failed_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Colony.Build"));
		CosmPerf::FCosmPerfMetricHandle ConstructionCompleteCount = CosmPerf::RegisterMetric(
			TEXT("cosm.colony.build.construction_complete_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Colony.Build"));
		CosmPerf::FCosmPerfMetricHandle ConstructionCompleteEvent = CosmPerf::RegisterMetric(
			TEXT("cosm.colony.build.construction_complete_event"),
			ECosmPerfMetricType::Event, TEXT("event"), TEXT("Colony.Build"));
	};

	FColonyPerfMetrics& GetColonyPerfMetrics()
	{
		static FColonyPerfMetrics Metrics;
		return Metrics;
	}
}

void UCosmBuildManager::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Ghost = nullptr;
	ActiveDef = nullptr;
	CachedDefaultDef = nullptr;
	PlacedBuildings.Reset();
	bGhostValid = false;
}

void UCosmBuildManager::Deinitialize()
{
	Super::Deinitialize();
}

void UCosmBuildManager::Tick(float DeltaTime)
{
	COSM_LIVE(Colony);
	Super::Tick(DeltaTime);
	FCosmPerfDurationScope PerfScope(GetColonyPerfMetrics().TickMs);
	CosmPerf::AddCounter(GetColonyPerfMetrics().TickCount);
	PlacedBuildings.RemoveAll([](const auto& Site) { return !IsValid(Site.Get()); });
	CosmPerf::SetGauge(GetColonyPerfMetrics().BuildingCount, PlacedBuildings.Num());
	UCosmColonySubsystem* Colony = GetWorld()
		? GetWorld()->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	for (ACosmConstructionSite* Site : PlacedBuildings)
	{
		const EConstructionState PreviousState = Site->State;
		Site->AdvanceConstruction(DeltaTime);
		if (PreviousState != EConstructionState::Active
			&& Site->State == EConstructionState::Active)
		{
			CosmPerf::AddCounter(GetColonyPerfMetrics().ConstructionCompleteCount);
			CosmPerf::AddEvent(GetColonyPerfMetrics().ConstructionCompleteEvent);
		}
		if (Colony && Site->GetPersistentId().IsValid())
		{
			Colony->UpdateBuildingState(
				Site->GetPersistentId(), Site->State, Site->GetBuildProgress());
		}
	}

	if (GEngine && !PlacedBuildings.IsEmpty())
	{
		TMap<FName, double> Production, Consumption;
		GetNetworkFlows(Production, Consumption);

		FString Flows;
		for (const TPair<FName, double>& P : Production)
		{
			Flows += FString::Printf(TEXT("%s +%.2f/s  "), *P.Key.ToString(), P.Value);
		}
		for (const TPair<FName, double>& C : Consumption)
		{
			Flows += FString::Printf(TEXT("%s -%.2f/s  "), *C.Key.ToString(), C.Value);
		}

		int32 Starved = 0;
		double InTransit = 0.0;
		if (Colony)
		{
			const ACosmConstructionSite* First = PlacedBuildings[0];
			const ACosmPlanetActor* Planet = First
				? Colony->FindPlanet(First->GetAnchorBody()) : nullptr;
			if (Planet)
			{
				const FName BodyName = Colony->GetBodyName(Planet);
				const FCosmColonySummary Summary = Colony->GetBodySummary(BodyName);
				Starved = Summary.StarvedBuildings;
				InTransit = Summary.InTransitUnits;

				TMap<FName, double> Totals;
				Colony->GetBodyResourceTotals(BodyName, Totals);
				TArray<FName> Keys;
				Totals.GetKeys(Keys);
				Keys.Sort([](const FName& A, const FName& B)
				{
					return A.ToString() < B.ToString();
				});
				if (!Keys.IsEmpty())
				{
					Flows += TEXT("|  STOCK ");
					for (FName Key : Keys)
					{
						Flows += FString::Printf(
							TEXT("%s %.0f  "), *Key.ToString(), Totals.FindRef(Key));
					}
				}
			}
		}

		GEngine->AddOnScreenDebugMessage(
			3, 0.0f, Starved > 0 ? FColor::Orange : FColor::Green,
			FString::Printf(
				TEXT("COLONY  buildings: %d  %s| starved %d  transit %.0f"),
				PlacedBuildings.Num(), *Flows, Starved, InTransit));
	}
}

TStatId UCosmBuildManager::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmBuildManager, STATGROUP_Tickables);
}

UBuildingDefinition* UCosmBuildManager::GetOrCreateDefaultDefinition()
{
	if (!CachedDefaultDef)
	{
		CachedDefaultDef = CreateStockBuilding(this);
	}
	return CachedDefaultDef;
}

UBuildingDefinition* UCosmBuildManager::CreateStockBuilding(
	UObject* Outer, FName BuildingId)
{
	UBuildingDefinition* Definition = NewObject<UBuildingDefinition>(Outer);
	const FName Id = BuildingId.IsNone() ? FName(TEXT("Habitat")) : BuildingId;
	Definition->BuildingId = Id;
	Definition->FootprintM = FVector(8.0, 8.0, 6.0);
	Definition->AreaM2 = 64.0;
	Definition->MaxSlopeDeg = 35.0;
	Definition->MinSpacingM = 12.0;

	if (Id == TEXT("Solar"))
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "Solar", "Solar Array");
		Definition->FootprintM = FVector(10.0, 10.0, 2.0);
		Definition->AreaM2 = 100.0;
		Definition->MaxSlopeDeg = 25.0;
		Definition->MinSpacingM = 8.0;
		Definition->BuildTimeSec = 2.0;
		Definition->BuildCost.Add(TEXT("Metal"), 20.0);
		Definition->ProductionPerSec.Add(TEXT("Power"), 10.0);
		Definition->StorageCapacity.Add(TEXT("Power"), 500.0);
	}
	else if (Id == TEXT("WaterExtractor"))
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "WaterExtractor", "Water Extractor");
		Definition->FootprintM = FVector(6.0, 6.0, 5.0);
		Definition->AreaM2 = 36.0;
		Definition->BuildTimeSec = 3.0;
		Definition->BuildCost.Add(TEXT("Metal"), 30.0);
		Definition->BaseJobSlots = 2;
		Definition->bLifeSupportPriority = true;
		Definition->ProductionPerSec.Add(TEXT("Water"), 2.0);
		Definition->ConsumptionPerSec.Add(TEXT("Power"), 1.0);
		Definition->StorageCapacity.Add(TEXT("Water"), 500.0);
	}
	else if (Id == TEXT("MetalMine") || Id == TEXT("Mine"))
	{
		const bool bMiningRig = Id == TEXT("Mine");
		Definition->DisplayName = bMiningRig ? NSLOCTEXT("Cosm", "Mine", "Mining Rig")
			: NSLOCTEXT("Cosm", "MetalMine", "Metal Mine");
		if (bMiningRig)
		{
			Definition->Mesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cone.Cone")));
		}
		Definition->FootprintM = FVector(8.0, 8.0, bMiningRig ? 7.0 : 5.0);
		Definition->AreaM2 = 64.0;
		Definition->BuildTimeSec = bMiningRig ? 0.0 : 4.0;
		Definition->BuildCost.Add(TEXT("Metal"), bMiningRig ? 30.0 : 40.0);
		Definition->ProductionPerSec.Add(TEXT("Metal"), bMiningRig ? 2.0 : 1.0);
		Definition->ConsumptionPerSec.Add(TEXT("Power"), 1.0);
		Definition->StorageCapacity.Add(TEXT("Metal"), bMiningRig ? 600.0 : 500.0);
		Definition->BaseJobSlots = 4;
		Definition->DefaultMethodId = TEXT("standard");
		FCosmProductionMethod& Standard = Definition->ProductionMethods.AddDefaulted_GetRef();
		Standard.MethodId = Definition->DefaultMethodId;
		Standard.DisplayName = NSLOCTEXT("Cosm", "StandardExtraction", "Standard Extraction");
		Standard.RequiredJobs = 4;
		Standard.ProductionPerSec = Definition->ProductionPerSec;
		Standard.ConsumptionPerSec = Definition->ConsumptionPerSec;
		FCosmProductionMethod Automated = Standard;
		Automated.MethodId = TEXT("high_power_mining");
		Automated.DisplayName = NSLOCTEXT("Cosm", "HighPowerMining", "High-Power Automated");
		Automated.RequiredJobs = 2;
		Automated.ConsumptionPerSec.Add(TEXT("Power"), 3.0);
		Definition->ProductionMethods.Add(MoveTemp(Automated));
	}
	else if (Id == TEXT("ConcretePlant"))
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "ConcretePlant", "Concrete Plant");
		Definition->FootprintM = FVector(9.0, 9.0, 6.0);
		Definition->AreaM2 = 81.0;
		Definition->BuildTimeSec = 3.0;
		Definition->BuildCost.Add(TEXT("Metal"), 25.0);
		Definition->BaseJobSlots = 3;
		Definition->ProductionPerSec.Add(TEXT("Concrete"), 2.0);
		Definition->ConsumptionPerSec.Add(TEXT("Power"), 1.0);
		Definition->StorageCapacity.Add(TEXT("Concrete"), 800.0);
	}
	else if (Id == TEXT("CommandCenter"))
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "CommandCenter", "Command Center");
		Definition->Mesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")));
		Definition->FootprintM = FVector(12.0, 12.0, 8.0);
		Definition->AreaM2 = 144.0;
		Definition->bFoundsColony = true;
		Definition->MaxSlopeDeg = 30.0;
		Definition->MinSpacingM = 14.0;
		Definition->HousingCapacity = 12;
		Definition->bLifeSupportPriority = true;
		Definition->ProductionPerSec.Add(TEXT("Power"), 10.0);
		Definition->ProductionPerSec.Add(TEXT("Air"), 0.2);
		Definition->ConsumptionPerSec.Add(TEXT("Water"), 0.05);
		Definition->StorageCapacity.Add(TEXT("Power"), 800.0);
		Definition->StorageCapacity.Add(TEXT("Water"), 300.0);
	}
	else if (Id == TEXT("ResearchLab"))
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "ResearchLab", "Research Lab");
		Definition->Mesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Sphere.Sphere")));
		Definition->FootprintM = FVector(8.0, 8.0, 6.0);
		Definition->AreaM2 = 64.0;
		Definition->BuildCost.Add(TEXT("Metal"), 35.0);
		Definition->BaseJobSlots = 3;
		Definition->ProductionPerSec.Add(TEXT("Research"), 0.8);
		Definition->ConsumptionPerSec.Add(TEXT("Power"), 2.0);
		Definition->ConsumptionPerSec.Add(TEXT("Water"), 0.2);
		Definition->StorageCapacity.Add(TEXT("Research"), 300.0);
	}
	else if (Id == TEXT("ProductionZone"))
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "ProductionZone", "Production Zone");
		Definition->Mesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")));
		Definition->FootprintM = FVector(11.0, 11.0, 6.0);
		Definition->AreaM2 = 121.0;
		Definition->BuildCost.Add(TEXT("Metal"), 40.0);
		Definition->BaseJobSlots = 4;
		Definition->DefaultMethodId = TEXT("standard");
		Definition->ProductionPerSec.Add(TEXT("Parts"), 1.0);
		Definition->ConsumptionPerSec.Add(TEXT("Metal"), 1.0);
		Definition->ConsumptionPerSec.Add(TEXT("Power"), 2.0);
		Definition->StorageCapacity.Add(TEXT("Parts"), 400.0);
	}
	else if (Id == TEXT("TransportLauncher"))
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "TransportLauncher", "Transport Depot Launcher");
		Definition->Mesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cylinder.Cylinder")));
		Definition->FootprintM = FVector(9.0, 9.0, 10.0);
		Definition->AreaM2 = 81.0;
		Definition->BuildCost.Add(TEXT("Metal"), 50.0);
		Definition->BaseJobSlots = 1;
		Definition->ConsumptionPerSec.Add(TEXT("Power"), 1.0);
		Definition->StorageCapacity.Add(TEXT("Metal"), 1200.0);
		Definition->StorageCapacity.Add(TEXT("Parts"), 800.0);
		Definition->StorageCapacity.Add(TEXT("Research"), 400.0);
	}
	else if (Id == TEXT("LaunchPad"))
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "LaunchPad", "Launch Pad");
		Definition->Mesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cylinder.Cylinder")));
		Definition->FootprintM = FVector(16.0, 16.0, 2.0);
		Definition->AreaM2 = 256.0;
		Definition->MaxSlopeDeg = 20.0;
		Definition->BuildCost.Add(TEXT("Metal"), 60.0);
		Definition->ConsumptionPerSec.Add(TEXT("Power"), 1.0);
		Definition->StorageCapacity.Add(TEXT("Parts"), 1000.0);
		Definition->StorageCapacity.Add(TEXT("Power"), 500.0);
	}
	else if (Id == TEXT("Hangar"))
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "Hangar", "Hangar");
		Definition->Mesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")));
		Definition->FootprintM = FVector(14.0, 10.0, 7.0);
		Definition->AreaM2 = 140.0;
		Definition->BuildCost.Add(TEXT("Metal"), 40.0);
		Definition->ConsumptionPerSec.Add(TEXT("Power"), 0.5);
		Definition->StorageCapacity.Add(TEXT("Parts"), 500.0);
		Definition->StorageCapacity.Add(TEXT("Metal"), 500.0);
	}
	else if (Id == TEXT("RadarStation"))
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "RadarStation", "Radar Station");
		Definition->Mesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cone.Cone")));
		Definition->FootprintM = FVector(6.0, 6.0, 9.0);
		Definition->AreaM2 = 36.0;
		Definition->BuildCost.Add(TEXT("Metal"), 25.0);
		Definition->ProductionPerSec.Add(TEXT("Research"), 0.2);
		Definition->ConsumptionPerSec.Add(TEXT("Power"), 1.5);
		Definition->StorageCapacity.Add(TEXT("Research"), 200.0);
	}
	else
	{
		Definition->DisplayName = NSLOCTEXT("Cosm", "Habitat", "Habitat");
		Definition->bFoundsColony = true;
		Definition->HousingCapacity = 16;
		Definition->bLifeSupportPriority = true;
		Definition->ProductionPerSec.Add(TEXT("Power"), 5.0);
		Definition->ProductionPerSec.Add(TEXT("Air"), 0.1);
		Definition->ConsumptionPerSec.Add(TEXT("Water"), 0.01);
		Definition->StorageCapacity.Add(TEXT("Power"), 250.0);
		Definition->StorageCapacity.Add(TEXT("Water"), 100.0);
	}
	return Definition;
}

void UCosmBuildManager::BeginPlaceMode(UBuildingDefinition* Def)
{
	COSM_ARCH_SCOPE_CAT(TEXT("BeginPlaceMode"), TEXT("Colony"));
	if (!Def)
	{
		return;
	}
	if (Ghost && ActiveDef == Def)
	{
		return; // already placing this one
	}
	CancelPlaceMode();
	ActiveDef = Def;
	SpawnGhost();
}

void UCosmBuildManager::SpawnGhost()
{
	UWorld* World = GetWorld();
	if (!World || !ActiveDef)
	{
		return;
	}

	Ghost = World->SpawnActor<ACosmConstructionSite>();
	if (Ghost)
	{
		Ghost->InitFromDefinition(ActiveDef, true);
		Ghost->SetTile(FCosmTileId(), FCosmTileAttributes());
		bGhostValid = false;
	}
}

void UCosmBuildManager::CancelPlaceMode()
{
	if (Ghost)
	{
		Ghost->Destroy();
		Ghost = nullptr;
	}
	ActiveDef = nullptr;
	bGhostValid = false;
}

void UCosmBuildManager::UpdateGhostPlacement(const FHitResult& Hit, const FCosmSurfaceSample& Surface)
{
	if (!Ghost || !ActiveDef)
	{
		return;
	}

	if (!Hit.bBlockingHit)
	{
		Ghost->SetActorHiddenInGame(true);
		bGhostValid = false;
		return;
	}

	Ghost->SetActorHiddenInGame(false);
	// The hit chooses a direction only. Anchor height must survive collision LOD swaps.
	const FVector ProjectedM = Surface.Body.IsValid()
		? Surface.GetRadialUp() * (Surface.DatumRadiusM + Surface.GetSurfaceHeightM())
		: Surface.BodyRelativeM;
	const FVector OffsetM = Hit.ImpactNormal * 0.5;
	Ghost->SetActorLocation(Hit.ImpactPoint + (ProjectedM - Surface.BodyRelativeM + OffsetM) * 100.0);
	Ghost->SetSurfaceAnchor(Surface.Body, ProjectedM + OffsetM);

	// The hit normal and sample radial direction share the same axes.
	bool bValid = true;
	if (Surface.Body.IsValid())
	{
		const double Alignment = FVector::DotProduct(Hit.ImpactNormal, Surface.GetRadialUp());
		const double SlopeDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Alignment, -1.0, 1.0)));
		bValid = SlopeDeg <= ActiveDef->MaxSlopeDeg;
	}

	// Spacing against existing buildings (world-space distance is fine locally).
	if (bValid)
	{
		for (const TObjectPtr<ACosmConstructionSite>& B : PlacedBuildings)
		{
			if (B && FVector::Dist(B->GetActorLocation(), Ghost->GetActorLocation()) < ActiveDef->MinSpacingM * 100.0)
			{
				bValid = false;
				break;
			}
		}
	}

	// District rules: footprint containment, claim/founding and occupancy.
	UCosmColonySubsystem* Colony = GetWorld()
		? GetWorld()->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	const ACosmPlanetActor* Planet = Colony && Surface.Body.IsValid()
		? Colony->FindPlanet(Surface.Body) : nullptr;
	if (bValid && Colony && Planet)
	{
		FCosmSurfaceSample LocalSurface = Surface;
		LocalSurface.BodyRelativeM = Planet->GetActorQuat().UnrotateVector(ProjectedM);
		Ghost->SetSurfaceAnchor(Surface.Body, Planet->GetActorQuat().UnrotateVector(ProjectedM + OffsetM));
		const int32 CellIndex = Colony->FindTileAtDir(Planet, LocalSurface.BodyRelativeM);
		FCosmTileAttributes Attributes;
		FString Error;
		// Keep the four rules separate: a rejection has to say which one failed,
		// otherwise a coordinate-frame mistake looks like a content problem.
		const bool bCellOk = CellIndex != INDEX_NONE
			&& Colony->GetTileAttributes(Planet, CellIndex, Attributes);
		const bool bFootprintOk = bCellOk
			&& Colony->IsFootprintInsideDistrict(Planet, LocalSurface, ActiveDef->FootprintM, CellIndex);
		const bool bDefOk = bFootprintOk
			&& Colony->ValidateBuildingPlacement(Planet, CellIndex, *ActiveDef, Error);
		if (!bCellOk || !bFootprintOk || !bDefOk)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("Colony ghost rejected: cell=%d cellOk=%d footprintOk=%d defOk=%d dir=(%.4f,%.4f,%.4f) %s"),
				CellIndex, bCellOk ? 1 : 0, bFootprintOk ? 1 : 0, bDefOk ? 1 : 0,
				LocalSurface.BodyRelativeM.X, LocalSurface.BodyRelativeM.Y, LocalSurface.BodyRelativeM.Z,
				*Error);
			bValid = false;
		}
		else
		{
			Ghost->SetTile(Attributes.Id, Attributes);
		}
		if (!bValid)
		{
			Ghost->SetTile(FCosmTileId(), FCosmTileAttributes());
		}
	}

	bGhostValid = bValid;
}

bool UCosmBuildManager::ConfirmPlacement()
{
	COSM_ARCH_SCOPE_CAT(TEXT("ConfirmPlacement"), TEXT("Colony"));
	FCosmPerfDurationScope PerfScope(GetColonyPerfMetrics().PlacementMs);
	if (!Ghost || !bGhostValid || !ActiveDef)
	{
		CosmPerf::AddCounter(GetColonyPerfMetrics().PlacementFailedCount);
		return false;
	}

	UCosmColonySubsystem* Colony = GetWorld()
		? GetWorld()->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	const ACosmPlanetActor* Planet = Colony ? Colony->FindPlanet(Ghost->GetAnchorBody()) : nullptr;
	const FGuid BuildingId = FGuid::NewGuid();
	if (Colony && Planet && Ghost->GetTileId().IsValid())
	{
		FName ColonyId;
		FString Error;
		if (!Colony->SubmitBuildingPlacement(
			Planet, Ghost->GetTileId().CellIndex, BuildingId, *ActiveDef, ColonyId, Error))
		{
			CosmPerf::AddCounter(GetColonyPerfMetrics().PlacementFailedCount);
			UE_LOG(LogTemp, Warning, TEXT("Colony placement rejected: %s"), *Error);
			return false;
		}
		if (!ActiveDef->bFoundsColony && !ColonyId.IsNone())
		{
			Colony->RecordDelegationVerification(
				Colony->GetBodyName(Planet), ECosmDelegationDomain::Construction, ColonyId, BuildingId);
		}
	}

	Ghost->ConfirmPlacement(BuildingId);
	PlacedBuildings.Add(Ghost);
	if (Colony && Planet)
	{
		Colony->RegisterBuilding(*Ghost, Colony->GetBodyName(Planet));
	}

	if (UCosmosEventBusSubsystem* Bus = GetWorld() ? GetWorld()->GetSubsystem<UCosmosEventBusSubsystem>() : nullptr)
	{
		Bus->PublishSimple(
			ECosmEventChannels::BuildingPlaced,
			GetWorld()->GetSubsystem<UCosmOriginSubsystem>()
				? GetWorld()->GetSubsystem<UCosmOriginSubsystem>()->ToUniverseM(Ghost->GetActorLocation())
				: FVector::ZeroVector,
			0.0, 0);
	}

	// Chain a fresh ghost so placing stays fluid.
	SpawnGhost();
	CosmPerf::AddCounter(GetColonyPerfMetrics().PlacementCount);
	CosmPerf::SetGauge(GetColonyPerfMetrics().BuildingCount, PlacedBuildings.Num());
	return true;
}

void UCosmBuildManager::RegisterBuilding(ACosmConstructionSite* Building)
{
	if (Building && !PlacedBuildings.Contains(Building))
	{
		PlacedBuildings.Add(Building);
		if (UCosmColonySubsystem* Colony = GetWorld()
			? GetWorld()->GetSubsystem<UCosmColonySubsystem>() : nullptr)
		{
			if (const ACosmPlanetActor* Planet =
				Colony->FindPlanet(Building->GetAnchorBody()))
			{
				Colony->RegisterBuilding(*Building, Colony->GetBodyName(Planet));
			}
		}
	}
}

void UCosmBuildManager::GetNetworkFlows(TMap<FName, double>& OutProduction, TMap<FName, double>& OutConsumption) const
{
	OutProduction.Reset();
	OutConsumption.Reset();

	for (const TObjectPtr<ACosmConstructionSite>& Site : PlacedBuildings)
	{
		if (!Site || !Site->BuildingDef || Site->State != EConstructionState::Active)
		{
			continue;
		}
		for (const TPair<FName, double>& P : Site->BuildingDef->ProductionPerSec)
		{
			OutProduction.FindOrAdd(P.Key) += P.Value;
		}
		for (const TPair<FName, double>& C : Site->BuildingDef->ConsumptionPerSec)
		{
			OutConsumption.FindOrAdd(C.Key) += C.Value;
		}
	}
}

void UCosmBuildManager::ReplaceBuildings(TArray<TObjectPtr<ACosmConstructionSite>>&& Buildings)
{
	CancelPlaceMode();
	if (UCosmColonySubsystem* Colony = GetWorld()
		? GetWorld()->GetSubsystem<UCosmColonySubsystem>() : nullptr)
	{
		Colony->ClearBuildingRuntimes();
	}
	for (ACosmConstructionSite* Site : PlacedBuildings)
	{
		if (IsValid(Site))
		{
			Site->Destroy();
		}
	}
	PlacedBuildings = MoveTemp(Buildings);
}
