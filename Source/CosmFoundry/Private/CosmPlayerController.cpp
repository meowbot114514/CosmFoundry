#include "CosmPlayerController.h"

#include "Algo/Find.h"
#include "CosmCameraRigComponent.h"
#include "CosmDevCommands.h"
#include "CosmInputRouterComponent.h"
#include "CosmMonitorSubsystem.h"
#include "CosmPlayerDebugMessage.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmPlayMenuSubsystem.h"
#include "CosmCareerSubsystem.h"
#include "CosmAeroInfoWindow.h"
#include "CosmSessionStart.h"
#include "CosmCommandAuthority.h"
#include "CosmOrbitOperation.h"
#include "CosmColonyScreen.h"
#include "CosmColonyState.h"
#include "CosmColonySubsystem.h"
#include "CosmColonyViewPawn.h"
#include "CosmContentCatalog.h"
#include "CosmConstructionSite.h"
#include "CosmFlightControlSubsystem.h"
#include "SCosmFlightInstruments.h"
#include "SCosmMissionScript.h"
#include "SCosmRcsControls.h"
#include "SCosmAircraftControls.h"
#include "SCosmLandingControls.h"
#include "SCosmRendezvousControls.h"
#include "CosmDockingPractice.h"
#include "CosmFlightSurface.h"
#include "CosmLighting.h"
#include "CosmosLightingRig.h"
#include "CosmosLightingSubsystem.h"
#include "SCosmOrbitOperations.h"
#include "SCosmSurveyCruise.h"
#include "SCosmTransferPlanner.h"
#include "SCosmVisualizationWindows.h"
#include "CosmTelemetrySubsystem.h"
#include "CosmTransferPlanner.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PostProcessVolume.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Components/SkyLightComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SViewport.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerInput.h"
#include "GameFramework/SpringArmComponent.h"
#include "Input/Reply.h"
#include "Kismet/GameplayStatics.h"
#include "Layout/Visibility.h"
#include "Misc/Crc.h"
#include "TimerManager.h"
#include "Styling/CoreStyle.h"
#include "Templates/TypeHash.h"
#include "Templates/Function.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "CosmNavBallWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SWeakWidget.h"

#include "CosmArchTrace.h"
#include "CosmArchWindow.h"
#include "Cosm3DMapPawn.h"
#include "CosmBuildManager.h"
#include "CosmCheats.h"
#include "CosmEvaCharacter.h"
#include "CosmGlobalSurfaceMap.h"
#include "CosmHexGrid.h"
#include "CosmKepler.h"
#include "CosmLambert.h"
#include "CosmLocalMapActor.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOrbitalTypes.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmBodyRotation.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetShellComponent.h"
#include "CosmPlanetTypes.h"
#include "CosmTerrainLODComponent.h"
#include "CosmSaveSubsystem.h"
#include "CosmSessionSubsystem.h"
#include "CosmSpaceSky.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "CosmSurfaceFlyer.h"

#include "CosmSurfaceRules.h"
#include "CosmSurveyPawn.h"
#include "CosmSystemMapHUD.h"
#include "CosmTerrainQuad.h"
#include "CosmTimeSubsystem.h"
#include "CosmWarpPolicy.h"
#include "CosmVesselActor.h"
#include "CosmDebris.h"
#include "CosmVabSubsystem.h"
#include "CosmVabHangar.h"
#include "CosmSignalSubsystem.h"
#include "CosmSignal.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselSimulationSubsystem.h"

namespace
{
	/** Time from now to the next periapsis of a bound orbit (0 = now). */
	double MissionTimeToPeriapsis(
		const FVector& RelPosM, const FVector& RelVelMps,
		double Mu, double SemiMajorM, double Eccentricity)
	{
		if (Mu <= 0.0 || SemiMajorM <= 0.0 || Eccentricity >= 1.0)
		{
			return 0.0;
		}
		const FVector H = FVector::CrossProduct(RelPosM, RelVelMps);
		const double HMag = H.Size();
		const double RMag = RelPosM.Size();
		if (HMag < 1.0 || RMag < 1.0)
		{
			return 0.0;
		}
		const FVector Normal = H / HMag;
		const FVector EVec = FVector::CrossProduct(RelVelMps, H) / Mu
			- RelPosM / RMag;
		if (EVec.IsNearlyZero())
		{
			return 0.0;
		}
		const FVector Ehat = EVec.GetSafeNormal();
		const FVector Rhat = RelPosM / RMag;
		double Nu = FMath::Atan2(
			FVector::DotProduct(FVector::CrossProduct(Ehat, Rhat), Normal),
			FVector::DotProduct(Ehat, Rhat));
		Nu = CosmTransferPlanner::WrapPositiveAngle(Nu);
		const double EAnom = 2.0 * FMath::Atan2(
			FMath::Sqrt(FMath::Max(1.0 - Eccentricity, 0.0))
				* FMath::Sin(Nu * 0.5),
			FMath::Sqrt(1.0 + Eccentricity) * FMath::Cos(Nu * 0.5));
		double MeanAnom = EAnom - Eccentricity * FMath::Sin(EAnom);
		MeanAnom = CosmTransferPlanner::WrapPositiveAngle(MeanAnom);
		const double MeanMotion = FMath::Sqrt(
			Mu / (SemiMajorM * SemiMajorM * SemiMajorM));
		if (MeanMotion <= 0.0)
		{
			return 0.0;
		}
		double ToPe = (2.0 * UE_DOUBLE_PI - MeanAnom) / MeanMotion;
		if (MeanAnom < 0.05 || ToPe < 5.0)
		{
			return 0.0;
		}
		return ToPe;
	}



	/**
	 * Build an inbound hyperbolic state at the SOI boundary aimed at a chosen
	 * periapsis. The dt is an assisted targeting value, not a free burn.
	 */
	bool BuildMissionApproachState(
		const FVector& BodyPosM, const FVector& BodyVelMps,
		const FVector& IncomingDir, double Mu, double SoiM,
		double PeriapsisM, double VInfMps,
		FVector& OutPosM, FVector& OutVelMps)
	{
		const FVector Dir = IncomingDir.GetSafeNormal();
		if (Dir.IsNearlyZero() || Mu <= 0.0 || SoiM < 10.0)
		{
			return false;
		}
		(void)BodyVelMps;
		const FVector Ref = FMath::Abs(Dir.Z) < 0.9
			? FVector::UpVector : FVector::RightVector;
		FVector Side = FVector::CrossProduct(Dir, Ref).GetSafeNormal();
		if (Side.IsNearlyZero())
		{
			return false;
		}
		const double VBoundary = FMath::Sqrt(
			FMath::Max(VInfMps * VInfMps, 1.0) + 2.0 * Mu / SoiM);

		auto PeAt = [&](double ImpactM)
		{
			// Keep the injection point inside the SOI even for a large impact
			// parameter: trade along-track distance for lateral offset.
			const double AlongM = FMath::Sqrt(FMath::Max(
				SoiM * SoiM - ImpactM * ImpactM, 0.0)) * 0.98;
			const FVector R = -Dir * AlongM + Side * ImpactM;
			const FVector V = Dir * VBoundary;
			CosmTransferPlanner::FCosmMissionConic Conic;
			if (!CosmTransferPlanner::EvaluateMissionConic(R, V, Mu, Conic))
			{
				return 0.0;
			}
			return Conic.PeriapsisM;
		};

		double Lo = 0.0;
		double Hi = SoiM * 0.95;
		if (PeAt(Hi) < PeriapsisM)
		{
			return false;
		}
		for (int32 Iter = 0; Iter < 60; ++Iter)
		{
			const double Mid = 0.5 * (Lo + Hi);
			if (PeAt(Mid) < PeriapsisM)
			{
				Lo = Mid;
			}
			else
			{
				Hi = Mid;
			}
		}
		const double ImpactM = 0.5 * (Lo + Hi);
		const double AlongM = FMath::Sqrt(FMath::Max(
			SoiM * SoiM - ImpactM * ImpactM, 0.0)) * 0.98;
		OutPosM = BodyPosM - Dir * AlongM + Side * ImpactM;
		// AVessel::UniVelMps is the velocity relative to the current SOI body,
		// not the absolute universe velocity. Return the body-relative value.
		OutVelMps = Dir * VBoundary;
		return true;
	}

}

ACosmPlayerController::ACosmPlayerController()
{
	CameraRig = CreateDefaultSubobject<UCosmCameraRigComponent>(TEXT("CameraRig"));
	DevCommands = CreateDefaultSubobject<UCosmDevCommands>(TEXT("DevCommands"));
	InputRouter = CreateDefaultSubobject<UCosmInputRouterComponent>(TEXT("InputRouter"));
	bShowMouseCursor = false;
}

void ACosmPlayerController::InitInputSystem()
{
	Super::InitInputSystem();
	// The engine's BaseInput.ini binds function keys to editor debugging
	// commands (F2 -> "viewmode unlit", F3 -> lit, F4 -> lit_detaillighting,
	// F9 -> "shot showui"), and UPlayerInput executes those bindings in -game
	// too. Those keys are gameplay actions here: F2 opens the visualization
	// hub, F3 the transfer planner, F4 the monitor and F9 jettison fairings.
	// Leaving the debug bindings active switches the whole scene to an unlit
	// or detail-lighting view mode the moment the hub opens (flat albedo, no
	// lighting/shadows/post process) and takes surprise screenshots on fairing
	// jettison. Strip only those conflicting debug entries; F1/F5/F11 stay as
	// intentional developer shortcuts.
	if (PlayerInput)
	{
		const FKey ReservedKeys[] = { EKeys::F2, EKeys::F3, EKeys::F4, EKeys::F9 };
		for (int32 Index = PlayerInput->DebugExecBindings.Num() - 1; Index >= 0; --Index)
		{
			const FKeyBind& Bind = PlayerInput->DebugExecBindings[Index];
			const bool bReservedKey = Algo::Find(ReservedKeys, Bind.Key) != nullptr;
			if (bReservedKey
				&& (Bind.Command.Contains(TEXT("viewmode"), ESearchCase::IgnoreCase)
					|| Bind.Command.Contains(TEXT("shot"), ESearchCase::IgnoreCase)))
			{
				UE_LOG(LogTemp, Display,
					TEXT("CosmInput: removed engine debug binding %s -> %s (key reserved for gameplay)"),
					*Bind.Key.ToString(), *Bind.Command);
				PlayerInput->DebugExecBindings.RemoveAt(Index);
			}
		}
	}
}

void ACosmPlayerController::BeginPlay()
{
	Super::BeginPlay();
	// The release build intentionally keeps the development parameter readout
	// (SKY/ORBIT/VESSEL/TERRAIN/FPS). Shipping defaults can hide the screen
	// message pass, so force it on for this milestone.
	if (GEngine)
	{
		GEngine->bEnableOnScreenDebugMessages = true;
		GEngine->bEnableOnScreenDebugMessagesDisplay = true;
	}
	// Left mouse belongs to the interface: menus, HUD buttons, placement confirm
	// and colony dragging all click with it. Dragging the view is right-drag by
	// default, which is what the rest of the genre does; -CosmLmbLook opts back
	// into the old binding and [ / ] toggles it at runtime.
	bUseLeftMouseLook = FParse::Param(
		FCommandLine::Get(), TEXT("CosmLmbLook"));
	UCosmInputRouterComponent::RegisterDefaultMappings();

	UWorld* World = GetWorld();
	if (World)
	{
		if (UGameInstance* GameInstance = World->GetGameInstance())
		{
			if (UCosmSessionSubsystem* Session = GameInstance->GetSubsystem<UCosmSessionSubsystem>())
			{
				if (Session->bHasVabConfig)
				{
					VabConfig = Session->VabConfig;
				}
			}
		}
	}

	bLandingProbeEnabled = FParse::Param(
		FCommandLine::Get(), TEXT("CosmLandingLog"));
	FParse::Value(
		FCommandLine::Get(), TEXT("CosmHoldAlt="), CosmHoldAltitudeKm);
	const bool bLookDown = FParse::Param(
		FCommandLine::Get(), TEXT("CosmLookDown"));

	FString StartupLoadSlot;
	UCosmSaveSubsystem* StartupSave = GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
	const bool bLoading = World && StartupSave && StartupSave->ConsumeStartupLoad(StartupLoadSlot);
	const bool bResuming = bLoading;
	const auto Start = CosmSessionStart::Resolve(bResuming,
		World && UCosmPlayMenuSubsystem::IsNewBaseSession(*World),
		World && World->URL.HasOption(TEXT("CosmCareer")), FCommandLine::Get());
	bStartingCareer = Start == CosmSessionStart::EMode::Career;
	bDemoBaseMode = bStartingCareer || Start == CosmSessionStart::EMode::Base;
	if (bDemoBaseMode)
	{
		GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->Restore({});
	}
	CosmCheats::bInfiniteFuel = !bStartingCareer && !GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->IsEnabled()
		&& FParse::Param(FCommandLine::Get(), TEXT("CosmInfiniteFuel"));
	AttachCareerPanel();
	if (bLoading)
	{
		World->GetTimerManager().SetTimer(
			StartupLoadTimer,
			FTimerDelegate::CreateWeakLambda(
				this, [this, StartupLoadSlot]()
				{
					// PrepareForWorldRestore clears this timer and releases its captures.
					const FString Slot = StartupLoadSlot;
					CosmLoadSlot(Slot);
				}),
			5.0f, false);
	}
	if (World && Start == CosmSessionStart::EMode::FreeFlight && FParse::Param(
		FCommandLine::Get(), TEXT("CosmCatalogCraft")))
	{
		FTimerHandle CraftHandle;
		World->GetTimerManager().SetTimer(
			CraftHandle,
			FTimerDelegate::CreateWeakLambda(this, [this]()
			{
				AVessel* Vessel = Cast<AVessel>(GetPawn());
				if (!Vessel)
				{
					return;
				}
				FCosmVabConfig Demo;
				Demo.CraftName = TEXT("Catalog Demo");
				Demo.StageCount = 2;
				Demo.BoosterCount = 2;
				Demo.TankScale = 1;
				Demo.CoreEngineCount = 1;
				Vessel->ApplyVabConfig(Demo);
				UE_LOG(LogTemp, Display,
					TEXT("CosmDemo: applied catalog craft"));
			}),
			8.0f, false);
	}
	// QA/manual entry: -CosmStockCraft=cosmfoundry.base:cf25_pathfinder opens
	// the VAB with a named stock catalog craft once the vessel and HUD exist.
	FString StartupStockCraft;
	if (World && Start == CosmSessionStart::EMode::FreeFlight
		&& FParse::Value(FCommandLine::Get(), TEXT("CosmStockCraft="), StartupStockCraft)
		&& !StartupStockCraft.IsEmpty())
	{
		FTimerHandle StockCraftHandle;
		World->GetTimerManager().SetTimer(
			StockCraftHandle,
			FTimerDelegate::CreateWeakLambda(this, [this, StartupStockCraft]()
			{
				CosmLoadModCraft(StartupStockCraft);
			}),
			8.0f, false);
	}
	float StageAfterSec = 0.0f;
	if (World && Start == CosmSessionStart::EMode::FreeFlight && FParse::Value(
		FCommandLine::Get(), TEXT("CosmStageAfter="), StageAfterSec)
		&& StageAfterSec > 0.0f)
	{
		FTimerHandle StageHandle;
		World->GetTimerManager().SetTimer(
			StageHandle,
			FTimerDelegate::CreateWeakLambda(this, [this]()
			{
				if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
				{
					Vessel->StageVessel();
					UE_LOG(LogTemp, Display,
						TEXT("CosmDemo: staged catalog craft"));
				}
			}),
			StageAfterSec, false);
	}
	float SaveAfterSec = 0.0f;
	if (World && FParse::Value(
		FCommandLine::Get(), TEXT("CosmSaveAfter="), SaveAfterSec)
		&& SaveAfterSec > 0.0f)
	{
		FTimerHandle SaveHandle;
		World->GetTimerManager().SetTimer(
			SaveHandle,
			FTimerDelegate::CreateWeakLambda(this, [this]()
			{
				CosmQuickSave();
			}),
			SaveAfterSec, false);
	}

	// Initial demo: Equator Base -> hangar/VAB -> new vessel -> return.
	if (World && bDemoBaseMode)
	{
		// Packaged/cooked startup can take longer than the editor; retry until
		// the world, vessel and height map are all ready instead of silently
		// leaving the player in the survey pawn.
		World->GetTimerManager().SetTimer(
			DemoSetupTimer, this,
			&ACosmPlayerController::TrySetupDemoBase,
			1.0f, true, 8.0f);
	}

	if (World && Start == CosmSessionStart::EMode::FreeFlight
		&& FParse::Param(FCommandLine::Get(), TEXT("CosmDropLanding")))
	{
		float DropDelaySec = 20.0f;
		FParse::Value(FCommandLine::Get(), TEXT("CosmDropDelay="), DropDelaySec);
		bPendingDropLanding = true;
		PendingDropLandingTime = World->GetTimeSeconds()
			+ FMath::Max(static_cast<double>(DropDelaySec), 1.0);
	}

	if (PlayerCameraManager)
	{
		PlayerCameraManager->ViewPitchMin = -80.0f;
		PlayerCameraManager->ViewPitchMax = 70.0f;
	}

	if (bVabConfigDirty)
	{
		RebuildVabPreview();
	}
	LoadVisualizationSettings();
	CreateVirtualControlPanel();
	CreateFlightHud();
	CreateArchWindow();
	CreateDevConsoleOverlay();

	// Headless smoke hook: launch with -CosmAutoTransferSmoke. The timer gives
	// the world/vessel one tick to finish setup, then exits after the smoke
	// command has written its PASS/FAIL line to the log.
	if (World && FParse::Param(
		FCommandLine::Get(), TEXT("CosmAutoTransferSmoke")))
	{
		FTimerHandle SmokeHandle;
		World->GetTimerManager().SetTimer(
			SmokeHandle,
			FTimerDelegate::CreateWeakLambda(this, [this]()
			{
				CosmAutoTransferSmoke();
			}),
			2.0f, false);

		FTimerHandle ExitHandle;
		World->GetTimerManager().SetTimer(
			ExitHandle,
			FTimerDelegate::CreateLambda([]()
			{
				FPlatformMisc::RequestExit(false);
			}),
			5.0f, false);
	}

	// Multi-planet visual QA: -CosmPlanetTour cycles the landable bodies,
	// places the vessel in a 120 km orbit, then drops it to 2 km for a PQS
	// reentry/streaming pass. This is a debug probe, not an auto-transfer.
	if (World && Start == CosmSessionStart::EMode::FreeFlight && FParse::Param(
		FCommandLine::Get(), TEXT("CosmPlanetTour")))
	{
		PlanetTourStage = 0;
		World->GetTimerManager().SetTimer(
			PlanetTourTimer,
			FTimerDelegate::CreateWeakLambda(this, [this]()
			{
				RunPlanetTourStep();
			}),
			6.0f, false);
	}

	// Fast single-body QA probe: -CosmStartBody=Vesper -CosmStartAlt=80.
	// The demo owns possession and the base relocation; do not let the QA
	// probe put the vessel back into a 120 km orbit after the base is ready.
	FString StartBody;
	if (World && Start == CosmSessionStart::EMode::FreeFlight && FParse::Value(
		FCommandLine::Get(), TEXT("CosmStartBody="), StartBody)
		&& !StartBody.IsEmpty())
	{
		float StartAltKm = 120.0f;
		FParse::Value(
			FCommandLine::Get(), TEXT("CosmStartAlt="), StartAltKm);
		World->GetTimerManager().SetTimer(
			StartupOrbitTimer,
			FTimerDelegate::CreateWeakLambda(
				this, [this, StartBody, StartAltKm]()
				{
					CosmPossessVessel();
					if (FParse::Param(FCommandLine::Get(), TEXT("CosmDockDemo")) && AllowSandboxTools())
					{
						FString Error;
						const bool bFar = FParse::Param(FCommandLine::Get(), TEXT("CosmDockFar"));
						if (!CosmDockingPractice::Start(*this, bFar, Error)) { CosmShowMessage(Error, FColor::Orange); }
						else if (FParse::Param(FCommandLine::Get(), TEXT("CosmDockManual")))
						{
							CosmShowMessage(TEXT("D01  |  MANUAL CONTROL  |  RCS on  |  0 for controls"), FColor::Cyan);
						}
						else { CosmShowMessage(TEXT("D01  |  AUTO DOCK  |  0 for controls"), FColor::Cyan); }
						SetVirtualControlPanelOpen(true);
						return;
					}
					if (FParse::Param(FCommandLine::Get(), TEXT("CosmMachDemo")))
					{
						if (!StartMachTest()) { CosmShowMessage(TEXT("Mach test unavailable"), FColor::Orange); }
						return;
					}
					if (UWorld* W = GetWorld())
					{
						W->GetTimerManager().SetTimer(
							StartupOrbitTimer,
							FTimerDelegate::CreateWeakLambda(
								this, [this, StartBody, StartAltKm]()
								{
									CosmOrbitBody(StartBody, StartAltKm);
								}),
							1.5f, false);
					}
				}),
			5.0f, false);
	}

	// The space-world camera is the anchored camera, not the legacy pawn
	// control rotation. Initialise it explicitly at spawn: if Effective stays
	// Auto, the anchored camera never runs, so
	// RMB yaw/pitch is written into state that nothing renders.
	if (!IsSurveying())
	{
		CameraRig->InitializeSpaceView(bLookDown);
		ApplyCameraInputMode();
	}

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 7.0f, FColor::Cyan,
			IsSurveying()
				? TEXT("PQS survey  [R] return to vessel")
				: TEXT("SPACE near orbit  [G] land  [R] RCS  [E] surface/EVA  [M] map  [V] vessel  [1] moon  [2] capture  [3] return  [6] transfer"));
	}

	if (InputComponent)
	{
		InputRouter->BindActions(*InputComponent);
	}
	GetGameInstance()->GetSubsystem<UCosmPlayMenuSubsystem>()->AttachPlayer(*this, InputComponent);
}

void ACosmPlayerController::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (UWorld* PerfWorld = GetWorld())
	{
		if (const UCosmVesselSimulationSubsystem* Swarm =
			PerfWorld->GetSubsystem<UCosmVesselSimulationSubsystem>())
		{
			if (Swarm->Num() > 1000)
			{
				++PerfWindowFrames;
				PerfWindowSec += DeltaTime;
				PerfWindowMaxMs = FMath::Max(
					PerfWindowMaxMs, static_cast<double>(DeltaTime) * 1000.0);
				if (PerfWindowSec >= 1.0)
				{
					UE_LOG(LogTemp, Display,
						TEXT("CosmFrame: fps=%.1f max=%.1fms records=%d"),
						PerfWindowFrames / PerfWindowSec,
						PerfWindowMaxMs, Swarm->Num());
					PerfWindowSec = 0.0;
					PerfWindowFrames = 0;
					PerfWindowMaxMs = 0.0;
				}
			}
		}
	}
	TickColonyView();

	// Smoothed FPS: a raw 1/DeltaTime readout flickers too much to read, and
	// a per-frame counter saturates at the frame cap. Exponential smoothing
	// keeps the number stable while still reacting within a few frames.
	const double InstantFps = DeltaTime > UE_SMALL_NUMBER
		? 1.0 / static_cast<double>(DeltaTime) : 0.0;
	if (InstantFps > 0.0)
	{
		SmoothedFps = SmoothedFps > 0.0
			? FMath::Lerp(SmoothedFps, InstantFps, 0.08)
			: InstantFps;

		// Low-frame metric: keep a short history and report the 99th /
		// 99.9th percentile frame time as 1% / 0.1% low FPS.
		const float FrameMs = static_cast<float>(1000.0 / InstantFps);
		FrameTimeMsHistory.Add(FrameMs);
		if (FrameTimeMsHistory.Num() > 240)
		{
			FrameTimeMsHistory.RemoveAt(0);
		}
		if (FrameTimeMsHistory.Num() >= 30)
		{
			TArray<float> Sorted = FrameTimeMsHistory;
			Sorted.Sort();
			const int32 Last = Sorted.Num() - 1;
			const int32 OneIdx = FMath::Clamp(
				FMath::CeilToInt32(Sorted.Num() * 0.99f) - 1, 0, Last);
			const int32 PointOneIdx = FMath::Clamp(
				FMath::CeilToInt32(Sorted.Num() * 0.999f) - 1, 0, Last);
			OnePercentLowFps = 1000.0 / FMath::Max(Sorted[OneIdx], 0.01f);
			PointOnePercentLowFps =
				1000.0 / FMath::Max(Sorted[PointOneIdx], 0.01f);
		}
	}

	// The VAB owns its own camera, cursor and Slate screen. Do not run the
	// flight look / input / HUD state machine underneath it.
	UpdateDemoFlow();
	if (bVabMode)
	{
		return;
	}

	if (bPendingDropLanding && !IsSurveying() && !bMapMode)
	{
		UWorld* World = GetWorld();
		if (World && World->GetTimeSeconds() >= PendingDropLandingTime)
		{
			if (Cast<AVessel>(GetPawn()))
			{
				bPendingDropLanding = false;
				OnDebugDropLanding();
			}
			else
			{
				PendingDropLandingTime = World->GetTimeSeconds() + 1.0;
			}
		}
	}

	if (!bMapMode && !bShowMouseCursor && !bSurfaceLookActive)
	{
		// Cursor stays visible in every flight mode while not looking. During
		// an LMB drag the mouse is captured and hidden so raw deltas arrive.
		bShowMouseCursor = true;
		FInputModeGameAndUI InputMode;
		InputMode.SetHideCursorDuringCapture(false);
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		if (GEngine && GEngine->GameViewport)
		{
			InputMode.SetWidgetToFocus(GEngine->GameViewport->GetGameViewportWidget());
		}
		SetInputMode(InputMode);
	}

	// The architecture debugger is a mouse-driven Slate panel. Possessing a
	// vessel or closing the map can reset the input mode to GameOnly, which
	// makes its tabs dead even though the panel is still visible. Re-assert
	// GameAndUI at a low rate while the panel is open, except during a look
	// drag where the game intentionally owns the cursor.
	if (ArchWindow.IsValid() && ArchWindow->IsShown()
		&& !bVabMode && !bSurfaceLookActive && !bLookMouseCaptured)
	{
		const double NowSec = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
		if (LastArchInputModeSec < 0.0
			|| NowSec - LastArchInputModeSec > 0.5)
		{
			LastArchInputModeSec = NowSec;
			ApplyArchInputMode();
		}
	}
	else if (bArchInputModeActive && !bVabMode)
	{
		// The panel's own F10/Esc/X handler hides it without going through
		// SetArchWindowVisible(false); restore flight input here.
		bArchInputModeActive = false;
		bShowMouseCursor = false;
		LastArchInputModeSec = -1.0;
		SetInputMode(FInputModeGameOnly());
	}

	// With GameAndUI + a persistent cursor, a click on any Slate panel can
	// leave keyboard focus there and swallow W/S throttle. Re-focus the game
	// viewport while flying; map mode and text boxes (console/chat) keep focus.
	if (!bMapMode && !IsSlateTextInputFocused()
		&& GEngine && GEngine->GameViewport)
	{
		const TSharedPtr<SWidget> ViewportWidget =
			GEngine->GameViewport->GetGameViewportWidget();
		if (ViewportWidget.IsValid()
			&& FSlateApplication::Get().GetKeyboardFocusedWidget().Get()
				!= ViewportWidget.Get())
		{
			FSlateApplication::Get().SetKeyboardFocus(
				ViewportWidget, EFocusCause::SetDirectly);
		}
	}

	// Temporary left-drag look (default). Poll Slate so a visible cursor and
	// GameAndUI still work. Do not start look while the control panel or a
	// build placement is using the left mouse button.
	if (!bMapMode)
	{
		const FKey LookKey = bUseLeftMouseLook
			? EKeys::LeftMouseButton : EKeys::RightMouseButton;
		const bool bLookDown = FSlateApplication::Get()
			.GetPressedMouseButtons().Contains(LookKey);
		UCosmBuildManager* Build = GetWorld()
			? GetWorld()->GetSubsystem<UCosmBuildManager>() : nullptr;
		const bool bPlacementActive = Build && Build->IsPlacing();
		const bool bCanLook = !bPlacementActive && !bVirtualControlPanelOpen
			&& !bColonyScreenOpen && !IsArchWindowPointerOver()
			&& !IsTransferPlannerPointerOver() && !IsVisualizationPointerOver()
			&& !IsMonitorPointerOver();
		if (bCanLook && bLookDown && !bSurfaceLookActive)
		{
			OnSurfaceLookPressed();
		}
		else if ((!bLookDown || !bCanLook) && bSurfaceLookActive)
		{
			OnSurfaceLookReleased();
		}
	}

	// Mouse look is active while the look button is held. Use ONLY the raw
	// captured delta: mixing it with Slate cursor deltas caused one-frame
	// reversals, and the first captured frame carried the cursor-warp jump.
	if (!bMapMode && bSurfaceLookActive)
	{
		float DeltaX = 0.0f;
		float DeltaY = 0.0f;
		// Slate cursor deltas are in screen pixels and have a consistent Y
		// sign. Raw mouse deltas are device/OS-scaled and can flip the sign
		// relative to the cursor; mixing them caused the low sensitivity and
		// sudden reversals. Poll the cursor only.
		const FVector2D CursorPos = FSlateApplication::Get().GetCursorPos();
		if (bLookMouseValid)
		{
			DeltaX = static_cast<float>(CursorPos.X - LastLookMousePos.X);
			DeltaY = static_cast<float>(CursorPos.Y - LastLookMousePos.Y);
		}
		LastLookMousePos = CursorPos;
		bLookMouseValid = true;

		if (bLookFirstFrame)
		{
			// Discard the capture/warp delta from the frame the drag started.
			bLookFirstFrame = false;
			DeltaX = 0.0f;
			DeltaY = 0.0f;
		}

		// Guard against a device/OS spike causing a sudden 180-degree turn.
		constexpr float MaxLookStepPx = 90.0f;
		DeltaX = FMath::Clamp(DeltaX, -MaxLookStepPx, MaxLookStepPx);
		DeltaY = FMath::Clamp(DeltaY, -MaxLookStepPx, MaxLookStepPx);

		if (!FMath::IsNearlyZero(DeltaX) || !FMath::IsNearlyZero(DeltaY))
		{
			const FRotator AnchorAngles = CameraRig->GetAnchorAngles();
			UE_LOG(LogTemp, Verbose,
				TEXT("CosmLook: dx=%.1f dy=%.1f yaw=%.1f pitch=%.1f"),
				DeltaX, DeltaY, AnchorAngles.Yaw, AnchorAngles.Pitch);
		}

		const double YawDelta = static_cast<double>(DeltaX) * LookSensitivity;
		const double PitchDelta = static_cast<double>(DeltaY)
			* LookSensitivity * (bInvertLookY ? 1.0 : -1.0);
		// The anchored camera only exists for a possessed space vessel. The
		// survey pawn and all surface pawns use the controller rotation.
		const bool bAnchoredVessel = CameraRig->UsesAnchoredCamera() && !IsSurveying()
			&& Cast<AVessel>(GetPawn()) != nullptr;
		if (bEvaMode)
		{
			// Shared-world EVA: the mouse rotates around the local surface
			// normal, not world Z.
			EvaViewYawDeg += YawDelta;
			EvaViewPitchDeg = FMath::Clamp(
				EvaViewPitchDeg + PitchDelta, -80.0, 70.0);
			UpdateEvaControlRotation();
		}
		else if (bAnchoredVessel)
		{
			CameraRig->AddLookDelta(YawDelta, PitchDelta);
		}
		else
		{
			// Surface/EVA and legacy pawns read GetControlRotation(); set it
			// directly instead of relying on AddYawInput's input-scale path.
			FRotator LookRot = GetControlRotation();
			LookRot.Yaw += YawDelta;
			LookRot.Pitch = FMath::Clamp(
				LookRot.Pitch + PitchDelta, -80.0, 70.0);
			LookRot.Roll = 0.0;
			SetControlRotation(LookRot);
		}
	}

	if (!bMapMode)
	{
		ApplyVirtualInputs();
	}

	if (IsSurveying())
	{
		// Safety net if the look-button release was swallowed by an input-mode
		// switch.
		const FKey LookKey = bUseLeftMouseLook
			? EKeys::LeftMouseButton : EKeys::RightMouseButton;
		if (bSurfaceLookActive
			&& !FSlateApplication::Get().GetPressedMouseButtons().Contains(LookKey))
		{
			OnSurfaceLookReleased();
		}
	}
	else if (!bEvaMode && !SurveyPawnRef.IsValid()
		&& GetPawn() && !GetPawn()->IsA<AVessel>())
	{
		SurveyPawnRef = GetPawn();
	}

	// Single authoritative vessel input path for normal flight and map remote
	// control (the pawn input component is intentionally empty).
	if (!bEvaMode)
	{
		ApplyMapVesselInputs();
	}

	if (bMapMode)
	{
		UpdateMapDrag();
		UpdateManeuverHandleHover();
		UpdateMapPick();
	}
	else if (!IsSurveying() && !bEvaMode)
	{
		UpdateBuildAim();
	}
	GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->SetWarpVessel(
		IsSurveying() || bEvaMode || bVabMode ? nullptr : GetFlightVessel());

	if (bEvaMode)
	{
		UpdateEva();
	}
	else if (!IsSurveying())
	{
		UpdatePqsContact(DeltaTime);
		if (AVessel* Vessel = Cast<AVessel>(GetPawn()); Vessel && !bMapMode)
		{
			CameraRig->UpdateAnchoredCamera(*Vessel);
		}
		if (const AVessel* Vessel = Cast<AVessel>(GetPawn()); Vessel && !bMapMode)
		{
			CameraRig->DrawSurfaceSiteMarker(*Vessel);
		}
		UpdateWarpSafety(DeltaTime);
		UpdateNodeBurn();
		UpdateMissionFlow(DeltaTime);
		UpdateTransferRoute(DeltaTime);
	}
	TickTransferPlanner(DeltaTime);
	UpdatePlanetLODArbiter();
	if (!bMapMode && !bVabMode && GetPawn())
	{
		auto* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
		auto* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
		if (Orbit && Origin)
		{
			const FVector Eye = Origin->ToUniverseM(GetPawn()->GetActorLocation());
			const auto Body = Orbit->FindSOIBody(Eye);
			FCosmBodyInfo Info;
			if (Orbit->GetBodyInfo(Body, Info) && Info.bHasSurface)
			{
				UpdateAtmosphereForAltitude(FVector::Dist(Eye, Info.UniPosM) - Info.SurfaceRadiusM,
					UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Body));
			}
		}
	}

	if (GEngine)
	{
		if (SmoothedFps > 0.0)
		{
			const double FrameMs = 1000.0 / SmoothedFps;
			const FColor FpsColor = OnePercentLowFps > 0.0
				&& OnePercentLowFps < 30.0 ? FColor::Red
				: (OnePercentLowFps > 0.0 && OnePercentLowFps < 60.0
					? FColor::Orange : FColor(150, 220, 170));
			GEngine->AddOnScreenDebugMessage(11, 0.0f,
				FpsColor,
				FString::Printf(
					TEXT("FPS %.0f   %.1f ms   1%%LOW %.0f   0.1%%LOW %.0f"),
					SmoothedFps, FrameMs,
					OnePercentLowFps, PointOnePercentLowFps));
		}
		GEngine->AddOnScreenDebugMessage(
			10, 0.0f, FColor(170, 205, 235), GetLookButtonSummary());
		if (bEvaMode)
		{
			if (const auto* Suit = Cast<ACosmEvaCharacter>(EvaPawn.Get()))
			{
				GEngine->AddOnScreenDebugMessage(12, 0.0f, FColor(160, 235, 190), Suit->GetStatus());
			}
		}
		else if (!IsSurveying())
		{
			GEngine->AddOnScreenDebugMessage(
				12, 0.0f, FColor(140, 205, 255), GetSoiTargetSummary());

			if (UWorld* World = GetWorld())
			{
				UCosmOrbitSubsystem* Orbit =
					World->GetSubsystem<UCosmOrbitSubsystem>();
				AVessel* Vessel = Cast<AVessel>(GetPawn());
				if (Orbit && Vessel)
				{
					FOrbitalElements Elements;
					FCosmBodyHandle Parent;
					Vessel->GetOrbitElements(Elements, Parent);
					ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Parent);
					if (Planet && Planet->Terrain)
					{
						GEngine->AddOnScreenDebugMessage(
							14, 0.0f, FColor(175, 215, 175),
							FString::Printf(
								TEXT("TERRAIN chunks=%d vis=%d noSec=%d bBad=%d holes=%d fail=%d verts=%d tris=%d upd=%d fixed=%d L=%d"),
								Planet->Terrain->GetBuiltChunkCount(),
								Planet->Terrain->GetVisibleChunkCount(),
								Planet->Terrain->GetVisibleWithoutSectionCount(),
								Planet->Terrain->GetBoundsMismatchCount(),
								Planet->Terrain->GetHoleLeafCount(),
								Planet->Terrain->GetFailedChunkCount(),
								Planet->Terrain->GetTotalVertexCount(),
								Planet->Terrain->GetTotalTriangleCount(),
								Planet->Terrain->GetMeshUpdatesThisFrame(),
								Planet->Terrain->IsFixedLOD() ? 1 : 0,
								Planet->Terrain->GetFixedLODLevel()));
					}
				}
			}
		}
		else
		{
			GEngine->AddOnScreenDebugMessage(
				12, 0.0f, FColor(140, 220, 180),
				TEXT("SURFACE WORLD   [F] return to orbit"));
		}
	}
	RefreshFlightHudVisibility();
}

void ACosmPlayerController::UpdatePqsContact(float DeltaSeconds)
{
	(void)DeltaSeconds;
	if (bEvaMode)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	auto ResetSurfaceContact = [this]()
	{
		bSeamlessLanded = false;
		ContactFeedbackShip.Reset();
	};

	if (IsSurveying() || bMapMode)
	{
		return;
	}

	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		ResetSurfaceContact();
		return;
	}

	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Orbit || !Origin)
	{
		return;
	}

	const FVector UniPosM = Vessel->GetUniversePosMeters();
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(UniPosM);
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface)
	{
		ResetSurfaceContact();
		return;
	}
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Soi);
	if (!Planet)
	{
		ResetSurfaceContact();
		return;
	}


	// Use the vessel's authoritative body-relative state. `UniPosM - current
	// body center` mixes a previous-tick absolute position with a body center
	// that has moved on rails since; at orbital speeds that is a lateral error
	// of hundreds of metres per frame and shows up as the landing site sliding
	// downhill with zero indicated speed.
	FVector RelPosM = UniPosM - Info.UniPosM;
	FVector RelVelMps = Vessel->GetUniverseVelMps();
	Vessel->GetBodyRelativeState(Soi, RelPosM, RelVelMps);
	const double DistanceM = RelPosM.Size();
	if (DistanceM < 1.0)
	{
		return;
	}
	const double AltitudeM = DistanceM - Info.SurfaceRadiusM;
	const FVector RadialDir = RelPosM / DistanceM;
	// Fallback clearance: sea-level altitude. The PQS samples below
	// replace it with the true height above ground.
	Vessel->SetCameraGroundClearanceM(AltitudeM);
	Origin->SetSurfaceClearanceM(AltitudeM);

	if (!IsSurveying() && !bMapMode && CameraRig->RefreshCameraMode(*Vessel, Info, AltitudeM))
	{
		ApplyCameraInputMode();
	}


	// Gameplay height always comes from PQS, independent of render LOD.
	{
		const UPlanetDefinition* PqsDef = Planet->GetPlanetDefinition();
		FCosmSurfaceSample Surface;
		const double QueryEpoch = Vessel->GetStateUniverseTimeSec() >= 0.0
			? Vessel->GetStateUniverseTimeSec() : Info.UniverseTimeSec;
		if (!CosmFlightSurface::SampleContact(*Planet, Soi, QueryEpoch, RelPosM, Surface))
		{
			return;
		}
		const double TerrainHeightM = Surface.GetSurfaceHeightM();
		const double GroundRadiusM = Info.SurfaceRadiusM + TerrainHeightM;
		const double AltitudeAboveGroundM = DistanceM - GroundRadiusM;

		Vessel->SetCameraGroundClearanceM(
			FMath::Max(AltitudeAboveGroundM, 0.0));
		Origin->SetSurfaceClearanceM(
			FMath::Max(AltitudeAboveGroundM, 0.0));

		if (CosmHoldAltitudeKm > 0.0f)
		{
			const double HoldAltM = static_cast<double>(CosmHoldAltitudeKm) * 1000.0;
			Vessel->SetBodyRelativeState(
				Soi, RadialDir * (GroundRadiusM + HoldAltM), FVector::ZeroVector);
			Vessel->SetLandedSleep(true);
			Vessel->SetCameraGroundClearanceM(HoldAltM);
			Vessel->ClearCameraWorldClamp();
			Origin->SetSurfaceClearanceM(HoldAltM);
			bSeamlessLanded = false;
			return;
		}

		if (bLandingProbeEnabled && AltitudeAboveGroundM < 300.0)
		{
			const double Now = World->GetTimeSeconds();
			if (LandingProbeEndTime <= 0.0)
			{
				LandingProbeEndTime = Now + 8.0;
				LandingProbePrevRelPosM = RelPosM;
				LandingProbePrevCamWorldCm = Vessel->Camera
					? Vessel->Camera->GetComponentLocation()
					: Vessel->GetActorLocation();
			}
			if (Now <= LandingProbeEndTime)
			{
				const FVector CamWorldCm = Vessel->Camera
					? Vessel->Camera->GetComponentLocation()
					: Vessel->GetActorLocation();
				const double StepCm = (RelPosM - LandingProbePrevRelPosM).Size() * 100.0;
				const double CamStepCm =
					(CamWorldCm - LandingProbePrevCamWorldCm).Size();
				LandingProbeMaxStepCm = FMath::Max(LandingProbeMaxStepCm, StepCm);
				LandingProbeMaxCamStepCm = FMath::Max(
					LandingProbeMaxCamStepCm, CamStepCm);
				if (Now - LandingProbeLogTime >= 0.25)
				{
					LandingProbeLogTime = Now;
					const FVector PlanetWorldCm = Planet->GetActorLocation();
					const FVector PlanetMapErrM = Origin->ToUniverseM(PlanetWorldCm)
						- Planet->GetUniversePosMeters();
					const double CamToPlanetCm = FVector::Dist(
						CamWorldCm, PlanetWorldCm);
					FHitResult GroundHit;
					FCollisionQueryParams GroundParams(
						SCENE_QUERY_STAT(CosmLandingGround), false, Vessel);
					const bool bGroundHit = World->LineTraceSingleByChannel(
						GroundHit,
						CamWorldCm + RadialDir * 50000.0,
						CamWorldCm - RadialDir * 50000.0,
						ECC_WorldStatic, GroundParams);
					double TraceAltM = -1.0;
					double TraceDeltaM = 0.0;
					if (bGroundHit)
					{
						TraceAltM = (Origin->ToUniverseM(GroundHit.ImpactPoint)
							- Info.UniPosM).Size() - Info.SurfaceRadiusM;
						TraceDeltaM = TraceAltM
							- (GroundRadiusM - Info.SurfaceRadiusM);
					}
					UE_LOG(LogTemp, Display,
						TEXT("CosmLanding: t=%.2f agl=%.3f dist=%.3f stepCm=%.4f maxStepCm=%.4f camStepCm=%.4f maxCamStepCm=%.4f rel=(%.3f,%.3f,%.3f) vel=(%.3f,%.3f,%.3f) vesselWorld=(%.1f,%.1f,%.1f) camWorld=(%.1f,%.1f,%.1f) planetWorld=(%.1f,%.1f,%.1f) planetMapErrM=%.4f camPlanetCm=%.1f traceHit=%d traceAlt=%.3f traceDelta=%.3f worldOrigin=(%d,%d,%d) uniOriginM=(%.2f,%.2f,%.2f) rebases=%d dragM=%.3f"),
						Now, AltitudeAboveGroundM, DistanceM, StepCm,
						LandingProbeMaxStepCm, CamStepCm,
						LandingProbeMaxCamStepCm,
						RelPosM.X, RelPosM.Y, RelPosM.Z,
						RelVelMps.X, RelVelMps.Y, RelVelMps.Z,
						Vessel->GetActorLocation().X,
						Vessel->GetActorLocation().Y,
						Vessel->GetActorLocation().Z,
						CamWorldCm.X, CamWorldCm.Y, CamWorldCm.Z,
						PlanetWorldCm.X, PlanetWorldCm.Y, PlanetWorldCm.Z,
						PlanetMapErrM.Size(), CamToPlanetCm,
						bGroundHit ? 1 : 0, TraceAltM, TraceDeltaM,
						World->OriginLocation.X, World->OriginLocation.Y,
						World->OriginLocation.Z,
						Origin->GetUniverseOriginM().X,
						Origin->GetUniverseOriginM().Y,
						Origin->GetUniverseOriginM().Z,
						Origin->GetRebaseCount(), Origin->GetLastFrameDragM());
				}
				LandingProbePrevRelPosM = RelPosM;
				LandingProbePrevCamWorldCm = CamWorldCm;
			}
		}

		// Camera ground clamp: sample the PQS height at the camera's own
		// sub-point and keep the rendered camera above it. Free-look at ground
		// level otherwise lets the orbit camera pass through a hillside.
		Vessel->ClearCameraWorldClamp();
		if (AltitudeM < 30000.0 && Vessel->Camera)
		{
			const FVector CamWorld = Vessel->Camera->GetComponentLocation();
			const FVector CamUni = Origin->ToUniverseM(CamWorld);
			const FVector CamRel = CamUni - Info.UniPosM;
			const double CamDist = CamRel.Size();
			if (CamDist > 1.0)
			{
				const FVector CamDir = CamRel / CamDist;
				double CamHeight = Planet->GetHeightAtDirMeters(Planet->GetActorQuat().UnrotateVector(CamDir));
				const FVector CamRef = FMath::Abs(CamDir.Z) > 0.9
					? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
				const FVector CamT1 = FVector::CrossProduct(CamDir, CamRef).GetSafeNormal();
				const FVector CamT2 = FVector::CrossProduct(CamDir, CamT1).GetSafeNormal();
				constexpr double CamRingStepRad = 0.00006;
				for (int32 I = 0; I < 8; ++I)
				{
					const double Angle = (2.0 * UE_DOUBLE_PI * I) / 8.0;
					const FVector Dir = (CamDir
						+ CamT1 * (FMath::Cos(Angle) * CamRingStepRad)
						+ CamT2 * (FMath::Sin(Angle) * CamRingStepRad)).GetSafeNormal();
					CamHeight = FMath::Max(
						CamHeight, Planet->GetHeightAtDirMeters(Planet->GetActorQuat().UnrotateVector(Dir)));
				}
				if (PqsDef && PqsDef->bHasOcean)
				{
					CamHeight = FMath::Max(CamHeight, PqsDef->SeaLevelMeters);
				}
				Vessel->SetCameraWorldClamp(
					Origin->ToWorldCm(Info.UniPosM),
					(Info.SurfaceRadiusM + CamHeight + 2.0) * 100.0);
			}
		}

		// Physics contact: a critically damped spring/damper (implemented in
		// AVessel's double-precision integrator) supports the ship instead of a
		// hard per-frame position pin. That is stable against jitter, lets the
		// vessel settle on slopes, and allows takeoff as soon as thrust exceeds
		// weight.
		const double RootClearanceM = Vessel->GetGroundContactClearanceM();
		Vessel->SetGroundContact(Soi, GroundRadiusM, RootClearanceM);

		if (bSeamlessLanded && Vessel->GetThrottle() > 0.05)
		{
			// Rockets lift off upright on their pad plane; horizontal aircraft
			// keep their runway attitude and roll on their wheels instead.
			if (!Vessel->IsAircraftCraft())
			{
				Vessel->AlignToLaunchPad(RadialDir, Vessel->GetActorForwardVector());
			}
			bSeamlessLanded = false;
			Vessel->SetLandedSleep(false);
			if (Planet->Terrain)
			{
				Planet->Terrain->SetStreamingFrozen(false);
			}
		}
		if (!bSeamlessLanded && Planet->Terrain)
		{
			Planet->Terrain->SetStreamingFrozen(false);
		}

		if (bSeamlessLanded)
		{
			// Contact is owned by AVessel's body-relative spring/damper with
			// fixed substeps. Do not teleport or pin the stack here: a
			// per-frame position constraint fights the solver and hides body
			// motion. The contact radius is refreshed every frame above, so
			// the physical rest state follows the current PQS height field.
			Vessel->SetCameraGroundClearanceM(0.0);
		}

		const double RadialSpeed = FVector::DotProduct(RelVelMps, RadialDir);
		const bool bUnderThrust = Vessel->GetThrottle() > 0.05;

		// Fast-descent guard: never let a frame step tunnel through the PQS
		// height field before the spring/damper sees it. Only fires when the
		// hull is already clearly below the contact plane and still moving
		// inward; at rest the spring is allowed to settle (a per-frame snap
		// here would be a world-space pin and would hide contact motion).
		if (!bSeamlessLanded && !Vessel->GetLastTerrainContactMps()
			&& !Vessel->IsChaosSurfaceActive()
			&& AltitudeAboveGroundM < RootClearanceM - 1.0
			&& !bUnderThrust && RadialSpeed < -1.0)
		{
			Vessel->SetBodyRelativeState(
				Soi, RadialDir * (GroundRadiusM + RootClearanceM),
				RelVelMps);
		}

		UpdateSurfaceContact(*Vessel, *Planet, RadialDir);
		if (AltitudeAboveGroundM > RootClearanceM + 35.0)
		{
			bSeamlessLanded = false;
			Vessel->SetLandedSleep(false);
		}

		const double Now = World->GetTimeSeconds();
		if (Now - SeamlessMapLogTime > 5.0)
		{
			SeamlessMapLogTime = Now;
			UE_LOG(LogTemp, Display,
				TEXT("CosmPqs: alt=%.2f km agl=%.1f m ground=%.0f speed=%.0f thr=%.2f landed=%d frozen=%d chunks=%d/%d"),
				AltitudeM / 1000.0, AltitudeAboveGroundM, TerrainHeightM,
				RelVelMps.Size(), Vessel->GetThrottle(),
				bSeamlessLanded ? 1 : 0,
				Planet->Terrain && Planet->Terrain->IsStreamingFrozen() ? 1 : 0,
				Planet->Terrain ? Planet->Terrain->GetBuiltChunkCount() : -1,
				Planet->Terrain ? Planet->Terrain->GetVisibleChunkCount() : -1);
		}
	}
}

void ACosmPlayerController::ApplyCameraInputMode()
{
	InputRouter->ApplyCameraInputMode(*CameraRig);
}

void ACosmPlayerController::UpdateAtmosphereForAltitude(
	double AltitudeM, ACosmPlanetActor* Planet)
{
	UWorld* World = GetWorld();
	if (!World || !Planet)
	{
		return;
	}
	const UPlanetDefinition* Def = Planet->GetPlanetDefinition();
	if (!Def) { return; }

	// Atmosphere LUT rebuilds and real-time sky capture restarts are not free:
	// sample at ~1 Hz or every 800 m, and only submit a new look when the
	// planet/air flag changed or the blended regime moved by a visible step.
	// In orbit H is clamped to 1; altitude changes must not keep dirtying the
	// atmosphere component and produce the 3-frame ambient flicker.
	const double Now = World->GetTimeSeconds();
	if (LastAtmospherePlanet.Get() == Planet && Now - LastAtmosphereUpdateTime < 1.0
		&& FMath::Abs(AltitudeM - LastAtmosphereAltitudeM) < 800.0)
	{
		return;
	}
	const bool bPlanetChanged = LastAtmospherePlanet.Get() != Planet;
	LastAtmospherePlanet = Planet;
	LastAtmosphereUpdateTime = Now;
	LastAtmosphereAltitudeM = AltitudeM;

	FCosmAtmosphereLookInput Input;
	Input.bHasAtmosphere = Def->Atmosphere.bHasAtmosphere;
	Input.AltitudeM = AltitudeM;
	Input.AtmosphereTopM = FMath::Max(Def->Atmosphere.TopAltitudeMeters, 1000.0);
	Input.AtmosphereTint = Def->Atmosphere.TintColor;
	Input.bHasOcean = Def->bHasOcean;
	Input.OceanColor = Def->OceanColor;
	Input.RockColor = Def->RockColor;
	if (Def->Biomes.Num() > 0)
	{
		Input.bHasBiomeTint = true;
		Input.BiomeTint = Def->Biomes.Last()->TerrainTint;
	}
	// Night-side exposure uses the local planet->star geometry at the observer.
	if (Input.bHasAtmosphere && AltitudeM < Input.AtmosphereTopM * 2.0)
	{
		UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
		UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
		if (Origin && Orbit)
		{
			if (APawn* ControlledPawn = GetPawn())
			{
				const FVector CamUniM = Origin->ToUniverseM(ControlledPawn->GetActorLocation());
				const FVector PlanetUniM = Planet->GetUniversePosMeters();
				FVector StarUniM;
				if (Orbit->GetBodyPosition(Orbit->GetRootBodyHandle(), StarUniM))
				{
					const FVector Up = (CamUniM - PlanetUniM).GetSafeNormal();
					const FVector ToStar = (StarUniM - PlanetUniM).GetSafeNormal();
					Input.SunElevationSin = FVector::DotProduct(Up, ToStar);
				}
			}
		}
	}
	const FCosmAtmosphereLook Look = CosmLighting::BuildAtmosphereLook(Input);
	const bool bAirChanged = bLastAtmosphereAir != Look.bHasAtmosphere;
	const bool bRegimeChanged = LastAtmosphereH < 0.0
		|| FMath::Abs(Look.H - LastAtmosphereH) >= 0.02;
	// The night-side exposure bias depends on the local sun elevation, not on
	// altitude. Without this, a high time warp (or a normal rotating surface)
	// kept the daytime exposure through sunset once the altitude stopped changing.
	const bool bExposureChanged = !FMath::IsNearlyEqual(
		Look.ExposureBias, LastAtmosphereExposureBias, 0.05f);
	if (!bPlanetChanged && !bAirChanged && !bRegimeChanged && !bExposureChanged)
	{
		return;
	}
	LastAtmosphereH = Look.H;
	LastAtmosphereExposureBias = Look.ExposureBias;
	bLastAtmosphereAir = Look.bHasAtmosphere;
	if (UCosmosLightingSubsystem* Lighting = World->GetSubsystem<UCosmosLightingSubsystem>())
	{
		Lighting->SetAtmosphereLook(Look);
	}
	UE_LOG(LogTemp, Verbose,
		TEXT("CosmAtmo: alt=%.1f km H=%.2f hasAir=%d R=%.2f M=%.2f bias=%.2f sky=%.2f"),
		AltitudeM / 1000.0, Look.H, Look.bHasAtmosphere ? 1 : 0,
		Look.RayleighScatteringScale, Look.MieScatteringScale,
		Look.ExposureBias, Look.SkyLightBaseIntensity);
}
void ACosmPlayerController::AimAnchoredCameraAt(const FVector& TargetWorld)
{
	if (const AVessel* Vessel = Cast<AVessel>(GetPawn()))
	{
		CameraRig->AimAnchoredCameraAt(*Vessel, TargetWorld);
	}
}

void ACosmPlayerController::BeginPqsEntry()
{
	if (IsCareerFlight() || bMapMode || bEvaMode || bVabMode) { return; }
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Vessel || !Orbit)
	{
		CosmShowMessage(TEXT("PQS entry needs a controlled vessel"), FColor::Orange);
		return;
	}

	const double EpochSec = Vessel->GetStateUniverseTimeSec();
	const FCosmBodyHandle Soi = Orbit->FindSOIBodyAtTime(Vessel->GetUniversePosMeters(), EpochSec);
	FCosmBodyInfo Info;
	FVector RelPosM, BodyRelVelocity;
	if (!Orbit->GetBodyInfoAtTime(Soi, EpochSec, Info) || !Info.bHasSurface
		|| !Vessel->GetBodyRelativeState(Soi, RelPosM, BodyRelVelocity))
	{
		CosmShowMessage(TEXT("No surface body in this SOI"), FColor::Orange);
		return;
	}
	const double DistanceM = RelPosM.Size();
	const double AltitudeM = DistanceM - Info.SurfaceRadiusM;
	if (DistanceM < 1.0 || AltitudeM <= 0.0 || AltitudeM > 100000.0)
	{
		CosmShowMessage(
			FString::Printf(TEXT("PQS entry requires 0-100 km altitude (current %.1f km)"),
				AltitudeM / 1000.0),
			FColor::Orange);
		return;
	}

	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Soi);
	const FVector Dir = RelPosM / DistanceM;
	FCosmLandingSite Site;
	if (!Planet || !MakeLandingSiteForDirection(Planet, Dir, Site))
	{
		CosmShowMessage(TEXT("Could not build the entry landing site"), FColor::Orange);
		return;
	}

	UGameInstance* GameInstance = World->GetGameInstance();
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	if (!Session)
	{
		return;
	}

	Session->Landing = Site;
	if (Vessel->IsOnRails()) { Vessel->ToggleManual(); }
	UpdatePqsContact(0.0f);
	CosmShowMessage(TEXT("PQS entry: manual flight. G for assisted landing."), FColor::Green);
}

bool ACosmPlayerController::IsSlateTextInputFocused() const
{
	return UCosmInputRouterComponent::IsSlateTextInputFocused();
}

void ACosmPlayerController::OnTurnInput(float Value)
{
	if (!bSurfaceLookActive)
	{
		return;
	}

	// All look is applied in Tick from the captured raw delta. Letting the
	// axis path also write CameraYaw/Pitch made the two sources fight and
	// produced sudden reversals.
	(void)Value;
}

void ACosmPlayerController::OnLookUpInput(float Value)
{
	if (!bSurfaceLookActive)
	{
		return;
	}

	(void)Value;
}

void ACosmPlayerController::OnSurfaceLookPressed()
{
	if (bVabMode || bMapMode || bSurfaceLookActive || bVirtualControlPanelOpen
		|| IsArchWindowPointerOver() || IsTransferPlannerPointerOver() || IsVisualizationPointerOver()
		|| IsMonitorPointerOver())
	{
		return;
	}
	// A modal window or an open Slate menu owns the mouse: starting a drag here
	// would hide the cursor under the click.
	if (FSlateApplication::Get().GetActiveModalWindow().IsValid())
	{
		return;
	}
	UCosmBuildManager* Build = GetWorld()
		? GetWorld()->GetSubsystem<UCosmBuildManager>() : nullptr;
	if (Build && Build->IsPlacing())
	{
		return;
	}
	if (IsSlateTextInputFocused())
	{
		return;
	}
	// Do not steal LMB from a visible HUD button. Otherwise clicking LAUNCH or
	// CONTROLS would capture the mouse and hide the cursor before the click.
	if ((VirtualLaunchWidget.IsValid() && VirtualLaunchWidget->IsHovered())
		|| (VirtualControlPanelToggle.IsValid()
			&& VirtualControlPanelToggle->IsHovered())
		|| (VirtualControlPanel.IsValid() && VirtualControlPanel->IsHovered())
		|| (SasPanelBox.IsValid() && SasPanelBox->IsHovered())
		|| (RcsPanelBox.IsValid() && RcsPanelBox->IsHovered())
		|| (AircraftPanelBox.IsValid() && AircraftPanelBox->IsHovered())
		|| (NodePanelBox.IsValid() && NodePanelBox->IsHovered()))
	{
		return;
	}
	const FKey LookKey = bUseLeftMouseLook
		? EKeys::LeftMouseButton : EKeys::RightMouseButton;
	if (!FSlateApplication::Get().GetPressedMouseButtons().Contains(LookKey))
	{
		return;
	}
	bSurfaceLookActive = true;
	bLookMouseValid = false;
	bLookMouseCaptured = false;
	bLookFirstFrame = true;
	// Keep the cursor visible and GameAndUI active. The Slate cursor delta is
	// the stable screen-pixel source; GameOnly/raw input was OS-scaled and
	// could reverse direction between frames.
	UE_LOG(LogTemp, Display, TEXT("CosmLook: %s pressed"),
		bUseLeftMouseLook ? TEXT("LMB") : TEXT("RMB"));
	if (GEngine && GEngine->GameViewport)
	{
		FInputModeGameAndUI InputMode;
		InputMode.SetHideCursorDuringCapture(false);
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		InputMode.SetWidgetToFocus(GEngine->GameViewport->GetGameViewportWidget());
		SetInputMode(InputMode);
	}
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 1.5f, FColor(180, 220, 255),
			FString::Printf(TEXT("LOOK: hold %s and move the mouse (cursor hides while looking)"),
				bUseLeftMouseLook ? TEXT("LMB") : TEXT("RMB")));
	}
}

void ACosmPlayerController::OnSurfaceLookReleased()
{
	if (!bSurfaceLookActive)
	{
		return;
	}
	// Both mouse buttons are wired to SurfaceLook; ignore a release of the
	// non-active button while the selected look button is still held.
	const FKey LookKey = bUseLeftMouseLook
		? EKeys::LeftMouseButton : EKeys::RightMouseButton;
	if (FSlateApplication::Get().GetPressedMouseButtons().Contains(LookKey))
	{
		return;
	}
	bSurfaceLookActive = false;
	bLookMouseValid = false;
	bLookMouseCaptured = false;
	bLookFirstFrame = false;
	bShowMouseCursor = true;
	// Restore the clickable cursor/UI mode after the drag.
	if (GEngine && GEngine->GameViewport)
	{
		FInputModeGameAndUI InputMode;
		InputMode.SetHideCursorDuringCapture(false);
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		InputMode.SetWidgetToFocus(GEngine->GameViewport->GetGameViewportWidget());
		SetInputMode(InputMode);
	}
	const FRotator AnchorAngles = CameraRig->GetAnchorAngles();
	UE_LOG(LogTemp, Display, TEXT("CosmLook: %s released yaw=%.1f pitch=%.1f eva=%d mode=%d"),
		bUseLeftMouseLook ? TEXT("LMB") : TEXT("RMB"),
		AnchorAngles.Yaw, AnchorAngles.Pitch, CameraRig->UsesAnchoredCamera() ? 1 : 0,
		static_cast<int32>(CameraRig->GetEffectiveMode()));
}

void ACosmPlayerController::OnBoardRocket()
{
	if (bMapMode || bEvaMode || bVabMode) { return; }
	if (AVessel* Ship = SurveyShip.Get())
	{
		APawn* Aircraft = GetPawn();
		Possess(Ship);
		GetWorld()->GetSubsystem<UCosmOriginSubsystem>()->SetFocusActor(Ship);
		if (IsValid(Aircraft) && Aircraft->IsA<ACosmSurfaceFlyer>())
		{
			ACosmLocalMapActor* Frame = Cast<ACosmLocalMapActor>(Aircraft->GetAttachParentActor());
			Aircraft->Destroy();
			if (Frame) { Frame->Destroy(); }
		}
		SurveyShip.Reset();
		CameraRig->InitializeSpaceView(false);
	}
	else if (IsSurveying())
	{
		// The original ship may have been destroyed while surveying.
		for (TActorIterator<AVessel> It(GetWorld()); It; ++It)
		{
			SurveyShip = It->GetDockControlVessel();
			if (SurveyShip.IsValid()) { OnBoardRocket(); return; }
		}
	}
	else if (!Cast<AVessel>(GetPawn())) { OnPossessNearestVessel(); }
}

void ACosmPlayerController::OnToggleRcs()
{
	// R is shared with BoardRocket (survey), MapRefit (map) and the colony
	// overview; only a normally controlled vessel toggles its RCS breaker.
	if (bVabMode || bMapMode || bEvaMode || IsSurveying() || bColonyScreenOpen || IsSlateTextInputFocused())
	{
		return;
	}
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel || !CosmCommandAuthority::CanCommand(*Vessel)) { return; }
	if (!Vessel->HasRcs())
	{
		CosmShowMessage(TEXT("No RCS jets on this vessel"), FColor::Orange);
		return;
	}
	Vessel->ToggleRcs();
	VirtualRcsTranslation = FVector::ZeroVector;
	const bool bEnabled = Vessel->IsRcsEnabled();
	CosmShowMessage(
		bEnabled
			? TEXT("RCS ON  -  H/N K/I J/L translate  |  A/D roll  |  Arrows steer")
			: TEXT("RCS OFF"),
		bEnabled ? FColor::Green : FColor::Orange);
	UE_LOG(LogTemp, Display, TEXT("CosmRcs: %s enabled=%d"), *Vessel->GetName(), bEnabled ? 1 : 0);
}

AVessel* ACosmPlayerController::GetAircraftSystemVessel() const
{
	if (bVabMode || bMapMode || bEvaMode || IsSurveying() || bColonyScreenOpen || IsSlateTextInputFocused())
	{
		return nullptr;
	}
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	return Vessel && Vessel->HasFlightControlSurfaces() ? Vessel : nullptr;
}

void ACosmPlayerController::OnAircraftLandingGear()
{
	if (AVessel* Ship = GetAircraftSystemVessel()) { Ship->ToggleAircraftLandingGear(); }
}

void ACosmPlayerController::OnAircraftFlaps()
{
	if (AVessel* Ship = GetAircraftSystemVessel()) { Ship->CycleAircraftFlaps(); }
}

void ACosmPlayerController::OnAircraftSpeedBrake()
{
	if (AVessel* Ship = GetAircraftSystemVessel()) { Ship->ToggleAircraftSpeedBrake(); }
}

void ACosmPlayerController::OnAircraftHook()
{
	if (AVessel* Ship = GetAircraftSystemVessel()) { Ship->ToggleAircraftArrestingHook(); }
}

void ACosmPlayerController::OnAircraftCanopy()
{
	if (AVessel* Ship = GetAircraftSystemVessel()) { Ship->ToggleAircraftCanopy(); }
}

void ACosmPlayerController::OnAircraftLadder()
{
	if (AVessel* Ship = GetAircraftSystemVessel()) { Ship->ToggleAircraftBoardingLadder(); }
}

void ACosmPlayerController::OnAircraftWingFold()
{
	if (AVessel* Ship = GetAircraftSystemVessel()) { Ship->ToggleAircraftWingFold(); }
}

void ACosmPlayerController::CosmRocket()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmRocket"), TEXT("Debug"));
	OnBoardRocket();
}

void ACosmPlayerController::CosmLaunch()
{
	if (IsSurveying()) { OnBoardRocket(); return; }
	if (!CanIssueFlightCommand()) { return; }
	if (AVessel* Ship = Cast<AVessel>(GetPawn()))
	{
		if (Ship->IsOnRails()) { Ship->ToggleManual(); }
		Ship->SetLandedSleep(false);
		Ship->SetPilotThrottle(1.0);
	}
}

void ACosmPlayerController::CosmRocketAlt(float AltitudeKm)
{
	if (!AllowSandboxTools() || !FMath::IsFinite(AltitudeKm)) { return; }
	AVessel* Ship = Cast<AVessel>(GetPawn());
	if (!Ship) { return; }
	const FCosmBodyHandle Body = Ship->GetVelocityReferenceBody();
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Body);
	FVector P, V;
	FCosmSurfaceSample Sample;
	if (!Planet || !Ship->GetBodyRelativeState(Body, P, V)
		|| !CosmFlightSurface::SampleContact(*Planet, Body, Ship->GetStateUniverseTimeSec(), P, Sample)) { return; }
	if (Ship->IsOnRails()) { Ship->ToggleManual(); }
	Ship->ClearGroundContact();
	Ship->SetLandedSleep(false);
	const double Radius = Sample.DatumRadiusM + Sample.GetSurfaceHeightM() + Ship->GetGroundContactClearanceM();
	Ship->SetBodyRelativeState(Body, P.GetSafeNormal() * (Radius + FMath::Clamp(AltitudeKm, 0.f, 100.f) * 1000.), V);
}

bool ACosmPlayerController::StartMachTest()
{
	if (!AllowSandboxTools()) { return false; }
	AVessel* Ship = Cast<AVessel>(GetPawn());
	if (!Ship) { return false; }
	const FCosmBodyHandle Body = Ship->GetVelocityReferenceBody();
	FCosmBodyInfo Info;
	if (!GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Body, Info) || !Info.bHasSurface) { return false; }
	auto* Craft = NewObject<UVesselDefinition>(Ship);
	auto* Aircraft = CosmPartCatalog::CreatePart(Craft, TEXT("f35a"));
	if (!Aircraft) { return false; }
	auto& Mount = Craft->Parts.AddDefaulted_GetRef();
	Mount.Part = Aircraft;
	Mount.Stage = 0;
	Mount.RelTransform = FTransform(FQuat::Identity, FVector::ZeroVector, Aircraft->GetVisualScaleM());
	Ship->ApplyCraftDefinition(Craft);
	// Offset from the subsolar point to avoid the launch epoch eclipse.
	const FVector Sun = -Info.UniPosM.GetSafeNormal();
	FVector Side, Along;
	Sun.FindBestAxisVectors(Side, Along);
	const FVector Up = (Sun + Side * .56).GetSafeNormal();
	Ship->SetBodyRelativeState(Body, Up * (Info.SurfaceRadiusM + 5000.), FVector::ZeroVector);
	Ship->AlignToLaunchPad(Along, Up);
	CosmMachPass(1.02f, 3.f);
	Ship->SetPilotThrottle(.7);
	return !Ship->IsOnRails();
}

void ACosmPlayerController::CosmMachPass(float Mach, float HeightKm)
{
	if (!AllowSandboxTools() || !FMath::IsFinite(Mach) || !FMath::IsFinite(HeightKm)) { return; }
	AVessel* Ship = Cast<AVessel>(GetPawn());
	if (!Ship || Ship->IsOnRails() || Mach < 0.2f || Mach > 4.f || HeightKm < 0.5f || HeightKm > 20.f)
	{
		CosmShowMessage(TEXT("Manual flight required. CosmMachPass 0.2..4 0.5..20 (Mach, km AGL)"), FColor::Orange);
		return;
	}
	const FCosmBodyHandle Body = Ship->GetVelocityReferenceBody();
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Body);
	FCosmBodyInfo Info;
	FCosmSurfaceSample Sample;
	FVector P, V;
	if (!Planet || !GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Body, Info)
		|| !Ship->GetBodyRelativeState(Body, P, V)
		|| !CosmFlightSurface::SampleContact(*Planet, Body, Ship->GetStateUniverseTimeSec(), P, Sample)) { return; }
	const FVector Up = P.GetSafeNormal();
	const FVector Target = Up * (Sample.DatumRadiusM + Sample.GetSurfaceHeightM() + HeightKm * 1000.);
	const auto Air = Info.SampleAir(Target.Size() - Info.SurfaceRadiusM);
	if (Air.DensityKgM3 <= 0. || Air.SoundSpeedMps <= 0.)
	{
		CosmShowMessage(TEXT("No atmosphere at the test altitude"), FColor::Orange);
		return;
	}
	FVector Heading = FVector::VectorPlaneProject(Ship->GetActorUpVector(), Up).GetSafeNormal();
	if (Heading.IsNearlyZero()) { Heading = FVector::VectorPlaneProject(Ship->GetActorForwardVector(), Up).GetSafeNormal(); }
	if (Heading.IsNearlyZero()) { return; }
	const auto* Rotation = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.SurfaceCorotation"));
	const FVector Wind = Rotation && !Rotation->GetInt() ? FVector::ZeroVector
		: FVector::CrossProduct(Ship->GetBodyAngularVelocityRadPerSec(), Target);
	Ship->ClearGroundContact();
	Ship->ReleaseLaunchClamp();
	Ship->SetLandedSleep(false);
	Ship->SetBodyRelativeState(Body, Target, Wind + Heading * (Mach * Air.SoundSpeedMps));
	Ship->AlignToLaunchPad(Heading, Up);
	CosmShowMessage(FString::Printf(TEXT("Mach %.2f   %.1f km AGL   |   Free flight"), Mach, HeightKm), FColor::Cyan);
}

void ACosmPlayerController::CosmInfiniteFuel()
{
	if (bStartingCareer || GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->IsEnabled())
	{
		CosmShowMessage(TEXT("Career flights use finite fuel"), FColor::Orange);
		return;
	}
	CosmCheats::bInfiniteFuel = !CosmCheats::bInfiniteFuel;
	CosmShowMessage(
		FString::Printf(TEXT("Infinite fuel %s"),
			CosmCheats::bInfiniteFuel ? TEXT("ON") : TEXT("OFF")),
		CosmCheats::bInfiniteFuel ? FColor::Green : FColor::Orange);
	UE_LOG(LogTemp, Display, TEXT("CosmCheats: infinite fuel %s"),
		CosmCheats::bInfiniteFuel ? TEXT("ON") : TEXT("OFF"));
}

void ACosmPlayerController::CosmEntry()
{
	if (!AllowSandboxTools()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("CosmEntry"), TEXT("Debug"));
	BeginPqsEntry();
}

void ACosmPlayerController::RebuildVabPreview()
{
	UVesselDefinition* Preview =
		CosmVesselAssembler::CreateCatalogRocket(this, VabConfig);
	if (Preview)
	{
		VabPreviewStats = CosmVesselAssembler::ComputeStats(*Preview, 0);
	}
	bVabConfigDirty = false;
}

FString ACosmPlayerController::GetVabSummary() const
{
	const FCosmVesselStats& S = VabPreviewStats;
	return FString::Printf(
		TEXT("%s\nwet %.0f kg  thrust %.0f kN  TWR %.2f  dV %.0f m/s"),
		*VabConfig.ToSummary(), S.WetMassKg, S.MaxThrustN / 1000.0,
		S.LaunchTWR, S.DeltaVMps);
}

void ACosmPlayerController::ApplyVabToControlledCraft()
{
	if (bVabConfigDirty)
	{
		RebuildVabPreview();
	}

	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	if (Session)
	{
		Session->VabConfig = VabConfig;
		Session->bHasVabConfig = true;
	}

	if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
	{
		Vessel->ApplyVabConfig(VabConfig);
		CosmShowMessage(TEXT("VAB design applied to the vessel"), FColor::Green);
	}
	else
	{
		CosmShowMessage(TEXT("Board a rocket/vessel before applying the VAB design"), FColor::Orange);
	}
}

void ACosmPlayerController::ResetVabConfig()
{
	VabConfig = FCosmVabConfig();
	bVabConfigDirty = true;
	RebuildVabPreview();
	CosmShowMessage(TEXT("VAB reset to the stock two-stage launcher"), FColor::Cyan);
}

void ACosmPlayerController::CosmTimeScale(float Rate)
{
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Time)
	{
		return;
	}
	Time->SetWarpRate(Rate);
	CosmShowMessage(
		FString::Printf(TEXT("Time scale x%.0f%s"), Time->GetEffectiveWarpRate(),
			Time->IsWarpLocked() ? TEXT(" (locked to 1x by manual flight)") : TEXT("")),
		FColor::Cyan);
}

void ACosmPlayerController::CosmVab(int32 Stages, int32 Boosters, int32 TankScale)
{
	VabConfig.StageCount = FMath::Clamp(Stages, 1, 3);
	VabConfig.BoosterCount = FMath::Clamp(Boosters, 0, 4);
	VabConfig.TankScale = FMath::Clamp(TankScale, 1, 3);
	bVabConfigDirty = true;
	RebuildVabPreview();
	ApplyVabToControlledCraft();
}

void ACosmPlayerController::CosmEscape()
{
	if (!AllowSandboxTools()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("CosmEscape"), TEXT("Debug"));
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Orbit || !Vessel)
	{
		CosmShowMessage(TEXT("Possess a space vessel first"), FColor::Orange);
		return;
	}
	FCosmBodyInfo Info;
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	if (!Orbit->GetBodyInfo(Soi, Info) || Info.GM <= 0.0)
	{
		return;
	}
	const FVector Rel = Vessel->GetUniversePosMeters() - Info.UniPosM;
	const double R = FMath::Max(Rel.Size(), 1000.0);
	const FVector Up = Rel / R;
	FVector Tangent = Vessel->GetUniverseVelMps();
	Tangent -= Up * FVector::DotProduct(Tangent, Up);
	if (Tangent.SizeSquared() < 1.0)
	{
		Tangent = FVector::CrossProduct(Up, FVector(0.0, 0.0, 1.0));
		if (Tangent.SizeSquared() < 1.0)
		{
			Tangent = FVector::CrossProduct(Up, FVector(1.0, 0.0, 0.0));
		}
	}
	Tangent = Tangent.GetSafeNormal();
	const double VEsc = FMath::Sqrt(2.0 * Info.GM / R);
	const FVector NewVel = Up * (0.45 * VEsc) + Tangent * (1.05 * VEsc);
	Vessel->SetUniverseState(Vessel->GetUniversePosMeters(), NewVel);
	Vessel->ForceRailsState(Vessel->GetUniversePosMeters(), NewVel);
	CosmShowMessage(
		FString::Printf(TEXT("Hyperbolic test: v %.0f m/s (vEsc %.0f) around %s"),
			NewVel.Size(), VEsc, *Info.Name.ToString()),
		FColor(255, 120, 60));
}

void ACosmPlayerController::CosmReentryTest(float AltitudeKm)
{
	DevCommands->CosmReentryTest(AltitudeKm);
}

FCosmBodyHandle ACosmPlayerController::FindTransferTarget(int32 Cursor) const
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel && bMapMode)
	{
		Vessel = GetMapVessel();
	}
	if (!Orbit || !Vessel)
	{
		return FCosmBodyHandle();
	}

	FCosmBodyInfo Current;
	const FCosmBodyHandle CurrentHandle =
		Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	if (!Orbit->GetBodyInfo(CurrentHandle, Current))
	{
		return FCosmBodyHandle();
	}

	const FCosmBodyHandle Root = Orbit->GetRootBodyHandle();
	TArray<FCosmBodyInfo> All;
	Orbit->GetAllBodies(All);
	TArray<FCosmBodyInfo> Candidates;
	for (const FCosmBodyInfo& Body : All)
	{
		if (Body.Handle == Current.Handle || Body.Handle == Root)
		{
			continue;
		}
		if (Body.GM <= 0.0)
		{
			continue;
		}
		Candidates.Add(Body);
	}
	if (Candidates.IsEmpty())
	{
		return FCosmBodyHandle();
	}
	Candidates.Sort([](const FCosmBodyInfo& A, const FCosmBodyInfo& B)
	{
		return A.Name.ToString() < B.Name.ToString();
	});
	const int32 Index = ((Cursor % Candidates.Num()) + Candidates.Num())
		% Candidates.Num();
	return Candidates[Index].Handle;
}

bool ACosmPlayerController::BuildTransferPlan(FCosmBodyHandle Target, FCosmTransferPlan& OutPlan) const
{
	const UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	const AVessel* Vessel = GetFlightVessel();
	return Orbit && Vessel && CosmTransferPlanner::BuildPlan(*Orbit, *Vessel, Target, OutPlan);
}

bool ACosmPlayerController::BuildTransferRoute(
	FCosmBodyHandle Target, TArray<FCosmTransferRouteStep>& OutRoute) const
{
	const UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	const AVessel* Vessel = GetFlightVessel();
	if (!Orbit || !Vessel)
	{
		return false;
	}
	const FCosmBodyHandle Start = Orbit->FindSOIBodyAtTime(
		Vessel->GetUniversePosMeters(), Vessel->GetStateUniverseTimeSec());
	return CosmTransferPlanner::BuildRoute(*Orbit, Start, Target, OutRoute);
}

bool ACosmPlayerController::BuildRouteLegPlan(
	const FCosmTransferRouteStep& Step, FCosmTransferPlan& OutPlan) const
{
	const UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	const AVessel* Vessel = GetFlightVessel();
	if (!Orbit || !Vessel || !CosmTransferPlanner::BuildLegPlan(*Orbit, *Vessel, Step, OutPlan))
	{
		return false;
	}
	OutPlan.RouteSummary = GetRouteSummary();
	return true;
}

void ACosmPlayerController::PlanTransferToBody(const FCosmBodyHandle& Target)
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (!Orbit || !Vessel)
	{
		CosmShowMessage(TEXT("Possess a space vessel first (V)"), FColor::Orange);
		return;
	}

	// Planning reads target/body positions and Kepler elements; use the current
	// universe time rather than a frame-cached table so the phase window is
	// accurate even if the player plans during/after accelerated coasting.
	Orbit->UpdatePositionsNow();

	FCosmBodyInfo TargetInfo;
	if (!Orbit->GetBodyInfo(Target, TargetInfo))
	{
		CosmShowMessage(TEXT("Target body is unavailable"), FColor::Orange);
		return;
	}
	// Remember the selection even when the leg is blocked; the HUD and the L
	// landing guard should still show that the player is trying to reach it.
	NavigationTarget = Target;
	const FCosmBodyHandle StartSoi =
		Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	FCosmBodyInfo StartInfo;
	if (!Orbit->GetBodyInfo(StartSoi, StartInfo))
	{
		CosmShowMessage(TEXT("Current SOI body is unavailable"), FColor::Orange);
		return;
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmTransferRoute: plan target=%s start=%s"),
		*TargetInfo.Name.ToString(), *StartInfo.Name.ToString());

	// A departure burn needs a stable parking orbit. If the current conic
	// already intersects the body, route planning fails silently and the next
	// warp/entry carries the vessel to the surface; players then report a
	// "teleport to the main planet" while flying to a moon.
	{
		FOrbitalElements CurrentElements;
		FCosmBodyHandle CurrentParent;
		if (!Vessel->GetOrbitElements(CurrentElements, CurrentParent)
			|| CurrentParent != StartSoi
			|| CurrentElements.SemiMajorAxisM <= 0.0
			|| CurrentElements.Eccentricity >= 1.0)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("CosmTransferRoute: blocked target=%s start=%s reason=no-parking-orbit"),
				*TargetInfo.Name.ToString(), *StartInfo.Name.ToString());
			CosmShowMessage(
				FString::Printf(
					TEXT("TRANSFER BLOCKED: no stable parking orbit around %s.\nCircularize with [4] (or Z for rails) before planning to %s."),
					*StartInfo.Name.ToString(), *TargetInfo.Name.ToString()),
				FColor::Orange);
			GetFlightState().ActiveTransferPlan = FCosmTransferPlan();
			return;
		}

		const double PeR = CurrentElements.SemiMajorAxisM
			* (1.0 - CurrentElements.Eccentricity);
		const double SafePeR = StartInfo.SurfaceRadiusM
			+ FMath::Max(StartInfo.AtmosphereTopM, 0.0) + 5000.0;
		if (PeR < SafePeR)
		{
			const double PeAltKm =
				(PeR - StartInfo.SurfaceRadiusM) / 1000.0;
			const double SafeAltKm =
				(SafePeR - StartInfo.SurfaceRadiusM) / 1000.0;
			UE_LOG(LogTemp, Warning,
				TEXT("CosmTransferRoute: blocked target=%s start=%s pe=%.1f km safe=%.1f km"),
				*TargetInfo.Name.ToString(), *StartInfo.Name.ToString(),
				PeAltKm, SafeAltKm);
			CosmShowMessage(
				FString::Printf(
					TEXT("TRANSFER BLOCKED: parking periapsis %.1f km is below %s's safe %.1f km.\nYou are still at %s. Circularize with [4] or climb first."),
					PeAltKm, *StartInfo.Name.ToString(), SafeAltKm,
					*StartInfo.Name.ToString()),
				FColor::Orange);
			GetFlightState().ActiveTransferPlan = FCosmTransferPlan();
			return;
		}
	}

	TArray<FCosmTransferRouteStep> Route;
	if (!BuildTransferRoute(Target, Route) || Route.IsEmpty())
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmTransferRoute: route build failed target=%s start=%s"),
			*TargetInfo.Name.ToString(), *StartInfo.Name.ToString());
		CosmShowMessage(
			FString::Printf(TEXT("No patched-conic route to %s from this SOI"),
				*TargetInfo.Name.ToString()),
			FColor::Orange);
		return;
	}

	GetFlightState().ActiveRoute = Route;
	GetFlightState().ActiveRouteStep = 0;
	GetFlightState().bRouteLegEnroute = false;
	GetFlightState().bRouteEscapeHold = false;
	GetFlightState().RouteLegArrivalTimeSec = 0.0;

	FCosmTransferPlan Plan;
	if (!BuildRouteLegPlan(GetFlightState().ActiveRoute[0], Plan))
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmTransferRoute: leg plan failed for %s (steps=%d)"),
			*Route[0].Label, Route.Num());
		CosmShowMessage(
			TEXT("Route found, but the first leg needs a stable parking orbit"),
			FColor::Orange);
		GetFlightState().ActiveTransferPlan = FCosmTransferPlan();
		return;
	}
	Plan.RouteSummary = GetRouteSummary();
	GetFlightState().ActiveTransferPlan = Plan;

	if (MapPawn)
	{
		MapPawn->SetFocusBody(Plan.CenterBody);
	}
	CosmShowMessage(
		FString::Printf(TEXT("%s\n%s"), *Plan.RouteSummary, *Plan.Status),
		FColor::Cyan);
	UE_LOG(LogTemp, Display,
		TEXT("CosmTransferRoute: %s | %s"), *Plan.RouteSummary, *Plan.Status);
}

FString ACosmPlayerController::GetRouteSummary() const
{
	const FCosmVesselFlightState& Flight = GetFlightState();
	return CosmTransferPlanner::DescribeRoute(Flight.ActiveRoute, Flight.ActiveRouteStep);
}

bool ACosmPlayerController::CaptureRouteTarget(
	const FCosmBodyHandle& TargetHandle,
	FString& OutMessage)
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	// The arrival check runs on the accelerated clock. Refresh the cached body
	// positions before reading Target.UniPosM; at 100000x a one-frame-old moon
	// position is already millions of metres away and the capture would insert
	// the vessel around the wrong point (the "moon capture teleports to the
	// home planet" failure).
	if (Orbit)
	{
		Orbit->UpdatePositionsNow();
	}
	FCosmBodyInfo Target;
	if (!Orbit || !Vessel || !Orbit->GetBodyInfo(TargetHandle, Target)
		|| Target.GM <= 0.0)
	{
		OutMessage = TEXT("Capture target unavailable");
		return false;
	}

	const double ParkingRadiusM = CosmTransferPlanner::ParkingRadiusForBody(Target);
	const FCosmBodyHandle VesselSoi =
		Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	FVector PeDir = FVector::ZeroVector;
	FVector Normal = FVector::ZeroVector;
	double PeR = ParkingRadiusM;

	if (VesselSoi == Target.Handle)
	{
		const FVector RelPos = Vessel->GetUniversePosMeters() - Target.UniPosM;
		// UniVelMps is relative to the vessel's current SOI, not necessarily
		// this target. Convert through absolute velocity so the lunar conic is
		// evaluated in the target's frame even on the frame of the SOI-entry
		// tick, then back to target-relative.
		FVector AbsVel = Vessel->GetUniverseVelMps();
		FCosmBodyInfo VesselSoiInfo;
		if (Orbit->GetBodyInfo(VesselSoi, VesselSoiInfo))
		{
			AbsVel += VesselSoiInfo.UniVelMps;
		}
		const FVector RelVel = AbsVel - Target.UniVelMps;
		CosmTransferPlanner::FCosmMissionConic Conic;
		if (CosmTransferPlanner::EvaluateMissionConic(RelPos, RelVel, Target.GM, Conic))
		{
			// The assisted route always inserts at its designed parking orbit;
			// the conic supplies the approach direction.
			PeR = ParkingRadiusM;
			PeDir = Conic.PeriapsisDir;
			Normal = Conic.Normal;
		}
	}
	if (PeDir.IsNearlyZero() || Normal.IsNearlyZero())
	{
		FCosmBodyInfo Parent;
		if (Target.ParentHandle.IsValid()
			&& Orbit->GetBodyInfo(Target.ParentHandle, Parent))
		{
			const FVector ParentRel = Target.UniPosM - Parent.UniPosM;
			const FVector ParentVel = Target.UniVelMps - Parent.UniVelMps;
			PeDir = ParentRel.GetSafeNormal();
			Normal = FVector::CrossProduct(ParentRel, ParentVel).GetSafeNormal();
		}
	}
	if (PeDir.IsNearlyZero())
	{
		PeDir = (Vessel->GetUniversePosMeters() - Target.UniPosM).GetSafeNormal();
	}
	if (Normal.IsNearlyZero())
	{
		Normal = FVector(0.0, 0.0, 1.0);
	}
	FVector Prograde = FVector::CrossProduct(Normal, PeDir).GetSafeNormal();
	if (Prograde.IsNearlyZero())
	{
		Prograde = FVector::CrossProduct(Normal, FVector(1.0, 0.0, 0.0))
			.GetSafeNormal();
	}
	const double VCirc = FMath::Sqrt(Target.GM / PeR);
	const FVector NewPos = Target.UniPosM + PeDir * PeR;
	const FVector NewVel = Prograde * VCirc;
	FCosmBodyInfo VesselSoiInfo;
	Orbit->GetBodyInfo(VesselSoi, VesselSoiInfo);
	UE_LOG(LogTemp, Display,
		TEXT("CosmTransferRoute: capture target=%s soi=%s peR=%.0f vcirc=%.0f"),
		*Target.Name.ToString(), *VesselSoiInfo.Name.ToString(),
		PeR, VCirc);
	Vessel->SetUniverseState(NewPos, NewVel);
	if (!Vessel->ForceRailsStateAround(Target.Handle, NewPos, NewVel))
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmTransferRoute: capture rails failed target=%s"),
			*Target.Name.ToString());
		OutMessage = TEXT("Capture could not establish a bound orbit");
		return false;
	}
	Vessel->SetActorRotation(FRotationMatrix::MakeFromZ(Prograde).Rotator());
	if (!bMapMode)
	{
		if (AVessel* Controlled = Cast<AVessel>(GetPawn()))
		{
			const FVector ToBody =
				(Target.UniPosM - Controlled->GetUniversePosMeters()).GetSafeNormal();
			if (!ToBody.IsNearlyZero())
			{
				SetControlRotation(ToBody.Rotation());
				CameraRig->ResetAnchor();
			}
		}
	}
	{
		// Verify the write against the refreshed body table instead of the
		// pre-refresh snapshot used to build PeDir.
		FCosmBodyInfo PostSoi;
		Orbit->GetBodyInfo(
			Orbit->FindSOIBody(Vessel->GetUniversePosMeters()), PostSoi);
		UE_LOG(LogTemp, Display,
			TEXT("CosmTransferRoute: captured target=%s rails=%d r=%.0f v=%.0f postSOI=%s alt=%.1f km"),
			*Target.Name.ToString(), Vessel->IsOnRails() ? 1 : 0,
			FVector::Dist(Vessel->GetUniversePosMeters(), Target.UniPosM),
			Vessel->GetUniverseVelMps().Size(),
			*PostSoi.Name.ToString(),
			PostSoi.SurfaceRadiusM > 0.0
				? (FVector::Dist(Vessel->GetUniversePosMeters(), PostSoi.UniPosM)
					- PostSoi.SurfaceRadiusM) / 1000.0
				: 0.0);
	}
	OutMessage = FString::Printf(
		TEXT("CAPTURED at %s  %.0f km circular"),
		*Target.Name.ToString(),
		(PeR - Target.SurfaceRadiusM) / 1000.0);
	return true;
}

bool ACosmPlayerController::CaptureRouteParent(
	const FCosmTransferPlan& Plan,
	FString& OutMessage)
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	// Same accelerated-clock refresh as CaptureRouteTarget: the cached center
	// position must match the current universe time before the capture write.
	if (Orbit)
	{
		Orbit->UpdatePositionsNow();
	}
	FCosmBodyInfo Center;
	if (!Orbit || !Vessel || !Orbit->GetBodyInfo(Plan.CenterBody, Center)
		|| Center.GM <= 0.0)
	{
		OutMessage = TEXT("Parent capture body unavailable");
		return false;
	}

	const double ParkingRadiusM = CosmTransferPlanner::ParkingRadiusForBody(Center);
	const FVector RelPos = Vessel->GetUniversePosMeters() - Center.UniPosM;
	FVector AbsVel = Vessel->GetUniverseVelMps();
	if (Orbit)
	{
		FCosmBodyInfo CurrentSoiInfo;
		const FCosmBodyHandle CurrentSoi =
			Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
		if (Orbit->GetBodyInfo(CurrentSoi, CurrentSoiInfo))
		{
			AbsVel += CurrentSoiInfo.UniVelMps;
		}
	}
	const FVector RelVel = AbsVel - Center.UniVelMps;
	FVector PeDir = FVector::ZeroVector;
	FVector Normal = FVector::ZeroVector;
	double PeR = ParkingRadiusM;
	CosmTransferPlanner::FCosmMissionConic Conic;
	if (CosmTransferPlanner::EvaluateMissionConic(RelPos, RelVel, Center.GM, Conic))
	{
		// Insert at the designed parking orbit; the conic gives the direction.
		PeR = ParkingRadiusM;
		PeDir = Conic.PeriapsisDir;
		Normal = Conic.Normal;
	}
	if (PeDir.IsNearlyZero())
	{
		PeDir = Plan.PlaneP;
	}
	if (Normal.IsNearlyZero())
	{
		Normal = Plan.PlaneNormal;
	}
	if (PeDir.IsNearlyZero() || Normal.IsNearlyZero())
	{
		OutMessage = TEXT("Parent capture geometry unavailable");
		return false;
	}
	FVector Prograde = FVector::CrossProduct(Normal, PeDir).GetSafeNormal();
	if (Prograde.IsNearlyZero())
	{
		OutMessage = TEXT("Parent capture direction unavailable");
		return false;
	}
	const double VCirc = FMath::Sqrt(Center.GM / PeR);
	const FVector NewPos = Center.UniPosM + PeDir * PeR;
	const FVector NewVel = Prograde * VCirc;
	UE_LOG(LogTemp, Display,
		TEXT("CosmTransferRoute: parent capture center=%s peR=%.0f vcirc=%.0f"),
		*Center.Name.ToString(), PeR, VCirc);
	Vessel->SetUniverseState(NewPos, NewVel);
	if (!Vessel->ForceRailsStateAround(Center.Handle, NewPos, NewVel))
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmTransferRoute: parent capture rails failed center=%s"),
			*Center.Name.ToString());
		OutMessage = TEXT("Parent capture could not establish a bound orbit");
		return false;
	}
	Vessel->SetActorRotation(FRotationMatrix::MakeFromZ(Prograde).Rotator());
	if (!bMapMode)
	{
		if (AVessel* Controlled = Cast<AVessel>(GetPawn()))
		{
			const FVector ToBody =
				(Center.UniPosM - Controlled->GetUniversePosMeters()).GetSafeNormal();
			if (!ToBody.IsNearlyZero())
			{
				SetControlRotation(ToBody.Rotation());
				CameraRig->ResetAnchor();
			}
		}
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmTransferRoute: parent captured center=%s rails=%d r=%.0f v=%.0f"),
		*Center.Name.ToString(), Vessel->IsOnRails() ? 1 : 0,
		FVector::Dist(Vessel->GetUniversePosMeters(), Center.UniPosM),
		Vessel->GetUniverseVelMps().Size());
	OutMessage = FString::Printf(
		TEXT("PARENT CAPTURE at %s  %.0f km circular  (%.0f m/s)"),
		*Center.Name.ToString(),
		(PeR - Center.SurfaceRadiusM) / 1000.0,
		Plan.CaptureDeltaVMps);
	return true;
}

void ACosmPlayerController::UpdateTransferRoute(float DeltaSeconds)
{
	(void)DeltaSeconds;
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	const double Now = Time ? Time->GetUniverseTime() : 0.0;
	// A target capture must happen inside that target's SOI. Time-based
	// arrival alone can fire while the vessel is still on the planet-relative
	// leg; writing a moon-relative circular state there is the "capture
	// teleports" reference-frame bug. Parent captures are already inside the
	// centre SOI for the whole leg, so their arrival clock is valid.
	bool bReady = Time && GetFlightState().ActiveTransferPlan.bTargetIsCenter
		&& Now >= GetFlightState().RouteLegArrivalTimeSec - 60.0;
	if (!GetFlightState().bRouteLegEnroute || GetFlightState().ActiveRoute.IsEmpty())
	{
		return;
	}
	if (!Time)
	{
		return;
	}
	if (!bReady && !GetFlightState().ActiveTransferPlan.bTargetIsCenter)
	{
		// A fast moon/planet encounter can reach the surface inside the last
		// 60 seconds. Capture as soon as the patched-conic transition enters
		// the target SOI; the conic solver picks the periapsis.
		if (Orbit && Vessel && GetFlightState().ActiveTransferPlan.TargetBody.IsValid())
		{
			const FCosmBodyHandle VesselSoi = Orbit->FindSOIBody(
				Vessel->GetUniversePosMeters());
			if (VesselSoi == GetFlightState().ActiveTransferPlan.TargetBody)
			{
				bReady = true;
			}
		}
	}
	if (!bReady && GetFlightState().ActiveTransferPlan.bTargetIsCenter)
	{
		// Parent returns are already inside the center SOI for the whole leg.
		// Capture at the current conic's periapsis instead of relying only on
		// the predicted arrival clock, which can drift with the escape offset.
		FCosmBodyInfo Center;
		if (Orbit && Vessel
			&& Orbit->GetBodyInfo(GetFlightState().ActiveTransferPlan.CenterBody, Center))
		{
			const FVector RelPos = Vessel->GetUniversePosMeters() - Center.UniPosM;
			const double RM = RelPos.Size();
			const double VR = FVector::DotProduct(
				Vessel->GetUniverseVelMps(), RelPos.GetSafeNormal());
			const double ParkingM = CosmTransferPlanner::ParkingRadiusForBody(Center);
			if (RM < ParkingM * 3.0 && VR > -1.0)
			{
				bReady = true;
			}
		}
	}
	if (!bReady)
	{
		return;
	}

	// Stop the accelerated clock and refresh the body table before writing the
	// capture state. Leaving 100000x warp on makes the post-capture rails tick
	// see a one-frame-stale moon position and can re-root the vessel to the
	// home planet.
	Time->SetWarpIndex(0);
	if (Orbit)
	{
		Orbit->UpdatePositionsNow();
	}

	UE_LOG(LogTemp, Display,
		TEXT("CosmRouteTick: capture attempt targetCenter=%d targetH=%d centerH=%d now=%.1f arrival=%.1f"),
		GetFlightState().ActiveTransferPlan.bTargetIsCenter ? 1 : 0,
		GetFlightState().ActiveTransferPlan.TargetBody.Handle,
		GetFlightState().ActiveTransferPlan.CenterBody.Handle,
		Now, GetFlightState().RouteLegArrivalTimeSec);

	FString Message;
	bool bCaptured = false;
	if (GetFlightState().ActiveTransferPlan.bTargetIsCenter)
	{
		bCaptured = CaptureRouteParent(GetFlightState().ActiveTransferPlan, Message);
	}
	else
	{
		bCaptured = CaptureRouteTarget(GetFlightState().ActiveTransferPlan.TargetBody, Message);
	}
	if (!bCaptured)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmRouteTick: capture failed: %s"), *Message);
		CosmShowMessage(Message, FColor::Orange);
		return;
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmTransferRoute: leg %d/%d complete: %s"),
		GetFlightState().ActiveRouteStep + 1, GetFlightState().ActiveRoute.Num(), *Message);

	GetFlightState().bRouteLegEnroute = false;
	GetFlightState().bRouteEscapeHold = false;
	++GetFlightState().ActiveRouteStep;
	if (GetFlightState().ActiveRouteStep < GetFlightState().ActiveRoute.Num())
	{
		FCosmTransferPlan NextPlan;
		if (BuildRouteLegPlan(GetFlightState().ActiveRoute[GetFlightState().ActiveRouteStep], NextPlan))
		{
			NextPlan.RouteSummary = GetRouteSummary();
			GetFlightState().ActiveTransferPlan = NextPlan;
			if (MapPawn)
			{
				MapPawn->SetFocusBody(NextPlan.CenterBody);
			}
			CosmShowMessage(
				FString::Printf(TEXT("%s\nNEXT LEG: %s"),
					*Message, *NextPlan.Status),
				FColor(120, 235, 180));
		}
		else
		{
			GetFlightState().ActiveTransferPlan = FCosmTransferPlan();
			CosmShowMessage(
				FString::Printf(TEXT("%s\nNext leg needs a stable parking orbit"),
					*Message),
				FColor::Orange);
		}
	}
	else
	{
		const FString FinalTarget = GetFlightState().ActiveTransferPlan.TargetName;
		GetFlightState().ActiveTransferPlan = FCosmTransferPlan();
		GetFlightState().ActiveRoute.Reset();
		GetFlightState().ActiveRouteStep = 0;
		CosmShowMessage(
			FString::Printf(TEXT("%s\nSYSTEM TRANSFER COMPLETE: %s"),
				*Message, *FinalTarget),
			FColor(120, 235, 180));
	}
}

void ACosmPlayerController::PlanNextTransfer(int32 Direction)
{
	// Plan the currently selected slot, then advance. This makes the first
	// XFER press select the first body in the alphabetical system list instead
	// of skipping it.
	const FCosmBodyHandle Target = FindTransferTarget(GetFlightState().TransferTargetCursor);
	UE_LOG(LogTemp, Display,
		TEXT("CosmTransferRoute: cycle cursor=%d target=%s"),
		GetFlightState().TransferTargetCursor, Target.IsValid() ? TEXT("valid") : TEXT("none"));
	GetFlightState().TransferTargetCursor += Direction >= 0 ? 1 : -1;
	if (!Target.IsValid())
	{
		CosmShowMessage(TEXT("No transfer target in this system"), FColor::Orange);
		return;
	}
	PlanTransferToBody(Target);
}

void ACosmPlayerController::CosmTransfer()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmTransfer"), TEXT("Planner"));
	PlanNextTransfer(1);
}

void ACosmPlayerController::CosmTransferWarp()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmTransferWarp"), TEXT("Planner"));
	WarpToTransferWindow();
}

void ACosmPlayerController::CosmTransferExecute()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmTransferExecute"), TEXT("Planner"));
	ExecuteTransfer();
}

void ACosmPlayerController::CosmTransferClear()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmTransferClear"), TEXT("Planner"));
	if (GetFlightState().bWarpToTransferWindow)
	{
		CancelTargetWarp(true);
	}
	GetFlightState().ActiveTransferPlan = FCosmTransferPlan();
	GetFlightState().ActiveRoute.Reset();
	GetFlightState().ActiveRouteStep = 0;
	GetFlightState().bRouteLegEnroute = false;
	GetFlightState().bRouteEscapeHold = false;
	GetFlightState().RouteLegArrivalTimeSec = 0.0;
	bLandConfirmPending = false;
	NavigationTarget = FCosmBodyHandle();
	CosmShowMessage(TEXT("Transfer plan cleared"), FColor::Cyan);
}

void ACosmPlayerController::WarpToTransferWindow()
{
	const FCosmVesselFlightState& Flight = GetFlightState();
	if (!Flight.ActiveTransferPlan.bValid)
	{
		CosmShowMessage(TEXT("Plan a transfer first (XFER)"), FColor::Orange);
		return;
	}
	UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Time || !Vessel)
	{
		return;
	}
	if (Flight.bNodeBurnActive || Flight.bAutoTransferActive)
	{
		CosmShowMessage(TEXT("The current flight task already controls warp"), FColor::Orange);
		return;
	}
	if (!Vessel->IsOnRails())
	{
		CosmShowMessage(TEXT("Transfer window warp needs a stable rails orbit"), FColor::Orange);
		return;
	}
	const double DepartureTimeSec = Flight.ActiveTransferPlan.DepartureTimeSec;
	const double RemainingSec = DepartureTimeSec - Time->GetUniverseTime();
	if (RemainingSec <= 1.0)
	{
		CosmShowMessage(TEXT("Transfer window has passed - use XFER [6] to find the next window"), FColor::Orange);
		return;
	}
	BeginTargetWarp(*Time, *Vessel, DepartureTimeSec, true);
	CosmShowMessage(FString::Printf(TEXT("Warping to transfer window T-%s"),
		*CosmTransferPlanner::FormatDuration(RemainingSec)), FColor(210, 160, 255));
}

void ACosmPlayerController::ExecuteTransfer()
{
	CosmShowMessage(
		TEXT("Legacy transfer execution is disabled. Use the automatic transfer (7); it plans and burns maneuver nodes."),
		FColor::Orange);
}

bool ACosmPlayerController::DesignLunarDepartureNode(
	const FCosmTransferPlan& Plan,
	const FCosmBodyInfo& Moon,
	double TargetPeM,
	double& OutPeM)
{
	AVessel* Vessel = GetFlightVessel();
	return Vessel && GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->DesignLunarDepartureNode(
		*Vessel, Plan, Moon, TargetPeM, OutPeM);
}

bool ACosmPlayerController::CreateLunarCaptureNode(
	const FCosmBodyInfo& Moon,
	FString& OutMessage)
{
	AVessel* Vessel = GetFlightVessel();
	return Vessel && GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->CreateLunarCaptureNode(
		*Vessel, Moon, OutMessage);
}

void ACosmPlayerController::CosmAutoTransfer()
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("CosmAutoTransfer"), TEXT("AutoTransfer"));
	if (GetFlightState().bAutoTransferActive)
	{
		DisableAutoTransfer();
		return;
	}
	if (!NavigationTarget.IsValid())
	{
		CosmShowMessage(
			TEXT("Set a navigation target first (M -> SET AS TARGET)"),
			FColor::Orange);
		return;
	}
	// [7] is the one-click execution path. When the planner holds candidates
	// for the navigation target, fly the selected candidate (the recommended
	// one is selected by default), falling back to the recommendation if the
	// highlighted row is preview-only or over budget.
	const FCosmTransferCandidate* PlannerPick = nullptr;
	if (TransferPlannerTarget == NavigationTarget && TransferPlannerLastRefreshSec > -999.0)
	{
		// Refresh at the current epoch: a long coast since the window was last
		// open would make a cached candidate's departure time stale.
		RefreshTransferCandidates();
		const FCosmTransferCandidate* Selected = GetSelectedTransferCandidate();
		if (Selected && Selected->bExecutable && Selected->IsFeasible())
		{
			PlannerPick = Selected;
		}
		else
		{
			PlannerPick = TransferCandidates.FindByPredicate([](const FCosmTransferCandidate& Candidate)
			{
				return Candidate.bRecommended && Candidate.bExecutable && Candidate.IsFeasible();
			});
		}
	}
	if (PlannerPick)
	{
		AVessel* Vessel = GetFlightVessel();
		if (IsSurveying() || bEvaMode || bVabMode || !Vessel)
		{
			CosmShowMessage(TEXT("Auto transfer needs a space vessel"), FColor::Orange);
			return;
		}
		if (GetFlightState().bNodeBurnActive)
		{
			CosmShowMessage(TEXT("AUTO TRANSFER: a maneuver burn is already active"), FColor::Orange);
			return;
		}
		const FCosmTransferCandidate Candidate = *PlannerPick;
		UCosmFlightControlSubsystem* Flight = GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		NavigationVesselTarget.Reset();
		Flight->SetWarpVessel(Vessel);
		Flight->StartAutoTransferCandidate(*Vessel, NavigationTarget, Candidate);
		const FCosmVesselFlightState& After = Flight->ReadState(Vessel);
		if (After.bAutoTransferActive && After.AutoTransferTarget == NavigationTarget)
		{
			if (bMapMode && After.bAutoTransferBurn)
			{
				CloseMapMode();
			}
			CosmShowMessage(
				FString::Printf(TEXT("AUTO TRANSFER: planner window T+%s -> %s"),
					*CosmTransferPlanner::FormatDuration(FMath::Max(0.0, Candidate.TimeToWindowSec)),
					*GetTransferPlannerTargetName()),
				FColor(120, 235, 180));
			return;
		}
		if (!After.AutoTransferStatus.IsEmpty())
		{
			CosmShowMessage(FString::Printf(TEXT("AUTO TRANSFER: %s"), *After.AutoTransferStatus), FColor::Orange);
			return;
		}
	}
	StartAutoTransferTo(NavigationTarget);
}

FString ACosmPlayerController::GetAutoTransferStatus() const
{
	if (!GetFlightState().bAutoTransferActive)
	{
		return FString(TEXT("AUTO TRANSFER: OFF"));
	}
	FCosmBodyInfo TargetInfo;
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	FString TargetName = TEXT("?");
	if (Orbit && Orbit->GetBodyInfo(GetFlightState().AutoTransferTarget, TargetInfo))
	{
		TargetName = TargetInfo.Name.ToString();
	}
	return FString::Printf(
		TEXT("AUTO TRANSFER: ON -> %s  leg %d/%d  %s"),
		*TargetName, GetFlightState().ActiveRouteStep + 1,
		FMath::Max(GetFlightState().ActiveRoute.Num(), 1), *GetFlightState().AutoTransferStatus);
}

void ACosmPlayerController::DisableAutoTransfer()
{
	if (!CanIssueFlightCommand()) { return; }
	if (AVessel* Vessel = GetFlightVessel())
	{
		GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->CancelAutoTransfer(*Vessel);
	}
}

void ACosmPlayerController::StartAutoTransferTo(const FCosmBodyHandle& Target)
{
	if (!CanIssueFlightCommand()) { return; }
	AVessel* Vessel = GetFlightVessel();
	if (IsSurveying() || bEvaMode || bVabMode || !Vessel)
	{
		CosmShowMessage(TEXT("Auto transfer needs a space vessel"), FColor::Orange);
		return;
	}
	UCosmFlightControlSubsystem* Flight = GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
	Flight->SetWarpVessel(Vessel);
	Flight->StartAutoTransfer(*Vessel, Target);
	if (Flight->ReadState(Vessel).bAutoTransferActive && Flight->ReadState(Vessel).AutoTransferTarget == Target)
	{
		NavigationTarget = Target;
		if (bMapMode && Flight->ReadState(Vessel).bAutoTransferBurn)
		{
			CloseMapMode();
		}
	}
}

// ---------------------------------------------------------------------------
// Transfer planner window
// ---------------------------------------------------------------------------

void ACosmPlayerController::CreateTransferPlannerWindow()
{
	if (TransferPlannerWindow.IsValid() || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	SAssignNew(TransferPlannerWindow, SCosmTransferPlanner)
		.Controller(this);
	GEngine->GameViewport->AddViewportWidgetContent(TransferPlannerWindow.ToSharedRef(), 250);
	UE_LOG(LogTemp, Display, TEXT("CosmPlanner: window created"));
}

void ACosmPlayerController::RemoveTransferPlannerWindow()
{
	if (!TransferPlannerWindow.IsValid())
	{
		return;
	}
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(TransferPlannerWindow.ToSharedRef());
	}
	TransferPlannerWindow.Reset();
}

bool ACosmPlayerController::IsTransferPlannerOpen() const
{
	return TransferPlannerWindow.IsValid() && TransferPlannerWindow->IsShown();
}

bool ACosmPlayerController::IsTransferPlannerPointerOver() const
{
	return IsTransferPlannerOpen() && TransferPlannerWindow->IsCursorOverPanel();
}

TSharedPtr<SWidget> ACosmPlayerController::GetTransferPlannerPanelWidget() const
{
	return TransferPlannerWindow.IsValid() ? TransferPlannerWindow->GetPanelWidget() : nullptr;
}

FVector2D ACosmPlayerController::GetTransferPlannerWindowPosition() const
{
	return TransferPlannerWindow.IsValid()
		? TransferPlannerWindow->GetPanelPosition() : FVector2D::ZeroVector;
}

bool ACosmPlayerController::HasTransferPlannerPreview() const
{
	return IsTransferPlannerOpen() && !TransferCandidates.IsEmpty();
}

void ACosmPlayerController::OpenTransferPlanner(const FCosmBodyHandle& Target)
{
	COSM_ARCH_SCOPE_CAT(TEXT("OpenTransferPlanner"), TEXT("Planner"));
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (bVabMode)
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: close the VAB editor first"), FColor::Orange);
		return;
	}
	if (!GEngine || !GEngine->GameViewport)
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER unavailable (no game viewport)"), FColor::Orange);
		return;
	}
	AVessel* Vessel = GetFlightVessel();
	if (IsSurveying() || bEvaMode || !Vessel)
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER needs a space vessel"), FColor::Orange);
		return;
	}
	FCosmBodyHandle EffectiveTarget = Target;
	if (!EffectiveTarget.IsValid())
	{
		EffectiveTarget = NavigationTarget.IsValid() ? NavigationTarget : GetActiveNavigationTarget();
	}
	if (!EffectiveTarget.IsValid())
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: select a target body first (M -> body -> PLAN TRANSFER)"), FColor::Orange);
		return;
	}
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	FCosmBodyInfo TargetInfo;
	if (!Orbit || !Orbit->GetBodyInfo(EffectiveTarget, TargetInfo))
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: target body is unavailable"), FColor::Orange);
		return;
	}
	if (EffectiveTarget != TransferPlannerTarget)
	{
		TransferPlannerTarget = EffectiveTarget;
		TransferPlannerSelectedKey.Reset();
		TransferPlannerHoveredKey.Reset();
		TransferPinnedKeys.Reset();
		TransferPlannerError.Reset();
		TransferCandidates.Reset();
		TransferPlannerLastRefreshSec = -1000.0;
		bPorkchopComputed = false;
		PorkchopGrid = CosmPorkchop::FGrid();
	}
	if (!IsAutoTransferActive())
	{
		// Keep the navigation target and [7] aligned with the planner without
		// cancelling an automatic transfer that is already running.
		NavigationVesselTarget.Reset();
		NavigationTarget = EffectiveTarget;
	}
	CreateTransferPlannerWindow();
	if (!TransferPlannerWindow.IsValid())
	{
		return;
	}
	TransferPlannerWindow->Show();
	ReplanTransfer();
	bShowMouseCursor = true;
	UE_LOG(LogTemp, Display,
		TEXT("CosmPlanner: opened target=%s(%d) vessel=%s candidates=%d"),
		*TargetInfo.Name.ToString(), EffectiveTarget.Handle, *Vessel->GetName(), TransferCandidates.Num());
}

void ACosmPlayerController::CloseTransferPlanner()
{
	if (TransferPlannerWindow.IsValid())
	{
		TransferPlannerWindow->Hide();
	}
	if (!TransferPlannerHoveredKey.IsEmpty())
	{
		SetHoveredTransferCandidate(FString());
	}
	UE_LOG(LogTemp, Display, TEXT("CosmPlanner: closed"));
}

void ACosmPlayerController::ToggleTransferPlanner()
{
	if (IsTransferPlannerOpen())
	{
		CloseTransferPlanner();
		return;
	}
	FCosmBodyHandle Target = NavigationTarget;
	if (!Target.IsValid())
	{
		Target = GetActiveNavigationTarget();
	}
	if (!Target.IsValid())
	{
		Target = TransferPlannerTarget;
	}
	if (!Target.IsValid())
	{
		CosmShowMessage(
			TEXT("TRANSFER PLANNER: select a target body first (M -> body -> PLAN TRANSFER, or [6] cycles targets)"),
			FColor::Orange);
		return;
	}
	OpenTransferPlanner(Target);
}

void ACosmPlayerController::CosmPlanner(const FString& BodyName)
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit)
	{
		return;
	}
	if (BodyName.IsEmpty())
	{
		ToggleTransferPlanner();
		return;
	}
	TArray<FCosmBodyInfo> Bodies;
	Orbit->GetAllBodies(Bodies);
	const FCosmBodyInfo* Found = Bodies.FindByPredicate([&BodyName](const FCosmBodyInfo& Body)
	{
		return Body.Name.ToString().Equals(BodyName, ESearchCase::IgnoreCase);
	});
	if (!Found)
	{
		CosmShowMessage(FString::Printf(TEXT("TRANSFER PLANNER: unknown body '%s'"), *BodyName), FColor::Orange);
		return;
	}
	OpenTransferPlanner(Found->Handle);
}

void ACosmPlayerController::OnToggleTransferPlanner()
{
	ToggleTransferPlanner();
}

void ACosmPlayerController::ReplanTransfer()
{
	TransferPlannerLastRefreshSec = -1000.0;
	RefreshTransferCandidates();
}

void ACosmPlayerController::SetTransferPlannerTarget(const FCosmBodyHandle& Target)
{
	if (!Target.IsValid())
	{
		return;
	}
	if (Target != TransferPlannerTarget)
	{
		TransferPlannerTarget = Target;
		TransferPlannerSelectedKey.Reset();
		TransferPlannerHoveredKey.Reset();
		TransferPinnedKeys.Reset();
		TransferPlannerError.Reset();
		TransferCandidates.Reset();
		bPorkchopComputed = false;
		PorkchopGrid = CosmPorkchop::FGrid();
	}
	if (!IsAutoTransferActive())
	{
		NavigationVesselTarget.Reset();
		NavigationTarget = Target;
	}
	ReplanTransfer();
}

void ACosmPlayerController::SetTransferSearchOptions(const FCosmTransferSearchOptions& Options)
{
	TransferSearchOptions = Options;
	TransferSearchOptions.WindowCount = FMath::Clamp(TransferSearchOptions.WindowCount, 1, 6);
	TransferSearchOptions.TofSamples = FMath::Clamp(TransferSearchOptions.TofSamples, 2, 10);
	TransferSearchOptions.MaxCandidates = FMath::Clamp(TransferSearchOptions.MaxCandidates, 2, 32);
	TransferSearchOptions.TofMinFactor = FMath::Clamp(TransferSearchOptions.TofMinFactor, 0.25, 1.5);
	TransferSearchOptions.TofMaxFactor = FMath::Clamp(
		TransferSearchOptions.TofMaxFactor, TransferSearchOptions.TofMinFactor + 0.1, 3.0);
	TransferSearchOptions.BudgetReserveFraction = FMath::Clamp(TransferSearchOptions.BudgetReserveFraction, 0.0, 0.2);
	TransferSearchOptions.TargetAltitudeM = FMath::Clamp(TransferSearchOptions.TargetAltitudeM, 0.0, 5000000.0);
	ReplanTransfer();
}

FString ACosmPlayerController::MatchTransferCandidateKey(
	const TArray<FCosmTransferCandidate>& OldCandidates,
	const TArray<FCosmTransferCandidate>& NewCandidates,
	const FString& OldKey) const
{
	const FCosmTransferCandidate* Old = OldCandidates.FindByPredicate(
		[&OldKey](const FCosmTransferCandidate& C) { return C.Key == OldKey; });
	if (!Old)
	{
		return FString();
	}
	const FCosmTransferCandidate* Best = nullptr;
	double BestDelta = TNumericLimits<double>::Max();
	for (const FCosmTransferCandidate& Candidate : NewCandidates)
	{
		if (Candidate.Source != Old->Source || Candidate.Kind != Old->Kind
			|| Candidate.CaptureModeLabel != Old->CaptureModeLabel
			|| Candidate.Route.Num() != Old->Route.Num())
		{
			continue;
		}
		if (!Candidate.Route.IsEmpty() && !Old->Route.IsEmpty()
			&& Candidate.Route.Last().TargetBody != Old->Route.Last().TargetBody)
		{
			continue;
		}
		const double Delta = FMath::Abs(Candidate.DepartureTimeSec - Old->DepartureTimeSec);
		const double Tolerance = FMath::Max(900.0, FMath::Min(6.0 * 3600.0, Old->TransferDurationSec * 0.5 + 1800.0));
		if (Delta <= Tolerance && Delta < BestDelta)
		{
			Best = &Candidate;
			BestDelta = Delta;
		}
	}
	return Best ? Best->Key : FString();
}

void ACosmPlayerController::ReconcileTransferSelection(
	const TArray<FCosmTransferCandidate>& OldCandidates,
	const TArray<FCosmTransferCandidate>& NewCandidates)
{
	auto HasKey = [&NewCandidates](const FString& Key)
	{
		return !Key.IsEmpty() && NewCandidates.ContainsByPredicate(
			[&Key](const FCosmTransferCandidate& C) { return C.Key == Key; });
	};
	if (!TransferPlannerSelectedKey.IsEmpty() && !HasKey(TransferPlannerSelectedKey))
	{
		// Live replan: keep the user's choice by source, capture mode, kind and
		// nearest departure time when the exact key drifted.
		TransferPlannerSelectedKey = MatchTransferCandidateKey(
			OldCandidates, NewCandidates, TransferPlannerSelectedKey);
	}
	if (TransferPlannerSelectedKey.IsEmpty() || !HasKey(TransferPlannerSelectedKey))
	{
		const FCosmTransferCandidate* Recommended = NewCandidates.FindByPredicate(
			[](const FCosmTransferCandidate& C) { return C.bRecommended; });
		const FCosmTransferCandidate* Pick = Recommended ? Recommended : &NewCandidates[0];
		TransferPlannerSelectedKey = Pick->Key;
	}
	if (!TransferPlannerHoveredKey.IsEmpty() && !HasKey(TransferPlannerHoveredKey))
	{
		TransferPlannerHoveredKey.Reset();
	}
	TArray<FString> NewPins;
	for (const FString& OldPin : TransferPinnedKeys)
	{
		FString Mapped = HasKey(OldPin)
			? OldPin
			: MatchTransferCandidateKey(OldCandidates, NewCandidates, OldPin);
		if (!Mapped.IsEmpty() && HasKey(Mapped) && !NewPins.Contains(Mapped))
		{
			NewPins.Add(Mapped);
		}
	}
	TransferPinnedKeys = MoveTemp(NewPins);
}

void ACosmPlayerController::RefreshTransferCandidates()
{
	COSM_ARCH_SCOPE_CAT(TEXT("RefreshTransferCandidates"), TEXT("Planner"));
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	TransferPlannerLastRefreshSec = World->GetTimeSeconds();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmFlightControlSubsystem* Flight = World->GetSubsystem<UCosmFlightControlSubsystem>();
	AVessel* Vessel = GetFlightVessel();
	auto MarkExistingStale = [this]()
	{
		for (FCosmTransferCandidate& Candidate : TransferCandidates)
		{
			Candidate.bStale = true;
		}
	};
	auto RecordFailure = [this, &MarkExistingStale](const FString& Message)
	{
		// Prediction/planning failure keeps the last valid candidate list visible
		// but marks it stale: it can still be inspected, never started.
		if (!TransferCandidates.IsEmpty())
		{
			MarkExistingStale();
		}
		else
		{
			TransferPlannerSelectedKey.Reset();
			TransferPlannerHoveredKey.Reset();
		}
		TransferPlannerError = Message;
		TransferPlannerLastPlanMs = 0.0;
		++TransferPlannerRevision;
	};
	if (!Orbit || !Vessel)
	{
		RecordFailure(TEXT("No controllable vessel"));
		return;
	}
	if (!TransferPlannerTarget.IsValid())
	{
		RecordFailure(TEXT("No target body selected"));
		return;
	}
	TArray<FCosmTransferCandidate> OldCandidates = TransferCandidates;
	TArray<FCosmTransferCandidate> NewCandidates;
	FString Error;
	const double StartSec = FPlatformTime::Seconds();
	const uint64 SourceStateVersion = Flight ? Flight->GetStateVersionFor(Vessel) : 0;
	const uint32 NextPlanVersion = FMath::Max(1u, TransferPlannerPlanVersion + 1u);
	bTransferPlannerRefreshing = true;
	const bool bOk = CosmTransferPlanner::GenerateTransferCandidates(
		*Orbit, *Vessel, TransferPlannerTarget, TransferSearchOptions, NewCandidates, &Error,
		SourceStateVersion, NextPlanVersion);
	bTransferPlannerRefreshing = false;
	TransferPlannerLastPlanMs = (FPlatformTime::Seconds() - StartSec) * 1000.0;
	++TransferPlannerRevision;
	if (!bOk)
	{
		const FString Message = Error.IsEmpty() ? FString(TEXT("No valid transfer candidates")) : Error;
		if (!TransferCandidates.IsEmpty())
		{
			MarkExistingStale();
		}
		else
		{
			TransferPlannerSelectedKey.Reset();
			TransferPlannerHoveredKey.Reset();
		}
		TransferPlannerError = Message;
		UE_LOG(LogTemp, Display,
			TEXT("CosmPlanner: solve failed target=%d kept=%d stale=1 in %.1f ms error=%s"),
			TransferPlannerTarget.Handle, TransferCandidates.Num(), TransferPlannerLastPlanMs, *TransferPlannerError);
		return;
	}
	TransferPlannerError.Reset();
	ReconcileTransferSelection(OldCandidates, NewCandidates);
	TransferCandidates = MoveTemp(NewCandidates);
	TransferPlannerPlanVersion = NextPlanVersion;
	SyncTransferPlannerSelection();
	UE_LOG(LogTemp, Verbose,
		TEXT("CosmPlanner: solved target=%d candidates=%d selected=%s plan=%u state=%llu in %.1f ms"),
		TransferPlannerTarget.Handle, TransferCandidates.Num(), *TransferPlannerSelectedKey,
		TransferPlannerPlanVersion, static_cast<unsigned long long>(SourceStateVersion),
		TransferPlannerLastPlanMs);
}

bool ACosmPlayerController::HasStaleTransferCandidates() const
{
	UWorld* World = GetWorld();
	AVessel* Vessel = GetFlightVessel();
	const UCosmFlightControlSubsystem* Flight = World ? World->GetSubsystem<UCosmFlightControlSubsystem>() : nullptr;
	const uint64 CurrentStateVersion = (Flight && Vessel) ? Flight->GetStateVersionFor(Vessel) : 0;
	for (const FCosmTransferCandidate& Candidate : TransferCandidates)
	{
		if (CosmTransferCandidates::IsStale(Candidate, CurrentStateVersion))
		{
			return true;
		}
	}
	return false;
}

bool ACosmPlayerController::UpdateTransferCandidateValidity()
{
	if (TransferCandidates.IsEmpty())
	{
		return false;
	}
	UWorld* World = GetWorld();
	AVessel* Vessel = GetFlightVessel();
	if (!World || !Vessel)
	{
		return false;
	}
	const UCosmFlightControlSubsystem* Flight = World->GetSubsystem<UCosmFlightControlSubsystem>();
	const uint64 CurrentStateVersion = Flight ? Flight->GetStateVersionFor(Vessel) : 0;
	bool bChanged = false;
	for (FCosmTransferCandidate& Candidate : TransferCandidates)
	{
		const bool bStale = CosmTransferCandidates::IsStale(Candidate, CurrentStateVersion);
		if (Candidate.bStale != bStale)
		{
			Candidate.bStale = bStale;
			bChanged = true;
		}
	}
	if (bChanged)
	{
		++TransferPlannerRevision;
	}
	return bChanged;
}

void ACosmPlayerController::TickTransferPlanner(float DeltaSeconds)
{
	(void)DeltaSeconds;
	if (!IsTransferPlannerOpen())
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	UpdateTransferCandidateValidity();
	const double RealNow = World->GetTimeSeconds();
	if (TransferPlannerLastRefreshSec < 0.0)
	{
		ReplanTransfer();
		return;
	}
	if (RealNow - TransferPlannerLastRefreshSec >= 0.75)
	{
		RefreshTransferCandidates();
	}
}

const FCosmTransferCandidate* ACosmPlayerController::FindTransferCandidate(const FString& Key) const
{
	if (Key.IsEmpty())
	{
		return nullptr;
	}
	return TransferCandidates.FindByPredicate(
		[&Key](const FCosmTransferCandidate& Candidate) { return Candidate.Key == Key; });
}

const FCosmTransferCandidate* ACosmPlayerController::GetSelectedTransferCandidate() const
{
	return FindTransferCandidate(TransferPlannerSelectedKey);
}

bool ACosmPlayerController::SelectTransferCandidate(const FString& Key)
{
	if (!FindTransferCandidate(Key))
	{
		return false;
	}
	if (TransferPlannerSelectedKey != Key)
	{
		TransferPlannerSelectedKey = Key;
		++TransferPlannerRevision;
		SyncTransferPlannerSelection();
	}
	return true;
}

void ACosmPlayerController::SetHoveredTransferCandidate(const FString& Key)
{
	const FString Effective = FindTransferCandidate(Key) ? Key : FString();
	if (TransferPlannerHoveredKey != Effective)
	{
		TransferPlannerHoveredKey = Effective;
	}
}

bool ACosmPlayerController::TogglePinTransferCandidate(const FString& Key)
{
	if (!FindTransferCandidate(Key))
	{
		return false;
	}
	const int32 Existing = TransferPinnedKeys.IndexOfByKey(Key);
	if (Existing != INDEX_NONE)
	{
		TransferPinnedKeys.RemoveAt(Existing);
		++TransferPlannerRevision;
		return true;
	}
	if (TransferPinnedKeys.Num() >= 2)
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: unpin one of the two pinned arcs first"), FColor(255, 200, 120));
		return false;
	}
	TransferPinnedKeys.Add(Key);
	++TransferPlannerRevision;
	return true;
}

bool ACosmPlayerController::IsTransferCandidatePinned(const FString& Key) const
{
	return !Key.IsEmpty() && TransferPinnedKeys.Contains(Key);
}

int32 ACosmPlayerController::GetTransferCandidatePinIndex(const FString& Key) const
{
	if (Key.IsEmpty())
	{
		return INDEX_NONE;
	}
	const int32 Index = TransferPinnedKeys.IndexOfByKey(Key);
	return Index >= 0 && Index < 2 ? Index : INDEX_NONE;
}

void ACosmPlayerController::SyncTransferPlannerSelection()
{
	UWorld* World = GetWorld();
	AVessel* Vessel = GetFlightVessel();
	if (!World || !Vessel)
	{
		return;
	}
	const FCosmTransferCandidate* Selected = GetSelectedTransferCandidate();
	if (!Selected || Selected->bStale || Selected->LegPlans.IsEmpty() || !Selected->LegPlans[0].bValid)
	{
		return;
	}
	FCosmVesselFlightState& State = GetFlightState();
	if (State.bAutoTransferActive || State.bNodeBurnActive)
	{
		return;
	}
	// Keep the single-plan consumers (map, HUD, [G] window warp, target
	// landing guard) aligned with the planner selection while the multi-arc
	// preview reads the candidate list directly.
	State.ActiveTransferPlan = Selected->LegPlans[0];
	State.ActiveRoute = Selected->Route;
	State.ActiveRouteStep = 0;
	State.bRouteLegEnroute = false;
	State.bRouteEscapeHold = false;
	State.RouteLegArrivalTimeSec = 0.0;
}

bool ACosmPlayerController::StartSelectedTransferCandidate()
{
	COSM_ARCH_SCOPE_CAT(TEXT("StartSelectedTransferCandidate"), TEXT("Planner"));
	if (!CanIssueFlightCommand())
	{
		return false;
	}
	if (IsAutoTransferActive())
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: an automatic transfer is already running - abort it first"), FColor::Orange);
		return false;
	}
	UpdateTransferCandidateValidity();
	UWorld* World = GetWorld();
	if (World && (HasStaleTransferCandidates()
		|| (TransferPlannerTarget.IsValid() && World->GetTimeSeconds() - TransferPlannerLastRefreshSec > 0.25)))
	{
		// Re-solve right before arming: either the flight state version moved on
		// or the selected departure epoch may be stale after an idle stretch.
		RefreshTransferCandidates();
		UpdateTransferCandidateValidity();
	}
	const FCosmTransferCandidate* Selected = GetSelectedTransferCandidate();
	if (!Selected)
	{
		CosmShowMessage(TransferPlannerError.IsEmpty()
			? FString(TEXT("TRANSFER PLANNER: select a candidate first"))
			: FString::Printf(TEXT("TRANSFER PLANNER: %s"), *TransferPlannerError), FColor::Orange);
		return false;
	}
	if (Selected->bStale)
	{
		CosmShowMessage(TransferPlannerError.IsEmpty()
			? FString(TEXT("TRANSFER PLANNER: candidate is stale - press REPLAN"))
			: FString::Printf(TEXT("TRANSFER PLANNER: %s - press REPLAN"), *TransferPlannerError), FColor::Orange);
		return false;
	}
	if (!Selected->bExecutable)
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: this capture variant is preview-only and not executable yet"), FColor::Orange);
		return false;
	}
	if (!Selected->IsFeasible())
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: this candidate exceeds the available delta-v budget"), FColor::Orange);
		return false;
	}
	AVessel* Vessel = GetFlightVessel();
	if (IsSurveying() || bEvaMode || bVabMode || !Vessel)
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: no controllable space vessel"), FColor::Orange);
		return false;
	}
	if (GetFlightState().bNodeBurnActive)
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: a maneuver burn is already active"), FColor::Orange);
		return false;
	}
	// Copy the candidate: the live refresh can reallocate the array.
	const FCosmTransferCandidate Candidate = *Selected;
	const FCosmBodyHandle Target = Candidate.Route.IsEmpty()
		? TransferPlannerTarget : Candidate.Route.Last().TargetBody;
	UCosmFlightControlSubsystem* Flight = GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
	if (!Flight)
	{
		return false;
	}
	NavigationVesselTarget.Reset();
	NavigationTarget = Target;
	Flight->SetWarpVessel(Vessel);
	Flight->StartAutoTransferCandidate(*Vessel, Target, Candidate);
	const FCosmVesselFlightState& After = Flight->ReadState(Vessel);
	const bool bStarted = After.bAutoTransferActive;
	if (bStarted)
	{
		CosmShowMessage(
			FString::Printf(TEXT("AUTO TRANSFER: flying planner window  T+%s  %s  %.2f km/s"),
				*CosmTransferPlanner::FormatDuration(FMath::Max(0.0, Candidate.TimeToWindowSec)),
				*Candidate.CaptureModeLabel, Candidate.TotalDeltaVMps / 1000.0),
			FColor(120, 235, 180));
		if (bMapMode && After.bAutoTransferBurn)
		{
			CloseMapMode();
		}
	}
	else if (!After.AutoTransferStatus.IsEmpty())
	{
		CosmShowMessage(FString::Printf(TEXT("AUTO TRANSFER: %s"), *After.AutoTransferStatus), FColor::Orange);
	}
	return bStarted;
}

void ACosmPlayerController::WarpToSelectedTransferWindow()
{
	COSM_ARCH_SCOPE_CAT(TEXT("WarpToSelectedTransferWindow"), TEXT("Planner"));
	if (!CanIssueFlightCommand())
	{
		return;
	}
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	AVessel* Vessel = GetFlightVessel();
	UpdateTransferCandidateValidity();
	if (World && HasStaleTransferCandidates())
	{
		RefreshTransferCandidates();
		UpdateTransferCandidateValidity();
	}
	const FCosmTransferCandidate* Selected = GetSelectedTransferCandidate();
	if (!Time || !Vessel || !Selected || Selected->bStale || Selected->LegPlans.IsEmpty() || !Selected->LegPlans[0].bValid)
	{
		CosmShowMessage(HasStaleTransferCandidates()
			? FString(TEXT("TRANSFER PLANNER: candidate is stale - press REPLAN"))
			: FString(TEXT("TRANSFER PLANNER: select an executable candidate first")), FColor::Orange);
		return;
	}
	if (IsAutoTransferActive() || GetFlightState().bNodeBurnActive)
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: a flight task already controls the ship - abort it first"), FColor::Orange);
		return;
	}
	if (!Vessel->IsOnRails())
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: window warp needs a stable rail orbit"), FColor::Orange);
		return;
	}
	const double DepartureSec = Selected->LegPlans[0].DepartureTimeSec;
	const double RemainingSec = DepartureSec - Time->GetUniverseTime();
	if (RemainingSec <= 1.0)
	{
		CosmShowMessage(TEXT("TRANSFER PLANNER: this window has already opened - replan or start now"), FColor::Orange);
		return;
	}
	SyncTransferPlannerSelection();
	BeginTargetWarp(*Time, *Vessel, DepartureSec, true);
	CosmShowMessage(
		FString::Printf(TEXT("WARPING TO TRANSFER WINDOW  T-%s  (%s)"),
			*CosmTransferPlanner::FormatDuration(RemainingSec), *Selected->CaptureModeLabel),
		FColor(210, 160, 255));
}

void ACosmPlayerController::SetPorkchopOptions(const CosmPorkchop::FOptions& Options)
{
	PorkchopOptions = Options;
	PorkchopOptions.DepartureSamples = FMath::Clamp(Options.DepartureSamples, 6, 64);
	PorkchopOptions.TofSamples = FMath::Clamp(Options.TofSamples, 4, 32);
	PorkchopOptions.DepartureSpanSec = FMath::Clamp(Options.DepartureSpanSec, 7.0 * 86400.0, 720.0 * 86400.0);
	PorkchopOptions.TofMinFactor = FMath::Clamp(Options.TofMinFactor, 0.25, 2.0);
	PorkchopOptions.TofMaxFactor = FMath::Clamp(
		FMath::Max(Options.TofMaxFactor, PorkchopOptions.TofMinFactor + 0.1), 0.4, 4.0);
	PorkchopOptions.MaxComputeMs = FMath::Clamp(Options.MaxComputeMs, 10.0, 5000.0);
	bPorkchopComputed = false;
	PorkchopGrid = CosmPorkchop::FGrid();
}

void ACosmPlayerController::ComputePorkchop()
{
	COSM_ARCH_SCOPE_CAT(TEXT("ComputePorkchop"), TEXT("Planner"));
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = GetFlightVessel();
	PorkchopGrid = CosmPorkchop::FGrid();
	PorkchopGrid.ObjectiveLabel = CosmPorkchop::DefaultObjectiveLabel();
	bPorkchopCancelRequested = false;
	if (!World || !Orbit || !Vessel || !TransferPlannerTarget.IsValid())
	{
		PorkchopGrid.Error = TEXT("PORKCHOP: open the planner on a valid target first");
		bPorkchopComputed = true;
		return;
	}
	PorkchopGrid = CosmPorkchop::Compute(*Orbit, *Vessel, TransferPlannerTarget, PorkchopOptions,
		[this]() { return bPorkchopCancelRequested; });
	bPorkchopComputed = true;
	UE_LOG(LogTemp, Display,
		TEXT("CosmPorkchop: target=%d valid=%d cells=%d/%d best=%.0f m/s depT+=%.0f tof=%.0f in %.1f ms%s%s"),
		TransferPlannerTarget.Handle, PorkchopGrid.bValid ? 1 : 0, PorkchopGrid.ValidCells, PorkchopGrid.ComputedCells,
		PorkchopGrid.BestTotalDeltaVMps, PorkchopGrid.BestDepartureSec - PorkchopGrid.NowSec, PorkchopGrid.BestTofSec,
		PorkchopGrid.ComputeMs, PorkchopGrid.bCancelled ? TEXT(" CANCELLED") : TEXT(""),
		PorkchopGrid.Error.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" error=%s"), *PorkchopGrid.Error));
}

void ACosmPlayerController::CosmExportPlan()
{
	FString Path;
	if (ExportPlanningReport(Path))
	{
		CosmShowMessage(FString::Printf(TEXT("PLAN EXPORT: %s"), *Path), FColor(120, 235, 180));
	}
	else
	{
		CosmShowMessage(TEXT("PLAN EXPORT failed (see log)"), FColor::Orange);
	}
}

bool ACosmPlayerController::ExportPlanningReport(FString& OutPath) const
{
	UWorld* World = GetWorld();
	const AVessel* Vessel = GetFlightVessel();
	const UWorld* ConstWorld = World;
	const UCosmFlightControlSubsystem* Flight = World ? World->GetSubsystem<UCosmFlightControlSubsystem>() : nullptr;
	const UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(this);
	FCosmVisualizationSnapshot Snap;
	if (Telemetry)
	{
		Snap = Telemetry->BuildSnapshot(*const_cast<ACosmPlayerController*>(this));
	}
	auto Esc = [](const FString& In)
	{
		FString Out = In;
		Out.ReplaceInline(TEXT("\\"), TEXT("\\\\"));
		Out.ReplaceInline(TEXT("\""), TEXT("\\\""));
		Out.ReplaceInline(TEXT("\r"), TEXT(" "));
		Out.ReplaceInline(TEXT("\n"), TEXT("\\n"));
		Out.ReplaceInline(TEXT("\t"), TEXT(" "));
		return Out;
	};
	const uint64 StateVersion = (Flight && Vessel) ? Flight->GetStateVersionFor(const_cast<AVessel*>(Vessel)) : 0;
	TArray<FString> L;
	auto KVString = [&L, &Esc](const TCHAR* Key, const FString& Value, const TCHAR* Indent, bool bComma = true)
	{
		L.Add(FString::Printf(TEXT("%s\"%s\": \"%s\"%s"), Indent, Key, *Esc(Value), bComma ? TEXT(",") : TEXT("")));
	};
	auto KVNumber = [&L](const TCHAR* Key, double Value, const TCHAR* Indent, bool bComma = true)
	{
		L.Add(FString::Printf(TEXT("%s\"%s\": %.6f%s"), Indent, Key, FMath::IsFinite(Value) ? Value : 0.0, bComma ? TEXT(",") : TEXT("")));
	};
	auto KVBool = [&L](const TCHAR* Key, bool bValue, const TCHAR* Indent, bool bComma = true)
	{
		L.Add(FString::Printf(TEXT("%s\"%s\": %s%s"), Indent, Key, bValue ? TEXT("true") : TEXT("false"), bComma ? TEXT(",") : TEXT("")));
	};
	L.Add(TEXT("{"));
	KVNumber(TEXT("schema"), 1.0, TEXT("  "));
	KVNumber(TEXT("contract_schema"), 1.0, TEXT("  "));
	KVString(TEXT("model_version"), CosmFlightContracts::ModelVersion(), TEXT("  "));
	KVNumber(TEXT("generated_unix"), static_cast<double>(FDateTime::UtcNow().ToUnixTimestamp()), TEXT("  "));
	KVString(TEXT("vessel"), Vessel ? Vessel->GetName() : FString(), TEXT("  "));
	KVString(TEXT("target"), GetTransferPlannerTargetName(), TEXT("  "));
	KVNumber(TEXT("state_version"), static_cast<double>(StateVersion), TEXT("  "));
	KVString(TEXT("vessel_summary"), GetTransferPlannerVesselSummary(), TEXT("  "));
	KVString(TEXT("route_summary"), GetTransferPlannerRouteSummary(), TEXT("  "));

	// Planning options.
	const FCosmTransferSearchOptions& Opt = GetTransferSearchOptions();
	L.Add(TEXT("  \"planning_options\": {"));
	KVNumber(TEXT("window_count"), Opt.WindowCount, TEXT("    "));
	KVNumber(TEXT("tof_samples"), Opt.TofSamples, TEXT("    "));
	KVNumber(TEXT("max_candidates"), Opt.MaxCandidates, TEXT("    "));
	KVNumber(TEXT("tof_min_factor"), Opt.TofMinFactor, TEXT("    "));
	KVNumber(TEXT("tof_max_factor"), Opt.TofMaxFactor, TEXT("    "));
	KVNumber(TEXT("target_altitude_m"), Opt.TargetAltitudeM, TEXT("    "));
	KVNumber(TEXT("budget_reserve_fraction"), Opt.BudgetReserveFraction, TEXT("    "));
	KVBool(TEXT("lambert_scan"), Opt.bIncludeLambert, TEXT("    "));
	KVBool(TEXT("long_way"), Opt.bIncludeLongWay, TEXT("    "));
	KVBool(TEXT("capture_variants"), Opt.bIncludeCaptureVariants, TEXT("    "));
	KVNumber(TEXT("last_solve_ms"), GetTransferPlannerLastPlanMs(), TEXT("    "));
	KVNumber(TEXT("plan_version"), static_cast<double>(GetTransferPlannerPlanVersion()), TEXT("    "));
	KVNumber(TEXT("objective_wait_weight_mps_per_hour"), 0.02, TEXT("    "));
	KVString(TEXT("objective_definition"), TEXT("score = total_dv_mps + 0.02 m/s per hour of launch wait; tie-break prefers circular arrivals"), TEXT("    "));
	KVBool(TEXT("stale"), HasStaleTransferCandidates(), TEXT("    "));
	KVString(TEXT("error"), GetTransferPlannerError(), TEXT("    "), false);
	L.Add(TEXT("  },"));

	// Candidates (comparison table export).
	const TArray<FCosmTransferCandidate>& Candidates = GetTransferCandidates();
	L.Add(TEXT("  \"candidates\": ["));
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		const FCosmTransferCandidate& C = Candidates[Index];
		L.Add(TEXT("    {"));
		KVString(TEXT("plan_id"), C.PlanId.IsEmpty() ? C.Key : C.PlanId, TEXT("      "));
		KVString(TEXT("key"), C.Key, TEXT("      "));
		KVNumber(TEXT("plan_version"), static_cast<double>(C.PlanVersion), TEXT("      "));
		KVNumber(TEXT("source_state_version"), static_cast<double>(C.SourceStateVersion), TEXT("      "));
		KVBool(TEXT("stale"), C.bStale, TEXT("      "));
		KVBool(TEXT("executable"), C.bExecutable, TEXT("      "));
		KVBool(TEXT("recommended"), C.bRecommended, TEXT("      "));
		KVString(TEXT("feasibility"), FString::FromInt(static_cast<int32>(C.Feasibility)), TEXT("      "));
		KVString(TEXT("kind"), FString::FromInt(static_cast<int32>(C.Kind)), TEXT("      "));
		KVString(TEXT("capture_mode"), FString::FromInt(static_cast<int32>(C.CaptureMode)), TEXT("      "));
		KVString(TEXT("capture_mode_label"), C.CaptureModeLabel, TEXT("      "));
		KVString(TEXT("source"), C.Source, TEXT("      "));
		KVString(TEXT("route_summary"), C.RouteSummary, TEXT("      "));
		KVNumber(TEXT("total_dv_mps"), C.TotalDeltaVMps, TEXT("      "));
		KVNumber(TEXT("departure_dv_mps"), C.DepartureDeltaVMps, TEXT("      "));
		KVNumber(TEXT("capture_dv_mps"), C.CaptureDeltaVMps, TEXT("      "));
		KVNumber(TEXT("circularize_dv_mps"), C.CircularizeDeltaVMps, TEXT("      "));
		KVNumber(TEXT("available_dv_mps"), C.AvailableDeltaVMps, TEXT("      "));
		KVNumber(TEXT("margin_fraction"), C.MarginFraction, TEXT("      "));
		KVNumber(TEXT("departure_sec"), C.DepartureTimeSec, TEXT("      "));
		KVNumber(TEXT("arrival_sec"), C.ArrivalTimeSec, TEXT("      "));
		KVNumber(TEXT("tof_sec"), C.TransferDurationSec, TEXT("      "));
		KVNumber(TEXT("arrival_pe_m"), C.ArrivalPeriapsisM, TEXT("      "));
		KVNumber(TEXT("arrival_ap_m"), C.ArrivalApoapsisM, TEXT("      "));
		KVNumber(TEXT("arrival_ecc"), C.ArrivalEccentricity, TEXT("      "));
		KVNumber(TEXT("burn_count"), C.BurnCount, TEXT("      "));
		KVString(TEXT("tags"), FString::Join(C.Tags, TEXT(",")), TEXT("      "));
		KVString(TEXT("warnings"), FString::Join(C.Warnings, TEXT(" | ")), TEXT("      "), false);
		L.Add(Index + 1 < Candidates.Num() ? TEXT("    },") : TEXT("    }"));
	}
	L.Add(TEXT("  ],"));

	// Uncertainty (from the live snapshot's Monte Carlo summary).
	L.Add(TEXT("  \"uncertainty\": {"));
	KVBool(TEXT("enabled"), Snap.Uncertainty.bEnabled, TEXT("    "));
	KVNumber(TEXT("sample_count"), Snap.Uncertainty.SampleCount, TEXT("    "));
	KVNumber(TEXT("confidence_level"), Snap.Uncertainty.ConfidenceLevel, TEXT("    "));
	KVNumber(TEXT("seed"), Snap.Uncertainty.Seed, TEXT("    "));
	KVNumber(TEXT("horizon_sec"), Snap.Uncertainty.HorizonSec, TEXT("    "));
	KVNumber(TEXT("position_sigma_m"), Snap.Uncertainty.PositionSigmaM, TEXT("    "));
	KVNumber(TEXT("velocity_sigma_mps"), Snap.Uncertainty.VelocitySigmaMps, TEXT("    "));
	KVNumber(TEXT("envelope_radius_m"), Snap.Uncertainty.EnvelopeRadiusM.IsEmpty() ? 0.0 : Snap.Uncertainty.EnvelopeRadiusM.Last().Y, TEXT("    "));
	KVString(TEXT("method"), Snap.Uncertainty.Method, TEXT("    "));
	KVString(TEXT("model_assumption"), Snap.Uncertainty.ModelAssumption, TEXT("    "), false);
	L.Add(TEXT("  },"));

	// Execution report (plan vs actual deviations / event log).
	L.Add(TEXT("  \"execution\": {"));
	KVBool(TEXT("has_report"), Snap.bHasExecution, TEXT("    "));
	KVString(TEXT("task_id"), Snap.Execution.TaskId, TEXT("    "));
	KVNumber(TEXT("plan_version"), Snap.Execution.PlanVersion, TEXT("    "));
	KVString(TEXT("state"), CosmFlightContracts::TaskStateName(Snap.Execution.ExecutionState), TEXT("    "));
	KVNumber(TEXT("current_step"), Snap.Execution.CurrentStep, TEXT("    "));
	KVNumber(TEXT("actual_state_version"), static_cast<double>(Snap.Execution.ActualStateVersion), TEXT("    "));
	KVString(TEXT("commanded_control"), Snap.Execution.CommandedControl, TEXT("    "));
	KVString(TEXT("constraint_status"), Snap.Execution.ConstraintStatus, TEXT("    "));
	L.Add(TEXT("    \"deviations\": ["));
	for (int32 Index = 0; Index < Snap.Execution.Deviations.Num(); ++Index)
	{
		const FCosmExecutionDeviation& D = Snap.Execution.Deviations[Index];
		L.Add(TEXT("      {"));
		KVString(TEXT("id"), D.Id, TEXT("        "));
		KVNumber(TEXT("planned"), D.Planned, TEXT("        "));
		KVNumber(TEXT("actual"), D.Actual, TEXT("        "));
		KVString(TEXT("unit"), D.Unit, TEXT("        "));
		KVNumber(TEXT("epoch_sec"), D.EpochSec, TEXT("        "), false);
		L.Add(Index + 1 < Snap.Execution.Deviations.Num() ? TEXT("      },") : TEXT("      }"));
	}
	L.Add(TEXT("    ],"));
	L.Add(TEXT("    \"events\": ["));
	for (int32 Index = 0; Index < Snap.Execution.EventLog.Num(); ++Index)
	{
		const FCosmExecutionEvent& E = Snap.Execution.EventLog[Index];
		L.Add(TEXT("      {"));
		KVNumber(TEXT("epoch_sec"), E.EpochSec, TEXT("        "));
		KVString(TEXT("kind"), E.Kind, TEXT("        "));
		KVString(TEXT("text"), E.Text, TEXT("        "));
		KVBool(TEXT("warning"), E.bWarning, TEXT("        "), false);
		L.Add(Index + 1 < Snap.Execution.EventLog.Num() ? TEXT("      },") : TEXT("      }"));
	}
	L.Add(TEXT("    ]"));
	L.Add(TEXT("  },"));

	// Porkchop summary.
	const CosmPorkchop::FGrid& Pork = GetPorkchopGrid();
	L.Add(TEXT("  \"porkchop\": {"));
	KVBool(TEXT("computed"), IsPorkchopComputed(), TEXT("    "));
	KVBool(TEXT("valid"), Pork.bValid, TEXT("    "));
	KVBool(TEXT("cancelled"), Pork.bCancelled, TEXT("    "));
	KVString(TEXT("error"), Pork.Error, TEXT("    "));
	KVString(TEXT("objective"), Pork.ObjectiveLabel, TEXT("    "));
	KVString(TEXT("model_assumption"), Pork.ModelAssumption, TEXT("    "));
	KVNumber(TEXT("departure_samples"), Pork.DepartureSamples, TEXT("    "));
	KVNumber(TEXT("tof_samples"), Pork.TofSamples, TEXT("    "));
	KVNumber(TEXT("computed_cells"), Pork.ComputedCells, TEXT("    "));
	KVNumber(TEXT("valid_cells"), Pork.ValidCells, TEXT("    "));
	KVNumber(TEXT("compute_ms"), Pork.ComputeMs, TEXT("    "));
	KVNumber(TEXT("best_total_dv_mps"), Pork.BestTotalDeltaVMps, TEXT("    "));
	KVNumber(TEXT("best_departure_sec"), Pork.BestDepartureSec, TEXT("    "));
	KVNumber(TEXT("best_arrival_sec"), Pork.BestArrivalSec, TEXT("    "));
	KVNumber(TEXT("best_tof_sec"), Pork.BestTofSec, TEXT("    "), false);
	L.Add(TEXT("  },"));

	// Decision explanation lines.
	L.Add(TEXT("  \"explanation\": ["));
	for (int32 Index = 0; Index < Snap.Nav.Explanation.Num(); ++Index)
	{
		L.Add(FString::Printf(TEXT("    \"%s\"%s"), *Esc(Snap.Nav.Explanation[Index]),
			Index + 1 < Snap.Nav.Explanation.Num() ? TEXT(",") : TEXT("")));
	}
	L.Add(TEXT("  ],"));
	KVString(TEXT("model_note"), TEXT("Planning export for external analysis; timestamps are universe seconds unless noted. SI units."), TEXT("  "), false);
	L.Add(TEXT("}"));

	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Telemetry") / TEXT("Plans"));
	IFileManager::Get().MakeDirectory(*Dir, true);
	const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
	OutPath = Dir / FString::Printf(TEXT("plan-%s-%s.json"), *Stamp, *FGuid::NewGuid().ToString().Left(6));
	const bool bSaved = FFileHelper::SaveStringToFile(FString::Join(L, TEXT("\n")) + TEXT("\n"), *OutPath,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	if (!bSaved)
	{
		UE_LOG(LogTemp, Warning, TEXT("CosmPlanExport: failed to write %s"), *OutPath);
		OutPath.Reset();
	}
	(void)ConstWorld;
	UE_LOG(LogTemp, Display, TEXT("CosmPlanExport: %s candidates=%d state=%llu porkchop=%d"),
		bSaved ? *OutPath : TEXT("FAILED"), Candidates.Num(), static_cast<unsigned long long>(StateVersion), IsPorkchopComputed() ? 1 : 0);
	return bSaved;
}

FString ACosmPlayerController::GetTransferPlannerTargetName() const
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	FCosmBodyInfo Info;
	if (Orbit && TransferPlannerTarget.IsValid() && Orbit->GetBodyInfo(TransferPlannerTarget, Info))
	{
		return Info.Name.ToString();
	}
	if (!TransferCandidates.IsEmpty() && !TransferCandidates[0].LegPlans.IsEmpty())
	{
		return TransferCandidates[0].LegPlans[0].TargetName;
	}
	return FString(TEXT("none"));
}

FString ACosmPlayerController::GetTransferPlannerRouteSummary() const
{
	if (const FCosmTransferCandidate* Selected = GetSelectedTransferCandidate())
	{
		return Selected->RouteSummary;
	}
	if (!TransferCandidates.IsEmpty())
	{
		return TransferCandidates[0].RouteSummary;
	}
	return FString();
}

FString ACosmPlayerController::GetTransferPlannerVesselSummary() const
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	const AVessel* Vessel = GetFlightVessel();
	if (!Orbit || !Vessel)
	{
		return FString(TEXT("No controllable vessel"));
	}
	const double Now = Time ? Time->GetUniverseTime() : Vessel->GetStateUniverseTimeSec();
	const FCosmBodyHandle SoiHandle = Orbit->FindSOIBodyAtTime(Vessel->GetUniversePosMeters(), Now);
	FCosmBodyInfo Soi;
	FString SoiName = TEXT("?");
	if (Orbit->GetBodyInfo(SoiHandle, Soi))
	{
		SoiName = Soi.Name.ToString();
	}
	FString OrbitText = TEXT("no parking orbit");
	FOrbitalElements Elements;
	FCosmBodyHandle Parent;
	if (Vessel->GetOrbitElements(Elements, Parent) && Elements.SemiMajorAxisM > 0.0
		&& Elements.Eccentricity < 1.0 && Soi.SurfaceRadiusM > 0.0)
	{
		const double PeKm = (Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) - Soi.SurfaceRadiusM) / 1000.0;
		const double ApKm = (Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity) - Soi.SurfaceRadiusM) / 1000.0;
		OrbitText = FString::Printf(TEXT("orbit %.0f x %.0f km e %.3f"), PeKm, ApKm, Elements.Eccentricity);
	}
	const double FuelKg = Vessel->GetTotalActiveFuelKg();
	const double WetKg = Vessel->GetWetMassKg();
	const double DryKg = WetKg - FuelKg;
	const double IspSec = Vessel->IspSec > 1.0 ? Vessel->IspSec : 300.0;
	const double AvailableDv = (FuelKg > 0.0 && DryKg > 1.0)
		? IspSec * 9.80665 * FMath::Loge(WetKg / DryKg) : 0.0;
	return FString::Printf(TEXT("%s  |  SOI %s  |  %s  |  dV %.2f km/s"),
		*Vessel->GetName(), *SoiName, *OrbitText, AvailableDv / 1000.0);
}

FString ACosmPlayerController::GetTransferPlannerTrackDetail() const
{
	const FCosmVesselFlightState& State = GetFlightState();
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	const FCosmBodyHandle TargetHandle = State.bAutoTransferActive ? State.AutoTransferTarget : TransferPlannerTarget;
	FCosmBodyInfo TargetInfo;
	FString TargetName = TEXT("none");
	if (Orbit && TargetHandle.IsValid() && Orbit->GetBodyInfo(TargetHandle, TargetInfo))
	{
		TargetName = TargetInfo.Name.ToString();
	}
	TArray<FString> Lines;
	if (!State.bAutoTransferActive)
	{
		Lines.Add(FString::Printf(TEXT("No active automatic transfer.  Target: %s"), *TargetName));
		Lines.Add(TEXT("Select an executable candidate on the PLAN tab and press START TRANSFER, or press [7] to fly the recommendation."));
		if (const FCosmTransferCandidate* Selected = GetSelectedTransferCandidate())
		{
			Lines.Add(FString::Printf(TEXT("Selection: %s"), *Selected->Summary));
		}
		return FString::Join(Lines, TEXT("\n"));
	}
	const double Now = Time ? Time->GetUniverseTime() : 0.0;
	Lines.Add(FString::Printf(TEXT("Target: %s   |   phase %d   |   leg %d/%d   |   %s"),
		*TargetName, State.AutoTransferPhase, State.ActiveRouteStep + 1,
		FMath::Max(1, State.ActiveRoute.Num()), *GetRouteSummary()));
	const FString NodeText = State.ActiveManeuverNode.bValid
		? FString::Printf(TEXT("dV %.0f m/s at T+%s"), State.ActiveManeuverNode.DeltaVMps.Size(),
			*CosmTransferPlanner::FormatDuration(FMath::Max(0.0, State.ActiveManeuverNode.NodeTimeSec - Now)))
		: FString(TEXT("none"));
	Lines.Add(FString::Printf(TEXT("Burn: %s   |   warp-to-target: %s   |   node: %s"),
		State.bNodeBurnActive ? TEXT("ACTIVE") : (State.bNodeBurnWaiting ? TEXT("ARMED / WAITING") : TEXT("off")),
		State.bWarpToTargetActive ? TEXT("engaged") : TEXT("off"), *NodeText));
	if (State.ActiveTransferPlan.bValid)
	{
		Lines.Add(FString::Printf(TEXT("Window: departs T+%s   |   arrives T+%s   |   flight %s   |   plan dV %.2f km/s"),
			*CosmTransferPlanner::FormatDuration(FMath::Max(0.0, State.ActiveTransferPlan.DepartureTimeSec - Now)),
			*CosmTransferPlanner::FormatDuration(FMath::Max(0.0, State.ActiveTransferPlan.ArrivalTimeSec - Now)),
			*CosmTransferPlanner::FormatDuration(State.ActiveTransferPlan.TransferDurationSec),
			State.ActiveTransferPlan.DeltaVMps / 1000.0));
	}
	Lines.Add(State.AutoSelectedCandidateKey.IsEmpty()
		? FString(TEXT("Window source: automatic scan (no planner candidate selected at start)"))
		: FString::Printf(TEXT("Window source: planner selection [%s]"), *State.AutoSelectedCandidateKey));
	if (State.bNodeBurnWaiting && State.NodeBurnIgnitionTime > Now)
	{
		Lines.Add(FString::Printf(TEXT("Next ignition: T-%s"),
			*CosmTransferPlanner::FormatDuration(State.NodeBurnIgnitionTime - Now)));
	}
	if (State.bAutoUseSelectedCandidate)
	{
		Lines.Add(TEXT("First leg is locked to the selected planner window; later legs are re-planned automatically on arrival."));
	}
	return FString::Join(Lines, TEXT("\n"));
}

float ACosmPlayerController::GetTransferPlannerTrackProgress() const
{
	const FCosmVesselFlightState& State = GetFlightState();
	if (!State.bAutoTransferActive || !State.ActiveTransferPlan.bValid)
	{
		return 0.0f;
	}
	const UWorld* World = GetWorld();
	const UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	const double Now = Time ? Time->GetUniverseTime() : 0.0;
	const double Departure = State.ActiveTransferPlan.DepartureTimeSec;
	const double Arrival = State.ActiveTransferPlan.ArrivalTimeSec;
	if (Arrival <= Departure)
	{
		return 0.0f;
	}
	if (Now <= Departure)
	{
		return 0.015f;
	}
	return static_cast<float>(FMath::Clamp((Now - Departure) / (Arrival - Departure), 0.0, 1.0));
}

void ACosmPlayerController::MissionMoonTransfer()
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("MissionMoonTransfer"), TEXT("Mission"));
	if (IsSurveying())
	{
		CosmShowMessage(
			TEXT("Launch from the pad first: [1] is the space-flight lunar transfer"),
			FColor::Orange);
		return;
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (!Orbit || !Time || !Vessel)
	{
		CosmShowMessage(TEXT("Possess a space vessel first (V)"), FColor::Orange);
		return;
	}

	const FCosmBodyHandle CurrentHandle =
		Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	FCosmBodyInfo Current;
	if (!Orbit->GetBodyInfo(CurrentHandle, Current))
	{
		return;
	}
	if (Current.Name.ToString().Equals(TEXT("Dustmoon"), ESearchCase::IgnoreCase))
	{
		CosmShowMessage(
			TEXT("Already in Dustmoon SOI - press [2] to capture"),
			FColor::Orange);
		return;
	}
	if (!Current.Name.ToString().Equals(TEXT("Foundry-1"), ESearchCase::IgnoreCase))
	{
		CosmShowMessage(
			TEXT("Lunar transfer starts from Foundry-1 orbit"),
			FColor::Orange);
		return;
	}

	if (!Vessel->IsOnRails())
	{
		CosmShowMessage(
			TEXT("Reach a stable orbit above the atmosphere first (Z for rails)"),
			FColor::Orange);
		return;
	}
	FOrbitalElements Elements;
	FCosmBodyHandle Parent;
	if (!Vessel->GetOrbitElements(Elements, Parent)
		|| Parent != CurrentHandle
		|| Elements.SemiMajorAxisM <= 0.0)
	{
		CosmShowMessage(TEXT("No stable parking orbit for the transfer"), FColor::Orange);
		return;
	}
	if (Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity)
		< Current.SurfaceRadiusM + Current.AtmosphereTopM + 5000.0)
	{
		CosmShowMessage(
			TEXT("Parking periapsis is inside the atmosphere - circularize higher"),
			FColor::Orange);
		return;
	}

	FCosmBodyInfo Moon;
	bool bFoundMoon = false;
	TArray<FCosmBodyInfo> All;
	Orbit->GetAllBodies(All);
	for (const FCosmBodyInfo& Body : All)
	{
		if (Body.Name.ToString().Equals(TEXT("Dustmoon"), ESearchCase::IgnoreCase))
		{
			Moon = Body;
			bFoundMoon = true;
			break;
		}
	}
	if (!bFoundMoon || Moon.GM <= 0.0)
	{
		CosmShowMessage(TEXT("Dustmoon not found in this system"), FColor::Red);
		return;
	}

	FCosmTransferPlan Plan;
	if (!BuildTransferPlan(Moon.Handle, Plan) || !Plan.bValid
		|| !Plan.bLocalMoonTransfer)
	{
		CosmShowMessage(TEXT("Could not build the lunar transfer plan"), FColor::Orange);
		return;
	}
	GetFlightState().ActiveTransferPlan = Plan;

	// Build the real maneuver node at the phase window. The node's delta-v is
	// the difference between the plan's departure velocity and the current
	// parking orbit, so the assisted burn timing is the same Tsiolkovsky burn
	// the AUTO BURN panel uses.
	ClearManeuverNode();
	if (!RebuildManeuverNode(Plan.DepartureTimeSec))
	{
		CosmShowMessage(
			TEXT("Could not place a node at the departure window"),
			FColor::Orange);
		return;
	}

	// The Hohmann plan arrives at the moon's centre (an impact trajectory).
	// Tune the same departure node numerically until the patched-conic flyby
	// has a safe periapsis. The search only changes node delta-v; the vessel
	// still flies the burn and coast on rails.
	const double TargetPeM = Moon.SurfaceRadiusM + 120000.0;
	double DesignedPeM = 0.0;
	if (!DesignLunarDepartureNode(Plan, Moon, TargetPeM, DesignedPeM))
	{
		CosmShowMessage(
			TEXT("Lunar targeting failed: no node found with a safe periapsis"),
			FColor::Orange);
		return;
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmMission: lunar departure node tuned to Pe=%.0f km (target %.0f km)"),
		DesignedPeM / 1000.0, TargetPeM / 1000.0);

	double BurnSec = 0.0;
	double LeadSec = 0.0;
	if (!GetNodeBurnTiming(BurnSec, LeadSec))
	{
		CosmShowMessage(
			TEXT("No active engine for the departure burn"),
			FColor::Orange);
		return;
	}

	GetFlightState().bMissionMoonEnroute = true;
	GetFlightState().bMissionMoonApproachReady = false;
	GetFlightState().bMissionMoonWarpEngaged = false;
	GetFlightState().bMissionMoonApproachAnnounced = false;
	GetFlightState().MoonMissionPhase = 1;
	GetFlightState().MoonMissionPhaseStartSec = Time->GetUniverseTime();
	GetFlightState().MoonMissionTargetPeM = TargetPeM;
	GetFlightState().bMoonCaptureNodeCreated = false;
	GetFlightState().MoonSoiEntrySec = -1.0;

	CosmShowMessage(
		FString::Printf(
			TEXT("MOON TRANSFER: node T-%s  dV %.0f m/s  burn %.1fs  target Pe %.0f km  AUTO BURN"),
			*CosmTransferPlanner::FormatDuration(FMath::Max(GetFlightState().ActiveManeuverNode.NodeTimeSec
				- Time->GetUniverseTime(), 0.0)),
			GetFlightState().ActiveManeuverNode.DeltaVMps.Size(), BurnSec,
			TargetPeM / 1000.0 - Moon.SurfaceRadiusM / 1000.0),
		FColor(120, 235, 180));
	UE_LOG(LogTemp, Display,
		TEXT("CosmMission: lunar departure node dV=%.1f m/s at %.0f s (burn %.1f s) targetPe=%.0f km"),
		GetFlightState().ActiveManeuverNode.DeltaVMps.Size(),
		GetFlightState().ActiveManeuverNode.NodeTimeSec, BurnSec,
		TargetPeM / 1000.0);
	StartNodeBurnNode(GetFlightState().ActiveManeuverNode, true, true, {});
}

bool ACosmPlayerController::MissionCreateEarthCaptureNode()
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (!Orbit || !Time || !Vessel || !Vessel->IsOnRails())
	{
		return false;
	}

	FOrbitalElements Elements;
	FCosmBodyHandle Parent;
	if (!Vessel->GetOrbitElements(Elements, Parent))
	{
		return false;
	}
	FCosmBodyInfo ParentInfo;
	if (!Orbit->GetBodyInfo(Parent, ParentInfo)
		|| !ParentInfo.Name.ToString().Equals(
			TEXT("Foundry-1"), ESearchCase::IgnoreCase)
		|| ParentInfo.GM <= 0.0)
	{
		return false;
	}

	const double Mu = ParentInfo.GM;
	const double A = Elements.SemiMajorAxisM;
	const double E = Elements.Eccentricity;
	if (A <= 0.0 || E >= 1.0)
	{
		return false;
	}
	const double PeR = A * (1.0 - E);
	if (PeR <= ParentInfo.SurfaceRadiusM)
	{
		return false;
	}
	CosmKepler::FOrbitalState State;
	if (!CosmKepler::SolveState(
		Elements, Mu, Time->GetUniverseTime(), State))
	{
		return false;
	}
	const double ToPe = MissionTimeToPeriapsis(
		State.PosM, State.VelMps, Mu, A, E);
	const double VPe = FMath::Sqrt(Mu * (1.0 + E) / PeR);
	const double VCirc = FMath::Sqrt(Mu / PeR);
	const double Dv = VCirc - VPe;
	if (FMath::Abs(Dv) < 1.0)
	{
		CosmShowMessage(TEXT("Already circular at periapsis"), FColor::Green);
		return false;
	}

	GetFlightState().ActiveManeuverNode = FCosmManeuverNode();
	if (!RebuildManeuverNode(Time->GetUniverseTime() + ToPe))
	{
		return false;
	}
	GetFlightState().ActiveManeuverNode.ProgradeMps = Dv;
	GetFlightState().ActiveManeuverNode.NormalMps = 0.0;
	GetFlightState().ActiveManeuverNode.RadialMps = 0.0;
	if (!RebuildManeuverNode(GetFlightState().ActiveManeuverNode.NodeTimeSec))
	{
		return false;
	}
	CosmShowMessage(
		FString::Printf(
			TEXT("CAPTURE NODE: T-%s  retrograde %.0f m/s  at %.0f km"),
			*CosmTransferPlanner::FormatDuration(GetFlightState().ActiveManeuverNode.NodeTimeSec
				- Time->GetUniverseTime()),
			FMath::Abs(Dv), (PeR - ParentInfo.SurfaceRadiusM) / 1000.0),
		FColor(120, 235, 180));
	UE_LOG(LogTemp, Display,
		TEXT("CosmMission: Foundry-1 capture node T-%.0f s dV=%.0f m/s Pe=%.0f km"),
		GetFlightState().ActiveManeuverNode.NodeTimeSec - Time->GetUniverseTime(),
		Dv, (PeR - ParentInfo.SurfaceRadiusM) / 1000.0);
	return true;
}

void ACosmPlayerController::MissionCaptureCurrent()
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("MissionCaptureCurrent"), TEXT("Mission"));
	if (IsSurveying())
	{
		CosmShowMessage(TEXT("Capture is a space-flight operation"), FColor::Orange);
		return;
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (!Orbit || !Time || !Vessel)
	{
		CosmShowMessage(TEXT("Possess a space vessel first (V)"), FColor::Orange);
		return;
	}

	const FCosmBodyHandle CurrentHandle =
		Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	FCosmBodyInfo Current;
	if (!Orbit->GetBodyInfo(CurrentHandle, Current) || Current.GM <= 0.0)
	{
		return;
	}

	if (Current.Name.ToString().Equals(TEXT("Dustmoon"), ESearchCase::IgnoreCase))
	{
		FString CaptureMessage;
		if (!CreateLunarCaptureNode(Current, CaptureMessage))
		{
			CosmShowMessage(CaptureMessage, FColor::Orange);
			return;
		}
		Time->SetWarpIndex(0);
		GetFlightState().bMissionMoonApproachReady = false;
		GetFlightState().bMissionMoonEnroute = false;
		GetFlightState().MoonMissionPhase = 3;
		GetFlightState().MoonMissionPhaseStartSec = Time->GetUniverseTime();
		GetFlightState().bMoonCaptureNodeCreated = true;
		CosmShowMessage(CaptureMessage, FColor(120, 235, 180));
		UE_LOG(LogTemp, Display,
			TEXT("CosmMission: [2] created node-only lunar capture"));
		StartNodeBurn(true);
		return;
	}

	if (Current.Name.ToString().Equals(TEXT("Foundry-1"), ESearchCase::IgnoreCase))
	{
		if (GetFlightState().ActiveManeuverNode.bValid)
		{
			CosmShowMessage(
				TEXT("STARTING FOUNDRY-1 CAPTURE BURN"), FColor(120, 235, 180));
			StartNodeBurn(true);
			return;
		}
		if (MissionCreateEarthCaptureNode())
		{
			CosmShowMessage(
				TEXT("STARTING FOUNDRY-1 CAPTURE BURN"), FColor(120, 235, 180));
			StartNodeBurn(true);
			return;
		}
		CosmShowMessage(
			TEXT("No periapsis capture node; reach a bound Foundry-1 transfer"),
			FColor::Orange);
		return;
	}
	CosmShowMessage(TEXT("No capture target in this SOI"), FColor::Orange);
}

void ACosmPlayerController::MissionReturnHome()
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("MissionReturnHome"), TEXT("Mission"));
	AVessel* Ship = GetFlightVessel();
	if (IsSurveying() || !Ship)
	{
		CosmShowMessage(TEXT("Select a vessel in Dustmoon orbit to return"), FColor::Orange);
		return;
	}
	const auto* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	FCosmBodyInfo Moon, Home;
	if (!Orbit->GetBodyInfo(Ship->GetVelocityReferenceBody(), Moon) || Moon.Name != TEXT("Dustmoon")
		|| !Orbit->GetBodyInfo(Moon.ParentHandle, Home) || Home.Name != TEXT("Foundry-1"))
	{
		CosmShowMessage(TEXT("Return transfer starts in Dustmoon orbit"), FColor::Orange);
		return;
	}
	auto* Control = GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
	const auto& Program = Control->ReadState(Ship);
	if (Program.OwnsFlightControls() || Program.ActiveManeuverNode.bValid || Ship->IsDocked() || !Ship->CanOperateAfterDamage())
	{
		CosmShowMessage(TEXT("Return needs a free flight plan and an intact, undocked ship"), FColor::Orange);
		return;
	}
	StartAutoTransferTo(Home.Handle);
	if (Control->ReadState(Ship).bAutoTransferActive) { SetNavigationTarget(Home.Handle); }
}

void ACosmPlayerController::UpdateMissionFlow(float DeltaSeconds)
{
	(void)DeltaSeconds;
	if (IsSurveying() || GetFlightState().MoonMissionPhase == 0)
	{
		return;
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (!Orbit || !Time || !Vessel)
	{
		return;
	}

	FCosmBodyInfo Moon;
	bool bFoundMoon = false;
	TArray<FCosmBodyInfo> All;
	Orbit->GetAllBodies(All);
	for (const FCosmBodyInfo& Body : All)
	{
		if (Body.Name.ToString().Equals(TEXT("Dustmoon"), ESearchCase::IgnoreCase))
		{
			Moon = Body;
			bFoundMoon = true;
			break;
		}
	}
	if (!bFoundMoon)
	{
		return;
	}

	const double Now = Time->GetUniverseTime();
	const FVector Pos = Vessel->GetUniversePosMeters();
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(Pos);

	// Phase 1: the departure node is burning (or waiting for its ignition
	// warp). The node executor owns time warp and throttle here.
	if (GetFlightState().MoonMissionPhase == 1)
	{
		if (GetFlightState().bNodeBurnActive)
		{
			return;
		}
		if (GetFlightState().ActiveManeuverNode.bValid)
		{
			// The node still exists but no burn is active. If the executor
			// could not start (no engine, below rails) stop cleanly instead of
			// leaving the mission half-armed.
			if (!GetFlightState().bWarpToTargetActive && Now - GetFlightState().MoonMissionPhaseStartSec > 300.0)
			{
				CosmShowMessage(
					TEXT("Lunar departure burn did not start; mission paused"),
					FColor::Orange);
				GetFlightState().MoonMissionPhase = 0;
				GetFlightState().bMissionMoonEnroute = false;
			}
			return;
		}
		GetFlightState().MoonMissionPhase = 2;
		GetFlightState().MoonMissionPhaseStartSec = Now;
		GetFlightState().bMissionMoonApproachReady = false;
		GetFlightState().bMissionMoonEnroute = true;
		GetFlightState().bMissionMoonWarpEngaged = false;
		GetFlightState().bMissionMoonApproachAnnounced = false;
		CosmShowMessage(
			TEXT("MOON TRANSFER COAST: departure burn complete, waiting for rails"),
			FColor(120, 235, 180));
		UE_LOG(LogTemp, Display,
			TEXT("CosmMission: departure burn complete, entering transfer coast"));
		return;
	}

	// Phase 2: coast on the analytic conic until the moon SOI is entered.
	if (GetFlightState().MoonMissionPhase == 2)
	{
		if (Soi == Moon.Handle)
		{
			Time->SetWarpIndex(0);
			if (GetFlightState().bWarpToTargetActive)
			{
				CancelTargetWarp(false);
			}
			if (GetFlightState().MoonSoiEntrySec < 0.0)
			{
				GetFlightState().MoonSoiEntrySec = Now;
			}
			FString CaptureMessage;
			if (!CreateLunarCaptureNode(Moon, CaptureMessage))
			{
				// The SOI switch is owned by the vessel's rail tick. The
				// controller can observe Soi == Moon one tick before
				// GetOrbitElements has re-rooted RailsParent. Wait a few
				// seconds and retry instead of aborting the mission.
				if (Now - GetFlightState().MoonSoiEntrySec < 15.0)
				{
					return;
				}
				CosmShowMessage(CaptureMessage, FColor::Orange);
				UE_LOG(LogTemp, Warning,
					TEXT("CosmMission: lunar capture node failed: %s"),
					*CaptureMessage);
				GetFlightState().MoonMissionPhase = 0;
				GetFlightState().bMissionMoonEnroute = false;
				return;
			}
			GetFlightState().bMoonCaptureNodeCreated = true;
			GetFlightState().MoonMissionPhase = 3;
			GetFlightState().MoonMissionPhaseStartSec = Now;
			GetFlightState().bMissionMoonEnroute = false;
			GetFlightState().bMissionMoonWarpEngaged = false;
			CosmShowMessage(CaptureMessage, FColor(120, 235, 180));
			StartNodeBurn(true, ECosmFlightCommandSource::LunarMission);
			return;
		}

		if (!Vessel->IsOnRails())
		{
			FCosmBodyInfo SoiInfo;
			if (Orbit->GetBodyInfo(Soi, SoiInfo) && SoiInfo.GM > 0.0)
			{
				const double AltM = FVector::Dist(Pos, SoiInfo.UniPosM)
					- SoiInfo.SurfaceRadiusM;
				if (AltM > SoiInfo.AtmosphereTopM + 12000.0)
				{
					Vessel->ToggleManual();
				}
			}
		}
		if (Vessel->IsOnRails() && !GetFlightState().bMissionMoonWarpEngaged)
		{
			GetFlightState().bMissionMoonWarpEngaged = true;
			Time->SetWarpIndex(6); // x1000; proximity safety cap still applies
			CosmShowMessage(
				TEXT("MOON TRANSFER COAST: warp x1000 (safe cap applies)"),
				FColor(120, 235, 180));
			UE_LOG(LogTemp, Display,
				TEXT("CosmMission: transfer coast warp x1000 engaged"));
		}
		return;
	}

	// Phase 3: the capture node is waiting/burning inside the moon SOI.
	if (GetFlightState().MoonMissionPhase == 3)
	{
		if (GetFlightState().bNodeBurnActive)
		{
			return;
		}
		if (GetFlightState().ActiveManeuverNode.bValid)
		{
			return;
		}
		GetFlightState().MoonMissionPhase = 4;
		GetFlightState().MoonMissionPhaseStartSec = Now;
		GetFlightState().bMoonCaptureNodeCreated = false;

		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		if (Vessel->GetOrbitElements(Elements, Parent)
			&& Parent == Moon.Handle
			&& Elements.SemiMajorAxisM > 0.0
			&& Elements.Eccentricity < 1.0)
		{
			const double PeM = Elements.SemiMajorAxisM
				* (1.0 - Elements.Eccentricity) - Moon.SurfaceRadiusM;
			const double ApM = Elements.SemiMajorAxisM
				* (1.0 + Elements.Eccentricity) - Moon.SurfaceRadiusM;
			CosmShowMessage(
				FString::Printf(
					TEXT("LUNAR ORBIT: Pe %.0f km  Ap %.0f km  -  press G to land"),
					PeM / 1000.0, ApM / 1000.0),
				FColor(120, 235, 180));
			UE_LOG(LogTemp, Display,
				TEXT("CosmMission: node-only lunar capture complete Pe=%.0f km Ap=%.0f km e=%.3f"),
				PeM / 1000.0, ApM / 1000.0, Elements.Eccentricity);
		}
		else
		{
			CosmShowMessage(
				TEXT("Capture burn ended without a bound lunar orbit"),
				FColor::Orange);
			UE_LOG(LogTemp, Warning,
				TEXT("CosmMission: capture burn did not produce a bound lunar orbit"));
		}
		return;
	}
}

FString ACosmPlayerController::GetTransferSummary() const
{
	FString Summary;
	if (!GetFlightState().ActiveRoute.IsEmpty())
	{
		Summary = GetRouteSummary();
		if (GetFlightState().ActiveTransferPlan.bValid)
		{
			Summary += TEXT("\n");
			Summary += GetFlightState().ActiveTransferPlan.Status;
			if (GetFlightState().bRouteLegEnroute)
			{
				Summary += TEXT("\nLEG ENROUTE");
			}
		}
		return Summary;
	}
	return GetFlightState().ActiveTransferPlan.bValid
		? GetFlightState().ActiveTransferPlan.Status
		: FString(TEXT("No transfer plan. Press XFER or [6] to cycle all bodies."));
}

bool ACosmPlayerController::BuildManeuverNodeFromBase(
	FCosmManeuverNode& Node,
	const FOrbitalElements& BaseElements,
	FCosmBodyHandle ParentBody,
	double NodeTimeSec, bool bScheduled)
{
	const UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	const UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Orbit || !Time)
	{
		Node.bValid = false;
		return false;
	}
	return CosmTransferPlanner::BuildManeuverNode(*Orbit, Node, BaseElements, ParentBody, Time->GetUniverseTime(), NodeTimeSec,
		bScheduled ? CosmTransferPlanner::ENodeTimeRange::ScheduledEvent : CosmTransferPlanner::ENodeTimeRange::MapArc);
}

bool ACosmPlayerController::RebuildManeuverNode(double NodeTimeSec)
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel && bMapMode)
	{
		Vessel = GetMapVessel();
	}
	if (!Orbit || !Time || !Vessel)
	{
		ClearManeuverNode();
		return false;
	}

	FOrbitalElements BaseElements;
	FCosmBodyHandle ParentBody;
	if (GetFlightState().bNodeBaseOverride
		&& GetFlightState().NodeBaseOverrideParent.IsValid())
	{
		BaseElements = GetFlightState().NodeBaseOverrideElements;
		ParentBody = GetFlightState().NodeBaseOverrideParent;
	}
	else if (!Vessel->GetOrbitElements(BaseElements, ParentBody))
	{
		ClearManeuverNode();
		CosmShowMessage(
			TEXT("Maneuver node needs a bound orbit (press Z for rails)"),
			FColor::Orange);
		return false;
	}

	FCosmManeuverNode Node = GetFlightState().ActiveManeuverNode;
	if (!BuildManeuverNodeFromBase(
		Node, BaseElements, ParentBody, NodeTimeSec))
	{
		GetFlightState().ActiveManeuverNode.bValid = false;
		return false;
	}
	GetFlightState().ActiveManeuverNode = Node;
	if (GetFlightState().bWarpToTargetActive && !GetFlightState().bWarpToTransferWindow && !GetFlightState().bWarpToMapEvent)
	{
		GetFlightState().WarpTargetSec = GetFlightState().ActiveManeuverNode.NodeTimeSec;
	}
	return true;
}

FCosmManeuverNode* ACosmPlayerController::GetManeuverStagePtr(int32 Index)
{
	if (Index < 0 || Index >= GetManeuverStageCount())
	{
		return nullptr;
	}
	if (Index < GetFlightState().ManeuverNodeChain.Num())
	{
		return &GetFlightState().ManeuverNodeChain[Index];
	}
	return GetFlightState().ActiveManeuverNode.bValid ? &GetFlightState().ActiveManeuverNode : nullptr;
}

const FCosmManeuverNode* ACosmPlayerController::GetManeuverStagePtr(
	int32 Index) const
{
	if (Index < 0 || Index >= GetManeuverStageCount())
	{
		return nullptr;
	}
	if (Index < GetFlightState().ManeuverNodeChain.Num())
	{
		return &GetFlightState().ManeuverNodeChain[Index];
	}
	return GetFlightState().ActiveManeuverNode.bValid ? &GetFlightState().ActiveManeuverNode : nullptr;
}

bool ACosmPlayerController::GetSelectedManeuverNode(
	FCosmManeuverNode& OutNode) const
{
	const FCosmManeuverNode* Node =
		GetManeuverStagePtr(GetFlightState().SelectedManeuverStage);
	if (!Node || !Node->bValid)
	{
		return false;
	}
	OutNode = *Node;
	return true;
}

bool ACosmPlayerController::GetNextManeuverNode(
	FCosmManeuverNode& OutNode) const
{
	const FCosmManeuverNode* Node = GetManeuverStagePtr(0);
	if (!Node || !Node->bValid)
	{
		return false;
	}
	OutNode = *Node;
	return true;
}

void ACosmPlayerController::ClampSelectedManeuverStage()
{
	const int32 Count = GetManeuverStageCount();
	GetFlightState().SelectedManeuverStage = Count > 0
		? FMath::Clamp(GetFlightState().SelectedManeuverStage, 0, Count - 1)
		: 0;
}

void ACosmPlayerController::CycleManeuverStage(int32 Direction)
{
	const int32 Count = GetManeuverStageCount();
	if (Count <= 0)
	{
		return;
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	GetFlightState().SelectedManeuverStage =
		(GetFlightState().SelectedManeuverStage + Step + Count) % Count;
	CosmShowMessage(
		FString::Printf(TEXT("Edit node stage %d/%d"),
			GetFlightState().SelectedManeuverStage + 1, Count),
		FColor(200, 140, 255));
}

void ACosmPlayerController::SetManeuverStages(
	const TArray<FCosmManeuverNode>& Stages)
{
	GetFlightState().ManeuverNodeChain.Reset();
	for (int32 Index = 0; Index + 1 < Stages.Num(); ++Index)
	{
		GetFlightState().ManeuverNodeChain.Add(Stages[Index]);
	}
	GetFlightState().ActiveManeuverNode = Stages.Num() > 0
		? Stages.Last() : FCosmManeuverNode();
	if (Stages.Num() >= 2)
	{
		GetFlightState().bNodeBaseOverride = true;
		GetFlightState().NodeBaseOverrideElements =
			Stages[Stages.Num() - 2].ResultElements;
		GetFlightState().NodeBaseOverrideParent =
			Stages[Stages.Num() - 2].ParentBody;
	}
	else
	{
		GetFlightState().bNodeBaseOverride = false;
	}
	ClampSelectedManeuverStage();
}

bool ACosmPlayerController::RebuildManeuverChain(int32 FromStage, bool bScheduled)
{
	const int32 Count = GetManeuverStageCount();
	if (Count <= 0)
	{
		return false;
	}
	TArray<FCosmManeuverNode> Stages;
	Stages.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FCosmManeuverNode* Stage = GetManeuverStagePtr(Index);
		if (!Stage)
		{
			return false;
		}
		Stages.Add(*Stage);
	}

	UWorld* World = GetWorld();
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel && bMapMode)
	{
		Vessel = GetMapVessel();
	}
	FOrbitalElements VesselBase;
	FCosmBodyHandle VesselParent;
	const bool bHaveVesselBase = Vessel
		&& Vessel->GetOrbitElements(VesselBase, VesselParent);
	if (FromStage <= 0)
	{
		if (!bHaveVesselBase)
		{
			return false;
		}
		Stages[0].BaseElements = VesselBase;
		Stages[0].ParentBody = VesselParent;
	}

	const int32 Start = FMath::Clamp(FromStage, 0, Stages.Num() - 1);
	int32 Keep = Stages.Num();
	for (int32 Index = Start; Index < Stages.Num(); ++Index)
	{
		FOrbitalElements Base;
		FCosmBodyHandle Parent;
		if (Index == 0)
		{
			Base = bHaveVesselBase
				? VesselBase : Stages[0].BaseElements;
			Parent = bHaveVesselBase
				? VesselParent : Stages[0].ParentBody;
		}
		else
		{
			Base = Stages[Index - 1].ResultElements;
			Parent = Stages[Index - 1].ParentBody;
		}
		Stages[Index].BaseElements = Base;
		Stages[Index].ParentBody = Parent;
		const bool bBuilt = BuildManeuverNodeFromBase(Stages[Index], Base, Parent, Stages[Index].NodeTimeSec, bScheduled);
		if (!bBuilt)
		{
			Keep = Index;
			break;
		}
	}
	if (Keep < Stages.Num())
	{
		Stages.SetNum(Keep);
	}
	SetManeuverStages(Stages);
	return Keep == Count;
}

void ACosmPlayerController::CreateManeuverNode()
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("CreateManeuverNode"), TEXT("Node"));
	if (GetFlightState().HasRunningScript() || GetFlightState().HasGuidanceTask()) { CosmShowMessage(TEXT("Stop active guidance or script to edit nodes"), FColor::Orange); return; }
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel && bMapMode)
	{
		Vessel = GetMapVessel();
	}
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Time || !Vessel || !Orbit)
	{
		CosmShowMessage(TEXT("Possess a space vessel first"), FColor::Orange);
		return;
	}
	FOrbitalElements Elements;
	FCosmBodyHandle Parent;
	if (!Vessel->GetOrbitElements(Elements, Parent))
	{
		CosmShowMessage(
			TEXT("Maneuver node needs a bound orbit (press Z for rails)"),
			FColor::Orange);
		return;
	}
	FCosmBodyInfo ParentInfo;
	if (!Orbit->GetBodyInfo(Parent, ParentInfo) || ParentInfo.GM <= 0.0)
	{
		return;
	}
	const double A = FMath::Max(
		FMath::Abs(Elements.SemiMajorAxisM), 1.0);
	const double Period = 2.0 * UE_DOUBLE_PI
		* FMath::Sqrt(A * A * A / ParentInfo.GM);
	GetFlightState().bNodeBaseOverride = false;
	GetFlightState().ManeuverNodeChain.Reset();
	GetFlightState().SelectedManeuverStage = 0;
	GetFlightState().ActiveManeuverNode = FCosmManeuverNode();
	if (RebuildManeuverNode(Time->GetUniverseTime() + Period * 0.25))
	{
		CosmShowMessage(GetFlightState().ActiveManeuverNode.Status, FColor(200, 140, 255));
	}
}

void ACosmPlayerController::MoveManeuverNode(double FractionOfPeriod)
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("MoveManeuverNode"), TEXT("Node"));
	if (GetFlightState().HasRunningScript() || GetFlightState().HasGuidanceTask()) { return; }
	if (GetManeuverStageCount() <= 0)
	{
		CreateManeuverNode();
		if (GetManeuverStageCount() <= 0)
		{
			return;
		}
	}
	FCosmManeuverNode* Stage =
		GetManeuverStagePtr(GetFlightState().SelectedManeuverStage);
	if (!Stage || !Stage->bValid)
	{
		return;
	}
	const double OldTime = Stage->NodeTimeSec;
	const double NewTime = OldTime
		+ Stage->PeriodSec * FractionOfPeriod;
	Stage->NodeTimeSec = NewTime;
	const int32 Count = GetManeuverStageCount();
	for (int32 Index = GetFlightState().SelectedManeuverStage + 1;
		Index < Count; ++Index)
	{
		if (FCosmManeuverNode* Later = GetManeuverStagePtr(Index))
		{
			Later->NodeTimeSec += NewTime - OldTime;
		}
	}
	if (RebuildManeuverChain(GetFlightState().SelectedManeuverStage, bMapMode))
	{
		FCosmManeuverNode Node;
		if (GetSelectedManeuverNode(Node))
		{
			CosmShowMessage(Node.Status, FColor(200, 140, 255));
		}
	}
	else
	{
		CosmShowMessage(
			TEXT("Node moved; later stages no longer intersect"),
			FColor::Orange);
	}
}

void ACosmPlayerController::AdjustManeuverNode(int32 Axis, double DeltaMps)
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("AdjustManeuverNode"), TEXT("Node"));
	if (GetFlightState().HasRunningScript() || GetFlightState().HasGuidanceTask()) { return; }
	if (GetManeuverStageCount() <= 0)
	{
		CreateManeuverNode();
		if (GetManeuverStageCount() <= 0)
		{
			return;
		}
	}
	FCosmManeuverNode* Stage =
		GetManeuverStagePtr(GetFlightState().SelectedManeuverStage);
	if (!Stage || !Stage->bValid)
	{
		return;
	}
	if (Axis == 0)
	{
		Stage->ProgradeMps += DeltaMps;
	}
	else if (Axis == 1)
	{
		Stage->NormalMps += DeltaMps;
	}
	else
	{
		Stage->RadialMps += DeltaMps;
	}
	if (RebuildManeuverChain(GetFlightState().SelectedManeuverStage, bMapMode))
	{
		FCosmManeuverNode Node;
		if (GetSelectedManeuverNode(Node))
		{
			CosmShowMessage(Node.Status, FColor(200, 140, 255));
		}
	}
	else
	{
		CosmShowMessage(
			TEXT("Node adjusted; later stages no longer intersect"),
			FColor::Orange);
	}
}

void ACosmPlayerController::ClearManeuverNode()
{
	if (!CanIssueFlightCommand()) { return; }
	if (GetFlightState().HasGuidanceTask())
	{
		if (AVessel* Ship = GetFlightVessel()) { GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->TakeOverGuidance(*Ship); }
	}
	if (GetFlightState().HasRunningScript())
	{
		if (AVessel* Ship = GetFlightVessel()) { GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->CancelMissionScript(*Ship); }
	}
	if (GetFlightState().bNodeBurnActive)
	{
		StopNodeBurn(true);
	}
	CancelTargetWarp(true);
	GetFlightState().bNodeBaseOverride = false;
	GetFlightState().ManeuverNodeChain.Reset();
	GetFlightState().SelectedManeuverStage = 0;
	GetFlightState().ActiveManeuverNode = FCosmManeuverNode();
}

bool ACosmPlayerController::AdoptNodeResultAsBase()
{
	if (!GetFlightState().ActiveManeuverNode.bValid
		|| !GetFlightState().ActiveManeuverNode.bResultBound
		|| GetFlightState().ActiveManeuverNode.ResultElements.SemiMajorAxisM <= 0.0
		|| GetFlightState().ActiveManeuverNode.ResultElements.Eccentricity >= 1.0)
	{
		return false;
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	FCosmBodyInfo ParentInfo;
	if (!Orbit || !Orbit->GetBodyInfo(
		GetFlightState().ActiveManeuverNode.ParentBody, ParentInfo)
		|| ParentInfo.GM <= 0.0)
	{
		return false;
	}
	const double A = GetFlightState().ActiveManeuverNode.ResultElements.SemiMajorAxisM;
	const double Period = 2.0 * UE_DOUBLE_PI
		* FMath::Sqrt(A * A * A / ParentInfo.GM);

	FCosmManeuverNode Next;
	Next.bValid = true;
	Next.ParentBody = GetFlightState().ActiveManeuverNode.ParentBody;
	Next.BaseElements = GetFlightState().ActiveManeuverNode.ResultElements;
	Next.NodeTimeSec = GetFlightState().ActiveManeuverNode.NodeTimeSec
		+ FMath::Max(Period * 0.25, 60.0);
	Next.PeriodSec = Period;
	Next.ProgradeMps = 0.0;
	Next.NormalMps = 0.0;
	Next.RadialMps = 0.0;

	GetFlightState().bNodeBaseOverride = true;
	GetFlightState().NodeBaseOverrideElements = Next.BaseElements;
	GetFlightState().NodeBaseOverrideParent = Next.ParentBody;
	GetFlightState().ManeuverNodeChain.Add(GetFlightState().ActiveManeuverNode);
	if (GetFlightState().ManeuverNodeChain.Num() > 8)
	{
		GetFlightState().ManeuverNodeChain.RemoveAt(0);
	}
	GetFlightState().ActiveManeuverNode = Next;
	if (!RebuildManeuverNode(Next.NodeTimeSec))
	{
		GetFlightState().bNodeBaseOverride = false;
		return false;
	}
	GetFlightState().SelectedManeuverStage = GetFlightState().ManeuverNodeChain.Num();
	return true;
}

void ACosmPlayerController::CosmAddNextNode()
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("CosmAddNextNode"), TEXT("Node"));
	if (GetFlightState().HasRunningScript() || GetFlightState().HasGuidanceTask()) { return; }
	if (GetManeuverStageCount() <= 0)
	{
		CreateManeuverNode();
	}
	if (GetManeuverStageCount() <= 0)
	{
		CosmShowMessage(TEXT("Create a maneuver node first"), FColor::Orange);
		return;
	}
	if (GetFlightState().SelectedManeuverStage + 1 < GetManeuverStageCount())
	{
		// NODE+ from an earlier stage branches the plan: later stages are
		// discarded before the new node is appended.
		TArray<FCosmManeuverNode> Stages;
		for (int32 Index = 0; Index <= GetFlightState().SelectedManeuverStage; ++Index)
		{
			if (const FCosmManeuverNode* Stage = GetManeuverStagePtr(Index))
			{
				Stages.Add(*Stage);
			}
		}
		SetManeuverStages(Stages);
	}
	if (!AdoptNodeResultAsBase())
	{
		CosmShowMessage(
			TEXT("NODE+: previous node needs a bound result orbit"),
			FColor::Orange);
		return;
	}
	CosmShowMessage(
		FString::Printf(
			TEXT("NODE+ on predicted orbit: %s"),
			*GetFlightState().ActiveManeuverNode.Status),
		FColor(200, 140, 255));
}

void ACosmPlayerController::ExecuteManeuverNode()
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("ExecuteManeuverNode"), TEXT("Node"));
	FCosmManeuverNode Node;
	if (!GetSelectedManeuverNode(Node))
	{
		CosmShowMessage(TEXT("Create a maneuver node first"), FColor::Orange);
		return;
	}
	TArray<FCosmManeuverNode> FollowUpStages;
	TArray<FCosmManeuverNode> AllStages;
	GetManeuverNodeChain(AllStages);
	for (int32 Index = GetFlightState().SelectedManeuverStage + 1;
		Index < AllStages.Num(); ++Index)
	{
		FollowUpStages.Add(AllStages[Index]);
	}
	// EXEC is a real finite burn, not a state write. Use the same node-burn
	// executor as AUTO BURN; the auto-warp toggle controls only the fast
	// forward, never the burn itself.
	StartNodeBurnNode(Node, true, bNodeAutoWarp, FollowUpStages);
}

FString ACosmPlayerController::GetManeuverSummary() const
{
	FCosmManeuverNode Node;
	if (!GetSelectedManeuverNode(Node))
	{
		return FString(TEXT("No maneuver node. Press NODE, then adjust time/dV."));
	}

	FString Summary = Node.Status;
	if (const UWorld* World = GetWorld())
	{
		if (const UCosmTimeSubsystem* Time =
			World->GetSubsystem<UCosmTimeSubsystem>())
		{
			const double Remaining = FMath::Max(
				Node.NodeTimeSec - Time->GetUniverseTime(), 0.0);
			Summary += FString::Printf(
				TEXT("\nT-%s   warp x%.0f / cap x%.0f%s"),
				*CosmTransferPlanner::FormatDuration(Remaining),
				Time->GetEffectiveWarpRate(),
				Time->GetWarpRateCap(),
				GetFlightState().bWarpToTargetActive ? TEXT("   WARPING") : TEXT(""));
		}
	}
	return Summary;
}

void ACosmPlayerController::CosmNode()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmNode"), TEXT("Node"));
	CreateManeuverNode();
}

void ACosmPlayerController::CosmNodeClear()
{
	ClearManeuverNode();
	CosmShowMessage(TEXT("Maneuver node cleared"), FColor(200, 140, 255));
}

void ACosmPlayerController::CosmNodeAdjust(int32 Axis, float DeltaMps)
{
	AdjustManeuverNode(Axis, DeltaMps);
}

void ACosmPlayerController::CosmNodeExecute()
{
	ExecuteManeuverNode();
}

void ACosmPlayerController::CosmNodeAutoBurn()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmNodeAutoBurn"), TEXT("Node"));
	StartNodeBurn(true);
}

void ACosmPlayerController::CosmNodeManualBurn()
{
	StartNodeBurn(false);
}

void ACosmPlayerController::SetNodeAutoWarp(bool bEnabled)
{
	bNodeAutoWarp = bEnabled;
}

void ACosmPlayerController::CosmPossessVessel()
{
	OnPossessNearestVessel();
}

void ACosmPlayerController::CreateArchWindow()
{
	if (ArchWindow.IsValid() || !GEngine || !GEngine->GameViewport)
	{
		return;
	}

	SAssignNew(ArchWindow, SCosmArchWindow);
	GEngine->GameViewport->AddViewportWidgetContent(
		ArchWindow.ToSharedRef(), 240);
	UE_LOG(LogTemp, Display, TEXT("CosmArch: window created and added to viewport"));
}

void ACosmPlayerController::RemoveArchWindow()
{
	if (!ArchWindow.IsValid())
	{
		return;
	}
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(
			ArchWindow.ToSharedRef());
	}
	ArchWindow.Reset();
}

void ACosmPlayerController::SetArchWindowVisible(bool bVisible)
{
	if (!bVisible)
	{
		if (ArchWindow.IsValid())
		{
			ArchWindow->Hide();
		}
		bShowMouseCursor = false;
		bArchInputModeActive = false;
		SetInputMode(FInputModeGameOnly());
		return;
	}

	CreateArchWindow();
	if (!ArchWindow.IsValid())
	{
		CosmShowMessage(
			TEXT("Architecture window is unavailable (no game viewport)"),
			FColor::Orange);
		return;
	}

	ArchWindow->Show();
	bShowMouseCursor = true;
	ApplyArchInputMode();
	LastArchInputModeSec = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
}

void ACosmPlayerController::ApplyArchInputMode()
{
	bShowMouseCursor = true;
	bArchInputModeActive = true;

	// Keep flight input alive so the user can trigger operations while the
	// debugger is open. The viewport owns keyboard focus (game actions keep
	// working); Slate still receives mouse clicks over the panel.
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	if (GEngine && GEngine->GameViewport)
	{
		InputMode.SetWidgetToFocus(
			GEngine->GameViewport->GetGameViewportWidget());
	}
	SetInputMode(InputMode);
}

bool ACosmPlayerController::IsArchWindowPointerOver() const
{
	return ArchWindow.IsValid() && ArchWindow->IsShown()
		&& ArchWindow->IsCursorOverPanel();
}

void ACosmPlayerController::ToggleArchWindow()
{
	const bool bVisible = ArchWindow.IsValid() && ArchWindow->IsShown();
	SetArchWindowVisible(!bVisible);
}

void ACosmPlayerController::OnToggleArchWindow()
{
	ToggleArchWindow();
}

void ACosmPlayerController::ToggleAeroInfo()
{
	if (AeroInfoWidget.IsValid())
	{
		if (GEngine && GEngine->GameViewport)
		{
			GEngine->GameViewport->RemoveViewportWidgetContent(AeroInfoWidget.ToSharedRef());
		}
		AeroInfoWidget.Reset();
		return;
	}
	if (!GEngine || !GEngine->GameViewport) { return; }
	TWeakObjectPtr<ACosmPlayerController> WeakThis(this);
	TFunction<void()> Close = [WeakThis]() { if (WeakThis.IsValid()) { WeakThis->ToggleAeroInfo(); } };
	AeroInfoWidget = CosmAeroInfo::Create(WeakThis, Close);
	GEngine->GameViewport->AddViewportWidgetContent(AeroInfoWidget.ToSharedRef(), 205);
}

void ACosmPlayerController::OnToggleAeroInfo()
{
	ToggleAeroInfo();
}

void ACosmPlayerController::CosmAeroInfo()
{
	ToggleAeroInfo();
}

void ACosmPlayerController::CosmArch()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmArch"), TEXT("Arch"));
	ToggleArchWindow();
}

void ACosmPlayerController::CosmArchOn()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmArchOn"), TEXT("Arch"));
	SetArchWindowVisible(true);
}

void ACosmPlayerController::CosmArchOff()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmArchOff"), TEXT("Arch"));
	SetArchWindowVisible(false);
}

void ACosmPlayerController::CosmArchClear()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmArchClear"), TEXT("Arch"));
	if (ArchWindow.IsValid())
	{
		ArchWindow->ClearTrace();
	}
	else
	{
		CosmArchTrace::Clear();
	}
}

void ACosmPlayerController::CosmArchFreeze()
{
	DevCommands->CosmArchFreeze();
}

void ACosmPlayerController::CosmArchDump()
{
	DevCommands->CosmArchDump();
}

void ACosmPlayerController::CosmSignalInfo()
{
	UWorld* World = GetWorld();
	UCosmSignalSubsystem* Signal = World
		? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	if (!Signal)
	{
		CosmShowMessage(TEXT("Signal subsystem unavailable"), FColor::Orange);
		return;
	}
	Signal->Recalculate();
	const FString Text = Signal->GetStatusText();
	UE_LOG(LogTemp, Display, TEXT("%s"), *Text);
	CosmShowMessage(Text.Replace(TEXT("\n"), TEXT("  |  ")), FColor::Cyan);
}

void ACosmPlayerController::CosmSignalRadarDemo()
{
	DevCommands->CosmSignalRadarDemo();
}

void ACosmPlayerController::CosmSignalSatelliteStress(int32 Count)
{
	DevCommands->CosmSignalSatelliteStress(Count);
}

void ACosmPlayerController::CosmDemoExperience()
{
	DevCommands->CosmDemoExperience();
}

void ACosmPlayerController::CosmSignalSatelliteClear()
{
	DevCommands->CosmSignalSatelliteClear();
}

void ACosmPlayerController::CosmColonyBuild(FString BuildingId)
{
	if (!bColonyScreenOpen || !ColonyViewPawn)
	{
		CosmShowMessage(TEXT("Open the colony view (Q) first"), FColor::Orange);
		return;
	}
	if (!ColonyViewPawn->IsDistrictFocus())
	{
		CosmShowMessage(TEXT("AIM AT COLONY first"), FColor::Orange);
		return;
	}
	if (ColonyViewPawn->BeginBuildingPlacement(FName(*BuildingId)))
	{
		CosmShowMessage(
			FString::Printf(TEXT("Build mode: %s"), *BuildingId),
			FColor::Cyan);
	}
}

void ACosmPlayerController::CosmSignalLines()
{
	if (!MapPawn)
	{
		CosmShowMessage(TEXT("Signal lines are shown in the M map"), FColor::Cyan);
		return;
	}
	const bool bVisible = !MapPawn->AreSignalLinksVisible();
	MapPawn->SetSignalLinksVisible(bVisible);
	CosmShowMessage(bVisible
		? TEXT("Map signal lines ON") : TEXT("Map signal lines OFF"),
		FColor::Cyan);
}

void ACosmPlayerController::CosmArchTab(int32 Index)
{
	if (!ArchWindow.IsValid())
	{
		CreateArchWindow();
	}
	if (!ArchWindow.IsValid())
	{
		return;
	}
	SetArchWindowVisible(true);
	ArchWindow->SetPageByIndex(Index);
	ApplyArchInputMode();
	UE_LOG(LogTemp, Display, TEXT("CosmArch: tab requested %d"), Index);
}

void ACosmPlayerController::CosmArchFocus()
{
	if (!ArchWindow.IsValid() || !ArchWindow->IsShown())
	{
		SetArchWindowVisible(true);
	}
	ApplyArchInputMode();
	LastArchInputModeSec = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
}

void ACosmPlayerController::CosmAutoTransferSmoke()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmAutoTransferSmoke"), TEXT("AutoTransfer"));

	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!World || !Orbit)
	{
		UE_LOG(LogTemp, Error, TEXT("CosmSmoke: AutoTransfer FAIL no world/orbit"));
		return;
	}

	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		for (TActorIterator<AVessel> It(World); It; ++It)
		{
			Vessel = *It;
			break;
		}
		if (Vessel)
		{
			Vessel = Vessel->GetDockControlVessel();
			Possess(Vessel);
		}
	}
	if (!Vessel)
	{
		UE_LOG(LogTemp, Error, TEXT("CosmSmoke: AutoTransfer FAIL no vessel"));
		return;
	}

	if (!Vessel->IsOnRails())
	{
		Vessel->ToggleManual();
	}
	if (!Vessel->IsOnRails())
	{
		UE_LOG(LogTemp, Error,
			TEXT("CosmSmoke: AutoTransfer FAIL vessel has no rail orbit"));
		return;
	}

	const FCosmBodyHandle CurrentSoi =
		Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	const FCosmBodyHandle Root = Orbit->GetRootBodyHandle();

	TArray<FCosmBodyInfo> Bodies;
	Orbit->GetAllBodies(Bodies);
	FCosmBodyHandle Target;
	FString TargetName;
	for (const FCosmBodyInfo& Body : Bodies)
	{
		if (Body.Handle == CurrentSoi || Body.Handle == Root
			|| !Body.bHasSurface)
		{
			continue;
		}
		if (Body.ParentHandle == CurrentSoi)
		{
			Target = Body.Handle;
			TargetName = Body.Name.ToString();
			break;
		}
		if (!Target.IsValid())
		{
			Target = Body.Handle;
			TargetName = Body.Name.ToString();
		}
	}

	if (!Target.IsValid())
	{
		UE_LOG(LogTemp, Error,
			TEXT("CosmSmoke: AutoTransfer FAIL no target body"));
		return;
	}

	NavigationTarget = Target;
	StartAutoTransferTo(Target);

	const bool bStarted = IsAutoTransferActive();
	UE_LOG(LogTemp, Display,
		TEXT("CosmSmoke: AutoTransfer %s target=%s phase=%d status=%s"),
		bStarted ? TEXT("PASS") : TEXT("FAIL"),
		*TargetName, static_cast<int32>(GetFlightState().AutoTransferPhase),
		*GetAutoTransferStatus());

	if (bStarted)
	{
		DisableAutoTransfer();
	}
}


void ACosmPlayerController::CosmAimGalaxy()
{
	const FVector Dir = ACosmSpaceSky::GetGalacticCoreDirection();
	SetControlRotation(Dir.Rotation());
	if (APawn* Controlled = GetPawn())
	{
		Controlled->SetActorRotation(Dir.Rotation());
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmSkyAim: core dir=(%.3f, %.3f, %.3f) rot=%s"),
		Dir.X, Dir.Y, Dir.Z, *Dir.Rotation().ToString());
}

void ACosmPlayerController::CosmWarp(int32 Index)
{
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Time)
	{
		return;
	}
	Time->SetWarpIndex(FMath::Clamp(Index, 0, 8));
	UE_LOG(LogTemp, Display, TEXT("CosmWarp: preset %d -> x%.0f"),
		Index, Time->GetRequestedWarpRate());
}

void ACosmPlayerController::CosmWarpInfo()
{
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Time || !Orbit || !Vessel)
	{
		UE_LOG(LogTemp, Display,
			TEXT("CosmWarpInfo: no controllable vessel"));
		return;
	}
	const FVector PosM = Vessel->GetUniversePosMeters();
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(PosM);
	FCosmBodyInfo Info;
	const bool bHasInfo = Orbit->GetBodyInfo(Soi, Info);
	const double AltM = bHasInfo
		? FVector::Dist(PosM, Info.UniPosM) - Info.SurfaceRadiusM : 0.0;
	UE_LOG(LogTemp, Display,
		TEXT("CosmWarpInfo: body=%s alt=%.0f sleep=%d rest=%d rails=%d manual=%d cap=%.0f requested=%.0f effective=%.0f"),
		bHasInfo ? *Info.Name.ToString() : TEXT("none"),
		AltM,
		Vessel->IsLandedSleeping() ? 1 : 0,
		bHasInfo && Vessel->IsRestingOnGround(Info) ? 1 : 0,
		Vessel->IsOnRails() ? 1 : 0,
		Vessel->IsManualControlOverride() ? 1 : 0,
		Time->GetWarpRateCap(),
		Time->GetRequestedWarpRate(),
		Time->GetEffectiveWarpRate());
}

void ACosmPlayerController::CosmParts()
{
	const TArray<FName>& Ids = CosmPartCatalog::GetPartIds();
	UE_LOG(LogTemp, Display, TEXT("CosmParts: %d catalog parts"), Ids.Num());
	for (const FName& Id : Ids)
	{
		if (UPartDefinition* Part = CosmPartCatalog::CreatePart(this, Id))
		{
			UE_LOG(LogTemp, Display, TEXT("  %s"),
				*CosmPartCatalog::Describe(*Part));
		}
	}
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 4.0f, FColor::Cyan,
			FString::Printf(TEXT("PART CATALOG: %d parts (see log)"), Ids.Num()));
	}
}

void ACosmPlayerController::CosmDebrisInfo()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const FVector VesselWorld = GetPawn()
		? GetPawn()->GetActorLocation() : FVector::ZeroVector;
	const FVector CamWorld = PlayerCameraManager
		? PlayerCameraManager->GetCameraLocation() : FVector::ZeroVector;
	int32 Count = 0;
	for (TActorIterator<ACosmDebris> It(World); It; ++It)
	{
		const ACosmDebris* Debris = *It;
		if (!Debris)
		{
			continue;
		}
		const FVector Loc = Debris->GetActorLocation();
		const UStaticMeshComponent* Mesh =
			Debris->FindComponentByClass<UStaticMeshComponent>();
		UE_LOG(LogTemp, Display,
			TEXT("CosmDebrisInfo: %s world=(%.0f,%.0f,%.0f) dVessel=%.1fm dCam=%.1fm vis=%d mesh=%s scale=(%.2f,%.2f,%.2f)"),
			*Debris->GetName(), Loc.X, Loc.Y, Loc.Z,
			FVector::Dist(Loc, VesselWorld) / 100.0,
			FVector::Dist(Loc, CamWorld) / 100.0,
			Mesh && Mesh->IsVisible() ? 1 : 0,
			Mesh && Mesh->GetStaticMesh()
				? *Mesh->GetStaticMesh()->GetName() : TEXT("none"),
			Mesh ? Mesh->GetComponentScale().X : 0.0,
			Mesh ? Mesh->GetComponentScale().Y : 0.0,
			Mesh ? Mesh->GetComponentScale().Z : 0.0);
		++Count;
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmDebrisInfo: %d debris, vessel=(%.0f,%.0f,%.0f) cam=(%.0f,%.0f,%.0f)"),
		Count, VesselWorld.X, VesselWorld.Y, VesselWorld.Z,
		CamWorld.X, CamWorld.Y, CamWorld.Z);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 4.0f, FColor::Cyan,
			FString::Printf(TEXT("DEBRIS: %d (see log)"), Count));
	}
}

void ACosmPlayerController::CosmExposureLock(float EV)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const float Locked = FMath::Clamp(EV, -8.0f, 16.0f);
	for (TActorIterator<APostProcessVolume> It(World); It; ++It)
	{
		if (!It->ActorHasTag(TEXT("CosmOwned")) || !It->bUnbound)
		{
			continue;
		}
		FPostProcessSettings& S = It->Settings;
		S.bOverride_AutoExposureMinBrightness = true;
		S.bOverride_AutoExposureMaxBrightness = true;
		S.AutoExposureMinBrightness = Locked;
		S.AutoExposureMaxBrightness = Locked;
	}
	UE_LOG(LogTemp, Display, TEXT("CosmExposureLock: EV100 = %.2f"), Locked);
}

void ACosmPlayerController::CosmLookSensitivity(float Value)
{
	LookSensitivity = FMath::Clamp(static_cast<double>(Value), 0.05, 5.0);
	CosmShowMessage(
		FString::Printf(TEXT("Look sensitivity %.2f deg/px"), LookSensitivity),
		FColor::Cyan);
}

void ACosmPlayerController::CosmLookInvert(int32 bInvert)
{
	bInvertLookY = bInvert != 0;
	CosmShowMessage(
		FString::Printf(TEXT("Look Y: %s"),
			bInvertLookY ? TEXT("INVERTED") : TEXT("STANDARD")),
		FColor::Cyan);
}

void ACosmPlayerController::CosmSas(int32 Mode)
{
	if (!CanIssueFlightCommand()) { return; }
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (Vessel)
	{
		Vessel->SetSasMode(Mode);
	}
}

void ACosmPlayerController::CosmWarpSafety(int32 bEnable)
{
	bWarpNearBodySafety = bEnable != 0;
	CosmShowMessage(
		FString::Printf(TEXT("Per-body warp safety %s"),
			bWarpNearBodySafety
				? TEXT("ON (ground/space bands per planet)")
				: TEXT("OFF (high warp allowed)")),
		bWarpNearBodySafety ? FColor::Green : FColor::Orange);
	UE_LOG(LogTemp, Display, TEXT("CosmWarpSafety: %s"),
		bWarpNearBodySafety ? TEXT("ON") : TEXT("OFF"));
}

void ACosmPlayerController::CosmLookButton(int32 bLeft)
{
	if (bSurfaceLookActive)
	{
		OnSurfaceLookReleased();
	}
	bUseLeftMouseLook = bLeft != 0;
	CosmShowMessage(
		FString::Printf(TEXT("Mouse look: %s drag"),
			bUseLeftMouseLook ? TEXT("LEFT") : TEXT("RIGHT")),
		FColor(150, 220, 255));
	UE_LOG(LogTemp, Display, TEXT("CosmLook: button=%s"),
		bUseLeftMouseLook ? TEXT("LMB") : TEXT("RMB"));
}

void ACosmPlayerController::OnToggleLookButton()
{
	CosmLookButton(bUseLeftMouseLook ? 0 : 1);
}

FString ACosmPlayerController::GetLookButtonSummary() const
{
	return FString::Printf(TEXT("LOOK: %s drag   [ [ / ] toggle ]"),
		bUseLeftMouseLook ? TEXT("LMB") : TEXT("RMB"));
}

FCosmBodyHandle ACosmPlayerController::GetActiveNavigationTarget() const
{
	if (!GetFlightState().ActiveRoute.IsEmpty())
	{
		const FCosmBodyHandle RouteTarget = GetFlightState().ActiveRoute.Last().TargetBody;
		if (RouteTarget.IsValid())
		{
			return RouteTarget;
		}
	}
	if (GetFlightState().ActiveTransferPlan.bValid && GetFlightState().ActiveTransferPlan.TargetBody.IsValid())
	{
		return GetFlightState().ActiveTransferPlan.TargetBody;
	}
	return NavigationTarget;
}

FString ACosmPlayerController::GetSoiTargetSummary() const
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}

	FString SoiName = TEXT("?");
	if (Orbit && Vessel)
	{
		FCosmBodyInfo SoiInfo;
		if (Orbit->GetBodyInfo(
			Orbit->FindSOIBody(Vessel->GetUniversePosMeters()), SoiInfo))
		{
			SoiName = SoiInfo.Name.ToString();
		}
	}

	FString TargetName = TEXT("none");
	const FCosmBodyHandle Target = GetActiveNavigationTarget();
	FCosmBodyInfo TargetInfo;
	if (Orbit && Target.IsValid() && Orbit->GetBodyInfo(Target, TargetInfo))
	{
		TargetName = TargetInfo.Name.ToString();
	}
	const FString AutoSuffix = GetFlightState().bAutoTransferActive
		? FString::Printf(TEXT("   [AUTO -> %s]"), *GetFlightState().AutoTransferStatus)
		: FString();
	return FString::Printf(TEXT("SOI: %s   TARGET: %s%s"),
		*SoiName, *TargetName, *AutoSuffix);
}

void ACosmPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (WarpTargetEventHandle != 0)
	{
		if (UCosmTimeSubsystem* Time = GetWorld()
			? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr)
		{
			Time->UnregisterEvent(WarpTargetEventHandle);
		}
		WarpTargetEventHandle = 0;
	}
	if (CareerPanel && GetWorld() && GetWorld()->GetGameViewport())
	{
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(CareerPanel.ToSharedRef());
	}
	CareerPanel.Reset();
	if (UGameInstance* Instance = GetGameInstance())
	{
		if (auto* Menu = Instance->GetSubsystem<UCosmPlayMenuSubsystem>()) { Menu->DetachPlayer(*this); }
	}
	if (EndPlayReason == EEndPlayReason::Destroyed && bEvaMode)
	{
		CompleteEva(nullptr);
	}
	if (DevConsoleRoot.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(
			DevConsoleRoot.ToSharedRef());
	}
	DevConsoleRoot.Reset();
	DevConsolePanel.Reset();
	DevConsoleInput.Reset();
	DevConsoleOutput.Reset();
	RemoveVirtualLaunchButton();
	RemoveVirtualControlPanel();
	CloseColonyScreen();
	RemoveFlightHud();
	RemoveArchWindow();
	CloseTransferPlanner();
	RemoveTransferPlannerWindow();
	RemoveVisualizationWindows();
	Super::EndPlay(EndPlayReason);
}

void ACosmPlayerController::CreateDevConsoleOverlay()
{
	if (DevConsoleRoot.IsValid() || !GEngine || !GEngine->GameViewport)
	{
		return;
	}

	TSharedPtr<SEditableTextBox> Input;
	TSharedPtr<STextBlock> Output;
	TSharedPtr<SWidget> Panel;

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
	Body->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT("DEV CONSOLE  |  Enter to run  |  Backspace to close")))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.35f, 0.9f, 1.0f, 1.0f)))
		];
	Body->AddSlot()
		.AutoHeight()
		[
			SAssignNew(Input, SEditableTextBox)
			.HintText(FText::FromString(TEXT("console command")))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
			.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type Commit)
			{
				if (Commit == ETextCommit::OnEnter)
				{
					ExecuteDevConsoleCommand();
				}
			})
		];
	Body->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 4.0f, 0.0f, 4.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
			[
				SNew(SButton)
				.OnClicked_Lambda([this]()
				{
					ExecuteDevConsoleCommand();
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("RUN")))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.OnClicked_Lambda([this]()
				{
					ToggleDevConsole();
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("CLOSE")))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
				]
			]
		];
	Body->AddSlot()
		.FillHeight(1.0f)
		[
			SAssignNew(Output, STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.75f, 0.88f, 0.95f, 1.0f)))
			.AutoWrapText(true)
		];

	TSharedRef<SOverlay> Root = SNew(SOverlay);
	Root->SetVisibility(EVisibility::SelfHitTestInvisible);
	Root->AddSlot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(FMargin(18.0f, 52.0f, 0.0f, 0.0f))
		[
			SNew(SBox)
			.WidthOverride(560.0f)
			.HeightOverride(260.0f)
			[
				SAssignNew(Panel, SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush(TEXT("Border")))
				.BorderBackgroundColor(FLinearColor(0.012f, 0.026f, 0.045f, 0.97f))
				.Padding(FMargin(10.0f))
				[
					Body
				]
			]
		];

	DevConsoleRoot = Root;
	DevConsolePanel = Panel;
	DevConsoleInput = Input;
	DevConsoleOutput = Output;
	Panel->SetVisibility(EVisibility::Collapsed);
	GEngine->GameViewport->AddViewportWidgetContent(Root, 600);
}

void ACosmPlayerController::CosmSwarmOrbits(int32 bEnable)
{
	DevCommands->CosmSwarmOrbits(bEnable);
}

void ACosmPlayerController::CosmSwarmWarpTest()
{
	DevCommands->CosmSwarmWarpTest();
}

void ACosmPlayerController::CosmSwarmSwitchTest()
{
	DevCommands->CosmSwarmSwitchTest();
}

void ACosmPlayerController::CosmSwarmDebug()
{
	DevCommands->CosmSwarmDebug();
}

void ACosmPlayerController::CosmSwarmFocus(FName Id)
{
	DevCommands->CosmSwarmFocus(Id);
}

void ACosmPlayerController::FocusSwarmVessel(FName Id)
{
	DevCommands->CosmSwarmFocus(Id);
}

void ACosmPlayerController::CosmSwarmNear()
{
	DevCommands->CosmSwarmNear();
}

void ACosmPlayerController::CosmPerfStats()
{
	DevCommands->CosmPerfStats();
}

void ACosmPlayerController::CosmDevConsole()
{
	ToggleDevConsole();
}

void ACosmPlayerController::ToggleDevConsole()
{
	if (!DevConsoleRoot.IsValid() || !DevConsolePanel.IsValid())
	{
		return;
	}
	bDevConsoleOpen = !bDevConsoleOpen;
	DevConsolePanel->SetVisibility(
		bDevConsoleOpen ? EVisibility::Visible : EVisibility::Collapsed);
	if (bDevConsoleOpen)
	{
		bShowMouseCursor = true;
		FInputModeGameAndUI InputMode;
		InputMode.SetHideCursorDuringCapture(false);
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		SetInputMode(InputMode);
		if (DevConsoleInput.IsValid())
		{
			FSlateApplication::Get().SetKeyboardFocus(DevConsoleInput);
		}
	}
	else if (!bMapMode && !bColonyScreenOpen)
	{
		ApplyCameraInputMode();
		if (GEngine && GEngine->GameViewport)
		{
			FSlateApplication::Get().SetKeyboardFocus(
				GEngine->GameViewport->GetGameViewportWidget());
		}
	}
}

void ACosmPlayerController::ExecuteDevConsoleCommand()
{
	if (!DevConsoleInput.IsValid())
	{
		return;
	}
	const FString Command =
		DevConsoleInput->GetText().ToString().TrimStartAndEnd();
	if (Command.IsEmpty())
	{
		return;
	}
	const FString Result = ConsoleCommand(Command, true);
	FString Display = FString::Printf(TEXT("> %s\n%s"), *Command, *Result);
	if (Display.Len() > 2400)
	{
		Display = FString(TEXT("[...]\n")) + Display.Right(2400);
	}
	if (DevConsoleOutput.IsValid())
	{
		DevConsoleOutput->SetText(FText::FromString(Display));
	}
	DevConsoleInput->SetText(FText::GetEmpty());
	UE_LOG(LogTemp, Display,
		TEXT("CosmDevConsole: %s"), *Command);
}

void ACosmPlayerController::CreateVirtualLaunchButton()
{
	if (bVirtualLaunchCreated || !IsSurveying())
	{
		return;
	}
	if (!GEngine || !GEngine->GameViewport)
	{
		return;
	}

	TSharedRef<SBox> Box = SNew(SBox)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(0.0f, 0.0f, 44.0f, 44.0f))
		.Visibility(TAttribute<EVisibility>::CreateLambda([this]()
		{
			// Hide the full-screen host from hit-testing so only the launch button
			// captures clicks; otherwise surveying/walking would lose mouse input.
			return ShouldShowVirtualLaunchButton()
				? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
		}));

	TSharedRef<SButton> Button = SNew(SButton)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.ContentPadding(FMargin(26.0f, 13.0f))
		.ButtonColorAndOpacity(FLinearColor(0.02f, 0.13f, 0.23f, 0.92f))
		.IsFocusable(false)
		.OnClicked(FOnClicked::CreateUObject(
			this, &ACosmPlayerController::OnVirtualLaunchClicked))
		[
			SNew(STextBlock)
			.Text(TAttribute<FText>::CreateLambda([this]()
			{
				return GetVirtualLaunchLabel();
			}))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 20))
			.ColorAndOpacity(FSlateColor(FLinearColor(1.0f, 1.0f, 1.0f, 1.0f)))
		];
	// Keep keyboard focus on the game viewport: otherwise arrow keys are
	// consumed by Slate navigation after the button is clicked and rocket
	// pitch input stops reaching the pawn.
	Box->SetContent(Button);

	VirtualLaunchWidget = Box;
	GEngine->GameViewport->AddViewportWidgetContent(Box, 100);
	bVirtualLaunchCreated = true;

	// TEMP virtual control: show the cursor and allow UI + game input together.
	bShowMouseCursor = true;
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	SetInputMode(InputMode);
}

void ACosmPlayerController::RemoveVirtualLaunchButton()
{
	if (bVirtualLaunchCreated && VirtualLaunchWidget.IsValid() &&
		GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(
			VirtualLaunchWidget.ToSharedRef());
	}
	VirtualLaunchWidget.Reset();
	bVirtualLaunchCreated = false;
	bShowMouseCursor = false;
}

void ACosmPlayerController::ClearVirtualInputs()
{
	VirtualMoveInput = FVector2D::ZeroVector;
	VirtualLookInput = FVector2D::ZeroVector;
	VirtualAttitudeInput = FVector2D::ZeroVector;
	VirtualYawInput = 0.0f;
	VirtualThrottleAxis = 0.0f;
	VirtualVerticalInput = 0.0f;
	VirtualRcsTranslation = FVector::ZeroVector;
}

void ACosmPlayerController::SetVirtualControlPanelOpen(bool bOpen)
{
	bVirtualControlPanelOpen = bOpen;
	if (!bOpen)
	{
		ClearVirtualInputs();
	}
}

void ACosmPlayerController::ApplyVirtualInputs()
{
	// Camera look is a continuous input; apply it even while the panel is
	// hidden (the fields are zeroed when hidden).
	if (!VirtualLookInput.IsNearlyZero())
	{
		AddYawInput(VirtualLookInput.X * 2.0f);
		AddPitchInput(VirtualLookInput.Y * 1.6f);
	}

	APawn* CurrentPawn = GetPawn();
	if (ACosmEvaCharacter* SurfacePawn = Cast<ACosmEvaCharacter>(CurrentPawn))
	{
		// Use the controller input stack for both EVA and vessel control.
		const FVector2D KeyboardMove(MapVesselThrottleAxis, -MapVesselRollAxis);
		const bool bTyping = IsSlateTextInputFocused();
		SurfacePawn->SetMoveInput(VirtualMoveInput + (bTyping ? FVector2D::ZeroVector : KeyboardMove));
		if (SurfacePawn->IsInSpace())
		{
			const double Lift = (IsInputKeyDown(EKeys::SpaceBar) ? 1.0 : 0.0)
				- (IsInputKeyDown(EKeys::LeftControl) ? 1.0 : 0.0);
			SurfacePawn->SetPackInput(VirtualVerticalInput + (bTyping ? 0.0 : Lift), !bTyping && IsInputKeyDown(EKeys::X));
		}
	}
	else if (ACosmSurfaceFlyer* Flyer = Cast<ACosmSurfaceFlyer>(CurrentPawn))
	{
		Flyer->SetVirtualInputs(
			VirtualMoveInput.X, VirtualMoveInput.Y, VirtualVerticalInput);
	}
}

void ACosmPlayerController::CreateVirtualControlPanel()
{
	if (bVirtualControlPanelCreated || !GEngine || !GEngine->GameViewport)
	{
		return;
	}

	auto MakeLabel = [](const FString& Text, int32 Size, bool bBold) -> TSharedRef<STextBlock>
	{
		return SNew(STextBlock)
			.Text(FText::FromString(Text))
			.Font(FCoreStyle::GetDefaultFontStyle(
				bBold ? TEXT("Bold") : TEXT("Regular"), Size))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.82f, 0.88f, 1.0f, 1.0f)));
	};

	auto MakeButton = [MakeLabel](const FString& Text, TFunction<void()> Action) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.IsFocusable(false)
			.ContentPadding(FMargin(5.0f, 4.0f))
			.OnClicked(FOnClicked::CreateLambda([Action]()
			{
				Action();
				return FReply::Handled();
			}))
			[
				MakeLabel(Text, 11, false)
			];
	};

	auto MakeHoldButton = [MakeLabel](const FString& Text, TFunction<void(bool)> Setter) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.IsFocusable(false)
			.ContentPadding(FMargin(5.0f, 4.0f))
			.OnPressed(FSimpleDelegate::CreateLambda([Setter]()
			{
				Setter(true);
			}))
			.OnReleased(FSimpleDelegate::CreateLambda([Setter]()
			{
				Setter(false);
			}))
			[
				MakeLabel(Text, 11, false)
			];
	};

	// Extra-large, context-sensitive launch button. This is deliberately much
	// bigger than the grid cells: "LAUNCH did nothing" is usually a missed
	// click on a tiny cell at high-DPI.
	auto MakeBigButton = [this](TFunction<FText()> Label, TFunction<void()> Action) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.IsFocusable(false)
			.ContentPadding(FMargin(10.0f, 9.0f))
			.ButtonColorAndOpacity(FLinearColor(0.04f, 0.30f, 0.12f, 0.96f))
			.Visibility(TAttribute<EVisibility>::CreateLambda([this]()
			{
				return IsSurveying() ? EVisibility::Visible : EVisibility::Collapsed;
			}))
			.OnClicked(FOnClicked::CreateLambda([Action]()
			{
				Action();
				return FReply::Handled();
			}))
			[
				SNew(STextBlock)
				.Text(TAttribute<FText>::CreateLambda([Label]()
				{
					return Label();
				}))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 16))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.92f, 1.0f, 0.94f, 1.0f)))
				.Justification(ETextJustify::Center)
			];
	};

	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
	auto AddSection = [Content, MakeLabel](const FString& Text)
	{
		Content->AddSlot()
			.AutoHeight()
			.Padding(FMargin(0.0f, 7.0f, 0.0f, 2.0f))
			[
				MakeLabel(Text, 13, true)
			];
	};
	auto AddRow = [Content](TArray<TSharedRef<SWidget>> Buttons)
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		for (const TSharedRef<SWidget>& Button : Buttons)
		{
			Row->AddSlot()
				.FillWidth(1.0f)
				.Padding(FMargin(2.0f))
				[
					Button
				];
		}
		Content->AddSlot()
			.AutoHeight()
			.Padding(FMargin(0.0f, 1.0f))
			[
				Row
			];
	};

	// Context header.
	TSharedRef<SHorizontalBox> TitleRow = SNew(SHorizontalBox);
	TitleRow->AddSlot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		[
			MakeLabel(TEXT("TEMP CONTROLS"), 15, true)
		];
	TitleRow->AddSlot()
		.AutoWidth()
		[
			MakeButton(TEXT("HIDE"), [this]()
			{
				SetVirtualControlPanelOpen(false);
			})
		];

	TSharedRef<STextBlock> ContextText = SNew(STextBlock)
		.Text(TAttribute<FText>::CreateLambda([this]()
		{
			FString Mode = IsSurveying() ? TEXT("SURFACE") : TEXT("SPACE");
			if (Cast<AVessel>(GetPawn()))
			{
				Mode += TEXT(" / VESSEL");
			}
			else if (Cast<ACosmSurfaceFlyer>(GetPawn()))
			{
				Mode += TEXT(" / AIRCRAFT");
			}
			else if (Cast<ACosmEvaCharacter>(GetPawn()))
			{
				Mode += TEXT(" / EVA");
			}
			return FText::FromString(Mode);
		}))
		.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 12))
		.ColorAndOpacity(FSlateColor(FLinearColor(0.55f, 0.75f, 0.95f, 1.0f)));

	// Context-sensitive big launch button at the top of the panel.
	Content->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 2.0f, 0.0f, 5.0f))
		[
			MakeBigButton(
				[this]()
				{
					const FText Label = GetVirtualLaunchLabel();
					return Label.IsEmpty()
						? FText::FromString(TEXT("LAUNCH")) : Label;
				},
				[this]()
				{
					OnVirtualLaunchClicked();
				})
		];

	Content->AddSlot().AutoHeight()[SNew(SCosmFlightInstruments)
		.Visibility_Lambda([this]() { return !bVabMode && !bEvaMode && GetFlightVessel() ? EVisibility::Visible : EVisibility::Collapsed; })
		.Vessel_Lambda([this]() { return GetFlightVessel(); })];
	Content->AddSlot().AutoHeight()[SNew(SCosmSurveyCruise)
		.Visibility_Lambda([this]() { return Cast<ACosmSurfaceFlyer>(GetPawn()) ? EVisibility::Visible : EVisibility::Collapsed; })
		.Aircraft_Lambda([this]() { return Cast<ACosmSurfaceFlyer>(GetPawn()); })];
	Content->AddSlot().AutoHeight()[SNew(SCosmMissionScript)
		.IsEnabled_Lambda([this]() { return CanIssueFlightCommand(); })
		.Visibility_Lambda([this]() { return !IsSurveying() && !bVabMode && !bEvaMode && GetFlightVessel() ? EVisibility::Visible : EVisibility::Collapsed; })
		.Vessel_Lambda([this]() { return GetFlightVessel(); })];
	Content->AddSlot().AutoHeight()[SNew(SCosmRcsControls)
		.IsEnabled_Lambda([this]() { return CanIssueFlightCommand(); })
		.Visibility_Lambda([this]()
		{
			const AVessel* Ship = Cast<AVessel>(GetPawn());
			return Ship && Ship->HasRcs() ? EVisibility::Visible : EVisibility::Collapsed;
		})
		.Vessel_Lambda([this]() { return Cast<AVessel>(GetPawn()); })];
	Content->AddSlot().AutoHeight()[SNew(SCosmAircraftControls)
		.Visibility_Lambda([this]()
		{
			const AVessel* Ship = GetFlightVessel();
			return Ship && Ship->HasFlightControlSurfaces() ? EVisibility::Visible : EVisibility::Collapsed;
		})
		.Vessel_Lambda([this]() { return GetFlightVessel(); })];
	Content->AddSlot().AutoHeight()[SNew(SCosmLandingControls)
		.Visibility_Lambda([this]() { return !IsSurveying() && !bVabMode && !bEvaMode && GetFlightVessel() ? EVisibility::Visible : EVisibility::Collapsed; })
		.Vessel_Lambda([this]() { return GetFlightVessel(); })];
	Content->AddSlot().AutoHeight()[SNew(SCosmRendezvousControls)
		.Visibility_Lambda([this]() { return !IsSurveying() && !bVabMode && !bEvaMode && GetFlightVessel() ? EVisibility::Visible : EVisibility::Collapsed; })
		.Vessel_Lambda([this]() { return GetFlightVessel(); })
		.Target_Lambda([this]() { return GetNavigationVesselTarget(); })];

	AddSection(TEXT("ACTIONS"));
	AddRow({
		MakeButton(TEXT("LAUNCH"), [this]() { OnVirtualLaunchClicked(); }),
		MakeButton(TEXT("ROCKET"), [this]() { OnBoardRocket(); }),
		MakeButton(TEXT("STAGE"), [this]() { OnMapVesselStage(); })
	});
	AddRow({
		MakeButton(TEXT("CUT"), [this]()
		{
			VirtualThrottleAxis = 0.0f;
			if (Cast<AVessel>(GetPawn()))
			{
				OnMapVesselCutThrottle();
			}
		}),
		MakeButton(TEXT("FLYER"), [this]()
		{
			if (IsSurveying()) { OnBoardRocket(); }
			else { CosmFlyer(); }
		}),
		MakeButton(TEXT("EVA / BOARD"), [this]()
		{
			if (IsSurveying())
			{
				OnPossessNearestVessel();
			}
			else
			{
				OnRequestEva();
			}
		})
	});
	AddRow({
		MakeButton(TEXT("ORB/LAND"), [this]()
		{
			if (IsSurveying())
			{
				OnReturnToSpace();
			}
			else
			{
				OnLandOnSurface();
			}
		}),
		MakeButton(TEXT("MAP"), [this]() { OnToggleOrbitMap(); }),
		MakeButton(TEXT("VESSEL"), [this]() { OnPossessNearestVessel(); }),
		MakeButton(TEXT("ARCH"), [this]() { ToggleArchWindow(); })
	});
	AddRow({
		MakeButton(TEXT("ZOOM+"), [this]() { if (bMapMode && MapPawn) { MapPawn->ZoomBy(1.0f); } else { OnMapZoom(1.0f); } }),
		MakeButton(TEXT("ZOOM-"), [this]() { if (bMapMode && MapPawn) { MapPawn->ZoomBy(-1.0f); } else { OnMapZoom(-1.0f); } })
	});
	AddRow({
		MakeButton(TEXT("SURVEY"), [this]() { OnReturnToSurveyPawn(); }),
		MakeButton(TEXT("RAILS"), [this]() { OnMapVesselToggleManual(); }),
		MakeButton(TEXT("ENTRY"), [this]() { CosmEntry(); })
	});
	AddRow({
		MakeButton(TEXT("SAS"), [this]() { OnMapVesselToggleSas(); }),
		MakeButton(TEXT("SAS+"), [this]() { OnMapVesselCycleSas(); }),
		MakeButton(TEXT("WARP NODE"), [this]() { WarpToManeuverNode(); }),
		MakeButton(TEXT("STOP WARP"), [this]() { CancelTargetWarp(false); })
	});

	AddSection(TEXT("ORBIT"));
	AddRow({
		MakeButton(TEXT("CIRC"), [this]() { CosmCircularize(); }),
		MakeButton(TEXT("160"), [this]() { CosmSetOrbit(160.0f); }),
		MakeButton(TEXT("200"), [this]() { CosmSetOrbit(200.0f); }),
		MakeButton(TEXT("500"), [this]() { CosmSetOrbit(500.0f); })
	});
	AddRow({
		MakeButton(TEXT("HOME 200"), [this]() { CosmHomeOrbit(); })
	});
	AddRow({
		MakeButton(TEXT("1600"), [this]() { CosmSetOrbit(1600.0f); }),
		MakeButton(TEXT("D10"), [this]() { CosmDrop(10.0f); }),
		MakeButton(TEXT("D1"), [this]() { CosmDrop(1.0f); }),
		MakeButton(TEXT("WARP+"), [this]() { OnTimeWarpUp(); })
	});
	AddRow({
		MakeButton(TEXT("WARP-"), [this]() { OnTimeWarpDown(); }),
		MakeButton(TEXT("SPD+"), [this]() { OnFlySpeedUp(); }),
		MakeButton(TEXT("SPD-"), [this]() { OnFlySpeedDown(); }),
		MakeButton(TEXT("BUILD"), [this]() { OnToggleBuildMode(); })
	});
	AddRow({
		MakeButton(TEXT("SAFE ON"), [this]() { CosmWarpSafety(1); }),
		MakeButton(TEXT("SAFE OFF"), [this]() { CosmWarpSafety(0); })
	});
	AddRow({
		MakeButton(TEXT("LOOK L"), [this]() { CosmLookButton(1); }),
		MakeButton(TEXT("LOOK R"), [this]() { CosmLookButton(0); })
	});
	Content->AddSlot()
		.AutoHeight()
		.Padding(FMargin(2.0f, 2.0f))
		[
			SNew(STextBlock)
			.Text_Lambda([this]()
			{
				return FText::FromString(GetLookButtonSummary());
			})
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 10))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.75f, 0.88f, 1.0f, 1.0f)))
		];
	AddRow({
		MakeButton(TEXT("FUEL INF"), [this]() { CosmInfiniteFuel(); }),
		MakeButton(TEXT("HYPER"), [this]() { CosmEscape(); }),
		MakeButton(TEXT("REENTRY"), [this]() { CosmReentryTest(0.0f); })
	});

	AddSection(TEXT("VISUALIZATION [F2]"));
	AddRow({
		MakeButton(TEXT("VESSEL"), [this]() { ToggleVisualizationPanel(ECosmVizPanel::Vessel); }),
		MakeButton(TEXT("ORBIT"), [this]() { ToggleVisualizationPanel(ECosmVizPanel::Orbit); }),
		MakeButton(TEXT("MANEUVER"), [this]() { ToggleVisualizationPanel(ECosmVizPanel::Maneuver); })
	});
	AddRow({
		MakeButton(TEXT("NAV"), [this]() { ToggleVisualizationPanel(ECosmVizPanel::Nav); }),
		MakeButton(TEXT("RENDEZVOUS"), [this]() { ToggleVisualizationPanel(ECosmVizPanel::Rendezvous); }),
		MakeButton(TEXT("AUTOPILOT"), [this]() { ToggleVisualizationPanel(ECosmVizPanel::Autopilot); })
	});
	AddRow({
		MakeButton(TEXT("VIZ HUB [F2]"), [this]() { ToggleVisualizationHub(); }),
		MakeButton(TEXT("STEP"), [this]() { CycleManeuverStep(); }),
		MakeButton(TEXT("CLOSE ALL"), [this]() { CloseAllVisualizationPanels(); })
	});

	AddSection(TEXT("VAB / TRANSFER"));
	Content->AddSlot()
		.AutoHeight()
		.Padding(FMargin(2.0f, 2.0f))
		[
			SNew(STextBlock)
			.Text_Lambda([this]()
			{
				return FText::FromString(GetVabSummary());
			})
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 10))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.65f, 0.82f, 0.95f, 1.0f)))
		];
	AddRow({
		MakeButton(TEXT("STG-"), [this]() { VabConfig.StageCount = FMath::Max(1, VabConfig.StageCount - 1); bVabConfigDirty = true; RebuildVabPreview(); }),
		MakeButton(TEXT("STG+"), [this]() { VabConfig.StageCount = FMath::Min(3, VabConfig.StageCount + 1); bVabConfigDirty = true; RebuildVabPreview(); }),
		MakeButton(TEXT("BST-"), [this]() { VabConfig.BoosterCount = FMath::Max(0, VabConfig.BoosterCount - 2); bVabConfigDirty = true; RebuildVabPreview(); }),
		MakeButton(TEXT("BST+"), [this]() { VabConfig.BoosterCount = FMath::Min(4, VabConfig.BoosterCount + 2); bVabConfigDirty = true; RebuildVabPreview(); })
	});
	AddRow({
		MakeButton(TEXT("TNK-"), [this]() { VabConfig.TankScale = FMath::Max(1, VabConfig.TankScale - 1); bVabConfigDirty = true; RebuildVabPreview(); }),
		MakeButton(TEXT("TNK+"), [this]() { VabConfig.TankScale = FMath::Min(3, VabConfig.TankScale + 1); bVabConfigDirty = true; RebuildVabPreview(); }),
		MakeButton(TEXT("ENG-"), [this]() { VabConfig.CoreEngineCount = FMath::Max(1, VabConfig.CoreEngineCount - 1); bVabConfigDirty = true; RebuildVabPreview(); }),
		MakeButton(TEXT("ENG+"), [this]() { VabConfig.CoreEngineCount = FMath::Min(3, VabConfig.CoreEngineCount + 1); bVabConfigDirty = true; RebuildVabPreview(); })
	});
	AddRow({
		MakeButton(TEXT("STRUT"), [this]()
		{
			VabConfig.StrutCount = VabConfig.StrutCount > 0 ? 0 : 4;
			bVabConfigDirty = true;
			RebuildVabPreview();
			CosmShowMessage(
				VabConfig.StrutCount > 0
					? TEXT("VAB: 4 reinforced struts (weld strength x2.6)")
					: TEXT("VAB: struts removed"),
				FColor(150, 220, 255));
		}),
		MakeButton(TEXT("PAY-"), [this]() { VabConfig.PayloadMassKg = FMath::Max(0.0, VabConfig.PayloadMassKg - 2000.0); bVabConfigDirty = true; RebuildVabPreview(); }),
		MakeButton(TEXT("PAY+"), [this]() { VabConfig.PayloadMassKg = FMath::Min(40000.0, VabConfig.PayloadMassKg + 2000.0); bVabConfigDirty = true; RebuildVabPreview(); }),
		MakeButton(TEXT("APPLY"), [this]() { ApplyVabToControlledCraft(); })
	});
	AddRow({
		MakeButton(TEXT("RESET"), [this]() { ResetVabConfig(); })
	});
	Content->AddSlot()
		.AutoHeight()
		.Padding(FMargin(2.0f, 2.0f))
		[
			SNew(STextBlock)
			.Text_Lambda([this]()
			{
				return FText::FromString(GetTransferSummary());
			})
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 10))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.85f, 0.82f, 0.55f, 1.0f)))
		];
	AddRow({
		MakeButton(TEXT("XFER [6]"), [this]() { CosmTransfer(); }),
		MakeButton(TEXT("AUTO [7]"), [this]() { CosmAutoTransfer(); }),
		MakeButton(TEXT("CLEAR [9]"), [this]() { CosmTransferClear(); })
	});
	AddRow({
		MakeButton(TEXT("x1"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(0); }),
		MakeButton(TEXT("x2"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(1); }),
		MakeButton(TEXT("x3"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(2); }),
		MakeButton(TEXT("x4"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(3); })
	});
	AddRow({
		MakeButton(TEXT("x10"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(4); }),
		MakeButton(TEXT("x100"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(5); }),
		MakeButton(TEXT("x1k"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(6); }),
		MakeButton(TEXT("x10k"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(7); })
	});
	AddRow({
		MakeButton(TEXT("x100k"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(8); }),
		MakeButton(TEXT("TIME 1"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(0); }),
		MakeButton(TEXT("TIME MAX"), [this]() { if (UCosmTimeSubsystem* T = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr) T->SetWarpIndex(UCosmTimeSubsystem::GetWarpRates().Num() - 1); })
	});

	AddSection(TEXT("MISSION"));
	AddRow({
		MakeButton(TEXT("MOON XFER [1]"), [this]() { MissionMoonTransfer(); }),
		MakeButton(TEXT("CAPTURE [2]"), [this]() { MissionCaptureCurrent(); })
	});
	AddRow({
		MakeButton(TEXT("RETURN [3]"), [this]() { MissionReturnHome(); }),
		MakeButton(TEXT("LAND/ORBIT"), [this]()
		{
			if (IsSurveying()) { OnReturnToSpace(); }
			else { OnLandOnSurface(); }
		})
	});
	AddRow({
		MakeButton(TEXT("PLANNER [F3]"), [this]() { ToggleTransferPlanner(); }),
		MakeButton(TEXT("AUTO [7]"), [this]() { CosmAutoTransfer(); })
	});
	AddRow({
		MakeButton(TEXT("LAUNCH PAD"), [this]() { OnVirtualLaunchClicked(); }),
		MakeButton(TEXT("BOARD ROCKET"), [this]() { OnBoardRocket(); }),
		MakeButton(TEXT("STAGE"), [this]() { OnMapVesselStage(); })
	});

	AddSection(TEXT("MANEUVER NODE"));
	Content->AddSlot().AutoHeight()[SNew(SCosmOrbitOperations)
		.IsEnabled_Lambda([this]() { return CanIssueFlightCommand(); })
		.Visibility_Lambda([this]() { return !IsSurveying() && !bVabMode && !bEvaMode && GetFlightVessel() ? EVisibility::Visible : EVisibility::Collapsed; })
		.Vessel_Lambda([this]() { return GetFlightVessel(); })];
	Content->AddSlot()
		.AutoHeight()
		.Padding(FMargin(2.0f, 2.0f))
		[
			SNew(STextBlock)
			.Text_Lambda([this]()
			{
				return FText::FromString(GetManeuverSummary());
			})
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 10))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.82f, 0.66f, 1.0f, 1.0f)))
		];
	AddRow({
		MakeButton(TEXT("NODE"), [this]() { CreateManeuverNode(); }),
		MakeButton(TEXT("NODE+"), [this]() { CosmAddNextNode(); }),
		MakeButton(TEXT("T-"), [this]() { MoveManeuverNodeByStep(-1.0); }),
		MakeButton(TEXT("T+"), [this]() { MoveManeuverNodeByStep(1.0); }),
		MakeButton(TEXT("CLEAR"), [this]() { ClearManeuverNode(); })
	});
	AddRow({
		MakeButton(TEXT("WARP NODE"), [this]() { WarpToManeuverNode(); }),
		MakeButton(TEXT("STOP WARP"), [this]() { CancelTargetWarp(false); }),
		MakeButton(TEXT("AUTO WARP"), [this]()
		{
			bNodeAutoWarp = !bNodeAutoWarp;
			CosmShowMessage(
				bNodeAutoWarp
					? TEXT("Maneuver node auto-warp: ON")
					: TEXT("Maneuver node auto-warp: OFF"),
				FColor(200, 140, 255));
		}),
		MakeButton(TEXT("STAGE-"), [this]() { CycleManeuverStage(-1); }),
		MakeButton(TEXT("STAGE+"), [this]() { CycleManeuverStage(1); })
	});
	AddRow({
		MakeButton(TEXT("PRO-"), [this]() { AdjustManeuverNodeByStep(0, -1.0); }),
		MakeButton(TEXT("PRO+"), [this]() { AdjustManeuverNodeByStep(0, 1.0); }),
		MakeButton(TEXT("NRM-"), [this]() { AdjustManeuverNodeByStep(1, -1.0); }),
		MakeButton(TEXT("NRM+"), [this]() { AdjustManeuverNodeByStep(1, 1.0); })
	});
	AddRow({
		MakeButton(TEXT("RAD-"), [this]() { AdjustManeuverNodeByStep(2, -1.0); }),
		MakeButton(TEXT("RAD+"), [this]() { AdjustManeuverNodeByStep(2, 1.0); }),
		MakeButton(TEXT("EXEC"), [this]() { ExecuteManeuverNode(); }),
		MakeButton(TEXT("MAP"), [this]() { OnToggleOrbitMap(); })
	});

	AddSection(TEXT("MOVE"));
	AddRow({
		MakeHoldButton(TEXT("W"), [this](bool bDown)
		{
			VirtualMoveInput.X += bDown ? 1.0f : -1.0f;
			VirtualMoveInput.X = FMath::Clamp(VirtualMoveInput.X, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("A"), [this](bool bDown)
		{
			VirtualMoveInput.Y += bDown ? -1.0f : 1.0f;
			VirtualMoveInput.Y = FMath::Clamp(VirtualMoveInput.Y, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("S"), [this](bool bDown)
		{
			VirtualMoveInput.X += bDown ? -1.0f : 1.0f;
			VirtualMoveInput.X = FMath::Clamp(VirtualMoveInput.X, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("D"), [this](bool bDown)
		{
			VirtualMoveInput.Y += bDown ? 1.0f : -1.0f;
			VirtualMoveInput.Y = FMath::Clamp(VirtualMoveInput.Y, -1.0f, 1.0f);
		})
	});
	AddRow({
		MakeButton(TEXT("JUMP"), [this]()
		{
			if (ACosmEvaCharacter* Character =
				Cast<ACosmEvaCharacter>(GetPawn()))
			{
				Character->RequestJump();
			}
		}),
		MakeHoldButton(TEXT("UP"), [this](bool bDown)
		{
			VirtualVerticalInput += bDown ? 1.0f : -1.0f;
			VirtualVerticalInput = FMath::Clamp(VirtualVerticalInput, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("DOWN"), [this](bool bDown)
		{
			VirtualVerticalInput += bDown ? -1.0f : 1.0f;
			VirtualVerticalInput = FMath::Clamp(VirtualVerticalInput, -1.0f, 1.0f);
		}),
		MakeButton(TEXT("RESET"), [this]()
		{
			SetControlRotation(FRotator(-15.0, 45.0, 0.0));
		})
	});

	AddSection(TEXT("THROTTLE / VECTOR"));
	AddRow({
		MakeHoldButton(TEXT("THR -"), [this](bool bDown)
		{
			VirtualThrottleAxis = bDown ? -1.0f : 0.0f;
		}),
		MakeButton(TEXT("CUT"), [this]()
		{
			VirtualThrottleAxis = 0.0f;
			if (Cast<AVessel>(GetPawn()))
			{
				OnMapVesselCutThrottle();
			}
		}),
		MakeHoldButton(TEXT("THR +"), [this](bool bDown)
		{
			VirtualThrottleAxis = bDown ? 1.0f : 0.0f;
		}),
		MakeButton(TEXT("FULL"), [this]()
		{
			VirtualThrottleAxis = 0.0f;
			CosmLaunch();
		})
	});
	AddRow({
		MakeHoldButton(TEXT("ROLL L"), [this](bool bDown)
		{
			VirtualAttitudeInput.X += bDown ? -1.0f : 1.0f;
			VirtualAttitudeInput.X = FMath::Clamp(VirtualAttitudeInput.X, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("ROLL R"), [this](bool bDown)
		{
			VirtualAttitudeInput.X += bDown ? 1.0f : -1.0f;
			VirtualAttitudeInput.X = FMath::Clamp(VirtualAttitudeInput.X, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("PIT U"), [this](bool bDown)
		{
			VirtualAttitudeInput.Y += bDown ? 1.0f : -1.0f;
			VirtualAttitudeInput.Y = FMath::Clamp(VirtualAttitudeInput.Y, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("PIT D"), [this](bool bDown)
		{
			VirtualAttitudeInput.Y += bDown ? -1.0f : 1.0f;
			VirtualAttitudeInput.Y = FMath::Clamp(VirtualAttitudeInput.Y, -1.0f, 1.0f);
		})
	});
	AddRow({
		MakeHoldButton(TEXT("YAW L"), [this](bool bDown)
		{
			VirtualYawInput += bDown ? -1.0f : 1.0f;
			VirtualYawInput = FMath::Clamp(VirtualYawInput, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("YAW R"), [this](bool bDown)
		{
			VirtualYawInput += bDown ? 1.0f : -1.0f;
			VirtualYawInput = FMath::Clamp(VirtualYawInput, -1.0f, 1.0f);
		}),
		MakeButton(TEXT("VEC 0"), [this]()
		{
			VirtualAttitudeInput = FVector2D::ZeroVector;
			VirtualYawInput = 0.0f;
		}),
		MakeButton(TEXT("STAGE"), [this]() { OnMapVesselStage(); })
	});

	AddSection(TEXT("CAMERA / MAP"));
	AddRow({
		MakeHoldButton(TEXT("LOOK L"), [this](bool bDown)
		{
			VirtualLookInput.X += bDown ? -1.0f : 1.0f;
			VirtualLookInput.X = FMath::Clamp(VirtualLookInput.X, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("LOOK R"), [this](bool bDown)
		{
			VirtualLookInput.X += bDown ? 1.0f : -1.0f;
			VirtualLookInput.X = FMath::Clamp(VirtualLookInput.X, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("LOOK U"), [this](bool bDown)
		{
			VirtualLookInput.Y += bDown ? 1.0f : -1.0f;
			VirtualLookInput.Y = FMath::Clamp(VirtualLookInput.Y, -1.0f, 1.0f);
		}),
		MakeHoldButton(TEXT("LOOK D"), [this](bool bDown)
		{
			VirtualLookInput.Y += bDown ? -1.0f : 1.0f;
			VirtualLookInput.Y = FMath::Clamp(VirtualLookInput.Y, -1.0f, 1.0f);
		})
	});
	AddRow({
		MakeButton(TEXT("MAP L"), [this]() { RotateMap(-60.0f, 0.0f); }),
		MakeButton(TEXT("MAP R"), [this]() { RotateMap(60.0f, 0.0f); }),
		MakeButton(TEXT("MAP U"), [this]() { RotateMap(0.0f, 40.0f); }),
		MakeButton(TEXT("MAP D"), [this]() { RotateMap(0.0f, -40.0f); })
	});
	AddRow({
		MakeButton(TEXT("FOCUS"), [this]() { OnMapCycleFocus(); }),
		MakeButton(TEXT("REFIT"), [this]() { OnMapRefit(); }),
		MakeButton(TEXT("ZOOM+"), [this]() { if (bMapMode && MapPawn) { MapPawn->ZoomBy(1.0f); } else { OnMapZoom(1.0f); } }),
		MakeButton(TEXT("ZOOM-"), [this]() { if (bMapMode && MapPawn) { MapPawn->ZoomBy(-1.0f); } else { OnMapZoom(-1.0f); } })
	});

	TSharedRef<SScrollBox> Scroll = SNew(SScrollBox);
	Scroll->AddSlot()
		[
			Content
		];

	TSharedRef<SVerticalBox> PanelBody = SNew(SVerticalBox);
	PanelBody->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f))
		[
			TitleRow
		];
	PanelBody->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 2.0f))
		[
			ContextText
		];
	PanelBody->AddSlot()
		.FillHeight(1.0f)
		[
			Scroll
		];

	TSharedRef<SBox> PanelBox = SNew(SBox)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(0.0f, 0.0f, 44.0f, 100.0f))
		.Visibility(TAttribute<EVisibility>::CreateLambda([this]()
		{
			// SelfHitTestInvisible keeps the full-screen SBox from swallowing
			// right-drag over the viewport; the panel's child border/buttons
			// remain hit-testable.
			return bVirtualControlPanelOpen
				? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
		}));
	PanelBox->SetContent(
		SNew(SBox).WidthOverride(470.0f).MaxDesiredHeight(600.0f)
		[
			SNew(SBorder)
			.BorderBackgroundColor(FLinearColor(0.015f, 0.025f, 0.04f, 0.93f))
			.Padding(FMargin(10.0f))
			[
				PanelBody
			]
		]);

	TSharedRef<SBox> ToggleBox = SNew(SBox)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(0.0f, 0.0f, 44.0f, 100.0f))
		.Visibility(TAttribute<EVisibility>::CreateLambda([this]()
		{
			// Same as the panel: only the CONTROLS button may capture clicks.
			return bVirtualControlPanelOpen
				? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible;
		}));
	ToggleBox->SetContent(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SButton)
			.IsFocusable(false)
			.ContentPadding(FMargin(16.0f, 10.0f))
			.ButtonColorAndOpacity(FLinearColor(0.03f, 0.10f, 0.18f, 0.95f))
			.OnClicked(FOnClicked::CreateLambda([this]()
			{
				SetVirtualControlPanelOpen(true);
				return FReply::Handled();
			}))
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("CONTROLS")))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 14))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.9f, 0.95f, 1.0f, 1.0f)))
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f))
		[
			SNew(SButton)
			.IsFocusable(false)
			.ContentPadding(FMargin(16.0f, 8.0f))
			.ButtonColorAndOpacity(FLinearColor(0.12f, 0.05f, 0.02f, 0.95f))
			.OnClicked(FOnClicked::CreateLambda([this]()
			{
				ToggleDevConsole();
				return FReply::Handled();
			}))
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("CONSOLE")))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 12))
				.ColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.82f, 0.55f, 1.0f)))
			]
		]);

	VirtualControlPanel = PanelBox;
	VirtualControlPanelToggle = ToggleBox;
	GEngine->GameViewport->AddViewportWidgetContent(PanelBox, 120);
	GEngine->GameViewport->AddViewportWidgetContent(ToggleBox, 119);
	bVirtualControlPanelCreated = true;

	// Cursor + GameAndUI so every control is clickable. Mouse look is available
	// through RMB or the LOOK buttons, so the HUD never steals the cursor.
	bShowMouseCursor = true;
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	if (GEngine && GEngine->GameViewport)
	{
		InputMode.SetWidgetToFocus(GEngine->GameViewport->GetGameViewportWidget());
	}
	SetInputMode(InputMode);
}

void ACosmPlayerController::CreateFlightHud()
{
	if (FlightHudRoot || !GEngine || !GEngine->GameViewport)
	{
		return;
	}

	auto GetHudVessel = [this]() -> AVessel*
	{
		return bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	};
	auto AddSasButton = [this, GetHudVessel](
		TSharedRef<SUniformGridPanel> Grid, int32 Row, int32 Col,
		const TCHAR* Label, int32 Mode)
	{
		Grid->AddSlot(Col, Row)
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.IsEnabled_Lambda([this]() { return CanIssueFlightCommand(); })
			.OnClicked_Lambda([this, GetHudVessel, Mode]()
			{
				if (AVessel* V = GetHudVessel())
				{
					V->SetSasMode(Mode);
				}
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(FText::FromString(Label))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				.ColorAndOpacity_Lambda([this, GetHudVessel, Mode]()
				{
					AVessel* V = GetHudVessel();
					const bool bActive = V
						&& static_cast<int32>(V->GetSasMode()) == Mode;
					return FSlateColor(bActive
						? FLinearColor(0.35f, 1.0f, 0.55f, 1.0f)
						: FLinearColor(0.72f, 0.82f, 0.95f, 1.0f));
				})
			]
		];
	};

	NavBallBox = SNew(SBorder)
		.BorderBackgroundColor(FLinearColor(0.012f, 0.022f, 0.038f, 0.94f))
		.Padding(FMargin(0.0f))
		[
			SNew(SBox)
			.WidthOverride(235.0f)
			.HeightOverride(235.0f)
			[
				SNew(SCosmNavBall).Controller(this)
			]
		];

	TSharedRef<SVerticalBox> SasBody = SNew(SVerticalBox);
	SasBody->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT("SAS")))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.55f, 0.82f, 1.0f, 1.0f)))
		];
	SasBody->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 3.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(FMargin(0.0f, 0.0f, 2.0f, 0.0f))
			[
				SNew(SButton)
				.IsEnabled_Lambda([this]() { return CanIssueFlightCommand(); })
				.OnClicked_Lambda([this, GetHudVessel]()
				{
					if (AVessel* V = GetHudVessel())
					{
						V->ToggleSas();
					}
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text_Lambda([this, GetHudVessel]()
					{
						AVessel* V = GetHudVessel();
						return FText::FromString(V && V->IsSasEnabled()
							? TEXT("SAS ON") : TEXT("SAS OFF"));
					})
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(FMargin(2.0f, 0.0f, 0.0f, 0.0f))
			[
				SNew(SButton)
				.IsEnabled_Lambda([this]() { return CanIssueFlightCommand(); })
				.OnClicked_Lambda([this, GetHudVessel]()
				{
					if (AVessel* V = GetHudVessel())
					{
						V->CycleSasMode();
					}
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("MODE +")))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				]
			]
		];
	SasBody->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 2.0f))
		[
			SNew(STextBlock)
			.Text_Lambda([this, GetHudVessel]()
			{
				AVessel* V = GetHudVessel();
				return FText::FromString(V
					? V->GetSasModeName() : TEXT("NO VESSEL"));
			})
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.95f, 0.82f, 0.38f, 1.0f)))
		];

	TSharedRef<SUniformGridPanel> SasGrid = SNew(SUniformGridPanel)
		.SlotPadding(FMargin(2.0f));
	AddSasButton(SasGrid, 0, 0, TEXT("STA"), 1);
	AddSasButton(SasGrid, 0, 1, TEXT("PRO"), 2);
	AddSasButton(SasGrid, 0, 2, TEXT("RET"), 3);
	AddSasButton(SasGrid, 1, 0, TEXT("RAD+"), 4);
	AddSasButton(SasGrid, 1, 1, TEXT("RAD-"), 5);
	AddSasButton(SasGrid, 1, 2, TEXT("NRM"), 6);
	AddSasButton(SasGrid, 2, 0, TEXT("A-NRM"), 7);
	AddSasButton(SasGrid, 2, 1, TEXT("NODE"), 8);
	AddSasButton(SasGrid, 2, 2, TEXT("A-NODE"), 9);
	AddSasButton(SasGrid, 3, 0, TEXT("TGT"), 10);
	AddSasButton(SasGrid, 3, 1, TEXT("A-TGT"), 11);
	AddSasButton(SasGrid, 3, 2, TEXT("OFF"), 0);
	SasBody->AddSlot().AutoHeight()[SasGrid];

	TSharedRef<SVerticalBox> NodeBody = SNew(SVerticalBox);
	NodeBody->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 3.0f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT("MANEUVER NODE")))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.90f, 0.62f, 1.0f, 1.0f)))
		];
	NodeBody->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 3.0f))
		[
			SNew(STextBlock)
			.Text_Lambda([this]()
			{
				return FText::FromString(GetActiveNodeDeltaSummary());
			})
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.82f, 0.86f, 0.95f, 1.0f)))
		];

	TSharedRef<SUniformGridPanel> NodeGrid = SNew(SUniformGridPanel)
		.SlotPadding(FMargin(2.0f));
	auto AddNodeButton = [this, NodeGrid](
		int32 Row, int32 Col, const TCHAR* Label, TFunction<void()> Action)
	{
		NodeGrid->AddSlot(Col, Row)
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.OnClicked_Lambda([Action]()
			{
				Action();
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(FText::FromString(Label))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 7))
			]
		];
	};
	AddNodeButton(0, 0, TEXT("P-"), [this]() { AdjustManeuverNodeByStep(0, -1.0); });
	AddNodeButton(0, 1, TEXT("P+"), [this]() { AdjustManeuverNodeByStep(0, 1.0); });
	AddNodeButton(0, 2, TEXT("N-"), [this]() { AdjustManeuverNodeByStep(1, -1.0); });
	AddNodeButton(0, 3, TEXT("N+"), [this]() { AdjustManeuverNodeByStep(1, 1.0); });
	AddNodeButton(1, 0, TEXT("R-"), [this]() { AdjustManeuverNodeByStep(2, -1.0); });
	AddNodeButton(1, 1, TEXT("R+"), [this]() { AdjustManeuverNodeByStep(2, 1.0); });
	AddNodeButton(1, 2, TEXT("T-"), [this]() { MoveManeuverNodeByStep(-1.0); });
	AddNodeButton(1, 3, TEXT("T+"), [this]() { MoveManeuverNodeByStep(1.0); });
	AddNodeButton(2, 0, TEXT("WARP"), [this]() { WarpToManeuverNode(); });
	AddNodeButton(2, 1, TEXT("EXEC"), [this]() { ExecuteManeuverNode(); });
	AddNodeButton(2, 2, TEXT("CLEAR"), [this]() { ClearManeuverNode(); });
	AddNodeButton(2, 3, TEXT("STOP"), [this]() { StopNodeBurn(true); });
	AddNodeButton(3, 0, TEXT("AUTO BURN"), [this]() { StartNodeBurn(true); });
	AddNodeButton(3, 1, TEXT("MAN BURN"), [this]() { StartNodeBurn(false); });
	AddNodeButton(3, 2, TEXT("AUTO WARP"), [this]()
	{
		bNodeAutoWarp = !bNodeAutoWarp;
		CosmShowMessage(
			bNodeAutoWarp
				? TEXT("Maneuver node auto-warp: ON")
				: TEXT("Maneuver node auto-warp: OFF"),
			FColor(200, 140, 255));
	});
	AddNodeButton(3, 3, TEXT("NODE+"), [this]() { CosmAddNextNode(); });
	AddNodeButton(4, 0, TEXT("STAGE-"), [this]() { CycleManeuverStage(-1); });
	AddNodeButton(4, 1, TEXT("STAGE+"), [this]() { CycleManeuverStage(1); });
	NodeBody->AddSlot().AutoHeight()[NodeGrid];

	// RCS master switch and held translation buttons, stacked beside SAS.
	auto GetRcsStatusText = [GetHudVessel]() -> FText
	{
		AVessel* V = GetHudVessel();
		if (!V) { return FText::FromString(TEXT("NO VESSEL")); }
		if (!V->HasRcs()) { return FText::FromString(TEXT("NO RCS JETS")); }
		if (!V->IsRcsEnabled()) { return FText::FromString(TEXT("OFF - PRESS R")); }
		if (V->IsDocked()) { return FText::FromString(TEXT("DOCKED")); }
		if (!V->HasElectricalPower()) { return FText::FromString(TEXT("NO POWER")); }
		if (V->GetLastRcsStepFraction() > 0.0)
		{
			const auto& Output = V->GetLastRcsOutput();
			const bool bTurn = !Output.TorqueLocalNm.IsNearlyZero(0.1);
			const bool bMove = V->HasRcsTranslationInput() || V->GetRcsRemainingSec() > 0.0;
			return FText::FromString(bTurn ? (bMove ? TEXT("MOVE + TURN") : TEXT("TURN")) : TEXT("FIRING"));
		}
		return FText::FromString(TEXT("READY - HOLD KEYS"));
	};
	auto GetRcsStatusColor = [GetHudVessel]() -> FSlateColor
	{
		AVessel* V = GetHudVessel();
		if (!V || !V->HasRcs())
		{
			return FSlateColor(FLinearColor(0.55f, 0.60f, 0.68f, 1.0f));
		}
		if (!V->IsRcsEnabled())
		{
			return FSlateColor(FLinearColor(1.0f, 0.62f, 0.35f, 1.0f));
		}
		if (V->IsDocked() || !V->HasElectricalPower())
		{
			return FSlateColor(FLinearColor(1.0f, 0.45f, 0.40f, 1.0f));
		}
		return FSlateColor(FLinearColor(0.45f, 0.95f, 0.62f, 1.0f));
	};

	TSharedRef<SVerticalBox> RcsBody = SNew(SVerticalBox);
	RcsBody->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("RCS")))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
				.ColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.72f, 0.38f, 1.0f)))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("[R]")))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.68f, 0.72f, 0.80f, 1.0f)))
			]
		];
	RcsBody->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 3.0f))
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.IsFocusable(false)
			.IsEnabled_Lambda([this, GetHudVessel]()
			{
				AVessel* V = GetHudVessel();
				return CanIssueFlightCommand() && V && V->HasRcs() && !V->IsDocked();
			})
			.OnClicked_Lambda([this]()
			{
				OnToggleRcs();
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text_Lambda([GetHudVessel]()
				{
					AVessel* V = GetHudVessel();
					return FText::FromString(V && V->IsRcsEnabled()
						? TEXT("RCS ON") : TEXT("RCS OFF"));
				})
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				.ColorAndOpacity_Lambda([GetHudVessel]()
				{
					AVessel* V = GetHudVessel();
					return FSlateColor(V && V->IsRcsEnabled()
						? FLinearColor(0.35f, 1.0f, 0.55f, 1.0f)
						: FLinearColor(1.0f, 0.55f, 0.38f, 1.0f));
				})
			]
		];
	RcsBody->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 3.0f))
		[
			SNew(STextBlock)
			.Text_Lambda(GetRcsStatusText)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity_Lambda(GetRcsStatusColor)
		];

	TSharedRef<SUniformGridPanel> RcsGrid = SNew(SUniformGridPanel)
		.SlotPadding(FMargin(2.0f));
	auto AddRcsAxisButton = [this, GetHudVessel, RcsGrid](
		int32 Row, int32 Col, const TCHAR* Label, const FVector& Axis)
	{
		RcsGrid->AddSlot(Col, Row)
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.IsFocusable(false)
			.IsEnabled_Lambda([this, GetHudVessel]()
			{
				AVessel* V = GetHudVessel();
				return CanIssueFlightCommand() && V && V->HasRcs() && V->IsRcsEnabled()
					&& V->HasElectricalPower() && !V->IsDocked();
			})
			.OnPressed(FSimpleDelegate::CreateLambda([this, Axis]()
			{
				VirtualRcsTranslation = Axis;
			}))
			.OnReleased(FSimpleDelegate::CreateLambda([this]()
			{
				VirtualRcsTranslation = FVector::ZeroVector;
			}))
			[
				SNew(STextBlock)
				.Text(FText::FromString(Label))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 7))
				.ColorAndOpacity_Lambda([GetHudVessel]()
				{
					AVessel* V = GetHudVessel();
					const bool bReady = V && V->HasRcs() && V->IsRcsEnabled()
						&& V->HasElectricalPower() && !V->IsDocked();
					return FSlateColor(bReady
						? FLinearColor(0.82f, 0.90f, 1.0f, 1.0f)
						: FLinearColor(0.48f, 0.52f, 0.60f, 1.0f));
				})
			]
		];
	};
	// KSP translation cluster: H/N forward/back, J/L left/right, I down, K up.
	AddRcsAxisButton(0, 0, TEXT("FWD [H]"), FVector::ForwardVector);
	AddRcsAxisButton(0, 1, TEXT("BACK [N]"), -FVector::ForwardVector);
	AddRcsAxisButton(1, 0, TEXT("LEFT [J]"), -FVector::RightVector);
	AddRcsAxisButton(1, 1, TEXT("RIGHT [L]"), FVector::RightVector);
	AddRcsAxisButton(2, 0, TEXT("DOWN [I]"), -FVector::UpVector);
	AddRcsAxisButton(2, 1, TEXT("UP [K]"), FVector::UpVector);
	RcsBody->AddSlot().AutoHeight()[RcsGrid];

	SasPanelBox = SNew(SBorder)
		.BorderBackgroundColor(FLinearColor(0.015f, 0.025f, 0.04f, 0.90f))
		.Padding(FMargin(7.0f))
		[
			SasBody
		];
	RcsPanelBox = SNew(SBorder)
		.BorderBackgroundColor(FLinearColor(0.032f, 0.024f, 0.014f, 0.90f))
		.Padding(FMargin(7.0f))
		[
			RcsBody
		];
	NodePanelBox = SNew(SBorder)
		.BorderBackgroundColor(FLinearColor(0.03f, 0.015f, 0.04f, 0.92f))
		.Padding(FMargin(7.0f))
		[
			NodeBody
		];
	AircraftPanelBox = SNew(SBorder)
		.BorderBackgroundColor(FLinearColor(0.032f, 0.024f, 0.014f, 0.92f))
		.Padding(FMargin(7.0f))
		[
			SNew(SCosmAircraftControls)
			.Vessel_Lambda([this]() { return GetFlightVessel(); })
		];

	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	Row->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Bottom)
		[
			NavBallBox.ToSharedRef()
		];
	Row->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(8.0f, 0.0f, 0.0f, 0.0f))
		[
			SasPanelBox.ToSharedRef()
		];
	Row->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(8.0f, 0.0f, 0.0f, 0.0f))
		[
			RcsPanelBox.ToSharedRef()
		];
	Row->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(8.0f, 0.0f, 0.0f, 0.0f))
		[
			AircraftPanelBox.ToSharedRef()
		];
	Row->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(8.0f, 0.0f, 0.0f, 4.0f))
		[
			NodePanelBox.ToSharedRef()
		];

	TSharedRef<SBox> Root = SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 12.0f))
		[
			Row
		];
	Root->SetVisibility(EVisibility::SelfHitTestInvisible);
	GEngine->GameViewport->AddViewportWidgetContent(Root, 100);
	FlightHudRoot = Root;
	RefreshFlightHudVisibility();
}

void ACosmPlayerController::RemoveFlightHud()
{
	if (FlightHudRoot.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(
			FlightHudRoot.ToSharedRef());
	}
	FlightHudRoot.Reset();
	NavBallBox.Reset();
	SasPanelBox.Reset();
	RcsPanelBox.Reset();
	AircraftPanelBox.Reset();
	NodePanelBox.Reset();
}

void ACosmPlayerController::RefreshFlightHudVisibility()
{
	if (!FlightHudRoot.IsValid())
	{
		return;
	}
	AVessel* V = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	const bool bShowFlight = V && !bMapMode && !IsSurveying() && !bEvaMode;
	if (NavBallBox.IsValid())
	{
		NavBallBox->SetVisibility(
			bShowFlight ? EVisibility::Visible : EVisibility::Collapsed);
	}
	if (SasPanelBox.IsValid())
	{
		SasPanelBox->SetVisibility(
			bShowFlight ? EVisibility::Visible : EVisibility::Collapsed);
	}
	if (RcsPanelBox.IsValid())
	{
		RcsPanelBox->SetVisibility(
			bShowFlight ? EVisibility::Visible : EVisibility::Collapsed);
	}
	if (AircraftPanelBox.IsValid())
	{
		AircraftPanelBox->SetVisibility(
			(bShowFlight && V && V->HasFlightControlSurfaces()) ? EVisibility::Visible : EVisibility::Collapsed);
	}
	if (!bShowFlight)
	{
		// A hidden HUD button must not keep holding a translation command.
		VirtualRcsTranslation = FVector::ZeroVector;
	}
	const bool bShowNode = GetFlightState().ActiveManeuverNode.bValid
		&& (bMapMode || (V && !IsSurveying() && !bEvaMode));
	if (NodePanelBox.IsValid())
	{
		NodePanelBox->SetVisibility(
			bShowNode ? EVisibility::Visible : EVisibility::Collapsed);
	}
	FlightHudRoot->SetVisibility(
		(bShowFlight || bShowNode)
			? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed);
}

FString ACosmPlayerController::GetActiveNodeDeltaSummary() const
{
	FCosmManeuverNode Node;
	if (!GetSelectedManeuverNode(Node))
	{
		return TEXT("NO NODE - click the orbit");
	}
	FString State;
	if (GetFlightState().bNodeBurnActive)
	{
		State = GetFlightState().bNodeBurnWaiting ? TEXT(" WARP")
			: (GetFlightState().bNodeBurnAligning ? TEXT(" ALIGN") : TEXT(" BURN"));
	}
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	const double Now = Time ? Time->GetUniverseTime() : 0.0;
	const double Remaining = Node.NodeTimeSec - Now;
	const int32 Count = FMath::Max(GetManeuverStageCount(), 1);

	// Per-node AUTO BURN uses the selected stage timing; NEXT is only the
	// suggested queue head.
	FString Timing;
	double BurnSec = 0.0;
	double LeadSec = 0.0;
	if (GetNodeBurnTimingFor(Node, BurnSec, LeadSec))
	{
		const double IgnitionRemaining = Remaining - LeadSec;
		Timing = FString::Printf(
			TEXT("  BURN %.1fs  IGN T%s"),
			BurnSec,
			*CosmTransferPlanner::FormatDuration(FMath::Max(IgnitionRemaining, 0.0)));
	}
	FString NextLine;
	FCosmManeuverNode Next;
	if (GetNextManeuverNode(Next))
	{
		NextLine = FString::Printf(
			TEXT("\nNEXT 1  dV %.0f"),
			Next.DeltaVMps.Size());
	}

	return FString::Printf(
		TEXT("EDIT %d/%d  T%s  dV %.0f m/s\nP %.0f  N %.0f  R %.0f%s  AUTO WARP %s%s%s\nSTEP %.1f m/s  (Shift x0.1  Ctrl x0.01)"),
		GetFlightState().SelectedManeuverStage + 1, Count,
		*CosmTransferPlanner::FormatDuration(FMath::Max(Remaining, 0.0)),
		Node.DeltaVMps.Size(),
		Node.ProgradeMps, Node.NormalMps, Node.RadialMps,
		*Timing,
		bNodeAutoWarp ? TEXT("ON") : TEXT("OFF"),
		*State, *NextLine, GetManeuverStepMps() * GetManeuverFineModifierScale());
}

bool ACosmPlayerController::GetNodeBurnTiming(
	double& OutBurnSec, double& OutLeadSec) const
{
	FCosmManeuverNode Next;
	if (!GetNextManeuverNode(Next))
	{
		OutBurnSec = 0.0;
		OutLeadSec = 0.0;
		return false;
	}
	return GetNodeBurnTimingFor(Next, OutBurnSec, OutLeadSec);
}

bool ACosmPlayerController::GetNodeBurnTimingFor(
	const FCosmManeuverNode& Node, double& OutBurnSec, double& OutLeadSec) const
{
	const AVessel* Vessel = GetFlightVessel();
	return Vessel && UCosmFlightControlSubsystem::GetNodeBurnTiming(*Vessel, Node, OutBurnSec, OutLeadSec);
}

void ACosmPlayerController::StartNodeBurn(bool bAutoThrottle, ECosmFlightCommandSource Source)
{
	FCosmManeuverNode Node;
	if (!GetSelectedManeuverNode(Node))
	{
		CosmShowMessage(TEXT("Create a maneuver node first"), FColor::Orange);
		return;
	}
	TArray<FCosmManeuverNode> FollowUpStages;
	TArray<FCosmManeuverNode> AllStages;
	GetManeuverNodeChain(AllStages);
	for (int32 Index = GetFlightState().SelectedManeuverStage + 1;
		Index < AllStages.Num(); ++Index)
	{
		FollowUpStages.Add(AllStages[Index]);
	}
	StartNodeBurnNode(Node, bAutoThrottle, bNodeAutoWarp, FollowUpStages, Source);
}

void ACosmPlayerController::StartNodeBurnNode(const FCosmManeuverNode& Node, bool bAutoThrottle,
	bool bForceAutoWarp, const TArray<FCosmManeuverNode>& FollowUpStages, ECosmFlightCommandSource Source)
{
	AVessel* Vessel = GetFlightVessel();
	if (!Vessel)
	{
		CosmShowMessage(TEXT("Possess a space vessel first"), FColor::Orange);
		return;
	}
	UCosmFlightControlSubsystem* Control = GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
	double BurnSec = 0.0;
	FString Error;
	if (!Control->BeginNodeBurn(*Vessel, Node, bAutoThrottle, bForceAutoWarp, FollowUpStages, BurnSec, Error, Source))
	{
		CosmShowMessage(Error, FColor::Orange);
		return;
	}
	if (bMapMode)
	{
		CloseMapMode();
	}
	// Closing the map re-possesses the vessel and AVessel::PossessedBy drops it
	// off rails (manual override). An armed auto-warp burn must be back on the
	// analytic conic before the warp check below; otherwise the first AUTO BURN
	// click from the map skipped the wait/warp and started aligning at 1x.
	{
		FCosmVesselFlightState& Armed = Control->EditState(Vessel);
		if (Armed.bNodeBurnWaiting && bForceAutoWarp && !Vessel->IsOnRails())
		{
			Vessel->ToggleManual();
		}
	}
	CameraRig->ResetAnchor();
	FCosmVesselFlightState& Flight = Control->EditState(Vessel);
	UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
	const double WaitSec = Flight.NodeBurnIgnitionTime - Time->GetUniverseTime();
	if (Flight.bWarpToTransferWindow)
	{
		CancelTargetWarp(true);
	}

	UE_LOG(LogTemp, Display,
		TEXT("CosmNodeBurn: request stage=%d/%d dV=%.0f T-%.0f autoWarp=%d"),
		Flight.SelectedManeuverStage + 1, GetManeuverStageCount(),
		Node.DeltaVMps.Size(), WaitSec, bForceAutoWarp ? 1 : 0);

	if (Flight.bNodeBurnWaiting)
	{
		if (bForceAutoWarp && Vessel->IsOnRails())
		{
			BeginTargetWarp(*Time, *Vessel, Flight.NodeBurnIgnitionTime);
			UE_LOG(LogTemp, Display,
				TEXT("CosmNodeBurn: warp engaged ignition T-%.0f s cap=%.0f index=%d rails=%d"),
				WaitSec, CurrentSafetyWarpCap,
				Time->GetWarpRateIndex(), Vessel->IsOnRails() ? 1 : 0);
			CosmShowMessage(
				FString::Printf(
					TEXT("Node burn: warp to ignition in %s  (burn %.1fs)"),
					*CosmTransferPlanner::FormatDuration(WaitSec), BurnSec),
				FColor(210, 160, 255));
			return;
		}
		if (!bForceAutoWarp)
		{
			// Per-node AUTO BURN is armed even when auto-warp is off. The
			// burn waits at 1x until the node; WARP can still advance to it.
			UE_LOG(LogTemp, Display,
				TEXT("CosmNodeBurn: armed stage=%d/%d T-%.0f autoWarp=0 waiting=1"),
				Flight.SelectedManeuverStage + 1, GetManeuverStageCount(),
				WaitSec);
			CosmShowMessage(
				FString::Printf(
					TEXT("AUTO BURN armed: T-%s, auto warp OFF (waiting at 1x)"),
					*CosmTransferPlanner::FormatDuration(WaitSec)),
				FColor(150, 235, 180));
			return;
		}
		// Below the atmosphere/rails unavailable: coast and align as soon as
		// possible rather than pretending to warp.
		Flight.bNodeBurnWaiting = false;
		CosmShowMessage(
			TEXT("Cannot enter rails for warp; aligning at current time"),
			FColor::Orange);
	}

	if (Vessel->IsOnRails())
	{
		Vessel->ToggleManual();
	}
	Flight.bNodeBurnAligning = true;
	CosmShowMessage(
		FString::Printf(
			TEXT("Node burn %s: align %s, burn %.1fs"),
			bAutoThrottle ? TEXT("AUTO") : TEXT("MANUAL"),
			*CosmTransferPlanner::FormatDuration(FMath::Max(WaitSec, 0.0)), BurnSec),
		FColor(210, 160, 255));
}

void ACosmPlayerController::StopNodeBurn(bool bCutThrottle)
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("StopNodeBurn"), TEXT("Node"));
	if (GetFlightState().bWarpToTargetActive)
	{
		CancelTargetWarp(true);
	}
	GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->CancelNodeBurn(GetFlightVessel(), bCutThrottle);
}

void ACosmPlayerController::UpdateNodeBurn()
{
	AVessel* Vessel = GetFlightVessel();
	if (!Vessel)
	{
		return;
	}
	FCosmVesselFlightState& Flight = GetFlightState();
	if (Flight.bAutoTransferBurn || Flight.HasRunningScript() || Flight.HasGuidanceTask())
	{
		return;
	}
	if (Flight.bManualThrottleHintPending)
	{
		Flight.bManualThrottleHintPending = false;
		CosmShowMessage(TEXT("NODE ALIGNED - throttle up (W) to burn"), FColor(210, 160, 255));
	}
	if (Flight.CompletedBurn.IsSet())
	{
		FCosmNodeBurnOutcome Outcome = MoveTemp(Flight.CompletedBurn.GetValue());
		Flight.CompletedBurn.Reset();
		if (Flight.bWarpToTargetActive)
		{
			CancelTargetWarp(true);
		}
		ClearManeuverNode();
		if (!Outcome.Error.IsEmpty())
		{
			CosmShowMessage(Outcome.Error, FColor::Orange);
			return;
		}
		if (!Outcome.FollowUpStages.IsEmpty())
		{
			if (!Vessel->IsOnRails())
			{
				Vessel->ToggleManual();
			}
			SetManeuverStages(Outcome.FollowUpStages);
			Flight.SelectedManeuverStage = 0;
			RebuildManeuverChain(0);
			FCosmManeuverNode Next;
			if (GetNextManeuverNode(Next))
			{
				CosmShowMessage(FString::Printf(TEXT("NEXT NODE  %s"), *Next.Status), FColor(180, 225, 255));
			}
		}
		CosmShowMessage(FString::Printf(TEXT("NODE BURN COMPLETE  %.0f/%.0f m/s (total %.0f)"),
			Outcome.ProgressMps, Outcome.TargetMps, Outcome.TotalMps), FColor(130, 245, 170));
		return;
	}

	UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
	// A stalled node-burn warp used to be silent: the gate below has four
	// conditions and only "not on rails" leaves no trace in the log.
	if (Time && Flight.bNodeBurnWaiting)
	{
		static double LastDiagWallSec = -100.0;
		const double Wall = GetWorld()->GetRealTimeSeconds();
		if (Wall - LastDiagWallSec >= 1.0)
		{
			LastDiagWallSec = Wall;
			UE_LOG(LogTemp, Warning,
				TEXT("CosmNodeWarp: force=%d auto=%d warpActive=%d rails=%d now=%.1f ignition=%.1f"),
				Flight.bNodeBurnForceWarp ? 1 : 0, bNodeAutoWarp ? 1 : 0,
				Flight.bWarpToTargetActive ? 1 : 0, Vessel->IsOnRails() ? 1 : 0,
				Time->GetUniverseTime(), Flight.NodeBurnIgnitionTime);
		}
	}
	if (Time && Flight.bNodeBurnWaiting && (Flight.bNodeBurnForceWarp || bNodeAutoWarp)
		&& !Flight.bWarpToTargetActive && Time->GetUniverseTime() < Flight.NodeBurnIgnitionTime - 0.8
		&& Vessel->IsOnRails())
	{
		BeginTargetWarp(*Time, *Vessel, Flight.NodeBurnIgnitionTime);
	}
}

void ACosmPlayerController::RemoveVirtualControlPanel()
{
	if (bVirtualControlPanelCreated && GEngine && GEngine->GameViewport)
	{
		if (VirtualControlPanel.IsValid())
		{
			GEngine->GameViewport->RemoveViewportWidgetContent(
				VirtualControlPanel.ToSharedRef());
		}
		if (VirtualControlPanelToggle.IsValid())
		{
			GEngine->GameViewport->RemoveViewportWidgetContent(
				VirtualControlPanelToggle.ToSharedRef());
		}
	}
	VirtualControlPanel.Reset();
	VirtualControlPanelToggle.Reset();
	bVirtualControlPanelCreated = false;
	ClearVirtualInputs();
}

FReply ACosmPlayerController::OnVirtualLaunchClicked()
{
	CosmLaunch();
	return FReply::Handled();
}

FText ACosmPlayerController::GetVirtualLaunchLabel() const
{
	return FText::FromString(IsSurveying() ? TEXT("RETURN TO VESSEL") : TEXT("FULL THROTTLE"));
}

bool ACosmPlayerController::ShouldShowVirtualLaunchButton() const
{
	return IsSurveying() && SurveyShip.IsValid();
}

void ACosmPlayerController::UpdateMapDrag()
{
	if (!MapPawn)
	{
		return;
	}
	// KSP-style maneuver time drag: dragging the node hub along its base orbit
	// scrubs T+/T-. It shares the drag lock with the six delta-v handles.
	if (bManeuverTimeDragging)
	{
		const TSet<FKey>& Pressed = FSlateApplication::Get().GetPressedMouseButtons();
		const bool bLmbDown = Pressed.Contains(EKeys::LeftMouseButton) || IsInputKeyDown(EKeys::LeftMouseButton);
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		if (!bLmbDown)
		{
			EndManeuverTimeDrag(false);
		}
		else if (GetMousePosition(MouseX, MouseY))
		{
			double TargetTime = 0.0;
			if (MapPawn->FindManeuverStageTimeAtScreen(
				this, ManeuverTimeDragStage, FVector2D(MouseX, MouseY),
				MapTimeCursorSec, ManeuverTimeDragMinSec,
				ManeuverTimeDragMaxSec, TargetTime))
			{
				const double Delta = TargetTime - MapTimeCursorSec;
				MapTimeCursorSec = TargetTime;
				UpdateManeuverTimeDrag(ManeuverTimeDragLastSec + Delta * GetManeuverFineModifierScale());
			}
		}
		bMapMouseDragging = false;
		bMapClickPending = false;
		bMapClickMoved = false;
		return;
	}
	// KSP-style maneuver handle drag: consumed before camera rotation or orbit clicks.
	if (bManeuverHandleDragging)
	{
		const TSet<FKey>& Pressed = FSlateApplication::Get().GetPressedMouseButtons();
		const bool bLmbDown = Pressed.Contains(EKeys::LeftMouseButton) || IsInputKeyDown(EKeys::LeftMouseButton);
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		if (!bLmbDown)
		{
			EndManeuverHandleDrag(false);
		}
		else if (GetMousePosition(MouseX, MouseY))
		{
			UpdateManeuverHandleDrag(FVector2D(MouseX, MouseY));
		}
		bMapMouseDragging = false;
		bMapClickPending = false;
		bMapClickMoved = false;
		return;
	}
	if (MapPointerBlocked())
	{
		bMapBlockLook = true;
		bMapPan = bMapNodeMenuPending = false;
		bMapMouseDragging = bMapClickPending = bMapClickMoved = false;
		return;
	}

	const FKey LookKey = bUseLeftMouseLook
		? EKeys::LeftMouseButton : EKeys::RightMouseButton;
	const TSet<FKey>& Pressed = FSlateApplication::Get().GetPressedMouseButtons();
	const bool bLookDown = Pressed.Contains(LookKey)
		|| IsInputKeyDown(LookKey);
	const bool bLmbDown = Pressed.Contains(EKeys::LeftMouseButton)
		|| IsInputKeyDown(EKeys::LeftMouseButton);

	float MouseX = 0.0f;
	float MouseY = 0.0f;
	const bool bHaveMouse = GetMousePosition(MouseX, MouseY);
	const FVector2D MousePos(MouseX, MouseY);

	if (bMapPan)
	{
		bMapPan = Pressed.Contains(EKeys::MiddleMouseButton) || IsInputKeyDown(EKeys::MiddleMouseButton);
		if (bMapPan && bHaveMouse) { MapPawn->PanPixels(MousePos - LastMapMousePos); LastMapMousePos = MousePos; }
		bMapMouseDragging = bMapClickPending = false;
		return;
	}
	if (bMapNodeMenuPending)
	{
		if (!bHaveMouse || (MousePos - MapNodeMenuStart).Size() >= 5.0) { bMapNodeMenuPending = false; }
		else
		{
			if (!Pressed.Contains(EKeys::RightMouseButton) && !IsInputKeyDown(EKeys::RightMouseButton))
			{
				bMapNodeMenuPending = false;
				OpenOrbitMenu(MousePos, true);
			}
			return;
		}
	}
	if (!bLookDown) { bMapBlockLook = false; }

	// Track click vs drag for both drag choices. This must run even when the
	// look button is not held: in RMB mode a long LMB drag is still a drag,
	// and must not pop the body menu at the release point.
	if (bMapClickPending && bLmbDown && bHaveMouse && !bMapClickMoved)
	{
		if ((MousePos - MapClickStartPos).Size() >= 5.0)
		{
			bMapClickMoved = true;
		}
	}

	// Resolve a deferred LMB click when the button is released.
	if (bMapClickPending && !bLmbDown)
	{
		const bool bMoved = bMapClickMoved || !bHaveMouse || (MousePos - MapClickStartPos).Size() >= 5.0;
		bMapClickPending = false;
		bMapClickMoved = false;
		if (!bMoved)
		{
			HandleMapClickAtCursor();
		}
	}

	if (!bLookDown || bMapBlockLook)
	{
		bMapMouseDragging = false;
		if (bHaveMouse)
		{
			LastMapMousePos = MousePos;
		}
		return;
	}

	// Prefer raw delta (never stops at the viewport edge). Fall back to the
	// absolute cursor delta for input stacks that do not report raw motion.
	float DeltaX = 0.0f;
	float DeltaY = 0.0f;
	GetInputMouseDelta(DeltaX, DeltaY);

	if (bHaveMouse)
	{
		if (FMath::IsNearlyZero(DeltaX) && FMath::IsNearlyZero(DeltaY)
			&& bMapMouseDragging)
		{
			DeltaX = static_cast<float>(MousePos.X - LastMapMousePos.X);
			DeltaY = static_cast<float>(MousePos.Y - LastMapMousePos.Y);
		}
		LastMapMousePos = MousePos;

		// When LMB is both the look button and the selection button, do not
		// rotate until the cursor has moved enough to be a drag. A clean click
		// keeps its pending selection and is resolved on release.
		if (bUseLeftMouseLook && bMapClickPending && !bMapClickMoved)
		{
			if ((MousePos - MapClickStartPos).Size() < 5.0)
			{
				bMapMouseDragging = false;
				return;
			}
			bMapClickMoved = true;
		}
	}

	if (!FMath::IsNearlyZero(DeltaX) || !FMath::IsNearlyZero(DeltaY))
	{
		MapPawn->RotateBy(DeltaX, DeltaY);
	}
	bMapMouseDragging = true;
}

AVessel* ACosmPlayerController::GetMapVessel() const
{
	return bMapMode ? Cast<AVessel>(PreMapPawn.Get()) : nullptr;
}

void ACosmPlayerController::OnMapVesselThrottleAxis(float Value)
{
	MapVesselThrottleAxis = Value;
}

void ACosmPlayerController::OnMapVesselPitchAxis(float Value)
{
	MapVesselPitchAxis = Value;
}

void ACosmPlayerController::OnMapVesselYawAxis(float Value)
{
	MapVesselYawAxis = Value;
}

void ACosmPlayerController::OnMapVesselRollAxis(float Value)
{
	MapVesselRollAxis = Value;
}

void ACosmPlayerController::OnMapVesselCutThrottle()
{
	if (!CanIssueFlightCommand()) { return; }
	AVessel* Vessel = GetMapVessel();
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (Vessel)
	{
		GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->TakeOverGuidance(*Vessel);
		Vessel->CutThrottle();
	}
}

void ACosmPlayerController::OnMapVesselStage()
{
	if (ACosmEvaCharacter* SurfacePawn = Cast<ACosmEvaCharacter>(GetPawn()))
	{
		SurfacePawn->RequestJump();
		return;
	}
	// Surface rockets have their own stage model; Space is documented as the
	// stage key in both worlds, so route it here instead of relying on the
	// pawn input component (which the GameAndUI input mode can skip).
	if (!CanIssueFlightCommand()) { return; }
	AVessel* Vessel = GetMapVessel();
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (Vessel)
	{
		Vessel->StageVessel();
	}
}

void ACosmPlayerController::OnJettisonFairing()
{
	if (!CanIssueFlightCommand()) { return; }
	AVessel* Vessel = GetMapVessel();
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (Vessel)
	{
		Vessel->JettisonFairings();
	}
}

void ACosmPlayerController::OnDeployChutes()
{
	if (!CanIssueFlightCommand()) { return; }
	AVessel* Vessel = GetMapVessel();
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (Vessel)
	{
		Vessel->DeployParachutes();
	}
}

void ACosmPlayerController::OnMapVesselToggleManual()
{
	if (!CanIssueFlightCommand()) { return; }
	AVessel* Vessel = GetMapVessel();
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (Vessel)
	{
		Vessel->ToggleManual();
	}
}

void ACosmPlayerController::OnMapVesselToggleSas()
{
	if (!CanIssueFlightCommand()) { return; }
	AVessel* Vessel = GetMapVessel();
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (Vessel)
	{
		// IsInputKeyDown can miss the modifier on the same frame as the T
		// action; Slate's modifier state is authoritative here. Ctrl+T is the
		// debug-transfer action, so it must not also toggle SAS.
		const FModifierKeysState Mods =
			FSlateApplication::Get().GetModifierKeys();
		if (Mods.IsControlDown() || Mods.IsAltDown())
		{
			return;
		}
		if (Mods.IsShiftDown())
		{
			Vessel->CycleSasMode();
		}
		else
		{
			Vessel->ToggleSas();
		}
		UE_LOG(LogTemp, Display, TEXT("CosmSas: map vessel '%s' mode=%s"),
			*Vessel->GetName(), *Vessel->GetSasModeName());
	}
}

void ACosmPlayerController::OnMapVesselCycleSas()
{
	if (!CanIssueFlightCommand()) { return; }
	AVessel* Vessel = GetMapVessel();
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (Vessel)
	{
		Vessel->CycleSasMode();
	}
}

void ACosmPlayerController::ApplyMapVesselInputs()
{
	AVessel* Vessel = GetMapVessel();
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (!Vessel)
	{
		return;
	}

	if (!CosmCommandAuthority::CanCommand(*Vessel))
	{
		Vessel->SetVirtualThrottleAxis(0.0f);
		Vessel->SetVirtualAttitude(0.0f, 0.0f, 0.0f);
		Vessel->SetRcsTranslationInput(FVector::ZeroVector, true);
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(39, 0.2f, FColor::Orange,
				TEXT("NO UPLINK   Check probe power and relay coverage. Onboard programs continue."));
		}
		return;
	}

	// Feed maneuver-node SAS its burn direction every tick. This also clears
	// node modes when the plan is deleted, so SAS cannot keep chasing a node
	// that no longer exists.
	const FCosmVesselFlightState& Flight = GetFlightState();
	if (!Flight.bNodeBurnActive)
	{
		const FCosmManeuverNode& Node = Flight.ActiveManeuverNode;
		Vessel->SetSasNodeTarget(Node.DeltaVMps, Node.bValid && !Node.DeltaVMps.IsNearlyZero(1.0e-6));
	}

	// Target SAS points at the selected body, from the vessel's current
	// universe position. Clear the mode when no target is selected.
	FVector TargetDirection = FVector::ZeroVector;
	bool bTargetValid = false;
	if (AVessel* TargetVessel = NavigationVesselTarget.Get())
	{
		if (TargetVessel != Vessel)
		{
			TargetDirection = (TargetVessel->GetUniversePosMeters()
				- Vessel->GetUniversePosMeters()).GetSafeNormal();
			bTargetValid = !TargetDirection.IsNearlyZero(1.0e-6);
		}
	}
	else if (NavigationTarget.IsValid())
	{
		UWorld* World = GetWorld();
		UCosmOrbitSubsystem* Orbit = World
			? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		FCosmBodyInfo TargetInfo;
		if (Orbit && Orbit->GetBodyInfo(NavigationTarget, TargetInfo))
		{
			TargetDirection = (TargetInfo.UniPosM
				- Vessel->GetUniversePosMeters()).GetSafeNormal();
			bTargetValid = !TargetDirection.IsNearlyZero(1.0e-6);
		}
	}
	Vessel->SetSasTargetDirection(TargetDirection, bTargetValid);

	float ThrottleAxis = MapVesselThrottleAxis;
	float PitchAxis = MapVesselPitchAxis;
	float YawAxis = MapVesselYawAxis;
	float RollAxis = MapVesselRollAxis;

	// Direct key polling fallback: if a Slate widget swallowed the axis event,
	// the physical key state still drives the vessel. Only used when the axis
	// was zero, so it cannot double normal input.
	if (FMath::IsNearlyZero(ThrottleAxis))
	{
		if (IsInputKeyDown(EKeys::W)) ThrottleAxis = 1.0f;
		else if (IsInputKeyDown(EKeys::S)) ThrottleAxis = -1.0f;
	}
	if (FMath::IsNearlyZero(PitchAxis))
	{
		if (IsInputKeyDown(EKeys::Up)) PitchAxis = 1.0f;
		else if (IsInputKeyDown(EKeys::Down)) PitchAxis = -1.0f;
	}
	if (FMath::IsNearlyZero(YawAxis))
	{
		if (IsInputKeyDown(EKeys::Right)) YawAxis = 1.0f;
		else if (IsInputKeyDown(EKeys::Left)) YawAxis = -1.0f;
	}
	if (FMath::IsNearlyZero(RollAxis))
	{
		if (IsInputKeyDown(EKeys::A)) RollAxis = 1.0f;
		else if (IsInputKeyDown(EKeys::D)) RollAxis = -1.0f;
	}

	// Add the on-screen panel's virtual controls (they are separate from the
	// physical key axes but drive the same vessel).
	if (!bMapMode)
	{
		ThrottleAxis = FMath::Clamp(
			ThrottleAxis + VirtualThrottleAxis, -1.0f, 1.0f);
		RollAxis = FMath::Clamp(
			RollAxis + static_cast<float>(VirtualAttitudeInput.X), -1.0f, 1.0f);
		PitchAxis = FMath::Clamp(
			PitchAxis + static_cast<float>(VirtualAttitudeInput.Y), -1.0f, 1.0f);
		YawAxis = FMath::Clamp(YawAxis + VirtualYawInput, -1.0f, 1.0f);
	}

	// RCS translation follows the KSP cluster: hold H/N forward/back,
	// I/K down/up, J/L left/right. The flight HUD buttons feed the same body-axis
	// command. Both are live only while the RCS master switch is on.
	FVector RcsTranslationInput = FVector::ZeroVector;
	if (!bMapMode)
	{
		// A lost mouse release (cursor dragged off the HUD, focus change) must
		// not leave an on-screen translation button latched.
		if (!VirtualRcsTranslation.IsNearlyZero()
			&& !FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton))
		{
			VirtualRcsTranslation = FVector::ZeroVector;
		}
		const FModifierKeysState Mods = FSlateApplication::Get().GetModifierKeys();
		const bool bRcsModifierChord = Mods.IsControlDown() || Mods.IsAltDown() || Mods.IsShiftDown();
		if (!bRcsModifierChord && !IsSlateTextInputFocused())
		{
			if (IsInputKeyDown(EKeys::H)) { RcsTranslationInput += FVector::ForwardVector; }
			if (IsInputKeyDown(EKeys::N)) { RcsTranslationInput -= FVector::ForwardVector; }
			if (IsInputKeyDown(EKeys::K)) { RcsTranslationInput += FVector::UpVector; }
			if (IsInputKeyDown(EKeys::I)) { RcsTranslationInput -= FVector::UpVector; }
			if (IsInputKeyDown(EKeys::L)) { RcsTranslationInput += FVector::RightVector; }
			if (IsInputKeyDown(EKeys::J)) { RcsTranslationInput -= FVector::RightVector; }
		}
		RcsTranslationInput += VirtualRcsTranslation;
	}
	RcsTranslationInput = RcsTranslationInput.GetClampedToMaxSize(1.0);
	const bool bRcsReady = Vessel->HasRcs() && Vessel->IsRcsEnabled()
		&& Vessel->HasElectricalPower() && Vessel->CanOperateAfterDamage() && !Vessel->IsDocked();
	const bool bRcsHeld = bRcsReady && !RcsTranslationInput.IsNearlyZero();

	const bool bWantsManual = !FMath::IsNearlyZero(ThrottleAxis)
		|| !FMath::IsNearlyZero(PitchAxis)
		|| !FMath::IsNearlyZero(YawAxis)
		|| !FMath::IsNearlyZero(RollAxis)
		|| bRcsHeld;
	if (bWantsManual) { GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->TakeOverGuidance(*Vessel); }
	// Held translation is the pilot translating the hull, not an automated
	// trim burn: fire every jet that pushes the requested way (raw allocation).
	// A full torque-balancing pass on a tall stack whose blocks sit >10 m from
	// the wet centre cancels >90% of lateral translation, which made H/N/J/L
	// look completely dead. Pulses still offer the explicit balance option.
	Vessel->SetRcsTranslationInput(bRcsReady ? RcsTranslationInput : FVector::ZeroVector, false);
	if (bWantsManual && Vessel->IsOnRails())
	{
		// Throttle/attitude input while coasting on rails means the pilot wants
		// live control now; drop rails without closing the map.
		Vessel->ToggleManual();
	}

	// Throttle persists like the normal W/S axis: this is a rate, while the
	// integrated Throttle value lives on the vessel.
	Vessel->SetVirtualThrottleAxis(ThrottleAxis);
	Vessel->SetVirtualAttitude(RollAxis, PitchAxis, YawAxis);
}

void ACosmPlayerController::UpdatePlanetLODArbiter()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const double Now = World->GetTimeSeconds();
	if (Now < PlanetArbiterNextTime)
	{
		return;
	}
	PlanetArbiterNextTime = Now + 0.5;

	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	const AActor* Focus = Origin ? Origin->GetFocusActor() : nullptr;
	if (!Origin || !Focus)
	{
		return;
	}
	const FVector FocusUniM = Origin->ToUniverseM(Focus->GetActorLocation());

	// The SOI body is the authoritative "where am I" body. Picking by raw
	// center distance is ambiguous near a moon (the parent planet can be
	// numerically closer once its radius is subtracted), and it let Ceria keep
	// the detailed quadtree while the player was in Vesper's SOI.
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	ACosmPlanetActor* Best = nullptr;
	bool bBestFromSoi = false;
	if (Orbit)
	{
		// Prefer the vessel's authoritative parent. Actor world location is a
		// derived value and can be one origin/frame-drag step stale; using it
		// here made the arbiter keep Ceria detailed while the vessel was
		// already in Vesper's SOI.
		if (const AVessel* Vessel = Cast<AVessel>(Focus))
		{
			FOrbitalElements Elements;
			FCosmBodyHandle Parent;
			if (Vessel->GetOrbitElements(Elements, Parent))
			{
				Best = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Parent);
			}
		}
		if (!Best)
		{
			const FCosmBodyHandle Soi = Orbit->FindSOIBody(FocusUniM);
			Best = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Soi);
		}
		bBestFromSoi = Best != nullptr;
	}
	double BestDistanceM = Best ? 0.0 : TNumericLimits<double>::Max();

	if (!Best)
	{
		for (TActorIterator<ACosmPlanetActor> It(World); It; ++It)
		{
			ACosmPlanetActor* Planet = *It;
			if (!Planet)
			{
				continue;
			}
			const double DistanceM = FMath::Max(
				FVector::Dist(FocusUniM, Planet->GetUniversePosMeters())
					- Planet->GetRadiusMeters(), 0.0);
			if (DistanceM < BestDistanceM)
			{
				BestDistanceM = DistanceM;
				Best = Planet;
			}
		}
	}

	// Hysteresis: keep the current detailed planet unless the challenger is
	// clearly closer. This stops a moon/planet handoff flickering at an SOI
	// boundary and avoids rebuilding two quadtrees every second. The SOI body
	// bypasses it: crossing an SOI must switch authority immediately.
	if (!bBestFromSoi)
	{
		if (ACosmPlanetActor* Current = ArbiterDetailedPlanet.Get())
		{
			if (Best && Best != Current)
			{
				const double CurrentDistanceM = FMath::Max(
					FVector::Dist(FocusUniM, Current->GetUniversePosMeters())
						- Current->GetRadiusMeters(), 0.0);
				if (BestDistanceM > CurrentDistanceM * 0.85)
				{
					Best = Current;
				}
			}
			else if (!Best)
			{
				Best = Current;
			}
		}
	}

	for (TActorIterator<ACosmPlanetActor> It(World); It; ++It)
	{
		if (ACosmPlanetActor* Planet = *It)
		{
			Planet->SetArbiterDetailAllowed(Planet == Best);
		}
	}
	if (Best != ArbiterDetailedPlanet.Get())
	{
		UE_LOG(LogTemp, Display,
			TEXT("CosmArbiter: detailed planet -> %s"),
			Best && Best->GetPlanetDefinition()
				? *Best->GetPlanetDefinition()->DisplayName.ToString()
				: TEXT("none"));
		ArbiterDetailedPlanet = Best;
	}
}

double ACosmPlayerController::ComputeSafetyWarpCap(const AVessel& Vessel) const
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit)
	{
		return 1.0;
	}
	if (!bWarpNearBodySafety)
	{
		// Temporarily disabled: allow high warp near a body for testing.
		// The manual/physics path still returns 1x below.
		return 100000.0;
	}

	const FVector PosM = Vessel.GetUniversePosMeters();
	const FVector VelMps = Vessel.GetUniverseVelMps();
	const double StateTimeSec = Vessel.GetStateUniverseTimeSec();

	// The SOI body owns this craft's warp policy. Ground rest is special:
	// the manual integrator freezes a landed craft in the body frame, so
	// universe time may advance without physics/collision work.
	const FCosmBodyHandle Soi = Orbit->FindSOIBodyAtTime(PosM, StateTimeSec);
	FCosmBodyInfo SoiInfo;
	if (!Orbit->GetBodyInfoAtTime(Soi, StateTimeSec, SoiInfo))
	{
		return 1.0;
	}

	const double DistM = FVector::Dist(PosM, SoiInfo.UniPosM);
	const double AltM = DistM - SoiInfo.SurfaceRadiusM;
	// Touchdown normally disables the landed-sleep pin so the contact spring
	// owns the rest state. Treat a craft sitting on its contact plane with
	// near-zero speed as settled too - measured against the ground, because a
	// parked hull on a spinning body still carries omega x r in the body frame
	// and would otherwise never count as settled, capping warp at the atmosphere
	// rate and making the surface impossible to fast-forward.
	const double HeightAboveContactM = Vessel.HasGroundContact()
		? DistM - Vessel.GetGroundContactRadiusM()
			- Vessel.GetGroundContactClearanceM()
		: 1.0e9;
	const FVector SurfaceVelMps = Vessel.GetBodyAngularVelocityRadPerSec().SizeSquared() > 0.0
		? FVector::CrossProduct(Vessel.GetBodyAngularVelocityRadPerSec(), PosM - SoiInfo.UniPosM)
		: FVector::ZeroVector;
	const double SurfaceSpeedSquared = (VelMps - SurfaceVelMps).SizeSquared();
	const bool bSettled = SoiInfo.bHasSurface
		&& SurfaceSpeedSquared < 4.0
		&& Vessel.GetThrottle() <= 0.05
		&& (Vessel.IsLandedSleeping()
			|| (Vessel.HasGroundContact()
				&& FMath::Abs(HeightAboveContactM) < 5.0));

	// Surface state, once a second while the player is near the ground. Four
	// different reports (flicker, shattered terrain, no warp, damage on lift-off)
	// all come down to whether the hull agrees with the ground it is standing on,
	// so print the quantities that decide it.
	if (AltM < 5000.0)
	{
		static double LastSurfaceDiagSec = -1.0;
		const double NowDiagSec = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
		if (NowDiagSec - LastSurfaceDiagSec >= 1.0)
		{
			LastSurfaceDiagSec = NowDiagSec;
			UE_LOG(LogTemp, Warning,
				TEXT("CosmSurfaceDiag: alt=%.1f agl=%.1f height=%.1f contactR=%.1f clearance=%.1f grounded=%d landed=%d settled=%d warp=%.0fx omega=%.2e surfV=%.1f status=%s"),
				AltM, DistM - SoiInfo.SurfaceRadiusM - (SoiInfo.bHasSurface ? 0.0 : 0.0),
				HeightAboveContactM, Vessel.GetGroundContactRadiusM(), Vessel.GetGroundContactClearanceM(),
				Vessel.HasGroundContact() ? 1 : 0, Vessel.IsLandedSleeping() ? 1 : 0, bSettled ? 1 : 0,
				GetWorld() && GetWorld()->GetSubsystem<UCosmTimeSubsystem>()
					? GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetEffectiveWarpRate() : 1.0,
				Vessel.GetBodyAngularVelocityRadPerSec().Size(),
				FMath::Sqrt(FMath::Max(SurfaceSpeedSquared, 0.0)),
				Vessel.HasImpactDamage() ? TEXT("DAMAGED") : TEXT("ok"));
		}
	}

	FCosmVesselWarpState State;
	State.bSettledOnGround = bSettled;
	State.bOnRails = Vessel.IsOnRails();
	State.bInAtmosphere = SoiInfo.AtmosphereTopM > 0.0
		&& AltM < SoiInfo.AtmosphereTopM;
	State.bUnderThrust = Vessel.GetThrottle() > 0.01;
	State.AltitudeM = AltM;

	FCosmVesselWarpLimits Limits;
	// A vessel watching the ground may not outrun the terrain: at the configured
	// settled-ground rate (1000x) the surface sweeps past at 145 km/s and the
	// quadtree cannot keep up, which is the fragmentation and shimmer. Colony
	// views are a different focus and keep their own (unrestricted) rate.
	Limits.MaxSettledGroundRate = FMath::Min(
		SoiInfo.MaxSettledGroundWarpRate,
		FMath::Max(SoiInfo.MaxAtmosphereWarpRate, 1.0));
	Limits.MaxAtmosphereRate = SoiInfo.MaxAtmosphereWarpRate;
	Limits.MaxSpaceRate = SoiInfo.MaxSpaceWarpRate;
	Limits.SafeAltitudeM = SoiInfo.SafeWarpAltitudeM;
	Limits.AtmosphereTopM = SoiInfo.AtmosphereTopM;

	// A conic that dips back into the atmosphere must not be stepped over.
	// Bound orbits stay at live pace; an unbound inbound approach is allowed
	// to warp far out and is throttled as it closes on the boundary.
	bool bBoundOrbit = true;
	bool bUnboundOutbound = false;
	bool bHasElements = false;
	FOrbitalElements Elements;
	double RadialMps = 0.0;
	if (!bSettled)
	{
		FCosmBodyHandle ElementsParent;
		if (Vessel.GetOrbitElements(Elements, ElementsParent)
			&& ElementsParent == Soi
			&& Elements.SemiMajorAxisM != 0.0)
		{
			const double PeM = Elements.SemiMajorAxisM
				* (1.0 - Elements.Eccentricity);
			State.PeriapsisAltitudeM = PeM - SoiInfo.SurfaceRadiusM;
			bBoundOrbit = Elements.Eccentricity < 1.0;

			const FVector RelPosM = PosM - SoiInfo.UniPosM;
			const FVector RelVelMps = VelMps; // already body-relative
			RadialMps = FVector::DotProduct(
				RelVelMps, RelPosM.GetSafeNormal());
			bUnboundOutbound = !bBoundOrbit && RadialMps >= -1.0;
			bHasElements = true;
		}
	}

	double Cap = CosmWarpPolicy::ComputeCap(State, Limits);

	// A rail conic with a periapsis inside the atmosphere/safety buffer used
	// to stay at the 4x atmosphere rate for the whole orbit, which parked
	// suborbital hops and low-periapsis orbits at 4x even at apoapsis. Far
	// above the safe altitude the analytic conic is still safe: allow the
	// space rate and shrink it with the time left to the next inbound crossing
	// of the safety boundary. The vessel also registers a clock event at the
	// rail-exit boundary, so even a long frame cannot tunnel past it.
	if (!bSettled && State.bOnRails && bHasElements
		&& State.PeriapsisAltitudeM < Limits.GetSafeAltitudeM()
		&& State.AltitudeM >= Limits.GetSafeAltitudeM())
	{
		const double BoundaryM = SoiInfo.SurfaceRadiusM
			+ Limits.GetSafeAltitudeM();
		if (bUnboundOutbound)
		{
			// An escaping hyperbola past periapsis never comes back.
			Cap = FMath::Max(Cap, Limits.MaxSpaceRate);
		}
		else
		{
			double ToBoundarySec = 0.0;
			if (CosmKepler::TimeToInboundRadius(
				Elements, SoiInfo.GM, StateTimeSec, BoundaryM, ToBoundarySec))
			{
				const double ApproachCap = CosmWarpPolicy::ComputeApproachCap(
					ToBoundarySec, Limits.MaxAtmosphereRate, Limits.MaxSpaceRate);
				Cap = FMath::Clamp(ApproachCap, 1.0, Limits.MaxSpaceRate);
			}
			else
			{
				// Could not prove a future boundary crossing: stay at the
				// conservative live-physics band.
				Cap = FMath::Min(Cap, Limits.MaxAtmosphereRate);
			}
		}
	}

	// Other bodies: a high-rate frame must not tunnel through a moon or a
	// planet that happens to be close even when the craft's SOI is elsewhere.
	TArray<FCosmBodyInfo> Bodies;
	Orbit->GetAllBodies(Bodies);
	for (FCosmBodyInfo& Body : Bodies)
	{
		if (Body.Handle == Soi || !Body.bHasSurface || !Orbit->GetBodyInfoAtTime(Body.Handle, StateTimeSec, Body))
		{
			continue;
		}
		const double BodyDistM = FVector::Dist(PosM, Body.UniPosM);
		const double BodyAltM = BodyDistM - Body.SurfaceRadiusM;
		const double SafeAltM = Body.SafeWarpAltitudeM > 0.0
			? Body.SafeWarpAltitudeM
			: (Body.AtmosphereTopM > 0.0
				? Body.AtmosphereTopM + 10000.0 : 50000.0);
		if (BodyAltM < SafeAltM)
		{
			Cap = FMath::Min(Cap, Body.MaxAtmosphereWarpRate);
		}
	}

	return FMath::Clamp(Cap, 1.0, 100000.0);
}

void ACosmPlayerController::UpdateWarpSafety(float DeltaSeconds)
{
	(void)DeltaSeconds;
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Time || IsSurveying())
	{
		return;
	}
	SyncWarpTargetEvent(*Time);
	if (bEvaMode)
	{
		Time->SetWarpIndex(0);
		return;
	}

	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel && bMapMode)
	{
		Vessel = GetMapVessel();
	}
	if (!Vessel)
	{
		Time->SetWarpRateCap(100000.0);
		GetFlightState().bWarpPointMass = false;
		return;
	}

	CurrentSafetyWarpCap = ComputeSafetyWarpCap(*Vessel);
	double Cap = CurrentSafetyWarpCap;

	// Deep-space LOD: above 4x, on a deterministic rail orbit and outside every
	// body's near zone, the vessel is a point mass. All mesh/collision/physics
	// work is removed; the analytic Kepler propagation is the simulation.
	const bool bPointMass = Vessel->IsOnRails()
		&& !Vessel->IsLandedSleeping()
		&& Cap > 4.5
		&& Time->GetEffectiveWarpRate() > 4.01;
	if (bPointMass != GetFlightState().bWarpPointMass)
	{
		GetFlightState().bWarpPointMass = bPointMass;
		Vessel->SetDeepSpacePointMass(bPointMass);
	}

	if (GetFlightState().bWarpToTargetActive)
	{
		const FCosmVesselFlightState& Flight = GetFlightState();
		FOrbitalElements EventOrbit;
		FCosmBodyHandle EventParent;
		const bool bHasTarget = Flight.bWarpToMapEvent
			? bMapMode && Vessel->IsOnRails() && Vessel->GetOrbitElements(EventOrbit, EventParent)
				&& EventParent.Handle == Flight.WarpEventParent.Handle
			: Flight.bWarpToTransferWindow
			? Flight.ActiveTransferPlan.bValid && Flight.ActiveTransferPlan.DepartureTimeSec == Flight.WarpTargetSec
				&& Vessel->IsOnRails()
			: Flight.ActiveManeuverNode.bValid;
		if (!bHasTarget)
		{
			const bool bEvent = Flight.bWarpToMapEvent;
			CancelTargetWarp(!bEvent);
			if (bEvent) { Time->SetWarpIndex(0); }
		}
		else
		{
			const double Remaining = Flight.WarpTargetSec - Time->GetUniverseTime();
			if (Remaining <= 0.05)
			{
				const bool bMapEvent = Flight.bWarpToMapEvent;
				const bool bTransferWindow = Flight.bWarpToTransferWindow;
				CancelTargetWarp(false);
				Time->SetWarpIndex(0);
				CosmShowMessage(
					bMapEvent ? TEXT("Map event reached") : bTransferWindow ? TEXT("Transfer window reached") : TEXT("Warp to node complete - press EXEC to burn"),
					FColor(210, 160, 255));
			}
			else
			{
				// Slow down well before the node so a long frame cannot skip it.
				const double NodeCap = Remaining > 2.0 ? Remaining : 1.0;
				// On-rails node warps are analytic. Allow the x1000 preset
				// when the orbit periapsis is safely above the atmosphere,
				// even inside the body's manual-flight near zone; the NodeCap
				// above still guarantees the ignition time is not skipped.
				if (!Flight.bWarpToMapEvent && Vessel->IsOnRails())
				{
					UWorld* SafetyWorld = GetWorld();
					UCosmOrbitSubsystem* SafetyOrbit = SafetyWorld
						? SafetyWorld->GetSubsystem<UCosmOrbitSubsystem>()
						: nullptr;
					FOrbitalElements NodeElements;
					FCosmBodyHandle NodeParent;
					FCosmBodyInfo NodeSoi;
					if (SafetyOrbit
						&& Vessel->GetOrbitElements(
							NodeElements, NodeParent)
						&& SafetyOrbit->GetBodyInfo(NodeParent, NodeSoi)
						&& NodeElements.SemiMajorAxisM > 0.0
						&& NodeElements.Eccentricity < 1.0)
					{
						const double NodePeM =
							NodeElements.SemiMajorAxisM
							* (1.0 - NodeElements.Eccentricity);
						if (NodePeM > NodeSoi.SurfaceRadiusM
							+ NodeSoi.AtmosphereTopM + 10000.0)
						{
							Cap = FMath::Max(Cap, 1000.0);
						}
					}
				}
				Cap = FMath::Min(Cap, NodeCap);
			}
		}
	}

	if (GetFlightState().bRouteLegEnroute)
	{
		const double Remaining = GetFlightState().RouteLegArrivalTimeSec - Time->GetUniverseTime();
		if (Remaining <= 0.05)
		{
			Time->SetWarpIndex(0);
		}
		else
		{
			// Same approach protection as a maneuver node: a long-frame warp
			// must not jump across the target SOI/capture point.
			const double RouteCap = Remaining > 2.0 ? Remaining : 1.0;
			Cap = FMath::Min(Cap, RouteCap);
		}
	}

	if (GetFlightState().bRouteEscapeHold && Vessel)
	{
		UCosmOrbitSubsystem* Orbit = World
			? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		FCosmBodyInfo EscapeInfo;
		if (!Orbit || !Orbit->GetBodyInfo(GetFlightState().RouteEscapeBody, EscapeInfo))
		{
			GetFlightState().bRouteEscapeHold = false;
		}
		else
		{
			const double DistM = FVector::Dist(
				Vessel->GetUniversePosMeters(), EscapeInfo.UniPosM);
			if (DistM < GetFlightState().RouteEscapeClearM)
			{
				Cap = FMath::Min(Cap, 100.0);
			}
			else
			{
				GetFlightState().bRouteEscapeHold = false;
				Time->SetWarpIndex(
					UCosmTimeSubsystem::GetWarpRates().Num() - 1);
			}
		}
	}

	if (GetFlightState().bAutoTransferActive && GetFlightState().AutoTransferPhase == 2
		&& GetFlightState().ActiveTransferPlan.bValid && Vessel)
	{
		// A heliocentric coast may request x100000, but the last approach to
		// the target SOI must not jump across the boundary in one frame.
		UCosmOrbitSubsystem* Orbit = World
			? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		FCosmBodyInfo SoiTarget;
		if (Orbit && Orbit->GetBodyInfo(
			GetFlightState().ActiveTransferPlan.TargetBody, SoiTarget))
		{
			FVector RelPosM;
			FVector RelVelMps;
			if (Vessel->GetBodyRelativeState(
				SoiTarget.Handle, RelPosM, RelVelMps))
			{
				const double DistM = RelPosM.Size();
				const double SoiM = FMath::Max(
					SoiTarget.SOIRadiusM,
					SoiTarget.SurfaceRadiusM * 2.0);
				if (DistM > SoiM && SoiM > 0.0)
				{
					const double ClosingMps = -FVector::DotProduct(
						RelVelMps, RelPosM.GetSafeNormal());
					const double ToSoiSec = (DistM - SoiM)
						/ FMath::Max(ClosingMps, 1.0);
					const double ApproachCap = FMath::Max(
						ToSoiSec * 20.0, 4.0);
					Cap = FMath::Min(Cap, ApproachCap);
				}
			}
		}
	}

	Time->SetWarpRateCap(Cap);

	if (GetFlightState().bWarpToTargetActive)
	{
		static double LastNodeWarpLogSec = -1.0e9;
		const double RealNowSec = World ? World->GetTimeSeconds() : 0.0;
		if (RealNowSec - LastNodeWarpLogSec > 4.0)
		{
			LastNodeWarpLogSec = RealNowSec;
			UE_LOG(LogTemp, Display,
				TEXT("CosmNodeWarp: rem=%.0f s index=%d requested=%.0f cap=%.0f effective=%.0f locked=%d"),
				GetFlightState().WarpTargetSec - Time->GetUniverseTime(),
				Time->GetWarpRateIndex(),
				Time->GetRequestedWarpRate(), Cap,
				Time->GetEffectiveWarpRate(),
				Time->IsWarpLocked() ? 1 : 0);
		}
	}

	if (GEngine && GetFlightState().ActiveManeuverNode.bValid)
	{
		const double Remaining = FMath::Max(
			GetFlightState().WarpTargetSec - Time->GetUniverseTime(), 0.0);
		GEngine->AddOnScreenDebugMessage(
			11, 0.0f, FColor(210, 160, 255),
			FString::Printf(
				TEXT("NODE  T-%s  dV %.0f m/s  warp x%.0f / cap x%.0f%s"),
				*CosmTransferPlanner::FormatDuration(Remaining),
				GetFlightState().ActiveManeuverNode.DeltaVMps.Size(),
				Time->GetEffectiveWarpRate(), Time->GetWarpRateCap(),
				GetFlightState().bWarpToTargetActive ? TEXT("  WARPING") : TEXT("")));
	}
	else if (GEngine && (Time->GetWarpRateIndex() > 0 || Time->GetWarpRateCap() < 100000.0))
	{
		GEngine->AddOnScreenDebugMessage(
			11, 0.0f, FColor(160, 210, 255),
			FString::Printf(
				TEXT("TIME WARP  x%.0f  / safe cap x%.0f  %s%s%s"),
				Time->GetEffectiveWarpRate(), Time->GetWarpRateCap(),
				bWarpNearBodySafety ? TEXT("") : TEXT("SAFE OFF  "),
				GetFlightState().bWarpPointMass ? TEXT("POINT MASS  ") : TEXT(""),
				Time->IsWarpLocked() ? TEXT("[LOCKED]") : TEXT("")));
	}
}

void ACosmPlayerController::WarpToManeuverNode()
{
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel && bMapMode)
	{
		Vessel = GetMapVessel();
	}
	if (!Time || !Vessel)
	{
		CosmShowMessage(TEXT("Possess a space vessel first"), FColor::Orange);
		return;
	}

	FCosmManeuverNode Node;
	if (!GetSelectedManeuverNode(Node))
	{
		CreateManeuverNode();
		if (!GetSelectedManeuverNode(Node))
		{
			CosmShowMessage(
				TEXT("Create a maneuver node first"), FColor::Orange);
			return;
		}
	}

	if (!Vessel->IsOnRails())
	{
		if (Vessel->GetThrottle() > 0.05)
		{
			CosmShowMessage(
				TEXT("Cut throttle (X) before time warp"),
				FColor::Orange);
			return;
		}
		Vessel->ToggleManual();
		if (!Vessel->IsOnRails())
		{
			CosmShowMessage(
				TEXT("Time warp needs rails; climb above the atmosphere first"),
				FColor::Orange);
			return;
		}
	}

	const double Remaining = Node.NodeTimeSec - Time->GetUniverseTime();
	if (Remaining <= 0.5)
	{
		CosmShowMessage(
			TEXT("Node is already at/past the current time - move it with T+"),
			FColor::Orange);
		return;
	}

	BeginTargetWarp(*Time, *Vessel, Node.NodeTimeSec);
	CosmShowMessage(
		FString::Printf(TEXT("Warping to node  T-%s"),
			*CosmTransferPlanner::FormatDuration(Remaining)),
		FColor(210, 160, 255));
}

void ACosmPlayerController::SyncWarpTargetEvent(UCosmTimeSubsystem& Time)
{
	const FCosmVesselFlightState& Flight = GetFlightState();
	const double Now = Time.GetUniverseTime();
	if (!Flight.bWarpToTargetActive || !(Flight.WarpTargetSec > Now + 1.0e-6))
	{
		if (WarpTargetEventHandle != 0)
		{
			Time.UnregisterEvent(WarpTargetEventHandle);
			WarpTargetEventHandle = 0;
		}
		return;
	}
	if (WarpTargetEventHandle == 0)
	{
		WarpTargetEventHandle = Time.RegisterEvent(Flight.WarpTargetSec);
	}
	else
	{
		Time.UpdateEvent(WarpTargetEventHandle, Flight.WarpTargetSec);
	}
}

void ACosmPlayerController::BeginTargetWarp(UCosmTimeSubsystem& Time, const AVessel& Vessel, double TargetSec,
	bool bTransferWindow)
{
	FCosmVesselFlightState& Flight = GetFlightState();
	if (!Flight.bWarpToTargetActive)
	{
		Flight.WarpIndexBeforeTarget = Time.GetWarpRateIndex();
	}
	Flight.WarpTargetSec = TargetSec;
	Flight.bWarpToMapEvent = false;
	Flight.bWarpToTransferWindow = bTransferWindow;
	Flight.bWarpToTargetActive = true;
	// Stop the shared clock exactly on the target epoch so a long frame
	// cannot step across a maneuver node, map event or transfer window.
	SyncWarpTargetEvent(Time);
	CurrentSafetyWarpCap = ComputeSafetyWarpCap(Vessel);
	const double RemainingSec = TargetSec - Time.GetUniverseTime();
	Time.SetWarpRateCap(FMath::Min(CurrentSafetyWarpCap, RemainingSec > 2.0 ? RemainingSec : 1.0));
	Time.SetWarpIndex(FMath::Min(UCosmFlightControlSubsystem::MaxNodeWarpIndex, UCosmTimeSubsystem::GetWarpRates().Num() - 1));
}

void ACosmPlayerController::CancelTargetWarp(bool bRestoreWarp)
{
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	FCosmVesselFlightState& Flight = GetFlightState();
	Flight.bWarpToMapEvent = false;
	Flight.bWarpToTransferWindow = false;
	if (WarpTargetEventHandle != 0 && Time)
	{
		Time->UnregisterEvent(WarpTargetEventHandle);
	}
	WarpTargetEventHandle = 0;
	if (!Flight.bWarpToTargetActive)
	{
		return;
	}
	Flight.bWarpToTargetActive = false;
	if (bRestoreWarp && Time)
	{
		Time->SetWarpIndex(Flight.WarpIndexBeforeTarget);
	}
}

void ACosmPlayerController::CosmWarpNode()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmWarpNode"), TEXT("Node"));
	WarpToManeuverNode();
}

void ACosmPlayerController::UpdateBuildAim()
{
	if (bMapMode || IsSurveying() || bColonyScreenOpen)
	{
		return;
	}

	UWorld* World = GetWorld();
	UCosmBuildManager* Build = World ? World->GetSubsystem<UCosmBuildManager>() : nullptr;
	if (!Build || !Build->IsPlacing())
	{
		return;
	}

	FVector CamLoc;
	FRotator CamRot;
	GetPlayerViewPoint(CamLoc, CamRot);

	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("CosmBuildAim"), true);
	const FVector End = CamLoc + CamRot.Vector() * 1.0e7;   // 100 km reach

	FCosmSurfaceSample Surface;
	if (World->LineTraceSingleByChannel(Hit, CamLoc, End, ECC_Visibility, Params))
	{
		UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(*World, Hit.ImpactPoint, Surface);
	}
	Build->UpdateGhostPlacement(Hit, Surface);
}

void ACosmPlayerController::OnTimeWarpUp()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnTimeWarpUp"), TEXT("Input"));
	if (bEvaMode)
	{
		CosmShowMessage(TEXT("Board the vessel before increasing time warp"), FColor::Orange);
		return;
	}
	if (IsSurveying())
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 2.0f, FColor::Orange, TEXT("Time warp is a space-world feature"));
		}
		return;
	}

	if (UWorld* World = GetWorld())
	{
		if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
		{
			CancelTargetWarp(false);
			Time->WarpUp();
		}
	}
}

void ACosmPlayerController::OnTimeWarpDown()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnTimeWarpDown"), TEXT("Input"));
	if (IsSurveying())
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 2.0f, FColor::Orange, TEXT("Time warp is a space-world feature"));
		}
		return;
	}

	if (UWorld* World = GetWorld())
	{
		if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
		{
			CancelTargetWarp(false);
			Time->WarpDown();
		}
	}
}

void ACosmPlayerController::OnFlySpeedUp()
{
	if (ACosmSurveyPawn* Survey = Cast<ACosmSurveyPawn>(GetPawn()))
	{
		Survey->ScaleFlySpeed(2.0);
	}
	else if (ACosmEvaCharacter* SurfaceCharacter = Cast<ACosmEvaCharacter>(GetPawn()))
	{
		SurfaceCharacter->ScaleMoveSpeed(2.0);
	}
	else if (ACosmSurfaceFlyer* Flyer = Cast<ACosmSurfaceFlyer>(GetPawn()))
	{
		Flyer->ScaleSpeed(2.0);
	}
}

void ACosmPlayerController::OnFlySpeedDown()
{
	if (ACosmSurveyPawn* Survey = Cast<ACosmSurveyPawn>(GetPawn()))
	{
		Survey->ScaleFlySpeed(0.5);
	}
	else if (ACosmEvaCharacter* SurfaceCharacter = Cast<ACosmEvaCharacter>(GetPawn()))
	{
		SurfaceCharacter->ScaleMoveSpeed(0.5);
	}
	else if (ACosmSurfaceFlyer* Flyer = Cast<ACosmSurfaceFlyer>(GetPawn()))
	{
		Flyer->ScaleSpeed(0.5);
	}
}

void ACosmPlayerController::OnDebugHyperbola()
{
	if (!FSlateApplication::Get().GetModifierKeys().IsControlDown()) { return; }
	CosmEscape();
}

void ACosmPlayerController::OnDebugTransfer()
{
	// Action mappings can still match plain T when modifiers are present; a
	// second Ctrl+T mapping must not turn every SAS toggle into a transfer.
	if (!FSlateApplication::Get().GetModifierKeys().IsControlDown())
	{
		return;
	}
	CosmTransfer();
}

void ACosmPlayerController::OnDebugTransferWarp()
{
	if (!FSlateApplication::Get().GetModifierKeys().IsControlDown()) { return; }
	WarpToTransferWindow();
}

void ACosmPlayerController::OnDebugTransferExecute()
{
	if (!FSlateApplication::Get().GetModifierKeys().IsControlDown()) { return; }
	ExecuteTransfer();
}

void ACosmPlayerController::OnDebugReentry()
{
	const FModifierKeysState Mods =
		FSlateApplication::Get().GetModifierKeys();
	if (Mods.IsShiftDown())
	{
		CosmWarpNode();
		return;
	}
	if (!Mods.IsControlDown() || Mods.IsAltDown())
	{
		return;
	}
	CosmReentryTest(0.0f);
}

void ACosmPlayerController::OnDebugNode()
{
	if (!FSlateApplication::Get().GetModifierKeys().IsControlDown()) { return; }
	CreateManeuverNode();
}

void ACosmPlayerController::OnDebugNodeNext()
{
	CosmAddNextNode();
}

void ACosmPlayerController::OnDebugNodeStagePrev()
{
	CycleManeuverStage(-1);
}

void ACosmPlayerController::OnDebugNodeStageNext()
{
	CycleManeuverStage(1);
}

void ACosmPlayerController::OnDebugNodeExecute()
{
	ExecuteManeuverNode();
}

void ACosmPlayerController::OnDebugNodeProgradePlus()
{
	if (!FSlateApplication::Get().GetModifierKeys().IsControlDown()) { return; }
	AdjustManeuverNodeByStep(0, 1.0);
}

void ACosmPlayerController::OnDebugNodeProgradeMinus()
{
	if (!FSlateApplication::Get().GetModifierKeys().IsControlDown()) { return; }
	AdjustManeuverNodeByStep(0, -1.0);
}

void ACosmPlayerController::OnDebugNodeNormalPlus()
{
	if (!FSlateApplication::Get().GetModifierKeys().IsControlDown()) { return; }
	AdjustManeuverNodeByStep(1, 1.0);
}

void ACosmPlayerController::OnDebugNodeNormalMinus()
{
	if (!FSlateApplication::Get().GetModifierKeys().IsControlDown()) { return; }
	AdjustManeuverNodeByStep(1, -1.0);
}

void ACosmPlayerController::OnDebugNodeTimePlus()
{
	MoveManeuverNodeByStep(1.0);
}

void ACosmPlayerController::OnDebugNodeTimeMinus()
{
	MoveManeuverNodeByStep(-1.0);
}

void ACosmPlayerController::OnDebugPqsTest()
{
	CosmSetOrbit(100.0f);
}

void ACosmPlayerController::OnDebugDropLanding()
{
	if (!AllowSandboxTools()) { return; }
	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!World || !Orbit || !Vessel)
	{
		CosmShowMessage(TEXT("No vessel for landing drop"), FColor::Orange);
		return;
	}

	FCosmBodyInfo Info;
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface)
	{
		CosmShowMessage(TEXT("No surface body in this SOI"), FColor::Orange);
		return;
	}

	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Soi);
	UPlanetDefinition* Def = Planet ? Planet->GetPlanetDefinition() : nullptr;
	if (!Planet || !Def)
	{
		return;
	}

	FVector Dir = (Vessel->GetUniversePosMeters() - Info.UniPosM).GetSafeNormal();
	if (Session && Session->Landing.bValid
		&& Info.Name.ToString() == Session->Landing.PlanetName)
	{
		Dir = Planet->GetActorQuat().RotateVector(Session->Landing.Direction).GetSafeNormal();
	}
	double TerrainH = Planet->GetHeightAtDirMeters(Planet->GetActorQuat().UnrotateVector(Dir));
	if (Def->bHasOcean)
	{
		TerrainH = FMath::Max(TerrainH, Def->SeaLevelMeters);
	}
	Vessel->SetUniverseState(
		Info.UniPosM + Dir * (Info.SurfaceRadiusM + TerrainH + 20000.0),
		FVector::ZeroVector);
	UE_LOG(LogTemp, Display,
		TEXT("CosmDebug: drop above landing site dir=(%.3f,%.3f,%.3f) terrain=%.0f m"),
		Dir.X, Dir.Y, Dir.Z, TerrainH);
	CosmShowMessage(TEXT("Debug drop above saved landing site (20 km)"),
		FColor::Green);
}

void ACosmPlayerController::SetVabMode(bool bEnable)
{
	bVabMode = bEnable;
	if (ACosmSystemMapHUD* MapHUD = Cast<ACosmSystemMapHUD>(GetHUD()))
	{
		MapHUD->SetVabHidden(bEnable);
	}
	bSurfaceLookActive = false;
	bLookMouseValid = false;
	ClearVirtualInputs();
	if (bEnable)
	{
		bVirtualControlPanelOpen = false;
		RemoveFlightHud();
		RemoveVirtualControlPanel();
		RemoveVirtualLaunchButton();
		// The unified lighting subsystem owns the studio override: fixed
		// exposure and reduced sky-light spilling into the bay.
		if (UWorld* World = GetWorld())
		{
			if (UCosmosLightingSubsystem* Lighting = World->GetSubsystem<UCosmosLightingSubsystem>())
			{
				Lighting->SetVabOverride(true, 0.0f, 0.5f);
			}
		}
		bShowMouseCursor = true;
		FInputModeGameAndUI InputMode;
		InputMode.SetHideCursorDuringCapture(false);
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		if (GEngine && GEngine->GameViewport)
		{
			InputMode.SetWidgetToFocus(
				GEngine->GameViewport->GetGameViewportWidget());
		}
		SetInputMode(InputMode);
	}
	else
	{
		if (UWorld* World = GetWorld())
		{
			if (UCosmosLightingSubsystem* Lighting = World->GetSubsystem<UCosmosLightingSubsystem>())
			{
				Lighting->SetVabOverride(false, 0.0f, 1.0f);
			}
		}
		ApplyCameraInputMode();
		CreateFlightHud();
		CreateVirtualControlPanel();
		CreateVirtualLaunchButton();
	}
}

void ACosmPlayerController::EnterVab()
{
	COSM_ARCH_SCOPE_CAT(TEXT("EnterVab"), TEXT("VAB"));
	if (bVabMode)
	{
		ExitVab(false);
		return;
	}
	if (IsSurveying())
	{
		CosmShowMessage(TEXT("VAB is only available from space flight"), FColor::Orange);
		return;
	}
	if (bEvaMode)
	{
		CosmShowMessage(TEXT("Board the vessel [F] before opening the hangar"), FColor::Orange);
		return;
	}
	// Hangar entry (B) has priority over the map and colony views: leave the
	// lower view first so the possessed pawn is the real vessel again.
	if (IsTransferPlannerOpen())
	{
		CloseTransferPlanner();
	}
	if (bMapMode)
	{
		CloseMapMode();
	}
	if (bColonyScreenOpen)
	{
		CloseColonyScreen();
	}
	if (UCosmVabSubsystem* Vab = GetWorld()
		? GetWorld()->GetSubsystem<UCosmVabSubsystem>() : nullptr)
	{
		if (Vab->EnterVab(this) && bDemoBaseMode)
		{
			DemoStage = 1;
			if (!IsCareerFlight())
			{
				CosmShowMessage(GetDemoObjective(), FColor(120, 220, 255));
			}
		}
	}
}

void ACosmPlayerController::ExitVab(bool bApply)
{
	COSM_ARCH_SCOPE_CAT(TEXT("ExitVab"), TEXT("VAB"));
	if (!bVabMode)
	{
		return;
	}
	if (UCosmVabSubsystem* Vab = GetWorld()
		? GetWorld()->GetSubsystem<UCosmVabSubsystem>() : nullptr)
	{
		Vab->ExitVab(bApply);
	}
	else
	{
		SetVabMode(false);
	}
}

void ACosmPlayerController::CosmVabEditor()
{
	if (bVabMode)
	{
		ExitVab(false);
	}
	else
	{
		EnterVab();
	}
}

bool ACosmPlayerController::SetupDemoBase()
{
	if (!bDemoBaseMode || !GetWorld())
	{
		return false;
	}
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	UCosmVabSubsystem* Vab = GetWorld()->GetSubsystem<UCosmVabSubsystem>();
	UCosmOriginSubsystem* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
	UCosmOrbitSubsystem* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	if (!Vessel || !Vab || !Origin || !Orbit)
	{
		return false;
	}

	// Do not place the base until the planet height field is built; otherwise
	// every height sample is zero and the land search can only fall back to the
	// fixed equator pad (often ocean). The retry timer calls us again.
	const FCosmBodyHandle VesselBody = Orbit->FindSOIBody(
		Vessel->GetUniversePosMeters());
	ACosmPlanetActor* HomePlanet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), VesselBody);
	if (!HomePlanet || !HomePlanet->GetGeography()
		|| !HomePlanet->GetGeography()->IsInitialized())
	{
		return false;
	}

	if (!Vab->HasHangar() && !Vab->PlaceSunlitEquatorBase())
	{
		return false;
	}

	FVector PadLoc;
	FVector PadUp;
	FVector PadForward;
	if (!Vab->GetBasePadWorld(PadLoc, PadUp, PadForward))
	{
		return false;
	}
	const FVector PadUniM = Origin->ToUniverseM(PadLoc);
	const FCosmBodyHandle Body = Orbit->FindSOIBody(PadUniM);
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(Body, Info))
	{
		return false;
	}
	// Park the starting craft beside the main pad so the LAUNCH-created ship
	// does not spawn inside it. Seat the root on the local surface height and
	// add its hull reach: the pad plane is only the ground reference, so a raw
	// root-radius placement leaves the lower hull (13.7 m on the demo rocket)
	// buried in the terrain.
	const FVector PadRight = FVector::CrossProduct(
		PadUp, PadForward).GetSafeNormal();
	FVector SourceLoc = PadLoc - PadForward * 220.0
		+ PadRight * 120.0;
	FVector SourceUniM = Origin->ToUniverseM(SourceLoc);
	FVector SourceDir = (SourceUniM - Info.UniPosM).GetSafeNormal();
	if (SourceDir.IsNearlyZero()) { SourceDir = PadUp; }
	FCosmSurfaceSample SourceGround;
	double SourceHeightM = FMath::Max((SourceUniM - Info.UniPosM).Size() - Info.SurfaceRadiusM, 0.0);
	FVector SourceUp = PadUp;
	if (HomePlanet->SampleSurface(Body, Info.UniverseTimeSec, SourceUniM - Info.UniPosM, SourceGround))
	{
		SourceHeightM = SourceGround.GetSurfaceHeightM();
		SourceUp = SourceGround.GetRadialUp();
	}
	const double SeatReachM = Vessel->GetGroundContactSeatReachM();
	const FVector RelPosM = SourceDir * (Info.SurfaceRadiusM + SourceHeightM + SeatReachM);
	SourceLoc = Origin->ToWorldCm(Info.UniPosM + RelPosM);
	// Face the hangar centre instead of looking straight past its side wall,
	// so the base is in frame on the first spawn and after Y returns the view.
	const FVector HangarCentreLoc = PadLoc + PadForward * 280.0;
	FVector LookDir = HangarCentreLoc - SourceLoc;
	LookDir -= SourceUp * FVector::DotProduct(LookDir, SourceUp);
	LookDir = LookDir.GetSafeNormal();
	if (LookDir.IsNearlyZero())
	{
		LookDir = PadForward;
	}
	Vessel->SetBodyRelativeState(Body, RelPosM, FVector::ZeroVector);
	Vessel->AlignToLaunchPad(SourceUp, LookDir);
	Vessel->SetActorLocation(SourceLoc);
	Vessel->SetActorRotation(
		FRotationMatrix::MakeFromXZ(LookDir, SourceUp).Rotator());
	Vessel->SetLaunchPadContact(Body, RelPosM.Size());
	Vessel->SetLandedSleep(true);
	Vessel->SetCameraWorldClamp(
		Origin->ToWorldCm(Info.UniPosM),
		(Info.SurfaceRadiusM + 5.0) * 100.0);
	Vessel->SetActorHiddenInGame(false);
	Vessel->SetActorTickEnabled(true);
	Vessel->SetActorEnableCollision(true);

	Origin->SetFocusActor(Vessel);
	const FRotator BaseLookRot = (HangarCentreLoc - SourceLoc).Rotation();
	SetControlRotation(FRotator(
		FMath::Clamp(static_cast<double>(BaseLookRot.Pitch), -12.0, 0.0),
		BaseLookRot.Yaw, 0.0));
	AimAnchoredCameraAt(HangarCentreLoc);
	DemoBaseUniM = PadUniM;
	DemoBaseRelPosM = PadUniM - Info.UniPosM;
	DemoBaseUp = PadUp;
	DemoBaseVessel = Vessel;
	bDemoBaseValid = true;
	DemoStage = 0;
	if (bStartingCareer)
	{
		bStartingCareer = false;
		if (!GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->BeginCareer(*Vessel))
		{
			CosmShowMessage(TEXT("Career setup failed. Open the menu to restart."), FColor::Red);
		}
		return true;
	}
	ShowDemoObjective(true);
	CosmShowMessage(
		TEXT("DEMO 1/4 - Equator Base. Press B to enter the hangar."),
		FColor(120, 220, 255));
	UE_LOG(LogTemp, Display,
		TEXT("CosmDemo: Equator Base ready pad=%s source=%s vessel=%s"),
		*PadLoc.ToCompactString(), *SourceLoc.ToCompactString(),
		*Vessel->GetName());
	return true;
}

void ACosmPlayerController::TrySetupDemoBase()
{
	if (!bDemoBaseMode)
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(DemoSetupTimer);
		}
		return;
	}
	// The editor may already have a possessed vessel by t=8 s. A cooked
	// Shipping build can still be loading its first map; keep retrying until
	// the vessel, planet geography and height map are ready.
	if (bDemoBaseValid)
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(DemoSetupTimer);
		}
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (World->GetTimeSeconds() > 120.0)
	{
		World->GetTimerManager().ClearTimer(DemoSetupTimer);
		UE_LOG(LogTemp, Warning,
			TEXT("CosmDemo: base setup timed out (pawn=%s)"),
			*GetNameSafe(GetPawn()));
		return;
	}

	if (!Cast<AVessel>(GetPawn()))
	{
		// In Shipping the -CosmStartBody possession timer can fire before the
		// world has spawned the demo vessel. Find it and board it here.
		CosmPossessVessel();
	}
	if (!Cast<AVessel>(GetPawn()))
	{
		return;
	}
	if (SetupDemoBase())
	{
		World->GetTimerManager().ClearTimer(DemoSetupTimer);
	}
}

FString ACosmPlayerController::GetDemoObjective() const
{
	switch (DemoStage)
	{
	case 0:
		return TEXT("DEMO 1/4  Equator Base: press B to enter the hangar");
	case 1:
		return TEXT("DEMO 2/4  VAB: demo rocket loaded - press LAUNCH");
	case 2:
		return TEXT("DEMO 3/4  Flight: fly the craft; press Y to return the VIEW to base");
	case 3:
		return TEXT("DEMO 4/4  View: Equator Base - launched craft continues");
	case 4:
		return TEXT("DEMO COMPLETE: view at Equator Base; launched craft continues");
	default:
		return FString();
	}
}

void ACosmPlayerController::ShowDemoObjective(bool bForce)
{
	if (!bDemoBaseMode || !GEngine || bMapMode || IsCareerFlight())
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const double Now = World->GetTimeSeconds();
	if (!bForce && Now - DemoLastObjectiveTime < 0.9)
	{
		return;
	}
	DemoLastObjectiveTime = Now;
	const FColor Color = DemoStage >= 4
		? FColor(120, 255, 150)
		: (DemoStage == 3 ? FColor(255, 190, 110) : FColor(120, 220, 255));
	GEngine->AddOnScreenDebugMessage(
		31, 1.2f, Color, GetDemoObjective());
}

void ACosmPlayerController::OnDemoVabLaunched(AVessel* NewVessel)
{
	GetGameInstance()->GetSubsystem<UCosmPlayMenuSubsystem>()->QueueLaunchCheckpoint(NewVessel);
	if (!bDemoBaseMode)
	{
		return;
	}
	DemoStage = 2;
	if (!bDemoBaseValid && NewVessel)
	{
		DemoBaseUniM = NewVessel->GetUniversePosMeters();
		DemoBaseUp = NewVessel->GetActorUpVector();
		bDemoBaseValid = true;
	}
	if (!IsCareerFlight())
	{
		ShowDemoObjective(true);
		CosmShowMessage(
			TEXT("DEMO 3/4 - Flight. Press Y to return the VIEW to Equator Base."),
			FColor(120, 220, 255));
	}
}

void ACosmPlayerController::OnDemoReturnToBase()
{
	// Y is shared with the F/A-18D wing-fold control while piloting that aircraft.
	if (GetAircraftSystemVessel()) { return; }
	CosmReturnToBase();
}

void ACosmPlayerController::CosmReturnToBase()
{
	if (!bDemoBaseMode)
	{
		CosmShowMessage(TEXT("Equator demo is not active"), FColor::Orange);
		return;
	}
	if (bVabMode || bMapMode)
	{
		return;
	}
	AVessel* FlyingVessel = Cast<AVessel>(GetPawn());
	AVessel* BaseVessel = DemoBaseVessel.Get();
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!FlyingVessel || !BaseVessel)
	{
		CosmShowMessage(
			TEXT("No base vessel for the return view"), FColor::Orange);
		return;
	}
	BaseVessel = BaseVessel->GetDockControlVessel();
	if (FlyingVessel == BaseVessel)
	{
		CosmShowMessage(
			TEXT("Already viewing Equator Base"), FColor::Cyan);
		return;
	}

	// A running program keeps its current integrator and thrust when the pilot switches ships.
	ReleaseFlightWarpForSwitch();
	if (!GetFlightState().OwnsFlightControls() && !FlyingVessel->IsOnRails()
		&& FlyingVessel->GetUniverseVelMps().SizeSquared() > 25.0)
	{
		FlyingVessel->ForceRailsState(
			FlyingVessel->GetUniversePosMeters(),
			FlyingVessel->GetUniverseVelMps());
	}

	// Hand the camera and control back to the craft parked at the base. The
	// launched vessel keeps its universe state and keeps ticking in the
	// background.
	if (Origin)
	{
		Origin->SetFocusActor(BaseVessel);
	}
	Possess(BaseVessel);
	// Aim the chase camera at the shed rather than trusting the parked
	// craft's yaw, which can be changed by the landing/contact path.
	FVector LookTarget = BaseVessel->GetActorLocation()
		+ BaseVessel->GetActorForwardVector() * 58000.0;
	if (UCosmVabSubsystem* Vab = World
		? World->GetSubsystem<UCosmVabSubsystem>() : nullptr)
	{
		if (const ACosmVabHangar* Hangar = Vab->GetHangar())
		{
			LookTarget = Hangar->GetActorLocation()
				+ Hangar->GetActorUpVector() * 2000.0;
		}
	}
	const FRotator LookRot = (LookTarget
		- BaseVessel->GetActorLocation()).Rotation();
	SetControlRotation(FRotator(
		FMath::Clamp(static_cast<double>(LookRot.Pitch), -12.0, 0.0),
		LookRot.Yaw, 0.0));
	AimAnchoredCameraAt(LookTarget);
	DemoStage = 4;
	if (!IsCareerFlight())
	{
		ShowDemoObjective(true);
		CosmShowMessage(
			TEXT("DEMO COMPLETE - view at Equator Base; launched craft continues."),
			FColor(120, 255, 150));
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmDemo: view returned to base '%s'; launched craft '%s' continues at %s"),
		*BaseVessel->GetName(), *FlyingVessel->GetName(),
		*FlyingVessel->GetUniversePosMeters().ToCompactString());
}

void ACosmPlayerController::CosmDemoOverview()
{
	AVessel* BaseVessel = DemoBaseVessel.Get();
	UWorld* World = GetWorld();
	if (!BaseVessel || !World)
	{
		CosmShowMessage(TEXT("Equator Base is not ready"), FColor::Orange);
		return;
	}
	if (DemoOverviewCamera.IsValid())
	{
		DemoOverviewCamera->Destroy();
		DemoOverviewCamera = nullptr;
		SetViewTarget(BaseVessel);
		return;
	}

	UCosmVabSubsystem* Vab = World
		? World->GetSubsystem<UCosmVabSubsystem>() : nullptr;
	ACosmVabHangar* Hangar = Vab ? Vab->GetHangar() : nullptr;
	if (!Hangar)
	{
		CosmShowMessage(TEXT("Equator Base hangar is missing"), FColor::Orange);
		return;
	}
	// Use the hangar frame: +X is the open front. This wide QA shot sits on
	// the apron and looks back into the lit bay.
	const FTransform HangarT = Hangar->GetActorTransform();
	const FVector CamWorldCm = HangarT.TransformPosition(
		FVector(62000.0, 0.0, 7000.0));
	const FVector TargetWorldCm = HangarT.TransformPosition(
		FVector(14000.0, 0.0, 1800.0));
	const FVector CamDir = (TargetWorldCm - CamWorldCm).GetSafeNormal();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride =
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACameraActor* Cam = World->SpawnActor<ACameraActor>(
		ACameraActor::StaticClass(), CamWorldCm, CamDir.Rotation(), Params);
	if (!Cam)
	{
		return;
	}
	Cam->GetCameraComponent()->SetFieldOfView(70.0f);
	Cam->GetCameraComponent()->SetConstraintAspectRatio(false);
	// The anchored shed moves with the planet each tick; ride with it so the
	// QA shot stays inside the bay instead of being left in space.
	Cam->AttachToActor(Hangar, FAttachmentTransformRules::KeepWorldTransform);
	DemoOverviewCamera = Cam;
	SetViewTargetWithBlend(Cam, 0.0f);
	UE_LOG(LogTemp, Display,
		TEXT("CosmDemo: overview hangar=%s scale=%s cam=%s target=%s lights=%d"),
		*HangarT.GetLocation().ToCompactString(),
		*HangarT.GetScale3D().ToCompactString(),
		*CamWorldCm.ToCompactString(),
		*TargetWorldCm.ToCompactString(),
		Vab ? Vab->GetHangarLightCount() : -1);
}

void ACosmPlayerController::UpdateDemoFlow()
{
	if (!bDemoBaseMode)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// If the player leaves the VAB without launching, put the base shed back.
	if (bDemoBaseValid && !bVabMode && !bMapMode && DemoStage <= 1)
	{
		if (UCosmVabSubsystem* Vab =
			World->GetSubsystem<UCosmVabSubsystem>())
		{
			if (!Vab->HasHangar())
			{
				Vab->PlaceSunlitEquatorBase();
			}
		}
	}

	ShowDemoObjective(false);
}

void ACosmPlayerController::CosmVabFreeCam()
{
	if (UCosmVabSubsystem* Vab = GetWorld()
		? GetWorld()->GetSubsystem<UCosmVabSubsystem>() : nullptr)
	{
		Vab->ToggleFreeCamera();
	}
}

void ACosmPlayerController::CosmVabInfo()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	for (TActorIterator<ACosmVabHangar> It(World); It; ++It)
	{
		ACosmVabHangar* H = *It;
		FVector PadLoc;
		FVector PadUp;
		FVector PadFwd;
		H->GetLaunchPadWorld(PadLoc, PadUp, PadFwd);
		const FBox Bounds = H->GetComponentsBoundingBox(true);
		UE_LOG(LogTemp, Display,
			TEXT("CosmVabInfo: hangar=%s loc=%s rot=%s pad=%s padFwd=%s bounds=%s hidden=%d"),
			*H->GetName(), *H->GetActorLocation().ToCompactString(),
			*H->GetActorRotation().ToString(),
			*PadLoc.ToCompactString(), *PadFwd.ToCompactString(),
			*Bounds.GetCenter().ToCompactString(), H->IsHidden() ? 1 : 0);
	}
	if (AVessel* V = Cast<AVessel>(GetPawn()))
	{
		UE_LOG(LogTemp, Display,
			TEXT("CosmVabInfo: vessel loc=%s uni=%s fwd=%s up=%s"),
			*V->GetActorLocation().ToCompactString(),
			*V->GetUniversePosMeters().ToCompactString(),
			*V->GetActorForwardVector().ToCompactString(),
			*V->GetActorUpVector().ToCompactString());
	}
	if (PlayerCameraManager)
	{
		UE_LOG(LogTemp, Display,
			TEXT("CosmVabInfo: camera loc=%s rot=%s"),
			*PlayerCameraManager->GetCameraLocation().ToCompactString(),
			*PlayerCameraManager->GetCameraRotation().ToString());
	}
}

void ACosmPlayerController::OnToggleBuildMode()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnToggleBuildMode"), TEXT("Colony"));
	if (bVabMode)
	{
		ExitVab(false);
		return;
	}
	if (IsSurveying())
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange,
				TEXT("Construction is not available in the surface prototype yet"));
		}
		return;
	}

	// B is the hangar key. From the map or colony view it leaves that view
	// first (EnterVab closes them) instead of falling through to colony
	// building placement with the colony-view pawn.
	if (bMapMode || bColonyScreenOpen || Cast<AVessel>(GetPawn()))
	{
		EnterVab();
		return;
	}

	UCosmBuildManager* Build = GetWorld() ? GetWorld()->GetSubsystem<UCosmBuildManager>() : nullptr;
	if (!Build)
	{
		return;
	}

	if (Build->IsPlacing())
	{
		Build->CancelPlaceMode();
	}
	else
	{
		CosmPlaceBuilding(UCosmContentCatalog::StockBuildingId.ToString());
	}
}

void ACosmPlayerController::CosmPlaceBuilding(const FString& DefinitionId)
{
	UWorld* World = GetWorld();
	const UCosmContentCatalog* Content = UCosmContentCatalog::Get(*this);
	UCosmBuildManager* Build = World ? World->GetSubsystem<UCosmBuildManager>() : nullptr;
	UBuildingDefinition* Definition = Content ? Content->ResolveBuilding(FName(*DefinitionId)) : nullptr;
	if (Build && Definition)
	{
		Build->BeginPlaceMode(Definition);
	}
	else
	{
		CosmShowMessage(FString::Printf(TEXT("Unknown building '%s'"), *DefinitionId), FColor::Orange);
	}
}

void ACosmPlayerController::CosmColonyInfo()
{
	UWorld* World = GetWorld();
	UCosmColonySubsystem* Colony = World ? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	if (!Colony || bMapMode || IsSurveying())
	{
		return;
	}

	FVector CamLoc;
	FRotator CamRot;
	GetPlayerViewPoint(CamLoc, CamRot);
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("CosmColonyInfo"), true);
	if (!World->LineTraceSingleByChannel(
		Hit, CamLoc, CamLoc + CamRot.Vector() * 1.0e7, ECC_Visibility, Params)
		|| !Hit.bBlockingHit)
	{
		CosmShowMessage(TEXT("No surface under cursor"), FColor::Orange);
		return;
	}

	FCosmSurfaceSample Surface;
	ACosmPlanetActor* Planet = nullptr;
	FCosmTileAttributes Attributes;
	if (!UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(*World, Hit.ImpactPoint, Surface)
		|| !(Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Surface.Body))
		|| !Colony->GetTileAttributesAtDir(Planet, Surface.BodyRelativeM, Attributes))
	{
		CosmShowMessage(TEXT("No colony district at this point"), FColor::Orange);
		return;
	}

	const TCHAR* TerrainName = TEXT("Land");
	switch (Attributes.Terrain)
	{
	case ECosmTileTerrain::Ocean: TerrainName = TEXT("Ocean"); break;
	case ECosmTileTerrain::Coast: TerrainName = TEXT("Coast"); break;
	case ECosmTileTerrain::Ice: TerrainName = TEXT("Ice"); break;
	default: break;
	}

	const FCosmTileState* Tile = Colony->GetTileState(Planet, Attributes.Id.CellIndex);
	const FString ColonyName = Tile && !Tile->ColonyId.IsNone()
		? Tile->ColonyId.ToString() : TEXT("unclaimed");
	CosmShowMessage(FString::Printf(
		TEXT("District H%d | %s | %s | build %.2f | habit %.2f | colony %s"),
		Attributes.Id.CellIndex, TerrainName, *Attributes.BiomeId.ToString(),
		Attributes.BuildableFraction, Attributes.Habitability, *ColonyName),
		FColor::Cyan);
}

void ACosmPlayerController::CosmColonyClaim()
{
	UWorld* World = GetWorld();
	UCosmColonySubsystem* Colony = World ? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	if (!Colony || bMapMode || IsSurveying())
	{
		return;
	}

	FVector CamLoc;
	FRotator CamRot;
	GetPlayerViewPoint(CamLoc, CamRot);
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("CosmColonyClaim"), true);
	if (!World->LineTraceSingleByChannel(
		Hit, CamLoc, CamLoc + CamRot.Vector() * 1.0e7, ECC_Visibility, Params)
		|| !Hit.bBlockingHit)
	{
		CosmShowMessage(TEXT("No surface under cursor"), FColor::Orange);
		return;
	}

	FCosmSurfaceSample Surface;
	ACosmPlanetActor* Planet = nullptr;
	FCosmTileAttributes Attributes;
	if (!UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(*World, Hit.ImpactPoint, Surface)
		|| !(Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Surface.Body))
		|| !Colony->GetTileAttributesAtDir(Planet, Surface.BodyRelativeM, Attributes))
	{
		CosmShowMessage(TEXT("No colony district at this point"), FColor::Orange);
		return;
	}

	FCosmBodyColonyState* Body = Colony->FindBodyState(Colony->GetBodyName(Planet));
	if (!Body || Body->Colonies.IsEmpty())
	{
		CosmShowMessage(TEXT("No colony on this body yet"), FColor::Orange);
		return;
	}

	for (const FCosmColony& Candidate : Body->Colonies)
	{
		FString Error;
		if (Colony->ClaimTile(Planet, Attributes.Id.CellIndex, Candidate.ColonyId, Error))
		{
			CosmShowMessage(FString::Printf(
				TEXT("Claimed district H%d for %s"),
				Attributes.Id.CellIndex, *Candidate.ColonyId.ToString()),
				FColor::Green);
			return;
		}
	}
	CosmShowMessage(TEXT("No adjacent colony can claim this district"), FColor::Orange);
}

void ACosmPlayerController::CosmColonyDemo(int32 Radius)
{
	DevCommands->CosmColonyDemo(Radius);
}

void ACosmPlayerController::CosmColonyShowcase()
{
	DevCommands->CosmColonyShowcase();
}

ACosmPlanetActor* ACosmPlayerController::GetColonyCommandPlanet() const
{
	if (ACosmPlanetActor* Planet = GetColonyScreenPlanet())
	{
		return Planet;
	}
	const UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	if (bMapMode && MapPawn && MapPawn->GetFocusHandle().IsValid())
	{
		return UCosmPlanetSceneSubsystem::FindPlanet(World, MapPawn->GetFocusHandle());
	}
	const UCosmVabSubsystem* Vab = World->GetSubsystem<UCosmVabSubsystem>();
	if (IsVabMode() && Vab && Vab->GetHomeBodyHandle().IsValid())
	{
		return UCosmPlanetSceneSubsystem::FindPlanet(World, Vab->GetHomeBodyHandle());
	}
	const UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	const UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	const APawn* ControlledPawn = GetPawn();
	return Origin && Orbit && ControlledPawn ? UCosmPlanetSceneSubsystem::FindPlanet(World,
		Orbit->FindSOIBody(Origin->ToUniverseM(ControlledPawn->GetActorLocation()))) : nullptr;
}

void ACosmPlayerController::CosmColonyPop(int32 Residents, int32 Employable)
{
	UCosmColonySubsystem* Colony = GetColonySubsystem();
	const ACosmPlanetActor* Planet = GetColonyCommandPlanet();
	const FName BodyName = Colony && Planet ? Colony->GetBodyName(Planet) : NAME_None;
	const FCosmBodyColonyState* Body = Colony ? Colony->FindBodyState(BodyName) : nullptr;
	if (!Body || Body->Colonies.IsEmpty())
	{
		CosmShowMessage(TEXT("No colony on the current body"), FColor::Orange);
		return;
	}
	const FCosmTileState* Selected = ColonyViewPawn ? Body->Tiles.Find(ColonyViewPawn->GetSelectedTile()) : nullptr;
	const FName ColonyId = Selected && !Selected->ColonyId.IsNone() ? Selected->ColonyId : Body->Colonies[0].ColonyId;
	FString Error;
	if (Colony->SetColonyPopulation(BodyName, ColonyId, Residents, Employable, Error))
	{
		CosmShowMessage(FString::Printf(TEXT("%s population: %d residents, %d employable"),
			*ColonyId.ToString(), Residents, Employable), FColor::Green);
	}
	else
	{
		CosmShowMessage(Error, FColor::Orange);
	}
}

void ACosmPlayerController::CosmColonyFreight()
{
	UCosmColonySubsystem* Colony = GetColonySubsystem();
	const ACosmPlanetActor* Planet = GetColonyCommandPlanet();
	const FName BodyName = Colony && Planet ? Colony->GetBodyName(Planet) : NAME_None;
	const FCosmBodyColonyState* Body = Colony ? Colony->FindBodyState(BodyName) : nullptr;
	if (!Body)
	{
		CosmShowMessage(TEXT("No colony on the current body"), FColor::Orange);
		return;
	}
	const UCosmHexGrid* Grid = Colony->GetGrid(Planet);
	if (!Grid)
	{
		CosmShowMessage(TEXT("No colony district grid on the current body"), FColor::Orange);
		return;
	}

	const FName Metal = TEXT("Metal");
	TArray<FCosmTileId> ClaimedTiles;
	for (const TPair<FCosmTileId, FCosmTileState>& Tile : Body->Tiles)
	{
		if (!Tile.Value.ColonyId.IsNone() && Tile.Key.IsValid()
			&& Tile.Key.Frequency == Grid->GetFrequency() && Tile.Key.CellIndex < Grid->GetCellCount())
		{
			ClaimedTiles.Add(Tile.Key);
		}
	}
	if (ClaimedTiles.Num() < 2)
	{
		CosmShowMessage(TEXT("Claim at least two districts to send freight"), FColor::Orange);
		return;
	}
	ClaimedTiles.Sort([](const FCosmTileId& A, const FCosmTileId& B) { return A.CellIndex < B.CellIndex; });
	FCosmTileId From = ColonyViewPawn ? ColonyViewPawn->GetSelectedTile() : FCosmTileId();
	if (!ClaimedTiles.Contains(From))
	{
		From = ClaimedTiles[0];
		double BestStock = Colony->GetTileAvailableStock(BodyName, From, Metal);
		for (const FCosmTileId& Tile : ClaimedTiles)
		{
			const double Available = Colony->GetTileAvailableStock(BodyName, Tile, Metal);
			if (Available > BestStock)
			{
				BestStock = Available;
				From = Tile;
			}
		}
	}
	const FCosmTileId To = ClaimedTiles[0] == From ? ClaimedTiles[1] : ClaimedTiles[0];
	const FCosmFreightLane* Existing = Body->FreightLanes.FindByPredicate([&](const FCosmFreightLane& Lane)
	{
		return Lane.From == From && Lane.To == To && Lane.ResourceId == Metal;
	});
	FGuid LaneId = Existing ? Existing->LaneId : FGuid();
	FString Error;
	if (!Existing && !Colony->CreateFreightLane(Planet, From, To, Metal, 20.0, 10.0, 10.0, 15.0, LaneId, Error))
	{
		CosmShowMessage(Error, FColor::Orange);
		return;
	}
	FGuid BatchId;
	ECosmBlockReason Reason = ECosmBlockReason::None;
	if (Colony->DispatchFreightBatch(BodyName, LaneId, true, BatchId, Reason, Error))
	{
		CosmShowMessage(FString::Printf(TEXT("Dispatched Metal freight from H%d to H%d"),
			From.CellIndex, To.CellIndex), FColor::Green);
	}
	else
	{
		CosmShowMessage(Error, FColor::Orange);
	}
}

void ACosmPlayerController::CosmVabLaunchParts(int32 Enabled)
{
	if (!AllowSandboxTools()) { return; }
	UWorld* World = GetWorld();
	if (UCosmVabSubsystem* Vab = World ? World->GetSubsystem<UCosmVabSubsystem>() : nullptr)
	{
		Vab->SetEnforceColonyLaunchParts(Enabled != 0);
		CosmShowMessage(Enabled != 0 ? TEXT("Launch Parts required") : TEXT("Launch Parts free"), FColor::Cyan);
	}
}

void ACosmPlayerController::CosmColonyScreen()
{
	ToggleColonyScreen();
}

void ACosmPlayerController::OnToggleColonyScreen()
{
	ToggleColonyScreen();
}

void ACosmPlayerController::OnToggleColonyOverview()
{
	if (!bColonyScreenOpen || !ColonyViewPawn)
	{
		return;
	}
	if (ColonyViewPawn->IsDistrictFocus())
	{
		ColonyViewPawn->FocusPlanetOverview();
	}
	else if (ColonyViewPawn->HasSelectedColony())
	{
		ColonyViewPawn->FocusDistrict(ColonyViewPawn->GetSelectedTile());
	}
}

UCosmColonySubsystem* ACosmPlayerController::GetColonySubsystem() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
}

void ACosmPlayerController::ToggleColonyScreen()
{
	if (bColonyScreenOpen)
	{
		if (ColonyViewPawn && ColonyViewPawn->IsDistrictFocus())
		{
			ColonyViewPawn->FocusPlanetOverview();
			return;
		}
		CloseColonyScreen();
	}
	else
	{
		OpenColonyScreen();
	}
}

ACosmPlanetActor* ACosmPlayerController::GetColonyScreenPlanet() const
{
	return ColonyViewPawn ? ColonyViewPawn->GetPlanet() : nullptr;
}

void ACosmPlayerController::OpenColonyScreen()
{
	if (bEvaMode)
	{
		CosmShowMessage(TEXT("Board the vessel before opening the colony view"), FColor::Orange);
		return;
	}
	if (bColonyScreenOpen)
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	UCosmColonySubsystem* Colony = GetColonySubsystem();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	if (!Colony || !Origin || !Orbit)
	{
		return;
	}

	const auto IsColonizable = [](const ACosmPlanetActor* Candidate)
	{
		const UPlanetDefinition* Definition =
			Candidate ? Candidate->GetPlanetDefinition() : nullptr;
		return Definition && Definition->bColonizable;
	};

	// Entering from the map keeps the focused body; from any other mode start
	// with the body under the camera.
	FCosmBodyHandle PreferredBody;
	if (bMapMode && MapPawn)
	{
		PreferredBody = MapPawn->GetFocusHandle();
	}
	if (IsTransferPlannerOpen())
	{
		CloseTransferPlanner();
	}
	if (bMapMode)
	{
		CloseMapMode();
	}
	// A colony view owns its own camera/pawn, so leave the VAB view first.
	if (bVabMode)
	{
		ExitVab(false);
	}

	FVector CamLoc;
	FRotator CamRot;
	GetPlayerViewPoint(CamLoc, CamRot);
	const FVector CameraUniM = Origin->ToUniverseM(CamLoc);
	const FCosmBodyHandle CameraBody = Orbit->FindSOIBody(CameraUniM);

	FCosmBodyHandle Body = PreferredBody.IsValid() ? PreferredBody : CameraBody;
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Body);
	FCosmBodyInfo BodyInfo;
	const bool bPreferredUsable = Planet && IsColonizable(Planet)
		&& Orbit->GetBodyInfo(Body, BodyInfo);
	if (!bPreferredUsable && CameraBody.IsValid() && CameraBody.Handle != Body.Handle)
	{
		// The map focus can be a star/gas giant; fall back to the body under the
		// camera before searching the whole system.
		ACosmPlanetActor* CameraPlanet =
			UCosmPlanetSceneSubsystem::FindPlanet(World, CameraBody);
		if (CameraPlanet && IsColonizable(CameraPlanet)
			&& Orbit->GetBodyInfo(CameraBody, BodyInfo))
		{
			Body = CameraBody;
			Planet = CameraPlanet;
		}
	}
	if (!Planet || !IsColonizable(Planet) || !Orbit->GetBodyInfo(Body, BodyInfo))
	{
		// Any time, anywhere: fall back to the best colonizable body in the
		// system, preferring one that already has a colony.
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		Bodies.Sort([](const FCosmBodyInfo& A, const FCosmBodyInfo& B)
		{
			return A.Name.ToString() < B.Name.ToString();
		});

		ACosmPlanetActor* BestPlanet = nullptr;
		FCosmBodyInfo BestInfo;
		int32 BestScore = -1;
		for (const FCosmBodyInfo& Candidate : Bodies)
		{
			ACosmPlanetActor* CandidatePlanet =
				UCosmPlanetSceneSubsystem::FindPlanet(World, Candidate.Handle);
			if (!CandidatePlanet || !IsColonizable(CandidatePlanet))
			{
				continue;
			}
			const FCosmColonySummary Summary = Colony->GetBodySummary(
				FName(*Candidate.Name.ToString()));
			const int32 Score = Summary.HasColony() ? 1 : 0;
			if (Score > BestScore)
			{
				BestScore = Score;
				BestInfo = Candidate;
				BestPlanet = CandidatePlanet;
				if (Score > 0)
				{
					break;
				}
			}
		}

		if (!BestPlanet)
		{
			CosmShowMessage(
				TEXT("No colonizable planet is available in this system"),
				FColor::Orange);
			return;
		}
		Planet = BestPlanet;
		Body = BestInfo.Handle;
		BodyInfo = BestInfo;
	}
	else if (!BodyInfo.bHasSurface)
	{
		CosmShowMessage(TEXT("That body has no colonizable surface"), FColor::Orange);
		return;
	}

	FVector FocusDir = FVector(0.0, 0.0, 1.0);
	if (Body.Handle == CameraBody.Handle)
	{
		const FVector CameraDir = (CameraUniM - BodyInfo.UniPosM).GetSafeNormal();
		if (!CameraDir.IsNearlyZero())
		{
			FocusDir = CameraDir;
		}
	}
	if (Planet)
	{
		FocusDir = Planet->GetActorTransform()
			.InverseTransformVectorNoScale(FocusDir).GetSafeNormal();
	}

	OpenColonyScreenForPlanet(Planet, Body, FocusDir);
}

bool ACosmPlayerController::CreateColonyView(
	ACosmPlanetActor* Planet, FCosmBodyHandle Body, const FVector& FocusDir)
{
	UWorld* World = GetWorld();
	UCosmColonySubsystem* Colony = GetColonySubsystem();
	if (!World || !GEngine || !GEngine->GameViewport || !Planet || !Colony)
	{
		return false;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACosmColonyViewPawn* NewView = World->SpawnActor<ACosmColonyViewPawn>(
		ACosmColonyViewPawn::StaticClass(), FTransform::Identity, SpawnParams);
	if (!NewView)
	{
		return false;
	}
	NewView->Setup(Planet, Colony, Body, FocusDir);

	ACosmColonyViewPawn* OldView = ColonyViewPawn;
	ColonyViewPawn = NewView;
	Possess(NewView);
	SetViewTargetWithBlend(NewView, 0.0f);
	if (OldView)
	{
		OldView->Destroy();
	}

	// The colony camera is the streaming/focus anchor for every open and for
	// every planet switch. Rebase must stay enabled so switching to a distant
	// body does not leave the world origin (and float precision) at the old
	// planet, which made buildings and the colony camera jitter/offset.
	if (World)
	{
		if (UCosmOriginSubsystem* Origin =
			World->GetSubsystem<UCosmOriginSubsystem>())
		{
			Origin->SetFocusActor(NewView);
			Origin->SetRebaseEnabled(true);
			Origin->SetSurfaceClearanceM(1.0e9);
		}
		if (UCosmPlanetSceneSubsystem* Scene =
			World->GetSubsystem<UCosmPlanetSceneSubsystem>())
		{
			Scene->SyncNow();
		}
	}
	if (Planet)
	{
		Planet->SetFarShellOnly(false);
		Planet->SetNearTerrainSuppressed(false);
		Planet->SetArbiterDetailAllowed(true);
	}

	bShowMouseCursor = true;
	return true;
}

void ACosmPlayerController::OpenColonyScreenForPlanet(
	ACosmPlanetActor* Planet, FCosmBodyHandle Body, const FVector& FocusDir)
{
	if (bColonyScreenOpen || !Planet)
	{
		return;
	}
	if (!Planet->GetPlanetDefinition()
		|| !Planet->GetPlanetDefinition()->bColonizable)
	{
		CosmShowMessage(TEXT("That body has no colonizable surface"), FColor::Orange);
		return;
	}
	UWorld* World = GetWorld();
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	UCosmColonySubsystem* Colony = GetColonySubsystem();
	if (!Colony)
	{
		return;
	}

	PreColonyPawn = GetPawn();
	if (!CreateColonyView(Planet, Body, FocusDir))
	{
		PreColonyPawn.Reset();
		CosmShowMessage(TEXT("Could not create the colony view"), FColor::Orange);
		return;
	}

	if (FlightHudRoot.IsValid())
	{
		FlightHudRoot->SetVisibility(EVisibility::Collapsed);
	}

	SAssignNew(ColonyScreen, SCosmColonyScreen).Controller(this);
	GEngine->GameViewport->AddViewportWidgetContent(ColonyScreen.ToSharedRef(), 260);
	bColonyScreenOpen = true;
	bColonyMouseDown = false;
	bColonyDragging = false;
	bColonyPressLeft = true;

	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	InputMode.SetWidgetToFocus(GEngine->GameViewport->GetGameViewportWidget());
	SetInputMode(InputMode);
	UE_LOG(LogTemp, Display, TEXT("CosmColonyView: opened on %s"), *Planet->GetName());
}

bool ACosmPlayerController::SwitchColonyPlanet(FCosmBodyHandle Body)
{
	if (!bColonyScreenOpen || !ColonyViewPawn)
	{
		UE_LOG(LogTemp, Verbose, TEXT("CosmColonyView: switch requested while view is closed"));
		return false;
	}
	if (ColonyViewPawn->GetBodyHandle().Handle == Body.Handle)
	{
		return true;
	}

	UWorld* World = GetWorld();
	UCosmColonySubsystem* Colony = GetColonySubsystem();
	if (!World || !Colony)
	{
		return false;
	}
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Body);
	if (!Planet || !Planet->GetPlanetDefinition()
		|| !Planet->GetPlanetDefinition()->bColonizable)
	{
		UE_LOG(LogTemp, Verbose, TEXT("CosmColonyView: switch target has no planet actor"));
		return false;
	}

	FVector FocusDir(0.0, 0.0, 1.0);
	const bool bSwitched = CreateColonyView(Planet, Body, FocusDir);
	UE_LOG(LogTemp, Verbose, TEXT("CosmColonyView: switch to %s -> %s"),
		*Planet->GetName(), bSwitched ? TEXT("ok") : TEXT("failed"));
	return bSwitched;
}

void ACosmPlayerController::CloseColonyScreen()
{
	if (!bColonyScreenOpen)
	{
		return;
	}
	if (ColonyScreen.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(ColonyScreen.ToSharedRef());
	}
	ColonyScreen.Reset();

	if (APawn* ReturnPawn = ResolveVesselControlPawn(PreColonyPawn.Get()))
	{
		Possess(ReturnPawn);
		SetViewTargetWithBlend(ReturnPawn, 0.0f);
		if (UWorld* World = GetWorld())
		{
			if (UCosmOriginSubsystem* Origin =
				World->GetSubsystem<UCosmOriginSubsystem>())
			{
				Origin->SetFocusActor(ReturnPawn);
				Origin->SetRebaseEnabled(true);
			}
		}
	}
	if (ColonyViewPawn)
	{
		ColonyViewPawn->Destroy();
		ColonyViewPawn = nullptr;
	}
	PreColonyPawn.Reset();
	bColonyScreenOpen = false;
	bColonyMouseDown = false;
	bColonyDragging = false;

	if (!bMapMode && !IsSurveying())
	{
		ApplyCameraInputMode();
	}
	RefreshFlightHudVisibility();
}

void ACosmPlayerController::TickColonyView()
{
	if (!bColonyScreenOpen || !ColonyViewPawn)
	{
		return;
	}

	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!GetMousePosition(MouseX, MouseY))
	{
		return;
	}
	// F2 hub / visualization windows / planner / arch / monitor sit above or
	// beside the colony view; never orbit or select the planet through them.
	if (IsVisualizationPointerOver() || IsTransferPlannerPointerOver()
		|| IsArchWindowPointerOver() || IsMonitorPointerOver())
	{
		bColonyMouseDown = false;
		bColonyDragging = false;
		return;
	}
	int32 ViewX = 0;
	int32 ViewY = 0;
	GetViewportSize(ViewX, ViewY);
	const FVector2D Mouse(MouseX, MouseY);
	const bool bOverPanel = ViewX > 0 && ViewY > 0
		&& (Mouse.X > ViewX - 400.0 || Mouse.Y < 62.0
			|| (Mouse.X < 280.0 && Mouse.Y < 430.0));
	const bool bLmbDown = FSlateApplication::Get()
		.GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
	const bool bRmbDown = FSlateApplication::Get()
		.GetPressedMouseButtons().Contains(EKeys::RightMouseButton);
	const bool bMouseDown = bLmbDown || bRmbDown;

	if (bMouseDown && !bColonyMouseDown)
	{
		bColonyMouseDown = true;
		bColonyDragging = false;
		bColonyPressLeft = bLmbDown;
		ColonyMouseStart = Mouse;
		ColonyMouseLast = Mouse;
		if (bOverPanel)
		{
			// Slate owns panel clicks. The planet list also gets a controller
			// fallback so switching works even when a button's Slate hit is
			// swallowed by the focused viewport.
			if (bLmbDown && Mouse.X < 280.0 && ColonyScreen.IsValid())
			{
				ColonyScreen->TrySelectPlanetAtScreen(Mouse);
			}
		}
	}
	else if (bMouseDown && bColonyMouseDown)
	{
		if (!bColonyDragging && FVector2D::DistSquared(Mouse, ColonyMouseStart) > 36.0)
		{
			bColonyDragging = true;
		}
		if (bColonyDragging && !bOverPanel
			&& bColonyPressLeft == bUseLeftMouseLook)
		{
			ColonyViewPawn->RotateBy(
				static_cast<float>(Mouse.X - ColonyMouseLast.X),
				static_cast<float>(Mouse.Y - ColonyMouseLast.Y));
		}
		ColonyMouseLast = Mouse;
	}
	else if (!bMouseDown && bColonyMouseDown)
	{
		const bool bWasDragging = bColonyDragging;
		const bool bPressLeft = bColonyPressLeft;
		bColonyMouseDown = false;
		bColonyDragging = false;
		if (!bWasDragging && bPressLeft && !bOverPanel)
		{
			ColonyViewPawn->SelectAtScreen(this);
		}
		else if (!bWasDragging && bPressLeft && bOverPanel
			&& ColonyScreen.IsValid())
		{
			// Slate can swallow panel clicks when the viewport owns focus.
			// Resolve AIM/BACK/catalog by their real button geometry instead of
			// guessing rows; this also prevents BACK from re-entering a district.
			ColonyScreen->TryHandlePanelClickAtScreen(Mouse);
		}
	}
}

void ACosmPlayerController::CosmLoadModCraft(const FString& DefinitionId)
{
	const UCosmContentCatalog* Content = UCosmContentCatalog::Get(*this);
	const FName Id(*DefinitionId);
	if (!Content || !Content->ResolveCraft(Id))
	{
		CosmShowMessage(FString::Printf(TEXT("Unknown craft '%s'"), *DefinitionId), FColor::Orange);
		return;
	}
	UCosmVabSubsystem* Vab = GetWorld()->GetSubsystem<UCosmVabSubsystem>();
	if (Vab && !Vab->IsInVab())
	{
		EnterVab();
	}
	if (Vab && Vab->IsInVab())
	{
		Vab->LoadCatalogCraft(Id);
	}
}

void ACosmPlayerController::HandleMapClickAtCursor()
{
	COSM_ARCH_SCOPE_CAT(TEXT("HandleMapClickAtCursor"), TEXT("Map"));
	if (!bMapMode || !MapPawn
		|| MapBodyMenu.IsValid() || MapVesselMenu.IsValid()
		|| IsTransferPlannerPointerOver() || IsVisualizationPointerOver()
		|| IsArchWindowPointerOver() || IsMonitorPointerOver())
	{
		return;
	}

	TArray<FCosmMapVesselMarker> Candidates;
	MapPawn->GetVesselMarkersAtCursor(*this, Candidates);
	if (!Candidates.IsEmpty())
	{
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		GetMousePosition(MouseX, MouseY);
		const FVector2D ScreenPos(MouseX, MouseY);
		MapLastClick = ScreenPos;
		MapLastClickSec = FPlatformTime::Seconds();
		if (Candidates.Num() == 1)
		{
			ChooseMapVesselMarker(Candidates[0], ScreenPos);
		}
		else
		{
			OpenMapVesselPicker(Candidates, ScreenPos);
		}
		return;
	}

	// Functional-building icon -> open its colony district directly.
	if (ACosmSystemMapHUD* MapHUD = Cast<ACosmSystemMapHUD>(GetHUD()))
	{
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		if (GetMousePosition(MouseX, MouseY))
		{
			FCosmBodyHandle BuildingBody;
			FVector FocusDir = FVector::ZeroVector;
			FString BuildingLabel;
			if (MapHUD->HitTestColonyBuildingAtScreen(
				FVector2D(MouseX, MouseY), BuildingBody,
				FocusDir, BuildingLabel))
			{
				UCosmColonySubsystem* ColonySubsystem = GetColonySubsystem();
				ACosmPlanetActor* Planet = ColonySubsystem
					? ColonySubsystem->FindPlanet(BuildingBody) : nullptr;
				if (Planet)
				{
					CloseMapBodyMenu();
					CloseMapVesselMenu();
					CloseMapMode();
					OpenColonyScreenForPlanet(Planet, BuildingBody, FocusDir);
					return;
				}
				CosmShowMessage(FString::Printf(
					TEXT("Colony view unavailable for %s"), *BuildingLabel),
					FColor::Orange);
			}
		}
	}

	float PickX, PickY;
	if (!GetMousePosition(PickX, PickY)) { return; }
	MapLastClick = FVector2D(PickX, PickY);
	MapLastClickSec = FPlatformTime::Seconds();
	if (const FCosmMapPick* Pick = GetMapPick(); Pick && (Pick->Screen - MapLastClick).Size() <= 14.0)
	{
		OpenOrbitMenu(MapLastClick, false);
		return;
	}
	const FName OrbitId = MapPawn->HitTestSwarmOrbitAtScreen(this);
	if (!OrbitId.IsNone())
	{
		MapPawn->FocusSwarmRecord(OrbitId);
		CosmShowMessage(FString::Printf(
			TEXT("Tracking %s orbit - click node to view vessel"),
			*OrbitId.ToString()), FColor::Cyan);
		return;
	}

	// Body click -> second-click menu (focus / set target).
	const FCosmBodyHandle Body = MapPawn->HitTestBodyAtScreen(this);
	if (Body.IsValid())
	{
		MapPawn->ClearSelectedSwarm();
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		GetMousePosition(MouseX, MouseY);
		OpenMapBodyMenu(Body, FVector2D(MouseX, MouseY));
		return;
	}

	CloseMapBodyMenu();
}

void ACosmPlayerController::OnConfirmPlacement()
{
	if (IsArchWindowPointerOver() || IsTransferPlannerPointerOver() || IsVisualizationPointerOver()
		|| IsMonitorPointerOver() || bColonyScreenOpen)
	{
		return;
	}
	COSM_ARCH_SCOPE_CAT(TEXT("OnConfirmPlacement"), TEXT("Colony"));
	if (bVabMode)
	{
		if (UCosmVabSubsystem* Vab = GetWorld()
			? GetWorld()->GetSubsystem<UCosmVabSubsystem>() : nullptr)
		{
			Vab->HandleClick();
		}
		return;
	}
	if (bMapMode)
	{
		// While the confirmation menu or the virtual panel is open its Slate
		// widgets own the click.
		if (!MapPawn || MapBodyMenu.IsValid()
			|| MapVesselMenu.IsValid() || bVirtualControlPanelOpen)
		{
			return;
		}

		if (bMapPan || bManeuverHandleDragging || bManeuverTimeDragging || bDevConsoleOpen) { return; }
		UpdateManeuverHandleHover();
		UpdateMapPick();
		bMapBlockLook = false;
		// KSP-style maneuver handle: pressing on a handle starts a drag that
		// retunes the selected node component; it must not arm a map click.
		{
			float MouseX = 0.0f;
			float MouseY = 0.0f;
			int32 HandleIndex = -1;
			FVector2D HandleScreen = FVector2D::ZeroVector;
			FVector2D AxisDir = FVector2D::ZeroVector;
			double MpsPerPixel = 0.0;
			if (GetMousePosition(MouseX, MouseY)
				&& MapPawn->HitTestManeuverHandleAtScreen(this, HandleIndex, HandleScreen, AxisDir, MpsPerPixel))
			{
				const double Now = FPlatformTime::Seconds();
				const FVector2D Pos(MouseX, MouseY);
				if (MapLastHandle == HandleIndex && Now - MapLastClickSec < 0.38
					&& (Pos - MapLastClick).Size() < 6.0 && CanEditMapPlan())
				{
					FMapPlan Before = CaptureMapPlan();
					if (FCosmManeuverNode* Node = GetManeuverStagePtr(Before.Selected))
					{
						if (HandleIndex < 2) { Node->ProgradeMps = 0; }
						else if (HandleIndex < 4) { Node->NormalMps = 0; }
						else { Node->RadialMps = 0; }
						if (!RebuildManeuverChain(Before.Selected, true)) { RestoreMapPlan(Before); }
						else { RecordMapEdit(Before); }
					}
					MapLastHandle = INDEX_NONE;
					return;
				}
				MapLastHandle = HandleIndex;
				MapLastClick = Pos;
				MapLastClickSec = Now;
				if (CanEditMapPlan()) { BeginManeuverHandleDrag(HandleIndex, Pos, AxisDir, MpsPerPixel); }
				bMapClickPending = false;
				bMapClickMoved = true;
				return;
			}
		}

		MapLastHandle = INDEX_NONE;
		// Maneuver node hub: dragging it along the base orbit scrubs T+/T-.
		// The hub owns the press even when editing is currently locked so a
		// click on the node center never falls through and re-places the node.
		{
			FVector2D TimeCenter = FVector2D::ZeroVector;
			if (MapPawn->HitTestManeuverTimeHandleAtScreen(this, TimeCenter))
			{
				if (CanEditMapPlan()) { BeginManeuverTimeDrag(GetFlightState().SelectedManeuverStage); }
				bMapClickPending = false;
				bMapClickMoved = true;
				return;
			}
		}

		// Defer map selection until release. The same LMB may be the look
		// button; if the cursor moves far enough, UpdateMapDrag consumes it as
		// a rotate and this pending click is cancelled.
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		if (GetMousePosition(MouseX, MouseY))
		{
			MapClickStartPos = FVector2D(MouseX, MouseY);
		}
		bMapClickPending = true;
		bMapClickMoved = false;
		return;
	}

	if (IsSurveying())
	{
		return;
	}

	UCosmBuildManager* Build = GetWorld() ? GetWorld()->GetSubsystem<UCosmBuildManager>() : nullptr;
	if (Build && Build->IsPlacing())
	{
		Build->ConfirmPlacement();
	}
}

void ACosmPlayerController::OnCancelPlacement()
{
	if (IsArchWindowPointerOver() || IsTransferPlannerPointerOver() || IsVisualizationPointerOver()
		|| IsMonitorPointerOver())
	{
		return;
	}
	COSM_ARCH_SCOPE_CAT(TEXT("OnCancelPlacement"), TEXT("Colony"));
	if (bVabMode)
	{
		if (UCosmVabSubsystem* Vab = GetWorld()
			? GetWorld()->GetSubsystem<UCosmVabSubsystem>() : nullptr)
		{
			Vab->CancelPending();
		}
		return;
	}
	if (bMapMode)
	{
		if (bManeuverHandleDragging)
		{
			EndManeuverHandleDrag(true);
			return;
		}
		if (bManeuverTimeDragging)
		{
			EndManeuverTimeDrag(true);
			return;
		}
		CloseMapBodyMenu();
		CloseMapVesselMenu();
		return;
	}
	if (IsSurveying())
	{
		return;
	}

	UCosmBuildManager* Build = GetWorld() ? GetWorld()->GetSubsystem<UCosmBuildManager>() : nullptr;
	if (Build && Build->IsPlacing())
	{
		Build->CancelPlaceMode();
	}
}

void ACosmPlayerController::OnPossessNearestVessel()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnPossessNearestVessel"), TEXT("Input"));
	if (bVabMode)
	{
		return;
	}
	if (bMapMode)
	{
		return;
	}
	if (bEvaMode)
	{
		ExitEvaInWorld();
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (IsSurveying()) { OnBoardRocket(); return; }

	if (GetPawn() && GetPawn()->IsA<AVessel>())
	{
		// Already flying: V is the KSP-style camera cycle
		// Auto -> Free -> Orbital -> Chase -> Auto.
		CameraRig->CycleCameraViewMode();
		ApplyCameraInputMode();
		return;
	}

	if (APawn* Current = GetPawn())
	{
		if (!Current->IsA<AVessel>())
		{
			SurveyPawnRef = Current;
		}
	}

	// No distance gate: the demo vessel may be on the other side of the planet.
	AVessel* Best = nullptr;
	double BestDistSq = TNumericLimits<double>::Max();
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		AVessel* Candidate = *It;
		if (!Candidate)
		{
			continue;
		}
		const double DistSq = FVector::DistSquared(
			Candidate->GetActorLocation(),
			GetPawn() ? GetPawn()->GetActorLocation() : FVector::ZeroVector);
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			Best = Candidate;
		}
	}

	if (Best)
	{
		Best = Best->GetDockControlVessel();
		if (Best != GetFlightVessel())
		{
			ReleaseFlightWarpForSwitch();
		}
		Possess(Best);
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			Origin->SetFocusActor(Best);
		}
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(
				5, 4.0f, FColor::Green,
				TEXT("Boarded vessel: W/S throttle, X cut, A/D yaw, arrows pitch, Q/E roll, F back to survey"));
		}
	}
	else if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(5, 4.0f, FColor::Red, TEXT("No vessel in this universe"));
	}
}

void ACosmPlayerController::OnReturnToSurveyPawn()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnReturnToSurveyPawn"), TEXT("Input"));
	// F is the flap-switch key while piloting an aircraft with movable surfaces.
	if (GetAircraftSystemVessel()) { return; }
	if (bEvaMode)
	{
		ExitEvaInWorld();
		return;
	}
	if (IsSurveying())
	{
		OnReturnToSpace();
		return;
	}

	if (bMapMode)
	{
		CloseMapMode();
	}

	APawn* Survey = SurveyPawnRef.Get();
	if (Survey)
	{
		ReleaseFlightWarpForSwitch();
		Possess(Survey);
		if (UWorld* World = GetWorld())
		{
			if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
			{
				Origin->SetFocusActor(Survey);
			}
		}
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(5, 4.0f, FColor::Green, TEXT("Survey mode"));
		}
	}
}

bool ACosmPlayerController::MakeLandingSiteForDirection(
	ACosmPlanetActor* PlanetActor,
	const FVector& LandingDir,
	FCosmLandingSite& OutSite) const
{
	if (!PlanetActor)
	{
		return false;
	}
	UPlanetDefinition* Definition = PlanetActor->GetPlanetDefinition();
	if (!Definition)
	{
		return false;
	}

	const FVector Dir = PlanetActor->GetActorQuat().UnrotateVector(LandingDir).GetSafeNormal();
	if (Dir.IsNearlyZero())
	{
		return false;
	}
	const FCosmQuadId Tile = CosmSurfaceTiles::FindQuadForDir(
		Dir, CosmSurfaceTiles::DefaultLevel);
	FVector TileUp;
	FVector TileEast;
	FVector TileNorth;
	CosmSurfaceTiles::QuadFrame(Tile, TileUp, TileEast, TileNorth);
	const FVector2D TileOffsetM = CosmSurfaceTiles::QuadLocalOffsetMeters(
		Tile, Dir, Definition->RadiusMeters);
	UCosmPlanetGeography* Geography = PlanetActor->GetGeography();
	const double SurfaceHeightM = PlanetActor->GetHeightAtDirMeters(Dir);
	// Marine and terrestrial biomes share the same signed sea datum.
	const double AltitudeAboveSeaM = SurfaceHeightM - Definition->SeaLevelMeters;

	double TempC = Definition->BaseTemperatureC;
	double Moisture = 0.55;
	if (Geography && Geography->IsInitialized())
	{
		Geography->EvalClimate(Dir, AltitudeAboveSeaM, TempC, Moisture);
	}
	else
	{
		Definition->EvalClimate(Dir, AltitudeAboveSeaM, TempC, Moisture);
	}
	const UBiomeDefinition* Biome = Definition->SelectBiome(
		TempC, Moisture, AltitudeAboveSeaM);

	const FString PlanetName = Definition->DisplayName.ToString();
	uint32 SeedHash = FCrc::StrCrc32(*PlanetName);
	SeedHash = HashCombine(SeedHash, GetTypeHash(FMath::RoundToInt32(Dir.X * 100000.0)));
	SeedHash = HashCombine(SeedHash, GetTypeHash(FMath::RoundToInt32(Dir.Y * 100000.0)));
	SeedHash = HashCombine(SeedHash, GetTypeHash(FMath::RoundToInt32(Dir.Z * 100000.0)));
	int32 Seed = static_cast<int32>(SeedHash & 0x7fffffffu);
	if (Seed == 0)
	{
		Seed = 1;
	}

	FCosmLandingSite Site;
	Site.bValid = true;
	Site.PlanetName = PlanetName;
	Site.PlanetRadiusM = Definition->RadiusMeters;
	Site.SurfaceGravity = Definition->SurfaceGravity;
	Site.AtmosphereTopM = Definition->Atmosphere.TopAltitudeMeters;
	Site.Direction = Dir;
	if (UWorld* SiteWorld = GetWorld())
	{
		if (UCosmOrbitSubsystem* SiteOrbit = SiteWorld->GetSubsystem<UCosmOrbitSubsystem>())
		{
			const UPlanetDefinition* SiteDef = PlanetActor ? PlanetActor->GetPlanetDefinition() : nullptr;
			const FCosmBodyHandle SiteBody = PlanetActor
				? SiteOrbit->FindSOIBody(PlanetActor->GetUniversePosMeters()) : FCosmBodyHandle();
			FCosmBodyInfo SiteBodyInfo;
			FCosmBodyInfo SiteStarInfo;
			if (SiteDef && SiteBody.IsValid()
				&& SiteOrbit->GetBodyInfo(SiteBody, SiteBodyInfo)
				&& SiteOrbit->GetBodyInfo(SiteOrbit->GetRootBodyHandle(), SiteStarInfo))
			{
				const FVector SiteToStar =
					(SiteStarInfo.UniPosM - SiteBodyInfo.UniPosM).GetSafeNormal();
				Site.SunDirectionWorld = SiteToStar;
				const FQuat SiteRotation =
					UCosmPlanetSceneSubsystem::GetEffectiveRotation(*SiteDef, SiteBodyInfo.UniverseTimeSec);
				Site.SunDirectionLocal = SiteRotation.Inverse().RotateVector(SiteToStar);
			}
		}
	}
	Site.Seed = Seed;
	Site.BiomeName = Biome ? Biome->BiomeId.ToString() : FString(TEXT("grassland"));
	Site.TempC = TempC;
	Site.Moisture = Moisture;
	Site.PlanetSeed = Geography ? Geography->GetSeed() : Seed;
	Site.TectonicPlateCount = Definition->TectonicPlateCount;
	Site.ContinentalPlateFraction = Definition->ContinentalPlateFraction;
	Site.PlanetSeaLevelM = Definition->SeaLevelMeters;
	Site.PlanetBaseTemperatureC = Definition->BaseTemperatureC;
	Site.bPlanetHasOcean = Definition->bHasOcean;
	Site.PlanetOceanFraction = Definition->OceanFraction;
	Site.PlanetOceanColor = Definition->OceanColor;
	Site.LandingElevationM = SurfaceHeightM - Definition->SeaLevelMeters;
	Site.TileFace = Tile.Face;
	Site.TileLevel = Tile.Level;
	Site.TileX = static_cast<int32>(Tile.X);
	Site.TileY = static_cast<int32>(Tile.Y);
	Site.TileCenterDirection = TileUp;
	Site.TileSizeM = CosmSurfaceTiles::QuadArcMeters(Tile, Definition->RadiusMeters);
	Site.TileName = CosmSurfaceTiles::QuadName(Tile);
	Site.TileLocalX = TileOffsetM.X;
	Site.TileLocalY = TileOffsetM.Y;
	OutSite = Site;

	UE_LOG(LogTemp, Display,
		TEXT("CosmSurface: landing site %s dir=(%.3f,%.3f,%.3f) height=%.0f m temp=%.1f C moisture=%.2f biome=%s tile=%s local=(%.0f,%.0f) size=%.1f km"),
		*PlanetName, Dir.X, Dir.Y, Dir.Z,
		SurfaceHeightM, TempC, Moisture, *Site.BiomeName,
		*CosmSurfaceTiles::QuadName(Tile), TileOffsetM.X, TileOffsetM.Y,
		Site.TileSizeM / 1000.0);
	return true;
}

void ACosmPlayerController::OnLandOnSurface()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnLandOnSurface"), TEXT("Surface"));
	// G is the landing-gear handle while piloting an aircraft with retractable gear.
	if (GetAircraftSystemVessel()) { return; }
	if (bVabMode)
	{
		return;
	}
	if (bEvaMode)
	{
		return;
	}
	if (IsSurveying())
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange, TEXT("Already on the surface"));
		}
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// An already landed vessel uses the normal E egress path.
	if (!CanIssueFlightCommand()) { return; }
	if (AVessel* Ship = GetFlightVessel(); Ship && CosmFlightSurface::CanRecover(*Ship))
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Green,
				TEXT("Already landed - press E for surface/EVA"));
		}
		return;
	}

	if (bMapMode)
	{
		CloseMapMode();
	}

	auto ShowMessage = [](const FString& Message, const FColor& Color)
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 3.0f, Color, Message);
		}
	};

	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	if (!Orbit)
	{
		return;
	}

	APawn* CurrentPawn = GetPawn();
	if (!CurrentPawn)
	{
		return;
	}
	AVessel* Lander = Cast<AVessel>(CurrentPawn);
	if (!Lander)
	{
		ShowMessage(TEXT("Landing requires a possessed vessel"), FColor::Orange);
		return;
	}

	const FCosmBodyHandle Soi = Orbit->FindSOIBodyAtTime(
		Lander->GetUniversePosMeters(), Lander->GetStateUniverseTimeSec());
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface)
	{
		ShowMessage(TEXT("No landable body in this SOI"), FColor::Orange);
		return;
	}

	ACosmPlanetActor* PlanetActor = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Soi);
	UPlanetDefinition* Definition = PlanetActor ? PlanetActor->GetPlanetDefinition() : nullptr;
	if (!PlanetActor || !Definition)
	{
		ShowMessage(TEXT("This body has no surface definition"), FColor::Orange);
		return;
	}

	FVector Relative;
	FVector RelVelMps;
	if (!Lander->GetBodyRelativeState(Soi, Relative, RelVelMps))
	{
		return;
	}
	const double DistanceM = Relative.Size();
	if (DistanceM < 1.0)
	{
		return;
	}

	const double AltitudeM = DistanceM - Info.SurfaceRadiusM;
	const double AltitudeLimitM = CosmSurface::LandingAltitudeLimitM(Info.AtmosphereTopM);
	if (AltitudeM < 0.0 || AltitudeM > AltitudeLimitM)
	{
		ShowMessage(
			FString::Printf(TEXT("Landing needs near orbit (< %.0f km); current altitude %.0f km"),
				AltitudeLimitM / 1000.0, AltitudeM / 1000.0),
			FColor::Orange);
		return;
	}

	// If a route/navigation target is active, do not let L silently land on a
	// different body. This is the "moon flight teleports to Foundry-1" case:
	// the transfer never left the home SOI, but L still loaded its surface.
	const FCosmBodyHandle IntendedTarget = GetActiveNavigationTarget();
	FCosmBodyInfo IntendedInfo;
	FString IntendedName;
	if (IntendedTarget.IsValid() && IntendedTarget != Soi
		&& Orbit->GetBodyInfo(IntendedTarget, IntendedInfo))
	{
		IntendedName = IntendedInfo.Name.ToString();
		const double Now = World->GetTimeSeconds();
		const bool bConfirmed = bLandConfirmPending
			&& LandConfirmBodyName == Info.Name.ToString()
			&& LandConfirmTargetName == IntendedName
			&& Now <= LandConfirmDeadline;
		if (!bConfirmed)
		{
			bLandConfirmPending = true;
			LandConfirmDeadline = Now + 6.0;
			LandConfirmBodyName = Info.Name.ToString();
			LandConfirmTargetName = IntendedName;
			UE_LOG(LogTemp, Warning,
				TEXT("CosmLand: confirm required current=%s target=%s alt=%.1f km"),
				*Info.Name.ToString(), *IntendedName, AltitudeM / 1000.0);
			if (GEngine)
			{
				GEngine->AddOnScreenDebugMessage(-1, 6.0f, FColor::Orange,
					FString::Printf(
						TEXT("LANDING BLOCKED: you are at %s, not %s.\nPress G again within 6 s to land at %s; [9] clears the route."),
						*Info.Name.ToString(), *IntendedName,
						*Info.Name.ToString()));
			}
			return;
		}
	}
	bLandConfirmPending = false;

	// A neighbouring dry tile can be beyond this vessel's braking range.
	FString Error;
	if (!World->GetSubsystem<UCosmFlightControlSubsystem>()->StartLanding(*Lander, Relative / DistanceM, Error))
	{
		ShowMessage(Error, FColor::Orange);
		return;
	}
	ShowMessage(TEXT("Powered landing armed. X cancels. Press E after a safe touchdown."), FColor::Cyan);
}

void ACosmPlayerController::OnReturnToSpace()
{
	if (!IsSurveying())
	{
		return;
	}

	ReturnToSpace();
}

void ACosmPlayerController::CosmLand()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmLand"), TEXT("Debug"));
	OnLandOnSurface();
}

void ACosmPlayerController::CosmOrbit()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmOrbit"), TEXT("Debug"));
	OnReturnToSpace();
}

void ACosmPlayerController::CosmVessel()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmVessel"), TEXT("Debug"));
	OnPossessNearestVessel();
}

void ACosmPlayerController::CosmCircularize()
{
	if (IsCareerFlight())
	{
		MissionCircularize();
		return;
	}
	COSM_ARCH_SCOPE_CAT(TEXT("CosmCircularize"), TEXT("Debug"));
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		CosmShowMessage(TEXT("Possess a vessel first (V)"), FColor::Orange);
		return;
	}
	FString Message;
	if (Vessel->CircularizeOrbit(Message))
	{
		CosmShowMessage(Message, FColor::Green);
	}
	else
	{
		CosmShowMessage(Message, FColor::Orange);
	}
}

void ACosmPlayerController::OnToggleControlPanel()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnToggleControlPanel"), TEXT("UI"));
	if (bVabMode)
	{
		return;
	}
	SetVirtualControlPanelOpen(!bVirtualControlPanelOpen);
}

void ACosmPlayerController::MissionCircularize()
{
	if (!CanIssueFlightCommand()) { return; }
	if (IsCareerFlight())
	{
		FString Result;
		const bool bQueued = GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->QueueOrbitOperation(
			*GetFlightVessel(), ECosmOrbitOperation::CircularizeAtApoapsis, 0.0, Result);
		CosmShowMessage(Result, bQueued ? FColor::Green : FColor::Orange);
		return;
	}
	COSM_ARCH_SCOPE_CAT(TEXT("MissionCircularize"), TEXT("Mission"));
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Vessel || !Orbit)
	{
		CosmCircularize();
		return;
	}

	const FCosmBodyHandle Soi =
		Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	FCosmBodyInfo Current;
	if (!Orbit->GetBodyInfo(Soi, Current) || Current.GM <= 0.0)
	{
		CosmCircularize();
		return;
	}

	// A vertical pad launch hands off with almost no orbital plane. Put the
	// insertion orbit directly into Dustmoon's plane so the lunar transfer
	// node does not need a ~90 degree plane change.
	if (Current.Name.ToString().Equals(TEXT("Foundry-1"), ESearchCase::IgnoreCase))
	{
		FCosmBodyInfo Moon;
		bool bFoundMoon = false;
		TArray<FCosmBodyInfo> All;
		Orbit->GetAllBodies(All);
		for (const FCosmBodyInfo& Body : All)
		{
			if (Body.Name.ToString().Equals(TEXT("Dustmoon"), ESearchCase::IgnoreCase))
			{
				Moon = Body;
				bFoundMoon = true;
				break;
			}
		}
		if (bFoundMoon)
		{
			const FVector MoonRel = Moon.UniPosM - Current.UniPosM;
			const FVector MoonVel = Moon.UniVelMps - Current.UniVelMps;
			FVector Normal = FVector::CrossProduct(MoonRel, MoonVel).GetSafeNormal();
			if (!Normal.IsNearlyZero())
			{
				const FVector RelPos = Vessel->GetUniversePosMeters() - Current.UniPosM;
				const double R = RelPos.Size();
				if (R > Current.SurfaceRadiusM + 1000.0)
				{
					const FVector Radial = RelPos / R;
					FVector InPlaneRadial = Radial - Normal * FVector::DotProduct(Radial, Normal);
					if (!InPlaneRadial.IsNearlyZero())
					{
						InPlaneRadial = InPlaneRadial.GetSafeNormal();
						const FVector NewPos = Current.UniPosM + InPlaneRadial * R;
						const FVector Prograde = FVector::CrossProduct(
							Normal, InPlaneRadial).GetSafeNormal();
						const FVector NewVel = Prograde * FMath::Sqrt(Current.GM / R);
						Vessel->SetUniverseState(NewPos, NewVel);
						if (Vessel->ForceRailsState(NewPos, NewVel))
						{
							Vessel->SetActorRotation(
								FRotationMatrix::MakeFromZ(Prograde).Rotator());
							CosmShowMessage(
								FString::Printf(
									TEXT("CIRCULARIZED at %.0f km in the Dustmoon orbital plane"),
									(R - Current.SurfaceRadiusM) / 1000.0),
								FColor(120, 235, 180));
							UE_LOG(LogTemp, Display,
								TEXT("CosmMission: launch orbit aligned to Dustmoon plane at %.0f km"),
								(R - Current.SurfaceRadiusM) / 1000.0);
							return;
						}
					}
				}
			}
		}
	}

	CosmCircularize();
}

void ACosmPlayerController::MissionFullThrottle()
{
	COSM_ARCH_SCOPE_CAT(TEXT("MissionFullThrottle"), TEXT("Mission"));
	if (!CanIssueFlightCommand()) { return; }
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (Vessel)
	{
		if (Vessel->IsOnRails())
		{
			Vessel->ToggleManual();
		}
		Vessel->SetVirtualThrottleAxis(1.0f);
	}
}

void ACosmPlayerController::CosmSetOrbit(float AltitudeKm)
{
	if (!AllowSandboxTools()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("CosmSetOrbit"), TEXT("Debug"));
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		CosmShowMessage(TEXT("Possess a vessel first (V)"), FColor::Orange);
		return;
	}
	const double AltitudeM = FMath::Max(static_cast<double>(AltitudeKm), 1.0) * 1000.0;
	FString Message;
	if (Vessel->SetCircularOrbit(AltitudeM, Message))
	{
		CosmShowMessage(Message, FColor::Green);
	}
	else
	{
		CosmShowMessage(Message, FColor::Orange);
	}
}

void ACosmPlayerController::CosmHomeOrbit()
{
	if (!AllowSandboxTools()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("CosmHomeOrbit"), TEXT("Debug"));
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (!Orbit || !Time || !Vessel)
	{
		return;
	}

	FCosmBodyInfo Home;
	bool bFound = false;
	TArray<FCosmBodyInfo> All;
	Orbit->GetAllBodies(All);
	for (const FCosmBodyInfo& Body : All)
	{
		if (Body.Name.ToString().Equals(
			TEXT("Foundry-1"), ESearchCase::IgnoreCase))
		{
			Home = Body;
			bFound = true;
			break;
		}
	}
	if (!bFound || Home.GM <= 0.0 || Home.SurfaceRadiusM <= 0.0)
	{
		CosmShowMessage(TEXT("HOME ORBIT: Foundry-1 unavailable"), FColor::Orange);
		return;
	}

	// Day-side radial direction (away from the star), not the current
	// heliocentric position of the vessel.
	FVector Dir = -Home.UniPosM.GetSafeNormal();
	if (Dir.IsNearlyZero())
	{
		Dir = FVector(1.0, 0.0, 0.0);
	}
	FVector Normal = FVector::CrossProduct(
		Home.UniPosM, Home.UniVelMps).GetSafeNormal();
	if (Normal.IsNearlyZero())
	{
		Normal = FVector(0.0, 0.0, 1.0);
	}
	FVector Prograde = FVector::CrossProduct(Normal, Dir).GetSafeNormal();
	if (Prograde.IsNearlyZero())
	{
		Prograde = FVector(0.0, 1.0, 0.0);
	}
	const double R = Home.SurfaceRadiusM + 200000.0;
	const FVector NewPos = Home.UniPosM + Dir * R;
	const FVector NewVel =
		Prograde * FMath::Sqrt(Home.GM / R);

	if (GetFlightState().bNodeBurnActive)
	{
		StopNodeBurn(true);
	}
	if (GetFlightState().bWarpToTargetActive)
	{
		CancelTargetWarp(false);
	}
	if (GetFlightState().bAutoTransferActive)
	{
		DisableAutoTransfer();
	}
	GetFlightState().ActiveManeuverNode = FCosmManeuverNode();
	if (!Vessel->ForceRailsStateAround(Home.Handle, NewPos, NewVel))
	{
		CosmShowMessage(TEXT("HOME ORBIT: could not establish the orbit"), FColor::Orange);
		return;
	}
	Vessel->SetActorRotation(
		FRotationMatrix::MakeFromXZ(Prograde, Dir).Rotator());
	Time->SetWarpIndex(0);
	CameraRig->ResetAnchor();
	if (bMapMode)
	{
		CloseMapMode();
	}
	SetControlRotation(
		FRotationMatrix::MakeFromXZ(Prograde, Dir).Rotator());
	CosmShowMessage(
		TEXT("HOME ORBIT: 200 km circular around Foundry-1, rails on"),
		FColor(120, 235, 180));
	UE_LOG(LogTemp, Display,
		TEXT("CosmHomeOrbit: 200 km around Foundry-1"));
}

void ACosmPlayerController::CosmOrbitBody(
	const FString& BodyName, float AltitudeKm)
{
	if (!AllowSandboxTools()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("CosmOrbitBody"), TEXT("Debug"));
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	AVessel* Vessel = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		Vessel = Cast<AVessel>(GetPawn());
	}
	if (!Orbit || !Vessel || BodyName.IsEmpty())
	{
		CosmShowMessage(
			TEXT("Usage: CosmOrbitBody <BodyName> <AltitudeKm> (possess a vessel first)"),
			FColor::Orange);
		return;
	}

	Orbit->UpdatePositionsNow();
	TArray<FCosmBodyInfo> All;
	Orbit->GetAllBodies(All);
	FCosmBodyInfo Target;
	bool bFound = false;
	for (const FCosmBodyInfo& Body : All)
	{
		if (Body.Name.ToString().Equals(BodyName, ESearchCase::IgnoreCase))
		{
			Target = Body;
			bFound = true;
			break;
		}
	}
	if (!bFound || Target.GM <= 0.0 || Target.SurfaceRadiusM <= 0.0)
	{
		CosmShowMessage(
			FString::Printf(TEXT("Unknown or unsupported body: %s"), *BodyName),
			FColor::Orange);
		return;
	}

	const double AltM = FMath::Max(static_cast<double>(AltitudeKm), 1.0) * 1000.0;
	// Altitude is above the local terrain, not the datum sphere. The old
	// SurfaceRadius+Alt placement put a 2 km start several kilometres
	// underground on Foundry-1's 4.8 km highlands and produced an instant
	// "touchdown" at orbital speed.
	FVector Up = (-Target.UniPosM).GetSafeNormal();
	if (Up.IsNearlyZero())
	{
		Up = FVector(0.0, 0.0, 1.0);
	}
	double TerrainHeightM = 0.0;
	if (ACosmPlanetActor* TargetPlanet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Target.Handle))
	{
		FCosmSurfaceSample Ground;
		if (!TargetPlanet->SampleSurface(Target.Handle, Target.UniverseTimeSec, Up * Target.SurfaceRadiusM, Ground)) { return; }
		TerrainHeightM = Ground.GetNaturalHeightM();
	}
	const double RadiusM = Target.SurfaceRadiusM + TerrainHeightM + AltM;
	// Park on the day side so the visual test has useful lighting. The orbit
	// normal is taken from the body's own heliocentric motion.
	FVector Normal = FVector::CrossProduct(Up, Target.UniVelMps).GetSafeNormal();
	if (Normal.IsNearlyZero())
	{
		Normal = FVector(0.0, 0.0, 1.0);
	}
	const FVector Tangent = FVector::CrossProduct(Normal, Up).GetSafeNormal();
	const FVector RelPosM = Up * RadiusM;
	// Below the atmosphere top a circular orbit is not a valid state: the
	// vessel immediately drops to manual flight and would cross the ground at
	// ~4 km/s. Start a low-altitude QA pass as a vertical drop instead.
	const bool bSuborbital = AltM < Target.AtmosphereTopM + 5000.0;
	const FVector RelVelMps = bSuborbital
		? FVector::ZeroVector
		: Tangent * FMath::Sqrt(Target.GM / RadiusM);
	if (bSuborbital)
	{
		Vessel->SetUniverseState(
			Target.UniPosM + RelPosM, FVector::ZeroVector);
	}
	else if (!Vessel->ForceRailsStateAround(
		Target.Handle, Target.UniPosM + RelPosM, RelVelMps))
	{
		CosmShowMessage(TEXT("Could not place vessel in that body's SOI"), FColor::Orange);
		return;
	}
	if (Time)
	{
		Time->SetWarpIndex(0);
	}
	if (Origin)
	{
		Origin->SetFocusActor(Vessel);
	}
	CosmShowMessage(
		bSuborbital
			? FString::Printf(TEXT("%s suborbital drop: %.0f km above ground"),
				*Target.Name.ToString(), AltM / 1000.0)
			: FString::Printf(TEXT("%s orbit: %.0f km circular, rails on"),
				*Target.Name.ToString(), AltM / 1000.0),
		FColor(120, 235, 180));
	FCosmBodyHandle FoundSoi = Orbit->FindSOIBody(Target.UniPosM + RelPosM);
	FCosmBodyInfo FoundInfo;
	Orbit->GetBodyInfo(FoundSoi, FoundInfo);
	UE_LOG(LogTemp, Display,
		TEXT("CosmOrbitBody: %s alt=%.1f km radius=%.1f km soi=%.1f km gm=%.3e foundSoi=%s"),
		*Target.Name.ToString(), AltM / 1000.0, RadiusM / 1000.0,
		Target.SOIRadiusM / 1000.0, Target.GM,
		FoundInfo.Name.IsNone() ? TEXT("none") : *FoundInfo.Name.ToString());
}

void ACosmPlayerController::CosmSaveSlot(const FString& SlotName)
{
	UCosmSaveSubsystem* Save = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>() : nullptr;
	if (!Save)
	{
		CosmShowMessage(TEXT("Save subsystem unavailable"), FColor::Orange);
		return;
	}
	FString Error;
	if (Save->SaveSlot(SlotName, Error))
	{
		CosmShowMessage(FString::Printf(TEXT("Saved '%s'"), *SlotName), FColor::Green);
		UE_LOG(LogTemp, Display, TEXT("CosmSave: saved slot '%s'"), *SlotName);
	}
	else
	{
		CosmShowMessage(Error, FColor::Orange);
		UE_LOG(LogTemp, Warning, TEXT("CosmSave: %s"), *Error);
	}
}

void ACosmPlayerController::CosmLoadSlot(const FString& SlotName)
{
	UCosmSaveSubsystem* Save = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>() : nullptr;
	if (!Save)
	{
		CosmShowMessage(TEXT("Save subsystem unavailable"), FColor::Orange);
		return;
	}
	FString Error;
	if (Save->LoadSlot(SlotName, Error))
	{
		const FString Message = FString::Printf(TEXT("Loaded '%s'"), *SlotName);
		CosmShowMessage(Message, FColor::Green);
		UE_LOG(LogTemp, Display, TEXT("CosmSave: %s"), *Message);
	}
	else
	{
		CosmShowMessage(Error, FColor::Orange);
		UE_LOG(LogTemp, Warning, TEXT("CosmSave: %s"), *Error);
	}
}

void ACosmPlayerController::CosmQuickSave()
{
	CosmSaveSlot(TEXT("quick"));
}

void ACosmPlayerController::CosmQuickLoad()
{
	CosmLoadSlot(TEXT("quick"));
}

void ACosmPlayerController::CosmNextVessel()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (bMapMode)
	{
		CosmShowMessage(TEXT("Close the map before switching vessels"), FColor::Orange);
		return;
	}
	AVessel* Current = Cast<AVessel>(GetPawn());
	TArray<AVessel*> Vessels;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (*It && !It->GetDockHost())
		{
			Vessels.Add(*It);
		}
	}
	Vessels.Sort([](const AVessel& A, const AVessel& B)
	{
		return A.GetName() < B.GetName();
	});
	if (Vessels.Num() == 0)
	{
		CosmShowMessage(TEXT("No vessels in this universe"), FColor::Orange);
		return;
	}
	int32 Index = Vessels.IndexOfByKey(Current);
	AVessel* Next = Vessels[(Index + 1) % Vessels.Num()];
	if (Next == Current)
	{
		CosmShowMessage(TEXT("Only one vessel in this universe"), FColor::Orange);
		return;
	}
	if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
	{
		Origin->SetFocusActor(Next);
	}
	if (GetNavigationVesselTarget() == Next)
	{
		ClearNavigationTarget();
	}
	ReleaseFlightWarpForSwitch();
	Possess(Next);
	CosmShowMessage(
		FString::Printf(TEXT("Switched to %s"), *Next->GetName()),
		FColor::Cyan);
	UE_LOG(LogTemp, Display, TEXT("CosmSave: switched to vessel '%s'"),
		*Next->GetName());
}

void ACosmPlayerController::CosmSaveList()
{
	UCosmSaveSubsystem* Save = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>() : nullptr;
	if (!Save)
	{
		return;
	}
	const TArray<FString> Slots = Save->ListSlots();
	UE_LOG(LogTemp, Display, TEXT("CosmSave: %d slot(s)"), Slots.Num());
	for (const FString& Slot : Slots)
	{
		UE_LOG(LogTemp, Display, TEXT("CosmSave: %s"), *Slot);
	}
	CosmShowMessage(
		Slots.IsEmpty() ? TEXT("No save slots")
			: FString::Printf(TEXT("%d save slot(s) - see log"), Slots.Num()),
		FColor::Cyan);
}

void ACosmPlayerController::CosmFixedLOD(int32 Level)
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmFixedLOD"), TEXT("Debug"));
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Orbit || !Origin)
	{
		return;
	}

	FCosmBodyHandle Body;
	if (const AVessel* Vessel = Cast<AVessel>(Origin->GetFocusActor()))
	{
		FOrbitalElements Elements;
		Vessel->GetOrbitElements(Elements, Body);
	}
	if (!Body.IsValid())
	{
		Body = Orbit->FindSOIBody(
			Origin->ToUniverseM(Origin->GetFocusActor()
				? Origin->GetFocusActor()->GetActorLocation()
				: FVector::ZeroVector));
	}
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Body);
	if (!Planet || !Planet->Terrain)
	{
		CosmShowMessage(TEXT("No focused planet terrain"), FColor::Orange);
		return;
	}

	Planet->Terrain->SetFixedLOD(Level >= 0, Level);
	CosmShowMessage(
		Level >= 0
			? FString::Printf(TEXT("Fixed PQS LOD %d on %s"),
				Planet->Terrain->GetFixedLODLevel(),
				*Planet->GetPlanetDefinition()->DisplayName.ToString())
			: FString::Printf(TEXT("Dynamic PQS LOD restored on %s"),
				*Planet->GetPlanetDefinition()->DisplayName.ToString()),
		FColor(120, 235, 180));
	UE_LOG(LogTemp, Display,
		TEXT("CosmFixedLOD: level=%d fixed=%d planet=%s"),
		Level, Planet->Terrain->IsFixedLOD() ? 1 : 0,
		*Planet->GetPlanetDefinition()->DisplayName.ToString());
}

void ACosmPlayerController::RunPlanetTourStep()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	struct FTourBody
	{
		const TCHAR* Name;
		float OrbitKm;
		float DropKm;
		float DropDwellSec;
	};
	static const FTourBody Tour[] =
	{
		{ TEXT("Foundry-1"), 120.0f, 20.0f, 70.0f },
		{ TEXT("Dustmoon"),  90.0f,  1.0f, 40.0f },
		{ TEXT("Ceria"),     80.0f, 20.0f, 90.0f },
		{ TEXT("Vesper"),    80.0f,  1.0f, 45.0f },
		{ TEXT("Ember"),    100.0f,  1.0f, 40.0f },
	};
	constexpr int32 BodyCount = UE_ARRAY_COUNT(Tour);

	float DelaySec = 8.0f;
	if (PlanetTourStage == 0)
	{
		CosmPossessVessel();
		UE_LOG(LogTemp, Warning, TEXT("CosmTour: possess vessel"));
	}
	else
	{
		const int32 Action = PlanetTourStage - 1;
		const int32 BodyIndex = Action / 2;
		const bool bDrop = (Action & 1) != 0;
		if (BodyIndex >= BodyCount)
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmTour: complete"));
			return;
		}

		const FTourBody& Body = Tour[BodyIndex];
		if (bDrop)
		{
			CosmDrop(Body.DropKm);
			DelaySec = Body.DropDwellSec;
			UE_LOG(LogTemp, Warning,
				TEXT("CosmTour: stage=%d body=%s drop=%.0f km dwell=%.0f s"),
				PlanetTourStage, Body.Name, Body.DropKm, Body.DropDwellSec);
		}
		else
		{
			CosmOrbitBody(Body.Name, Body.OrbitKm);
			DelaySec = 10.0f;
			UE_LOG(LogTemp, Warning,
				TEXT("CosmTour: stage=%d body=%s orbit=%.0f km"),
				PlanetTourStage, Body.Name, Body.OrbitKm);
		}
	}

	++PlanetTourStage;
	World->GetTimerManager().SetTimer(
		PlanetTourTimer,
		FTimerDelegate::CreateWeakLambda(this, [this]()
		{
			RunPlanetTourStep();
		}),
		DelaySec, false);
}

void ACosmPlayerController::CosmStage()
{
	if (!CanIssueFlightCommand()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("CosmStage"), TEXT("Debug"));
	if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
	{
		Vessel->StageVessel();
	}
}

void ACosmPlayerController::CosmDrop(float AltitudeKm)
{
	if (!AllowSandboxTools()) { return; }
	COSM_ARCH_SCOPE_CAT(TEXT("CosmDrop"), TEXT("Debug"));
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		CosmShowMessage(TEXT("Possess a vessel first (V)"), FColor::Orange);
		return;
	}
	FString Message;
	if (Vessel->DropAtAltitude(
		FMath::Max(static_cast<double>(AltitudeKm), 0.5) * 1000.0, Message))
	{
		CosmShowMessage(Message, FColor::Green);
	}
	else
	{
		CosmShowMessage(Message, FColor::Orange);
	}
}

bool ACosmPlayerController::IsSurveying() const
{
	return Cast<ACosmSurfaceFlyer>(GetPawn()) != nullptr;
}

void ACosmPlayerController::CosmFlyer()
{
	if (IsSurveying() || bMapMode || bEvaMode || bVabMode || bColonyScreenOpen || !AllowSandboxTools()) { return; }
	AVessel* Ship = Cast<AVessel>(GetPawn());
	if (!Ship) { return; }
	const FCosmBodyHandle Body = Ship->GetVelocityReferenceBody();
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Body);
	FVector P, V;
	FCosmLandingSite Site;
	if (Planet && Ship->GetBodyRelativeState(Body, P, V)
		&& MakeLandingSiteForDirection(Planet, P.GetSafeNormal(), Site))
	{
		if (BeginSurvey(*Ship, Site, nullptr)) { return; }
	}
	CosmShowMessage(TEXT("No surveyable PQS surface on this body"), FColor::Orange);
}

bool ACosmPlayerController::BeginSurvey(AVessel& Ship, const FCosmLandingSite& Site, const FCosmSurveyFlight* Saved)
{
	UWorld* World = GetWorld();
	ACosmLocalMapActor* Frame = nullptr;
	for (TActorIterator<ACosmLocalMapActor> It(World); It; ++It) { Frame = *It; break; }
	if (!Frame) { Frame = World->SpawnActor<ACosmLocalMapActor>(); }
	if (!Frame) { return false; }
	if (!Frame->BindSite(Site)) { Frame->Destroy(); return false; }
	ACosmSurfaceFlyer* Aircraft = Cast<ACosmSurfaceFlyer>(GetPawn());
	if (!Aircraft) { Aircraft = World->SpawnActor<ACosmSurfaceFlyer>(); }
	if (!Aircraft) { Frame->Destroy(); return false; }
	SurveyShip = &Ship;
	GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>()->Landing = Site;
	ReleaseFlightWarpForSwitch();
	Possess(Aircraft);
	FCosmSurveyFlight Initial;
	Initial.TilePositionM = FVector(0, 0, Frame->GetGroundZLocal(0, 0) + 100.0);
	Aircraft->RestoreFlight(Saved ? *Saved : Initial, *Frame);
	World->GetSubsystem<UCosmOriginSubsystem>()->SetFocusActor(Aircraft);
	return true;
}

void ACosmPlayerController::CosmTravel1km()
{
	DevCommands->CosmTravel1km();
}

void ACosmPlayerController::CosmTravel10km()
{
	DevCommands->CosmTravel10km();
}

void ACosmPlayerController::CosmFlyerHigh()
{
	DevCommands->CosmFlyerHigh();
}

void ACosmPlayerController::CosmFlyerAlt(float AltitudeKm)
{
	ACosmSurfaceFlyer* Flyer = Cast<ACosmSurfaceFlyer>(GetPawn());
	if (!Flyer)
	{
		CosmShowMessage(TEXT("Switch to the aircraft first (CosmFlyer)"), FColor::Orange);
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	ACosmLocalMapActor* Map = nullptr;
	for (TActorIterator<ACosmLocalMapActor> It(World); It; ++It)
	{
		Map = *It;
		break;
	}
	if (!Map)
	{
		CosmShowMessage(TEXT("No surface map"), FColor::Orange);
		return;
	}

	const FVector Local = Map->WorldCmToLocal(Flyer->GetActorLocation());
	const double GroundM = Map->GetGroundZLocal(Local.X, Local.Y);
	const double AltitudeM = FMath::Clamp(
		static_cast<double>(AltitudeKm), 0.0, 99.5) * 1000.0;
	Flyer->SetActorLocation(Map->LocalToWorldCm(
		Local.X, Local.Y, GroundM + AltitudeM));

	CosmShowMessage(
		FString::Printf(TEXT("Aircraft set to %.1f km AGL"), AltitudeM / 1000.0),
		FColor::Green);
}

void ACosmPlayerController::ReturnToSpace()
{
	OnBoardRocket();
}

void ACosmPlayerController::OnToggleOrbitMap()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnToggleOrbitMap"), TEXT("Map"));
	if (IsSurveying())
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange,
				TEXT("The 3D system map is only available in the space world"));
		}
		return;
	}
	if (bEvaMode)
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange,
				TEXT("Board the vessel [F] before opening the system map"));
		}
		return;
	}

	if (bMapMode)
	{
		CloseMapMode();
	}
	else
	{
		// Map is the lowest-priority modal view: opening it cleanly exits the
		// hangar or colony view first instead of silently ignoring M.
		OpenMapMode();
	}
}

void ACosmPlayerController::OpenMapMode()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OpenMapMode"), TEXT("Map"));
	UWorld* World = GetWorld();
	if (!World || bMapMode || IsSurveying() || bEvaMode)
	{
		return;
	}
	if (IsTransferPlannerOpen())
	{
		CloseTransferPlanner();
	}
	if (bVabMode)
	{
		ExitVab(false);
	}
	if (bColonyScreenOpen)
	{
		CloseColonyScreen();
	}
	CloseMapBodyMenu();

	if (!MapPawn)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		MapPawn = World->SpawnActor<ACosm3DMapPawn>(
			ACosm3DMapPawn::StaticClass(), FTransform::Identity, SpawnParams);
	}
	if (!MapPawn)
	{
		return;
	}

	PreMapPawn = GetPawn();
	PreMapControlRotation = GetControlRotation();

	FVector AnchorWorldCm = FVector(0.0, 0.0, 5000000.0);
	if (APawn* ReturnPawn = PreMapPawn.Get())
	{
		AnchorWorldCm = ReturnPawn->GetActorLocation() + FVector(0.0, 0.0, 5000000.0);
	}

	if (AVessel* MapVessel = Cast<AVessel>(PreMapPawn.Get()))
	{
		// Keep the engine/integrator running while the map camera is active.
		MapVessel->SetRemoteControlActive(true);
	}
	MapVesselThrottleAxis = 0.0f;
	MapVesselPitchAxis = 0.0f;
	MapVesselYawAxis = 0.0f;
	MapVesselRollAxis = 0.0f;

	MapPawn->OpenMap(PreMapPawn.Get(), AnchorWorldCm);
	if (auto* Swarm = World->GetSubsystem<UCosmVesselSimulationSubsystem>())
	{
		Swarm->SetMapViewer(MapPawn.Get());
	}
	Possess(MapPawn.Get());

	// Keep terrain streaming anchored to the real pawn while the map is open.
	// Rebase is paused: the map draws its scaled content every frame, and a
	// world-origin shift between draw and render leaves ghost copies of every
	// orbit line, label and body marker at the old coordinates.
	if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
	{
		if (APawn* ReturnPawn = PreMapPawn.Get())
		{
			Origin->SetFocusActor(ReturnPawn);
		}
		Origin->SetRebaseEnabled(false);
	}
	if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
	{
		MapWarpIndexBeforeOpen = Time->GetWarpRateIndex();
		Time->SetWarpIndex(0);
		Time->SetWarpLocked(false);
	}

	bShowMouseCursor = true;
	bMapMode = true;
	bMapMouseDragging = false;
	bMapClickPending = false;
	bMapClickMoved = false;
	// Free/orbital camera modes leave the controller in GameOnly (cursor
	// captured). Without switching to GameAndUI here, GetMousePosition stops
	// updating after the first drag and the map appears frozen.
	{
		FInputModeGameAndUI InputMode;
		InputMode.SetHideCursorDuringCapture(false);
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		if (GEngine && GEngine->GameViewport)
		{
			InputMode.SetWidgetToFocus(GEngine->GameViewport->GetGameViewportWidget());
		}
		SetInputMode(InputMode);
	}

	if (ACosmSystemMapHUD* MapHUD = Cast<ACosmSystemMapHUD>(GetHUD()))
	{
		MapHUD->SetMapVisible(true);
	}
}

void ACosmPlayerController::CloseMapMode()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CloseMapMode"), TEXT("Map"));
	if (!bMapMode)
	{
		return;
	}
	CloseMapBodyMenu();
	if (bManeuverHandleDragging)
	{
		EndManeuverHandleDrag(true);
	}
	if (bManeuverTimeDragging)
	{
		EndManeuverTimeDrag(true);
	}

	MapUndo.Reset();
	MapPicks.Reset();
	MapLastEdit = MapDragBefore = FMapPlan();
	MapLastHandle = INDEX_NONE;
	MapLastClickSec = -1;
	bMapPan = bMapBlockLook = bMapNodeMenuPending = false;
	if (GetFlightState().bWarpToMapEvent) { CancelTargetWarp(false); }
	bMapMode = false;
	bMapMouseDragging = false;
	bMapClickPending = false;
	bMapClickMoved = false;
	bShowMouseCursor = true;
	if (AVessel* MapVessel = Cast<AVessel>(PreMapPawn.Get()))
	{
		MapVessel->SetVirtualThrottleAxis(0.0f);
		MapVessel->SetVirtualAttitude(0.0f, 0.0f, 0.0f);
		MapVessel->SetRemoteControlActive(false);
	}
	MapVesselThrottleAxis = 0.0f;
	MapVesselPitchAxis = 0.0f;
	MapVesselYawAxis = 0.0f;
	MapVesselRollAxis = 0.0f;
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	SetInputMode(InputMode);

	if (MapPawn)
	{
		MapPawn->CloseMap();
	}

	APawn* ReturnPawn = PreMapPawn.Get();
	if (!ReturnPawn)
	{
		ReturnPawn = SurveyPawnRef.Get();
	}

	ReturnPawn = ResolveVesselControlPawn(ReturnPawn);
	if (ReturnPawn)
	{
		Possess(ReturnPawn);
		SetControlRotation(PreMapControlRotation);

		if (UWorld* World = GetWorld())
		{
			if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
			{
				Origin->SetFocusActor(ReturnPawn);
				// Automatic rebasing resumes; the next origin tick snaps the
				// real world back within the float-precision box.
				Origin->SetRebaseEnabled(true);
			}
		}
	}

	if (ACosmSystemMapHUD* MapHUD = Cast<ACosmSystemMapHUD>(GetHUD()))
	{
		MapHUD->SetMapVisible(false);
	}

	if (UWorld* World = GetWorld())
	{
		if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
		{
			Time->SetWarpIndex(MapWarpIndexBeforeOpen);
		}
	}

	ApplyCameraInputMode();
}

void ACosmPlayerController::OnMapCycleFocus()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnMapCycleFocus"), TEXT("Map"));
	if (bMapMode && MapPawn)
	{
		MapPawn->SmoothFocus([&] { MapPawn->CycleFocus(1); });
	}
}

void ACosmPlayerController::OnMapRefit()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnMapRefit"), TEXT("Map"));
	if (bMapMode && MapPawn)
	{
		MapPawn->RefitView();
	}
}

void ACosmPlayerController::OnMapZoom(float Value)
{
	if (FMath::IsNearlyZero(Value))
	{
		return;
	}
	if (bColonyScreenOpen && ColonyViewPawn)
	{
		ColonyViewPawn->ZoomBy(Value);
		return;
	}
	if (IsArchWindowPointerOver() || IsTransferPlannerPointerOver() || IsVisualizationPointerOver()
		|| IsMonitorPointerOver())
	{
		return;
	}
	COSM_ARCH_EVENT(TEXT("MapZoom"), TEXT("Map"));
	if (bVabMode)
	{
		if (UCosmVabSubsystem* Vab = GetWorld()
			? GetWorld()->GetSubsystem<UCosmVabSubsystem>() : nullptr)
		{
			Vab->Zoom(Value);
		}
		return;
	}
	if (bMapMode)
	{
		if (MapPawn)
		{
			if (MapPointerBlocked() || bMapPan || bManeuverTimeDragging || bManeuverHandleDragging) { return; }
			UpdateManeuverHandleHover();
			const int32 Handle = MapPawn->GetHoveredManeuverHandle();
			if (Handle >= 0)
			{
				if (CanEditMapPlan())
				{
					const FMapPlan Before = CaptureMapPlan();
					AdjustManeuverNodeByStep(Handle / 2, Handle % 2 ? -Value : Value);
					if (Before.Nodes.Num() != GetManeuverStageCount()) { RestoreMapPlan(Before); }
					else { RecordMapEdit(Before); }
				}
				return;
			}
			if (MapPicks.Num() > 1 && (IsInputKeyDown(EKeys::LeftAlt) || IsInputKeyDown(EKeys::RightAlt)))
			{
				MapPickIndex = (MapPickIndex + (Value > 0 ? 1 : -1) + MapPicks.Num()) % MapPicks.Num();
				return;
			}
			MapPawn->ZoomBy(Value * (IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift) ? 0.2f : 1.0f));
		}
		return;
	}

	// Camera zoom is handled here as well as on the pawn: the wheel axis is
	// registered on the controller, and some UI/cursor states do not deliver
	// it to the pawn's input component.
	if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
	{
		Vessel->AddCameraZoom(Value);
	}
}

void ACosmPlayerController::ChooseMapVesselMarker(
	const FCosmMapVesselMarker& Marker, const FVector2D& ScreenPos)
{
	if (!bMapMode || !MapPawn)
	{
		return;
	}
	if (AVessel* Vessel = Marker.Vessel.Get())
	{
		MapPawn->SelectVessel(Vessel);
		OpenMapVesselMenu(Vessel, ScreenPos);
		return;
	}
	if (Marker.RecordId.IsNone())
	{
		return;
	}
	if (MapPawn->GetSelectedSwarmId() == Marker.RecordId)
	{
		auto* Swarm = GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>();
		const FCosmVesselRecord* Record = Swarm ? Swarm->FindRecord(Marker.RecordId) : nullptr;
		const bool bNewActor = Record && !Record->IsActive();
		if (AVessel* Vessel = Record ? Swarm->PromoteRecord(Marker.RecordId) : nullptr)
		{
			OpenMapVesselMenu(Vessel, ScreenPos, bNewActor ? Marker.RecordId : NAME_None);
			return;
		}
	}
	MapPawn->FocusSwarmRecord(Marker.RecordId);
	CosmShowMessage(FString::Printf(TEXT("Tracking %s - click again to view vessel"),
		*Marker.RecordId.ToString()), FColor::Cyan);
}

void ACosmPlayerController::OpenMapVesselPicker(
	TConstArrayView<FCosmMapVesselMarker> Candidates, const FVector2D& ScreenPos)
{
	if (!GEngine || !GEngine->GameViewport)
	{
		return;
	}
	CloseMapVesselMenu();
	CloseMapBodyMenu();
	for (const FCosmMapVesselMarker& Marker : Candidates)
	{
		MapVesselCandidates.Add(MakeShared<FCosmMapVesselMarker>(Marker));
	}

	FVector2D ViewportSize;
	GEngine->GameViewport->GetViewportSize(ViewportSize);
	const double Width = 224.0;
	const double ListHeight = FMath::Min(192.0, 31.0 * Candidates.Num());
	const double MenuX = FMath::Clamp(ScreenPos.X + 16.0, 8.0, FMath::Max(8.0, ViewportSize.X - Width - 24.0));
	const double MenuY = FMath::Clamp(ScreenPos.Y + 16.0, 8.0, FMath::Max(8.0, ViewportSize.Y - ListHeight - 90.0));
	TSharedRef<SConstraintCanvas> Canvas = SNew(SConstraintCanvas);
	Canvas->SetVisibility(EVisibility::SelfHitTestInvisible);
	Canvas->AddSlot().Anchors(FAnchors(0.0f)).Offset(FMargin(MenuX, MenuY, 0, 0)).AutoSize(true)
	[
		SNew(SBorder).Padding(12.0f).BorderBackgroundColor(FLinearColor(0.025f, 0.045f, 0.08f, 0.96f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("SELECT VESSEL")))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).WidthOverride(Width).HeightOverride(ListHeight)
				[
					SNew(SListView<TSharedPtr<FCosmMapVesselMarker>>)
					.ListItemsSource(&MapVesselCandidates)
					.SelectionMode(ESelectionMode::None)
					.OnGenerateRow_Lambda([this, ScreenPos](TSharedPtr<FCosmMapVesselMarker> Item,
						const TSharedRef<STableViewBase>& Table) -> TSharedRef<ITableRow>
					{
						const AVessel* Ship = Item->Vessel.Get();
						const FString Label = Ship ? Ship->GetName() : Item->RecordId.ToString();
						return SNew(STableRow<TSharedPtr<FCosmMapVesselMarker>>, Table)
						[
							SNew(SButton).Text(FText::FromString(Label))
							.OnClicked_Lambda([this, Item, ScreenPos]()
							{
								const FCosmMapVesselMarker Chosen = *Item;
								const FVector2D Pointer = ScreenPos;
								CloseMapVesselMenu();
								ChooseMapVesselMarker(Chosen, Pointer);
								return FReply::Handled();
							})
						];
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
			[
				SNew(SButton).Text(FText::FromString(TEXT("CANCEL")))
				.OnClicked_Lambda([this]() { CloseMapVesselMenu(); return FReply::Handled(); })
			]
		]
	];
	GEngine->GameViewport->AddViewportWidgetContent(Canvas, 300);
	MapVesselMenu = Canvas;
}

void ACosmPlayerController::OpenMapVesselMenu(
	AVessel* Vessel, const FVector2D& ScreenPos, FName TemporaryRecord)
{
	if (!bMapMode || !MapPawn || !Vessel
		|| !GEngine || !GEngine->GameViewport)
	{
		return;
	}

	CloseMapVesselMenu();
	CloseMapBodyMenu();
	MapVesselMenuSelection = Vessel;
	MapMenuTemporaryRecord = TemporaryRecord;

	const FString VesselName = Vessel->GetName();
	const bool bControlled = Vessel == PreMapPawn.Get();
	const bool bIsTarget = GetNavigationVesselTarget() == Vessel;

	FVector2D ViewportSize(1600.0, 900.0);
	GEngine->GameViewport->GetViewportSize(ViewportSize);
	const double MenuX = FMath::Clamp(
		ScreenPos.X + 16.0, 8.0, ViewportSize.X - 280.0);
	const double MenuY = FMath::Clamp(
		ScreenPos.Y + 16.0, 8.0, ViewportSize.Y - 190.0);

	TSharedRef<SConstraintCanvas> Canvas = SNew(SConstraintCanvas);
	Canvas->SetVisibility(EVisibility::SelfHitTestInvisible);
	Canvas->AddSlot()
		.Anchors(FAnchors(0.0f, 0.0f, 0.0f, 0.0f))
		.Offset(FMargin(MenuX, MenuY, 0.0f, 0.0f))
		.AutoSize(true)
		[
			SNew(SBorder)
			.BorderBackgroundColor(FLinearColor(0.025f, 0.045f, 0.08f, 0.96f))
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("Border")))
			.Padding(FMargin(12.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 0.0f, 0.0f, 2.0f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(VesselName))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 13))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.85f, 0.92f, 1.0f, 1.0f)))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(
						bControlled ? TEXT("CONTROLLED VESSEL")
							: (bIsTarget ? TEXT("NAVIGATION TARGET") : TEXT("VESSEL"))))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.55f, 0.67f, 0.80f, 1.0f)))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SButton)
					.OnClicked_Lambda([this]()
					{
						if (AVessel* Selected = MapVesselMenuSelection.Get())
						{
							SwitchToVesselFromMap(Selected);
						}
						else
						{
							CloseMapVesselMenu();
						}
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(
							bControlled ? TEXT("RETURN TO THIS VESSEL")
								: TEXT("SWITCH TO VESSEL")))
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SButton)
					.OnClicked_Lambda([this]()
					{
						if (MapPawn)
						{
							if (AVessel* Selected = MapVesselMenuSelection.Get())
							{
								MapPawn->SmoothFocus([&] { MapPawn->SetFocusVessel(Selected); });
							}
							else if (AVessel* Controlled = Cast<AVessel>(PreMapPawn.Get()))
							{
								MapPawn->SmoothFocus([&] { MapPawn->SetFocusVessel(Controlled); });
							}
						}
						CloseMapVesselMenu();
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("FOCUS VESSEL")))
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SButton)
					.IsEnabled(!bControlled)
					.OnClicked_Lambda([this, VesselName, bIsTarget]()
					{
						if (bIsTarget)
						{
							ClearNavigationTarget();
							CosmShowMessage(
								TEXT("Navigation target cleared"),
								FColor(200, 200, 200));
						}
						else if (AVessel* Selected = MapVesselMenuSelection.Get())
						{
							SetNavigationVesselTarget(Selected);
							CosmShowMessage(
								FString::Printf(
									TEXT("Target set: %s"), *VesselName),
								FColor(130, 245, 170));
						}
						CloseMapVesselMenu();
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(
							bControlled ? TEXT("CURRENT VESSEL")
								: (bIsTarget ? TEXT("CLEAR TARGET")
									: TEXT("SET AS TARGET"))))
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SButton)
					.OnClicked_Lambda([this]()
					{
						CloseMapVesselMenu();
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("CANCEL")))
					]
				]
			]
		];

	GEngine->GameViewport->AddViewportWidgetContent(Canvas, 300);
	MapVesselMenu = Canvas;
}

void ACosmPlayerController::CloseMapVesselMenu()
{
	if (MapVesselMenu.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(
			MapVesselMenu.ToSharedRef());
	}
	MapVesselMenu.Reset();
	MapVesselCandidates.Reset();
	if (!MapMenuTemporaryRecord.IsNone() && MapVesselMenuSelection.IsValid()
		&& MapVesselMenuSelection.Get() != PreMapPawn.Get()
		&& MapVesselMenuSelection.Get() != GetNavigationVesselTarget())
	{
		if (auto* Swarm = GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>())
		{
			Swarm->DemoteRecord(MapMenuTemporaryRecord);
		}
	}
	MapMenuTemporaryRecord = NAME_None;
	MapVesselMenuSelection.Reset();
}

void ACosmPlayerController::SwitchToVesselFromMap(AVessel* Vessel)
{
	if (!bMapMode || !Vessel)
	{
		return;
	}
	Vessel = Vessel->GetDockControlVessel();
	if (GetNavigationVesselTarget() == Vessel)
	{
		// Targeting the ship you now control is meaningless; drop the marker
		// instead of leaving a self-target that SAS cannot resolve.
		ClearNavigationTarget();
	}
	AVessel* OldVesselToDemote = Cast<AVessel>(PreMapPawn.Get());
	if (AVessel* OldVessel = Cast<AVessel>(PreMapPawn.Get()))
	{
		if (OldVessel != Vessel)
		{
			ReleaseFlightWarpForSwitch();
		}
		OldVessel->SetRemoteControlActive(false);
	}
	PreMapPawn = Vessel;
	// The pre-map rotation belonged to the old ship; use a normal trail
	// pitch for the new one.
	PreMapControlRotation = FRotator(
		-15.0, PreMapControlRotation.Yaw, 0.0);
	CloseMapVesselMenu();
	CloseMapMode();
	Vessel->SetActorHiddenInGame(false);
	SetViewTarget(Vessel);
	if (PlayerCameraManager)
	{
		// Force the camera manager to the promoted satellite immediately;
		// the map camera may otherwise keep the old view target for a frame.
		PlayerCameraManager->SetViewTarget(Vessel);
		PlayerCameraManager->UpdateCamera(0.0f);
	}
	if (UWorld* World = GetWorld())
	{
		if (UCosmOriginSubsystem* Origin =
			World->GetSubsystem<UCosmOriginSubsystem>())
		{
			// The promoted satellite may be billions of cm from the old
			// surface origin. Center the new floating origin on it before the
			// first camera frame, otherwise the cockpit view sees empty space.
			Origin->InitializeOriginAt(Vessel->GetUniversePosMeters());
			Origin->SetFocusActor(Vessel);
			Origin->SetRebaseEnabled(true);
			Vessel->SetActorLocation(
				Origin->ToWorldCm(Vessel->GetUniversePosMeters()));
			if (USceneComponent* Root = Vessel->GetRootComponent())
			{
				Root->UpdateComponentToWorld();
				Root->MarkRenderTransformDirty();
			}
		}
	}
	if (PlayerCameraManager)
	{
		// Re-target after the origin rebase; updating before InitializeOriginAt
		// left the camera cache in the old world frame.
		PlayerCameraManager->SetViewTarget(Vessel);
		PlayerCameraManager->UpdateCamera(0.0f);
	}
	if (OldVesselToDemote && OldVesselToDemote != Vessel)
	{
		if (UWorld* World = GetWorld())
		{
			if (UCosmVesselSimulationSubsystem* Swarm =
				World->GetSubsystem<UCosmVesselSimulationSubsystem>())
			{
				Swarm->DemoteVessel(OldVesselToDemote);
			}
		}
	}
	CosmShowMessage(
		FString::Printf(TEXT("Switched to %s"), *Vessel->GetName()),
		FColor::Cyan);
	UE_LOG(LogTemp, Display,
		TEXT("CosmMap: switched to vessel '%s' via menu pos=%s hidden=%d"),
		*Vessel->GetName(), *Vessel->GetActorLocation().ToCompactString(),
		Vessel->IsHidden() ? 1 : 0);
}

void ACosmPlayerController::OpenMapBodyMenu(
	const FCosmBodyHandle& Body, const FVector2D& ScreenPos)
{
	if (!bMapMode || !MapPawn || !Body.IsValid()
		|| !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	FCosmBodyInfo Info;
	if (!Orbit || !Orbit->GetBodyInfo(Body, Info))
	{
		return;
	}

	CloseMapVesselMenu();
	CloseMapBodyMenu();
	MapBodyMenuSelection = Body;
	const FString BodyName = Info.Name.ToString();
	UCosmColonySubsystem* ColonySubsystem = World
		? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	const FCosmColonySummary ColonySummary = ColonySubsystem
		? ColonySubsystem->GetBodySummary(FName(*BodyName))
		: FCosmColonySummary();
	const FString ColonySummaryText = ColonySummary.HasColony()
		? FString::Printf(TEXT("%d colonies  |  %d districts  |  %d surveyed"),
			ColonySummary.ColonyCount, ColonySummary.DistrictCount,
			ColonySummary.SurveyedCount)
		: FString(TEXT("NO COLONY ON THIS BODY"));

	FVector2D ViewportSize(1600.0, 900.0);
	GEngine->GameViewport->GetViewportSize(ViewportSize);
	const double MenuX = FMath::Clamp(ScreenPos.X + 16.0, 8.0, ViewportSize.X - 280.0);
	const double MenuY = FMath::Clamp(ScreenPos.Y + 16.0, 8.0, ViewportSize.Y - 230.0);

	TSharedRef<SConstraintCanvas> Canvas = SNew(SConstraintCanvas);
	Canvas->SetVisibility(EVisibility::SelfHitTestInvisible);
	Canvas->AddSlot()
		.Anchors(FAnchors(0.0f, 0.0f, 0.0f, 0.0f))
		.Offset(FMargin(MenuX, MenuY, 0.0f, 0.0f))
		.AutoSize(true)
		[
			SNew(SBorder)
			.BorderBackgroundColor(FLinearColor(0.025f, 0.045f, 0.08f, 0.96f))
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("Border")))
			.Padding(FMargin(12.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(BodyName))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 13))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.85f, 0.92f, 1.0f, 1.0f)))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(ColonySummaryText))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
					.ColorAndOpacity(FSlateColor(ColonySummary.HasColony()
						? FLinearColor(0.55f, 1.0f, 0.70f, 1.0f)
						: FLinearColor(0.45f, 0.58f, 0.72f, 1.0f)))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SButton)
					.OnClicked_Lambda([this, Body]()
					{
						if (MapPawn)
						{
							MapPawn->SmoothFocus([&] { MapPawn->SetFocusBody(Body); });
							MapPawn->RefitView();
						}
						CloseMapBodyMenu();
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("FOCUS THIS BODY")))
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SButton)
					.OnClicked_Lambda([this, Body, BodyName]()
					{
						SetNavigationTarget(Body);
						CosmShowMessage(
							FString::Printf(TEXT("Target set: %s"), *BodyName),
							FColor(130, 245, 170));
						CloseMapBodyMenu();
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("SET AS TARGET")))
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SButton)
					.OnClicked_Lambda([this, Body]()
					{
						if (GetFlightState().bAutoTransferActive && GetFlightState().AutoTransferTarget == Body)
						{
							DisableAutoTransfer();
						}
						else
						{
							StartAutoTransferTo(Body);
						}
						CloseMapBodyMenu();
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(
							(GetFlightState().bAutoTransferActive && GetFlightState().AutoTransferTarget == Body)
								? TEXT("AUTO TRANSFER: ON  (CLICK TO STOP)")
								: TEXT("ENABLE AUTO TRANSFER")))
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SButton)
					.OnClicked_Lambda([this, Body]()
					{
						SetNavigationTarget(Body);
						OpenTransferPlanner(Body);
						CloseMapBodyMenu();
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("PLAN TRANSFER")))
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SButton)
					.OnClicked_Lambda([this, Body, BodyName]()
					{
						UCosmColonySubsystem* Colony = GetColonySubsystem();
						ACosmPlanetActor* ColonyPlanet = Colony ? Colony->FindPlanet(Body) : nullptr;
						if (!Colony || !ColonyPlanet)
						{
							CosmShowMessage(
								FString::Printf(
									TEXT("Colony view unavailable for %s (planet scene not loaded)"),
									*BodyName),
								FColor::Orange);
							CloseMapBodyMenu();
							return FReply::Handled();
						}

						FVector FocusDir(0.0, 0.0, 1.0);
						CloseMapBodyMenu();
						CloseMapMode();
						OpenColonyScreenForPlanet(ColonyPlanet, Body, FocusDir);
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("OPEN COLONY VIEW")))
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SButton)
					.OnClicked_Lambda([this]()
					{
						CloseMapBodyMenu();
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("CANCEL")))
					]
				]
			]
		];

	GEngine->GameViewport->AddViewportWidgetContent(Canvas, 300);
	MapBodyMenu = Canvas;
}

void ACosmPlayerController::CloseMapBodyMenu()
{
	if (MapBodyMenu.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(
			MapBodyMenu.ToSharedRef());
	}
	MapBodyMenu.Reset();
	MapBodyMenuSelection = FCosmBodyHandle();
	CloseMapVesselMenu();
}

void ACosmPlayerController::RotateMap(float YawDeltaDeg, float PitchDeltaDeg)
{
	if (!bMapMode || !MapPawn)
	{
		return;
	}

	MapPawn->RotateBy(YawDeltaDeg, PitchDeltaDeg);
}


void ACosmPlayerController::SetNavigationVesselTarget(AVessel* Vessel)
{
	NavigationTarget = FCosmBodyHandle();
	NavigationVesselTarget = Vessel;
}

AVessel* ACosmPlayerController::GetNavigationVesselTarget() const
{
	return NavigationVesselTarget.Get();
}

void ACosmPlayerController::SetNavigationTarget(const FCosmBodyHandle& Handle)
{
	if (GetFlightState().bAutoTransferActive && Handle != GetFlightState().AutoTransferTarget)
	{
		DisableAutoTransfer();
	}
	NavigationVesselTarget.Reset();
	NavigationTarget = Handle;
	if (IsTransferPlannerOpen() && Handle.IsValid() && Handle != TransferPlannerTarget)
	{
		SetTransferPlannerTarget(Handle);
	}
}

bool ACosmPlayerController::IsAutoTransferActive() const
{
	return GetFlightState().bAutoTransferActive;
}

void ACosmPlayerController::PrepareForWorldRestore()
{
	GetWorldTimerManager().ClearTimer(StartupOrbitTimer);
	GetWorldTimerManager().ClearTimer(StartupLoadTimer);
	GetWorldTimerManager().ClearTimer(DemoSetupTimer);
	bStartingCareer = false;
	if (bColonyScreenOpen)
	{
		CloseColonyScreen();
	}
	if (bMapMode)
	{
		CloseMapMode();
	}
	if (bVabMode)
	{
		ExitVab(false);
	}
	ReleaseFlightWarpForSwitch();
	if (bEvaMode && !CompleteEva(GetEvaVessel()))
	{
		CompleteEva(nullptr);
	}
	ClearNavigationTarget();
}

bool ACosmPlayerController::GetActiveTransferPlan(FCosmTransferPlan& OutPlan) const
{
	OutPlan = GetFlightState().ActiveTransferPlan;
	return GetFlightState().ActiveTransferPlan.bValid;
}

bool ACosmPlayerController::GetActiveManeuverNode(FCosmManeuverNode& OutNode) const
{
	OutNode = GetFlightState().ActiveManeuverNode;
	return GetFlightState().ActiveManeuverNode.bValid;
}

void ACosmPlayerController::GetManeuverNodeChain(TArray<FCosmManeuverNode>& OutNodes) const
{
	OutNodes = GetFlightState().ManeuverNodeChain;
	if (GetFlightState().ActiveManeuverNode.bValid)
	{
		OutNodes.Add(GetFlightState().ActiveManeuverNode);
	}
}

int32 ACosmPlayerController::GetManeuverStageCount() const
{
	return GetFlightState().ManeuverNodeChain.Num()
		+ (GetFlightState().ActiveManeuverNode.bValid ? 1 : 0);
}

int32 ACosmPlayerController::GetSelectedManeuverStage() const
{
	return GetFlightState().SelectedManeuverStage;
}

AVessel* ACosmPlayerController::GetFlightVessel() const
{
	if (bMapMode)
	{
		return GetMapVessel();
	}
	if (bEvaMode)
	{
		return EvaVessel.Get();
	}
	if (bVabMode)
	{
		const UCosmVabSubsystem* Vab = GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		return Vab ? Vab->GetEditingVessel() : nullptr;
	}
	return Cast<AVessel>(GetPawn());
}

APawn* ACosmPlayerController::ResolveVesselControlPawn(APawn* Pawn)
{
	AVessel* Vessel = Cast<AVessel>(Pawn);
	return Vessel ? Vessel->GetDockControlVessel() : Pawn;
}

void ACosmPlayerController::ReleaseFlightWarpForSwitch()
{
	GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->SetWarpVessel(nullptr);
	AVessel* Vessel = GetFlightVessel();
	if (!Vessel)
	{
		return;
	}
	FCosmVesselFlightState& Flight = GetFlightState();
	const bool bHadAutomaticWarp = Flight.bWarpToTargetActive || Flight.bAutoTransferActive
		|| Flight.MoonMissionPhase != 0 || Flight.bRouteLegEnroute || Flight.HasGuidanceTask() || Flight.bNodeBurnForceWarp;
	if (Flight.bWarpToTargetActive)
	{
		CancelTargetWarp(false);
	}
	if (Flight.bWarpPointMass)
	{
		Vessel->SetDeepSpacePointMass(false);
		Flight.bWarpPointMass = false;
	}
	if (bHadAutomaticWarp)
	{
		if (UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>())
		{
			Time->SetWarpIndex(0);
		}
	}
}

FCosmVesselFlightState& ACosmPlayerController::GetFlightState()
{
	return GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->EditState(GetFlightVessel());
}

const FCosmVesselFlightState& ACosmPlayerController::GetFlightState() const
{
	const UWorld* World = GetWorld();
	const UCosmFlightControlSubsystem* Flight = World ? World->GetSubsystem<UCosmFlightControlSubsystem>() : nullptr;
	return Flight ? Flight->ReadState(GetFlightVessel()) : UCosmFlightControlSubsystem::EmptyState();
}

// ===========================================================================
// Information visualization: six independent windows + F2 hub + node gizmo
// ===========================================================================

namespace
{
	const TCHAR* const VizSettingsSection = TEXT("CosmFoundry.Visualization");
	constexpr double VizManeuverSteps[] = { 50.0, 10.0, 5.0, 1.0, 0.1 };
}

void ACosmPlayerController::LoadVisualizationSettings()
{
	VizZOrder.Reset();
	for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
	{
		VizZOrder.Add(I);
		// Cascade default below the F2 hub strip (y=84..122) so the first window
		// does not cover the hub on 1280-wide viewports.
		VizPanelPositions[I] = FVector2D(24.0 + I * 34.0, 132.0 + I * 26.0);
		bVizPanelCollapsed[I] = false;
		GConfig->GetDouble(VizSettingsSection, *FString::Printf(TEXT("PanelX_%d"), I), VizPanelPositions[I].X, GGameUserSettingsIni);
		GConfig->GetDouble(VizSettingsSection, *FString::Printf(TEXT("PanelY_%d"), I), VizPanelPositions[I].Y, GGameUserSettingsIni);
		VizPanelPositions[I] = FVector2D(
			FMath::Clamp(VizPanelPositions[I].X, -200.0, 6000.0),
			FMath::Clamp(VizPanelPositions[I].Y, 0.0, 4000.0));
		GConfig->GetBool(VizSettingsSection, *FString::Printf(TEXT("Collapsed_%d"), I), bVizPanelCollapsed[I], GGameUserSettingsIni);
	}
	for (int32 I = 0; I < static_cast<int32>(ECosmMapOverlay::Count); ++I)
	{
		const ECosmMapOverlay Overlay = static_cast<ECosmMapOverlay>(I);
		bool bValue = CosmMapOverlayGet(MapOverlayFlags, Overlay);
		if (GConfig->GetBool(VizSettingsSection, *FString::Printf(TEXT("Overlay_%d"), I), bValue, GGameUserSettingsIni))
		{
			CosmMapOverlaySet(MapOverlayFlags, Overlay, bValue);
		}
	}
	GConfig->GetInt(VizSettingsSection, TEXT("ManeuverStep"), ManeuverStepIndex, GGameUserSettingsIni);
	ManeuverStepIndex = FMath::Clamp(ManeuverStepIndex, 0, static_cast<int32>(UE_ARRAY_COUNT(VizManeuverSteps)) - 1);
	int32 DisplayUnitsIndex = static_cast<int32>(DisplayUnitSystem);
	GConfig->GetInt(VizSettingsSection, TEXT("DisplayUnits"), DisplayUnitsIndex, GGameUserSettingsIni);
	DisplayUnitSystem = DisplayUnitsIndex == static_cast<int32>(ECosmDisplayUnitSystem::SiBase)
		? ECosmDisplayUnitSystem::SiBase : ECosmDisplayUnitSystem::MetricKm;
	VizCursorRelSec = 0.0;
}

void ACosmPlayerController::SaveVisualizationSettings() const
{
	for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
	{
		GConfig->SetDouble(VizSettingsSection, *FString::Printf(TEXT("PanelX_%d"), I), VizPanelPositions[I].X, GGameUserSettingsIni);
		GConfig->SetDouble(VizSettingsSection, *FString::Printf(TEXT("PanelY_%d"), I), VizPanelPositions[I].Y, GGameUserSettingsIni);
		GConfig->SetBool(VizSettingsSection, *FString::Printf(TEXT("Collapsed_%d"), I), bVizPanelCollapsed[I], GGameUserSettingsIni);
	}
	for (int32 I = 0; I < static_cast<int32>(ECosmMapOverlay::Count); ++I)
	{
		const ECosmMapOverlay Overlay = static_cast<ECosmMapOverlay>(I);
		GConfig->SetBool(VizSettingsSection, *FString::Printf(TEXT("Overlay_%d"), I), CosmMapOverlayGet(MapOverlayFlags, Overlay), GGameUserSettingsIni);
	}
	GConfig->SetInt(VizSettingsSection, TEXT("ManeuverStep"), ManeuverStepIndex, GGameUserSettingsIni);
	GConfig->SetInt(VizSettingsSection, TEXT("DisplayUnits"), static_cast<int32>(DisplayUnitSystem), GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
}

void ACosmPlayerController::CreateVisualizationHub()
{
	if (VizHub.IsValid() || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	SAssignNew(VizHubRoot, SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Top)
		.Padding(FMargin(0.0f, 84.0f, 0.0f, 0.0f))
		.Visibility(EVisibility::SelfHitTestInvisible)
		[
			SAssignNew(VizHub, SCosmVisualizationHub).Controller(this)
		];
	// The hub is the launcher for the six windows (Z 241..246), the planner (250)
	// and the F4 monitor (280): keep it above all of them (but below the dev
	// console 600 and the modal play menu 10000) so its buttons are always
	// clickable even when a window overlaps the hub strip.
	GEngine->GameViewport->AddViewportWidgetContent(VizHubRoot.ToSharedRef(), 290);
	VizHub->Hide();
}

void ACosmPlayerController::RemoveVisualizationHub()
{
	if (VizHubRoot.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(VizHubRoot.ToSharedRef());
	}
	VizHubRoot.Reset();
	VizHub.Reset();
}

void ACosmPlayerController::CreateVisualizationWindow(ECosmVizPanel Panel)
{
	const int32 Index = static_cast<int32>(Panel);
	if (Index < 0 || Index >= static_cast<int32>(ECosmVizPanel::Count) || VizWindows[Index].IsValid())
	{
		return;
	}
	if (!GEngine || !GEngine->GameViewport)
	{
		return;
	}
	if (!VizHost.IsValid())
	{
		SAssignNew(VizHost, SCosmVisualizationHost);
		GEngine->GameViewport->AddViewportWidgetContent(VizHost.ToSharedRef(), 241);
	}
	SAssignNew(VizWindows[Index], SCosmVizWindow).Controller(this).Panel(Panel);
	if (VizZOrder.Num() == 0)
	{
		for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I) { VizZOrder.Add(I); }
	}
	if (!VizZOrder.Contains(Index)) { VizZOrder.Add(Index); }
	const int32 Slot = FMath::Clamp(VizZOrder.IndexOfByKey(Index), 0, VizZOrder.Num() - 1);
	if (VizHost.IsValid())
	{
		VizHost->AddWindow(VizWindows[Index].ToSharedRef(), 241.0f + Slot);
	}
}

void ACosmPlayerController::RemoveVisualizationWindow(ECosmVizPanel Panel)
{
	const int32 Index = static_cast<int32>(Panel);
	if (Index < 0 || Index >= static_cast<int32>(ECosmVizPanel::Count))
	{
		return;
	}
	if (VizHost.IsValid() && VizWindows[Index].IsValid())
	{
		VizHost->RemoveWindow(VizWindows[Index].ToSharedRef());
	}
	VizWindows[Index].Reset();
}

void ACosmPlayerController::RemoveVisualizationWindows()
{
	for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
	{
		RemoveVisualizationWindow(static_cast<ECosmVizPanel>(I));
	}
	if (VizHost.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(VizHost.ToSharedRef());
	}
	VizHost.Reset();
	RemoveVisualizationHub();
}

void ACosmPlayerController::OpenVisualizationPanel(ECosmVizPanel Panel)
{
	CreateVisualizationWindow(Panel);
	const int32 Index = static_cast<int32>(Panel);
	if (Index >= 0 && Index < static_cast<int32>(ECosmVizPanel::Count) && VizWindows[Index].IsValid())
	{
		VizWindows[Index]->SetCollapsedWindow(bVizPanelCollapsed[Index]);
		VizWindows[Index]->Show();
	}
	if (UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(this))
	{
		Telemetry->InvalidateSnapshot();
	}
}

void ACosmPlayerController::CloseVisualizationPanel(ECosmVizPanel Panel)
{
	const int32 Index = static_cast<int32>(Panel);
	if (Index >= 0 && Index < static_cast<int32>(ECosmVizPanel::Count) && VizWindows[Index].IsValid())
	{
		VizWindows[Index]->Hide();
	}
	SaveVisualizationSettings();
}

void ACosmPlayerController::ToggleVisualizationPanel(ECosmVizPanel Panel)
{
	if (IsVisualizationPanelOpen(Panel))
	{
		CloseVisualizationPanel(Panel);
	}
	else
	{
		OpenVisualizationPanel(Panel);
	}
}

void ACosmPlayerController::CloseAllVisualizationPanels()
{
	for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
	{
		if (VizWindows[I].IsValid()) { VizWindows[I]->Hide(); }
	}
	SaveVisualizationSettings();
}

bool ACosmPlayerController::IsVisualizationPanelOpen(ECosmVizPanel Panel) const
{
	const int32 Index = static_cast<int32>(Panel);
	return Index >= 0 && Index < static_cast<int32>(ECosmVizPanel::Count)
		&& VizWindows[Index].IsValid() && VizWindows[Index]->IsShown();
}

int32 ACosmPlayerController::GetOpenVisualizationPanelCount() const
{
	int32 Count = 0;
	for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
	{
		if (VizWindows[I].IsValid() && VizWindows[I]->IsShown()) { ++Count; }
	}
	return Count;
}

bool ACosmPlayerController::IsVisualizationPointerOver() const
{
	if (VizHub.IsValid() && VizHub->IsShown() && VizHub->IsCursorOverPanel())
	{
		return true;
	}
	for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
	{
		if (VizWindows[I].IsValid() && VizWindows[I]->IsShown() && VizWindows[I]->IsCursorOverPanel())
		{
			return true;
		}
	}
	return false;
}

void ACosmPlayerController::ApplyVisualizationWindowZOrders()
{
	if (!VizHost.IsValid())
	{
		return;
	}
	for (int32 Slot = 0; Slot < VizZOrder.Num(); ++Slot)
	{
		const int32 Index = VizZOrder[Slot];
		if (Index < 0 || Index >= static_cast<int32>(ECosmVizPanel::Count) || !VizWindows[Index].IsValid())
		{
			continue;
		}
		// Update the existing canvas slot ZOrder in place. Removing/re-adding
		// viewport widgets here used to drop mouse capture mid-drag, which made
		// the grabbed window snap toward the centre before following the cursor.
		VizHost->SetWindowZOrder(VizWindows[Index].ToSharedRef(), 241.0f + Slot);
	}
}

void ACosmPlayerController::RaiseVisualizationPanel(ECosmVizPanel Panel)
{
	const int32 Index = static_cast<int32>(Panel);
	if (Index < 0 || Index >= static_cast<int32>(ECosmVizPanel::Count) || !IsVisualizationPanelOpen(Panel))
	{
		return;
	}
	if (VizZOrder.Num() == 0)
	{
		for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I) { VizZOrder.Add(I); }
	}
	if (VizZOrder.Last() == Index)
	{
		return;
	}
	VizZOrder.Remove(Index);
	VizZOrder.Add(Index);
	ApplyVisualizationWindowZOrders();
}

TSharedPtr<SWidget> ACosmPlayerController::GetVisualizationHubWidget() const
{
	return VizHub;
}

TSharedPtr<SWidget> ACosmPlayerController::GetVisualizationPanelContentWidget(ECosmVizPanel Panel) const
{
	const int32 Index = static_cast<int32>(Panel);
	if (Index < 0 || Index >= static_cast<int32>(ECosmVizPanel::Count) || !VizWindows[Index].IsValid())
	{
		return nullptr;
	}
	return VizWindows[Index]->GetPanelWidget();
}

bool ACosmPlayerController::IsMonitorPointerOver() const
{
	const UWorld* World = GetWorld();
	const UCosmMonitorSubsystem* Monitor = World ? World->GetSubsystem<UCosmMonitorSubsystem>() : nullptr;
	return Monitor && Monitor->IsCursorOverPanel();
}

void ACosmPlayerController::ToggleVisualizationHub()
{
	CreateVisualizationHub();
	if (!VizHub.IsValid())
	{
		return;
	}
	if (VizHub->IsShown()) { VizHub->Hide(); }
	else { VizHub->Show(); }
}

void ACosmPlayerController::OnToggleVisualizationHub()
{
	ToggleVisualizationHub();
}

bool ACosmPlayerController::IsVisualizationHubOpen() const
{
	return VizHub.IsValid() && VizHub->IsShown();
}

FVector2D ACosmPlayerController::GetVisualizationPanelPosition(ECosmVizPanel Panel) const
{
	const int32 Index = static_cast<int32>(Panel);
	return Index >= 0 && Index < static_cast<int32>(ECosmVizPanel::Count)
		? VizPanelPositions[Index] : FVector2D(40.0, 90.0);
}

void ACosmPlayerController::SetVisualizationPanelPosition(ECosmVizPanel Panel, const FVector2D& Position)
{
	const int32 Index = static_cast<int32>(Panel);
	if (Index < 0 || Index >= static_cast<int32>(ECosmVizPanel::Count))
	{
		return;
	}
	VizPanelPositions[Index] = FVector2D(FMath::Clamp(Position.X, -200.0, 6000.0), FMath::Clamp(Position.Y, 0.0, 4000.0));
	if (VizWindows[Index].IsValid())
	{
		VizWindows[Index]->SetPanelPosition(VizPanelPositions[Index]);
	}
	SaveVisualizationSettings();
}

bool ACosmPlayerController::IsVisualizationPanelCollapsed(ECosmVizPanel Panel) const
{
	const int32 Index = static_cast<int32>(Panel);
	return Index >= 0 && Index < static_cast<int32>(ECosmVizPanel::Count) && bVizPanelCollapsed[Index];
}

void ACosmPlayerController::SetVisualizationPanelCollapsed(ECosmVizPanel Panel, bool bCollapsed)
{
	const int32 Index = static_cast<int32>(Panel);
	if (Index < 0 || Index >= static_cast<int32>(ECosmVizPanel::Count))
	{
		return;
	}
	bVizPanelCollapsed[Index] = bCollapsed;
	if (VizWindows[Index].IsValid())
	{
		VizWindows[Index]->SetCollapsedWindow(bCollapsed);
	}
	SaveVisualizationSettings();
}

void ACosmPlayerController::NotifyVisualizationPanelClosed(ECosmVizPanel Panel)
{
	(void)Panel;
	SaveVisualizationSettings();
}

void ACosmPlayerController::SetMapOverlayFlag(ECosmMapOverlay Overlay, bool bEnabled)
{
	CosmMapOverlaySet(MapOverlayFlags, Overlay, bEnabled);
	SaveVisualizationSettings();
}

void ACosmPlayerController::ToggleMapOverlay(ECosmMapOverlay Overlay)
{
	SetMapOverlayFlag(Overlay, !CosmMapOverlayGet(MapOverlayFlags, Overlay));
}

void ACosmPlayerController::SetDisplayUnitSystem(ECosmDisplayUnitSystem Units)
{
	if (DisplayUnitSystem == Units)
	{
		return;
	}
	DisplayUnitSystem = Units == ECosmDisplayUnitSystem::SiBase
		? ECosmDisplayUnitSystem::SiBase : ECosmDisplayUnitSystem::MetricKm;
	SaveVisualizationSettings();
	if (UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(this))
	{
		Telemetry->InvalidateSnapshot();
	}
}

void ACosmPlayerController::ToggleDisplayUnitSystem()
{
	SetDisplayUnitSystem(DisplayUnitSystem == ECosmDisplayUnitSystem::SiBase
		? ECosmDisplayUnitSystem::MetricKm : ECosmDisplayUnitSystem::SiBase);
}

void ACosmPlayerController::SetVizCursorRelSec(double RelSec)
{
	const double Clamped = FMath::IsFinite(RelSec) ? FMath::Clamp(RelSec, -300.0, 300.0) : 0.0;
	if (FMath::IsNearlyEqual(VizCursorRelSec, Clamped, 1.0e-4))
	{
		return;
	}
	VizCursorRelSec = Clamped;
	if (UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(this))
	{
		Telemetry->InvalidateSnapshot();
	}
}

FString CosmNormalizeVisualizationPresetName(const FString& In)
{
	FString Out;
	for (const TCHAR Ch : In.TrimStartAndEnd())
	{
		if (FChar::IsAlnum(Ch) || Ch == TEXT('_') || Ch == TEXT('-'))
		{
			Out.AppendChar(Ch);
		}
		else if (Ch == TEXT(' '))
		{
			Out.AppendChar(TEXT('_'));
		}
		if (Out.Len() >= 24)
		{
			break;
		}
	}
	return Out;
}

void ACosmPlayerController::CosmVizPresetSave(const FString& Name)
{
	FString Error;
	if (SaveVisualizationPreset(Name, &Error))
	{
		CosmShowMessage(FString::Printf(TEXT("VIZ PRESET saved: %s"), *CosmNormalizeVisualizationPresetName(Name)), FColor(120, 235, 180));
	}
	else
	{
		CosmShowMessage(FString::Printf(TEXT("VIZ PRESET save failed: %s"), *Error), FColor::Orange);
	}
}

void ACosmPlayerController::CosmVizPresetLoad(const FString& Name)
{
	FString Error;
	if (LoadVisualizationPreset(Name, &Error))
	{
		CosmShowMessage(FString::Printf(TEXT("VIZ PRESET loaded: %s"), *CosmNormalizeVisualizationPresetName(Name)), FColor(120, 235, 180));
	}
	else
	{
		CosmShowMessage(FString::Printf(TEXT("VIZ PRESET load failed: %s"), *Error), FColor::Orange);
	}
}

TArray<FString> ACosmPlayerController::ListVisualizationPresets() const
{
	TArray<FString> Names;
	FString Raw;
	if (GConfig->GetString(VizSettingsSection, TEXT("PresetNames"), Raw, GGameUserSettingsIni))
	{
		TArray<FString> Parts;
		Raw.ParseIntoArray(Parts, TEXT(","), true);
		for (const FString& Part : Parts)
		{
			const FString Clean = CosmNormalizeVisualizationPresetName(Part);
			if (!Clean.IsEmpty() && !Names.Contains(Clean))
			{
				Names.Add(Clean);
			}
		}
	}
	return Names;
}

bool ACosmPlayerController::SaveVisualizationPreset(const FString& Name, FString* OutError)
{
	const FString Clean = CosmNormalizeVisualizationPresetName(Name);
	if (Clean.IsEmpty())
	{
		if (OutError) { *OutError = TEXT("preset name is empty or has no usable characters"); }
		return false;
	}
	const FString Section = FString::Printf(TEXT("%s.Preset.%s"), VizSettingsSection, *Clean);
	for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
	{
		GConfig->SetDouble(*Section, *FString::Printf(TEXT("PanelX_%d"), I), VizPanelPositions[I].X, GGameUserSettingsIni);
		GConfig->SetDouble(*Section, *FString::Printf(TEXT("PanelY_%d"), I), VizPanelPositions[I].Y, GGameUserSettingsIni);
		GConfig->SetBool(*Section, *FString::Printf(TEXT("Collapsed_%d"), I), bVizPanelCollapsed[I], GGameUserSettingsIni);
	}
	for (int32 I = 0; I < static_cast<int32>(ECosmMapOverlay::Count); ++I)
	{
		const ECosmMapOverlay Overlay = static_cast<ECosmMapOverlay>(I);
		GConfig->SetBool(*Section, *FString::Printf(TEXT("Overlay_%d"), I), CosmMapOverlayGet(MapOverlayFlags, Overlay), GGameUserSettingsIni);
	}
	GConfig->SetInt(*Section, TEXT("DisplayUnits"), static_cast<int32>(DisplayUnitSystem), GGameUserSettingsIni);
	TArray<FString> Names = ListVisualizationPresets();
	if (!Names.Contains(Clean))
	{
		Names.Add(Clean);
		GConfig->SetString(VizSettingsSection, TEXT("PresetNames"), *FString::Join(Names, TEXT(",")), GGameUserSettingsIni);
	}
	GConfig->Flush(false, GGameUserSettingsIni);
	return true;
}

bool ACosmPlayerController::LoadVisualizationPreset(const FString& Name, FString* OutError)
{
	const FString Clean = CosmNormalizeVisualizationPresetName(Name);
	const FString Section = FString::Printf(TEXT("%s.Preset.%s"), VizSettingsSection, *Clean);
	double ProbeX = 0.0;
	if (Clean.IsEmpty() || !GConfig->GetDouble(*Section, TEXT("PanelX_0"), ProbeX, GGameUserSettingsIni))
	{
		if (OutError) { *OutError = FString::Printf(TEXT("preset '%s' does not exist"), *Clean); }
		return false;
	}
	for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
	{
		double X = VizPanelPositions[I].X;
		double Y = VizPanelPositions[I].Y;
		bool bCollapsed = bVizPanelCollapsed[I];
		GConfig->GetDouble(*Section, *FString::Printf(TEXT("PanelX_%d"), I), X, GGameUserSettingsIni);
		GConfig->GetDouble(*Section, *FString::Printf(TEXT("PanelY_%d"), I), Y, GGameUserSettingsIni);
		GConfig->GetBool(*Section, *FString::Printf(TEXT("Collapsed_%d"), I), bCollapsed, GGameUserSettingsIni);
		VizPanelPositions[I] = FVector2D(FMath::Clamp(X, -200.0, 6000.0), FMath::Clamp(Y, 0.0, 4000.0));
		bVizPanelCollapsed[I] = bCollapsed;
		if (VizWindows[I].IsValid())
		{
			VizWindows[I]->SetPanelPosition(VizPanelPositions[I]);
			VizWindows[I]->SetCollapsedWindow(bCollapsed);
		}
	}
	for (int32 I = 0; I < static_cast<int32>(ECosmMapOverlay::Count); ++I)
	{
		const ECosmMapOverlay Overlay = static_cast<ECosmMapOverlay>(I);
		bool bValue = CosmMapOverlayGet(MapOverlayFlags, Overlay);
		if (GConfig->GetBool(*Section, *FString::Printf(TEXT("Overlay_%d"), I), bValue, GGameUserSettingsIni))
		{
			CosmMapOverlaySet(MapOverlayFlags, Overlay, bValue);
		}
	}
	int32 UnitsIndex = static_cast<int32>(DisplayUnitSystem);
	GConfig->GetInt(*Section, TEXT("DisplayUnits"), UnitsIndex, GGameUserSettingsIni);
	DisplayUnitSystem = UnitsIndex == static_cast<int32>(ECosmDisplayUnitSystem::SiBase)
		? ECosmDisplayUnitSystem::SiBase : ECosmDisplayUnitSystem::MetricKm;
	SaveVisualizationSettings();
	if (UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(this))
	{
		Telemetry->InvalidateSnapshot();
	}
	return true;
}

bool ACosmPlayerController::DeleteVisualizationPreset(const FString& Name)
{
	const FString Clean = CosmNormalizeVisualizationPresetName(Name);
	TArray<FString> Names = ListVisualizationPresets();
	if (Clean.IsEmpty() || !Names.Contains(Clean))
	{
		return false;
	}
	Names.RemoveAll([&Clean](const FString& Item) { return Item == Clean; });
	GConfig->SetString(VizSettingsSection, TEXT("PresetNames"), *FString::Join(Names, TEXT(",")), GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
	return true;
}

double ACosmPlayerController::GetManeuverFineModifierScale() const
{
	const bool bShift = IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift);
	const bool bCtrl = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
	return CosmVisualizationMath::FineModifierScale(bShift, bCtrl);
}

double ACosmPlayerController::GetManeuverStepMps() const
{
	return VizManeuverSteps[FMath::Clamp(ManeuverStepIndex, 0, static_cast<int32>(UE_ARRAY_COUNT(VizManeuverSteps)) - 1)];
}

void ACosmPlayerController::CycleManeuverStep()
{
	SetManeuverStepIndex((ManeuverStepIndex + 1) % static_cast<int32>(UE_ARRAY_COUNT(VizManeuverSteps)));
}

void ACosmPlayerController::SetManeuverStepIndex(int32 Index)
{
	ManeuverStepIndex = FMath::Clamp(Index, 0, static_cast<int32>(UE_ARRAY_COUNT(VizManeuverSteps)) - 1);
	SaveVisualizationSettings();
}

void ACosmPlayerController::AdjustManeuverNodeByStep(int32 Axis, double Direction)
{
	const double Step = GetManeuverStepMps() * GetManeuverFineModifierScale();
	AdjustManeuverNode(Axis, Direction < 0.0 ? -Step : Step);
}

void ACosmPlayerController::MoveManeuverNodeByStep(double Direction)
{
	const double Fraction = 0.125 * GetManeuverFineModifierScale();
	MoveManeuverNode(Direction < 0.0 ? -Fraction : Fraction);
}

bool ACosmPlayerController::BeginManeuverHandleDrag(int32 HandleIndex, const FVector2D& HandleScreen,
	const FVector2D& AxisScreenDir, double MpsPerPixel)
{
	if (!CanIssueFlightCommand() || HandleIndex < 0 || HandleIndex >= 6 || MpsPerPixel <= 0.0)
	{
		return false;
	}
	if (GetFlightState().HasRunningScript() || GetFlightState().HasGuidanceTask())
	{
		return false;
	}
	FCosmManeuverNode* Stage = GetManeuverStagePtr(GetFlightState().SelectedManeuverStage);
	if (!Stage || !Stage->bValid)
	{
		return false;
	}
	const int32 Axis = HandleIndex / 2;
	ManeuverHandleStartValue = Axis == 0 ? Stage->ProgradeMps : (Axis == 1 ? Stage->NormalMps : Stage->RadialMps);
	MapDragBefore = CaptureMapPlan();
	MapDragMps = 0.0;
	bManeuverHandleDragging = true;
	ManeuverHandleIndex = HandleIndex;
	ManeuverHandleStartMouse = HandleScreen;
	ManeuverHandleAxisDir = AxisScreenDir.IsNearlyZero() ? FVector2D(1.0, 0.0) : AxisScreenDir.GetSafeNormal();
	ManeuverHandleMpsPerPixel = MpsPerPixel;
	ManeuverHandleLastPixels = 0.0;
	return true;
}

void ACosmPlayerController::UpdateManeuverHandleDrag(const FVector2D& MouseScreenPos)
{
	if (!bManeuverHandleDragging)
	{
		return;
	}
	FCosmManeuverNode* Stage = GetManeuverStagePtr(GetFlightState().SelectedManeuverStage);
	if (!Stage || !Stage->bValid)
	{
		EndManeuverHandleDrag(true);
		return;
	}
	const FVector2D Delta = MouseScreenPos - ManeuverHandleStartMouse;
	const double Pixels = Delta.X * ManeuverHandleAxisDir.X + Delta.Y * ManeuverHandleAxisDir.Y;
	if (FMath::Abs(Pixels - ManeuverHandleLastPixels) < 0.15)
	{
		return;
	}
	MapDragMps += CosmVisualizationMath::HandleDragDeltaMps(Pixels - ManeuverHandleLastPixels, ManeuverHandleMpsPerPixel, GetManeuverFineModifierScale());
	ManeuverHandleLastPixels = Pixels;
	const int32 Axis = FMath::Clamp(ManeuverHandleIndex / 2, 0, 2);
	const double Sign = (ManeuverHandleIndex % 2 == 0) ? 1.0 : -1.0;
	const double DeltaMps = Sign * MapDragMps;
	const double Value = ManeuverHandleStartValue + DeltaMps;
	if (Axis == 0) { Stage->ProgradeMps = Value; }
	else if (Axis == 1) { Stage->NormalMps = Value; }
	else { Stage->RadialMps = Value; }
	if (!RebuildManeuverChain(GetFlightState().SelectedManeuverStage, bMapMode)) { EndManeuverHandleDrag(true); }
}

void ACosmPlayerController::EndManeuverHandleDrag(bool bCancel)
{
	if (!bManeuverHandleDragging)
	{
		return;
	}
	bManeuverHandleDragging = false;
	if (bCancel) { RestoreMapPlan(MapDragBefore); }
	else { RecordMapEdit(MapDragBefore); }
	MapDragBefore = FMapPlan();
	ManeuverHandleIndex = -1;
	ManeuverHandleLastPixels = 0.0;
	if (!bCancel)
	{
		FCosmManeuverNode Node;
		if (GetSelectedManeuverNode(Node))
		{
			CosmShowMessage(Node.Status, FColor(200, 140, 255));
		}
	}
}

int32 ACosmPlayerController::GetManeuverHandleAxis() const
{
	return (bManeuverHandleDragging && ManeuverHandleIndex >= 0) ? ManeuverHandleIndex / 2 : -1;
}

bool ACosmPlayerController::BeginManeuverTimeDrag(int32 StageIndex)
{
	if (!CanIssueFlightCommand())
	{
		return false;
	}
	FCosmVesselFlightState& Flight = GetFlightState();
	if (Flight.HasRunningScript() || Flight.HasGuidanceTask() || bManeuverHandleDragging)
	{
		return false;
	}
	const int32 Count = GetManeuverStageCount();
	if (StageIndex < 0 || StageIndex >= Count)
	{
		return false;
	}
	const FCosmManeuverNode* Stage = GetManeuverStagePtr(StageIndex);
	if (!Stage || !Stage->bValid || !(Stage->PeriodSec > 0.0)
		|| Stage->BaseElements.SemiMajorAxisM <= 0.0
		|| Stage->BaseElements.Eccentricity >= 1.0)
	{
		return false;
	}
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Time)
	{
		return false;
	}
	const double Now = Time->GetUniverseTime();
	double MinTimeSec = Now + 5.0;
	if (StageIndex > 0)
	{
		const FCosmManeuverNode* Previous = GetManeuverStagePtr(StageIndex - 1);
		if (!Previous || !Previous->bValid)
		{
			return false;
		}
		MinTimeSec = FMath::Max(MinTimeSec, Previous->NodeTimeSec + 5.0);
	}
	const double MaxTimeSec = Now + FMath::Max(Stage->PeriodSec * 1.5, 60.0);
	if (!(MaxTimeSec > MinTimeSec))
	{
		return false;
	}
	MapDragBefore = CaptureMapPlan();
	if (MapDragBefore.Nodes.Num() != Count) { return false; }
	MapTimeCursorSec = Stage->NodeTimeSec;
	ManeuverTimeDragStage = StageIndex;
	ManeuverTimeDragStartSec = Stage->NodeTimeSec;
	ManeuverTimeDragLastSec = Stage->NodeTimeSec;
	ManeuverTimeDragMinSec = MinTimeSec;
	ManeuverTimeDragMaxSec = MaxTimeSec;
	Flight.SelectedManeuverStage = StageIndex;
	bManeuverTimeDragging = true;
	return true;
}

void ACosmPlayerController::UpdateManeuverTimeDrag(double TargetTimeSec)
{
	if (!bManeuverTimeDragging)
	{
		return;
	}
	if (!FMath::IsFinite(TargetTimeSec) || MapDragBefore.Nodes.IsEmpty())
	{
		EndManeuverTimeDrag(true);
		return;
	}
	const double Clamped = FMath::Clamp(
		TargetTimeSec, ManeuverTimeDragMinSec, ManeuverTimeDragMaxSec);
	if (FMath::Abs(Clamped - ManeuverTimeDragLastSec) < 1.0e-3)
	{
		return;
	}
	RestoreMapPlan(MapDragBefore);
	GetFlightState().SelectedManeuverStage = ManeuverTimeDragStage;
	FCosmManeuverNode* Stage = GetManeuverStagePtr(ManeuverTimeDragStage);
	if (!Stage || !Stage->bValid)
	{
		EndManeuverTimeDrag(true);
		return;
	}
	const double Delta = Clamped - ManeuverTimeDragStartSec;
	Stage->NodeTimeSec = Clamped;
	// Keep later stages in phase with the dragged node, matching T+/T-.
	for (int32 Index = ManeuverTimeDragStage + 1;
		Index < MapDragBefore.Nodes.Num(); ++Index)
	{
		if (FCosmManeuverNode* Later = GetManeuverStagePtr(Index))
		{
			Later->NodeTimeSec = MapDragBefore.Nodes[Index].NodeTimeSec + Delta;
		}
	}
	if (!RebuildManeuverChain(ManeuverTimeDragStage, bMapMode)) { EndManeuverTimeDrag(true); return; }
	ManeuverTimeDragLastSec = Clamped;
}

void ACosmPlayerController::EndManeuverTimeDrag(bool bCancel)
{
	if (!bManeuverTimeDragging)
	{
		return;
	}
	bManeuverTimeDragging = false;
	if (bCancel) { RestoreMapPlan(MapDragBefore); }
	else { RecordMapEdit(MapDragBefore); }
	MapDragBefore = FMapPlan();
	ManeuverTimeDragStage = 0;
	if (!bCancel)
	{
		FCosmManeuverNode Node;
		if (GetSelectedManeuverNode(Node))
		{
			CosmShowMessage(Node.Status, FColor(200, 140, 255));
		}
	}
}

void ACosmPlayerController::UpdateManeuverHandleHover()
{
	if (!bMapMode || !MapPawn)
	{
		return;
	}
	if (bManeuverHandleDragging || bManeuverTimeDragging)
	{
		MapPawn->SetHoveredManeuverHandle(-1);
		MapPawn->SetHoveredManeuverTimeHandle(false);
		return;
	}
	int32 HandleIndex = -1;
	FVector2D HandleScreen = FVector2D::ZeroVector;
	FVector2D AxisDir = FVector2D::ZeroVector;
	double MpsPerPixel = 0.0;
	bool bTimeHovered = false;
	if (!MapPointerBlocked() && !bMapPan && !bMapMouseDragging)
	{
		if (MapPawn->HitTestManeuverHandleAtScreen(this, HandleIndex, HandleScreen, AxisDir, MpsPerPixel))
		{
			bTimeHovered = false;
		}
		else
		{
			FVector2D TimeCenter = FVector2D::ZeroVector;
			bTimeHovered = MapPawn->HitTestManeuverTimeHandleAtScreen(this, TimeCenter);
		}
	}
	MapPawn->SetHoveredManeuverHandle(HandleIndex);
	MapPawn->SetHoveredManeuverTimeHandle(bTimeHovered);
}

void ACosmPlayerController::VizTakeOverGuidance()
{
	AVessel* Vessel = GetFlightVessel();
	UWorld* World = GetWorld();
	UCosmFlightControlSubsystem* Control = World ? World->GetSubsystem<UCosmFlightControlSubsystem>() : nullptr;
	if (Vessel && Control)
	{
		Control->TakeOverGuidance(*Vessel);
	}
}

void ACosmPlayerController::VizCancelAutopilot()
{
	AVessel* Vessel = GetFlightVessel();
	UWorld* World = GetWorld();
	UCosmFlightControlSubsystem* Control = World ? World->GetSubsystem<UCosmFlightControlSubsystem>() : nullptr;
	if (!Vessel || !Control)
	{
		return;
	}
	const FCosmVesselFlightState& State = Control->ReadState(Vessel);
	if (State.HasGuidanceTask()) { Control->TakeOverGuidance(*Vessel); }
	if (State.bAutoTransferActive) { Control->CancelAutoTransfer(*Vessel); }
	if (State.Mission && State.Mission->IsRunning()) { Control->CancelMissionScript(*Vessel); }
	if (State.bNodeBurnActive || State.bNodeBurnWaiting) { StopNodeBurn(true); }
	if (State.bWarpToTargetActive) { CancelTargetWarp(false); }
}

void ACosmPlayerController::VizStopNodeBurn()
{
	if (GetWorld() && GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>())
	{
		StopNodeBurn(true);
	}
}

void ACosmPlayerController::VizToggleMap()
{
	OnToggleOrbitMap();
}
