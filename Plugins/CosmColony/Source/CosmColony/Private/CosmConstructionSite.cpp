#include "CosmConstructionSite.h"

#include "Components/StaticMeshComponent.h"
#include "CosmColonySubsystem.h"
#include "CosmPlanetActor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"

ACosmConstructionSite::ACosmConstructionSite()
{
	MeshComp = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
	SetRootComponent(MeshComp);
	MeshComp->SetMobility(EComponentMobility::Movable);
	// A building is anchored to a body, not to world space: it has to be moved
	// whenever the body under it moves or turns.
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
}

void ACosmConstructionSite::BeginPlay()
{
	Super::BeginPlay();
	SyncToAnchor();
}

void ACosmConstructionSite::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	SyncToAnchor();
}

void ACosmConstructionSite::SyncToAnchor()
{
	if (!AnchorBody.IsValid())
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	const ACosmPlanetActor* Planet = Colony ? Colony->FindPlanet(AnchorBody) : nullptr;
	if (!Planet)
	{
		return;
	}
	// The anchor is body-fixed and the planet actor already carries the body's
	// position and spin, so its transform is the whole conversion.
	const FVector WorldCm = Planet->GetActorTransform().TransformPosition(AnchorPositionM * 100.0);
	if (!GetActorLocation().Equals(WorldCm, 0.1))
	{
		SetActorLocation(WorldCm, false, nullptr, ETeleportType::TeleportPhysics);
	}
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
