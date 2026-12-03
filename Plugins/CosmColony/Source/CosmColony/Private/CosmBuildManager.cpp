#include "CosmBuildManager.h"

#include "CosmArchTrace.h"

#include "Engine/World.h"
#include "Engine/Engine.h"
#include "CosmConstructionSite.h"
#include "CosmOriginSubsystem.h"
#include "CosmosEventBus.h"
#include "Stats/Stats.h"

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
	Super::Tick(DeltaTime);
	PlacedBuildings.RemoveAll([](const auto& Site) { return !IsValid(Site.Get()); });
	for (ACosmConstructionSite* Site : PlacedBuildings)
	{
		Site->AdvanceConstruction(DeltaTime);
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
		GEngine->AddOnScreenDebugMessage(
			3, 0.0f, FColor::Green,
			FString::Printf(TEXT("COLONY  buildings: %d  %s"), PlacedBuildings.Num(), *Flows));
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

UBuildingDefinition* UCosmBuildManager::CreateStockBuilding(UObject* Outer)
{
	UBuildingDefinition* Definition = NewObject<UBuildingDefinition>(Outer);
	Definition->BuildingId = TEXT("Habitat");
	Definition->DisplayName = NSLOCTEXT("Cosm", "Habitat", "Habitat");
	Definition->FootprintM = FVector(8.0, 8.0, 6.0);
	Definition->MaxSlopeDeg = 35.0;
	Definition->MinSpacingM = 12.0;
	Definition->ProductionPerSec.Add(TEXT("Power"), 5.0);
	Definition->ProductionPerSec.Add(TEXT("Air"), 0.1);
	Definition->ConsumptionPerSec.Add(TEXT("Water"), 0.01);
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
	Ghost->SetActorLocation(Hit.ImpactPoint + Hit.ImpactNormal * 50.0);
	Ghost->SetSurfaceAnchor(Surface.Body, Surface.BodyRelativeM + Hit.ImpactNormal * 0.5);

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

	bGhostValid = bValid;
}

bool UCosmBuildManager::ConfirmPlacement()
{
	COSM_ARCH_SCOPE_CAT(TEXT("ConfirmPlacement"), TEXT("Colony"));
	if (!Ghost || !bGhostValid || !ActiveDef)
	{
		return false;
	}

	Ghost->ConfirmPlacement();
	PlacedBuildings.Add(Ghost);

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
	return true;
}

void UCosmBuildManager::RegisterBuilding(ACosmConstructionSite* Building)
{
	if (Building && !PlacedBuildings.Contains(Building))
	{
		PlacedBuildings.Add(Building);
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
	for (ACosmConstructionSite* Site : PlacedBuildings)
	{
		if (IsValid(Site))
		{
			Site->Destroy();
		}
	}
	PlacedBuildings = MoveTemp(Buildings);
}
