#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"

#include "Components/SceneComponent.h"
#include "CosmObserverPawn.h"
#include "CosmFlightSurface.h"
#include "CosmKepler.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmPlanetShellComponent.h"
#include "CosmPlanetTypes.h"
#include "CosmTerrainLODComponent.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselActor.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

using namespace CosmGameplayTest;

namespace
{
	FString FormatVec1(const FVector& V)
	{
		return FString::Printf(TEXT("(%.1f,%.1f,%.1f)"), V.X, V.Y, V.Z);
	}

	struct FStationaryPhase
	{
		FString Label;
		float ThresholdM = 3000.0f;
		float FrameDrag = 1.0f;
		double MeasureSeconds = 60.0;

		bool bSetup = false;
		bool bMeasuring = false;
		double SettleStartSec = 0.0;
		double MeasureStartSec = 0.0;

		FCosmBodyHandle Body;
		int32 StartRebase = 0;
		int32 PrevRebase = 0;
		int32 Frames = 0;
		int32 RebaseFrames = 0;
		int32 AnchorChanges = 0;
		int32 MaxRebasesInFrame = 0;

		bool bHavePrev = false;
		FVector PrevOffsetCm = FVector::ZeroVector;
		FVector FirstOffsetCm = FVector::ZeroVector;
		double MaxDriftCm = 0.0;
		double MaxStepCm = 0.0;
		double MaxStepRebaseCm = 0.0;
		double MaxStepNormalCm = 0.0;
		double MaxShipMapErrCm = 0.0;
		double MaxPlanetMapErrCm = 0.0;
		double MaxOriginResidualCm = 0.0;
		double MaxRebaseDeltaM = 0.0;
		double MaxFocusWorldM = 0.0;

		bool bHaveOriginPrev = false;
		FVector PrevOrigin = FVector::ZeroVector;
		FVector PrevBodyUniM = FVector::ZeroVector;
		FVector PrevCoRotOffsetM = FVector::ZeroVector;
		FCosmBodyHandle PrevFrameBody;
		double PrevWorldTime = -1.0;

		TArray<FString> RebaseEvents;

		void ResetMeasurement()
		{
			bMeasuring = false;
			Frames = 0;
			RebaseFrames = 0;
			AnchorChanges = 0;
			MaxRebasesInFrame = 0;
			bHavePrev = false;
			MaxDriftCm = 0.0;
			MaxStepCm = 0.0;
			MaxStepRebaseCm = 0.0;
			MaxStepNormalCm = 0.0;
			MaxShipMapErrCm = 0.0;
			MaxPlanetMapErrCm = 0.0;
			MaxOriginResidualCm = 0.0;
			MaxRebaseDeltaM = 0.0;
			MaxFocusWorldM = 0.0;
			bHaveOriginPrev = false;
			PrevWorldTime = -1.0;
			RebaseEvents.Reset();
		}
	};

	// Sets the controlled vessel down just above the sunlit equator pad, using the
	// same placement contract as the LaunchPadCoRotation test.
	bool PlaceVesselOnEquatorPad(FAutomationTestBase& Test, ACosmPlayerController& Controller, FCosmBodyHandle& OutBody)
	{
		UWorld* WorldPtr = Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!WorldPtr || !Ship)
		{
			return false;
		}
		UWorld& World = *WorldPtr;
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		if (!Vab || !Origin)
		{
			return false;
		}
		if (!Vab->HasHangar() && !Vab->PlaceSunlitEquatorBase())
		{
			return false;
		}
		FCosmBodyInfo Home;
		if (!GetHomeBody(Test, World, Home)) { return false; }
		FVector Pad, Up, Forward;
		if (!Vab->GetBasePadWorld(Pad, Up, Forward)) { return false; }
		const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		if (!Planet) { return false; }

		const FVector Rel = Origin->ToUniverseM(Pad) - Home.UniPosM;
		FCosmSurfaceSample Contact;
		if (!CosmFlightSurface::SampleContact(*Planet, Home.Handle, Home.UniverseTimeSec, Rel, Contact))
		{
			return false;
		}
		const FVector Position = Rel.GetSafeNormal() * (Contact.DatumRadiusM + Contact.GetSurfaceHeightM()
			+ Ship->GetGroundContactReachM() + 0.04);
		const FVector Spin = UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle);
		Ship->CutThrottle();
		Ship->StopRcs();
		Ship->SetSasMode(0);
		Ship->SetAutomationCommand({});
		auto Steering = Ship->CaptureSteeringState();
		Steering.Throttle = 0.0;
		Steering.SasMode = 0;
		Steering.ManualAngularVelocityLocalRad = FVector::ZeroVector;
		Steering.GuidanceDirection = FVector::ZeroVector;
		Steering.GuidanceThrottleAxis = 0.0f;
		Steering.GuidanceThrottleTarget.Reset();
		Steering.GuidanceAlignmentAxis = FVector::ZeroVector;
		Steering.RcsTranslation = FVector::ZeroVector;
		Steering.RcsRemainingSec = 0.0;
		Ship->RestoreSteeringState(Steering);
		Ship->SetLandedSleep(false);
		Ship->SetBodyRelativeState(Home.Handle, Position, FVector::CrossProduct(Spin, Position) - Up * 0.15);
		Ship->AlignToLaunchPad(Up, Forward);
		Origin->SetFocusActor(Ship);
		Origin->SetRebaseEnabled(true);
		Origin->SetFrameDragEnabled(true);
		OutBody = Home.Handle;
		return true;
	}

	// Shared vertical slice of the stationary audit: holds the vessel still on the
	// sunlit equator pad, then samples pad-relative motion and origin mapping
	// invariants every frame for one CVar configuration.
	bool RunStationaryAuditPhase(FAutomationTestBase& Test, ACosmPlayerController& Controller,
		const TSharedRef<FStationaryPhase>& Phase)
	{
		UWorld* WorldPtr = Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!WorldPtr || !Ship)
		{
			return false;
		}
		UWorld& World = *WorldPtr;
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!Vab || !Origin || !Orbit || !Time)
		{
			return false;
		}

		if (!Phase->bSetup)
		{
			if (!PlaceVesselOnEquatorPad(Test, Controller, Phase->Body))
			{
				return false;
			}
			Phase->bSetup = true;
			Phase->SettleStartSec = Time->GetUniverseTime();
			return false;
		}

		const double NowSec = Time->GetUniverseTime();
		if (!Phase->bMeasuring)
		{
			if (NowSec - Phase->SettleStartSec < 4.0)
			{
				return false;
			}
			Phase->ResetMeasurement();
			Phase->MeasureStartSec = NowSec;
			Phase->StartRebase = Origin->GetRebaseCount();
			Phase->PrevRebase = Phase->StartRebase;
			Phase->bMeasuring = true;
			return false;
		}

		FVector Pad, Up, Forward;
		if (!Vab->GetBasePadWorld(Pad, Up, Forward)) { return false; }
		const FVector OffsetCm = FRotationMatrix::MakeFromXZ(Forward, Up).InverseTransformVector(Ship->GetActorLocation() - Pad);
		const int32 RebaseNow = Origin->GetRebaseCount();
		const int32 RebaseDeltaCount = RebaseNow - Phase->PrevRebase;
		const bool bRebaseFrame = RebaseDeltaCount > 0;
		Phase->MaxRebasesInFrame = FMath::Max(Phase->MaxRebasesInFrame, RebaseDeltaCount);
		if (bRebaseFrame)
		{
			++Phase->RebaseFrames;
			const double DeltaM = Origin->GetLastRebaseDeltaM().Size();
			Phase->MaxRebaseDeltaM = FMath::Max(Phase->MaxRebaseDeltaM, DeltaM);
			if (Phase->RebaseEvents.Num() < 24)
			{
				Phase->RebaseEvents.Add(FString::Printf(TEXT("t=%.2fs n=%d deltaM=%.1f focusWorldM=%.1f"),
					NowSec - Phase->MeasureStartSec, RebaseDeltaCount, DeltaM,
					Ship->GetActorLocation().Size() / 100.0));
			}
		}
		Phase->PrevRebase = RebaseNow;

		if (!Phase->bHavePrev)
		{
			Phase->FirstOffsetCm = OffsetCm;
			Phase->PrevOffsetCm = OffsetCm;
			Phase->bHavePrev = true;
		}
		else
		{
			const double StepCm = FVector::Dist(OffsetCm, Phase->PrevOffsetCm);
			Phase->MaxStepCm = FMath::Max(Phase->MaxStepCm, StepCm);
			if (bRebaseFrame)
			{
				Phase->MaxStepRebaseCm = FMath::Max(Phase->MaxStepRebaseCm, StepCm);
			}
			else
			{
				Phase->MaxStepNormalCm = FMath::Max(Phase->MaxStepNormalCm, StepCm);
			}
			Phase->PrevOffsetCm = OffsetCm;
		}
		Phase->MaxDriftCm = FMath::Max(Phase->MaxDriftCm, FVector::Dist(OffsetCm, Phase->FirstOffsetCm));
		++Phase->Frames;

		// World-space read-back must agree with the authoritative universe state.
		const FCosmBodyHandle BodyHandle = Ship->GetVelocityReferenceBody();
		const FVector ShipWorldCm = Ship->GetActorLocation();
		const FVector ShipUniM = Ship->GetUniversePosMeters();
		Phase->MaxShipMapErrCm = FMath::Max(Phase->MaxShipMapErrCm,
			FVector::Dist(Origin->ToWorldCm(ShipUniM), ShipWorldCm));
		Phase->MaxFocusWorldM = FMath::Max(Phase->MaxFocusWorldM, ShipWorldCm.Size() / 100.0);
		FCosmBodyInfo BodyNow;
		const double EndSec = Time->GetUniverseTime();
		if (Orbit->GetBodyInfoAtTime(BodyHandle, EndSec, BodyNow))
		{
			if (const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, BodyHandle))
			{
				Phase->MaxPlanetMapErrCm = FMath::Max(Phase->MaxPlanetMapErrCm,
					FVector::Dist(Origin->ToWorldCm(BodyNow.UniPosM), Planet->GetActorLocation()));
			}
			// Frame drag must telescope to the anchor body's displacement; a rebase
			// adds exactly LastRebaseDeltaM on the frame it is applied.
			const FCosmBodyHandle FrameBody = Origin->GetFrameBodyHandle();
			if (Phase->bHaveOriginPrev)
			{
				if (FrameBody == Phase->PrevFrameBody)
				{
					const FVector DeltaOrigin = Origin->GetUniverseOriginM() - Phase->PrevOrigin;
					// With frame drag enabled the origin moves by the anchor body's
					// translation plus the co-rotating offset's rotation; switching it
					// off leaves only applied rebases.
					const FVector CoRotOffsetM = Origin->GetFrameCoRotOffsetUniverseM();
					const FVector DragM = Phase->FrameDrag > 0.5f
						? (BodyNow.UniPosM - Phase->PrevBodyUniM) + (CoRotOffsetM - Phase->PrevCoRotOffsetM)
						: FVector::ZeroVector;
					const FVector RebaseM = bRebaseFrame ? Origin->GetLastRebaseDeltaM() : FVector::ZeroVector;
					const double ResidualM = (DeltaOrigin - DragM - RebaseM).Size();
					Phase->MaxOriginResidualCm = FMath::Max(Phase->MaxOriginResidualCm, ResidualM * 100.0);
				}
				else
				{
					++Phase->AnchorChanges;
				}
			}
			Phase->PrevOrigin = Origin->GetUniverseOriginM();
			Phase->PrevBodyUniM = BodyNow.UniPosM;
			Phase->PrevCoRotOffsetM = Origin->GetFrameCoRotOffsetUniverseM();
			Phase->PrevFrameBody = FrameBody;
			Phase->bHaveOriginPrev = true;
		}

		if (NowSec - Phase->MeasureStartSec < Phase->MeasureSeconds)
		{
			return false;
		}

		Test.AddInfo(FString::Printf(
			TEXT("OriginAudit: %s frames=%d rebases=%d->%d rebaseFrames=%d maxRebasesPerFrame=%d anchorChanges=%d "
				"maxStepCm=%.4f (rebaseFrame=%.4f normal=%.4f) maxDriftCm=%.4f maxFocusWorldM=%.4f maxRebaseDeltaM=%.1f "
				"shipMapErrCm=%.6f planetMapErrCm=%.6f originResidualCm=%.9f"),
			*Phase->Label, Phase->Frames, Phase->StartRebase, Origin->GetRebaseCount(), Phase->RebaseFrames,
			Phase->MaxRebasesInFrame, Phase->AnchorChanges, Phase->MaxStepCm, Phase->MaxStepRebaseCm,
			Phase->MaxStepNormalCm, Phase->MaxDriftCm, Phase->MaxFocusWorldM, Phase->MaxRebaseDeltaM,
			Phase->MaxShipMapErrCm, Phase->MaxPlanetMapErrCm, Phase->MaxOriginResidualCm));
		for (const FString& Event : Phase->RebaseEvents)
		{
			Test.AddInfo(FString::Printf(TEXT("OriginAudit: %s rebase %s"), *Phase->Label, *Event));
		}
		// Manual fixed-step rendering legitimately extrapolates the actor up to one
		// substep ahead of UniPosM, so allow that; a mapping mismatch would be larger.
		Test.TestTrue(FString::Printf(TEXT("%s: ship actor matches authoritative universe state within render extrapolation"), *Phase->Label),
			Phase->MaxShipMapErrCm < 300.0);
		Test.TestTrue(FString::Printf(TEXT("%s: planet actor matches its universe state"), *Phase->Label),
			Phase->MaxPlanetMapErrCm < 0.01);
		Test.TestTrue(FString::Printf(TEXT("%s: origin moves only by anchor drag and applied rebases (residual %.9f cm)"), *Phase->Label, Phase->MaxOriginResidualCm),
			Phase->MaxOriginResidualCm < 0.1);
		return true;
	}

	struct FOriginVertexAudit
	{
		int32 Components = 0;
		int64 Vertices = 0;
		double MaxLocalCm = 0.0;
		double MaxFloatErrCm = 0.0;
	};

	// Measures what float32 storage does to CPU-side (double) vertex positions.
	void AccumulateVertexFloatAudit(UProceduralMeshComponent* Comp, FOriginVertexAudit& Out)
	{
		if (!Comp || Comp->GetNumSections() <= 0)
		{
			return;
		}
		const FProcMeshSection* Section = Comp->GetProcMeshSection(0);
		if (!Section)
		{
			return;
		}
		++Out.Components;
		for (const FProcMeshVertex& Vertex : Section->ProcVertexBuffer)
		{
			const FVector V = Vertex.Position;
			const FVector F(static_cast<double>(static_cast<float>(V.X)),
				static_cast<double>(static_cast<float>(V.Y)), static_cast<double>(static_cast<float>(V.Z)));
			Out.MaxLocalCm = FMath::Max(Out.MaxLocalCm, V.Size());
			Out.MaxFloatErrCm = FMath::Max(Out.MaxFloatErrCm, FVector::Dist(V, F));
			++Out.Vertices;
		}
	}

	struct FSoiFrameRecord
	{
		int32 Frame = 0;
		double TimeSec = 0.0;
		bool bInsidePlanet = false;
		FCosmBodyHandle TrueSoi;
		FCosmBodyHandle FrameBody;
		int32 RebaseDelta = 0;
		double DragM = 0.0;
		FVector RebaseDeltaM = FVector::ZeroVector;
		double WorldBeforeSetM = 0.0;
		double WorldAfterSetM = 0.0;
	};
}

// Step 1 + part of step 2 of the origin verification plan: rest a vessel on the
// default rotating pad and count rebases/steps for the default near-ground
// threshold, with near-ground rebasing disabled, and with frame drag disabled.
// Pass -CosmOriginAudit for the full 60/60/30 s windows; otherwise a short
// smoke window runs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmOriginStationaryAuditTest, "CosmFoundry.Origin.StationaryRebaseAudit", GameplayFlags)
bool FCosmOriginStationaryAuditTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const bool bLong = FParse::Param(FCommandLine::Get(), TEXT("CosmOriginAudit"));
	const double MainSeconds = bLong ? 60.0 : 6.0;
	const double DragOffSeconds = bLong ? 30.0 : 6.0;

	IConsoleVariable* RotationCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.PlanetRotation"));
	IConsoleVariable* ThresholdCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Origin.NearGroundThresholdM"));
	IConsoleVariable* FrameDragCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Origin.FrameDrag"));
	const int32 PreviousRotation = RotationCvar ? RotationCvar->GetInt() : 1;
	const float PreviousThreshold = ThresholdCvar ? ThresholdCvar->GetFloat() : 3000.0f;
	const float PreviousFrameDrag = FrameDragCvar ? FrameDragCvar->GetFloat() : 1.0f;

	auto PhaseA = MakeShared<FStationaryPhase>();
	PhaseA->Label = TEXT("default(threshold=50000,frameDrag=1)");
	PhaseA->ThresholdM = 50000.0f;
	PhaseA->FrameDrag = 1.0f;
	PhaseA->MeasureSeconds = MainSeconds;
	auto PhaseB = MakeShared<FStationaryPhase>();
	PhaseB->Label = TEXT("nearGroundOff(threshold=0,frameDrag=1)");
	PhaseB->ThresholdM = 0.0f;
	PhaseB->FrameDrag = 1.0f;
	PhaseB->MeasureSeconds = MainSeconds;
	auto PhaseC = MakeShared<FStationaryPhase>();
	PhaseC->Label = TEXT("frameDragOff(threshold=3000,frameDrag=0)");
	PhaseC->ThresholdM = 3000.0f;
	PhaseC->FrameDrag = 0.0f;
	PhaseC->MeasureSeconds = DragOffSeconds;

	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([RotationCvar, ThresholdCvar, FrameDragCvar, PreviousRotation, PreviousThreshold, PreviousFrameDrag]()
	{
		if (RotationCvar) { RotationCvar->Set(PreviousRotation, ECVF_SetByCode); }
		if (ThresholdCvar) { ThresholdCvar->Set(PreviousThreshold, ECVF_SetByCode); }
		if (FrameDragCvar) { FrameDragCvar->Set(PreviousFrameDrag, ECVF_SetByCode); }
	});

	auto AddPhaseStep = [this, Scenario](const TSharedRef<FStationaryPhase>& Phase,
		IConsoleVariable* ThresholdCvar, IConsoleVariable* FrameDragCvar, double TimeoutSec)
	{
		Scenario->AddStep(*Phase->Label, [this, Phase, ThresholdCvar, FrameDragCvar](ACosmPlayerController& Controller)
		{
			if (Phase->Frames == 0 && !Phase->bMeasuring)
			{
				if (ThresholdCvar) { ThresholdCvar->Set(Phase->ThresholdM, ECVF_SetByCode); }
				if (FrameDragCvar) { FrameDragCvar->Set(Phase->FrameDrag, ECVF_SetByCode); }
			}
			return RunStationaryAuditPhase(*this, Controller, Phase);
		}, TimeoutSec);
	};
	AddPhaseStep(PhaseA, ThresholdCvar, FrameDragCvar, bLong ? 140.0 : 40.0);
	AddPhaseStep(PhaseB, ThresholdCvar, FrameDragCvar, bLong ? 140.0 : 40.0);
	AddPhaseStep(PhaseC, ThresholdCvar, FrameDragCvar, bLong ? 110.0 : 40.0);

	// The long audit records the design problems as measurements. Only assert the
	// contract that the mapping stays consistent in every phase.
	Scenario->AddStep(TEXT("summarising the stationary origin audit"),
		[this, PhaseA, PhaseB, PhaseC, bLong, ThresholdCvar, FrameDragCvar, PreviousThreshold, PreviousFrameDrag](ACosmPlayerController&)
	{
		const int32 LongPhaseRebases = PhaseA->RebaseFrames + PhaseB->RebaseFrames + PhaseC->RebaseFrames;
		AddInfo(FString::Printf(TEXT("OriginAudit: summary long=%d phaseA=%d phaseB=%d phaseC=%d totalRebaseFrames=%d"),
			bLong ? 1 : 0, PhaseA->RebaseFrames, PhaseB->RebaseFrames, PhaseC->RebaseFrames, LongPhaseRebases));
		if (bLong)
		{
			// Co-rotating frame drag keeps the parked focus at constant world
			// coordinates (a few metres of capture residual), so the rotating pad
			// needs no periodic rebase at all.
			TestTrue(FString::Printf(TEXT("Default threshold does not rebase a parked rotating craft within 60 s (%d rebase frames)"), PhaseA->RebaseFrames),
				PhaseA->RebaseFrames == 0);
			TestTrue(FString::Printf(TEXT("Co-rotating frame drag keeps the parked focus world coordinate small (max %.3f m)"), PhaseA->MaxFocusWorldM),
				PhaseA->MaxFocusWorldM < 10.0);
			TestTrue(TEXT("Disabling the near-ground threshold also has no stationary rebases"),
				PhaseB->RebaseFrames == 0);
			TestTrue(FString::Printf(TEXT("Co-rotating frame drag keeps the focus small with threshold 0 too (max %.3f m)"), PhaseB->MaxFocusWorldM),
				PhaseB->MaxFocusWorldM < 10.0);
			TestTrue(TEXT("Disabling frame drag still makes the origin rebase far more often"),
				PhaseC->RebaseFrames > 0);
		}
		if (ThresholdCvar) { ThresholdCvar->Set(PreviousThreshold, ECVF_SetByCode); }
		if (FrameDragCvar) { FrameDragCvar->Set(PreviousFrameDrag, ECVF_SetByCode); }
		return true;
	});
	AddCommand(Scenario);
	return true;
}

// Step 3 of the origin verification plan: a synthetic focus crosses the SOI
// boundary at normal cadence and at a high-warp-sized frame. This measures how
// many frames the frame anchor lags the true SOI and whether the 10,000 km
// per-call rebase clamp turns a single handoff into a multi-frame chase.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmOriginSoiWarpAuditTest, "CosmFoundry.Core.OriginSoiWarpAudit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmOriginSoiWarpAuditTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UCosmOriginSubsystem& Origin = *World->GetSubsystem<UCosmOriginSubsystem>();
	UCosmOrbitSubsystem& Orbit = *World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmTimeSubsystem& Time = *World->GetSubsystem<UCosmTimeSubsystem>();
	UCosmPlanetSceneSubsystem* Scene = World->GetSubsystem<UCosmPlanetSceneSubsystem>();
	ACosmPlanetActor* Planet = World->SpawnActor<ACosmPlanetActor>();
	AActor* Focus = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Planet actor"), Planet) || !TestNotNull(TEXT("Focus actor"), Focus) || !Scene)
	{
		return false;
	}
	USceneComponent* FocusRoot = NewObject<USceneComponent>(Focus, TEXT("Root"));
	Focus->SetRootComponent(FocusRoot);
	FocusRoot->RegisterComponent();

	FCosmBodySpec Star;
	Star.BodyName = TEXT("OriginAuditStar");
	Star.GM = 1.0e14;
	const FCosmBodyHandle StarHandle = Orbit.RegisterBody(Star);
	FCosmBodySpec PlanetSpec;
	PlanetSpec.BodyName = TEXT("OriginAuditPlanet");
	PlanetSpec.Parent = StarHandle;
	PlanetSpec.Elements.SemiMajorAxisM = 1.0e8;
	PlanetSpec.Elements.Eccentricity = 0.0;
	PlanetSpec.GM = 4.0e13;
	PlanetSpec.bHasSurface = true;
	PlanetSpec.SurfaceRadiusM = 1.0e6;
	PlanetSpec.SOIRadiusOverrideM = 2.0e7;
	const FCosmBodyHandle PlanetHandle = Orbit.RegisterBody(PlanetSpec);
	Scene->BindPlanet(PlanetHandle, *Planet);

	constexpr double R0M = 1.999e7;      // 10 km inside the planet SOI
	constexpr double RadialSpeed = 5000.0;
	double ScenarioStartSec = 0.0;
	auto FocusUniAt = [&Orbit, PlanetHandle, &ScenarioStartSec](double T)
	{
		FCosmBodyInfo Info;
		Orbit.GetBodyInfoAtTime(PlanetHandle, T, Info);
		return Info.UniPosM + FVector(R0M + RadialSpeed * (T - ScenarioStartSec), 0.0, 0.0);
	};
	// Authoritative focus state at the requested epoch (like the game module's
	// vessel provider): anchor selection and rebasing must use this instead of
	// the previous frame's actor transform.
	Origin.SetFocusUniverseProvider([&FocusUniAt](const AActor*, double EpochSec, FVector& OutUniM)
	{
		if (EpochSec < 0.0)
		{
			return false;
		}
		OutUniM = FocusUniAt(EpochSec);
		return true;
	});

	auto RunScenario = [this, &Origin, &Orbit, &Time, Focus, PlanetHandle, &FocusUniAt, &ScenarioStartSec](
		const TCHAR* Label, double StartTimeSec, double FrameDtSec, int32 MaxFrames, bool bLogFrames,
		bool bAssertContinuity, double MaxExpectedWorldM)
	{
		// Reset the mapping to the focus at a clean epoch. The zero step resolves
		// the ephemeris; the second InitializeOriginAt re-anchors the frame body
		// baseline at that same epoch.
		Time.SetUniverseTime(StartTimeSec);
		ScenarioStartSec = StartTimeSec;
		Origin.SetFocusActor(Focus);
		Origin.SetRebaseEnabled(true);
		Origin.SetFrameDragEnabled(true);
		Focus->SetActorLocation(FVector::ZeroVector);
		Origin.InitializeOriginAt(FocusUniAt(StartTimeSec));
		Time.AdvanceAndGetDelta(0.0);
		Origin.InitializeOriginAt(FocusUniAt(StartTimeSec));
		Focus->SetActorLocation(FVector::ZeroVector);

		TArray<FSoiFrameRecord> Records;
		int32 AnchorLagFrames = 0;
		int32 CappedRebaseFrames = 0;
		int32 FramesOver100km = 0;
		int32 SwitchFrames = 0;
		double MaxSwitchStepM = 0.0;
		double PrevWorldAfterM = 0.0;
		double MaxWorldAfterM = 0.0;
		double MaxDragM = 0.0;
		double WorldAfterSwitchM = 0.0;
		bool bPrevInside = true;
		bool bSawSwitch = false;
		bool bAllFinite = true;

		for (int32 FrameIndex = 0; FrameIndex < MaxFrames; ++FrameIndex)
		{
			const int32 RebaseBefore = Origin.GetRebaseCount();
			const FCosmBodyHandle FrameBodyBefore = Origin.GetFrameBodyHandle();
			Time.AdvanceAndGetDelta(FrameDtSec);
			const double T = Time.GetUniverseTime();
			const FVector FocusUni = FocusUniAt(T);
			FCosmBodyInfo PlanetNow;
			Orbit.GetBodyInfoAtTime(PlanetHandle, T, PlanetNow);
			const bool bInsidePlanet = (FocusUni - PlanetNow.UniPosM).Size() < PlanetNow.SOIRadiusM;
			const FCosmBodyHandle TrueSoi = Orbit.FindSOIBodyAtTime(FocusUni, T);
			const FCosmBodyHandle FrameBody = Origin.GetFrameBodyHandle();
			const int32 RebaseDelta = Origin.GetRebaseCount() - RebaseBefore;

			FSoiFrameRecord Rec;
			Rec.Frame = FrameIndex;
			Rec.TimeSec = T;
			Rec.bInsidePlanet = bInsidePlanet;
			Rec.TrueSoi = TrueSoi;
			Rec.FrameBody = FrameBody;
			Rec.RebaseDelta = RebaseDelta;
			Rec.DragM = Origin.GetLastFrameDragM();
			Rec.RebaseDeltaM = RebaseDelta > 0 ? Origin.GetLastRebaseDeltaM() : FVector::ZeroVector;
			Rec.WorldBeforeSetM = Focus->GetActorLocation().Size() / 100.0;
			const FVector WorldNow = Origin.ToWorldCm(FocusUni);
			Rec.WorldAfterSetM = WorldNow.Size() / 100.0;
			Records.Add(Rec);

			if (FrameBody != TrueSoi) { ++AnchorLagFrames; }
			if (FrameBody != FrameBodyBefore)
			{
				++SwitchFrames;
				bSawSwitch = true;
				WorldAfterSwitchM = Rec.WorldAfterSetM;
			}
			if (Rec.RebaseDelta > 0 && Rec.RebaseDeltaM.GetAbsMax() >= 1.0e7 - 1.0) { ++CappedRebaseFrames; }
			if (Rec.WorldAfterSetM > 1.0e5) { ++FramesOver100km; }
			MaxDragM = FMath::Max(MaxDragM, Rec.DragM);
			MaxWorldAfterM = FMath::Max(MaxWorldAfterM, Rec.WorldAfterSetM);
			if (bInsidePlanet != bPrevInside && RebaseDelta == 0)
			{
				MaxSwitchStepM = FMath::Max(MaxSwitchStepM, FMath::Abs(Rec.WorldAfterSetM - PrevWorldAfterM));
			}
			PrevWorldAfterM = Rec.WorldAfterSetM;
			bPrevInside = bInsidePlanet;
			if (!FMath::IsFinite(Rec.WorldAfterSetM) || Rec.WorldAfterSetM >= 1.0e12)
			{
				bAllFinite = false;
			}

			// The vessel tick publishes the render transform after the origin step.
			Focus->SetActorLocation(WorldNow);
		}

		AddInfo(FString::Printf(TEXT("OriginSoiWarpAudit: %s frameDt=%.3fs frames=%d anchorLagFrames=%d switchFrames=%d cappedRebaseFrames=%d framesOver100000km=%d maxDragM=%.1f maxWorldM=%.1f maxSwitchStepM=%.1f worldAfterSwitchM=%.1f"),
			Label, FrameDtSec, Records.Num(), AnchorLagFrames, SwitchFrames, CappedRebaseFrames, FramesOver100km,
			MaxDragM, MaxWorldAfterM, MaxSwitchStepM, WorldAfterSwitchM));
		if (bLogFrames)
		{
			for (const FSoiFrameRecord& Rec : Records)
			{
				AddInfo(FString::Printf(TEXT("OriginSoiWarpAudit: %s f=%d t=%.2f inside=%d trueSoi=%d frameBody=%d rebase=%d dragM=%.1f rebaseDeltaM=%s worldBeforeM=%.1f worldAfterM=%.1f"),
					Label, Rec.Frame, Rec.TimeSec, Rec.bInsidePlanet ? 1 : 0, Rec.TrueSoi.Handle, Rec.FrameBody.Handle,
					Rec.RebaseDelta, Rec.DragM, *FormatVec1(Rec.RebaseDeltaM), Rec.WorldBeforeSetM, Rec.WorldAfterSetM));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: focus mapping stays finite"), Label), bAllFinite);
		TestTrue(FString::Printf(TEXT("%s: the frame anchor lags the true SOI by at most one frame"), Label),
			AnchorLagFrames <= 1);
		if (bAssertContinuity)
		{
			TestTrue(FString::Printf(TEXT("%s: SOI switch frame step %.1f m adds no body-separation jump"), Label, MaxSwitchStepM),
				!bSawSwitch || MaxSwitchStepM < RadialSpeed * FrameDtSec + 50000.0);
		}
		if (MaxExpectedWorldM > 0.0)
		{
			TestTrue(FString::Printf(TEXT("%s: world coordinate stays bounded (max %.1f m, limit %.1f m)"),
				Label, MaxWorldAfterM, MaxExpectedWorldM), MaxWorldAfterM < MaxExpectedWorldM);
		}
		return AnchorLagFrames;
	};

	// Scenario A: normal cadence crossing. The switch frame must not introduce a
	// body-separation jump; the world coordinate stays bounded near the 50 km rebase threshold.
	RunScenario(TEXT("slow"), 0.0, 0.25, 240, false, true, 60000.0);

	// Scenario B: a frame long enough to jump well past the SOI (matches the
	// 8000 s universe cap at extreme warp). Log each frame to show the full-range
	// multi-pass rebase keeps the world bounded instead of falling behind forever.
	RunScenario(TEXT("longFrame"), 0.0, 4000.0, 6, true, false, 1.0e8);
	return true;
}

// Step 4 of the origin verification plan: measure where float32 actually still
// truncates vertex data. PQS chunks are chunk-centre relative; the far shell and
// ocean sphere are planet-local and should show centimetre-scale quantization.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmOriginVertexFloatAuditTest, "CosmFoundry.Origin.VertexFloatAudit", GameplayFlags)
bool FCosmOriginVertexFloatAuditTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto Body = MakeShared<FCosmBodyHandle>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("placing the vessel on the home pad so PQS streams in"), [this, Body](ACosmPlayerController& Controller)
	{
		return PlaceVesselOnEquatorPad(*this, Controller, *Body);
	}, 30.0);
	Scenario->AddStep(TEXT("waiting for the home planet terrain and shell"), [this, Body](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, *Body);
		const UCosmTerrainLODComponent* Terrain = Planet ? Planet->GetTerrainLOD() : nullptr;
		if (!Planet || !Terrain) { return false; }
		return Terrain->GetVisibleChunkCount() >= 8 && World.GetTimeSeconds() > 3.0f;
	}, 60.0);

	Scenario->AddStep(TEXT("measuring float32 truncation on PQS chunks, shell and ocean"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		if (!TestNotNull(TEXT("Home planet actor"), Planet)) { return true; }
		const double RadiusCm = Planet->GetRadiusMeters() * 100.0;

		FOriginVertexAudit Chunks;
		FOriginVertexAudit Shell;
		FOriginVertexAudit Ocean;
		for (UActorComponent* Component : Planet->GetComponents())
		{
			UProceduralMeshComponent* Proc = Cast<UProceduralMeshComponent>(Component);
			if (!Proc)
			{
				continue;
			}
			if (Proc == static_cast<UProceduralMeshComponent*>(Planet->FarShell.Get()))
			{
				AccumulateVertexFloatAudit(Proc, Shell);
			}
			else if (Proc == Planet->OceanSphere.Get())
			{
				AccumulateVertexFloatAudit(Proc, Ocean);
			}
			else if (Proc->GetAttachParent() == Planet->GetRootComponent())
			{
				AccumulateVertexFloatAudit(Proc, Chunks);
			}
		}

		auto Log = [this, RadiusCm](const TCHAR* Kind, const FOriginVertexAudit& Audit)
		{
			const double Angular = RadiusCm > 1.0 ? Audit.MaxFloatErrCm / RadiusCm : 0.0;
			AddInfo(FString::Printf(
				TEXT("OriginVertexFloatAudit: %s components=%d vertices=%lld maxLocalCm=%.3f (%.3f m) maxFloatErrCm=%.6f (%.6f mm) angularErrRad=%.3e"),
				Kind, Audit.Components, Audit.Vertices, Audit.MaxLocalCm, Audit.MaxLocalCm / 100.0,
				Audit.MaxFloatErrCm, Audit.MaxFloatErrCm * 10.0, Angular));
		};
		Log(TEXT("PQSVisual"), Chunks);
		Log(TEXT("FarShell"), Shell);
		Log(TEXT("OceanSphere"), Ocean);

		TestTrue(TEXT("Visible PQS chunks were sampled"), Chunks.Components > 0 && Chunks.Vertices > 1000);
		TestTrue(TEXT("PQS chunk-local float32 error is far below 5 cm"), Chunks.MaxFloatErrCm < 5.0);
		if (Shell.Vertices > 0)
		{
			TestTrue(TEXT("Far-shell planet-local float32 error is bounded near 16 cm"), Shell.MaxFloatErrCm <= 16.0);
			TestTrue(TEXT("Far-shell float32 error is sub-pixel at planet distance"), Shell.MaxFloatErrCm / RadiusCm < 1.0e-6);
		}
		return true;
	}, 30.0);
	AddCommand(Scenario);
	return true;
}

// Suborbital hops used to sit at the 4x atmosphere rate for the whole conic
// because the periapsis was below the safe altitude, even at a 300 km apoapsis
// on a rail arc. The controller now scales the cap with the time remaining to
// the next inbound safe-altitude crossing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSuborbitalAutoWarpTest, "CosmFoundry.Flight.SuborbitalAutoWarp", GameplayFlags)
bool FCosmSuborbitalAutoWarpTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("a suborbital rail arc gets a >4x cap at apoapsis and slows near the boundary"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!World || !Vessel || !GetHomeBody(*this, *World, Home))
		{
			return false;
		}
		UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
		UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
		if (!TestNotNull(TEXT("Shared clock"), Time)
			|| !TestNotNull(TEXT("Orbit subsystem"), Orbit))
		{
			return true;
		}
		FCosmBodyInfo NowBody;
		if (!TestTrue(TEXT("Home body resolves at the current epoch"),
			Orbit->GetBodyInfoAtTime(Home.Handle, Time->GetUniverseTime(), NowBody)))
		{
			return true;
		}
		Time->SetWarpIndex(7); // request 10000x; the safety cap must decide.

		const double R = NowBody.SurfaceRadiusM;
		const double Ra = R + 300000.0;
		const double Rp = R + 50000.0;
		const double A = 0.5 * (Ra + Rp);
		const double Va = FMath::Sqrt(NowBody.GM * (2.0 / Ra - 1.0 / A));
		if (!TestTrue(TEXT("Rail state accepted"),
			Vessel->ForceRailsState(NowBody.UniPosM + FVector(Ra, 0.0, 0.0), FVector(0.0, Va, 0.0))))
		{
			return true;
		}
		const double ApoapsisCap = Controller.ComputeSafetyWarpCap(*Vessel);
		TestTrue(TEXT("Suborbital apoapsis is allowed above 4x"),
			ApoapsisCap > 4.0);
		TestTrue(TEXT("Suborbital cap respects the per-body space cap"),
			ApoapsisCap <= Home.MaxSpaceWarpRate + 1.0e-6);
		Controller.UpdateWarpSafety(0.016f);
		TestTrue(TEXT("Shared safety cap exposes the suborbital boost"),
			Time->GetWarpRateCap() > 4.0);
		TestTrue(TEXT("Effective warp is above 4x at apoapsis"),
			Time->GetEffectiveWarpRate() > 4.0);

		// One second before the inbound safe-altitude crossing the approach cap
		// must be back at the atmosphere band instead of skipping reentry.
		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		if (!TestTrue(TEXT("Rail elements available"),
			Vessel->GetOrbitElements(Elements, Parent) && Parent == Home.Handle))
		{
			return true;
		}
		const double SafeRadiusM = R + Home.SafeWarpAltitudeM;
		double ToBoundarySec = 0.0;
		if (!TestTrue(TEXT("Conic predicts the inbound boundary crossing"),
			CosmKepler::TimeToInboundRadius(
				Elements, NowBody.GM, Time->GetUniverseTime(), SafeRadiusM, ToBoundarySec))
			|| ToBoundarySec < 2.0)
		{
			return true;
		}
		CosmKepler::FOrbitalState NearBoundary;
		if (!TestTrue(TEXT("Near-boundary state solves"),
			CosmKepler::SolveState(Elements, NowBody.GM,
				Time->GetUniverseTime() + ToBoundarySec - 1.0, NearBoundary)))
		{
			return true;
		}
		if (!TestTrue(TEXT("Near-boundary rail state accepted"),
			Vessel->ForceRailsState(NowBody.UniPosM + NearBoundary.PosM, NearBoundary.VelMps)))
		{
			return true;
		}
		const double BoundaryCap = Controller.ComputeSafetyWarpCap(*Vessel);
		TestTrue(TEXT("Approach cap returns to the atmosphere band near the boundary"),
			FMath::Abs(BoundaryCap - Home.MaxAtmosphereWarpRate) <= 0.25);
		return true;
	}, 60.0);
	AddCommand(Scenario);
	return true;
}

namespace
{
	// Pick a sunlit, dry, nearly flat site away from the equator pad. Shared by
	// the headless physics audit and the rendered ground-level capture.
	bool FindSunlitPqsSite(FAutomationTestBase& Test, const ACosmPlanetActor& Planet,
		const FCosmBodyInfo& Body, double EpochSec, FVector& OutFixedDir, FCosmSurfaceSample& OutSite)
	{
		const double R = Planet.GetRadiusMeters();
		const FVector Sun = -Body.UniPosM.GetSafeNormal();
		double BestScore = -1.0;
		for (int32 I = 0; I < 4096; ++I)
		{
			const double Z = 0.12 + 0.72 * ((I % 512) / 511.0);
			const double A = I * 2.399963229728653;
			const double Rxy = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
			const FVector Fixed(Rxy * FMath::Cos(A), Rxy * FMath::Sin(A), Z);
			FCosmSurfaceSample Site;
			if (!Planet.SampleFixedSurface(Body.Handle, EpochSec, Fixed * Body.SurfaceRadiusM, Site))
			{
				continue;
			}
			if (Site.bHasOcean && Site.TerrainHeightM <= Site.SeaLevelM + 25.0)
			{
				continue;
			}
			const FVector Inertial = Site.BodyRelativeM.GetSafeNormal();
			if ((Inertial | Sun) < 0.35)
			{
				continue;
			}
			const FVector Up = Site.GetRadialUp();
			const FVector Normal = Planet.NaturalNormal(Site, 4.0);
			const double Slope = FMath::Sqrt(FMath::Max(0.0, 1.0 - FMath::Square(Up | Normal)));
			if (Slope > 0.035)
			{
				continue;
			}
			const double Score = -Slope + 0.02 * (Inertial | Sun);
			if (Score > BestScore)
			{
				BestScore = Score;
				OutFixedDir = Fixed;
				OutSite = Site;
			}
		}
		if (BestScore < 0.0)
		{
			Test.AddError(TEXT("No sunlit flat dry PQS site found"));
			return false;
		}
		return true;
	}

	void ResetShipForPqsAudit(AVessel& Ship)
	{
		Ship.CutThrottle();
		Ship.StopRcs();
		Ship.SetSasMode(0);
		Ship.SetAutomationCommand({});
		auto Steering = Ship.CaptureSteeringState();
		Steering.Throttle = 0.0;
		Steering.SasMode = 0;
		Steering.ManualAngularVelocityLocalRad = FVector::ZeroVector;
		Steering.GuidanceDirection = FVector::ZeroVector;
		Steering.GuidanceThrottleAxis = 0.0f;
		Steering.GuidanceThrottleTarget.Reset();
		Steering.GuidanceAlignmentAxis = FVector::ZeroVector;
		Steering.RcsTranslation = FVector::ZeroVector;
		Steering.RcsRemainingSec = 0.0;
		Ship.RestoreSteeringState(Steering);
	}

	struct FPqsSurfaceAuditState
	{
		FCosmBodyHandle Body;
		double StartUniverseSec = 0.0;
		double MeasureStartSec = -1.0;
		bool bMeasuring = false;
		bool bChaosSeen = false;
		int32 Frames = 0;
		int32 ChaosFrames = 0;
		int32 ContactEvents = 0;
		bool bHaveFirst = false;
		FVector FirstBodyFixedM = FVector::ZeroVector;
		FVector PrevBodyFixedM = FVector::ZeroVector;
		double MaxDriftCm = 0.0;
		double MaxStepCm = 0.0;
		double MaxSurfaceRelMps = 0.0;
		double MaxMapErrCm = 0.0;
		double MaxPlanetMapErrCm = 0.0;
		double MaxVisualPairM = 0.0;
		double MaxVisualAnalyticM = 0.0;
		double MaxCollisionAnalyticM = 0.0;
		double MaxFootGapCm = 0.0;
		int32 FootSamples = 0;
		double MaxMeshTransformErrCm = 0.0;
		double MaxMeshQuatErr = 0.0;
		int32 MaxPending = 0;
		int32 MaxQueued = 0;
		int32 MaxHoles = 0;
		int32 MinVisibleChunks = MAX_int32;
		int32 MaxVisibleChunks = 0;
		int32 MinDisplayLeaves = MAX_int32;
		int32 MaxDisplayLeaves = 0;
		int32 MinSupportPoints = MAX_int32;
		int32 MaxSupportPoints = 0;
		int32 MaxSupportRows = 0;
		int32 MeshUpdatesAtStart = 0;
		int32 MeshUpdatesDuring = 0;
	};

	bool AuditPqsSurfaceFrame(FAutomationTestBase& Test, ACosmPlayerController& Controller,
		const TSharedRef<FPqsSurfaceAuditState>& State, bool bFinalize)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, State->Body);
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!Planet || !Planet->GetTerrainLOD() || !Origin || !Orbit || !Time)
		{
			Test.AddError(TEXT("PQS surface audit world subsystems missing"));
			return true;
		}
		UCosmTerrainLODComponent* Terrain = Planet->GetTerrainLOD();
		const double EpochSec = Time->GetUniverseTime();
		const double Elapsed = EpochSec - State->StartUniverseSec;
		FCosmBodyInfo BodyNow;
		if (!Orbit->GetBodyInfoAtTime(State->Body, EpochSec, BodyNow))
		{
			return false;
		}

		if (!State->bMeasuring)
		{
			if (Ship.IsChaosSurfaceActive())
			{
				State->bChaosSeen = true;
			}
			FVector RelPosM, RelVelMps;
			const bool bHaveState = Ship.GetBodyRelativeState(State->Body, RelPosM, RelVelMps);
			bool bProbeReady = false;
			if (bHaveState && Planet->GetTerrainLOD())
			{
				const FCosmRadialProbe Probe = Terrain->ProbeSurface(RelPosM.GetSafeNormal());
				bProbeReady = Probe.VisualM.IsSet() && Probe.CollisionM.IsSet();
			}
			const bool bTerrainReady = Terrain->HasCompleteVisibleCoverage()
				&& Terrain->GetPendingBuildCount() == 0 && Terrain->GetQueuedBuildCount() == 0
				&& bProbeReady;
			if ((!State->bChaosSeen || Elapsed < 5.0 || !bTerrainReady) && Elapsed < 25.0)
			{
				return false;
			}
			if (!State->bChaosSeen)
			{
				Test.AddError(FString::Printf(TEXT("PQS surface audit never entered the Chaos local layer (elapsed %.2f s, coverage=%d, probe=%d)"),
					Elapsed, Terrain->HasCompleteVisibleCoverage() ? 1 : 0, bProbeReady ? 1 : 0));
				return true;
			}
			if (!bTerrainReady)
			{
				Test.AddError(FString::Printf(TEXT("PQS surface audit terrain did not settle (elapsed %.2f s, coverage=%d pending=%d queued=%d probe=%d)"),
					Elapsed, Terrain->HasCompleteVisibleCoverage() ? 1 : 0, Terrain->GetPendingBuildCount(),
					Terrain->GetQueuedBuildCount(), bProbeReady ? 1 : 0));
				return true;
			}
			State->bMeasuring = true;
			State->MeasureStartSec = EpochSec;
			State->MeshUpdatesAtStart = Terrain->GetMeshUpdatesTotal();
			return false;
		}

		// Per-frame measurement window in the local PQS/Chaos layer.
		FVector RelPosM, RelVelMps;
		if (!Ship.GetBodyRelativeState(State->Body, RelPosM, RelVelMps))
		{
			return false;
		}
		const FQuat PlanetRot = Planet->GetActorQuat();
		const FVector PlanetUniM = Planet->GetUniversePosMeters();
		const FVector BodyFixedM = PlanetRot.UnrotateVector(RelPosM);
		if (!State->bHaveFirst)
		{
			State->FirstBodyFixedM = BodyFixedM;
			State->PrevBodyFixedM = BodyFixedM;
			State->bHaveFirst = true;
		}
		else
		{
			State->MaxStepCm = FMath::Max(State->MaxStepCm, FVector::Dist(BodyFixedM, State->PrevBodyFixedM) * 100.0);
			State->PrevBodyFixedM = BodyFixedM;
		}
		State->MaxDriftCm = FMath::Max(State->MaxDriftCm, FVector::Dist(BodyFixedM, State->FirstBodyFixedM) * 100.0);
		++State->Frames;
		if (Ship.IsChaosSurfaceActive()) { ++State->ChaosFrames; }

		const FVector Spin = UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, State->Body);
		State->MaxSurfaceRelMps = FMath::Max(State->MaxSurfaceRelMps, (RelVelMps - FVector::CrossProduct(Spin, RelPosM)).Size());
		State->MaxMapErrCm = FMath::Max(State->MaxMapErrCm,
			FVector::Dist(Origin->ToWorldCm(Ship.GetUniversePosMeters()), Ship.GetActorLocation()));
		State->MaxPlanetMapErrCm = FMath::Max(State->MaxPlanetMapErrCm,
			FVector::Dist(Origin->ToWorldCm(PlanetUniM), Planet->GetActorLocation()));

		const int32 SupportPoints = Ship.GetLastContactPointCount();
		State->MinSupportPoints = FMath::Min(State->MinSupportPoints, SupportPoints);
		State->MaxSupportPoints = FMath::Max(State->MaxSupportPoints, SupportPoints);
		int32 SupportRows = 0;
		for (const CosmStructure::FCosmPartForceRecord& Row : Ship.GetStepForceRecords())
		{
			if ((Row.Source == CosmStructure::ECosmLoadSource::Contact || Row.Source == CosmStructure::ECosmLoadSource::Gear)
				&& Row.ForceLocalN.SizeSquared() > 1.0e-12)
			{
				++SupportRows;
			}
		}
		State->MaxSupportRows = FMath::Max(State->MaxSupportRows, SupportRows);

		// Local precision layer: visual mesh, cooked collision twin and the
		// analytic field at the same body-fixed ray must agree.
		const FVector UpInertial = RelPosM.GetSafeNormal();
		const FCosmRadialProbe Probe = Terrain->ProbeSurface(UpInertial);
		if (Probe.VisualM.IsSet() && Probe.CollisionM.IsSet())
		{
			const double Visual = Probe.VisualM.GetValue();
			const double Collision = Probe.CollisionM.GetValue();
			State->MaxVisualPairM = FMath::Max(State->MaxVisualPairM, FMath::Abs(Visual - Collision));
			FCosmSurfaceSample Floor;
			if (CosmFlightSurface::SampleFloor(*Planet, State->Body, EpochSec, RelPosM, Floor))
			{
				const double Analytic = Floor.GetFloorHeightM();
				State->MaxVisualAnalyticM = FMath::Max(State->MaxVisualAnalyticM, FMath::Abs(Visual - Analytic));
				State->MaxCollisionAnalyticM = FMath::Max(State->MaxCollisionAnalyticM, FMath::Abs(Collision - Analytic));
			}
		}
		// Foot tips must rest on the displayed PQS triangles, not float or sink
		// through them. Measure radial gap from each foot tip to the mesh surface.
		const double RadiusM = Planet->GetRadiusMeters();
		const FQuat ShipRot = Ship.GetActorQuat();
		for (const FVector& TipLocalM : Ship.GetLegTipsLocalM())
		{
			const FVector FootRelM = RelPosM + ShipRot.RotateVector(TipLocalM);
			const double FootRadiusM = FootRelM.Size();
			if (FootRadiusM < 1.0) { continue; }
			const FCosmRadialProbe FootProbe = Terrain->ProbeSurface(FootRelM / FootRadiusM);
			if (FootProbe.VisualM.IsSet())
			{
				const double GapCm = (FootRadiusM - (RadiusM + FootProbe.VisualM.GetValue())) * 100.0;
				State->MaxFootGapCm = FMath::Max(State->MaxFootGapCm, FMath::Abs(GapCm));
				++State->FootSamples;
			}
		}

		// Display layer: every visible PQS chunk must stay locked to the planet
		// transform, coverage/LOD must not churn after streaming settles.
		TInlineComponentArray<UProceduralMeshComponent*> Meshes(Planet);
		for (const UProceduralMeshComponent* Mesh : Meshes)
		{
			if (!Mesh || !Mesh->IsVisible() || Mesh->GetAttachParent() != Planet->GetRootComponent())
			{
				continue;
			}
			if (Mesh == Planet->OceanSphere || Mesh == Planet->WeatherShell || Mesh == Planet->PlantPatch)
			{
				continue;
			}
			const FVector ExpectedCm = Planet->GetActorTransform().TransformPosition(Mesh->GetRelativeLocation());
			State->MaxMeshTransformErrCm = FMath::Max(State->MaxMeshTransformErrCm,
				FVector::Dist(Mesh->GetComponentLocation(), ExpectedCm));
			State->MaxMeshQuatErr = FMath::Max(State->MaxMeshQuatErr,
				Mesh->GetComponentQuat().AngularDistance(Planet->GetActorQuat()));
		}
		const int32 VisibleChunks = Terrain->GetVisibleChunkCount();
		const int32 DisplayLeaves = Terrain->GetDisplayLeafCount();
		State->MinVisibleChunks = FMath::Min(State->MinVisibleChunks, VisibleChunks);
		State->MaxVisibleChunks = FMath::Max(State->MaxVisibleChunks, VisibleChunks);
		State->MinDisplayLeaves = FMath::Min(State->MinDisplayLeaves, DisplayLeaves);
		State->MaxDisplayLeaves = FMath::Max(State->MaxDisplayLeaves, DisplayLeaves);
		State->MaxPending = FMath::Max(State->MaxPending, Terrain->GetPendingBuildCount());
		State->MaxQueued = FMath::Max(State->MaxQueued, Terrain->GetQueuedBuildCount());
		State->MaxHoles = FMath::Max(State->MaxHoles, Terrain->GetVisibleHoleLeafCount());

		if (!bFinalize && EpochSec - State->MeasureStartSec < 4.0)
		{
			return false;
		}

		State->MeshUpdatesDuring = Terrain->GetMeshUpdatesTotal() - State->MeshUpdatesAtStart;
		Test.AddInfo(FString::Printf(
			TEXT("PqsSurfaceAudit: frames=%d chaosFrames=%d contacts=%d driftCm=%.4f maxStepCm=%.4f surfaceRelMps=%.5f mapErrCm=%.4f planetMapErrCm=%.5f"),
			State->Frames, State->ChaosFrames, State->ContactEvents, State->MaxDriftCm, State->MaxStepCm,
			State->MaxSurfaceRelMps, State->MaxMapErrCm, State->MaxPlanetMapErrCm));
		Test.AddInfo(FString::Printf(
			TEXT("PqsSurfaceAudit: pairM=%.6f visualAnalyticM=%.6f collisionAnalyticM=%.6f footSamples=%d maxFootGapCm=%.4f supportPoints=%d..%d maxRows=%d"),
			State->MaxVisualPairM, State->MaxVisualAnalyticM, State->MaxCollisionAnalyticM,
			State->FootSamples, State->MaxFootGapCm, State->MinSupportPoints, State->MaxSupportPoints, State->MaxSupportRows));
		Test.AddInfo(FString::Printf(
			TEXT("PqsSurfaceAudit: meshTransformErrCm=%.5f meshQuatErrRad=%.3e meshUpdates=%d pendingMax=%d queuedMax=%d holesMax=%d visible=%d..%d displayLeaves=%d..%d"),
			State->MaxMeshTransformErrCm, State->MaxMeshQuatErr, State->MeshUpdatesDuring,
			State->MaxPending, State->MaxQueued, State->MaxHoles, State->MinVisibleChunks, State->MaxVisibleChunks,
			State->MinDisplayLeaves, State->MaxDisplayLeaves));

		Test.TestTrue(TEXT("PQS surface audit stayed in the Chaos local layer"), State->ChaosFrames >= State->Frames / 2 && State->ChaosFrames > 20);
		Test.TestTrue(FString::Printf(TEXT("Settled hull drifts less than 1 cm on natural terrain (%.4f cm)"), State->MaxDriftCm), State->MaxDriftCm < 1.0);
		Test.TestTrue(FString::Printf(TEXT("Sub-centimetre per-frame motion (%.4f cm)"), State->MaxStepCm), State->MaxStepCm < 0.1);
		Test.TestTrue(FString::Printf(TEXT("Surface-relative speed settles (%.5f m/s)"), State->MaxSurfaceRelMps), State->MaxSurfaceRelMps < 0.05);
		Test.TestTrue(FString::Printf(TEXT("Actor transform matches universe mapping (%.4f cm)"), State->MaxMapErrCm), State->MaxMapErrCm < 1.0);
		Test.TestTrue(FString::Printf(TEXT("Planet transform matches universe mapping (%.5f cm)"), State->MaxPlanetMapErrCm), State->MaxPlanetMapErrCm < 0.01);
		Test.TestTrue(FString::Printf(TEXT("Visual and cooked collision PQS agree within 5 mm (%.6f m)"), State->MaxVisualPairM), State->MaxVisualPairM < 0.005);
		Test.TestTrue(FString::Printf(TEXT("PQS mesh matches analytic terrain within 5 cm (visual %.6f m, collision %.6f m)"),
			State->MaxVisualAnalyticM, State->MaxCollisionAnalyticM), State->MaxVisualAnalyticM < 0.05 && State->MaxCollisionAnalyticM < 0.05);
		Test.TestTrue(TEXT("Foot tips were sampled against visible PQS triangles"), State->FootSamples >= State->Frames * 4);
		Test.TestTrue(FString::Printf(TEXT("Foot tips rest on PQS triangles (max gap %.3f cm)"), State->MaxFootGapCm), State->MaxFootGapCm < 8.0);
		Test.TestTrue(TEXT("Contact probes report multiple support points"), State->MaxSupportPoints >= 2);
		Test.TestTrue(FString::Printf(TEXT("Visible PQS chunks stay locked to the planet transform (%.5f cm)"), State->MaxMeshTransformErrCm),
			State->MaxMeshTransformErrCm < 0.1);
		Test.TestTrue(FString::Printf(TEXT("Visible PQS chunk rotation matches the planet (%.3e rad)"), State->MaxMeshQuatErr), State->MaxMeshQuatErr < 1.0e-7);
		Test.TestEqual(TEXT("No PQS mesh rebuilds during the settled window"), State->MeshUpdatesDuring, 0);
		Test.TestEqual(TEXT("No PQS build queue churn during the settled window"), State->MaxQueued, 0);
		Test.TestEqual(TEXT("No visible PQS holes during the settled window"), State->MaxHoles, 0);
		Test.TestTrue(FString::Printf(TEXT("Visible PQS leaf set stays stable (%d..%d)"), State->MinDisplayLeaves, State->MaxDisplayLeaves),
			State->MaxDisplayLeaves - State->MinDisplayLeaves <= 1 && State->MinDisplayLeaves > 0);
		return true;
	}
}

// Surface PQS display + local precision physics audit: place the default
// four-legged vessel on natural (non-pad) terrain, let the local Chaos layer
// settle, then measure PQS/collision/analytic agreement, foot contact gap,
// body-fixed drift, and display chunk stability over four seconds while the
// planet rotates under frame drag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSurfacePqsPhysicsAuditTest, "CosmFoundry.Origin.SurfacePqsPhysicsAudit", GameplayFlags)
bool FCosmSurfacePqsPhysicsAuditTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto State = MakeShared<FPqsSurfaceAuditState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("placing the vessel over natural PQS terrain"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		if (!TestNotNull(TEXT("Home planet actor"), Planet) || !TestNotNull(TEXT("Origin subsystem"), Origin))
		{
			return true;
		}
		const double EpochSec = World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		FVector SiteFixedDir = FVector::ZeroVector;
		FCosmSurfaceSample Site;
		if (!FindSunlitPqsSite(*this, *Planet, Home, EpochSec, SiteFixedDir, Site)) { return true; }
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		ResetShipForPqsAudit(Ship);
		const FVector Up = Site.GetRadialUp();
		const double GroundRadiusM = Site.DatumRadiusM + Site.GetNaturalHeightM();
		const FVector Position = Up * (GroundRadiusM + Ship.GetGroundContactReachM() + 0.05);
		const FVector Spin = UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle);
		Ship.SetLandedSleep(false);
		Ship.SetBodyRelativeState(Home.Handle, Position, FVector::CrossProduct(Spin, Position));
		FVector Tangent = FVector::CrossProduct(Up, FVector::ForwardVector).GetSafeNormal();
		if (Tangent.IsNearlyZero()) { Tangent = FVector::CrossProduct(Up, FVector::RightVector).GetSafeNormal(); }
		Ship.AlignToLaunchPad(Up, Tangent);
		Ship.OnTerrainContact.AddLambda([State](AVessel&, FCosmBodyHandle, const FVector&, const FVector&)
		{
			++State->ContactEvents;
		});
		Origin->SetFocusActor(&Ship);
		Origin->SetRebaseEnabled(true);
		Origin->SetFrameDragEnabled(true);
		Origin->InitializeOriginAt(Home.UniPosM + Position);
		State->Body = Home.Handle;
		State->StartUniverseSec = EpochSec;
		AddInfo(FString::Printf(TEXT("PqsSurfaceAudit: site fixed=(%.4f,%.4f,%.4f) heightM=%.3f startWorldM=%.2f"),
			SiteFixedDir.X, SiteFixedDir.Y, SiteFixedDir.Z, Site.GetNaturalHeightM(), Position.Size() - GroundRadiusM));
		return true;
	});
	Scenario->AddStep(TEXT("measuring PQS display and local Chaos physics precision"), [this, State](ACosmPlayerController& Controller)
	{
		return AuditPqsSurfaceFrame(*this, Controller, State, false);
	}, 90.0);
	AddCommand(Scenario);
	return true;
}

// Rendered companion: hold a body-fixed 2 m observer above the PQS surface
// while the planet rotates, capture twelve consecutive frames for external
// pixel-difference analysis, and verify camera/chunk/ground invariants.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRenderedPqsGroundStabilityTest, "CosmFoundry.Rendered.PqsGroundStability", GameplayFlags)
bool FCosmRenderedPqsGroundStabilityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender()) { return true; }
	struct FGroundCaptureState
	{
		FCosmBodyHandle Body;
		FString BodyName;
		FVector SiteFixedDir = FVector::ZeroVector;
		double RadiusM = 0.0;
		double StartSec = 0.0;
		int32 Frame = 0;
		int32 PostFrames = 0;
		bool bMeasuring = false;
		int32 StableFrames = 0;
		int32 LastLeaves = -1;
		int32 LastVisible = -1;
		int32 Frames = 0;
		double MaxCameraStepCm = 0.0;
		double MaxCameraDriftCm = 0.0;
		FVector FirstCameraCm = FVector::ZeroVector;
		FVector PrevCameraCm = FVector::ZeroVector;
		double MaxSiteDirErrRad = 0.0;
		double MaxMeshTransformErrCm = 0.0;
		double MaxVisualPairM = 0.0;
		int32 MaxHoles = 0;
		int32 MinVisibleChunks = MAX_int32;
		int32 MaxVisibleChunks = 0;
		int32 MinDisplayLeaves = MAX_int32;
		int32 MaxDisplayLeaves = 0;
		int32 MeshUpdates = 0;
	};
	auto State = MakeShared<FGroundCaptureState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("placing a fixed 2 m observer above natural PQS terrain"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!TestNotNull(TEXT("Home planet actor"), Planet) || !TestNotNull(TEXT("Time subsystem"), Time)) { return true; }
		const double EpochSec = Time->GetUniverseTime();
		FVector SiteFixedDir = FVector::ZeroVector;
		FCosmSurfaceSample Site;
		if (!FindSunlitPqsSite(*this, *Planet, Home, EpochSec, SiteFixedDir, Site)) { return true; }
		State->Body = Home.Handle;
		State->BodyName = Home.Name.ToString();
		State->SiteFixedDir = SiteFixedDir;
		const double R = Planet->GetRadiusMeters();
		const double H = Planet->GetHeightAtDirMeters(SiteFixedDir);
		State->RadiusM = R + FMath::Max(H, Site.bHasOcean ? Site.SeaLevelM : H) + 2.0;
		IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, &World);
		ACosmObserverPawn* Viewer = Cast<ACosmObserverPawn>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Observer pawn possessed"), Viewer)) { return true; }
		FVector X, Y;
		SiteFixedDir.FindBestAxisVectors(X, Y);
		const FQuat Orient = FRotationMatrix::MakeFromXZ(X, SiteFixedDir).ToQuat()
			* FRotator(-12.0f, 0.0f, 0.0f).Quaternion();
		Viewer->InitializeAt(Home.Handle, SiteFixedDir, State->RadiusM, Orient, Viewer->GetReturnPawn());
		State->StartSec = Time->GetUniverseTime();
		return true;
	});
	Scenario->AddStep(TEXT("capturing twelve consecutive frames at the fixed ground anchor"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		ACosmObserverPawn* Viewer = Cast<ACosmObserverPawn>(Controller.GetPawn());
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, State->Body);
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!TestNotNull(TEXT("Observer pawn"), Viewer) || !TestNotNull(TEXT("Planet actor"), Planet) || !TestNotNull(TEXT("Time"), Time))
		{
			return true;
		}
		UCosmTerrainLODComponent* Terrain = Planet->GetTerrainLOD();
		const double Elapsed = Time->GetUniverseTime() - State->StartSec;
		if (State->Frame == 0 && !State->bMeasuring)
		{
			const FCosmRadialProbe Probe = Terrain->ProbeSurface(Planet->GetActorQuat().RotateVector(State->SiteFixedDir));
			const int32 LeavesNow = Terrain->GetDisplayLeafCount();
			const int32 VisibleNow = Terrain->GetVisibleChunkCount();
			const bool bStreaming = Terrain->GetMeshUpdatesThisFrame() != 0
				|| Terrain->GetPendingBuildCount() != 0 || Terrain->GetQueuedBuildCount() != 0;
			if (!bStreaming && LeavesNow == State->LastLeaves && VisibleNow == State->LastVisible)
			{
				++State->StableFrames;
			}
			else
			{
				State->StableFrames = 0;
			}
			State->LastLeaves = LeavesNow;
			State->LastVisible = VisibleNow;
			const bool bReady = Terrain->HasCompleteVisibleCoverage()
				&& !bStreaming && State->StableFrames >= 12
				&& Probe.VisualM.IsSet() && Probe.CollisionM.IsSet()
				&& (Planet->FarShell == nullptr || !Planet->FarShell->IsVisible())
				&& Elapsed >= 2.0;
			if (!bReady && Elapsed < 25.0) { return false; }
			if (!bReady)
			{
				AddError(FString::Printf(TEXT("Ground PQS capture did not settle (elapsed %.2f s coverage=%d pending=%d queued=%d stable=%d)"),
					Elapsed, Terrain->HasCompleteVisibleCoverage() ? 1 : 0,
					Terrain->GetPendingBuildCount(), Terrain->GetQueuedBuildCount(), State->StableFrames));
				return true;
			}
			State->bMeasuring = true;
		}
		if (State->Frame < 12)
		{
			FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("PqsGround_%s_%02d"), *State->BodyName, State->Frame), false, false);
			const FVector CamCm = Viewer->GetActorLocation();
			if (State->Frames++ == 0)
			{
				State->FirstCameraCm = CamCm;
				State->PrevCameraCm = CamCm;
			}
			else
			{
				State->MaxCameraStepCm = FMath::Max(State->MaxCameraStepCm, FVector::Dist(CamCm, State->PrevCameraCm));
				State->PrevCameraCm = CamCm;
			}
			State->MaxCameraDriftCm = FMath::Max(State->MaxCameraDriftCm, FVector::Dist(CamCm, State->FirstCameraCm));
			const FQuat PlanetRot = Planet->GetActorQuat();
			const FVector SiteDirNow = PlanetRot.UnrotateVector((Viewer->GetActorLocation() - Planet->GetActorLocation()) * 0.01).GetSafeNormal();
			const double SiteAngleErr = FMath::Acos(FMath::Clamp(SiteDirNow | State->SiteFixedDir, -1.0, 1.0));
			State->MaxSiteDirErrRad = FMath::Max(State->MaxSiteDirErrRad, SiteAngleErr);
			// Mesh/ground invariants sampled on the same frames as the screenshots.
			TInlineComponentArray<UProceduralMeshComponent*> Meshes(Planet);
			for (const UProceduralMeshComponent* Mesh : Meshes)
			{
				if (!Mesh || !Mesh->IsVisible() || Mesh->GetAttachParent() != Planet->GetRootComponent()) { continue; }
				if (Mesh == Planet->OceanSphere || Mesh == Planet->WeatherShell || Mesh == Planet->PlantPatch) { continue; }
				const FVector ExpectedCm = Planet->GetActorTransform().TransformPosition(Mesh->GetRelativeLocation());
				State->MaxMeshTransformErrCm = FMath::Max(State->MaxMeshTransformErrCm, FVector::Dist(Mesh->GetComponentLocation(), ExpectedCm));
			}
			const FCosmRadialProbe Probe = Terrain->ProbeSurface(PlanetRot.RotateVector(State->SiteFixedDir));
			if (Probe.VisualM.IsSet() && Probe.CollisionM.IsSet())
			{
				State->MaxVisualPairM = FMath::Max(State->MaxVisualPairM, FMath::Abs(Probe.VisualM.GetValue() - Probe.CollisionM.GetValue()));
			}
			State->MaxHoles = FMath::Max(State->MaxHoles, Terrain->GetVisibleHoleLeafCount());
			const int32 Visible = Terrain->GetVisibleChunkCount();
			const int32 Leaves = Terrain->GetDisplayLeafCount();
			State->MinVisibleChunks = FMath::Min(State->MinVisibleChunks, Visible);
			State->MaxVisibleChunks = FMath::Max(State->MaxVisibleChunks, Visible);
			State->MinDisplayLeaves = FMath::Min(State->MinDisplayLeaves, Leaves);
			State->MaxDisplayLeaves = FMath::Max(State->MaxDisplayLeaves, Leaves);
			State->MeshUpdates += Terrain->GetMeshUpdatesThisFrame();
			++State->Frame;
			return false;
		}
		if (State->PostFrames++ < 2) { return false; }

		AddInfo(FString::Printf(
			TEXT("PqsGroundStability: %s frames=%d cameraStepCm=%.5f cameraDriftCm=%.5f siteDirErrRad=%.3e meshErrCm=%.5f pairM=%.6f holes=%d visible=%d..%d leaves=%d..%d updates=%d"),
			*State->BodyName, State->Frames, State->MaxCameraStepCm, State->MaxCameraDriftCm,
			State->MaxSiteDirErrRad, State->MaxMeshTransformErrCm, State->MaxVisualPairM, State->MaxHoles,
			State->MinVisibleChunks, State->MaxVisibleChunks, State->MinDisplayLeaves, State->MaxDisplayLeaves,
			State->MeshUpdates));
		TestTrue(TEXT("Observer stays on its body-fixed anchor"), State->MaxSiteDirErrRad < 1.0e-7);
		TestTrue(FString::Printf(TEXT("Observer camera moves sub-millimetre per frame (%.5f cm)"), State->MaxCameraStepCm), State->MaxCameraStepCm < 0.1);
		TestTrue(TEXT("PQS chunks stay locked to the planet transform"), State->MaxMeshTransformErrCm < 0.1);
		TestTrue(TEXT("Visual and collision surfaces agree under the camera"), State->MaxVisualPairM < 0.005);
		TestEqual(TEXT("No PQS holes during ground capture"), State->MaxHoles, 0);
		TestEqual(TEXT("No PQS mesh rebuilds during ground capture"), State->MeshUpdates, 0);
		TestTrue(FString::Printf(TEXT("LOD leaf set stable during ground capture (%d..%d)"), State->MinDisplayLeaves, State->MaxDisplayLeaves),
			State->MaxDisplayLeaves - State->MinDisplayLeaves <= 1 && State->MinDisplayLeaves > 0);
		IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, &World);
		return true;
	}, 60.0);
	AddCommand(Scenario);
	return true;
}

#endif
