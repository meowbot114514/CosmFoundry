#include "CosmSurfaceFlyer.h"

#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"

#include "CosmLocalMapActor.h"
#include "CosmPlanetVisual.h"
#include "CosmVesselAssembler.h"

ACosmSurfaceFlyer::ACosmSurfaceFlyer()
{
	PrimaryActorTick.bCanEverTick = true;

	bUseControllerRotationPitch = true;
	bUseControllerRotationYaw = true;
	bUseControllerRotationRoll = true;

	Tags.Add(TEXT("CosmSurfaceVessel"));

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	BodyMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BodyMesh"));
	BodyMesh->SetupAttachment(SceneRoot);
	BodyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BodyMesh->SetGenerateOverlapEvents(false);
	BodyMesh->SetCastShadow(true);
	// Engine cube is 1 m; a flat 4 x 2 x 0.5 m survey craft below the cockpit.
	BodyMesh->SetRelativeScale3D(FVector(4.0, 2.0, 0.5));
	BodyMesh->SetRelativeLocation(FVector(0.0, 0.0, -150.0));

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(SceneRoot);
	Camera->bUsePawnControlRotation = false;
	Camera->SetRelativeLocation(FVector(-2500.0, 0.0, 800.0));
	Camera->SetRelativeRotation(FRotator(-10.0, 0.0, 0.0));
	Camera->SetFieldOfView(70.0f);

	UPointLightComponent* FillLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("AircraftFillLight"));
	FillLight->SetupAttachment(Camera);
	FillLight->SetIntensity(1000000.0f);
	FillLight->SetAttenuationRadius(12000.0f);
	FillLight->SetCastShadows(false);
	FillLight->SetLightColor(FLinearColor(1.0f, 0.96f, 0.90f));
}

void ACosmSurfaceFlyer::BeginPlay()
{
	Super::BeginPlay();

	if (!Design)
	{
		Design = CosmVesselAssembler::CreateDemoAircraft(this);
	}
	if (Design)
	{
		BuildDesign();
		return;
	}

	if (BodyMesh)
	{
		if (UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")))
		{
			BodyMesh->SetStaticMesh(Mesh);
		}
		if (UMaterialInterface* Material = CosmPlanetVisual::ResolveUnlitVertexColorMaterial())
		{
			BodyMesh->SetMaterial(0, Material);
		}
	}
}

void ACosmSurfaceFlyer::BuildDesign()
{
	if (!Design || !SceneRoot)
	{
		return;
	}

	if (BodyMesh)
	{
		BodyMesh->SetVisibility(false, false);
	}

	TArray<UStaticMeshComponent*> NewMeshes;
	TArray<int32> NewStages;
	CosmVesselAssembler::BuildPartVisuals(
		this, SceneRoot, *Design, 0, NewMeshes, NewStages);
	for (UStaticMeshComponent* Mesh : NewMeshes)
	{
		PartMeshes.Add(Mesh);
	}

	Stats = CosmVesselAssembler::ComputeStats(*Design, 0);
	if (Stats.WingAreaM2 > 0.0)
	{
		FlySpeedMps = FMath::Clamp(60.0 + Stats.WingAreaM2 * 1.2, 60.0, 220.0);
	}
}

void ACosmSurfaceFlyer::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	PlayerInputComponent->Priority = 1;

	PlayerInputComponent->BindAxis(TEXT("MoveForward"), this, &ACosmSurfaceFlyer::InputForward);
	PlayerInputComponent->BindAxis(TEXT("MoveRight"), this, &ACosmSurfaceFlyer::InputRight);
	PlayerInputComponent->BindAxis(TEXT("MoveUp"), this, &ACosmSurfaceFlyer::InputUp);
}

void ACosmSurfaceFlyer::InputForward(float Value)
{
	ForwardInput = Value;
}

void ACosmSurfaceFlyer::InputRight(float Value)
{
	RightInput = Value;
}

void ACosmSurfaceFlyer::InputUp(float Value)
{
	UpInput = Value;
}

void ACosmSurfaceFlyer::ScaleSpeed(double Factor)
{
	FlySpeedMps = FMath::Clamp(FlySpeedMps * Factor, 5.0, 2000.0);
}

void ACosmSurfaceFlyer::SetVirtualInputs(float Forward, float Right, float Up)
{
	VirtualForward = FMath::Clamp(Forward, -1.0f, 1.0f);
	VirtualRight = FMath::Clamp(Right, -1.0f, 1.0f);
	VirtualUp = FMath::Clamp(Up, -1.0f, 1.0f);
}

ACosmLocalMapActor* ACosmSurfaceFlyer::ResolveMap()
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

void ACosmSurfaceFlyer::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!IsPlayerControlled())
	{
		return;
	}

	ACosmLocalMapActor* Map = ResolveMap();
	if (!Map)
	{
		return;
	}

	const FRotator ControlRot = GetControlRotation();
	const FRotationMatrix Rot(ControlRot);
	FVector Move =
		Rot.GetUnitAxis(EAxis::X) * (ForwardInput + VirtualForward) +
		Rot.GetUnitAxis(EAxis::Y) * (RightInput + VirtualRight) +
		Rot.GetUnitAxis(EAxis::Z) * (UpInput + VirtualUp);
	if (Move.SizeSquared() > 1.0)
	{
		Move.Normalize();
	}

	FVector NewWorldCm = GetActorLocation() + Move * (FlySpeedMps * 100.0 * DeltaSeconds);
	FVector NewLocal = Map->WorldCmToLocal(NewWorldCm);

	const double MinZM = Map->GetGroundZLocal(NewLocal.X, NewLocal.Y) + MinClearanceM;
	const double MaxZM = MinZM + MaxAltitudeAboveGroundM;
	NewLocal.Z = FMath::Clamp(NewLocal.Z, MinZM, MaxZM);

	SetActorLocation(Map->LocalToWorldCm(NewLocal.X, NewLocal.Y, NewLocal.Z));

	if (GEngine)
	{
		const double AGL = NewLocal.Z - Map->GetGroundZLocal(NewLocal.X, NewLocal.Y);
		GEngine->AddOnScreenDebugMessage(
			2, 0.0f, FColor(200, 220, 255),
			FString::Printf(
				TEXT("AIRCRAFT  %s [%s]  agl %.0f m  speed %.0f m/s  LOD %s high %.0f m / low %.1f km  chunks %d"),
				*Map->GetPlanetName(), *Map->GetBiomeName(), AGL, FlySpeedMps,
				*Map->GetObserverModeName(), Map->GetHighDetailRadiusM(),
				Map->GetLowDetailRadiusM() / 1000.0, Map->GetHighChunkCount()));

		GEngine->AddOnScreenDebugMessage(
			3, 0.0f, FColor(210, 200, 150),
			FString::Printf(
				TEXT("DESIGN  mass %.0f kg  wing %.1f m2  lift-area %.1f  thrust %.0f kN"),
				Stats.WetMassKg, Stats.WingAreaM2, Stats.LiftCoefficient,
				Stats.MaxThrustN / 1000.0));

		GEngine->AddOnScreenDebugMessage(
			1, 0.0f, FColor(180, 195, 215),
			TEXT("[WASD] fly   [Q/E] down/up   [Hold LMB/RMB] look   [= / -] speed   [V/R] board rocket   [F] return to orbit"));
	}
}
