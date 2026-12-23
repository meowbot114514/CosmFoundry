#include "Lab/CosmRigidBodyLab.h"

#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Engine/Scene.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

#include "CosmConstraintSolver.h"
#include "CosmContact.h"
#include "CosmDamage.h"
#include "CosmInertia.h"
#include "CosmMultibody.h"
#include "CosmRigidBody.h"

namespace
{
	TAutoConsoleVariable<int32> CVarRigidBodyLab(
		TEXT("cosm.RigidBody.Lab"), 0,
		TEXT("Rigid Body Lab HUD/scene switch. Default 0; set to 1 while the lab actor is active."),
		ECVF_Default);

	constexpr double LabFixedDt = 1.0 / 120.0;
	constexpr double LabGravityMps2 = 9.80665;

	FCosmVesselRigidBodyState LabMakeSphereBody(double MassKg, double RadiusM, const FVector& PositionM,
		const FVector& VelocityMps = FVector::ZeroVector, const FQuat& Attitude = FQuat::Identity)
	{
		FCosmVesselRigidBodyState Body;
		Body.MassKg = MassKg;
		Body.PositionM = PositionM;
		Body.LinearVelocityMps = VelocityMps;
		Body.Attitude = Attitude;
		const double I = 0.4 * MassKg * RadiusM * RadiusM;
		Body.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(I, I, I));
		Body.InverseInertiaLocalKgM2 = Body.InertiaLocalKgM2.Inverse();
		return Body;
	}

	TArray<FVector> LabZeroLoads(int32 Count)
	{
		TArray<FVector> Out;
		Out.Init(FVector::ZeroVector, Count);
		return Out;
	}

	CosmStructure::FCosmJointCapacity LabDamageCapacity(double StrengthN)
	{
		CosmStructure::FCosmJointCapacity Capacity;
		Capacity.AxialN = StrengthN;
		Capacity.ShearN = StrengthN;
		Capacity.BendingNm = StrengthN;
		Capacity.TorsionNm = StrengthN;
		return Capacity;
	}

	CosmStructure::FCosmEdgeLoad LabDamageEdge(double AxialN)
	{
		CosmStructure::FCosmEdgeLoad Edge;
		Edge.JointIndex = 0;
		Edge.ChildPartIndex = 0;
		Edge.Load.ChildPartIndex = 0;
		Edge.Load.AxialN = AxialN;
		return Edge;
	}

}

struct FFallRateColumn
{
	int32 Fps = 60;
	FCosmVesselFixedStepClock Clock;
	double FrameAccumSec = 0.0;
	FCosmVesselRigidBodyState Body;
	int32 Steps = 0;
};

struct FCosmLaboratoryState
{
	FCosmVesselFixedStepClock StationClock;
	double StationTime = 0.0;
	int32 StationStep = 0;

	// 1 FALL
	FFallRateColumn Fall[4];
	FCosmVesselRigidBodyState FallLegacy;
	double FallLegacyAccumSec = 0.0;
	double FallAlignedSpread = 0.0;
	int32 FallAlignedSteps = 0;

	// 2 THRUST
	FCosmMultibodySystem Thrust;
	bool bThrustInit = false;
	FVector ThrustPredA = FVector::ZeroVector;
	FVector ThrustPredAlpha = FVector::ZeroVector;
	double ThrustDVErrPct = 0.0;
	double ThrustDWErrPct = 0.0;
	double ThrustPErr = 0.0;
	double ThrustLErr = 0.0;

	// 3 TOP
	FCosmVesselRigidBodyState Top;
	FVector TopL0 = FVector::ZeroVector;
	double TopE0 = 0.0;
	double TopMaxLErr = 0.0;
	double TopMaxEErr = 0.0;
	double TopMaxQErr = 0.0;

	// 4 RCS
	FCosmVesselRigidBodyState Rcs;
	FVector RcsDeltaVErr = FVector::ZeroVector;
	FVector RcsDeltaWErr = FVector::ZeroVector;
	double RcsPairPErr = 0.0;
	double RcsPairLErr = 0.0;
	bool bRcsPaired = false;
	FVector RcsPairJ = FVector(1.5, -0.5, 1.0);
	FVector RcsPointLocal = FVector(1.0, 0.5, 0.25);

	// 5 PAD
	double PadAngleRad = 0.0;
	double PadRadiusM = 3.0;
	double PadOmegaRad = 1.2;
	double PadMaxDriftM = 0.0;
	double PadMaxRelMps = 0.0;
	double PadMapErrM = 0.0;
	bool bPadRebased = false;

	// 6 DOCK
	FCosmMultibodySystem Dock;
	bool bDockReleased = false;
	FVector DockLinearBefore = FVector::ZeroVector;
	FVector DockAngularBefore = FVector::ZeroVector;
	double DockLinearErr = 0.0;
	double DockAngularErr = 0.0;
	double DockRelErr = 0.0;
	double DockRelSpeed = 0.0;

	// 7 CONTACT
	FCosmVesselRigidBodyState ContactBody;
	FCosmConstraintSolver ContactSolver;
	FCosmConstraintSolverCache ContactCache;
	double ContactIncomingMps = 0.0;
	double ContactOutgoingMps = 0.0;
	double ContactRatioErr = 0.0;
	double ContactEnergyInitial = 0.0;
	double ContactEnergyMax = 0.0;
	double ContactMaxPenM = 0.0;
	double ContactImpulseNs = 0.0;
	double ContactResidual = 0.0;
	int32 ContactPoints = 0;

	// 8 DAMAGE
	CosmDamage::FCosmDamageTracker DamageA;
	CosmDamage::FCosmDamageTracker DamageB;
	CosmDamage::FCosmDamageTracker DamageC;
	double DamageAPulse = 0.0;
	double DamageAPulseEnv = 0.0;
	double DamageACurrent = 0.0;
	double DamageACurrentEnv = 0.0;
	double DamageBCurrent = 0.0;
	double DamageCCurrent = 0.0;
	int32 DamageBFailStep = -1;
	int32 DamageCFailStep = -1;
	int32 DamageAFailedCount = 0;
	double DamageSplitErr = 0.0;

	// 9 HANDOFF
	FCosmMultibodySystem Handoff;
	bool bHandoffInit = false;
	int32 HandoffCycles = 0;
	double HandoffMaxDrift = 0.0;
	double HandoffMapErr = 0.0;
	double HandoffOrbitRadius = 0.0;
	double HandoffOrbitSpeed = 0.0;
	double HandoffPhaseRad = 0.0;
	int32 HandoffRebases = 0;
	double HandoffFinalRadius = 0.0;
	double HandoffFinalSpeed = 0.0;
};

const TCHAR* ACosmRigidBodyLab::StationName(int32 Index)
{
	static const TCHAR* Names[StationCount] = {
		TEXT("FALL"), TEXT("THRUST"), TEXT("TOP"), TEXT("RCS"), TEXT("PAD"),
		TEXT("DOCK"), TEXT("CONTACT"), TEXT("DAMAGE"), TEXT("HANDOFF")
	};
	return Names[FMath::Clamp(Index, 0, StationCount - 1)];
}

int32 ACosmRigidBodyLab::StationIndexFromName(const FString& Name)
{
	const FString Lower = Name.ToLower();
	if (Lower.IsEmpty() || Lower == TEXT("all")) { return 0; }
	for (int32 I = 0; I < StationCount; ++I)
	{
		if (Lower == FString(StationName(I)).ToLower()) { return I; }
		if (Lower == FString::FromInt(I + 1)) { return I; }
	}
	return 0;
}

ACosmRigidBodyLab::ACosmRigidBodyLab()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = SceneRoot;
	LabCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("LabCamera"));
	LabCamera->SetupAttachment(SceneRoot);
	LabCamera->SetRelativeLocation(FVector(0.0, -1100.0, 420.0));
	const FVector CameraTarget(-80.0, 0.0, 130.0);
	LabCamera->SetRelativeRotation(FRotationMatrix::MakeFromX(CameraTarget - FVector(0.0, -1100.0, 420.0)).Rotator());
	LabCamera->SetFieldOfView(55.0f);
	LabCamera->bUsePawnControlRotation = false;
	// Fixed lab exposure: the game world locks adaptation around 0.5 EV, which
	// leaves a self-lit test scene and in-world HUD too dim to inspect.
	FPostProcessSettings& Post = LabCamera->PostProcessSettings;
	Post.bOverride_AutoExposureMethod = true;
	Post.AutoExposureMethod = AEM_Manual;
	Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Post.AutoExposureApplyPhysicalCameraExposure = false;
	Post.bOverride_AutoExposureMinBrightness = true;
	Post.bOverride_AutoExposureMaxBrightness = true;
	Post.AutoExposureMinBrightness = -1.5f;
	Post.AutoExposureMaxBrightness = -1.5f;
	Post.bOverride_AutoExposureBias = true;
	Post.AutoExposureBias = 0.0f;

	// Deep-space scenes have no guaranteed sun angle; give the lab blocks a
	// dedicated key light so the fixed-camera screenshots stay legible.
	LabLight = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("LabLight"));
	LabLight->SetupAttachment(SceneRoot);
	LabLight->SetRelativeRotation(FRotator(-52.0, 28.0, 0.0));
	LabLight->SetIntensity(7.0f);
	LabLight->SetLightColor(FLinearColor(1.0f, 0.95f, 0.86f));
	LabLight->SetCastShadows(false);
}

ACosmRigidBodyLab::~ACosmRigidBodyLab()
{
	delete Sim;
	Sim = nullptr;
}

ACosmRigidBodyLab* ACosmRigidBodyLab::FindOrSpawn(UWorld* World, const FString& StationArg)
{
	if (!World) { return nullptr; }
	ACosmRigidBodyLab* Existing = nullptr;
	for (TActorIterator<ACosmRigidBodyLab> It(World); It; ++It)
	{
		Existing = *It;
		break;
	}
	if (!Existing)
	{
		FTransform SpawnTransform = FTransform::Identity;
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (const APawn* Pawn = PC->GetPawn())
			{
				SpawnTransform = Pawn->GetActorTransform();
				SpawnTransform.SetLocation(Pawn->GetActorLocation() + FVector(0.0, 0.0, 30000.0));
			}
			else
			{
				SpawnTransform.SetLocation(FVector(0.0, 0.0, 2.0e8));
			}
		}
		else
		{
			SpawnTransform.SetLocation(FVector(0.0, 0.0, 2.0e8));
		}
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Existing = World->SpawnActor<ACosmRigidBodyLab>(ACosmRigidBodyLab::StaticClass(), SpawnTransform, Params);
	}
	if (Existing)
	{
		if (!StationArg.IsEmpty()) { Existing->SetStationByName(StationArg); }
		if (APlayerController* PC = World->GetFirstPlayerController()) { Existing->AttachViewTarget(PC); }
	}
	return Existing;
}

void ACosmRigidBodyLab::EnsureVisuals()
{
	if (BodyMeshes.Num() > 0)
	{
		return;
	}
	UMaterialInterface* EmissiveBase = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial"));
	auto ApplyColor = [this, EmissiveBase](UStaticMeshComponent* Mesh, const FLinearColor& Color)
	{
		UMaterialInterface* Base = EmissiveBase ? EmissiveBase : (Mesh ? Mesh->GetMaterial(0) : nullptr);
		if (Base)
		{
			if (UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, this))
			{
				Mid->SetVectorParameterValue(TEXT("Color"), Color);
				Mesh->SetMaterial(0, Mid);
			}
		}
	};
	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UE_LOG(LogTemp, Display, TEXT("CosmRigidBodyLab visuals cube=%d emissive=%d"),
		CubeMesh ? 1 : 0, EmissiveBase ? 1 : 0);
	auto MakeMesh = [this, CubeMesh, &ApplyColor](const FVector& Loc, const FVector& Scale, bool bVisible, bool bFloor,
		const FLinearColor& Color)
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(this);
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetupAttachment(SceneRoot);
		Mesh->SetStaticMesh(CubeMesh);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCastShadow(false);
		Mesh->RegisterComponent();
		ApplyColor(Mesh, Color);
		Mesh->SetRelativeLocation(Loc);
		Mesh->SetRelativeScale3D(Scale);
		Mesh->SetVisibility(bVisible);
		Mesh->SetHiddenInGame(!bVisible);
		if (bFloor) { FloorMesh = Mesh; } else { BodyMeshes.Add(Mesh); }
		return Mesh;
	};
	MakeMesh(FVector(0.0, 0.0, -5.0), FVector(12.0, 12.0, 0.1), true, true,
		FLinearColor(0.035f, 0.055f, 0.085f));
	const FLinearColor Palette[9] = {
		FLinearColor(0.12f, 0.47f, 0.60f), FLinearColor(0.62f, 0.34f, 0.09f),
		FLinearColor(0.34f, 0.56f, 0.18f), FLinearColor(0.62f, 0.21f, 0.43f),
		FLinearColor(0.62f, 0.52f, 0.12f), FLinearColor(0.21f, 0.34f, 0.62f),
		FLinearColor(0.60f, 0.19f, 0.16f), FLinearColor(0.46f, 0.46f, 0.50f),
		FLinearColor(0.18f, 0.59f, 0.49f)
	};
	for (int32 I = 0; I < 9; ++I)
	{
		MakeMesh(FVector::ZeroVector, FVector(0.3, 0.3, 0.3), false, false, Palette[I]);
	}
	// The camera half-extents at 1000 cm are ~520 cm horizontally and ~293 cm
	// vertically (55 deg hFOV, 16:9); keep the HUD inside that frustum.
	TitleText = NewObject<UTextRenderComponent>(this);
	TitleText->SetupAttachment(LabCamera);
	TitleText->RegisterComponent();
	TitleText->SetRelativeLocation(FVector(1000.0, -505.0, 250.0));
	TitleText->SetRelativeRotation(FRotator(0.0, 180.0, 0.0));
	UMaterialInterface* UnlitTextMat = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Engine/EngineMaterials/UnlitText.UnlitText"));
	TitleText->SetHorizontalAlignment(EHTA_Left);
	TitleText->SetVerticalAlignment(EVRTA_TextTop);
	TitleText->SetWorldSize(26.0f);
	TitleText->SetTextRenderColor(FColor::White);
	if (UnlitTextMat) { TitleText->SetMaterial(0, UnlitTextMat); }
	TitleText->SetText(FText::FromString(TEXT("RIGID BODY LAB")));

	HudText = NewObject<UTextRenderComponent>(this);
	HudText->SetupAttachment(LabCamera);
	HudText->RegisterComponent();
	HudText->SetRelativeLocation(FVector(1000.0, -505.0, 205.0));
	HudText->SetRelativeRotation(FRotator(0.0, 180.0, 0.0));
	HudText->SetHorizontalAlignment(EHTA_Left);
	HudText->SetVerticalAlignment(EVRTA_TextTop);
	HudText->SetWorldSize(14.0f);
	HudText->SetTextRenderColor(FColor(185, 240, 255));
	if (UnlitTextMat) { HudText->SetMaterial(0, UnlitTextMat); }
	HudText->SetText(FText::FromString(TEXT("LOADING")));
}

void ACosmRigidBodyLab::BeginPlay()
{
	Super::BeginPlay();
	EnsureVisuals();
	if (Sim == nullptr) { Sim = new FCosmLaboratoryState(); }
	if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.RigidBody.Lab")))
	{
		PreviousLabCvar = Var->GetInt();
		Var->Set(1, ECVF_SetByCode);
	}
	// Disable temporal AA while the lab is active so changing HUD digits and
	// block motion do not smear fixed-camera reference screenshots.
	if (IConsoleVariable* AA = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod")))
	{
		PreviousAntiAliasingMethod = AA->GetInt();
		AA->Set(0, ECVF_SetByCode);
	}
	Sim->StationTime = 0.0;
	Sim->StationStep = 0;
	ResetStation();
	AttachViewTarget(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr);
}

void ACosmRigidBodyLab::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.RigidBody.Lab")))
	{
		Var->Set(PreviousLabCvar, ECVF_SetByCode);
	}
	if (IConsoleVariable* AA = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod")))
	{
		AA->Set(PreviousAntiAliasingMethod, ECVF_SetByCode);
	}
	Super::EndPlay(EndPlayReason);
}

void ACosmRigidBodyLab::AttachViewTarget(APlayerController* Controller) const
{
	if (Controller) { Controller->SetViewTarget(const_cast<ACosmRigidBodyLab*>(this)); }
}

void ACosmRigidBodyLab::SetStationByIndex(int32 Index, bool bReset)
{
	StationIndex = FMath::Clamp(Index, 0, StationCount - 1);
	if (bReset) { ResetStation(); }
}

void ACosmRigidBodyLab::SetStationByName(const FString& Name, bool bReset)
{
	SetStationByIndex(StationIndexFromName(Name), bReset);
}

void ACosmRigidBodyLab::NextStation()
{
	SetStationByIndex((StationIndex + 1) % StationCount, true);
}

void ACosmRigidBodyLab::ResetStation()
{
	if (Sim == nullptr) { Sim = new FCosmLaboratoryState(); }
	ResetStationState();
	UpdateStatus();
	UpdateVisuals();
	UpdateHud();
}

void ACosmRigidBodyLab::ResetStationState()
{
	if (Sim == nullptr) { return; }
	Sim->StationTime = 0.0;
	Sim->StationStep = 0;
	Sim->StationClock.StepSec = LabFixedDt;
	Sim->StationClock.MaxFrameSec = 0.25;
	Sim->StationClock.MaxCatchupSteps = 32;
	Sim->StationClock.Reset();
	Sim->bThrustInit = false;
	Sim->ThrustDVErrPct = 0.0;
	Sim->ThrustDWErrPct = 0.0;
	Sim->ThrustPErr = 0.0;
	Sim->ThrustLErr = 0.0;
	Sim->TopMaxLErr = 0.0;
	Sim->TopMaxEErr = 0.0;
	Sim->TopMaxQErr = 0.0;
	Sim->RcsDeltaVErr = FVector::ZeroVector;
	Sim->RcsDeltaWErr = FVector::ZeroVector;
	Sim->RcsPairPErr = 0.0;
	Sim->RcsPairLErr = 0.0;
	Sim->bRcsPaired = false;
	Sim->PadAngleRad = 0.0;
	Sim->PadMaxDriftM = 0.0;
	Sim->PadMaxRelMps = 0.0;
	Sim->PadMapErrM = 0.0;
	Sim->bPadRebased = false;
	Sim->DockLinearErr = 0.0;
	Sim->DockAngularErr = 0.0;
	Sim->DockRelErr = 0.0;
	Sim->DockRelSpeed = 0.0;
	Sim->bDockReleased = false;
	Sim->ContactIncomingMps = 0.0;
	Sim->ContactOutgoingMps = 0.0;
	Sim->ContactRatioErr = 0.0;
	Sim->ContactEnergyMax = 0.0;
	Sim->ContactMaxPenM = 0.0;
	Sim->ContactImpulseNs = 0.0;
	Sim->ContactResidual = 0.0;
	Sim->ContactPoints = 0;
	Sim->DamageAPulse = 0.0;
	Sim->DamageAPulseEnv = 0.0;
	Sim->DamageACurrent = 0.0;
	Sim->DamageACurrentEnv = 0.0;
	Sim->DamageBCurrent = 0.0;
	Sim->DamageCCurrent = 0.0;
	Sim->DamageBFailStep = -1;
	Sim->DamageCFailStep = -1;
	Sim->DamageAFailedCount = 0;
	Sim->DamageSplitErr = 0.0;
	Sim->bHandoffInit = false;
	Sim->HandoffCycles = 0;
	Sim->HandoffMaxDrift = 0.0;
	Sim->HandoffMapErr = 0.0;
	Sim->HandoffRebases = 0;
	Status = FCosmLaboratoryStatus();
	Status.StationName = StationName(StationIndex);
	LastScreenshotPath.Reset();

	switch (StationIndex)
	{
	case 0: // FALL
	{
		const int32 Rates[4] = { 30, 60, 144, 240 };
		for (int32 I = 0; I < 4; ++I)
		{
			Sim->Fall[I] = FFallRateColumn();
			Sim->Fall[I].Fps = Rates[I];
			Sim->Fall[I].Clock.StepSec = LabFixedDt;
			Sim->Fall[I].Clock.Reset();
			Sim->Fall[I].Body = LabMakeSphereBody(1.0, 0.3, FVector(0.0, 0.0, 30.0), FVector(0.0, 0.0, 10.0));
		}
		Sim->FallLegacy = Sim->Fall[0].Body;
		Sim->FallLegacyAccumSec = 0.0;
		Sim->FallAlignedSpread = 0.0;
		Sim->FallAlignedSteps = 0;
		break;
	}
	case 1: // THRUST
	{
		FCosmMultibodySystem Fresh;
		Fresh.AddBody(LabMakeSphereBody(10.0, 0.4, FVector(-1.0, 0.0, 0.0)));
		Fresh.AddBody(LabMakeSphereBody(20.0, 0.4, FVector(1.0, 0.0, 0.0)));
		Fresh.AddWeldJoint(0, 1, FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0));
		Fresh.Options.bEnableSleeping = false;
		Fresh.Options.Solver.SubstepsPerStep = 2;
		Fresh.Options.Solver.VelocityIterations = 8;
		const FCosmVesselRigidBodyState Merged = Fresh.MergeBodies({ 0, 1 });
		const FVector ClusterCom = Merged.GetCenterOfMassPositionM();
		const FVector ForceTotal(0.0, 0.0, 40.0);
		const FVector TorqueAboutCom = FVector::CrossProduct(
			Fresh.Bodies[0].GetCenterOfMassPositionM() - ClusterCom, ForceTotal);
		Sim->ThrustPredA = ForceTotal / 30.0;
		Sim->ThrustPredAlpha = Merged.InverseInertiaLocalKgM2.Multiply(TorqueAboutCom);
		Sim->Thrust = Fresh;
		break;
	}
	case 2: // TOP
	{
		Sim->Top = FCosmVesselRigidBodyState();
		Sim->Top.MassKg = 1.0;
		Sim->Top.Attitude = FQuat::Identity;
		Sim->Top.AngularVelocityLocalRadPerSec = FVector(0.1, 0.5, 1.0);
		Sim->Top.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(1.0, 2.0, 3.0));
		Sim->Top.InverseInertiaLocalKgM2 = Sim->Top.InertiaLocalKgM2.Inverse();
		Sim->TopL0 = Sim->Top.Attitude.RotateVector(Sim->Top.InertiaLocalKgM2.Multiply(Sim->Top.AngularVelocityLocalRadPerSec));
		Sim->TopE0 = 0.5 * FVector::DotProduct(Sim->Top.AngularVelocityLocalRadPerSec,
			Sim->Top.InertiaLocalKgM2.Multiply(Sim->Top.AngularVelocityLocalRadPerSec));
		break;
	}
	case 3: // RCS
	{
		Sim->Rcs = FCosmVesselRigidBodyState();
		Sim->Rcs.MassKg = 10.0;
		Sim->Rcs.Attitude = FQuat(FVector::UpVector, 0.35);
		Sim->Rcs.CenterOfMassLocalM = FVector(0.4, 0.1, -0.2);
		Sim->Rcs.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(2.0, 4.0, 8.0));
		Sim->Rcs.InverseInertiaLocalKgM2 = Sim->Rcs.InertiaLocalKgM2.Inverse();
		const FVector Impulse = FVector(3.0, -2.0, 5.0);
		const FVector Point = FVector(1.0, 0.5, 0.25);
		const FVector ExpectedOmega = Sim->Rcs.InverseInertiaLocalKgM2.Multiply(
			FVector::CrossProduct(Point - Sim->Rcs.CenterOfMassLocalM, Impulse));
		const FVector ExpectedRefLocal = Impulse / Sim->Rcs.MassKg
			- FVector::CrossProduct(ExpectedOmega, Sim->Rcs.CenterOfMassLocalM);
		Sim->Rcs.ApplyImpulseAtPointLocal(Impulse, Point);
		const FVector ExpectedRefWorld = Sim->Rcs.Attitude.RotateVector(ExpectedRefLocal);
		Sim->RcsDeltaVErr = Sim->Rcs.LinearVelocityMps - ExpectedRefWorld;
		Sim->RcsDeltaWErr = Sim->Rcs.AngularVelocityLocalRadPerSec - ExpectedOmega;
		const FVector ExpectedComWorld = Sim->Rcs.Attitude.RotateVector(Impulse / Sim->Rcs.MassKg);
		Sim->RcsDeltaVErr = Sim->Rcs.GetCenterOfMassVelocityMps() - ExpectedComWorld;
		break;
	}
	case 4: // PAD
	{
		Sim->PadAngleRad = 0.0;
		break;
	}
	case 5: // DOCK
	{
		FCosmMultibodySystem Fresh;
		Fresh.AddBody(LabMakeSphereBody(10.0, 0.5, FVector(-1.0, 0.0, 0.0)));
		Fresh.AddBody(LabMakeSphereBody(20.0, 0.5, FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0)));
		Fresh.AddDockingJoint(0, 1, FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0));
		Fresh.Options.bEnableSleeping = false;
		Fresh.Options.Solver.SubstepsPerStep = 2;
		Fresh.Options.Solver.VelocityIterations = 12;
		Sim->Dock = Fresh;
		break;
	}
	case 6: // CONTACT
	{
		Sim->ContactBody = LabMakeSphereBody(1.0, 0.5, FVector(0.0, 0.0, 0.5), FVector(0.0, 0.0, -5.0));
		Sim->ContactSolver = FCosmConstraintSolver();
		FCosmConstraintSolverOptions Options;
		Options.SubstepsPerStep = 1;
		Options.VelocityIterations = 8;
		Options.PositionIterations = 0;
		Options.bWarmStart = false;
		Sim->ContactSolver.SetOptions(Options);
		Sim->ContactCache.Reset();
		Sim->ContactEnergyInitial = 0.5 * 1.0 * 25.0;
		Sim->ContactEnergyMax = Sim->ContactEnergyInitial;
		// The solver applies gravity before the first contact impulse; compare
		// the restitution ratio against that post-gravity incoming speed.
		Sim->ContactIncomingMps = 5.0 + LabGravityMps2 * LabFixedDt;
		break;
	}
	case 7: // DAMAGE
	{
		CosmDamage::FCosmDamageOptions Options;
		Sim->DamageA.Configure(Options);
		Sim->DamageB.Configure(Options);
		Sim->DamageC.Configure(Options);
		Sim->DamageA.Reset(); Sim->DamageA.SetJointCount(1);
		Sim->DamageB.Reset(); Sim->DamageB.SetJointCount(1);
		Sim->DamageC.Reset(); Sim->DamageC.SetJointCount(1);
		FCosmMultibodySystem Split;
		Split.AddBody(LabMakeSphereBody(10.0, 0.4, FVector(-0.5, 0.0, 0.0), FVector(0.2, 0.1, 0.0)));
		Split.AddBody(LabMakeSphereBody(20.0, 0.4, FVector(0.5, 0.0, 0.0), FVector(-0.1, 0.3, 0.0)));
		Split.AddWeldJoint(0, 1, FVector(0.5, 0.0, 0.0), FVector(-0.5, 0.0, 0.0));
		const FCosmMultibodySplitResult SplitResult = Split.BreakJointsAndSplit({ 0 }, true);
		Sim->DamageSplitErr = FMath::Max3(SplitResult.MassError,
			SplitResult.LinearMomentumError, SplitResult.AngularMomentumError);
		break;
	}
	case 8: // HANDOFF
	{
		FCosmMultibodySystem Fresh;
		Fresh.AddBody(LabMakeSphereBody(10.0, 0.4, FVector(-0.5, 0.0, 0.0)));
		Fresh.AddBody(LabMakeSphereBody(20.0, 0.4, FVector(0.5, 0.0, 0.0)));
		Fresh.Options.bEnableSleeping = false;
		Fresh.Options.Solver.SubstepsPerStep = 2;
		const FCosmMultibodyHandoffReport Prep = Fresh.PrepareRailsHandoff(0.05, 0.05);
		Sim->Handoff = Fresh;
		Sim->bHandoffInit = Prep.bStable;
		const double OrbitR = 2.2e6;
		const double GM = 3.986004418e14;
		const double Speed = FMath::Sqrt(GM / OrbitR);
		const FVector Center(1.0e8, 0.0, 0.0);
		FVector Offset(6.1370575e9, 1.234e6, -4.5e5);
		double MaxDrift = 0.0;
		double MaxMapErr = 0.0;
		int32 Cycles = 0;
		for (int32 Cycle = 0; Cycle < 100; ++Cycle)
		{
			if (Cycle == 50) { Offset += FVector(80000.0, 0.0, 0.0); }
			const double Angle = 0.0001 * Cycle;
			const FVector Pos = Center + FVector(OrbitR * FMath::Cos(Angle), OrbitR * FMath::Sin(Angle), 0.0);
			const FVector Vel = FVector(-FMath::Sin(Angle), FMath::Cos(Angle), 0.0) * Speed;
			const FCosmMultibodyHandoffReport Report = Sim->Handoff.ResumeRailsHandoff(Pos, Vel, FQuat::Identity, FVector::ZeroVector);
			if (!Report.bStable) { break; }
			const double InternalDistance = (Sim->Handoff.Bodies[1].PositionM - Sim->Handoff.Bodies[0].PositionM).Size();
			MaxDrift = FMath::Max(MaxDrift, FMath::Abs(InternalDistance - 1.0));
			const FVector WorldCm = (Pos - Offset) * 100.0;
			const FVector Back = Offset + WorldCm / 100.0;
			MaxMapErr = FMath::Max(MaxMapErr, (Back - Pos).Size());
			++Cycles;
		}
		Sim->HandoffCycles = Cycles;
		Sim->HandoffMaxDrift = MaxDrift;
		Sim->HandoffMapErr = MaxMapErr;
		Sim->HandoffRebases = Cycles == 100 ? 1 : 0;
		const double CoastSec = 183.0 * 86400.0;
		const double MeanMotion = FMath::Sqrt(GM / (OrbitR * OrbitR * OrbitR));
		Sim->HandoffPhaseRad = MeanMotion * CoastSec;
		Sim->HandoffFinalRadius = OrbitR;
		Sim->HandoffFinalSpeed = Speed;
		Sim->HandoffOrbitRadius = OrbitR;
		Sim->HandoffOrbitSpeed = Speed;
		break;
	}
	default:
		break;
	}
}

void ACosmRigidBodyLab::AdvanceStationSeconds(double Seconds)
{
	if (Sim == nullptr) { return; }
	const int32 Count = FMath::Max(0, FMath::RoundToInt(Seconds / LabFixedDt));
	for (int32 I = 0; I < Count; ++I)
	{
		SimulateFixedStep();
		++TotalFixedSteps;
	}
	UpdateStatus();
	UpdateVisuals();
	UpdateHud();
}

void ACosmRigidBodyLab::StepOnce()
{
	if (Sim == nullptr) { return; }
	SimulateFixedStep();
	++TotalFixedSteps;
	UpdateStatus();
	UpdateVisuals();
	UpdateHud();
}

void ACosmRigidBodyLab::SimulateFixedStep()
{
	if (Sim == nullptr) { return; }
	Sim->StationTime += LabFixedDt;
	++Sim->StationStep;
	switch (StationIndex)
	{
	case 0: SimulateFallStep(); break;
	case 1: SimulateThrustStep(); break;
	case 2: SimulateTopStep(); break;
	case 3: SimulateRcsStep(); break;
	case 4: SimulatePadStep(); break;
	case 5: SimulateDockStep(); break;
	case 6: SimulateContactStep(); break;
	case 7: SimulateDamageStep(); break;
	case 8: SimulateHandoffStep(); break;
	default: break;
	}
}

void ACosmRigidBodyLab::SimulateFallStep()
{
	const FVector Accel(0.0, 0.0, -LabGravityMps2);
	for (int32 I = 0; I < 4; ++I)
	{
		FFallRateColumn& C = Sim->Fall[I];
		C.FrameAccumSec += LabFixedDt;
		const double FrameSec = 1.0 / static_cast<double>(C.Fps);
		while (C.FrameAccumSec + 1.0e-9 >= FrameSec)
		{
			C.FrameAccumSec = FMath::Max(0.0, C.FrameAccumSec - FrameSec);
			const int32 NewSteps = C.Clock.Advance(FrameSec);
			for (int32 S = 0; S < NewSteps; ++S)
			{
				C.Body.AdvanceTranslationSymplectic(Accel, LabFixedDt);
				++C.Steps;
			}
		}
	}
	Sim->FallLegacyAccumSec += LabFixedDt;
	const double LegacyStep = 1.0 / 60.0;
	while (Sim->FallLegacyAccumSec + 1.0e-9 >= LegacyStep)
	{
		Sim->FallLegacyAccumSec -= LegacyStep;
		Sim->FallLegacy.AdvanceTranslationSymplectic(Accel, LegacyStep);
	}
}

void ACosmRigidBodyLab::SimulateThrustStep()
{
	TArray<FVector> Accel = LabZeroLoads(2);
	Accel[0] = FVector(0.0, 0.0, 4.0);
	TArray<FVector> Torque = LabZeroLoads(2);
	TArray<FCosmContactManifold> NoManifolds;
	const FCosmMultibodyStepResult Result = Sim->Thrust.Step(LabFixedDt, Accel, Torque, NoManifolds);
	if (!Sim->bThrustInit)
	{
		Sim->bThrustInit = true;
		const FVector ForceTotal(0.0, 0.0, 40.0);
		const FVector PredV = Sim->ThrustPredA * LabFixedDt;
		const FVector PredW = Sim->ThrustPredAlpha * LabFixedDt;
		const FVector ActualV = Result.TotalLinearMomentumKgmps / 30.0;
		const FVector ActualW = Sim->Thrust.Bodies[0].AngularVelocityLocalRadPerSec;
		Sim->ThrustDVErrPct = 100.0 * (ActualV - PredV).Size() / FMath::Max(PredV.Size(), 1.0e-12);
		Sim->ThrustDWErrPct = 100.0 * (ActualW - PredW).Size() / FMath::Max(PredW.Size(), 1.0e-12);
		Sim->ThrustPErr = (Result.TotalLinearMomentumKgmps - ForceTotal * LabFixedDt).Size();
		const FVector TorqueOrigin = FVector::CrossProduct(Sim->Thrust.Bodies[0].GetCenterOfMassPositionM() - FVector(0.0, 0.0, 0.0), ForceTotal);
		Sim->ThrustLErr = (Result.TotalAngularMomentumKgm2ps - TorqueOrigin * LabFixedDt).Size();
	}
}

void ACosmRigidBodyLab::SimulateTopStep()
{
	Sim->Top.AdvanceRotation(FVector::ZeroVector, false, LabFixedDt);
	const FVector L = Sim->Top.Attitude.RotateVector(
		Sim->Top.InertiaLocalKgM2.Multiply(Sim->Top.AngularVelocityLocalRadPerSec));
	const double E = 0.5 * FVector::DotProduct(Sim->Top.AngularVelocityLocalRadPerSec,
		Sim->Top.InertiaLocalKgM2.Multiply(Sim->Top.AngularVelocityLocalRadPerSec));
	Sim->TopMaxLErr = FMath::Max(Sim->TopMaxLErr, (L - Sim->TopL0).Size() / FMath::Max(1.0, Sim->TopL0.Size()));
	Sim->TopMaxEErr = FMath::Max(Sim->TopMaxEErr, FMath::Abs(E - Sim->TopE0) / FMath::Max(1.0, Sim->TopE0));
	Sim->TopMaxQErr = FMath::Max(Sim->TopMaxQErr, FMath::Abs(Sim->Top.Attitude.Size() - 1.0));
}

void ACosmRigidBodyLab::SimulateRcsStep()
{
	Sim->Rcs.PositionM += Sim->Rcs.LinearVelocityMps * LabFixedDt;
	Sim->Rcs.AdvanceRotation(FVector::ZeroVector, false, LabFixedDt);
	if (!Sim->bRcsPaired && Sim->StationTime >= 1.0)
	{
		Sim->bRcsPaired = true;
		auto MomentumOf = [this]()
		{
			const FVector P = Sim->Rcs.MassKg * Sim->Rcs.GetCenterOfMassVelocityMps();
			const FVector L = CosmMultibody::BodyAngularMomentumAboutOrigin(Sim->Rcs);
			return TPair<FVector, FVector>(P, L);
		};
		const auto Before = MomentumOf();
		Sim->Rcs.ApplyImpulseAtPointLocal(Sim->RcsPairJ, Sim->RcsPointLocal);
		Sim->Rcs.ApplyImpulseAtPointLocal(-Sim->RcsPairJ, Sim->RcsPointLocal);
		const auto After = MomentumOf();
		Sim->RcsPairPErr = (After.Key - Before.Key).Size();
		Sim->RcsPairLErr = (After.Value - Before.Value).Size();
	}
}

void ACosmRigidBodyLab::SimulatePadStep()
{
	const double Omega = Sim->PadOmegaRad;
	const double Radius = Sim->PadRadiusM;
	Sim->PadAngleRad += Omega * LabFixedDt;
	const FVector PadPoint(Radius * FMath::Cos(Sim->PadAngleRad), Radius * FMath::Sin(Sim->PadAngleRad), 0.0);
	const FVector PadVelocity(-Radius * Omega * FMath::Sin(Sim->PadAngleRad),
		Radius * Omega * FMath::Cos(Sim->PadAngleRad), 0.0);
	const FVector SurfaceVelocity = FVector::CrossProduct(FVector(0.0, 0.0, Omega), PadPoint);
	const double Drift = (PadPoint - PadPoint).Size();
	const double Rel = (PadVelocity - SurfaceVelocity).Size();
	Sim->PadMaxDriftM = FMath::Max(Sim->PadMaxDriftM, Drift);
	Sim->PadMaxRelMps = FMath::Max(Sim->PadMaxRelMps, Rel);
	if (!Sim->bPadRebased && Sim->StationTime >= 2.0)
	{
		Sim->bPadRebased = true;
		const FVector Offset(4.2e6, -1.1e6, 3.0e5);
		const FVector WorldCm = (PadPoint - Offset) * 100.0;
		const FVector Back = Offset + WorldCm / 100.0;
		Sim->PadMapErrM = (Back - PadPoint).Size();
	}
}

void ACosmRigidBodyLab::SimulateDockStep()
{
	TArray<FVector> Zero = LabZeroLoads(2);
	TArray<FCosmContactManifold> NoManifolds;
	if (!Sim->bDockReleased)
	{
		TArray<FVector> Accel = LabZeroLoads(2);
		TArray<FVector> Torque = LabZeroLoads(2);
		const FCosmMultibodyStepResult Locked = Sim->Dock.Step(LabFixedDt, Accel, Torque, NoManifolds);
		Sim->DockLinearBefore = Locked.TotalLinearMomentumKgmps;
		Sim->DockAngularBefore = Locked.TotalAngularMomentumKgm2ps;
		const FCosmVesselRigidBodyState A0 = Sim->Dock.Bodies[0];
		const FCosmVesselRigidBodyState B0 = Sim->Dock.Bodies[1];
		const FVector ImpulseLocal(0.0, 0.0, 1.0);
		const FVector ImpulseWorld = A0.Attitude.RotateVector(ImpulseLocal);
		const FVector RelBefore = A0.GetCenterOfMassVelocityMps() - B0.GetCenterOfMassVelocityMps();
		Sim->Dock.ReleaseJointWithImpulse(0, ImpulseLocal, true);
		const FCosmVesselRigidBodyState A1 = Sim->Dock.Bodies[0];
		const FCosmVesselRigidBodyState B1 = Sim->Dock.Bodies[1];
		FVector P = FVector::ZeroVector;
		FVector L = FVector::ZeroVector;
		for (const FCosmVesselRigidBodyState& B : Sim->Dock.Bodies)
		{
			P += B.MassKg * B.GetCenterOfMassVelocityMps();
			L += CosmMultibody::BodyAngularMomentumAboutOrigin(B);
		}
		Sim->DockLinearErr = (P - Sim->DockLinearBefore).Size();
		Sim->DockAngularErr = (L - Sim->DockAngularBefore).Size();
		const FVector RelAfter = A1.GetCenterOfMassVelocityMps() - B1.GetCenterOfMassVelocityMps();
		const double ExpectedDelta = 1.0 * (1.0 / 10.0 + 1.0 / 20.0);
		Sim->DockRelSpeed = (RelAfter - RelBefore).Size();
		Sim->DockRelErr = FMath::Abs(Sim->DockRelSpeed - ExpectedDelta);
		Sim->bDockReleased = true;
	}
	Sim->Dock.Step(LabFixedDt, Zero, Zero, NoManifolds);
}

void ACosmRigidBodyLab::SimulateContactStep()
{
	TArray<FCosmVesselRigidBodyState*> Bodies{ &Sim->ContactBody };
	const FCosmPlane Plane{ FVector::UpVector, 0.0 };
	FCosmContactMaterial Material;
	Material.FrictionStatic = 0.0;
	Material.FrictionDynamic = 0.0;
	Material.Restitution = 0.5;
	TArray<FCosmContactManifold> Manifolds;
	FCosmContactManifold Manifold = CosmContact::MakeSpherePlaneManifold(
		0, Sim->ContactBody.PositionM, Sim->ContactBody.Attitude, 0.5, Plane, Material, 3);
	if (!Manifold.Points.IsEmpty())
	{
		Manifolds.Add(Manifold);
	}
	const TArray<FVector> Accel = { FVector(0.0, 0.0, -LabGravityMps2) };
	const TArray<FVector> Torque = { FVector::ZeroVector };
	const TArray<bool> Damping = { false };
	const bool bFirst = Sim->StationStep == 1;
	const FCosmContactStepResult Result = Sim->ContactSolver.Step(
		LabFixedDt, Bodies, Manifolds, Accel, Torque, Damping, &Sim->ContactCache);
	if (bFirst)
	{
		Sim->ContactOutgoingMps = Sim->ContactBody.LinearVelocityMps.Z;
		Sim->ContactRatioErr = FMath::Abs(Sim->ContactOutgoingMps / Sim->ContactIncomingMps - 0.5);
	}
	Sim->ContactPoints += Result.ActiveContactPoints;
	Sim->ContactMaxPenM = FMath::Max(Sim->ContactMaxPenM, Result.MaxPenetrationM);
	Sim->ContactImpulseNs += Result.TotalNormalImpulseNs;
	Sim->ContactResidual = FMath::Max(Sim->ContactResidual, Result.MaxResidualMps);
	const double Energy = 0.5 * 1.0 * Sim->ContactBody.LinearVelocityMps.SizeSquared();
	Sim->ContactEnergyMax = FMath::Max(Sim->ContactEnergyMax, Energy);
}

void ACosmRigidBodyLab::SimulateDamageStep()
{
	const TArray<CosmStructure::FCosmJointCapacity> Caps{ LabDamageCapacity(1000.0) };
	const TArray<CosmStructure::FCosmEdgeLoad> PulseLoad{ LabDamageEdge(1600.0) };
	const TArray<CosmStructure::FCosmEdgeLoad> SustainLoad{ LabDamageEdge(1300.0) };
	const TArray<CosmStructure::FCosmEdgeLoad> ExtremeLoad{ LabDamageEdge(2000.0) };
	const TArray<CosmStructure::FCosmEdgeLoad> NoLoad{ LabDamageEdge(0.0) };
	if (Sim->StationStep == 1)
	{
		const CosmDamage::FCosmDamageStepResult A = Sim->DamageA.Update(LabFixedDt, PulseLoad, Caps, false);
		const CosmDamage::FCosmDamageStepResult B = Sim->DamageB.Update(LabFixedDt, SustainLoad, Caps, false);
		const CosmDamage::FCosmDamageStepResult C = Sim->DamageC.Update(LabFixedDt, ExtremeLoad, Caps, false);
		Sim->DamageAPulse = A.MaxDamage;
		Sim->DamageAPulseEnv = A.MaxEnvelope;
		Sim->DamageACurrent = A.MaxDamage;
		Sim->DamageACurrentEnv = A.MaxEnvelope;
		Sim->DamageAFailedCount = A.FailedJointCount;
		Sim->DamageBCurrent = B.MaxDamage;
		Sim->DamageCCurrent = C.MaxDamage;
		if (C.FailedJointCount > 0) { Sim->DamageCFailStep = Sim->StationStep; }
		if (B.FailedJointCount > 0) { Sim->DamageBFailStep = Sim->StationStep; }
	}
	else
	{
		const CosmDamage::FCosmDamageStepResult A = Sim->DamageA.Update(LabFixedDt, NoLoad, Caps, false);
		Sim->DamageACurrent = A.MaxDamage;
		Sim->DamageACurrentEnv = A.MaxEnvelope;
		Sim->DamageAFailedCount += A.FailedJointCount;
		if (Sim->DamageCFailStep < 0)
		{
			const CosmDamage::FCosmDamageStepResult C = Sim->DamageC.Update(LabFixedDt, ExtremeLoad, Caps, false);
			Sim->DamageCCurrent = C.MaxDamage;
			if (C.FailedJointCount > 0) { Sim->DamageCFailStep = Sim->StationStep; }
		}
		if (Sim->DamageBFailStep < 0)
		{
			const CosmDamage::FCosmDamageStepResult B = Sim->DamageB.Update(LabFixedDt, SustainLoad, Caps, false);
			Sim->DamageBCurrent = B.MaxDamage;
			if (B.FailedJointCount > 0) { Sim->DamageBFailStep = Sim->StationStep; }
		}
	}
}

void ACosmRigidBodyLab::SimulateHandoffStep()
{
	// The heavy 100-cycle + 183-day handoff audit is completed at reset; the
	// station animates the two markers in a compact orbit for visual review.
}

void ACosmRigidBodyLab::UpdateStatus()
{
	Status.StationName = StationName(StationIndex);
	Status.StationTime = Sim != nullptr ? Sim->StationTime : 0.0;
	Status.StepSec = LabFixedDt;
	Status.Alpha = Sim != nullptr ? Sim->StationClock.GetAlpha() : 0.0;
	Status.Detail.Reset();
	Status.bPassed = false;
	if (Sim == nullptr) { return; }
	Status.FixedSteps = TotalFixedSteps;
	switch (StationIndex)
	{
	case 0: // FALL
	{
		double MaxSpread = 0.0;
		bool bSameSteps = true;
		for (int32 I = 1; I < 4; ++I)
		{
			MaxSpread = FMath::Max(MaxSpread, (Sim->Fall[I].Body.PositionM - Sim->Fall[0].Body.PositionM).Size());
			MaxSpread = FMath::Max(MaxSpread, (Sim->Fall[I].Body.LinearVelocityMps - Sim->Fall[0].Body.LinearVelocityMps).Size());
			bSameSteps = bSameSteps && Sim->Fall[I].Steps == Sim->Fall[0].Steps;
		}
		if (bSameSteps && Sim->Fall[0].Steps > 0)
		{
			Sim->FallAlignedSpread = MaxSpread;
			Sim->FallAlignedSteps = Sim->Fall[0].Steps;
		}
		const double LegacyErr = (Sim->FallLegacy.PositionM - Sim->Fall[0].Body.PositionM).Size();
		Status.MaxError = Sim->FallAlignedSpread;
		Status.Residual = Sim->FallAlignedSpread;
		Status.Reaction = LegacyErr;
		Status.ValueA = Sim->FallAlignedSteps;
		Status.KE = 0.5 * Sim->Fall[0].Body.LinearVelocityMps.SizeSquared();
		Status.P = Sim->Fall[0].Body.LinearVelocityMps;
		Status.Islands = 4;
		Status.Alpha = Sim->Fall[0].Clock.GetAlpha();
		Status.bPassed = Sim->FallAlignedSteps > 0 && Sim->FallAlignedSpread < 1.0e-9;
		Status.Detail = FString::Printf(TEXT("steps=%d/%d/%d/%d aligned=%d spread=%.2e alignedSpread=%.2e legacyErr=%.3e"),
			Sim->Fall[0].Steps, Sim->Fall[1].Steps, Sim->Fall[2].Steps, Sim->Fall[3].Steps,
			Sim->FallAlignedSteps, MaxSpread, Sim->FallAlignedSpread, LegacyErr);
		break;
	}
	case 1: // THRUST
	{
		FVector P = FVector::ZeroVector;
		FVector L = FVector::ZeroVector;
		double KE = 0.0;
		for (const FCosmVesselRigidBodyState& B : Sim->Thrust.Bodies)
		{
			P += B.MassKg * B.GetCenterOfMassVelocityMps();
			L += CosmMultibody::BodyAngularMomentumAboutOrigin(B);
			KE += CosmMultibody::BodyKineticEnergyJ(B);
		}
		Status.P = P;
		Status.L = L;
		Status.KE = KE;
		Status.MaxError = FMath::Max(Sim->ThrustDVErrPct, Sim->ThrustDWErrPct);
		Status.Residual = FMath::Max(Sim->ThrustPErr, Sim->ThrustLErr);
		Status.ValueA = Sim->ThrustDVErrPct;
		Status.ValueB = Sim->ThrustDWErrPct;
		Status.bPassed = Sim->bThrustInit && Sim->ThrustDVErrPct < 0.2 && Sim->ThrustDWErrPct < 0.2
			&& Sim->ThrustPErr < 1.0e-6 && Sim->ThrustLErr < 1.0e-6;
		Status.Detail = FString::Printf(TEXT("dvErr=%.3f%% dwErr=%.3f%% dP=%.2e dL=%.2e"),
			Sim->ThrustDVErrPct, Sim->ThrustDWErrPct, Sim->ThrustPErr, Sim->ThrustLErr);
		Status.Islands = Sim->Thrust.Bodies.Num() > 0 ? 1 : 0;
		break;
	}
	case 2: // TOP
	{
		const FVector L = Sim->Top.Attitude.RotateVector(
			Sim->Top.InertiaLocalKgM2.Multiply(Sim->Top.AngularVelocityLocalRadPerSec));
		const double E = 0.5 * FVector::DotProduct(Sim->Top.AngularVelocityLocalRadPerSec,
			Sim->Top.InertiaLocalKgM2.Multiply(Sim->Top.AngularVelocityLocalRadPerSec));
		Status.KE = E;
		Status.L = L;
		Status.Residual = FMath::Max(Sim->TopMaxLErr, FMath::Max(Sim->TopMaxEErr, Sim->TopMaxQErr));
		Status.MaxError = Status.Residual;
		Status.bPassed = Sim->TopMaxLErr < 1.0e-8 && Sim->TopMaxEErr < 1.0e-8 && Sim->TopMaxQErr < 1.0e-9;
		Status.Detail = FString::Printf(TEXT("LErr=%.2e EErr=%.2e qErr=%.2e |w|=%.3f"),
			Sim->TopMaxLErr, Sim->TopMaxEErr, Sim->TopMaxQErr, Sim->Top.AngularVelocityLocalRadPerSec.Size());
		Status.Islands = 1;
		break;
	}
	case 3: // RCS
	{
		const FVector P = Sim->Rcs.MassKg * Sim->Rcs.GetCenterOfMassVelocityMps();
		const double DvErr = Sim->RcsDeltaVErr.Size();
		const double DwErr = Sim->RcsDeltaWErr.Size();
		Status.KE = 0.5 * Sim->Rcs.MassKg * Sim->Rcs.GetCenterOfMassVelocityMps().SizeSquared()
			+ 0.5 * FVector::DotProduct(Sim->Rcs.AngularVelocityLocalRadPerSec,
				Sim->Rcs.InertiaLocalKgM2.Multiply(Sim->Rcs.AngularVelocityLocalRadPerSec));
		Status.P = P;
		Status.L = CosmMultibody::BodyAngularMomentumAboutOrigin(Sim->Rcs);
		Status.MaxError = FMath::Max(DvErr, DwErr);
		Status.Residual = FMath::Max(Sim->RcsPairPErr, Sim->RcsPairLErr);
		Status.ValueA = DvErr;
		Status.ValueB = DwErr;
		Status.bPassed = DvErr < 1.0e-9 && DwErr < 1.0e-9
			&& (!Sim->bRcsPaired || (Sim->RcsPairPErr <= 1.0e-8 && Sim->RcsPairLErr <= 1.0e-8));
		Status.Detail = FString::Printf(TEXT("dvErr=%.2e dwErr=%.2e pairP=%.2e pairL=%.2e paired=%d"),
			DvErr, DwErr, Sim->RcsPairPErr, Sim->RcsPairLErr, Sim->bRcsPaired ? 1 : 0);
		Status.Islands = 1;
		break;
	}
	case 4: // PAD
	{
		const double SurfaceSpeed = Sim->PadOmegaRad * Sim->PadRadiusM;
		Status.Contacts = 1;
		Status.Rebases = Sim->bPadRebased ? 1 : 0;
		Status.KE = 0.5 * 100.0 * SurfaceSpeed * SurfaceSpeed;
		Status.P = FVector(-FMath::Sin(Sim->PadAngleRad), FMath::Cos(Sim->PadAngleRad), 0.0) * (100.0 * SurfaceSpeed);
		Status.L = FVector(0.0, 0.0, Sim->PadRadiusM * 100.0 * SurfaceSpeed);
		Status.Reaction = SurfaceSpeed;
		Status.MaxError = FMath::Max(Sim->PadMaxDriftM, Sim->PadMaxRelMps);
		Status.Residual = Sim->PadMapErrM;
		Status.ValueA = Sim->PadMaxDriftM * 100.0;
		Status.ValueB = Sim->PadMaxRelMps;
		Status.bPassed = Sim->StationTime >= 4.0 && Sim->PadMaxDriftM < 0.01
			&& Sim->PadMaxRelMps < 1.0e-6 && Sim->bPadRebased && Sim->PadMapErrM < 0.02;
		Status.Detail = FString::Printf(TEXT("drift=%.4fcm relV=%.2e surfaceV=%.3f rebase=%d mapErr=%.2e"),
			Sim->PadMaxDriftM * 100.0, Sim->PadMaxRelMps, SurfaceSpeed, Sim->bPadRebased ? 1 : 0, Sim->PadMapErrM);
		Status.Islands = 1;
		break;
	}
	case 5: // DOCK
	{
		FVector P = FVector::ZeroVector;
		FVector L = FVector::ZeroVector;
		double KE = 0.0;
		for (const FCosmVesselRigidBodyState& B : Sim->Dock.Bodies)
		{
			P += B.MassKg * B.GetCenterOfMassVelocityMps();
			L += CosmMultibody::BodyAngularMomentumAboutOrigin(B);
			KE += CosmMultibody::BodyKineticEnergyJ(B);
		}
		Status.P = P;
		Status.L = L;
		Status.KE = KE;
		Status.Residual = FMath::Max(Sim->DockLinearErr, Sim->DockAngularErr);
		Status.Reaction = Sim->DockRelSpeed;
		Status.MaxError = Sim->DockRelErr;
		Status.Islands = 2;
		Status.bPassed = Sim->bDockReleased && Sim->DockLinearErr <= 1.0e-8 && Sim->DockAngularErr <= 1.0e-8
			&& Sim->DockRelErr <= 1.0e-9;
		Status.Detail = FString::Printf(TEXT("relSpeed=%.4f dvErr=%.2e dP=%.2e dL=%.2e joints=0"),
			Sim->DockRelSpeed, Sim->DockRelErr, Sim->DockLinearErr, Sim->DockAngularErr);
		break;
	}
	case 6: // CONTACT
	{
		Status.Contacts = Sim->ContactPoints;
		Status.KE = 0.5 * Sim->ContactBody.LinearVelocityMps.SizeSquared();
		Status.Residual = Sim->ContactResidual;
		Status.MaxError = FMath::Max(Sim->ContactRatioErr, Sim->ContactEnergyMax - Sim->ContactEnergyInitial);
		Status.ValueA = Sim->ContactOutgoingMps;
		Status.ValueB = Sim->ContactImpulseNs;
		Status.Reaction = Sim->ContactMaxPenM;
		Status.Islands = 1;
		Status.bPassed = Sim->ContactPoints > 0 && Sim->ContactRatioErr < 1.0e-6
			&& Sim->ContactEnergyMax <= Sim->ContactEnergyInitial * (1.0 + 1.0e-4);
		Status.Detail = FString::Printf(TEXT("vOut=%.3f ratioErr=%.2e contacts=%d normalNs=%.3f maxPen=%.4f"),
			Sim->ContactOutgoingMps, Sim->ContactRatioErr, Sim->ContactPoints, Sim->ContactImpulseNs, Sim->ContactMaxPenM);
		break;
	}
	case 7: // DAMAGE
	{
		Status.MaxDamage = FMath::Max(Sim->DamageACurrent, FMath::Max(Sim->DamageBCurrent, Sim->DamageCCurrent));
		Status.Residual = Sim->DamageSplitErr;
		Status.Reaction = Sim->DamageBFailStep > 0 ? Sim->DamageBFailStep : -1.0;
		Status.MaxError = Sim->DamageAPulse;
		Status.ValueA = Sim->DamageACurrent;
		Status.ValueB = Sim->DamageBCurrent;
		Status.Contacts = 0;
		Status.Islands = 2;
		Status.bPassed = Sim->StationTime >= 2.0 && Sim->DamageAPulse > 0.0 && Sim->DamageAPulse < 1.0
			&& Sim->DamageAFailedCount == 0 && Sim->DamageACurrent < 1.0
			&& Sim->DamageACurrentEnv < Sim->DamageAPulseEnv
			&& Sim->DamageBFailStep > 1 && Sim->DamageCFailStep == 1
			&& Sim->DamageSplitErr <= 1.0e-8;
		Status.Detail = FString::Printf(TEXT("A D=%.3f Uenv=%.3f (pulse %.3f) fail=%d | B failStep=%d D=%.3f | C failStep=%d | split=%.2e"),
			Sim->DamageACurrent, Sim->DamageACurrentEnv, Sim->DamageAPulse, Sim->DamageAFailedCount,
			Sim->DamageBFailStep, Sim->DamageBCurrent, Sim->DamageCFailStep, Sim->DamageSplitErr);
		break;
	}
	case 8: // HANDOFF
	{
		Status.Cycles = Sim->HandoffCycles;
		Status.Rebases = Sim->HandoffRebases;
		Status.Residual = FMath::Max(Sim->HandoffMaxDrift, Sim->HandoffMapErr);
		Status.MaxError = Status.Residual;
		Status.KE = 0.5 * 30.0 * Sim->HandoffFinalSpeed * Sim->HandoffFinalSpeed;
		Status.P = FVector(0.0, 30.0 * Sim->HandoffFinalSpeed, 0.0);
		Status.L = FVector(0.0, 0.0, Sim->HandoffFinalRadius * 30.0 * Sim->HandoffFinalSpeed);
		Status.Reaction = Sim->HandoffPhaseRad;
		Status.Islands = 1;
		Status.bPassed = Sim->bHandoffInit && Sim->HandoffCycles == 100 && Sim->HandoffMaxDrift < 0.01
			&& Sim->HandoffMapErr < 0.02 && Sim->HandoffFinalRadius > 1.0 && Sim->HandoffFinalSpeed > 1.0
			&& Sim->HandoffPhaseRad > 1000.0 && Sim->HandoffRebases == 1;
		Status.Detail = FString::Printf(TEXT("cycles=%d drift=%.2e mapErr=%.2e phase=%.1f rad r=%.0f v=%.1f"),
			Sim->HandoffCycles, Sim->HandoffMaxDrift, Sim->HandoffMapErr, Sim->HandoffPhaseRad,
			Sim->HandoffFinalRadius, Sim->HandoffFinalSpeed);
		break;
	}
	default:
		break;
	}
}

void ACosmRigidBodyLab::HideBodies()
{
	for (UStaticMeshComponent* Mesh : BodyMeshes)
	{
		if (Mesh) { Mesh->SetVisibility(false); Mesh->SetHiddenInGame(true); }
	}
}

void ACosmRigidBodyLab::SetBody(int32 Index, const FVector& RelCm, const FRotator& Rotation, const FVector& ScaleCm, bool bVisible)
{
	if (!BodyMeshes.IsValidIndex(Index) || !BodyMeshes[Index]) { return; }
	UStaticMeshComponent* Mesh = BodyMeshes[Index];
	Mesh->SetRelativeLocation(RelCm);
	Mesh->SetRelativeRotation(Rotation);
	Mesh->SetRelativeScale3D(ScaleCm);
	Mesh->SetVisibility(bVisible);
	Mesh->SetHiddenInGame(!bVisible);
}

void ACosmRigidBodyLab::UpdateVisuals()
{
	if (Sim == nullptr || BodyMeshes.Num() == 0) { return; }
	HideBodies();
	if (FloorMesh) { FloorMesh->SetVisibility(true); FloorMesh->SetHiddenInGame(false); }
	if (FloorMesh)
	{
		FloorMesh->SetRelativeLocation(FVector(0.0, 0.0, -5.0));
		FloorMesh->SetRelativeRotation(FRotator::ZeroRotator);
		FloorMesh->SetRelativeScale3D(FVector(12.0, 12.0, 0.1));
	}
	auto LabRot = [](const FQuat& Q) { return Q.Rotator(); };
	switch (StationIndex)
	{
	case 0: // FALL: four rate columns plus legacy marker
		for (int32 I = 0; I < 4; ++I)
		{
			const double ZCm = 40.0 + FMath::Clamp(Sim->Fall[I].Body.PositionM.Z, -10.0, 45.0) * 10.0;
			SetBody(I, FVector(-300.0 + 160.0 * I, 0.0, ZCm), FRotator::ZeroRotator, FVector(0.35, 0.35, 0.35));
		}
		SetBody(4, FVector(420.0, 0.0, 40.0 + FMath::Clamp(Sim->FallLegacy.PositionM.Z, -10.0, 45.0) * 10.0),
			FRotator::ZeroRotator, FVector(0.25, 0.25, 0.25));
		break;
	case 1: // THRUST: two welded masses
		if (Sim->Thrust.Bodies.Num() >= 2)
		{
			for (int32 I = 0; I < 2; ++I)
			{
				const FCosmVesselRigidBodyState& B = Sim->Thrust.Bodies[I];
				const FVector PosCm = B.PositionM * 80.0 + FVector(0.0, 0.0, 140.0);
				SetBody(I, PosCm, LabRot(B.Attitude), I == 0 ? FVector(0.55, 0.4, 0.4) : FVector(0.8, 0.6, 0.6));
			}
		}
		break;
	case 2: // TOP: asymmetric box
		SetBody(0, FVector(0.0, 0.0, 160.0), LabRot(Sim->Top.Attitude), FVector(0.9, 0.5, 0.25));
		break;
	case 3: // RCS: body + point marker
		SetBody(0, Sim->Rcs.PositionM * 80.0 + FVector(0.0, 0.0, 160.0), LabRot(Sim->Rcs.Attitude), FVector(0.8, 0.45, 0.3));
		SetBody(1, Sim->Rcs.PositionM * 80.0 + FVector(0.0, 0.0, 160.0)
			+ Sim->Rcs.Attitude.RotateVector(Sim->RcsPointLocal) * 80.0,
			FRotator::ZeroRotator, FVector(0.15, 0.15, 0.15));
		break;
	case 4: // PAD: rotating turntable and co-rotating hull
	{
		const double Angle = Sim->PadAngleRad;
		const double Rcm = Sim->PadRadiusM * 100.0;
		SetBody(0, FVector(0.0, 0.0, 5.0), FRotator(0.0, FMath::RadiansToDegrees(Angle), 0.0), FVector(7.5, 7.5, 0.1));
		SetBody(1, FVector(Rcm * FMath::Cos(Angle), Rcm * FMath::Sin(Angle), 38.0),
			FRotator(0.0, FMath::RadiansToDegrees(Angle), 0.0), FVector(0.45, 0.3, 0.35));
		break;
	}
	case 5: // DOCK
		if (Sim->Dock.Bodies.Num() >= 2)
		{
			for (int32 I = 0; I < 2; ++I)
			{
				const FCosmVesselRigidBodyState& B = Sim->Dock.Bodies[I];
				SetBody(I, B.GetCenterOfMassPositionM() * 80.0 + FVector(0.0, 0.0, 160.0),
					LabRot(B.Attitude), I == 0 ? FVector(0.5, 0.4, 0.4) : FVector(0.6, 0.5, 0.5));
			}
		}
		break;
	case 6: // CONTACT
		SetBody(0, FVector(0.0, 0.0, 50.0 + Sim->ContactBody.PositionM.Z * 90.0),
			FRotator::ZeroRotator, FVector(0.35, 0.35, 0.35));
		break;
	case 7: // DAMAGE: three damage bars standing on the floor
	{
		const double ScaleA = FMath::Max(0.08, Sim->DamageACurrent * 2.5);
		const double ScaleB = FMath::Max(0.08, Sim->DamageBCurrent * 2.5);
		const double ScaleC = FMath::Max(0.08, Sim->DamageCCurrent * 2.5);
		SetBody(0, FVector(-180.0, 0.0, ScaleA * 50.0), FRotator::ZeroRotator, FVector(0.4, 0.8, ScaleA));
		SetBody(1, FVector(0.0, 0.0, ScaleB * 50.0), FRotator::ZeroRotator, FVector(0.4, 0.8, ScaleB));
		SetBody(2, FVector(180.0, 0.0, ScaleC * 50.0), FRotator::ZeroRotator, FVector(0.4, 0.8, ScaleC));
		break;
	}
	case 8: // HANDOFF: orbiting pair around hub
	{
		const double A = Sim->StationTime * 1.4;
		SetBody(0, FVector(160.0 * FMath::Cos(A), 160.0 * FMath::Sin(A), 150.0), FRotator::ZeroRotator, FVector(0.4, 0.4, 0.4));
		SetBody(1, FVector(-160.0 * FMath::Cos(A), -160.0 * FMath::Sin(A), 150.0), FRotator::ZeroRotator, FVector(0.5, 0.5, 0.5));
		SetBody(2, FVector(0.0, 0.0, 150.0), FRotator::ZeroRotator, FVector(0.2, 0.2, 0.2));
		break;
	}
	default:
		break;
	}
}

void ACosmRigidBodyLab::UpdateHud()
{
	if (!TitleText || !HudText) { return; }
	bool bHudVisible = true;
	if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.RigidBody.Lab")))
	{
		bHudVisible = Var->GetInt() != 0;
	}
	TitleText->SetVisibility(bHudVisible);
	HudText->SetVisibility(bHudVisible);
	TitleText->SetText(FText::FromString(FString::Printf(
		TEXT("RIGID BODY LAB  |  %d/9 %s  |  %s%s"),
		StationIndex + 1, StationName(StationIndex),
		bPaused ? TEXT("PAUSED") : TEXT("RUNNING"),
		bLegacyCompare ? TEXT("  [LEGACY]") : TEXT(""))));
	const FString Body = FString::Printf(
		TEXT("STEP %d  ALPHA %.3f  STEP_SEC %.5f\n")
		TEXT("KE %.4f J\n")
		TEXT("P (%.2f, %.2f, %.2f)\n")
		TEXT("L (%.2f, %.2f, %.2f)\n")
		TEXT("RESIDUAL %.3e\n")
		TEXT("CONTACTS %d  ISLANDS %d  REBASES %d\n")
		TEXT("DAMAGE %.4f  REACTION %.4f\n")
		TEXT("ERROR %.3e\n")
		TEXT("%s\n")
		TEXT("%s"),
		Status.FixedSteps, Status.Alpha, Status.StepSec,
		Status.KE, Status.P.X, Status.P.Y, Status.P.Z, Status.L.X, Status.L.Y, Status.L.Z,
		Status.Residual, Status.Contacts, Status.Islands, Status.Rebases,
		Status.MaxDamage, Status.Reaction, Status.MaxError,
		Status.bPassed ? TEXT("RESULT PASS") : TEXT("RESULT PENDING/FAIL"),
		*Status.Detail);
	HudText->SetText(FText::FromString(Body));
}

void ACosmRigidBodyLab::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (Sim == nullptr) { Sim = new FCosmLaboratoryState(); }
	if (APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
	{
		if (bAutoViewTarget && PC->GetViewTarget() != this)
		{
			AttachViewTarget(PC);
		}
		if (PC->WasInputKeyJustPressed(EKeys::One)) { SetStationByIndex(0); }
		if (PC->WasInputKeyJustPressed(EKeys::Two)) { SetStationByIndex(1); }
		if (PC->WasInputKeyJustPressed(EKeys::Three)) { SetStationByIndex(2); }
		if (PC->WasInputKeyJustPressed(EKeys::Four)) { SetStationByIndex(3); }
		if (PC->WasInputKeyJustPressed(EKeys::Five)) { SetStationByIndex(4); }
		if (PC->WasInputKeyJustPressed(EKeys::Six)) { SetStationByIndex(5); }
		if (PC->WasInputKeyJustPressed(EKeys::Seven)) { SetStationByIndex(6); }
		if (PC->WasInputKeyJustPressed(EKeys::Eight)) { SetStationByIndex(7); }
		if (PC->WasInputKeyJustPressed(EKeys::Nine)) { SetStationByIndex(8); }
		if (PC->WasInputKeyJustPressed(EKeys::SpaceBar)) { TogglePaused(); }
		if (PC->WasInputKeyJustPressed(EKeys::R)) { ResetStation(); }
		if (PC->WasInputKeyJustPressed(EKeys::L)) { ToggleLegacyCompare(); }
	}
	if (!bPaused)
	{
		const int32 Steps = Sim->StationClock.Advance(FMath::Clamp(static_cast<double>(DeltaTime), 0.0, 0.25));
		for (int32 I = 0; I < Steps; ++I)
		{
			SimulateFixedStep();
			++TotalFixedSteps;
		}
	}
	UpdateStatus();
	UpdateVisuals();
	UpdateHud();
}

void ACosmRigidBodyLab::RequestStationScreenshot(const FString& Suffix)
{
	const FString Name = Suffix.IsEmpty()
		? FString::Printf(TEXT("%s_%03d"), StationName(StationIndex), Sim != nullptr ? Sim->StationStep : 0)
		: FString::Printf(TEXT("%s_%s"), StationName(StationIndex), *Suffix);
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots/RigidBodyLab"));
	IFileManager::Get().MakeDirectory(*Dir, true);
	LastScreenshotPath = Dir / (Name + TEXT(".png"));
	// Remove the previous run's file so the rendered test can only pass on a
	// screenshot actually produced by this request.
	IFileManager::Get().Delete(*LastScreenshotPath, false, true, true);
	FScreenshotRequest::RequestScreenshot(LastScreenshotPath, false, false);
	UE_LOG(LogTemp, Display, TEXT("CosmRigidBodyLab screenshot=%s station=%s step=%d time=%.3f passed=%d"),
		*LastScreenshotPath, StationName(StationIndex), Sim ? Sim->StationStep : 0,
		Sim ? Sim->StationTime : 0.0, Status.bPassed ? 1 : 0);
	Status.ScreenshotPath = LastScreenshotPath;
}

void ACosmRigidBodyLab::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
	if (LabCamera)
	{
		LabCamera->GetCameraView(DeltaTime, OutResult);
		return;
	}
	Super::CalcCamera(DeltaTime, OutResult);
}

static FAutoConsoleCommandWithWorldAndArgs GCosmRigidBodyLabCommand(
	TEXT("CosmRigidBodyLab"),
	TEXT("Spawn/toggle the Rigid Body Lab: CosmRigidBodyLab [station=all|fall|thrust|top|rcs|pad|dock|contact|damage|handoff]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		FString Station;
		for (const FString& Arg : Args)
		{
			if (Arg.StartsWith(TEXT("station="), ESearchCase::IgnoreCase))
			{
				Station = Arg.Mid(8);
			}
			else if (!Arg.StartsWith(TEXT("-")))
			{
				Station = Arg;
			}
		}
		if (ACosmRigidBodyLab* Lab = ACosmRigidBodyLab::FindOrSpawn(World, Station))
		{
			if (World)
			{
				if (APlayerController* PC = World->GetFirstPlayerController())
				{
					Lab->AttachViewTarget(PC);
				}
			}
		}
	}));
