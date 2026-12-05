#include "CosmEvaCharacter.h"

#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Components/PointLightComponent.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "Engine/World.h"

ACosmEvaCharacter::ACosmEvaCharacter()
{
	Tags.Add(TEXT("CosmOwned"));
	SuitLight->SetVisibility(true);
}

void ACosmEvaCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	// W/S, A/D and Space also have vessel bindings on the controller.
	PlayerInputComponent->Priority = 1;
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

	const FVector Walk = GetWalkDirection(SurfaceUp, SurfaceForward);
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
