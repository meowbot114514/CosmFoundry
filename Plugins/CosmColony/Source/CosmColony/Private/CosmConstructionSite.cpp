#include "CosmConstructionSite.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

ACosmConstructionSite::ACosmConstructionSite()
{
	PrimaryActorTick.bCanEverTick = true;

	MeshComp = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
	SetRootComponent(MeshComp);
	MeshComp->SetMobility(EComponentMobility::Movable);
}

void ACosmConstructionSite::InitFromDefinition(UBuildingDefinition* InDef, bool bAsGhost)
{
	BuildingDef = InDef;
	if (!BuildingDef)
	{
		return;
	}

	// Content mesh if available, otherwise the engine cube as a placeholder.
	UStaticMesh* Mesh = BuildingDef->Mesh.LoadSynchronous();
	if (!Mesh)
	{
		Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	}
	if (Mesh)
	{
		MeshComp->SetStaticMesh(Mesh);
	}

	// Engine cube is 1 m; FootprintM is in meters.
	MeshComp->SetWorldScale3D(BuildingDef->FootprintM);

	if (bAsGhost)
	{
		State = EConstructionState::Ghost;
		SetActorEnableCollision(false);
	}
	else
	{
		State = BuildingDef->BuildTimeSec > 0.0 ? EConstructionState::Constructing : EConstructionState::Active;
		SetActorEnableCollision(State == EConstructionState::Active);
	}
}

EConstructionState ACosmConstructionSite::ConfirmPlacement()
{
	if (State != EConstructionState::Ghost)
	{
		return State;
	}

	SetActorEnableCollision(true);
	if (BuildingDef && BuildingDef->BuildTimeSec > 0.0)
	{
		State = EConstructionState::Constructing;
		BuildProgressSec = 0.0;
	}
	else
	{
		State = EConstructionState::Active;
	}
	return State;
}

void ACosmConstructionSite::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (State == EConstructionState::Constructing && BuildingDef)
	{
		BuildProgressSec += static_cast<double>(DeltaTime);
		if (BuildProgressSec >= BuildingDef->BuildTimeSec)
		{
			State = EConstructionState::Active;
			SetActorEnableCollision(true);
		}
	}
}
