#include "CosmPlanetSceneSubsystem.h"

#include "CosmBuildManager.h"
#include "CosmColonySubsystem.h"
#include "CosmConstructionSite.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"

void UCosmPlanetSceneSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UCosmOrbitSubsystem* Orbit = Collection.InitializeDependency<UCosmOrbitSubsystem>();
	Orbit->OnEphemerisUpdated().AddUObject(this, &UCosmPlanetSceneSubsystem::SyncPlanetPositions);
}

void UCosmPlanetSceneSubsystem::Deinitialize()
{
	if (UCosmOrbitSubsystem* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>())
	{
		Orbit->OnEphemerisUpdated().RemoveAll(this);
	}
	Planets.Reset();
	Super::Deinitialize();
}

void UCosmPlanetSceneSubsystem::BindPlanet(FCosmBodyHandle Body, ACosmPlanetActor& Planet)
{
	Planets.Add(Body.Handle, &Planet);
	if (UCosmColonySubsystem* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>())
	{
		Colony->RegisterPlanet(Body, Planet);
	}
}

ACosmPlanetActor* UCosmPlanetSceneSubsystem::FindPlanet(const UWorld* World, FCosmBodyHandle Body)
{
	const UCosmPlanetSceneSubsystem* Scene = World ? World->GetSubsystem<UCosmPlanetSceneSubsystem>() : nullptr;
	const TWeakObjectPtr<ACosmPlanetActor>* Planet = Scene ? Scene->Planets.Find(Body.Handle) : nullptr;
	return Planet ? Planet->Get() : nullptr;
}

bool UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(
	const UWorld& World, const FVector& PointWorldCm, FCosmSurfaceSample& OutSample)
{
	const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
	const UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
	const FVector PointUniM = Origin->ToUniverseM(PointWorldCm);
	const FCosmBodyHandle Body = Orbit->FindSOIBody(PointUniM);
	const ACosmPlanetActor* Planet = FindPlanet(&World, Body);
	FCosmBodyInfo Info;
	return Planet && Orbit->GetBodyInfo(Body, Info)
		&& Planet->SampleSurface(Body, Info.UniverseTimeSec, PointUniM - Info.UniPosM, OutSample);
}

void UCosmPlanetSceneSubsystem::SyncPlanetPositions()
{
	const UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	for (const auto& Entry : Planets)
	{
		FVector Position;
		if (ACosmPlanetActor* Planet = Entry.Value.Get())
		{
			if (Orbit->GetBodyPosition(FCosmBodyHandle{Entry.Key}, Position))
			{
				Planet->SetUniversePosMeters(Position);
			}
		}
	}
	const UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	const UCosmBuildManager* Build = World->GetSubsystem<UCosmBuildManager>();
	for (ACosmConstructionSite* Site : Build->GetPlacedBuildings())
	{
		FVector BodyCentre;
		if (IsValid(Site) && Orbit->GetBodyPosition(Site->GetAnchorBody(), BodyCentre))
		{
			Site->SetActorLocation(Origin->ToWorldCm(BodyCentre + Site->GetAnchorPositionM()));
		}
	}
}
