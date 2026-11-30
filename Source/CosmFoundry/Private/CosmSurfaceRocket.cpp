#include "CosmSurfaceRocket.h"

#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Kismet/GameplayStatics.h"

#include "CosmCheats.h"
#include "CosmLocalMapActor.h"
#include "CosmSessionSubsystem.h"
#include "CosmSurfaceRules.h"
#include "CosmVesselAssembler.h"

namespace
{
	constexpr double G0 = 9.80665;
}

ACosmSurfaceRocket::ACosmSurfaceRocket()
{
	PrimaryActorTick.bCanEverTick = true;
	Tags.Add(TEXT("CosmSurfaceVessel"));

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(SceneRoot);
	CameraBoom->TargetArmLength = 5000.0f;
	CameraBoom->SocketOffset = FVector(0.0, 0.0, 800.0);
	CameraBoom->bUsePawnControlRotation = true;
	CameraBoom->bDoCollisionTest = false;
	CameraBoom->bInheritPitch = true;
	CameraBoom->bInheritYaw = true;
	CameraBoom->bInheritRoll = true;
	CameraBoom->bEnableCameraLag = false;

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("RocketCamera"));
	Camera->SetupAttachment(CameraBoom);
	Camera->bUsePawnControlRotation = false;
	Camera->SetRelativeLocation(FVector::ZeroVector);
	Camera->SetRelativeRotation(FRotator::ZeroRotator);
	Camera->SetFieldOfView(70.0f);

	UPointLightComponent* FillLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("RocketFillLight"));
	FillLight->SetupAttachment(Camera);
	FillLight->SetRelativeLocation(FVector(200.0, 0.0, 0.0));
	FillLight->SetIntensity(1500000.0f);
	FillLight->SetAttenuationRadius(15000.0f);
	FillLight->SetCastShadows(false);
	FillLight->SetLightColor(FLinearColor(1.0f, 0.95f, 0.88f));

	SetActorEnableCollision(false);
}

void ACosmSurfaceRocket::BeginPlay()
{
	Super::BeginPlay();

	if (!Design)
	{
		Design = CosmVesselAssembler::CreateDemoRocket(this);
	}
	CosmRocketFx::CreatePlume(
		this, SceneRoot, EnginePlume, FVector(0.0, 0.0, -RootHeightM * 100.0));
}

void ACosmSurfaceRocket::InitializeOnPad(ACosmLocalMapActor* InMap, const FVector2D& InPadLocal)
{
	MapActor = InMap;
	PadLocal = InPadLocal;
	bEntrySpawn = false;
	bOnPad = true;
	bLaunchHandoffIssued = false;
	CurrentStage = 0;
	FuelKg = 0.0;
	Throttle = 0.0;
	ThrottleRate = 0.0;

	if (!Design)
	{
		Design = CosmVesselAssembler::CreateDemoRocket(this);
	}
	ApplyStats();
	RebuildParts();
	UpdateRootHeightFromDesign();
	RefillAllStageFuel();
	bDesignReady = true;

	PadGroundM = GetPadGroundM();
	GravityMps2 = GetGravityMps2();
	FlightX = PadLocal.X;
	FlightY = PadLocal.Y;
	FlightZ = PadGroundM + RootHeightM;
	VelocityX = 0.0;
	VelocityY = 0.0;
	VelocityZ = 0.0;
	ThrustYawDeg = 0.0;
	ThrustPitchDeg = 0.0;
	YawInput = 0.0f;
	PitchInput = 0.0f;
	AGLM = 0.0;
	UpdateFlightTransform();
	CosmRocketFx::CreatePlume(
		this, SceneRoot, EnginePlume, FVector(0.0, 0.0, -RootHeightM * 100.0));
}

void ACosmSurfaceRocket::InitializeEntry(
	ACosmLocalMapActor* InMap,
	double AltitudeM,
	double VerticalSpeedMps,
	int32 Stage,
	double InFuelKg,
	const FVector2D& HorizontalVelocityMps,
	const FVector2D& InPadLocal,
	const TArray<double>& InStageFuelKg)
{
	MapActor = InMap;
	PadLocal = InPadLocal;
	bEntrySpawn = true;
	bOnPad = false;
	bLaunchHandoffIssued = false;
	CurrentStage = FMath::Max(Stage, 0);
	FuelKg = 0.0;
	Throttle = 0.0;
	ThrottleRate = 0.0;

	if (!Design)
	{
		Design = CosmVesselAssembler::CreateDemoRocket(this);
	}
	ApplyStats();
	if (InStageFuelKg.Num() > 0)
	{
		RestoreStageFuelState(InStageFuelKg);
	}
	else
	{
		// Legacy scalar handoff: proportionally distribute active fuel.
		double TotalCapacity = 0.0;
		for (int32 Index = CurrentStage; Index < Stats.StageFuelCapacityKg.Num(); ++Index)
		{
			TotalCapacity += Stats.StageFuelCapacityKg[Index];
		}
		const double Ratio = TotalCapacity > 0.0
			? FMath::Clamp(InFuelKg / TotalCapacity, 0.0, 1.0) : 0.0;
		for (int32 Index = 0; Index < StageFuelKg.Num(); ++Index)
		{
			const double Cap = Stats.StageFuelCapacityKg.IsValidIndex(Index)
				? Stats.StageFuelCapacityKg[Index] : 0.0;
			StageFuelKg[Index] = Index >= CurrentStage ? Cap * Ratio : 0.0;
		}
		FuelKg = GetTotalActiveFuelKg();
	}
	RebuildParts();
	UpdateRootHeightFromDesign();
	bDesignReady = true;

	PadGroundM = GetPadGroundM();
	GravityMps2 = GetGravityMps2();
	FlightX = PadLocal.X;
	FlightY = PadLocal.Y;
	FlightZ = PadGroundM + RootHeightM + FMath::Max(AltitudeM, 0.0);
	// Keep the full reentry velocity: radial descent alone made a returning
	// vessel fall straight down after the world handoff.
	VelocityX = HorizontalVelocityMps.X;
	VelocityY = HorizontalVelocityMps.Y;
	VelocityZ = VerticalSpeedMps;
	ThrustYawDeg = 0.0;
	ThrustPitchDeg = 0.0;
	YawInput = 0.0f;
	PitchInput = 0.0f;
	AGLM = FMath::Max(AltitudeM, 0.0);
	UpdateFlightTransform();
	CosmRocketFx::CreatePlume(
		this, SceneRoot, EnginePlume, FVector(0.0, 0.0, -RootHeightM * 100.0));
}

void ACosmSurfaceRocket::ApplyVabConfig(const FCosmVabConfig& Config)
{
	UVesselDefinition* NewDesign =
		CosmVesselAssembler::CreateConfiguredRocket(this, Config);
	if (!NewDesign)
	{
		return;
	}
	const bool bWasOnPad = bOnPad;
	Design = NewDesign;
	ApplyStats();
	RebuildParts();
	UpdateRootHeightFromDesign();
	bDesignReady = true;
	if (bWasOnPad)
	{
		PadGroundM = GetPadGroundM();
		FlightZ = PadGroundM + RootHeightM;
	}
	UpdateFlightTransform();
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 4.0f, FColor(120, 220, 255),
			FString::Printf(
				TEXT("VAB APPLIED  %s  mass %.0f kg  thrust %.0f kN  TWR %.2f  dV %.0f m/s"),
				*Config.CraftName, Stats.WetMassKg, Stats.MaxThrustN / 1000.0,
				Stats.LaunchTWR, Stats.DeltaVMps));
	}
}

void ACosmSurfaceRocket::UpdateRootHeightFromDesign()
{
	if (!Design)
	{
		RootHeightM = 13.0;
		return;
	}
	double MinBottomM = 0.0;
	for (const FCosmVesselPartInstance& Instance : Design->Parts)
	{
		if (!Instance.Part || Instance.Stage < CurrentStage)
		{
			continue;
		}
		const double CenterZ = Instance.RelTransform.GetLocation().Z / 100.0;
		const double HalfHeight = FMath::Max(Instance.Part->MeshScaleM.Z, 0.2) * 0.5;
		MinBottomM = FMath::Min(MinBottomM, CenterZ - HalfHeight);
	}
	RootHeightM = FMath::Max(2.5, -MinBottomM + 0.8);
	if (EnginePlume.OuterMesh)
	{
		const FVector Offset(0.0, 0.0, -RootHeightM * 100.0);
		EnginePlume.OuterMesh->SetRelativeLocation(Offset);
		if (EnginePlume.InnerMesh)
		{
			EnginePlume.InnerMesh->SetRelativeLocation(Offset + FVector(0.0, 0.0, 100.0));
		}
		if (EnginePlume.Light)
		{
			EnginePlume.Light->SetRelativeLocation(Offset + FVector(0.0, 0.0, 250.0));
		}
	}
}

void ACosmSurfaceRocket::NotifyPossessed()
{
	ResolveMap();
	UpdateFlightTransform();
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		PC->SetControlRotation(FRotator(-18.0, 45.0, 0.0));
	}
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 4.0f, FColor::Green,
			bEntrySpawn
				? TEXT("Entry vehicle: retro-burn with W, cut with X, stage with Space, R to EVA after touchdown")
				: TEXT("Rocket: W throttle, X cut, Space stage, R to EVA"));
	}
}

void ACosmSurfaceRocket::BuildDesign()
{
	if (!Design)
	{
		Design = CosmVesselAssembler::CreateDemoRocket(this);
	}
	ApplyStats();
	RebuildParts();
	bDesignReady = true;
}

void ACosmSurfaceRocket::ApplyStats()
{
	if (!Design)
	{
		return;
	}

	const FCosmVesselStats OldStats = Stats;
	const TArray<double> OldStageFuel = StageFuelKg;
	Stats = CosmVesselAssembler::ComputeStats(*Design, CurrentStage);
	DryMassKg = Stats.DryMassKg;
	FuelCapacityKg = Stats.FuelCapacityKg;
	MaxThrustN = Stats.MaxThrustN;
	IspSec = Stats.IspSec > 0.0 ? Stats.IspSec : 300.0;

	const int32 Count = FMath::Max(
		Stats.StageFuelCapacityKg.Num(), StageFuelKg.Num());
	StageFuelKg.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const double NewCap = Stats.StageFuelCapacityKg.IsValidIndex(Index)
			? Stats.StageFuelCapacityKg[Index] : 0.0;
		const double OldCap = OldStats.StageFuelCapacityKg.IsValidIndex(Index)
			? OldStats.StageFuelCapacityKg[Index] : 0.0;
		const double OldValue = OldStageFuel.IsValidIndex(Index)
			? OldStageFuel[Index] : 0.0;
		const double Ratio = OldCap > 0.0
			? FMath::Clamp(OldValue / OldCap, 0.0, 1.0) : 1.0;
		StageFuelKg[Index] = (Index >= CurrentStage ? NewCap * Ratio : 0.0);
	}
	FuelKg = GetTotalActiveFuelKg();
}

double ACosmSurfaceRocket::GetCurrentStageFuelKg() const
{
	return StageFuelKg.IsValidIndex(CurrentStage)
		? StageFuelKg[CurrentStage] : 0.0;
}

double ACosmSurfaceRocket::GetCurrentStageFuelCapacityKg() const
{
	return Stats.StageFuelCapacityKg.IsValidIndex(CurrentStage)
		? Stats.StageFuelCapacityKg[CurrentStage] : 0.0;
}

double ACosmSurfaceRocket::GetTotalActiveFuelKg() const
{
	double Total = 0.0;
	for (int32 Index = CurrentStage; Index < StageFuelKg.Num(); ++Index)
	{
		Total += StageFuelKg[Index];
	}
	return Total;
}

void ACosmSurfaceRocket::RefillAllStageFuel()
{
	StageFuelKg.SetNum(Stats.StageFuelCapacityKg.Num());
	for (int32 Index = 0; Index < StageFuelKg.Num(); ++Index)
	{
		StageFuelKg[Index] = Stats.StageFuelCapacityKg[Index];
	}
	FuelKg = GetTotalActiveFuelKg();
}

void ACosmSurfaceRocket::RestoreStageFuelState(
	const TArray<double>& InStageFuelKg)
{
	const int32 Count = FMath::Max(
		Stats.StageFuelCapacityKg.Num(), InStageFuelKg.Num());
	StageFuelKg.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const double Cap = Stats.StageFuelCapacityKg.IsValidIndex(Index)
			? Stats.StageFuelCapacityKg[Index] : 0.0;
		const double Value = InStageFuelKg.IsValidIndex(Index)
			? InStageFuelKg[Index] : 0.0;
		StageFuelKg[Index] = FMath::Clamp(Value, 0.0, Cap);
	}
	FuelKg = GetTotalActiveFuelKg();
}

void ACosmSurfaceRocket::RebuildParts()
{
	for (TObjectPtr<UStaticMeshComponent>& Mesh : PartMeshes)
	{
		if (UStaticMeshComponent* Component = Mesh.Get())
		{
			Component->DestroyComponent();
		}
	}
	PartMeshes.Reset();
	PartStages.Reset();

	if (!Design || !SceneRoot)
	{
		return;
	}

	TArray<UStaticMeshComponent*> NewMeshes;
	TArray<int32> NewStages;
	CosmVesselAssembler::BuildPartVisuals(
		this, SceneRoot, *Design, CurrentStage, NewMeshes, NewStages);
	for (UStaticMeshComponent* Mesh : NewMeshes)
	{
		PartMeshes.Add(Mesh);
	}
	PartStages = MoveTemp(NewStages);
}

void ACosmSurfaceRocket::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!bDesignReady)
	{
		return;
	}
	if (CosmCheats::bInfiniteFuel)
	{
		RefillAllStageFuel();
	}
	ACosmLocalMapActor* Map = ResolveMap();
	if (!Map)
	{
		return;
	}

	Throttle = FMath::Clamp(
		Throttle + (ThrottleRate + static_cast<double>(VirtualThrottleAxis))
			* static_cast<double>(DeltaSeconds) * 0.8,
		0.0, 1.0);

	const double DT = static_cast<double>(DeltaSeconds);
	ThrustYawDeg = FMath::Clamp(
		ThrustYawDeg + static_cast<double>(YawInput + VirtualRollInput) * 40.0 * DT,
		-80.0, 80.0);
	ThrustPitchDeg = FMath::Clamp(
		ThrustPitchDeg + static_cast<double>(PitchInput + VirtualPitchInput) * 40.0 * DT,
		-80.0, 80.0);
	const FVector ThrustDir = GetThrustDirection();

	PadGroundM = GetGroundAt(FlightX, FlightY);
	const double MassKg = FMath::Max(DryMassKg + FuelKg, 1.0);
	const double CurrentStageFuel = GetCurrentStageFuelKg();
	double ThrustN = 0.0;
	if (Throttle > 0.0 && CurrentStageFuel > 0.0 && MaxThrustN > 0.0)
	{
		ThrustN = MaxThrustN * Throttle;
	}
	const double ThrustAccel = ThrustN / MassKg;

	if (bOnPad)
	{
		FlightZ = PadGroundM + RootHeightM;
		VelocityX = 0.0;
		VelocityY = 0.0;
		VelocityZ = 0.0;
		if (ThrustAccel * ThrustDir.Z > GravityMps2 + 0.02)
		{
			bOnPad = false;
		}
	}
	else
	{
		VelocityX += ThrustAccel * ThrustDir.X * DT;
		VelocityY += ThrustAccel * ThrustDir.Y * DT;
		VelocityZ += (ThrustAccel * ThrustDir.Z - GravityMps2) * DT;
		FlightX += VelocityX * DT;
		FlightY += VelocityY * DT;
		FlightZ += VelocityZ * DT;

		const double GroundM = GetGroundAt(FlightX, FlightY);
		const double MinZ = GroundM + RootHeightM;
		if (FlightZ <= MinZ)
		{
			FlightZ = MinZ;
			VelocityX = 0.0;
			VelocityY = 0.0;
			VelocityZ = 0.0;
			bOnPad = true;
			// After an entry touchdown the vehicle is a normal launchable rocket
			// again; the 100 km entry spawn must not immediately hand back to space.
			bEntrySpawn = false;
		}
	}

	if (ThrustN > 0.0)
	{
		if (StageFuelKg.IsValidIndex(CurrentStage))
		{
			StageFuelKg[CurrentStage] = FMath::Max(
				StageFuelKg[CurrentStage]
					- ThrustN / (FMath::Max(IspSec, 1.0) * G0) * DT,
				0.0);
		}
		FuelKg = GetTotalActiveFuelKg();
		if (GetCurrentStageFuelKg() <= 0.0)
		{
			Throttle = 0.0;
			ThrottleRate = 0.0;
			if (GEngine)
			{
				GEngine->AddOnScreenDebugMessage(
					-1, 3.0f, FColor::Orange,
					TEXT("STAGE FLAMEOUT: tanks empty, press Space to stage"));
			}
		}
	}

	AGLM = FMath::Max(
		FlightZ - GetGroundAt(FlightX, FlightY) - RootHeightM, 0.0);
	UpdateFlightTransform();

	const double NowSec = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	CosmRocketFx::UpdatePlume(EnginePlume, Throttle, NowSec, 1.0);
	CameraShakePhase += DT;
	if (Camera && ThrustN > 0.0)
	{
		const double Amp = 1.4 + 2.4 * Throttle;
		Camera->SetRelativeLocation(FVector(
			FMath::Sin(CameraShakePhase * 53.0) * Amp,
			FMath::Cos(CameraShakePhase * 43.0) * Amp,
			FMath::Sin(CameraShakePhase * 71.0) * Amp * 0.65));
	}
	else if (Camera)
	{
		Camera->SetRelativeLocation(FVector::ZeroVector);
	}
	if (GetWorld() && NowSec < StageFlashUntil)
	{
		const double Alpha = FMath::Clamp(
			(StageFlashUntil - NowSec) / 0.55, 0.0, 1.0);
		const FVector FlashPos = GetActorLocation()
			- GetActorUpVector() * (RootHeightM * 100.0);
		DrawDebugSphere(GetWorld(), FlashPos,
			static_cast<float>(350.0 + 1200.0 * Alpha), 18,
			FColor(255, 160, 60), false, 0.03f, 0, 14.0f);
		CosmRocketFx::FlashPlume(EnginePlume, 24000.0 * Alpha);
	}

	if (!bEntrySpawn && AGLM >= HandoffAltitudeM && !bLaunchHandoffIssued)
	{
		TriggerLaunchHandoff();
		return;
	}

	UpdateHud();
}

void ACosmSurfaceRocket::InputThrottleAxis(float Value)
{
	ThrottleRate = static_cast<double>(Value);
}

void ACosmSurfaceRocket::InputYaw(float Value)
{
	YawInput = Value;
}

void ACosmSurfaceRocket::InputPitch(float Value)
{
	PitchInput = Value;
}

void ACosmSurfaceRocket::AddCameraZoom(float Value)
{
	if (FMath::IsNearlyZero(Value))
	{
		return;
	}
	CameraZoom = FMath::Clamp(
		CameraZoom * FMath::Pow(0.85, static_cast<double>(Value)), 0.3, 6.0);
	if (CameraBoom)
	{
		CameraBoom->TargetArmLength = static_cast<float>(
			FMath::Clamp(5000.0 * CameraZoom, 800.0, 30000.0));
	}
}

void ACosmSurfaceRocket::InputCameraZoom(float Value)
{
	AddCameraZoom(Value);
}

void ACosmSurfaceRocket::InputCutThrottle()
{
	Throttle = 0.0;
	ThrottleRate = 0.0;
}

void ACosmSurfaceRocket::InputStage()
{
	if (!Design)
	{
		return;
	}

	int32 MaxStage = CurrentStage;
	for (const FCosmVesselPartInstance& Instance : Design->Parts)
	{
		MaxStage = FMath::Max(MaxStage, Instance.Stage);
	}
	if (CurrentStage >= MaxStage)
	{
		return;
	}

	CurrentStage++;
	ApplyStats();
	// The jettisoned stage takes its remaining fuel with it. Upper stages keep
	// exactly the propellant they had; staging no longer refills them.
	FuelKg = GetTotalActiveFuelKg();
	RebuildParts();
	UpdateRootHeightFromDesign();
	if (bOnPad)
	{
		PadGroundM = GetPadGroundM();
		FlightZ = PadGroundM + RootHeightM;
	}
	if (GetWorld())
	{
		StageFlashUntil = GetWorld()->GetTimeSeconds() + 0.55;
	}
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 2.5f, FColor::Green,
			FString::Printf(TEXT("ROCKET STAGE %d released"), CurrentStage));
	}
}

void ACosmSurfaceRocket::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	PlayerInputComponent->BindAxis(
		TEXT("VesselThrottle"), this, &ACosmSurfaceRocket::InputThrottleAxis);
	PlayerInputComponent->BindAxis(
		TEXT("VesselRoll"), this, &ACosmSurfaceRocket::InputYaw);
	PlayerInputComponent->BindAxis(
		TEXT("VesselPitch"), this, &ACosmSurfaceRocket::InputPitch);
	PlayerInputComponent->BindAction(
		TEXT("VesselCutThrottle"), IE_Pressed, this,
		&ACosmSurfaceRocket::InputCutThrottle);
	PlayerInputComponent->BindAction(
		TEXT("Jump"), IE_Pressed, this, &ACosmSurfaceRocket::InputStage);
}

ACosmLocalMapActor* ACosmSurfaceRocket::ResolveMap()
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

double ACosmSurfaceRocket::GetPadGroundM() const
{
	return GetGroundAt(PadLocal.X, PadLocal.Y);
}

double ACosmSurfaceRocket::GetGroundAt(double LocalX, double LocalY) const
{
	const ACosmLocalMapActor* Map = MapActor.Get();
	if (!Map)
	{
		return 0.0;
	}
	return FMath::Max(
		Map->GetSurfaceHeightLocal(LocalX, LocalY),
		Map->GetWaterSurfaceZLocal(LocalX, LocalY));
}

double ACosmSurfaceRocket::GetGravityMps2() const
{
	const ACosmLocalMapActor* Map = MapActor.Get();
	return Map ? FMath::Max(Map->GetGravityMps2(), 0.1) : 9.81;
}

FVector ACosmSurfaceRocket::GetThrustDirection() const
{
	// A/D is a lateral tilt (roll about the rocket's forward axis), arrows are
	// fore/aft pitch. The ±80° envelope is a near-free thrust vector; the only
	// limit is keeping the nose from folding through the stack.
	return FRotationMatrix(FRotator(ThrustPitchDeg, 0.0, ThrustYawDeg))
		.GetUnitAxis(EAxis::Z);
}

void ACosmSurfaceRocket::UpdateFlightTransform()
{
	if (const ACosmLocalMapActor* Map = MapActor.Get())
	{
		SetActorLocation(Map->LocalToWorldCm(FlightX, FlightY, FlightZ));
		SetActorRotation(FRotator(ThrustPitchDeg, 0.0, ThrustYawDeg));
	}
}

void ACosmSurfaceRocket::TriggerLaunchHandoff()
{
	if (bLaunchHandoffIssued)
	{
		return;
	}
	bLaunchHandoffIssued = true;

	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	ACosmLocalMapActor* Map = MapActor.Get();
	if (!Session || !Map)
	{
		return;
	}

	Session->HandoffMode = ECosmHandoffMode::LaunchToSpace;

	const FVector FrameUp = Map->GetFrameCenterDirection().GetSafeNormal();
	const FVector FrameEast = Map->GetLandingEast().GetSafeNormal();
	const FVector FrameNorth = Map->GetLandingNorth().GetSafeNormal();
	const double PlanetR = Map->GetPlanetRadiusM();
	const double LocalBase = Map->GetLocalBaseElevationM();

	// Temporary launch loading buffer: the 100 km handoff happens before the
	// accelerated space world finishes loading. Give the spawn state an extra
	// 5 km along the radial so the player sees the ascent continue instead of
	// the exact 100 km handoff point.
	constexpr double LaunchTransitionAltitudeM = 5000.0;

	// The surface map's local (X,Y,Z) axes are the tile frame; build the full
	// planet-local position at the vehicle (not just the sub-point direction).
	FVector LocalPosPlanet = FrameUp * (PlanetR + LocalBase + FlightZ)
		+ FrameEast * FlightX + FrameNorth * FlightY;
	const FVector LocalVelPlanet =
		FrameEast * VelocityX + FrameNorth * VelocityY + FrameUp * VelocityZ;
	const FVector Dir = LocalPosPlanet.GetSafeNormal();
	LocalPosPlanet += Dir * LaunchTransitionAltitudeM;

	auto LocalDirToPlanet = [&FrameUp, &FrameEast, &FrameNorth](const FVector& V)
	{
		return (FrameEast * V.X + FrameNorth * V.Y + FrameUp * V.Z).GetSafeNormal();
	};
	const FVector AttitudeUpPlanet = LocalDirToPlanet(GetActorUpVector());
	const FVector AttitudeForwardPlanet = LocalDirToPlanet(GetActorForwardVector());

	Session->bHasHandoffFlightState = true;
	Session->HandoffLocalPositionM = LocalPosPlanet;
	Session->HandoffLocalVelocityMps = LocalVelPlanet;
	Session->HandoffAttitudeUp = AttitudeUpPlanet;
	Session->HandoffAttitudeForward = AttitudeForwardPlanet;
	Session->HandoffDirection = Dir;
	Session->HandoffAltitudeM = AGLM;
	Session->HandoffDatumAltitudeM = LocalPosPlanet.Size() - PlanetR;
	Session->HandoffFuelKg = FuelKg;
	Session->bHasStageFuelState = true;
	Session->HandoffStageFuelKg = StageFuelKg;
	Session->HandoffStage = CurrentStage;
	Session->HandoffVerticalSpeedMps = FVector::DotProduct(LocalVelPlanet, Dir);
	Session->bSurfaceMode = false;

	UE_LOG(LogTemp, Display,
		TEXT("CosmLaunch: inherited state at %.1f km agl (%.1f km datum), load transition +%.1f km, stage=%d fuel=%.0f kg, vel=(%.0f,%.0f,%.0f) m/s, up=(%.2f,%.2f,%.2f)"),
		AGLM / 1000.0, Session->HandoffDatumAltitudeM / 1000.0,
		LaunchTransitionAltitudeM / 1000.0,
		CurrentStage, FuelKg,
		LocalVelPlanet.X, LocalVelPlanet.Y, LocalVelPlanet.Z,
		AttitudeUpPlanet.X, AttitudeUpPlanet.Y, AttitudeUpPlanet.Z);

	UGameplayStatics::OpenLevel(this, FName(CosmSurface::TransitionLevel));
}

void ACosmSurfaceRocket::SetTestAltitude(double AltitudeM)
{
	ACosmLocalMapActor* Map = ResolveMap();
	if (!Map)
	{
		return;
	}
	PadGroundM = GetGroundAt(FlightX, FlightY);
	const double TestAltitudeClamped = FMath::Max(AltitudeM, 0.0);
	FlightZ = PadGroundM + RootHeightM + TestAltitudeClamped;
	// Exact-ceiling shortcut: leave a few meters of upward margin so the next
	// Tick's ascent test crosses the handoff threshold instead of integrating
	// gravity below it in the same frame.
	if (TestAltitudeClamped >= HandoffAltitudeM)
	{
		FlightZ += 10.0;
	}
	// Dev hook also injects a horizontal component so the inherited launch
	// state forms a real ellipse instead of a purely radial drop.
	VelocityX = 1500.0;
	VelocityY = 0.0;
	VelocityZ = 0.0;
	ThrustYawDeg = 0.0;
	ThrustPitchDeg = 0.0;
	bOnPad = false;
	AGLM = FMath::Max(AltitudeM, 0.0);
	UpdateFlightTransform();
}

void ACosmSurfaceRocket::SetThrottleFull()
{
	Throttle = 1.0;
	ThrottleRate = 0.0;
	VirtualThrottleAxis = 0.0f;
}

void ACosmSurfaceRocket::SetThrottleZero()
{
	Throttle = 0.0;
	ThrottleRate = 0.0;
	VirtualThrottleAxis = 0.0f;
}

void ACosmSurfaceRocket::CutThrottle()
{
	InputCutThrottle();
	VirtualThrottleAxis = 0.0f;
}

void ACosmSurfaceRocket::SetVirtualThrottleAxis(float Value)
{
	VirtualThrottleAxis = FMath::Clamp(Value, -1.0f, 1.0f);
}

void ACosmSurfaceRocket::SetVirtualAttitude(float Roll, float Pitch)
{
	VirtualRollInput = FMath::Clamp(Roll, -1.0f, 1.0f);
	VirtualPitchInput = FMath::Clamp(Pitch, -1.0f, 1.0f);
}

void ACosmSurfaceRocket::UpdateHud()
{
	if (!GEngine || !IsPlayerControlled())
	{
		return;
	}

	const double MassKg = FMath::Max(DryMassKg + FuelKg, 1.0);
	const double CurrentTWR = MassKg > 0.0
		? MaxThrustN / (MassKg * FMath::Max(GravityMps2, 0.1)) : 0.0;
	const int32 BarCells = 10;
	const int32 FilledCells = FMath::Clamp(
		FMath::RoundToInt(Throttle * BarCells), 0, BarCells);
	FString ThrottleBar;
	ThrottleBar.Reserve(BarCells);
	for (int32 Index = 0; Index < BarCells; ++Index)
	{
		ThrottleBar.AppendChar(Index < FilledCells ? TEXT('#') : TEXT('-'));
	}
	const TCHAR* ThrottleTrend = ThrottleRate > 0.01
		? TEXT("+") : (ThrottleRate < -0.01 ? TEXT("-") : TEXT(" "));
	const FString FuelText = CosmCheats::bInfiniteFuel
		? FString(TEXT("INF"))
		: FString::Printf(TEXT("stg %.0f/%.0f (tot %.0f) kg"),
			GetCurrentStageFuelKg(), GetCurrentStageFuelCapacityKg(), FuelKg);
	GEngine->AddOnScreenDebugMessage(
		2, 0.0f, FColor(220, 230, 255),
		FString::Printf(
			TEXT("ROCKET  %s  %s  agl %.2f km  speed %.0f m/s  vh %.0f  vz %.0f  throttle [%s]%s%.0f%%  thrust %.0f kN  TWR %.2f  stage %d  fuel %s  tilt %.0f/%.0f"),
			bEntrySpawn ? TEXT("[ENTRY]") : (bOnPad ? TEXT("[PAD]") : TEXT("[ASCENT]")),
			MapActor.IsValid() ? *MapActor->GetTileName() : TEXT("-"),
			AGLM / 1000.0,
			FMath::Sqrt(VelocityX * VelocityX + VelocityY * VelocityY + VelocityZ * VelocityZ),
			FMath::Sqrt(VelocityX * VelocityX + VelocityY * VelocityY),
			VelocityZ, *ThrottleBar, ThrottleTrend, Throttle * 100.0,
			MaxThrustN * Throttle / 1000.0,
			CurrentTWR, CurrentStage + 1, *FuelText,
			ThrustYawDeg, ThrustPitchDeg));

	GEngine->AddOnScreenDebugMessage(
		3, 0.0f, FColor(180, 195, 215),
		TEXT("[W/S] throttle  [X] cut  [A/D] tilt  [arrows] pitch  [Hold LMB/RMB] look  [SPACE] stage  [R] EVA/board  [F] return"));
}
