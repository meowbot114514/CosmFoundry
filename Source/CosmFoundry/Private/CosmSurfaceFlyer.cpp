#include "CosmSurfaceFlyer.h"

#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Controller.h"
#include "Materials/MaterialInterface.h"

#include "CosmLocalMapActor.h"
#include "CosmSessionSubsystem.h"
#include "Engine/GameInstance.h"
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
	CancelCruise();
	FlySpeedMps = FMath::Clamp(FlySpeedMps * Factor, 5.0, 2000.0);
}

void ACosmSurfaceFlyer::UnPossessed()
{
	CancelCruise();
	ForwardInput = RightInput = UpInput = 0.0f;
	SetVirtualInputs(0.0f, 0.0f, 0.0f);
	GroundSpeedMps = 0.0;
	Super::UnPossessed();
}

FCosmSurveyCruise ACosmSurfaceFlyer::GetCurrentCruiseTargets()
{
	if (Cruise) { return *Cruise; }
	FCosmSurveyCruise Targets;
	if (ACosmLocalMapActor* Map = ResolveMap())
	{
		const FVector Local = Map->WorldCmToLocal(GetActorLocation());
		const FVector Forward = Map->GetActorQuat().UnrotateVector(GetControlRotation().Vector());
		Targets.HeadingDeg = GroundSpeedMps > 0.1 ? TrackDeg :
			FRotator::ClampAxis(FMath::RadiansToDegrees(FMath::Atan2(Forward.X, Forward.Y)));
		Targets.ClearanceM = FMath::Clamp(Local.Z - Map->GetGroundZLocal(Local.X, Local.Y), MinClearanceM, MaxAltitudeAboveGroundM);
	}
	Targets.GroundSpeedMps = GroundSpeedMps >= 5.0 ? FMath::Min(GroundSpeedMps, 2000.0) : FlySpeedMps;
	return Targets;
}

bool ACosmSurfaceFlyer::SetCruise(const FCosmSurveyCruise& Targets)
{
	if (!IsPlayerControlled() || !Targets.IsValid() || !ResolveMap()) { return false; }
	if (!Cruise) { TrackDeg = GetCurrentCruiseTargets().HeadingDeg; }
	Cruise = Targets;
	Cruise->HeadingDeg = FRotator::ClampAxis(Targets.HeadingDeg);
	return true;
}

void ACosmSurfaceFlyer::CosmSurveyHold(float HeadingDeg, float HeightAglM, float SpeedMps)
{
	FCosmSurveyCruise Targets;
	Targets.HeadingDeg = HeadingDeg;
	Targets.ClearanceM = HeightAglM;
	Targets.GroundSpeedMps = SpeedMps;
	if (!SetCruise(Targets) && GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 3.0f, FColor::Orange, TEXT("Survey hold requires a mapped tile, height 2–100000 m and speed 5–2000 m/s"));
	}
}

FCosmSurveyFlight ACosmSurfaceFlyer::CaptureFlight(const ACosmLocalMapActor& Map) const
{
	FCosmSurveyFlight Flight;
	Flight.TilePositionM = Map.WorldCmToLocal(GetActorLocation());
	Flight.TileAttitude = Map.GetActorQuat().Inverse() * GetControlRotation().Quaternion();
	Flight.ManualSpeedMps = FlySpeedMps;
	Flight.TrackDeg = TrackDeg;
	Flight.GroundSpeedMps = GroundSpeedMps;
	Flight.Cruise = Cruise;
	return Flight;
}

void ACosmSurfaceFlyer::RestoreFlight(const FCosmSurveyFlight& Flight, ACosmLocalMapActor& Map)
{
	AttachToActor(&Map, FAttachmentTransformRules::KeepWorldTransform);
	const FVector& P = Flight.TilePositionM;
	SetActorLocation(Map.LocalToWorldCm(P.X, P.Y, P.Z));
	const FQuat Rotation = Map.GetActorQuat() * Flight.TileAttitude;
	SetActorRotation(Rotation);
	if (GetController()) { GetController()->SetControlRotation(Rotation.Rotator()); }
	MapActor = &Map;
	FlySpeedMps = Flight.ManualSpeedMps;
	TrackDeg = Flight.TrackDeg;
	GroundSpeedMps = Flight.GroundSpeedMps;
	Cruise = Flight.Cruise;
}

FVector ACosmSurfaceFlyer::AdvanceCruise(const ACosmLocalMapActor& Map, const FVector& LocalM, double DeltaSec)
{
	const FCosmSurveyCruise& Target = Cruise.GetValue();
	const double TurnLimitDeg = 30.0 * DeltaSec;
	TrackDeg = FRotator::ClampAxis(TrackDeg + FMath::Clamp(FMath::FindDeltaAngleDegrees(TrackDeg, Target.HeadingDeg), -TurnLimitDeg, TurnLimitDeg));
	GroundSpeedMps = FMath::FInterpConstantTo(GroundSpeedMps, Target.GroundSpeedMps, DeltaSec, 25.0);
	const double CourseRad = FMath::DegreesToRadians(TrackDeg);
	const FVector Direction(FMath::Sin(CourseRad), FMath::Cos(CourseRad), 0.0);
	FVector Next = LocalM + Direction * (GroundSpeedMps * DeltaSec);
	const double DesiredZM = Map.GetGroundZLocal(Next.X, Next.Y) + Target.ClearanceM;
	Next.Z = FMath::FInterpConstantTo(LocalM.Z, DesiredZM, DeltaSec, FMath::Max(10.0, 0.4 * GroundSpeedMps));
	const FVector Motion = Next - LocalM;
	if (!Motion.IsNearlyZero())
	{
		GetController()->SetControlRotation(
			FRotationMatrix::MakeFromXZ(Map.GetActorQuat().RotateVector(Motion), Map.GetActorUpVector()).Rotator());
	}
	return Next;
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

	if (!IsPlayerControlled() || DeltaSeconds <= 0.0f)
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

	if (!Move.IsNearlyZero(0.02)) { CancelCruise(); }
	FVector LocalM = Map->WorldCmToLocal(GetActorLocation());
	// Re-centre before the aircraft can reach the tangent horizon. The
	// saved survey origin must move with the frame, including after a rebase.
	if (auto* Session = GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>())
	{
		const double Radius = Session->Landing.PlanetRadiusM;
		if (Radius > 0.0 && LocalM.SizeSquared2D() > FMath::Square(Radius * 0.01))
		{
			const FVector PreviousCm = GetActorLocation();
			const FVector Relative = FVector(LocalM.X, LocalM.Y, Radius + LocalM.Z);
			auto Site = Session->Landing;
			Site.Direction = Map->GetRootComponent()->GetRelativeRotation().RotateVector(Relative).GetSafeNormal();
			if (Map->BindSite(Site))
			{
				Session->Landing = Site;
				SetActorLocation(PreviousCm);
				LocalM = Map->WorldCmToLocal(PreviousCm);
			}
		}
	}
	FVector NewLocal;
	if (Cruise)
	{
		NewLocal = AdvanceCruise(*Map, LocalM, DeltaSeconds);
	}
	else
	{
		NewLocal = Map->WorldCmToLocal(GetActorLocation() + Move * (FlySpeedMps * 100.0 * DeltaSeconds));
		const FVector Travel = NewLocal - LocalM;
		GroundSpeedMps = Travel.Size2D() / DeltaSeconds;
		if (GroundSpeedMps > 0.1) { TrackDeg = FRotator::ClampAxis(FMath::RadiansToDegrees(FMath::Atan2(Travel.X, Travel.Y))); }
	}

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
				TEXT("AIRCRAFT  %s [%s]  %s  AGL %.0f m  track %.0f deg  ground %.1f m/s  PQS"),
				*Map->GetPlanetName(), *Map->GetBiomeNameAt(NewLocal), Cruise ? TEXT("HOLD") : TEXT("MANUAL"), AGL, TrackDeg, GroundSpeedMps));

		GEngine->AddOnScreenDebugMessage(
			3, 0.0f, FColor(210, 200, 150),
			FString::Printf(
				TEXT("DESIGN  mass %.0f kg  wing %.1f m2  lift-area %.1f  thrust %.0f kN"),
				Stats.WetMassKg, Stats.WingAreaM2, Stats.LiftCoefficient,
				Stats.MaxThrustN / 1000.0));

		GEngine->AddOnScreenDebugMessage(
			1, 0.0f, FColor(180, 195, 215),
			TEXT("[WASD] fly   [Ctrl/Space] down/up   [Hold LMB/RMB] look   [= / -] speed   [V/R] board rocket   [F] return to orbit"));
	}
}
