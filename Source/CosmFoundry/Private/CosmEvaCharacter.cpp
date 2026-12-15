#include "CosmEvaCharacter.h"
#include "CosmFlightSurface.h"
#include "CosmVesselActor.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetVisual.h"
#include "CosmTimeSubsystem.h"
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
		if (bOrbital) { UpdateOrbital(); }
		else { UpdateWalking(DeltaSeconds); }
	}
}

void ACosmEvaCharacter::SetMoveInput(const FVector2D& Input)
{
	MoveInput = Input.GetClampedToMaxSize(1.0);
}

void ACosmEvaCharacter::RequestJump()
{
	if (!bOrbital && bGrounded)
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

FVector ACosmEvaCharacter::GetInitialCameraLook(const FCosmBodyInfo& Body, const AVessel& Ship) const
{
	FVector ShipRelM, ShipVelocityMps;
	if (!Ship.GetBodyRelativeState(Body.Handle, ShipRelM, ShipVelocityMps)) { return SurfaceForward; }
	const auto* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
	const FVector HullOffsetCm = Ship.GetStructureCenterWorldCm() - Ship.GetActorLocation();
	// The ship actor may already be drawn at a different ephemeris tick.
	const FVector TargetWorldCm = Origin->ToWorldCm(Body.UniPosM + ShipRelM) + HullOffsetCm;
	const FVector HeadRelM = Motion.PositionM + SurfaceUp * (EyeHeightM - CapsuleHalfHeightM);
	FVector Look = (TargetWorldCm - GetActorLocation()).GetSafeNormal();
	// The shoulder camera moves with its aim. Refine from the resulting position,
	// including surface clearance and obstacle clipping near the hatch.
	for (int32 Pass = 0; Pass < 6; ++Pass)
	{
		Look = (TargetWorldCm - ResolveCameraPositionWorldCm(Body, HeadRelM, Look)).GetSafeNormal();
	}
	return Look;
}

void ACosmEvaCharacter::SetPackInput(double Vertical, bool bBrake)
{
	PackVertical = FMath::Clamp(Vertical, -1.0, 1.0);
	bBrakeRequested = bBrake;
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

	EpochSec = Body.UniverseTimeSec;
	// The ground under the character turns with the body. Carry the body-relative
	// position (and the surface basis) by the body's rotation since the previous
	// step, so walking on a spinning planet stays put instead of sliding west.
	// With the planet-rotation switch off the actor quaternion never changes and
	// the delta is the identity.
	{
		const FQuat SpinNow = Planet->GetActorQuat();
		if (bHasSurfaceQuat)
		{
			const FQuat Delta = SpinNow * SurfaceQuat.Inverse();
			Motion.PositionM = Delta.RotateVector(Motion.PositionM);
			SurfaceUp = Delta.RotateVector(SurfaceUp);
			SurfaceForward = Delta.RotateVector(SurfaceForward);
		}
		SurfaceQuat = SpinNow;
		bHasSurfaceQuat = true;
	}
	GatherBarriers(Body);
	const FVector Walk = GetWalkDirection();
	const double RadiusM = Capsule->GetUnscaledCapsuleRadius() * 0.01;
	AdvanceJump(DeltaSeconds, Body.GM / FMath::Square(GroundRadiusM));
	FVector OffsetM = Walk * (MoveSpeedMps * DeltaSeconds);
	FCosmSurfaceSample Surface;
	for (int32 Attempt = 0; Attempt < 2; ++Attempt)
	{
		const FVector GroundRelM = SurfaceUp * GroundRadiusM + OffsetM;
		if (!CosmFlightSurface::SampleFloor(*Planet, SurfaceBody, EpochSec, GroundRelM, Surface)) { return; }
		const double FloorM = Surface.DatumRadiusM + Surface.GetSurfaceHeightM();
		const FVector Up = Surface.GetRadialUp();
		FVector EndM = Up * (FloorM + CapsuleHalfHeightM + VerticalOffsetM);
		const auto Hit = CosmEva::Sweep(Barriers, Motion.PositionM, EndM, SurfaceUp, RadiusM, CapsuleHalfHeightM);
		const double Support = Hit.Normal | Up;
		if (Support > 0.7 && VerticalVelocityMps <= 0.0)
		{
			// Keep lateral motion when landing on a low solid part. On walking
			// off its edge the ordinary jump integrator resumes the descent.
			const FVector ContactM = FMath::Lerp(Motion.PositionM, EndM, Hit.Fraction);
			EndM += Up * ((((ContactM - EndM) | Hit.Normal) + 0.001) / Support);
			if (!CosmEva::IsClear(Barriers, EndM, Up, RadiusM, CapsuleHalfHeightM)) { break; }
			VerticalOffsetM = FMath::Max(0.0, EndM.Size() - FloorM - CapsuleHalfHeightM);
			VerticalVelocityMps = 0.0;
			bGrounded = true;
		}
		if (Hit.Fraction >= 1.0 || (Support > 0.7 && bGrounded))
		{
			Motion.PositionM = EndM;
			SurfaceUp = Surface.GetRadialUp();
			GroundRadiusM = FloorM;
			break;
		}
		// Re-sample terrain along the slide instead of projecting the old ground height.
		const FVector Side = FVector::VectorPlaneProject(Hit.Normal, SurfaceUp).GetSafeNormal();
		if (!Side.IsNearlyZero()) { OffsetM = FVector::VectorPlaneProject(OffsetM, Side); }
		if ((Hit.Normal | SurfaceUp) < -0.5 && VerticalVelocityMps > 0.0)
		{
			VerticalOffsetM = FMath::Max(0.0, Motion.PositionM.Size() - GroundRadiusM - CapsuleHalfHeightM);
			VerticalVelocityMps = 0.0;
		}
	}

	SurfaceForward = FVector::VectorPlaneProject(SurfaceForward, SurfaceUp).GetSafeNormal();
	const FVector Facing = Walk.IsNearlyZero() ? GetActorForwardVector() : Walk;
	SetActorLocationAndRotation(
		Origin->ToWorldCm(Body.UniPosM + Motion.PositionM),
		FRotationMatrix::MakeFromZX(SurfaceUp, Facing).Rotator());
	Origin->SetSurfaceClearanceM(VerticalOffsetM);
	UpdateCamera(Body, Motion.PositionM + SurfaceUp * (EyeHeightM - CapsuleHalfHeightM));
}

void ACosmEvaCharacter::UpdateOrbital()
{
	const auto* Clock = GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
	const auto* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	auto* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
	FCosmBodyInfo Body;
	if (!Clock || !Origin || !Orbit || !Orbit->GetBodyInfoAtTime(SurfaceBody, Clock->GetUniverseTime(), Body)) { return; }

	const double Dt = Body.UniverseTimeSec - EpochSec;
	if (Dt > 0.0)
	{
		const FVector Forward = GetControlRotation().Vector();
		const FVector Right = (SurfaceUp ^ Forward).GetSafeNormal();
		constexpr double PackAccelerationMps2 = 2.0;
		FVector Thrust = (Forward * MoveInput.X + Right * MoveInput.Y + SurfaceUp * PackVertical)
			.GetClampedToMaxSize(1.0) * PackAccelerationMps2;
		CosmEva::FMotion Hatch;
		if (bBrakeRequested && SampleHatch(Hatch))
		{
			Thrust = ((Hatch.VelocityMps - Motion.VelocityMps) / Dt).GetClampedToMaxSize(PackAccelerationMps2);
		}
		const FVector StartM = Motion.PositionM;
		Motion.Advance(Dt, Body.GM, Thrust);
		EpochSec = Body.UniverseTimeSec;
		GatherBarriers(Body);
		const auto Hit = CosmEva::Sweep(Barriers, StartM, Motion.PositionM, SurfaceUp,
			Capsule->GetUnscaledCapsuleRadius() * 0.01, CapsuleHalfHeightM, Dt);
		if (Hit.Fraction < 1.0)
		{
			// Carry the suit along with the hull for the remainder of the step.
			Motion.PositionM = FMath::Lerp(StartM + Hit.ObstacleMps * Dt, Motion.PositionM, Hit.Fraction) + Hit.Normal * 0.001;
			const double InwardMps = (Motion.VelocityMps - Hit.ObstacleMps) | Hit.Normal;
			Motion.VelocityMps -= Hit.Normal * FMath::Min(0.0, InwardMps);
		}
		const FCosmBodyHandle Next = Orbit->FindSOIBodyAtTime(Body.UniPosM + Motion.PositionM, EpochSec);
		FCosmBodyInfo NextBody;
		if (Next != SurfaceBody && Orbit->GetBodyInfoAtTime(Next, EpochSec, NextBody))
		{
			Motion.ChangeParent(Body, NextBody);
			SurfaceBody = Next;
			Body = NextBody;
			GatherBarriers(Body);
		}
	}
	SetActorLocationAndRotation(Origin->ToWorldCm(Body.UniPosM + Motion.PositionM),
		FRotationMatrix::MakeFromZX(SurfaceUp, GetControlRotation().Vector()).Rotator());
	Origin->SetSurfaceClearanceM(FMath::Max(0.0, Motion.PositionM.Size() - Body.SurfaceRadiusM));
	UpdateCamera(Body, Motion.PositionM + SurfaceUp * (EyeHeightM - CapsuleHalfHeightM));
}

FVector ACosmEvaCharacter::ResolveCameraPositionWorldCm(
	const FCosmBodyInfo& Body, const FVector& HeadRelM, const FVector& Look) const
{
	const auto* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
	const ACosmPlanetActor* Planet = GetSurfacePlanet();
	const FVector HeadWorldCm = Origin->ToWorldCm(Body.UniPosM + HeadRelM);
	const FVector Side = FVector::CrossProduct(SurfaceUp, Look).GetSafeNormal();
	FVector CameraWorldCm = HeadWorldCm - Look * (CameraDistanceM * 100.0)
		+ Side * (CameraSideM * 100.0) + SurfaceUp * (CameraHeightM * 100.0);
	const FVector CameraRelM = Origin->ToUniverseM(CameraWorldCm) - Body.UniPosM;
	FCosmSurfaceSample CameraSurface;
	if (Planet && CosmFlightSurface::SampleFloor(*Planet, SurfaceBody, Body.UniverseTimeSec, CameraRelM, CameraSurface))
	{
		const double CameraMinRadiusM = CameraSurface.DatumRadiusM + CameraSurface.GetSurfaceHeightM() + 0.45;
		if (CameraRelM.SizeSquared() < FMath::Square(CameraMinRadiusM))
		{
			CameraWorldCm = Origin->ToWorldCm(Body.UniPosM + CameraSurface.GetRadialUp() * CameraMinRadiusM);
		}
	}
	const FVector DesiredM = Origin->ToUniverseM(CameraWorldCm) - Body.UniPosM;
	const auto Hit = CosmEva::Sweep(Barriers, HeadRelM, DesiredM, SurfaceUp, 0.12, 0.12);
	return FMath::Lerp(HeadWorldCm, CameraWorldCm, Hit.Fraction);
}

void ACosmEvaCharacter::UpdateCamera(const FCosmBodyInfo& Body, const FVector& HeadRelM)
{
	const FVector Look = GetControlRotation().Vector();
	Camera->SetWorldLocationAndRotation(ResolveCameraPositionWorldCm(Body, HeadRelM, Look),
		FRotationMatrix::MakeFromXZ(Look, SurfaceUp).Rotator());
}
