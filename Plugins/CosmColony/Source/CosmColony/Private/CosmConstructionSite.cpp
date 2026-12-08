#include "CosmConstructionSite.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

ACosmConstructionSite::ACosmConstructionSite()
{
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
		PersistentId = FGuid::NewGuid();
		State = BuildingDef->BuildTimeSec > 0.0 ? EConstructionState::Constructing : EConstructionState::Active;
		SetActorEnableCollision(State == EConstructionState::Active);
	}
}

EConstructionState ACosmConstructionSite::ConfirmPlacement(const FGuid& InPersistentId)
{
	if (State != EConstructionState::Ghost)
	{
		return State;
	}

	SetActorEnableCollision(true);
	PersistentId = InPersistentId.IsValid() ? InPersistentId : FGuid::NewGuid();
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

void ACosmConstructionSite::AdvanceConstruction(double RealDeltaSec)
{
	if (State == EConstructionState::Constructing && BuildingDef)
	{
		BuildProgressSec = FMath::Min(BuildProgressSec + RealDeltaSec, BuildingDef->BuildTimeSec);
		if (BuildProgressSec >= BuildingDef->BuildTimeSec)
		{
			State = EConstructionState::Active;
			SetActorEnableCollision(true);
		}
	}
}

void ACosmConstructionSite::SetSurfaceAnchor(FCosmBodyHandle Body, const FVector& PositionM)
{
	AnchorBody = Body;
	AnchorPositionM = PositionM;
}

void ACosmConstructionSite::RestoreProgress(const FGuid& Id, double ProgressSec)
{
	PersistentId = Id;
	BuildProgressSec = 0.0;
	AdvanceConstruction(ProgressSec);
}

void ACosmConstructionSite::SetTile(
	const FCosmTileId& InTileId, const FCosmTileAttributes& InAttributes)
{
	TileId = InTileId;
	TileAttributes = InAttributes;
}
