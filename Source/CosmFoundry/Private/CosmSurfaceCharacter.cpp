#include "CosmSurfaceCharacter.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"

#include "CosmLocalMapActor.h"
#include "CosmPlanetVisual.h"

namespace
{
	FString TerrainDisplayName(ECosmLocalTerrain Terrain)
	{
		switch (Terrain)
		{
		case ECosmLocalTerrain::Water: return TEXT("water");
		case ECosmLocalTerrain::Sand: return TEXT("sand");
		case ECosmLocalTerrain::Soil: return TEXT("soil");
		case ECosmLocalTerrain::Grass: return TEXT("grass");
		case ECosmLocalTerrain::Forest: return TEXT("forest");
		case ECosmLocalTerrain::Rock: return TEXT("rock");
		case ECosmLocalTerrain::Snow: return TEXT("snow");
		default: return TEXT("unknown");
		}
	}
}

ACosmSurfaceCharacter::ACosmSurfaceCharacter()
{
	PrimaryActorTick.bCanEverTick = true;

	Tags.Add(TEXT("CosmSurfaceEva"));

	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	Capsule = CreateDefaultSubobject<UCapsuleComponent>(TEXT("Capsule"));
	Capsule->InitCapsuleSize(35.0f, 90.0f);
	Capsule->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetRootComponent(Capsule);

	BodyMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	BodyMesh->SetupAttachment(Capsule);
	BodyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BodyMesh->SetGenerateOverlapEvents(false);
	BodyMesh->SetCastShadow(true);
	// Engine cylinder is 100 cm tall; scale to a ~1.8 m body.
	BodyMesh->SetRelativeScale3D(FVector(0.6, 0.6, 1.8));

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Capsule);
	Camera->bUsePawnControlRotation = false;

	// Suit lamp: shared-world EVA can land on the night side of an airless
	// moon, where the star light is grazing/absent. Enabled only for the
	// in-space EVA path so the legacy lit surface map keeps its look.
	SuitLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("SuitLight"));
	SuitLight->SetupAttachment(Capsule);
	SuitLight->SetRelativeLocation(FVector(0.0, 0.0, 80.0));
	// A helmet lamp, not a floodlight: the old 3500/50 m value lit the whole
	// night-side landing site even when the local sun was below the horizon.
	SuitLight->SetIntensity(350.0f);
	SuitLight->SetAttenuationRadius(1800.0f);
	SuitLight->SetLightColor(FLinearColor(1.0f, 0.94f, 0.84f));
	SuitLight->SetCastShadows(false);
	SuitLight->SetVisibility(false);
}

void ACosmSurfaceCharacter::BeginPlay()
{
	Super::BeginPlay();

	if (Capsule)
	{
		Capsule->InitCapsuleSize(35.0f, static_cast<float>(CapsuleHalfHeightM * 100.0));
	}

	if (BodyMesh)
	{
		if (UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")))
		{
			BodyMesh->SetStaticMesh(Mesh);
		}
		if (UMaterialInterface* Material = CosmPlanetVisual::ResolveUnlitVertexColorMaterial())
		{
			BodyMesh->SetMaterial(0, Material);
		}
	}
}

void ACosmSurfaceCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	PlayerInputComponent->BindAxis(TEXT("MoveForward"), this, &ACosmSurfaceCharacter::InputForward);
	PlayerInputComponent->BindAxis(TEXT("MoveRight"), this, &ACosmSurfaceCharacter::InputRight);
	PlayerInputComponent->BindAction(TEXT("Jump"), IE_Pressed, this, &ACosmSurfaceCharacter::InputJump);
}

void ACosmSurfaceCharacter::InputForward(float Value)
{
	ForwardInput = Value;
}

void ACosmSurfaceCharacter::InputRight(float Value)
{
	RightInput = Value;
}

void ACosmSurfaceCharacter::InputJump()
{
	if (bGrounded)
	{
		VerticalVelocityMps = JumpSpeedMps;
		bGrounded = false;
	}
}

void ACosmSurfaceCharacter::ScaleMoveSpeed(double Factor)
{
	MoveSpeedMps = FMath::Clamp(MoveSpeedMps * Factor, 1.0, 40.0);
}

void ACosmSurfaceCharacter::SetVirtualMoveInput(float Forward, float Right)
{
	VirtualForward = FMath::Clamp(Forward, -1.0f, 1.0f);
	VirtualRight = FMath::Clamp(Right, -1.0f, 1.0f);
}

void ACosmSurfaceCharacter::RequestJump()
{
	InputJump();
}

ACosmLocalMapActor* ACosmSurfaceCharacter::ResolveMap()
{
	if (MapActor.IsValid())
	{
		return MapActor.Get();
	}

	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ACosmLocalMapActor> It(World); It; ++It)
		{
			MapActor = *It;
			return MapActor.Get();
		}
	}
	return nullptr;
}

void ACosmSurfaceCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// The character stays put while the player is in the aircraft.
	if (IsPlayerControlled())
	{
		UpdateWalking(DeltaSeconds);
	}
}

FVector ACosmSurfaceCharacter::GetWalkDirection(const FVector& Up, const FVector& FallbackForward) const
{
	FVector Forward = FVector::VectorPlaneProject(GetControlRotation().Vector(), Up).GetSafeNormal();
	if (Forward.IsNearlyZero())
	{
		Forward = FallbackForward;
	}
	const FVector Right = FVector::CrossProduct(Up, Forward);
	return (Forward * (ForwardInput + VirtualForward) + Right * (RightInput + VirtualRight))
		.GetClampedToMaxSize(1.0);
}

void ACosmSurfaceCharacter::AdvanceJump(double DeltaSeconds, double GravityMps2)
{
	if (!bGrounded || VerticalOffsetM > 0.0)
	{
		VerticalVelocityMps -= GravityMps2 * DeltaSeconds;
		VerticalOffsetM += VerticalVelocityMps * DeltaSeconds;
		if (VerticalOffsetM <= 0.0)
		{
			VerticalOffsetM = 0.0;
			VerticalVelocityMps = 0.0;
			bGrounded = true;
		}
	}
}

FVector ACosmSurfaceCharacter::GetCameraPositionWorldCm(const FVector& HeadWorldCm, const FVector& Up) const
{
	const FVector Look = GetControlRotation().Vector();
	const FVector Side = FVector::CrossProduct(Up, Look).GetSafeNormal();
	return HeadWorldCm - Look * (CameraDistanceM * 100.0)
		+ Side * (CameraSideM * 100.0) + Up * (CameraHeightM * 100.0);
}

void ACosmSurfaceCharacter::UpdateWalking(float DeltaSeconds)
{
	ACosmLocalMapActor* Map = ResolveMap();
	if (!Map)
	{
		return;
	}

	const FVector LocalUp = Map->GetActorUpVector();
	const FVector LocalEast = Map->GetActorForwardVector();
	const FVector LocalNorth = Map->GetActorRightVector();

	// Authoritative local position. Reading it back from the world every frame
	// breaks during a floating-origin rebase: a one-frame mismatch of the map
	// anchor can turn into a huge local coordinate and the character runs away
	// from the tile.
	if (!bLocalPositionValid)
	{
		const FVector CurrentLocal = Map->WorldCmToLocal(GetActorLocation());
		LocalXM = CurrentLocal.X;
		LocalYM = CurrentLocal.Y;
		bLocalPositionValid = true;
	}
	double LocalX = LocalXM;
	double LocalY = LocalYM;

	const FVector DesiredMove = GetWalkDirection(LocalUp, LocalEast);
	if (!DesiredMove.IsNearlyZero())
	{
		LocalX += FVector::DotProduct(DesiredMove, LocalEast)
			* MoveSpeedMps * DeltaSeconds;
		LocalY += FVector::DotProduct(DesiredMove, LocalNorth)
			* MoveSpeedMps * DeltaSeconds;
		SetActorRotation(
			FRotationMatrix::MakeFromXZ(DesiredMove, LocalUp).Rotator());
	}

	const double WalkHeightM = Map->GetGroundZLocal(LocalX, LocalY);
	AdvanceJump(DeltaSeconds, Map->GetGravityMps2());

	const double ActorHeightM = WalkHeightM + CapsuleHalfHeightM + VerticalOffsetM;
	LocalXM = LocalX;
	LocalYM = LocalY;
	SetActorLocation(Map->LocalToWorldCm(LocalX, LocalY, ActorHeightM));

	const FVector HeadWorldCm = Map->LocalToWorldCm(
		LocalX, LocalY, WalkHeightM + EyeHeightM + VerticalOffsetM);
	FVector CameraWorldCm = GetCameraPositionWorldCm(HeadWorldCm, LocalUp);

	const FVector CameraLocal = Map->WorldCmToLocal(CameraWorldCm);
	const double CameraGroundM = Map->GetGroundZLocal(CameraLocal.X, CameraLocal.Y);
	const double CameraMinZM = CameraGroundM + 0.45;
	if (CameraLocal.Z < CameraMinZM)
	{
		CameraWorldCm = Map->LocalToWorldCm(CameraLocal.X, CameraLocal.Y, CameraMinZM);
	}
	Camera->SetWorldLocationAndRotation(
		CameraWorldCm,
		FRotationMatrix::MakeFromXZ(GetControlRotation().Vector(), LocalUp).Rotator());

	int32 TileX = 0;
	int32 TileY = 0;
	FCosmLocalTile Tile;
	FString TerrainName = TEXT("?");
	FString ResourceName = TEXT("-");
	if (Map->GetTileAtLocal(LocalX, LocalY, TileX, TileY, Tile))
	{
		TerrainName = TerrainDisplayName(Tile.Terrain);
		if (!Tile.Resource.IsNone())
		{
			ResourceName = Tile.Resource.ToString();
		}
	}

	UpdateDebugHud(TileX, TileY, TerrainName, ResourceName, WalkHeightM,
		Tile.SoilDepthM, Tile.Bedrock, Tile.Rockiness);
}

void ACosmSurfaceCharacter::UpdateDebugHud(
	int32 TileX,
	int32 TileY,
	const FString& TerrainName,
	const FString& ResourceName,
	double ElevationM,
	double SoilDepthM,
	const FName& Bedrock,
	double Rockiness)
{
	if (!GEngine)
	{
		return;
	}

	const ACosmLocalMapActor* Map = MapActor.Get();
	const FString PlanetName = Map ? Map->GetPlanetName() : FString(TEXT("-"));
	const FString BiomeName = Map ? Map->GetBiomeName() : FString(TEXT("-"));
	const double Gravity = Map ? Map->GetGravityMps2() : 9.81;

	GEngine->AddOnScreenDebugMessage(
		2, 0.0f, FColor(205, 230, 205),
		FString::Printf(
			TEXT("SURFACE  %s  [%s]  tile %d,%d  map %s  %s  res: %s  elev %.1f m  g %.2f  speed %.0f m/s"),
			*PlanetName, *BiomeName, TileX, TileY,
			Map ? *Map->GetTileName() : TEXT("-"),
			*TerrainName, *ResourceName,
			ElevationM, Gravity, MoveSpeedMps));

	if (Map)
	{
		GEngine->AddOnScreenDebugMessage(
			3, 0.0f, FColor(165, 200, 230),
			FString::Printf(
				TEXT("LOD %s  high %.0f m / low %.1f km  highChunks %d  lodTris %d  [V] aircraft"),
				*Map->GetObserverModeName(), Map->GetHighDetailRadiusM(),
				Map->GetLowDetailRadiusM() / 1000.0, Map->GetHighChunkCount(),
				Map->GetLowTriangleCount()));
	}

	const FString BedrockName = Bedrock.IsNone()
		? FString(TEXT("-")) : Bedrock.ToString();
	GEngine->AddOnScreenDebugMessage(
		4, 0.0f, FColor(215, 195, 160),
		FString::Printf(
			TEXT("SOIL  depth %.2f m  bedrock %s  exposed %.0f%%"),
			SoilDepthM, *BedrockName, FMath::Clamp(Rockiness, 0.0, 1.0) * 100.0));

	GEngine->AddOnScreenDebugMessage(
		1, 0.0f, FColor(185, 195, 205),
		TEXT("[WASD] walk   [SPACE] jump   [Hold LMB/RMB] look   [= / -] speed   [V] aircraft   [F] return to orbit"));
}
