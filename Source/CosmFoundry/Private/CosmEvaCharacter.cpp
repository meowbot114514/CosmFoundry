#include "CosmEvaCharacter.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetVisual.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"

ACosmEvaCharacter::ACosmEvaCharacter()
{
	PrimaryActorTick.bCanEverTick = true;

	Tags.Add(TEXT("CosmOwned"));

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

	SuitLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("SuitLight"));
	SuitLight->SetupAttachment(Capsule);
	SuitLight->SetRelativeLocation(FVector(0.0, 0.0, 80.0));
	SuitLight->SetIntensity(350.0f);
	SuitLight->SetAttenuationRadius(1800.0f);
	SuitLight->SetLightColor(FLinearColor(1.0f, 0.94f, 0.84f));
	SuitLight->SetCastShadows(false);
}

void ACosmEvaCharacter::BeginPlay()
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

void ACosmEvaCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (IsPlayerControlled())
	{
		UpdateWalking(DeltaSeconds);
	}
}

void ACosmEvaCharacter::SetMoveInput(const FVector2D& Input)
{
	MoveInput = Input.GetClampedToMaxSize(1.0);
}

void ACosmEvaCharacter::RequestJump()
{
	if (bGrounded)
	{
		VerticalVelocityMps = JumpSpeedMps;
		bGrounded = false;
	}
}

void ACosmEvaCharacter::ScaleMoveSpeed(double Factor)
{
	MoveSpeedMps = FMath::Clamp(MoveSpeedMps * Factor, 1.0, 40.0);
}

FVector ACosmEvaCharacter::GetWalkDirection() const
{
	FVector Forward = FVector::VectorPlaneProject(GetControlRotation().Vector(), SurfaceUp).GetSafeNormal();
	if (Forward.IsNearlyZero())
	{
		Forward = SurfaceForward;
	}
	const FVector Right = FVector::CrossProduct(SurfaceUp, Forward);
	return (Forward * MoveInput.X + Right * MoveInput.Y)
		.GetClampedToMaxSize(1.0);
}

void ACosmEvaCharacter::AdvanceJump(double DeltaSeconds, double GravityMps2)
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

FVector ACosmEvaCharacter::GetCameraPositionWorldCm(const FVector& HeadWorldCm, const FVector& Up) const
{
	const FVector Look = GetControlRotation().Vector();
	const FVector Side = FVector::CrossProduct(Up, Look).GetSafeNormal();
	return HeadWorldCm - Look * (CameraDistanceM * 100.0)
		+ Side * (CameraSideM * 100.0) + Up * (CameraHeightM * 100.0);
}

bool ACosmEvaCharacter::InitializeSurface(
	ACosmPlanetActor& Planet, const FCosmBodyInfo& Body, const FVector& SpawnRelM)
{
	const UCosmOriginSubsystem* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
	FCosmSurfaceSample Surface;
	if (!Origin || !Planet.SampleSurface(Body.Handle, Body.UniverseTimeSec, SpawnRelM, Surface))
	{
		return false;
	}

	SurfacePlanet = &Planet;
	SurfaceBody = Body.Handle;
	SurfaceUp = Surface.GetRadialUp();
	const FVector Reference = FMath::Abs(SurfaceUp.Z) < 0.99 ? FVector::UpVector : FVector::RightVector;
	SurfaceForward = FVector::CrossProduct(Reference, SurfaceUp).GetSafeNormal();
	GroundRadiusM = Surface.DatumRadiusM + Surface.GetSurfaceHeightM();
	SetActorLocationAndRotation(
		Origin->ToWorldCm(Body.UniPosM + SurfaceUp * (GroundRadiusM + CapsuleHalfHeightM)),
		FRotationMatrix::MakeFromXZ(SurfaceForward, SurfaceUp).Rotator());
	return true;
}

ACosmPlanetActor* ACosmEvaCharacter::GetSurfacePlanet() const
{
	return SurfacePlanet.Get();
}

void ACosmEvaCharacter::UpdateWalking(float DeltaSeconds)
{
	const ACosmPlanetActor* Planet = GetSurfacePlanet();
	const UCosmOrbitSubsystem* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmOriginSubsystem* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
	FCosmBodyInfo Body;
	if (!Planet || !Origin || !Orbit || !Orbit->GetBodyInfo(SurfaceBody, Body))
	{
		return;
	}

	const FVector Walk = GetWalkDirection();
	const FVector GroundRelM = SurfaceUp * GroundRadiusM + Walk * (MoveSpeedMps * DeltaSeconds);
	FCosmSurfaceSample Surface;
	if (!Planet->SampleSurface(SurfaceBody, Body.UniverseTimeSec, GroundRelM, Surface))
	{
		return;
	}

	SurfaceUp = Surface.GetRadialUp();
	SurfaceForward = FVector::VectorPlaneProject(SurfaceForward, SurfaceUp).GetSafeNormal();
	GroundRadiusM = Surface.DatumRadiusM + Surface.GetSurfaceHeightM();
	AdvanceJump(DeltaSeconds, Body.GM / FMath::Square(GroundRadiusM));
	const FVector GroundUniM = Body.UniPosM + SurfaceUp * GroundRadiusM;
	const FVector Facing = Walk.IsNearlyZero() ? GetActorForwardVector() : Walk;
	SetActorLocationAndRotation(
		Origin->ToWorldCm(GroundUniM + SurfaceUp * (CapsuleHalfHeightM + VerticalOffsetM)),
		FRotationMatrix::MakeFromZX(SurfaceUp, Facing).Rotator());
	Origin->SetSurfaceClearanceM(VerticalOffsetM);

	const FVector HeadWorldCm = Origin->ToWorldCm(GroundUniM + SurfaceUp * (EyeHeightM + VerticalOffsetM));
	FVector CameraWorldCm = GetCameraPositionWorldCm(HeadWorldCm, SurfaceUp);
	const FVector CameraRelM = Origin->ToUniverseM(CameraWorldCm) - Body.UniPosM;
	FCosmSurfaceSample CameraSurface;
	if (Planet->SampleSurface(SurfaceBody, Body.UniverseTimeSec, CameraRelM, CameraSurface))
	{
		const double CameraMinRadiusM = CameraSurface.DatumRadiusM + CameraSurface.GetSurfaceHeightM() + 0.45;
		if (CameraRelM.SizeSquared() < FMath::Square(CameraMinRadiusM))
		{
			CameraWorldCm = Origin->ToWorldCm(Body.UniPosM + CameraSurface.GetRadialUp() * CameraMinRadiusM);
		}
	}
	Camera->SetWorldLocationAndRotation(CameraWorldCm,
		FRotationMatrix::MakeFromXZ(GetControlRotation().Vector(), SurfaceUp).Rotator());
}
