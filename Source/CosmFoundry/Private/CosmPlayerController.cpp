#include "CosmPlayerController.h"

#include "CosmPlanetSceneSubsystem.h"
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
#include "SCosmLandingControls.h"
#include "SCosmRendezvousControls.h"
#include "CosmFlightSurface.h"
#include "SCosmOrbitOperations.h"
#include "SCosmSurveyCruise.h"
#include "CosmTransferPlanner.h"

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
#include "GameFramework/InputSettings.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/SpringArmComponent.h"
#include "Input/Reply.h"
#include "Kismet/GameplayStatics.h"
#include "Layout/Visibility.h"
#include "Misc/App.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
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
#include "CosmSurfaceRocket.h"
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
#include "CosmSignalLinkActor.h"
#include "CosmSignal.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselSimulationSubsystem.h"

bool ACosmPlayerController::bDefaultMappingsRegistered = false;

namespace
{
	void CosmShowMessage(const FString& Message, const FColor& Color)
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 3.0f, Color, Message);
		}
	}

	void SeedColonyStarterCrew(UCosmColonySubsystem& Colony, const ACosmPlanetActor& Planet, FName ColonyId)
	{
		const FCosmColony* Settlement = Colony.FindColony(&Planet, ColonyId);
		if (!Settlement || Settlement->Population.ResidentPop != 0)
		{
			return;
		}
		const FName BodyName = Colony.GetBodyName(&Planet);
		const int32 StarterCrew = FMath::Min(8, Colony.GetColonyHousingCapacity(BodyName, ColonyId));
		if (StarterCrew > 0)
		{
			FString Error;
			if (!Colony.SetColonyPopulation(BodyName, ColonyId, StarterCrew, StarterCrew, Error))
			{
				CosmShowMessage(Error, FColor::Orange);
			}
		}
	}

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
	bShowMouseCursor = false;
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
	// Left-drag look is the default now. `-CosmRmbLook` restores right-drag;
	// `-CosmLmbLook` is accepted as an explicit no-op for older shortcuts.
	bUseLeftMouseLook = !FParse::Param(
		FCommandLine::Get(), TEXT("CosmRmbLook"));
	RegisterDefaultMappings();
	bEntryHandoffArmed = false;
	bEntryHandoffIssued = false;
	bPendingBoardRocket = false;
	if (FParse::Param(FCommandLine::Get(), TEXT("CosmInfiniteFuel")))
	{
		CosmCheats::bInfiniteFuel = true;
	}
	// Single-world near-orbit surface detail is on by default; -CosmNoSeamless
	// keeps the older 100 km level-load path available for debugging.
	bEnableSeamlessSurfacePatch = !FParse::Param(
		FCommandLine::Get(), TEXT("CosmNoSeamless"));

	UWorld* World = GetWorld();
	if (World)
	{
		if (UGameInstance* GameInstance = World->GetGameInstance())
		{
			if (UCosmSessionSubsystem* Session = GameInstance->GetSubsystem<UCosmSessionSubsystem>())
			{
				bSurfaceWorld = Session->bSurfaceMode;
				if (Session->bHasVabConfig)
				{
					VabConfig = Session->VabConfig;
				}
			}
		}
	}

	// Seamless surface is PQS-only for now: shell (far) + PQS (near, down to
	// the ground). The old local-tile takeover is a legacy fallback behind
	// -CosmTileSurface. -CosmPqsOnly is kept as an accepted no-op for older
	// shortcuts and is the default behavior.
	bUseLocalTileSurface = FParse::Param(
		FCommandLine::Get(), TEXT("CosmTileSurface"));

	bLandingProbeEnabled = FParse::Param(
		FCommandLine::Get(), TEXT("CosmLandingLog"));
	FParse::Value(
		FCommandLine::Get(), TEXT("CosmHoldAlt="), CosmHoldAltitudeKm);
	bCosmLookDown = FParse::Param(
		FCommandLine::Get(), TEXT("CosmLookDown"));

	FString StartupLoadSlot;
	UCosmSaveSubsystem* StartupSave = GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
	if (World && StartupSave && StartupSave->ConsumeStartupLoad(StartupLoadSlot))
	{
		FTimerHandle LoadHandle;
		World->GetTimerManager().SetTimer(
			LoadHandle,
			FTimerDelegate::CreateWeakLambda(
				this, [this, StartupLoadSlot]()
				{
					CosmLoadSlot(StartupLoadSlot);
				}),
			5.0f, false);
	}
	if (World && FParse::Param(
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
	float StageAfterSec = 0.0f;
	if (World && FParse::Value(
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
	bDemoBaseMode = !bSurfaceWorld && FParse::Param(
		FCommandLine::Get(), TEXT("CosmDemoBase"));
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

	if (World && !bSurfaceWorld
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

	if (bSurfaceWorld)
	{
		CreateVirtualLaunchButton();
	}
	if (bVabConfigDirty)
	{
		RebuildVabPreview();
	}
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
	if (World && FParse::Param(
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
	if (World && !bDemoBaseMode && FParse::Value(
		FCommandLine::Get(), TEXT("CosmStartBody="), StartBody)
		&& !StartBody.IsEmpty())
	{
		float StartAltKm = 120.0f;
		FParse::Value(
			FCommandLine::Get(), TEXT("CosmStartAlt="), StartAltKm);
		FTimerHandle StartHandle;
		World->GetTimerManager().SetTimer(
			StartHandle,
			FTimerDelegate::CreateWeakLambda(
				this, [this, StartBody, StartAltKm]()
				{
					CosmPossessVessel();
					if (UWorld* W = GetWorld())
					{
						FTimerHandle OrbitHandle;
						W->GetTimerManager().SetTimer(
							OrbitHandle,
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
	// Auto, bEvaCameraMode is false and UpdateAnchoredCamera never runs, so
	// RMB yaw/pitch is written into state that nothing renders.
	if (!bSurfaceWorld)
	{
		EffectiveCameraMode = ECosmCameraViewMode::Free;
		ApplyCameraInputMode();
	}

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 7.0f, FColor::Cyan,
			bSurfaceWorld
				? TEXT("SURFACE (separate local map world)  [F] return to orbit")
				: TEXT("SPACE near orbit  [L] land  [E] surface/EVA  [M] map  [V] vessel  [1] moon  [2] capture  [3] return  [6] transfer"));
	}

	if (InputComponent)
	{
		InputComponent->BindAxis(TEXT("Turn"), this, &ACosmPlayerController::OnTurnInput);
		InputComponent->BindAxis(TEXT("LookUp"), this, &ACosmPlayerController::OnLookUpInput);

		InputComponent->BindAction(TEXT("TimeWarpUp"), IE_Pressed, this, &ACosmPlayerController::OnTimeWarpUp);
		InputComponent->BindAction(TEXT("TimeWarpDown"), IE_Pressed, this, &ACosmPlayerController::OnTimeWarpDown);
		InputComponent->BindAction(TEXT("FlySpeedUp"), IE_Pressed, this, &ACosmPlayerController::OnFlySpeedUp);
		InputComponent->BindAction(TEXT("FlySpeedDown"), IE_Pressed, this, &ACosmPlayerController::OnFlySpeedDown);
		InputComponent->BindAction(TEXT("ToggleBuildMode"), IE_Pressed, this, &ACosmPlayerController::OnToggleBuildMode);
		InputComponent->BindAction(TEXT("DemoReturnToBase"), IE_Pressed, this, &ACosmPlayerController::OnDemoReturnToBase);
		InputComponent->BindAction(TEXT("ConfirmPlacement"), IE_Pressed, this, &ACosmPlayerController::OnConfirmPlacement);
		InputComponent->BindAction(TEXT("CancelPlacement"), IE_Pressed, this, &ACosmPlayerController::OnCancelPlacement);
		InputComponent->BindAction(TEXT("PossessNearestVessel"), IE_Pressed, this, &ACosmPlayerController::OnPossessNearestVessel);
		InputComponent->BindAction(TEXT("ReturnToSurveyPawn"), IE_Pressed, this, &ACosmPlayerController::OnReturnToSurveyPawn);
		InputComponent->BindAction(TEXT("LandOnSurface"), IE_Pressed, this, &ACosmPlayerController::OnLandOnSurface);
		InputComponent->BindAction(TEXT("EnterSurfaceEva"), IE_Pressed, this, &ACosmPlayerController::OnEnterSurfaceEva);

		InputComponent->BindAction(TEXT("BoardRocket"), IE_Pressed, this, &ACosmPlayerController::OnBoardRocket);
		InputComponent->BindAction(TEXT("SurfaceLook"), IE_Pressed, this, &ACosmPlayerController::OnSurfaceLookPressed);
		InputComponent->BindAction(TEXT("SurfaceLook"), IE_Released, this, &ACosmPlayerController::OnSurfaceLookReleased);
		InputComponent->BindAction(TEXT("ToggleOrbitMap"), IE_Pressed, this, &ACosmPlayerController::OnToggleOrbitMap);
		InputComponent->BindAction(TEXT("MapCycleFocus"), IE_Pressed, this, &ACosmPlayerController::OnMapCycleFocus);
		InputComponent->BindAction(TEXT("MapRefit"), IE_Pressed, this, &ACosmPlayerController::OnMapRefit);
		InputComponent->BindAction(TEXT("DebugHyperbola"), IE_Pressed, this, &ACosmPlayerController::OnDebugHyperbola);
		InputComponent->BindAction(TEXT("DebugTransfer"), IE_Pressed, this, &ACosmPlayerController::OnDebugTransfer);
		InputComponent->BindAction(TEXT("DebugTimeScale"), IE_Pressed, this, &ACosmPlayerController::OnDebugTimeScale);
		InputComponent->BindAction(TEXT("DebugTransferWarp"), IE_Pressed, this, &ACosmPlayerController::OnDebugTransferWarp);
		InputComponent->BindAction(TEXT("DebugTransferExecute"), IE_Pressed, this, &ACosmPlayerController::OnDebugTransferExecute);
		// Shift+N is handled inside OnDebugReentry; a separate Shift+N action
		// also triggered plain-N reentry on the same keypress.
		InputComponent->BindAction(TEXT("DebugReentry"), IE_Pressed, this, &ACosmPlayerController::OnDebugReentry);
		InputComponent->BindAction(TEXT("DebugNode"), IE_Pressed, this, &ACosmPlayerController::OnDebugNode);
		InputComponent->BindAction(TEXT("DebugNodeNext"), IE_Pressed, this, &ACosmPlayerController::OnDebugNodeNext);
		InputComponent->BindAction(TEXT("DebugNodeStagePrev"), IE_Pressed, this, &ACosmPlayerController::OnDebugNodeStagePrev);
		InputComponent->BindAction(TEXT("DebugNodeStageNext"), IE_Pressed, this, &ACosmPlayerController::OnDebugNodeStageNext);
		InputComponent->BindAction(TEXT("DebugNodeExecute"), IE_Pressed, this, &ACosmPlayerController::OnDebugNodeExecute);
		InputComponent->BindAction(TEXT("DebugNodeProgradePlus"), IE_Pressed, this, &ACosmPlayerController::OnDebugNodeProgradePlus);
		InputComponent->BindAction(TEXT("DebugNodeProgradeMinus"), IE_Pressed, this, &ACosmPlayerController::OnDebugNodeProgradeMinus);
		InputComponent->BindAction(TEXT("DebugNodeNormalPlus"), IE_Pressed, this, &ACosmPlayerController::OnDebugNodeNormalPlus);
		InputComponent->BindAction(TEXT("DebugNodeNormalMinus"), IE_Pressed, this, &ACosmPlayerController::OnDebugNodeNormalMinus);
		InputComponent->BindAction(TEXT("DebugNodeTimePlus"), IE_Pressed, this, &ACosmPlayerController::OnDebugNodeTimePlus);
		InputComponent->BindAction(TEXT("DebugNodeTimeMinus"), IE_Pressed, this, &ACosmPlayerController::OnDebugNodeTimeMinus);
		InputComponent->BindAction(TEXT("DebugPqsTest"), IE_Pressed, this, &ACosmPlayerController::OnDebugPqsTest);
		InputComponent->BindAction(TEXT("DebugDropLanding"), IE_Pressed, this, &ACosmPlayerController::OnDebugDropLanding);
		InputComponent->BindAxis(TEXT("MapZoom"), this, &ACosmPlayerController::OnMapZoom);

		// While the map owns the pawn the vessel's InputComponent is inactive;
		// these handlers forward flight input to the map's return vessel.
		InputComponent->BindAxis(TEXT("VesselThrottle"), this, &ACosmPlayerController::OnMapVesselThrottleAxis);
		InputComponent->BindAxis(TEXT("VesselPitch"), this, &ACosmPlayerController::OnMapVesselPitchAxis);
		InputComponent->BindAxis(TEXT("VesselYaw"), this, &ACosmPlayerController::OnMapVesselYawAxis);
		InputComponent->BindAxis(TEXT("VesselRoll"), this, &ACosmPlayerController::OnMapVesselRollAxis);
		InputComponent->BindAction(TEXT("VesselCutThrottle"), IE_Pressed, this, &ACosmPlayerController::OnMapVesselCutThrottle);
		InputComponent->BindAction(TEXT("Jump"), IE_Pressed, this, &ACosmPlayerController::OnMapVesselStage);
		InputComponent->BindAction(TEXT("ToggleManualPhysics"), IE_Pressed, this, &ACosmPlayerController::OnMapVesselToggleManual);
		// One binding owns T. Shift is inspected in the handler: a separate
		// Shift+T action fired together with plain T and toggled SAS off while
		// trying to cycle modes.
		InputComponent->BindAction(TEXT("ToggleSAS"), IE_Pressed, this, &ACosmPlayerController::OnMapVesselToggleSas);
		InputComponent->BindAction(TEXT("MissionMoon"), IE_Pressed, this, &ACosmPlayerController::MissionMoonTransfer);
		InputComponent->BindAction(TEXT("MissionCapture"), IE_Pressed, this, &ACosmPlayerController::MissionCaptureCurrent);
		InputComponent->BindAction(TEXT("MissionReturn"), IE_Pressed, this, &ACosmPlayerController::MissionReturnHome);
		InputComponent->BindAction(TEXT("AutoTransfer"), IE_Pressed, this, &ACosmPlayerController::CosmAutoTransfer);
		InputComponent->BindAction(TEXT("ToggleControlPanel"), IE_Pressed, this, &ACosmPlayerController::OnToggleControlPanel);
		InputComponent->BindAction(TEXT("ToggleArchWindow"), IE_Pressed, this, &ACosmPlayerController::OnToggleArchWindow);
		InputComponent->BindAction(TEXT("ToggleColonyScreen"), IE_Pressed, this, &ACosmPlayerController::OnToggleColonyScreen);
	InputComponent->BindAction(TEXT("ToggleDevConsole"), IE_Pressed, this, &ACosmPlayerController::ToggleDevConsole);
	InputComponent->BindAction(TEXT("ToggleColonyOverview"), IE_Pressed, this, &ACosmPlayerController::OnToggleColonyOverview);
		InputComponent->BindAction(TEXT("DebugShowcase"), IE_Pressed, this, &ACosmPlayerController::CosmColonyShowcase);
		InputComponent->BindAction(TEXT("Circularize"), IE_Pressed, this, &ACosmPlayerController::MissionCircularize);
		InputComponent->BindAction(TEXT("FullThrottle"), IE_Pressed, this, &ACosmPlayerController::MissionFullThrottle);
		InputComponent->BindAction(TEXT("PlanTransfer"), IE_Pressed, this, &ACosmPlayerController::CosmTransfer);
		InputComponent->BindAction(TEXT("WarpTransfer"), IE_Pressed, this, &ACosmPlayerController::CosmTransferWarp);
		InputComponent->BindAction(TEXT("ExecuteTransfer"), IE_Pressed, this, &ACosmPlayerController::CosmTransferExecute);
		InputComponent->BindAction(TEXT("ClearTransfer"), IE_Pressed, this, &ACosmPlayerController::CosmTransferClear);
		InputComponent->BindAction(TEXT("ToggleLookButton"), IE_Pressed, this, &ACosmPlayerController::OnToggleLookButton);
	}
}

void ACosmPlayerController::RegisterDefaultMappings()
{
	if (bDefaultMappingsRegistered)
	{
		return;
	}
	bDefaultMappingsRegistered = true;

	UInputSettings* Settings = UInputSettings::GetInputSettings();

	auto AddAxis = [Settings](const FName& AxisName, const FKey& Key, float Scale)
	{
		Settings->AddAxisMapping(FInputAxisKeyMapping(AxisName, Key, Scale));
	};
	auto AddAction = [Settings](const FName& ActionName, const FKey& Key)
	{
		Settings->AddActionMapping(FInputActionKeyMapping(ActionName, Key));
	};

	// Survey flight / surface walk.
	AddAxis("MoveForward", EKeys::W, 1.f);   AddAxis("MoveForward", EKeys::S, -1.f);
	AddAxis("MoveRight", EKeys::D, 1.f);    AddAxis("MoveRight", EKeys::A, -1.f);
	AddAxis("MoveUp", EKeys::E, 1.f);       AddAxis("MoveUp", EKeys::Q, -1.f);
	AddAxis("Turn", EKeys::MouseX, 1.f);
	AddAxis("LookUp", EKeys::MouseY, -1.f);

	// Vessel flight.
	AddAxis("VesselThrottle", EKeys::W, 1.f);  AddAxis("VesselThrottle", EKeys::S, -1.f);
	AddAxis("VesselRoll", EKeys::A, 1.f);      AddAxis("VesselRoll", EKeys::D, -1.f);
	AddAxis("VesselPitch", EKeys::Up, 1.f);    AddAxis("VesselPitch", EKeys::Down, -1.f);
	AddAxis("VesselYaw", EKeys::Q, -1.f);      AddAxis("VesselYaw", EKeys::E, 1.f);

	// System map.
	AddAxis("MapZoom", EKeys::MouseWheelAxis, 1.f);

	// Actions.
	AddAction("TimeWarpUp", EKeys::Period);
	AddAction("TimeWarpDown", EKeys::Comma);
	AddAction("FlySpeedUp", EKeys::Equals);
	AddAction("FlySpeedDown", EKeys::Hyphen);
	AddAction("ToggleBuildMode", EKeys::B);
	AddAction("DemoReturnToBase", EKeys::Y);
	AddAction("ConfirmPlacement", EKeys::LeftMouseButton);
	AddAction("CancelPlacement", EKeys::RightMouseButton);
	AddAction("SurfaceLook", EKeys::LeftMouseButton);
	AddAction("SurfaceLook", EKeys::RightMouseButton);
	AddAction("PossessNearestVessel", EKeys::V);
	AddAction("ReturnToSurveyPawn", EKeys::F);
	AddAction("LandOnSurface", EKeys::L);
	AddAction("EnterSurfaceEva", EKeys::E);
	AddAction("EnterSurfaceEva", EKeys::Enter);

	AddAction("BoardRocket", EKeys::R);
	AddAction("ToggleOrbitMap", EKeys::M);
	AddAction("MapCycleFocus", EKeys::Tab);
	AddAction("MapRefit", EKeys::R);
	AddAction("DebugHyperbola", EKeys::H);
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugTransfer"), EKeys::T, false, true));
	AddAction("DebugTimeScale", EKeys::Y);
	AddAction("DebugTransferWarp", EKeys::G);
	AddAction("DebugTransferExecute", EKeys::J);
	AddAction("DebugReentry", EKeys::N);
	AddAction("DebugNode", EKeys::K);
	AddAction("DebugNodeNext", EKeys::Semicolon);
	AddAction("DebugNodeStagePrev", EKeys::LeftBracket);
	AddAction("DebugNodeStageNext", EKeys::RightBracket);
	AddAction("DebugNodeExecute", EKeys::Backslash);
	AddAction("DebugNodeProgradePlus", EKeys::U);
	AddAction("DebugNodeProgradeMinus", EKeys::I);
	AddAction("DebugNodeNormalPlus", EKeys::O);
	AddAction("DebugNodeNormalMinus", EKeys::P);
	AddAction("DebugNodeTimePlus", EKeys::PageUp);
	AddAction("DebugNodeTimeMinus", EKeys::PageDown);
	AddAction("DebugPqsTest", EKeys::F8);
	AddAction("DebugDropLanding", EKeys::C);
	AddAction("VesselCutThrottle", EKeys::X);
	AddAction("ToggleManualPhysics", EKeys::Z);
	AddAction("Jump", EKeys::SpaceBar);

	// Shift+T / Ctrl+T are distinguished inside the T handler. Shift+N is
	// handled by OnDebugReentry; no second action is bound to either key.
	AddAction("ToggleSAS", EKeys::T);
	// Mission controls use plain number-row keys. Function keys are still
	// engine view-mode shortcuts in a -game editor build (F5 = shader
	// complexity), and Ctrl+digit did not reach the action mapping through
	// the remote-input path used for validation.
	AddAction("MissionMoon", EKeys::One);
	AddAction("AutoTransfer", EKeys::Seven);
	AddAction("MissionCapture", EKeys::Two);
	AddAction("MissionReturn", EKeys::Three);
	AddAction("ToggleControlPanel", EKeys::Zero);
	AddAction("ToggleArchWindow", EKeys::F10);
	AddAction("ToggleColonyScreen", EKeys::Q);
	AddAction("ToggleDevConsole", EKeys::BackSpace);
	AddAction("ToggleColonyOverview", EKeys::R);
	AddAction("DebugShowcase", EKeys::F7);
	Settings->AddActionMapping(FInputActionKeyMapping(
		TEXT("ToggleArchWindow"), EKeys::F10, false, true));
	AddAction("Circularize", EKeys::Four);
	AddAction("FullThrottle", EKeys::Five);
	AddAction("PlanTransfer", EKeys::Six);
	// Legacy window jump is debug-only: Shift+7. Plain 7 is AUTO TRANSFER
	// only, so the auto path cannot accidentally trigger SetUniverseTime.
	Settings->AddActionMapping(FInputActionKeyMapping(
		TEXT("WarpTransfer"), EKeys::Seven, true, false));
	AddAction("ExecuteTransfer", EKeys::Eight);
	AddAction("ClearTransfer", EKeys::Nine);
	// [ and ] are node-stage selection. The old LOOK-button toggle shared
	// these keys and fired on the same press; use CosmLookButton instead.

	Settings->ForceRebuildKeymaps();}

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

	if (bPendingDropLanding && !bSurfaceWorld && !bMapMode)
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
			&& !bColonyScreenOpen && !IsArchWindowPointerOver();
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
			UE_LOG(LogTemp, Verbose,
				TEXT("CosmLook: dx=%.1f dy=%.1f yaw=%.1f pitch=%.1f"),
				DeltaX, DeltaY, CameraYawDeg, CameraPitchDeg);
		}

		const double YawDelta = static_cast<double>(DeltaX) * LookSensitivity;
		const double PitchDelta = static_cast<double>(DeltaY)
			* LookSensitivity * (bInvertLookY ? 1.0 : -1.0);
		// The anchored camera only exists for a possessed space vessel. The
		// survey pawn and all surface pawns use the controller rotation.
		const bool bAnchoredVessel = bEvaCameraMode && !bSurfaceWorld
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
			CameraYawDeg += YawDelta;
			CameraPitchDeg = FMath::Clamp(
				CameraPitchDeg + PitchDelta, -80.0, 70.0);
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

	if (bSurfaceWorld)
	{
		if (bPendingBoardRocket)
		{
			if (UWorld* World = GetWorld())
			{
				for (TActorIterator<ACosmSurfaceRocket> It(World); It; ++It)
				{
					if (ACosmSurfaceRocket* Rocket = *It)
					{
						Possess(Rocket);
						Rocket->NotifyPossessed();
						bPendingBoardRocket = false;
						break;
					}
				}
			}
		}
		if (!bVirtualLaunchCreated)
		{
			CreateVirtualLaunchButton();
		}
		if (bPendingVirtualLaunch)
		{
			if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
			{
				Rocket->SetThrottleFull();
				bPendingVirtualLaunch = false;
			}
		}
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
	}
	else if (!bSurfaceWorld && !bEvaMode)
	{
		UpdateBuildAim();
	}
	GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->SetWarpVessel(
		bSurfaceWorld || bEvaMode || bVabMode ? nullptr : GetFlightVessel());

	if (bEvaMode)
	{
		UpdateEva();
	}
	else if (!bSurfaceWorld)
	{
		UpdateSeamlessSurfaceMap(DeltaTime);
		UpdateAnchoredCamera(DeltaTime);
		UpdateAtmosphericEntry(DeltaTime);
		DrawSurfaceSiteMarker();
		UpdateWarpSafety(DeltaTime);
		UpdateNodeBurn();
		UpdateMissionFlow(DeltaTime);
		UpdateTransferRoute(DeltaTime);
	}
	if (!bSurfaceWorld)
	{
		UpdatePlanetLODArbiter();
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
			const ACosmEvaCharacter* SurfacePawn = Cast<ACosmEvaCharacter>(EvaPawn.Get());
			const ACosmPlanetActor* Planet = SurfacePawn ? SurfacePawn->GetSurfacePlanet() : nullptr;
			const UPlanetDefinition* Definition = Planet ? Planet->GetPlanetDefinition() : nullptr;
			const FString PlanetName = Definition ? Definition->DisplayName.ToString() : FString(TEXT("-"));
			GEngine->AddOnScreenDebugMessage(
				12, 0.0f, FColor(160, 235, 190),
				FString::Printf(
					TEXT("EVA  %s  [WASD] walk  [SPACE] jump  %s"),
					*PlanetName, GetEvaVessel() ? TEXT("[F] board vessel") : TEXT("Vessel unavailable")));
		}
		else if (!bSurfaceWorld)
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

void ACosmPlayerController::UpdateSeamlessSurfaceMap(float DeltaSeconds)
{
	(void)DeltaSeconds;
	if (bEvaMode)
	{
		return;
	}
	bPqsEntryActive = false;
	if (!bEnableSeamlessSurfacePatch)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	auto DestroyPatch = [this]()
	{
		bSeamlessLanded = false;
		bLocalTileActive = false;
		SeamlessTouchdownRadiusM = 0.0;
		if (ACosmLocalMapActor* Map = SeamlessSurfaceMap.Get())
		{
			Map->Destroy();
		}
		SeamlessSurfaceMap.Reset();
		if (ACosmPlanetActor* Planet = SeamlessSurfacePlanet.Get())
		{
			if (Planet->FarShell)
			{
				Planet->FarShell->SetVisibility(true, true);
			}
			// Re-enable the middle PQS layer now that the high-detail tile is gone.
			Planet->SetNearTerrainSuppressed(false);
		}
		SeamlessSurfacePlanet.Reset();
	};

	if (bSurfaceWorld || bMapMode)
	{
		return;
	}

	// Drop any legacy flight tile before running PQS-only vessel logic.
	if (!bUseLocalTileSurface && SeamlessSurfaceMap.IsValid())
	{
		DestroyPatch();
	}

	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		DestroyPatch();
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
		DestroyPatch();
		return;
	}
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Soi);
	if (!Planet)
	{
		DestroyPatch();
		return;
	}

	// A local tile from the previous planet must never be reused just because
	// its tile name happens to match (or because the assisted transfer left it
	// alive). Otherwise the old patch keeps the new planet's PQS suppressed and
	// the target can render as an empty/black sphere during re-entry.
	if (SeamlessSurfaceMap.IsValid() && SeamlessSurfacePlanet.Get() != Planet)
	{
		DestroyPatch();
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
	// Fallback clearance: sea-level altitude. The PQS/local-tile branches below
	// replace it with the true height above ground.
	Vessel->SetCameraGroundClearanceM(AltitudeM);
	Origin->SetSurfaceClearanceM(AltitudeM);

	RefreshCameraMode(*Vessel, Info, AltitudeM);
	UpdateAtmosphereForAltitude(AltitudeM, Planet);

	// The default space-world surface is now a single continuous PQS down to
	// the ground; the baked shell is only the far/streaming fallback. This
	// removes the 160 km (shell->PQS) and 8 km (PQS->local tile) visual pops.
	const double PqsMaxAltitudeM = FMath::Max(
		Planet->GetRadiusMeters() * 5.0, 250000.0);
	bPqsEntryActive = bEnableSeamlessSurfacePatch && !Planet->IsFarShellOnly()
		&& AltitudeM < PqsMaxAltitudeM;
	if (!bUseLocalTileSurface)
	{
		const UPlanetDefinition* PqsDef = Planet->GetPlanetDefinition();
		FCosmSurfaceSample Surface;
		if (!CosmFlightSurface::SampleContact(*Planet, Soi, Vessel->GetStateUniverseTimeSec(), RelPosM, Surface))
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
				double CamHeight = Planet->GetHeightAtDirMeters(CamDir);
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
						CamHeight, Planet->GetHeightAtDirMeters(Dir));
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
			Vessel->AlignToLaunchPad(RadialDir, Vessel->GetActorForwardVector());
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
		if (!bSeamlessLanded
			&& AltitudeAboveGroundM < RootClearanceM - 1.0
			&& !bUnderThrust && RadialSpeed < -1.0)
		{
			Vessel->SetBodyRelativeState(
				Soi, RadialDir * (GroundRadiusM + RootClearanceM),
				RelVelMps);
		}

		const auto& Landing = World->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Vessel).Landing;
		const bool bGuidingContact = Landing && Landing->Phase == ECosmLandingPhase::Approach;
		const bool bTouchingDown = !bSeamlessLanded && !bGuidingContact
			&& AltitudeAboveGroundM < RootClearanceM + 3.0
			&& RadialSpeed <= 0.5 && !bUnderThrust;
		if (bTouchingDown)
		{
			Vessel->SetBodyRelativeState(
				Soi, RadialDir * (GroundRadiusM + RootClearanceM),
				FVector::ZeroVector);
			Vessel->AlignToLaunchPad(RadialDir, Vessel->GetActorForwardVector());
			// Do not freeze the integrator: the contact spring/damper (with
			// fixed substeps) is the rest state. A body-relative pin or sleep
			// would hide terrain/body motion instead of resolving it physically.
			Vessel->SetLandedSleep(false);
			if (!bSeamlessLanded)
			{
				bSeamlessLanded = true;
				SeamlessTouchdownDir = RadialDir;
				SeamlessTouchdownRadiusM = GroundRadiusM + RootClearanceM;
				if (UGameInstance* GameInstance = World->GetGameInstance())
				{
					if (UCosmSessionSubsystem* Session =
						GameInstance->GetSubsystem<UCosmSessionSubsystem>())
					{
						FCosmLandingSite TouchSite;
						if (MakeLandingSiteForDirection(
							Planet, RadialDir, TouchSite))
						{
							Session->Landing = TouchSite;
						}
					}
				}
			}
			if (GEngine)
			{
				const UPlanetDefinition* Def = Planet->GetPlanetDefinition();
				GEngine->AddOnScreenDebugMessage(
					29, 0.0f, FColor(120, 255, 160),
					FString::Printf(
						TEXT("TOUCHDOWN  %s  PQS ground  press E/Enter for surface/EVA"),
						Def ? *Def->DisplayName.ToString() : TEXT("?")));
			}
			UE_LOG(LogTemp, Display,
				TEXT("CosmTouchdown: PQS landing in %s at %.1f m agl, speed %.0f m/s, chunks=%d/%d"),
				PqsDef ? *PqsDef->DisplayName.ToString() : TEXT("?"),
				AltitudeAboveGroundM, RelVelMps.Size(),
				Planet->Terrain ? Planet->Terrain->GetBuiltChunkCount() : -1,
				Planet->Terrain ? Planet->Terrain->GetVisibleChunkCount() : -1);
		}
		else if (AltitudeAboveGroundM > RootClearanceM + 35.0)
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
		return;
	}

	// Local high-detail tile. It is spawned hidden at the planet's
	// PqsTileFadeStart, streams its rings and high chunks while PQS is still
	// rendering, then takes over at PqsTileFadeEnd when the 3x3 ring under the
	// vessel is built. Values are per-planet so other worlds can tune the fade.
	const FCosmLayerTransitionSettings& TileTrans =
		Planet->GetPlanetDefinition()->LayerTransitions;
	const double SpawnAltitudeM = FMath::Max(TileTrans.PqsTileFadeStartM, 1000.0);
	const double ActivateAltitudeM = FMath::Clamp(
		TileTrans.PqsTileFadeEndM, 500.0, SpawnAltitudeM);
	const double DespawnAltitudeM = SpawnAltitudeM + 6000.0;

	if (bPqsEntryActive && !SeamlessSurfaceMap.IsValid())
	{
		const UPlanetDefinition* PqsDef = Planet->GetPlanetDefinition();
		double TerrainHeightM = Planet->GetHeightAtDirMeters(RadialDir);
		if (PqsDef && PqsDef->bHasOcean)
		{
			TerrainHeightM = FMath::Max(TerrainHeightM, PqsDef->SeaLevelMeters);
		}
		const double GroundRadiusM = Info.SurfaceRadiusM + TerrainHeightM;
		Vessel->SetCameraGroundClearanceM(
			FMath::Max(DistanceM - GroundRadiusM, 0.0));
		constexpr double PqsClearanceM = 40.0;
		if (DistanceM < GroundRadiusM + PqsClearanceM)
		{
			const FVector NewUniPosM = Info.UniPosM
				+ RadialDir * (GroundRadiusM + PqsClearanceM);
			const double RadialSpeed = FVector::DotProduct(
				Vessel->GetUniverseVelMps(), RadialDir);
			const bool bUnderThrust = Vessel->GetThrottle() > 0.05;
			if (!bUnderThrust && RadialSpeed <= 0.5)
			{
				Vessel->SetUniverseState(NewUniPosM, FVector::ZeroVector);
				Vessel->AlignToLaunchPad(RadialDir, Vessel->GetActorForwardVector());
				Vessel->SetLandedSleep(true);
			}
			else if (!bUnderThrust && RadialSpeed < 0.0)
			{
				Vessel->SetUniverseState(NewUniPosM, Vessel->GetUniverseVelMps());
			}
		}
	}

	if (AltitudeM > DespawnAltitudeM)
	{
		DestroyPatch();
		return;
	}
	if (AltitudeM > SpawnAltitudeM && !SeamlessSurfaceMap.IsValid())
	{
		return;
	}

	const FVector WorldCm = Origin->ToWorldCm(UniPosM);
	if (ACosmLocalMapActor* Map = SeamlessSurfaceMap.Get())
	{
		// The planet itself is on rails and the origin frame is planet-fixed;
		// the local map actor is a normal world actor, so its anchor must follow
		// the current universe->world mapping every frame (otherwise a 5 s
		// orbital coast drags the tile ~50 km out from under the vessel).
		const FVector MapUp = Map->GetFrameCenterDirection();
		const FVector AnchorUniM = Info.UniPosM
			+ MapUp * (Info.SurfaceRadiusM + Map->GetLocalBaseElevationM());
		Map->SetActorLocation(Origin->ToWorldCm(AnchorUniM));

		const FVector LocalM = Map->WorldCmToLocal(WorldCm);

		// Hidden prewarm is complete and we are at the handoff altitude: show
		// the already-built tile and suppress PQS in the same frame.
		if (!bLocalTileActive
			&& AltitudeM <= ActivateAltitudeM
			&& Map->IsHighDetailReady(FVector2D(LocalM.X, LocalM.Y), 1))
		{
			bLocalTileActive = true;
			Map->SetSurfaceVisible(true);
			Planet->SetNearTerrainSuppressed(true);
			if (Planet->FarShell)
			{
				Planet->FarShell->SetVisibility(false, true);
			}
			UE_LOG(LogTemp, Display,
				TEXT("CosmSeamless: handoff PQS -> local tile %s at %.2f km, local=(%.0f,%.0f), high chunks=%d"),
				*Map->GetTileName(), AltitudeM / 1000.0,
				LocalM.X, LocalM.Y, Map->GetHighChunkCount());
		}
		else if (bLocalTileActive && AltitudeM <= ActivateAltitudeM
			&& !Map->IsHighDetailReady(FVector2D(LocalM.X, LocalM.Y), 1))
		{
			// Should not happen after the prewarm gate, but if chunks were
			// evicted keep the tile visible and let streaming refill it.
		}

		// Final authority for the tile regime: compare local Z against the
		// mesh's own heightfield. The radial formula has to reconstruct the
		// tangent-plane curvature and drifts by tens of metres for a landed
		// body-fixed point, so every frame ends with this local snap.
		auto ClampVesselToLocalGround = [&]() -> double
		{
			const FVector VWorldCm = Origin->ToWorldCm(Vessel->GetUniversePosMeters());
			FVector VLocal = Map->WorldCmToLocal(VWorldCm);
			double Ground = Map->GetGroundZLocal(VLocal.X, VLocal.Y);
			// A landed ship is pinned to its recorded touchdown point; sampling
			// a footprint ring here would keep lifting it on the uphill side.
			if (!bSeamlessLanded)
			{
				constexpr double FootprintM = 24.0;
				for (int32 Ring = 0; Ring < 8; ++Ring)
				{
					const double Angle = (2.0 * UE_DOUBLE_PI * Ring) / 8.0;
					Ground = FMath::Max(Ground, Map->GetGroundZLocal(
						VLocal.X + FMath::Cos(Angle) * FootprintM,
						VLocal.Y + FMath::Sin(Angle) * FootprintM));
				}
			}
			double Clearance = VLocal.Z - Ground;
			const double RadialSpeed = FVector::DotProduct(
				Vessel->GetUniverseVelMps(), RadialDir);
			const bool bUnderThrust = Vessel->GetThrottle() > 0.05;
			// Safety net for actual local penetration only. The previous 39 m
			// threshold fired every frame during takeoff (local Z and radial
			// altitude differ by curvature), pinning the ship to the ground
			// while horizontal velocity accumulated.
			if (!bSeamlessLanded && !bUnderThrust
				&& RadialSpeed <= 0.5 && Clearance < 10.0)
			{
				const FVector FixedWorldCm = Map->LocalToWorldCm(
					VLocal.X, VLocal.Y, Ground + 12.0);
				Vessel->SetUniverseState(
					Origin->ToUniverseM(FixedWorldCm),
					Vessel->GetUniverseVelMps());
				Clearance = 12.0;
			}
			Vessel->SetCameraGroundClearanceM(FMath::Max(Clearance, 0.0));

			// The local tile path had no camera clamp at all, so free look
			// could put the camera inside a hillside and expose backfaces /
			// missing chunks. Clamp against the same analytic ground the mesh
			// is built from, with a footprint ring around the camera.
			if (Vessel->Camera)
			{
				const FVector CamWorld = Vessel->Camera->GetComponentLocation();
				const FVector CamLocal = Map->WorldCmToLocal(CamWorld);
				double CamGround = Map->GetGroundZLocal(CamLocal.X, CamLocal.Y);
				constexpr double CamFootprintM = 18.0;
				for (int32 Ring = 0; Ring < 8; ++Ring)
				{
					const double Angle = (2.0 * UE_DOUBLE_PI * Ring) / 8.0;
					CamGround = FMath::Max(CamGround, Map->GetGroundZLocal(
						CamLocal.X + FMath::Cos(Angle) * CamFootprintM,
						CamLocal.Y + FMath::Sin(Angle) * CamFootprintM));
				}
				const double DropM = Map->GetCurvatureDropM(CamLocal.X, CamLocal.Y);
				const double ClampRadiusM = Info.SurfaceRadiusM
					+ Map->GetLocalBaseElevationM() + CamGround + DropM + 2.0;
				Vessel->SetCameraWorldClamp(
					Origin->ToWorldCm(Info.UniPosM), ClampRadiusM * 100.0);
			}
			return Clearance;
		};

		// Once landed, pin the vessel to the recorded body-fixed touchdown
		// point. The double-precision state is body-relative, but with zero
		// relative velocity a ground contact must still inherit the planet's
		// orbital motion; an explicit body-fixed pin is both exact and avoids
		// the tile-edge retile loop caused by sub-metre SOI/frame drift.
		if (bSeamlessLanded && Vessel->GetThrottle() > 0.05)
		{
			// Lift off vertically even if the player tilted the stack on the
			// ground; otherwise thrust becomes a fast ground slide.
			Vessel->AlignToLaunchPad(RadialDir, Vessel->GetActorForwardVector());
			bSeamlessLanded = false;
			Vessel->SetLandedSleep(false);
		}
		if (bSeamlessLanded
			&& Vessel->GetThrottle() <= 0.05)
		{
			// Contact solver owns the rest state; no body-fixed pin or sleep.
			Vessel->SetCameraGroundClearanceM(0.0);
			if (Planet->FarShell)
			{
				Planet->FarShell->SetVisibility(false, true);
			}
			if (bSeamlessLanded && GEngine)
			{
				const UPlanetDefinition* Def = Planet->GetPlanetDefinition();
				GEngine->AddOnScreenDebugMessage(
					29, 0.0f, FColor(120, 255, 160),
					FString::Printf(
						TEXT("TOUCHDOWN  %s  tile %s  press E/Enter for surface/EVA"),
						Def ? *Def->DisplayName.ToString() : TEXT("?"),
						*Map->GetTileName()));
			}
			ClampVesselToLocalGround();
			return;
		}

		const FCosmQuadId CurrentTile = CosmSurfaceTiles::FindQuadForDir(
			RadialDir, CosmSurfaceTiles::DefaultLevel);
		const FString CurrentTileName = CosmSurfaceTiles::QuadName(CurrentTile);
		// Retile only near the ground and only after the vessel is clearly
		// outside the current 49 km tile (max in-tile radius is ~34.6 km).
		// A simple >24 km test caused an A/B/A retile loop exactly on the
		// tile boundary.
		if (AltitudeM < 30000.0
			&& LocalM.Size2D() > 36000.0
			&& Map->GetTileName() != CurrentTileName)
		{
			// The local patch is a tangent slice of one 49 km tile. When the
			// vessel crosses a tile boundary, re-anchor on the new tile so the
			// curvature and hydrology patch stay under it.
			UE_LOG(LogTemp, Display,
				TEXT("CosmSeamless: retile %s -> %s at local=(%.0f,%.0f) alt=%.1f km"),
				*Map->GetTileName(), *CurrentTileName,
				LocalM.X, LocalM.Y, AltitudeM / 1000.0);
			DestroyPatch();
		}
		else
		{
		const double GroundM = Map->GetGroundZLocal(LocalM.X, LocalM.Y);
		const double RootClearanceM = Vessel->GetGroundContactClearanceM();

		// Radial touchdown clamp. Using the tangent-plane LocalM.Z here was
		// wrong once the vessel had travelled tens of km from the tile center:
		// radial up and tile up diverge, so each frame's correction added a
		// lateral drift and re-triggered touchdown. Compare the true radial
		// altitude instead and snap along the current sub-point direction.
		const UPlanetDefinition* Def = Planet->GetPlanetDefinition();
		// GroundM is a local tangent-plane Z. At 15-20 km from the tile center
		// the sphere falls ~60-100 m below that plane, so comparing the radial
		// distance against (Surface + LocalBase + GroundM) put the vessel tens
		// of metres inside the hillside. Add the curvature drop to recover the
		// true radial ground radius.
		const double CurvatureDropM = Map->GetCurvatureDropM(LocalM.X, LocalM.Y);
		const double LocalGroundRadiusM = Info.SurfaceRadiusM
			+ Map->GetLocalBaseElevationM() + GroundM + CurvatureDropM;
		const double GroundRadiusM = LocalGroundRadiusM;
		const double AltitudeAboveGroundM = DistanceM - GroundRadiusM;
		Vessel->SetCameraGroundClearanceM(
			FMath::Max(AltitudeAboveGroundM, 0.0));

		// Same body-relative contact solver as the PQS path. The local tile
		// supplies the current ground radius; AVessel's spring/damper (fixed
		// substeps + static friction) owns the rest state. No per-frame world
		// teleport and no landed sleep.
		Vessel->SetGroundContact(Soi, GroundRadiusM, RootClearanceM);

		if (AltitudeAboveGroundM < RootClearanceM)
		{
			const double RadialSpeed = FVector::DotProduct(RelVelMps, RadialDir);
			const bool bUnderThrust = Vessel->GetThrottle() > 0.05;

			if (!bUnderThrust && RadialSpeed <= 0.5)
			{
				// One-time touchdown initialisation; the contact solver holds
				// the stack from here on.
				Vessel->SetBodyRelativeState(
					Soi, RadialDir * (GroundRadiusM + RootClearanceM),
					FVector::ZeroVector);
				Vessel->AlignToLaunchPad(RadialDir, Vessel->GetActorForwardVector());
				Vessel->SetLandedSleep(false);
				const double Now = World->GetTimeSeconds();
				if (!bSeamlessLanded || Now - LastTouchdownLogTime > 5.0)
				{
					bSeamlessLanded = true;
					SeamlessTouchdownDir = RadialDir;
					SeamlessTouchdownRadiusM = GroundRadiusM + RootClearanceM;
					LastTouchdownLogTime = Now;
					UGameInstance* GameInstance = World->GetGameInstance();
					UCosmSessionSubsystem* Session = GameInstance
						? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
					FCosmLandingSite TouchSite;
					if (Session && MakeLandingSiteForDirection(
						Planet, RadialDir, TouchSite))
					{
						Session->Landing = TouchSite;
					}
					UE_LOG(LogTemp, Display,
						TEXT("CosmTouchdown: tile landing in %s at %.1f m agl, speed %.0f m/s, tile=%s"),
						Def ? *Def->DisplayName.ToString() : TEXT("?"),
						AltitudeAboveGroundM, RelVelMps.Size(),
						*Map->GetTileName());
				}
			}
			else if (!bUnderThrust && RadialSpeed < -1.0
				&& AltitudeAboveGroundM < RootClearanceM - 1.0)
			{
				// Fast-descent guard only; at rest the spring is allowed to
				// settle instead of being snapped back every frame.
				Vessel->SetBodyRelativeState(
					Soi, RadialDir * (GroundRadiusM + RootClearanceM),
					RelVelMps);
			}
		}
		else if (AltitudeAboveGroundM > RootClearanceM + 35.0)
		{
			bSeamlessLanded = false;
			Vessel->SetLandedSleep(false);
		}

		ClampVesselToLocalGround();

		if (bSeamlessLanded && GEngine)
		{
			GEngine->AddOnScreenDebugMessage(
				29, 0.0f, FColor(120, 255, 160),
				FString::Printf(
					TEXT("TOUCHDOWN  %s  tile %s  press E/Enter for surface/EVA"),
					Def ? *Def->DisplayName.ToString() : TEXT("?"),
					*Map->GetTileName()));
		}

		// Hide the coarse whole-planet shell only once the local tile has
		// actually replaced PQS. While the tile is still hidden for prewarm,
		// the PQS/far-shell view must stay intact.
		if (bLocalTileActive && Planet->FarShell)
		{
			Planet->FarShell->SetVisibility(false, true);
		}

		// Keep the whole-planet shell hidden/visible state stable while the
		// detailed tile overlays it.
		Map->SetObserverMode(ECosmSurfaceObserverMode::Vessel);
		Map->SetStreamingFocus(Vessel);

		const double Now = World->GetTimeSeconds();
		if (Now - SeamlessMapLogTime > 5.0)
		{
			SeamlessMapLogTime = Now;
			const double SunDot = FVector::DotProduct(
				RadialDir, -Info.UniPosM.GetSafeNormal());

			// Cross-LOD consistency probe: sample the exact subpoint through
			// the PQS sampler and through the local patch. Heights are converted
			// to "above sea" by adding the local curvature drop.
			const UPlanetDefinition* ProbeDef = Planet->GetPlanetDefinition();
			const double PqsHeightM = Planet->GetHeightAtDirMeters(RadialDir);
			const double ProbeSeaLevelM = ProbeDef
				? ProbeDef->SeaLevelMeters : 0.0;
			const bool bPqsWater = ProbeDef && ProbeDef->bHasOcean
				&& PqsHeightM < ProbeSeaLevelM;
			// Both sides must be in the same above-sea frame: the local tile
			// stores elevation above sea level, while the sampler returns the
			// raw radius-relative height.
			const double PqsAboveSeaM = PqsHeightM - ProbeSeaLevelM;
			const double LocalGroundZ = Map->GetGroundZLocal(LocalM.X, LocalM.Y);
			const double LocalElevM = LocalGroundZ
				+ Map->GetCurvatureDropM(LocalM.X, LocalM.Y);
			const bool bLocalWater =
				Map->GetWaterSurfaceZLocal(LocalM.X, LocalM.Y)
				> Map->GetSurfaceHeightLocal(LocalM.X, LocalM.Y) + 0.5;
			UE_LOG(LogTemp, Display,
				TEXT("CosmSeamless: alt=%.2f km tile=%s local=(%.0f,%.0f,%.0f) ground=%.0f water=%.0f speed=%.0f sun=%.2f mode=%s | pqsH=%.1f pqsWater=%d localElev=%.1f localWater=%d base=%.0f dH=%.1f"),
				AltitudeM / 1000.0, *Map->GetTileName(),
				LocalM.X, LocalM.Y, LocalM.Z,
				GroundM, Map->GetWaterLevelM(),
				Vessel->GetUniverseVelMps().Size(), SunDot,
				*Map->GetObserverModeName(),
				PqsHeightM, bPqsWater ? 1 : 0,
				LocalElevM, bLocalWater ? 1 : 0,
				Map->GetLocalBaseElevationM(),
				LocalElevM - PqsAboveSeaM);
		}
		return;
		}
	}

	// Build the large tile at the current sub-point. The tile center (not the
	// vessel sub-point) is the map anchor, so ground and orbit share a tile.
	FCosmLandingSite Site;
	const FVector LandingDir = RelPosM / DistanceM;
	if (!MakeLandingSiteForDirection(Planet, LandingDir, Site))
	{
		return;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride =
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACosmLocalMapActor* Map = World->SpawnActor<ACosmLocalMapActor>(
		ACosmLocalMapActor::StaticClass(), FTransform::Identity, SpawnParams);
	if (!Map)
	{
		return;
	}

	Map->SetPlanetDefinition(Planet->GetPlanetDefinition());
	Map->SetTerrainSampler(Planet->GetSampler());
	Map->BuildMap(Site, FVector::ZeroVector, true, true);
	Map->SetObserverMode(ECosmSurfaceObserverMode::Vessel);
	Map->SetStreamingFocus(Vessel);
	// Prewarm hidden: PQS remains the visible surface until the 8 km handoff
	// gate confirms that the ring + 3x3 high chunks around the vessel exist.
	Map->SetSurfaceVisible(false);
	bLocalTileActive = false;
	if (UGameInstance* GameInstance = World->GetGameInstance())
	{
		if (UCosmSessionSubsystem* Session =
			GameInstance->GetSubsystem<UCosmSessionSubsystem>())
		{
			Session->Landing = Site;
		}
	}

	const FVector Up = Map->GetFrameCenterDirection();
	const FVector East = Map->GetLandingEast();
	const double LocalBaseM = Map->GetLocalBaseElevationM();
	const FVector PlanetWorldCm = Origin->ToWorldCm(Info.UniPosM);
	const FVector AnchorWorldCm = PlanetWorldCm
		+ Up * ((Info.SurfaceRadiusM + LocalBaseM) * 100.0);

	Map->SetActorLocation(AnchorWorldCm);
	Map->SetActorRotation(FRotationMatrix::MakeFromXZ(East, Up).Rotator());

	SeamlessSurfaceMap = Map;
	SeamlessSurfacePlanet = Planet;
	SeamlessMapLogTime = World->GetTimeSeconds() - 5.0;

	UE_LOG(LogTemp, Display,
		TEXT("CosmSeamless: prewarming hidden tile %s at %.1f km alt, size=%.1f km localBase=%.0f m"),
		*Map->GetTileName(), AltitudeM / 1000.0,
		Site.TileSizeM / 1000.0, LocalBaseM);
}

void ACosmPlayerController::ApplyCameraInputMode()
{
	if (bSurfaceWorld || bMapMode)
	{
		return;
	}

	bEvaCameraMode = EffectiveCameraMode == ECosmCameraViewMode::Free
		|| EffectiveCameraMode == ECosmCameraViewMode::Orbital
		|| EffectiveCameraMode == ECosmCameraViewMode::Chase;
	UE_LOG(LogTemp, Display, TEXT("CosmCam: apply mode=%d eva=%d"),
		static_cast<int32>(EffectiveCameraMode), bEvaCameraMode ? 1 : 0);
	bSurfaceLookActive = false;
	bLookMouseValid = false;

	// Cursor is always visible; look is explicit (hold LMB). GameAndUI keeps
	// the control panel clickable while flight axes still reach the pawn.
	bShowMouseCursor = true;
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	if (GEngine && GEngine->GameViewport)
	{
		InputMode.SetWidgetToFocus(GEngine->GameViewport->GetGameViewportWidget());
	}
	SetInputMode(InputMode);
	// Keep the cursor but collapse the big panel by default. The CONTROLS
	// button reopens it; leaving it expanded made Slate eat W/S throttle keys.
	SetVirtualControlPanelOpen(false);

	if (GEngine)
	{
		const TCHAR* Label = EffectiveCameraMode == ECosmCameraViewMode::Free
			? TEXT("FREE (surface-down)")
			: (EffectiveCameraMode == ECosmCameraViewMode::Orbital
				? TEXT("ORBITAL (north-up)")
				: (EffectiveCameraMode == ECosmCameraViewMode::Chase
					? TEXT("CHASE") : TEXT("AUTO")));
		GEngine->AddOnScreenDebugMessage(-1, 3.0f, FColor(170, 220, 255),
			FString::Printf(TEXT("Camera: %s - hold %s to look, V to cycle"),
				Label, bUseLeftMouseLook ? TEXT("LMB") : TEXT("RMB")));
	}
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
	if (!Def || !Def->Atmosphere.bHasAtmosphere)
	{
		return;
	}

	// Atmosphere LUT rebuilds are not free; update at ~1 Hz or every 800 m.
	const double Now = World->GetTimeSeconds();
	if (Now - LastAtmosphereUpdateTime < 1.0
		&& FMath::Abs(AltitudeM - LastAtmosphereAltitudeM) < 800.0)
	{
		return;
	}
	LastAtmosphereUpdateTime = Now;
	LastAtmosphereAltitudeM = AltitudeM;

	const double AtmoTopM = FMath::Max(Def->Atmosphere.TopAltitudeMeters, 1000.0);
	const double H = FMath::Clamp(AltitudeM / AtmoTopM, 0.0, 1.0);
	auto Smooth = [](double A, double B, double X)
	{
		const double T = FMath::Clamp((X - A) / FMath::Max(B - A, 1.0e-6), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	};
	// Three artistic regimes: a blue sky with a warm dust/sunset tint near the
	// ground, thinner upper air, and a bright, very thin limb at near-orbit
	// altitude. Keep the ground Rayleigh mostly blue: replacing it with the
	// warm tint made every ground-to-space view ray mix orange + blue into a
	// mauve band. A 30% warm add still gives the surface a dusty cast.
	const double GroundW = 1.0 - Smooth(0.25, 0.55, H);
	const double OrbitW = Smooth(0.55, 0.92, H);
	const double UpperW = FMath::Clamp(1.0 - GroundW - OrbitW, 0.0, 1.0);
	auto Blend = [GroundW, UpperW, OrbitW](double G, double U, double O)
	{
		return G * GroundW + U * UpperW + O * OrbitW;
	};

	// Scattering coefficients are per-km, and the profile colors above are
	// already large (0.2-0.4). A scale near 1 made the first 30 km optically
	// opaque: distant terrain and the ocean sphere were washed into the
	// orange-Mie/blue-Rayleigh mix that reads as purple. Keep the surface
	// column thin enough to see through while preserving a dense limb.
	const double RayleighScale = Blend(0.16, 0.32, 0.32);
	const double MieScale = Blend(0.02, 0.01, 0.005);
	const double MieAbsorptionScale = Blend(0.005, 0.004, 0.002);
	const double MultiScattering = Blend(0.90, 1.15, 1.30);
	const double OtherAbsorptionScale = Blend(0.002, 0.001, 0.0005);

	const FLinearColor Tint = Def->Atmosphere.TintColor;
	const FLinearColor Blue(0.055f, 0.16f, 0.42f, 1.0f);
	const float WarmMix = 0.0f;
	FLinearColor Rayleigh = FMath::Lerp(Blue, Tint, WarmMix);
	FLinearColor Mie = FMath::Lerp(
		Blue * 0.10f, Tint * 0.55f, WarmMix);
	// Only a light neutral blend at the regime seams; heavy desaturation of a
	// blue+warm mix still reads as lavender.
	const float MidMix = 1.0f - FMath::Abs(WarmMix * 2.0f - 1.0f);
	const float RayL = Rayleigh.GetLuminance();
	const float MieL = Mie.GetLuminance();
	Rayleigh = FMath::Lerp(Rayleigh, FLinearColor(RayL, RayL, RayL, 1.0f),
		MidMix * 0.15f);
	Mie = FMath::Lerp(Mie, FLinearColor(MieL, MieL, MieL, 1.0f),
		MidMix * 0.15f);

	FLinearColor Albedo = Def->bHasOcean ? Def->OceanColor : Def->RockColor;
	if (Def->Biomes.Num() > 0)
	{
		Albedo = FMath::Lerp(Albedo, Def->Biomes.Last()->TerrainTint, 0.45f);
	}
	Albedo *= 0.72f;
	Albedo.A = 1.0f;

	bool bUpdatedAtmosphere = false;
	for (TActorIterator<ASkyAtmosphere> It(World); It; ++It)
	{
		if (!It->ActorHasTag(TEXT("CosmOwned")))
		{
			continue;
		}
		// Each planet owns its atmosphere. Only reshape the shell of the
		// planet we are actually near; otherwise approaching Ceria would
		// repaint Foundry-1's atmosphere with Ceria's parameters.
		if (It->GetAttachParentActor() != Planet)
		{
			continue;
		}
		if (USkyAtmosphereComponent* Atmo = It->GetComponent())
		{
			Atmo->SetRayleighScatteringScale(
				static_cast<float>(RayleighScale));
			Atmo->SetRayleighScattering(Rayleigh);
			Atmo->SetRayleighExponentialDistribution(
				static_cast<float>(Blend(8.0, 8.0, 10.0)));
			Atmo->SetMieScatteringScale(static_cast<float>(MieScale));
			Atmo->SetMieScattering(Mie);
			Atmo->SetMieAbsorptionScale(
				static_cast<float>(MieAbsorptionScale));
			Atmo->SetMieAbsorption(Mie * 0.22f);
			Atmo->SetMieAnisotropy(
				static_cast<float>(Blend(0.80, 0.68, 0.55)));
			Atmo->SetMieExponentialDistribution(
				static_cast<float>(Blend(1.2, 1.2, 1.6)));
			Atmo->SetMultiScatteringFactor(
				static_cast<float>(MultiScattering));
			Atmo->SetOtherAbsorptionScale(
				static_cast<float>(OtherAbsorptionScale));
			Atmo->SetGroundAlbedo(Albedo.ToFColor(false));
			Atmo->SetSkyLuminanceFactor(FLinearColor(
				static_cast<float>(Blend(0.92, 0.62, 0.36)),
				static_cast<float>(Blend(0.92, 0.66, 0.42)),
				static_cast<float>(Blend(0.92, 0.78, 0.62)),
				1.0f));
			bUpdatedAtmosphere = true;
		}
	}

	// Ground gets a warm, bright sky bounce; orbit gets a dark, crisp
	// starfield with only the atmospheric limb left visible.
	for (TActorIterator<ASkyLight> It(World); It; ++It)
	{
		if (!It->ActorHasTag(TEXT("CosmOwned")))
		{
			continue;
		}
		// The captured skylight belongs to the home world's atmosphere.
		if (It->GetAttachParentActor() != Planet)
		{
			continue;
		}
		if (USkyLightComponent* Sky = It->GetLightComponent())
		{
			Sky->SetIntensity(static_cast<float>(
				Blend(0.35, 0.16, 0.01)));
			// Recapturing a real-time sky every frame double-buffers the ambient
			// cubemap and reads as a whole-terrain brightness flicker. The
			// movable SkyAtmosphere already updates capture continuously; only
			// nudge legacy static captures when the altitude regime changes.
			if (!Sky->bRealTimeCapture
				&& FMath::Abs(H - LastSkyRecaptureHeight) > 0.15)
			{
				LastSkyRecaptureHeight = H;
				Sky->RecaptureSky();
			}
		}
	}

	// Extra night-side exposure. The HUD starfield is drawn after tone
	// mapping, so dimming the 3D scene does not dim the stars; it only makes
	// the night terrain read as night instead of a dim daytime scene.
	double NightBias = 0.0;
	if (Planet && AltitudeM < AtmoTopM * 2.0)
	{
		if (UCosmOriginSubsystem* Origin =
			World->GetSubsystem<UCosmOriginSubsystem>())
		{
			if (UCosmOrbitSubsystem* Orbit =
				World->GetSubsystem<UCosmOrbitSubsystem>())
			{
				if (APawn* ControlledPawn = GetPawn())
				{
					const FVector CamUniM =
						Origin->ToUniverseM(ControlledPawn->GetActorLocation());
					const FVector PlanetUniM =
						Planet->GetUniversePosMeters();
					FVector StarUniM;
					if (Orbit->GetBodyPosition(
						Orbit->GetRootBodyHandle(), StarUniM))
					{
						const FVector Up =
							(CamUniM - PlanetUniM).GetSafeNormal();
						const FVector ToStar =
							(StarUniM - PlanetUniM).GetSafeNormal();
						const double SunElev =
							FVector::DotProduct(Up, ToStar);
						const double NightT = FMath::Clamp(
							(0.05 - SunElev) / 0.20, 0.0, 1.0);
						NightBias = -2.0 * NightT;
					}
				}
			}
		}
	}

	for (TActorIterator<APostProcessVolume> It(World); It; ++It)
	{
		if (!It->ActorHasTag(TEXT("CosmOwned")) || !It->bUnbound)
		{
			continue;
		}
		FPostProcessSettings& S = It->Settings;
		S.bOverride_AutoExposureBias = true;
		// Exposure is locked (min == max); this altitude-driven bias is the
		// only adaptation left. Ground is much brighter than orbit under the
		// same EV, so it gets several stops less exposure.
		S.AutoExposureBias = static_cast<float>(
			Blend(-2.6, -1.8, -0.95) + NightBias);
		S.bOverride_BloomIntensity = true;
		S.BloomIntensity = static_cast<float>(Blend(0.16, 0.09, 0.035));
		S.bOverride_ColorSaturation = true;
		const float Sat = static_cast<float>(Blend(1.12, 1.05, 1.02));
		S.ColorSaturation = FVector4(Sat, Sat, Sat, 1.0f);
	}

	if (bUpdatedAtmosphere)
	{
		UE_LOG(LogTemp, Verbose,
			TEXT("CosmAtmo: alt=%.1f km H=%.2f G=%.2f U=%.2f O=%.2f R=%.2f M=%.2f"),
			AltitudeM / 1000.0, H, GroundW, UpperW, OrbitW,
			RayleighScale, MieScale);
	}
}

void ACosmPlayerController::RefreshCameraMode(
	const AVessel& Vessel, const FCosmBodyInfo& Info, double AltitudeM)
{
	if (bSurfaceWorld || bMapMode)
	{
		return;
	}

	bool bClosedOrbit = false;
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (Time && Info.GM > 0.0 && Info.bHasSurface)
	{
		const FVector RelPos = Vessel.GetUniversePosMeters() - Info.UniPosM;
		FOrbitalElements Elements;
		if (CosmKepler::StateToElements(
			RelPos, Vessel.GetUniverseVelMps(), Info.GM,
			Time->GetUniverseTime(), Elements)
			&& Elements.Eccentricity < 1.0
			&& Elements.SemiMajorAxisM > 0.0)
		{
			const double PeAltitudeM = Elements.SemiMajorAxisM
				* (1.0 - Elements.Eccentricity) - Info.SurfaceRadiusM;
			bClosedOrbit = PeAltitudeM > Info.AtmosphereTopM + 5000.0;
		}
	}
	bLastClosedOrbit = bClosedOrbit;
	const bool bLow = AltitudeM < Info.AtmosphereTopM + 5000.0;
	bLastLowCamera = bLow;

	ECosmCameraViewMode Want = EffectiveCameraMode;
	if (RequestedCameraMode == ECosmCameraViewMode::Auto)
	{
		Want = (bClosedOrbit && !bLow)
			? ECosmCameraViewMode::Orbital : ECosmCameraViewMode::Free;
	}
	else
	{
		Want = RequestedCameraMode;
	}

	if (Want != EffectiveCameraMode)
	{
		EffectiveCameraMode = Want;
		bCameraAnchorValid = false;
		ApplyCameraInputMode();
	}
}

void ACosmPlayerController::CycleCameraViewMode()
{
	if (bSurfaceWorld || bMapMode || !Cast<AVessel>(GetPawn()))
	{
		return;
	}

	switch (RequestedCameraMode)
	{
	case ECosmCameraViewMode::Auto:
		RequestedCameraMode = ECosmCameraViewMode::Free;
		break;
	case ECosmCameraViewMode::Free:
		RequestedCameraMode = ECosmCameraViewMode::Orbital;
		break;
	case ECosmCameraViewMode::Orbital:
		RequestedCameraMode = ECosmCameraViewMode::Chase;
		break;
	default:
		RequestedCameraMode = ECosmCameraViewMode::Auto;
		break;
	}

	if (RequestedCameraMode == ECosmCameraViewMode::Auto)
	{
		EffectiveCameraMode = (bLastClosedOrbit && !bLastLowCamera)
			? ECosmCameraViewMode::Orbital : ECosmCameraViewMode::Free;
	}
	else
	{
		EffectiveCameraMode = RequestedCameraMode;
	}
	bCameraAnchorValid = false;
	ApplyCameraInputMode();
}

void ACosmPlayerController::AimAnchoredCameraAt(const FVector& TargetWorld)
{
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Vessel || !Orbit)
	{
		return;
	}
	FCosmBodyInfo Info;
	const FCosmBodyHandle Soi =
		Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface)
	{
		return;
	}
	const FVector Rel =
		Vessel->GetUniversePosMeters() - Info.UniPosM;
	const double Dist = Rel.Size();
	if (Dist < 1.0)
	{
		return;
	}
	const FVector SurfaceUp = Rel / Dist;
	FVector AnchorUp = SurfaceUp;
	if (EffectiveCameraMode == ECosmCameraViewMode::Orbital)
	{
		AnchorUp = FVector::UpVector;
		if (FMath::Abs(FVector::DotProduct(AnchorUp, SurfaceUp)) > 0.995)
		{
			AnchorUp = FVector::CrossProduct(
				SurfaceUp, FVector::RightVector).GetSafeNormal();
			if (AnchorUp.IsNearlyZero())
			{
				AnchorUp = FVector::ForwardVector;
			}
		}
	}
	const FVector Ref = FMath::Abs(AnchorUp.Z) > 0.9
		? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
	FVector East = FVector::CrossProduct(Ref, AnchorUp).GetSafeNormal();
	if (East.IsNearlyZero())
	{
		East = FVector::CrossProduct(
			FVector::ForwardVector, AnchorUp).GetSafeNormal();
	}
	const FVector North = FVector::CrossProduct(AnchorUp, East).GetSafeNormal();
	const FVector ToTarget = (TargetWorld
		- Vessel->GetActorLocation()).GetSafeNormal();
	if (ToTarget.IsNearlyZero())
	{
		return;
	}
	CameraYawDeg = FMath::RadiansToDegrees(FMath::Atan2(
		FVector::DotProduct(ToTarget, North),
		FVector::DotProduct(ToTarget, East)));
	CameraPitchDeg = FMath::Clamp(
		FMath::RadiansToDegrees(FMath::Asin(
			FVector::DotProduct(ToTarget, AnchorUp))),
		-80.0, 70.0);
	bCameraAnchorValid = true;
}

void ACosmPlayerController::UpdateAnchoredCamera(float DeltaSeconds)
{
	(void)DeltaSeconds;
	if (!bEvaCameraMode || bSurfaceWorld || bMapMode)
	{
		return;
	}
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Vessel || !Orbit)
	{
		return;
	}

	FCosmBodyInfo Info;
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface)
	{
		return;
	}
	const FVector Rel = Vessel->GetUniversePosMeters() - Info.UniPosM;
	const double Dist = Rel.Size();
	if (Dist < 1.0)
	{
		return;
	}
	const FVector SurfaceUp = Rel / Dist;

	FVector AnchorUp = SurfaceUp;
	if (EffectiveCameraMode == ECosmCameraViewMode::Orbital)
	{
		AnchorUp = FVector::UpVector;   // celestial north = map up
		if (FMath::Abs(FVector::DotProduct(AnchorUp, SurfaceUp)) > 0.995)
		{
			// Over a pole the celestial axis collapses into the view axis.
			// Fall back to a stable tangent so yaw remains well-defined.
			AnchorUp = FVector::CrossProduct(
				SurfaceUp, FVector::RightVector).GetSafeNormal();
			if (AnchorUp.IsNearlyZero())
			{
				AnchorUp = FVector::ForwardVector;
			}
		}
	}

	const FVector Ref = FMath::Abs(AnchorUp.Z) > 0.9
		? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
	FVector East = FVector::CrossProduct(Ref, AnchorUp).GetSafeNormal();
	if (East.IsNearlyZero())
	{
		East = FVector::CrossProduct(FVector::ForwardVector, AnchorUp).GetSafeNormal();
	}
	const FVector North = FVector::CrossProduct(AnchorUp, East).GetSafeNormal();

	if (!bCameraAnchorValid)
	{
		FVector Forward0 = Vessel->GetControlRotation().Vector();
		Forward0 = (Forward0 - AnchorUp * FVector::DotProduct(Forward0, AnchorUp))
			.GetSafeNormal();
		if (Forward0.IsNearlyZero())
		{
			Forward0 = Vessel->GetUniverseVelMps();
			Forward0 = (Forward0 - AnchorUp * FVector::DotProduct(Forward0, AnchorUp))
				.GetSafeNormal();
		}
		if (Forward0.IsNearlyZero())
		{
			Forward0 = East;
		}
		CameraYawDeg = FMath::RadiansToDegrees(
			FMath::Atan2(
				FVector::DotProduct(Forward0, North),
				FVector::DotProduct(Forward0, East)));
		CameraPitchDeg = bCosmLookDown ? -86.0 : -15.0;
		bCameraAnchorValid = true;
	}

	const double Yaw = FMath::DegreesToRadians(CameraYawDeg);
	const double Pitch = FMath::DegreesToRadians(CameraPitchDeg);
	FVector Forward = East * FMath::Cos(Yaw) + North * FMath::Sin(Yaw);
	FVector ViewDir = (Forward * FMath::Cos(Pitch)
		+ AnchorUp * FMath::Sin(Pitch)).GetSafeNormal();
	FRotator ViewRot = FRotationMatrix::MakeFromXZ(ViewDir, AnchorUp).Rotator();
	if (AController* VesselController = Vessel->GetController())
	{
		VesselController->SetControlRotation(ViewRot);
	}
	else
	{
		SetControlRotation(ViewRot);
	}
	Vessel->SetAnchoredCameraRotation(ViewRot);

	static double LastCamLogTime = -100.0;
	if (World && World->GetTimeSeconds() - LastCamLogTime > 0.5)
	{
		LastCamLogTime = World->GetTimeSeconds();
		UE_LOG(LogTemp, Display,
			TEXT("CosmCam: mode=%d yaw=%.1f pitch=%.1f up=(%.2f,%.2f,%.2f)"),
			static_cast<int32>(EffectiveCameraMode), CameraYawDeg, CameraPitchDeg,
			ViewRot.Vector().X, ViewRot.Vector().Y, ViewRot.Vector().Z);
	}
}

void ACosmPlayerController::UpdateAtmosphericEntry(float DeltaSeconds)
{
	(void)DeltaSeconds;
	if (bSurfaceWorld || bMapMode || bEvaMode)
	{
		return;
	}

	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		bEntryHandoffArmed = false;
		return;
	}

	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit)
	{
		return;
	}

	const FVector UniPosM = Vessel->GetUniversePosMeters();
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(UniPosM);
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface)
	{
		return;
	}
	const double DistanceM = FVector::Dist(UniPosM, Info.UniPosM);
	const double AltitudeM = DistanceM - Info.SurfaceRadiusM;
	const double ArmingAltitudeM =
		(bEnableSeamlessSurfacePatch && SeamlessSurfaceMap.IsValid())
			? 80000.0 : 120000.0;
	const FVector RadialDir = DistanceM > 1.0
		? (UniPosM - Info.UniPosM) / DistanceM : FVector(0.0, 0.0, 1.0);
	const double RadialSpeedMps = FVector::DotProduct(
		Vessel->GetUniverseVelMps(), RadialDir);
	if (AltitudeM > ArmingAltitudeM)
	{
		bEntryHandoffArmed = true;
	}
	else if (!bEntryHandoffArmed && RadialSpeedMps < -5.0)
	{
		// A vessel that is already below the arming altitude but clearly
		// descending (for example after a dev drop or a suborbital lob) is
		// entering too; do not require it to have climbed above 120 km first.
		bEntryHandoffArmed = true;
	}
	if (!bEntryHandoffArmed || bEntryHandoffIssued)
	{
		return;
	}
	// Single-world descent: while the detailed tile OR the home-world PQS is
	// active, keep the vessel in the space world all the way to the ground.
	// The 0-20 km segment is handled by the terrain clamp below, so there is no
	// mid-air level swap.
	if (bEnableSeamlessSurfacePatch
		&& (SeamlessSurfaceMap.IsValid() || bPqsEntryActive))
	{
		return;
	}
	// Fallback for sessions where the detailed tile could not be spawned.
	const double EntryThresholdM = 20000.0;
	if (AltitudeM > EntryThresholdM)
	{
		return;
	}
	IssueEntryHandoff();
}

void ACosmPlayerController::DrawSurfaceSiteMarker()
{
	UWorld* World = GetWorld();
	if (!World || bSurfaceWorld || bMapMode || bEvaMode || !GEngine)
	{
		return;
	}
	AVessel* Vessel = Cast<AVessel>(GetPawn());
	if (!Vessel)
	{
		return;
	}
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UGameInstance* GameInstance = World->GetGameInstance();
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	if (!Orbit || !Origin || !Session || !Session->Landing.bValid)
	{
		return;
	}

	const FVector UniPosM = Vessel->GetUniversePosMeters();
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(UniPosM);
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface)
	{
		return;
	}
	if (Info.Name.ToString() != Session->Landing.PlanetName)
	{
		return;
	}
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Soi);
	UPlanetDefinition* Definition = Planet ? Planet->GetPlanetDefinition() : nullptr;
	if (!Planet || !Definition)
	{
		return;
	}

	const double DistanceM = FVector::Dist(UniPosM, Info.UniPosM);
	const double AltitudeM = DistanceM - Info.SurfaceRadiusM;
	if (AltitudeM > 1000000.0 || AltitudeM < 0.0)
	{
		return;
	}

	const FCosmLandingSite& Site = Session->Landing;
	const FVector SiteDir = Site.Direction.GetSafeNormal();
	const FString HexCellName = Planet->GetSurfaceMap()
		? Planet->GetSurfaceMap()->FindHexCellNameAtDir(SiteDir)
		: FString();
	const double SiteHeightM = FMath::Max(
		Planet->GetHeightAtDirMeters(SiteDir), Definition->SeaLevelMeters);
	const FVector SiteUniM = Info.UniPosM
		+ SiteDir * (Info.SurfaceRadiusM + SiteHeightM);
	const FVector SiteWorldCm = Origin->ToWorldCm(SiteUniM);
	const FVector Up = SiteDir;
	const double MarkerRadiusCm = FMath::Max(
		Site.TileSizeM > 0.0 ? Site.TileSizeM * 0.05 : 5000.0, 2000.0) * 100.0;

	// Known ground site beacon: a small ring + a short vertical mast. Scale the
	// debug line thickness with altitude: 100 m thick lines are useful from
	// orbit, but near the ground the camera sits inside the marker and the
	// screen turns solid cyan. Below 15 km the HUD text is enough.
	const bool bDrawWorldMarker = AltitudeM > 50000.0;
	const float MarkerThickness = static_cast<float>(
		FMath::Clamp(AltitudeM * 0.02, 20.0, 4000.0));
	if (bDrawWorldMarker)
	{
		if (AltitudeM > 2000.0)
		{
			DrawDebugSphere(World, SiteWorldCm, MarkerRadiusCm, 24,
				FColor(40, 240, 255), false, 0.0f, 0, MarkerThickness);
		}
		DrawDebugLine(World, SiteWorldCm, SiteWorldCm + Up * 300000.0,
			FColor(40, 240, 255), false, 0.0f, 0, MarkerThickness);
	}

	// Global large-tile boundary, drawn on the actual sphere. This is the same
	// tile ID the ground HUD shows, so the orbit view is mappable.
	if (bDrawWorldMarker && Site.TileLevel > 0 && Site.TileSizeM > 0.0)
	{
		const uint8 Face = static_cast<uint8>(FMath::Clamp(Site.TileFace, 0, 5));
		const int32 Level = FMath::Clamp(Site.TileLevel, 0, 24);
		const uint32 Side = 1u << Level;
		const uint32 X = static_cast<uint32>(FMath::Clamp(Site.TileX, 0, static_cast<int32>(Side) - 1));
		const uint32 Y = static_cast<uint32>(FMath::Clamp(Site.TileY, 0, static_cast<int32>(Side) - 1));
		const double U0 = static_cast<double>(X) / Side;
		const double U1 = static_cast<double>(X + 1) / Side;
		const double V0 = static_cast<double>(Y) / Side;
		const double V1 = static_cast<double>(Y + 1) / Side;

		auto CornerWorld = [&](double U, double V)
		{
			const FVector Dir = CosmQuadDir(Face, U, V);
			const double Height = FMath::Max(
				Planet->GetHeightAtDirMeters(Dir), Definition->SeaLevelMeters);
			return Origin->ToWorldCm(
				Info.UniPosM + Dir * (Info.SurfaceRadiusM + Height));
		};
		const FVector C00 = CornerWorld(U0, V0);
		const FVector C10 = CornerWorld(U1, V0);
		const FVector C11 = CornerWorld(U1, V1);
		const FVector C01 = CornerWorld(U0, V1);
		const FColor TileColor(80, 180, 255);
		DrawDebugLine(World, C00, C10, TileColor, false, 0.0f, 0, MarkerThickness);
		DrawDebugLine(World, C10, C11, TileColor, false, 0.0f, 0, MarkerThickness);
		DrawDebugLine(World, C11, C01, TileColor, false, 0.0f, 0, MarkerThickness);
		DrawDebugLine(World, C01, C00, TileColor, false, 0.0f, 0, MarkerThickness);

		FCosmQuadId Quad(Face, static_cast<uint8>(Level), X, Y);
		const FString Label = FString::Printf(TEXT("%s  %s  %s"),
			*Site.PlanetName, *CosmSurfaceTiles::QuadName(Quad),
			*HexCellName);
		DrawDebugString(World, SiteWorldCm + Up * 1000000.0,
			Label, nullptr, FColor::White, 0.0f, true, 2.0f);
	}

	GEngine->AddOnScreenDebugMessage(
		9, 0.0f, FColor(90, 220, 255),
		FString::Printf(
			TEXT("SITE %s  tile %s  hex %s  dist %.0f km  ground %.0f m  alt %.0f km"),
			*Site.PlanetName, *Site.TileName, *HexCellName,
			FVector::Dist(UniPosM, SiteUniM) / 1000.0,
			SiteHeightM, AltitudeM / 1000.0));
}


void ACosmPlayerController::IssueEntryHandoff()
{
	if (bEntryHandoffIssued)
	{
		return;
	}

	AVessel* Vessel = Cast<AVessel>(GetPawn());
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Vessel || !Orbit)
	{
		CosmShowMessage(TEXT("Entry handoff needs a possessed vessel in space"), FColor::Orange);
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
			FString::Printf(TEXT("Entry handoff requires 0-100 km altitude (current %.1f km)"),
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

	FCosmFlightHandoff Snapshot;
	Snapshot.Mode = ECosmHandoffMode::EntryToSurface;
	Snapshot.Frame = ECosmHandoffFrame::BodyCentredInertial;
	Snapshot.VesselId = Vessel->GetPersistentId();
	Snapshot.BodyName = Info.Name;
	Snapshot.EpochSec = EpochSec;
	Snapshot.Direction = Dir;
	Snapshot.AltitudeM = AltitudeM;
	Snapshot.DatumAltitudeM = AltitudeM;
	Snapshot.BodyPositionM = RelPosM;
	Snapshot.BodyVelocityMps = BodyRelVelocity;
	Snapshot.BodyAttitude = Vessel->GetActorQuat();
	Snapshot.VerticalSpeedMps = BodyRelVelocity | Dir;
	Snapshot.FuelKg = Vessel->GetFuelKg();
	Snapshot.bHasStageFuel = true;
	Snapshot.StageFuelKg = Vessel->GetStageFuelKgArray();
	Snapshot.Stage = Vessel->GetCurrentStage();
	Session->BeginFlightHandoff(Snapshot, Site, Vessel->GetVesselDefinition());
	bEntryHandoffIssued = true;

	UE_LOG(LogTemp, Display,
		TEXT("CosmEntry: handing off %s at %.1f km datum (t=%.3f s), stage=%d fuel=%.1f kg, v=%s m/s"),
		*Snapshot.BodyName.ToString(), Snapshot.DatumAltitudeM / 1000.0,
		Snapshot.EpochSec, Snapshot.Stage, Snapshot.FuelKg, *Snapshot.BodyVelocityMps.ToString());

	UGameplayStatics::OpenLevel(this, FName(CosmSurface::TransitionLevel));
}

bool ACosmPlayerController::IsSlateTextInputFocused() const
{
	const TSharedPtr<SWidget> Focused =
		FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (!Focused.IsValid())
	{
		return false;
	}
	const FName Type = Focused->GetType();
	return Type == FName(TEXT("SConsoleInputBox"))
		|| Type == FName(TEXT("SEditableText"))
		|| Type == FName(TEXT("SEditableTextBox"))
		|| Type == FName(TEXT("SMultiLineEditableText"))
		|| Type == FName(TEXT("SMultiLineEditableTextBox"));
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
		|| IsArchWindowPointerOver())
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
	UE_LOG(LogTemp, Display, TEXT("CosmLook: %s released yaw=%.1f pitch=%.1f eva=%d mode=%d"),
		bUseLeftMouseLook ? TEXT("LMB") : TEXT("RMB"),
		CameraYawDeg, CameraPitchDeg, bEvaCameraMode ? 1 : 0,
		static_cast<int32>(EffectiveCameraMode));
}

void ACosmPlayerController::OnBoardRocket()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnBoardRocket"), TEXT("Surface"));
	if (bMapMode)
	{
		// R is also MapRefit in the orbit map; do not also emit the boarding
		// warning on every map refit.
		return;
	}
	if (!bSurfaceWorld)
	{
		CosmShowMessage(TEXT("Rocket boarding is only available on the surface"), FColor::Orange);
		return;
	}

	if (Cast<ACosmSurfaceRocket>(GetPawn()))
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	ACosmSurfaceRocket* Best = nullptr;
	double BestDistSq = TNumericLimits<double>::Max();
	const FVector MyLocation = GetPawn() ? GetPawn()->GetActorLocation() : FVector::ZeroVector;
	for (TActorIterator<ACosmSurfaceRocket> It(World); It; ++It)
	{
		ACosmSurfaceRocket* Candidate = *It;
		if (!Candidate)
		{
			continue;
		}
		const double DistSq = FVector::DistSquared(
			Candidate->GetActorLocation(), MyLocation);
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			Best = Candidate;
		}
	}
	if (Best)
	{
		Possess(Best);
		Best->NotifyPossessed();
	}
	else
	{
		// The command may run before the surface setup has spawned the pad
		// rocket; retry from Tick instead of failing the board request.
		bPendingBoardRocket = true;
		CosmShowMessage(TEXT("Waiting for the surface rocket..."), FColor::Orange);
	}
}

void ACosmPlayerController::CosmRocket()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmRocket"), TEXT("Debug"));
	OnBoardRocket();
}

void ACosmPlayerController::CosmLaunch()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmLaunch"), TEXT("Debug"));
	ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn());
	if (!Rocket)
	{
		CosmShowMessage(TEXT("Board the surface rocket first (R / CosmRocket)"), FColor::Orange);
		return;
	}
	Rocket->SetThrottleFull();
	CosmShowMessage(TEXT("Full throttle"), FColor::Green);
}

void ACosmPlayerController::CosmRocketAlt(float AltitudeKm)
{
	ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn());
	if (!Rocket)
	{
		CosmShowMessage(TEXT("Board the surface rocket first (R / CosmRocket)"), FColor::Orange);
		return;
	}
	Rocket->SetTestAltitude(
		FMath::Clamp(static_cast<double>(AltitudeKm), 0.0, 100.0) * 1000.0);
	CosmShowMessage(
		FString::Printf(TEXT("Surface rocket set to %.1f km AGL"), AltitudeKm),
		FColor::Green);
}

void ACosmPlayerController::CosmInfiniteFuel()
{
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
	COSM_ARCH_SCOPE_CAT(TEXT("CosmEntry"), TEXT("Debug"));
	IssueEntryHandoff();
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

	if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
	{
		Rocket->ApplyVabConfig(VabConfig);
		CosmShowMessage(TEXT("VAB design applied to the launch vehicle"), FColor::Green);
	}
	else if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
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
	COSM_ARCH_SCOPE_CAT(TEXT("CosmReentryTest"), TEXT("Debug"));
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
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface || Info.GM <= 0.0)
	{
		CosmShowMessage(TEXT("No surface body in this SOI"), FColor::Orange);
		return;
	}
	const FVector Rel = Vessel->GetUniversePosMeters() - Info.UniPosM;
	const FVector Dir = Rel.GetSafeNormal();
	const double R = Info.SurfaceRadiusM + FMath::Max(AltitudeKm, 0.5f) * 1000.0;
	const FVector Pos = Info.UniPosM + Dir * R;
	FVector Tangent = FVector::CrossProduct(Dir, FVector(0.0, 0.0, 1.0));
	if (Tangent.SizeSquared() < 1.0)
	{
		Tangent = FVector::CrossProduct(Dir, FVector(1.0, 0.0, 0.0));
	}
	Tangent = Tangent.GetSafeNormal();
	const double VCirc = FMath::Sqrt(Info.GM / R);
	const FVector Vel = Tangent * (0.90 * VCirc) - Dir * 35.0;
	Vessel->SetUniverseState(Pos, Vel);
	bEntryHandoffArmed = true;
	CosmShowMessage(
		FString::Printf(TEXT("Reentry test at %.0f km: speed %.0f m/s (%.0f%% circular)"),
			AltitudeKm, Vel.Size(), 90.0),
		FColor(255, 190, 80));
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
				bCameraAnchorValid = false;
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
				bCameraAnchorValid = false;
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
	if (AVessel* Vessel = GetFlightVessel())
	{
		GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->CancelAutoTransfer(*Vessel);
	}
}

void ACosmPlayerController::StartAutoTransferTo(const FCosmBodyHandle& Target)
{
	AVessel* Vessel = GetFlightVessel();
	if (bSurfaceWorld || bEvaMode || bVabMode || !Vessel)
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

void ACosmPlayerController::MissionMoonTransfer()
{
	COSM_ARCH_SCOPE_CAT(TEXT("MissionMoonTransfer"), TEXT("Mission"));
	if (bSurfaceWorld)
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
	COSM_ARCH_SCOPE_CAT(TEXT("MissionCaptureCurrent"), TEXT("Mission"));
	if (bSurfaceWorld)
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
	COSM_ARCH_SCOPE_CAT(TEXT("MissionReturnHome"), TEXT("Mission"));
	if (bSurfaceWorld)
	{
		CosmShowMessage(
			TEXT("Launch from the moon first: [3] is the return transfer"),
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

	FCosmBodyInfo Moon;
	FCosmBodyInfo Earth;
	bool bFoundMoon = false;
	bool bFoundEarth = false;
	TArray<FCosmBodyInfo> All;
	Orbit->GetAllBodies(All);
	for (const FCosmBodyInfo& Body : All)
	{
		if (Body.Name.ToString().Equals(TEXT("Dustmoon"), ESearchCase::IgnoreCase))
		{
			Moon = Body;
			bFoundMoon = true;
		}
		else if (Body.Name.ToString().Equals(
			TEXT("Foundry-1"), ESearchCase::IgnoreCase))
		{
			Earth = Body;
			bFoundEarth = true;
		}
	}
	if (!bFoundMoon || !bFoundEarth || Earth.GM <= 0.0)
	{
		CosmShowMessage(TEXT("Return bodies unavailable"), FColor::Red);
		return;
	}

	const FCosmBodyHandle CurrentHandle =
		Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	if (CurrentHandle != Moon.Handle)
	{
		CosmShowMessage(
			TEXT("Return transfer starts in the Dustmoon SOI"),
			FColor::Orange);
		return;
	}
	if (!Vessel->IsOnRails())
	{
		CosmShowMessage(
			TEXT("Reach a stable Dustmoon orbit first (Z for rails)"),
			FColor::Orange);
		return;
	}

	const FVector EarthToMoon = Moon.UniPosM - Earth.UniPosM;
	const FVector MoonVel = Moon.UniVelMps - Earth.UniVelMps;
	const FVector Radial = EarthToMoon.GetSafeNormal();
	FVector Normal = FVector::CrossProduct(EarthToMoon, MoonVel).GetSafeNormal();
	if (Normal.IsNearlyZero())
	{
		Normal = FVector(0.0, 0.0, 1.0);
	}
	FVector Prograde = FVector::CrossProduct(Normal, Radial).GetSafeNormal();
	if (Prograde.IsNearlyZero())
	{
		Prograde = MoonVel.GetSafeNormal();
	}

	const double SoiM = FMath::Max(
		Moon.SOIRadiusM, Moon.SurfaceRadiusM * 2.0);
	const double ExitOffsetM = SoiM * 1.08;
	const FVector NewRel = EarthToMoon + Radial * ExitOffsetM;
	const double RaM = NewRel.Size();
	const double RpM = Earth.SurfaceRadiusM + 200000.0;
	if (RpM >= RaM - 10000.0)
	{
		CosmShowMessage(TEXT("Return geometry has no periapsis room"), FColor::Orange);
		return;
	}
	const double AM = 0.5 * (RpM + RaM);
	const double VApo = FMath::Sqrt(Earth.GM * (2.0 / RaM - 1.0 / AM));
		const FVector NewPos = Earth.UniPosM + NewRel;
	const FVector NewVel = Prograde * VApo;

	// ForceRailsState takes a body-relative velocity; skip the cross-SOI manual
	// conversion entirely and re-root directly on Foundry-1.
	if (!Vessel->ForceRailsState(NewPos, NewVel))
	{
		CosmShowMessage(
			TEXT("Could not re-root the return transfer at Foundry-1"),
			FColor::Orange);
		return;
	}
	Vessel->SetActorRotation(FRotationMatrix::MakeFromZ(
		Prograde).Rotator());
	GetFlightState().bMissionReturnEnroute = true;
	GetFlightState().bMissionMoonEnroute = false;
	GetFlightState().bMissionMoonApproachReady = false;

	CosmShowMessage(
		FString::Printf(
			TEXT("RETURN TRANSFER: Foundry-1 periapsis %.0f km, v %.0f m/s"),
			(RpM - Earth.SurfaceRadiusM) / 1000.0, VApo),
		FColor(120, 235, 180));
	UE_LOG(LogTemp, Display,
		TEXT("CosmMission: return injection at %.0f km, Ra=%.0f km, V=%.0f m/s"),
		NewRel.Size() / 1000.0, RaM / 1000.0, VApo);

	if (!MissionCreateEarthCaptureNode())
	{
		CosmShowMessage(
			TEXT("Return transfer is flying; create a periapsis node near Foundry-1"),
			FColor::Orange);
		return;
	}
	CosmShowMessage(
		TEXT("Press [2] (CAPTURE) or AUTO BURN to execute the Foundry-1 periapsis burn"),
		FColor(120, 235, 180));
}

void ACosmPlayerController::UpdateMissionFlow(float DeltaSeconds)
{
	(void)DeltaSeconds;
	if (bSurfaceWorld || GetFlightState().MoonMissionPhase == 0)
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
			StartNodeBurn(true);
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
					TEXT("LUNAR ORBIT: Pe %.0f km  Ap %.0f km  -  press L to land"),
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
	double NodeTimeSec)
{
	const UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	const UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Orbit || !Time)
	{
		Node.bValid = false;
		return false;
	}
	return CosmTransferPlanner::BuildManeuverNode(*Orbit, Node, BaseElements, ParentBody, Time->GetUniverseTime(), NodeTimeSec);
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
	if (GetFlightState().bWarpToTargetActive && !GetFlightState().bWarpToTransferWindow)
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

bool ACosmPlayerController::RebuildManeuverChain(int32 FromStage)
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
		if (!BuildManeuverNodeFromBase(
			Stages[Index], Base, Parent, Stages[Index].NodeTimeSec))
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
	if (RebuildManeuverChain(GetFlightState().SelectedManeuverStage))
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
	if (RebuildManeuverChain(GetFlightState().SelectedManeuverStage))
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
	COSM_ARCH_SCOPE_CAT(TEXT("CosmArchFreeze"), TEXT("Arch"));
	if (!ArchWindow.IsValid())
	{
		CreateArchWindow();
		SetArchWindowVisible(true);
	}
	if (!ArchWindow.IsValid())
	{
		return;
	}
	const bool bNowFrozen = !CosmArchTrace::IsFrozen();
	CosmArchTrace::SetFrozen(bNowFrozen);
	ArchWindow->SetCaptureEnabled(!bNowFrozen);
	CosmShowMessage(
		bNowFrozen
			? TEXT("ARCH: capture frozen")
			: TEXT("ARCH: capture resumed"),
		bNowFrozen ? FColor::Orange : FColor::Green);
}

void ACosmPlayerController::WriteArchitectureDump() const
{
	FCosmArchSnapshot Snapshot;
	CosmArchTrace::GetSnapshot(Snapshot);

	FString Out;
	Out += TEXT("# CosmFoundry runtime architecture trace\n");
	Out += FString::Printf(
		TEXT("# ops=%d spans=%d nodes=%d edges=%d dropped=%d\n\n"),
		Snapshot.Stats.OperationCount, Snapshot.Stats.TotalSpans,
		Snapshot.Stats.NodeCount, Snapshot.Stats.EdgeCount,
		Snapshot.Stats.DroppedSpans);

	Out += TEXT("## Recent operations\n");
	for (const FCosmArchOperationSummary& Op : Snapshot.Operations)
	{
		Out += FString::Printf(
			TEXT("%s  [%s]  %.3f ms  spans=%d%s\n"),
			*Op.Name.ToString(), *Op.Category.ToString(),
			Op.GetDurationMs(), Op.SpanCount,
			Op.bActive ? TEXT("  ACTIVE") : TEXT(""));
	}

	Out += TEXT("\n## Aggregated call edges\n");
	for (const FCosmArchEdge& Edge : Snapshot.Edges)
	{
		Out += FString::Printf(
			TEXT("%s -> %s  x%d  %.3f ms\n"),
			*Edge.From.ToString(), *Edge.To.ToString(),
			Edge.Count, Edge.TotalMs);
	}

	Out += TEXT("\n## Nodes\n");
	for (const FCosmArchNodeInfo& Node : Snapshot.Nodes)
	{
		Out += FString::Printf(
			TEXT("[d%d] %s  [%s]  x%d  %.3f ms%s\n"),
			Node.Depth, *Node.Name.ToString(), *Node.Category.ToString(),
			Node.Count, Node.TotalMs, Node.bActive ? TEXT("  ACTIVE") : TEXT(""));
	}

	const FString Path = FPaths::ProjectSavedDir() / TEXT("CosmArchitecture.txt");
	if (FFileHelper::SaveStringToFile(Out, *Path))
	{
		CosmShowMessage(FString::Printf(TEXT("ARCH dump: %s"), *Path), FColor::Green);
		UE_LOG(LogTemp, Display, TEXT("CosmArch: dump written to %s"), *Path);
	}
	else
	{
		CosmShowMessage(TEXT("ARCH: dump write failed"), FColor::Orange);
	}
}

void ACosmPlayerController::CosmArchDump()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmArchDump"), TEXT("Arch"));
	WriteArchitectureDump();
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
	UWorld* World = GetWorld();
	UCosmSignalSubsystem* Signal = World
		? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	UCosmColonySubsystem* Colony = World
		? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	UCosmBuildManager* Build = World
		? World->GetSubsystem<UCosmBuildManager>() : nullptr;
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmVabSubsystem* Vab = World
		? World->GetSubsystem<UCosmVabSubsystem>() : nullptr;
	const UCosmContentCatalog* Content = UCosmContentCatalog::Get(*this);
	if (!World || !Signal || !Colony || !Build || !Origin || !Orbit)
	{
		CosmShowMessage(TEXT("Signal radar demo needs the space world"), FColor::Orange);
		return;
	}

	FCosmBodyHandle Body;
	ACosmPlanetActor* Planet = nullptr;
	FCosmBodyInfo Info;
	if (Vab && Vab->GetHomeBodyHandle().IsValid())
	{
		Body = Vab->GetHomeBodyHandle();
		Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Body);
	}
	if (!Planet)
	{
		FVector CamLoc;
		FRotator CamRot;
		GetPlayerViewPoint(CamLoc, CamRot);
		const FVector CameraUniM = Origin->ToUniverseM(CamLoc);
		Body = Orbit->FindSOIBody(CameraUniM);
		Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Body);
	}
	if (!Planet || !Orbit->GetBodyInfo(Body, Info))
	{
		CosmShowMessage(TEXT("No planet for radar stations"), FColor::Orange);
		return;
	}

	const FVector RadiusDir = FVector(1.0, 0.0, 0.0);
	FVector BaseLocal = RadiusDir;
	if (Vab && Vab->GetSelectedSiteLocalDir(BaseLocal))
	{
		BaseLocal = BaseLocal.GetSafeNormal();
	}
	else if (const APawn* ControlledPawn = GetPawn())
	{
		const FVector PawnUniM = Origin->ToUniverseM(
			ControlledPawn->GetActorLocation());
		BaseLocal = Planet->GetActorQuat().UnrotateVector(
			(PawnUniM - Info.UniPosM).GetSafeNormal());
	}
	if (BaseLocal.IsNearlyZero())
	{
		BaseLocal = RadiusDir;
	}

	UCosmHexGrid* Grid = Colony->GetGrid(Planet);
	TSet<int32> UsedCells;
	auto IsBuildable = [&](int32 Cell)
	{
		FCosmTileAttributes Attributes;
		return Grid && Cell != INDEX_NONE && !UsedCells.Contains(Cell)
			&& Colony->GetTileAttributes(Planet, Cell, Attributes)
			&& Attributes.Terrain != ECosmTileTerrain::Ocean
			&& Attributes.BuildableFraction > 0.08
			&& Attributes.MeanSlopeDeg < 28.0;
	};
	auto FindCellNear = [&](const FVector& Dir) -> int32
	{
		if (!Grid)
		{
			return INDEX_NONE;
		}
		const int32 Start = Colony->FindTileAtDir(Planet, Dir);
		if (IsBuildable(Start))
		{
			return Start;
		}
		if (Start == INDEX_NONE)
		{
			return INDEX_NONE;
		}
		TArray<TPair<int32, int32>> Queue;
		TSet<int32> Visited;
		Queue.Add(TPair<int32, int32>(Start, 0));
		Visited.Add(Start);
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const int32 Cell = Queue[Head].Key;
			const int32 Depth = Queue[Head].Value;
			if (IsBuildable(Cell))
			{
				return Cell;
			}
			if (Depth >= 6)
			{
				continue;
			}
			for (int32 Slot = 0; Slot < Grid->GetNeighborCount(Cell); ++Slot)
			{
				const int32 Neighbor = Grid->GetNeighbor(Cell, Slot);
				if (Neighbor != INDEX_NONE && !Visited.Contains(Neighbor))
				{
					Visited.Add(Neighbor);
					Queue.Add(TPair<int32, int32>(Neighbor, Depth + 1));
				}
			}
		}
		// Last resort: nearest buildable district by direction dot product.
		int32 Best = INDEX_NONE;
		double BestDot = -2.0;
		for (int32 Cell = 0; Cell < Grid->GetCellCount(); ++Cell)
		{
			if (!IsBuildable(Cell))
			{
				continue;
			}
			const double Dot = FVector::DotProduct(Grid->GetCenterDir(Cell), Dir);
			if (Dot > BestDot)
			{
				BestDot = Dot;
				Best = Cell;
			}
		}
		return Best;
	};

	// Replace any previous demo radar sites and ground terminals.
	for (TActorIterator<ACosmConstructionSite> It(World); It; ++It)
	{
		if (It->ActorHasTag(TEXT("CosmSignalRadar")))
		{
			if (Colony && Planet && It->GetTileId().CellIndex != INDEX_NONE)
			{
				Colony->UnregisterBuilding(
					Planet, It->GetTileId().CellIndex,
					It->GetPersistentId());
			}
			It->Destroy();
		}
	}
	Signal->SetAutoGroundStations(false);
	Signal->ClearGroundStations();

	TArray<FCosmAntennaSpec> RadarAntennas;
	RadarAntennas.Add(CosmSignal::MakeAntenna(
		TEXT("S"), 2.2e9, 500.0, 40.0, 40.0, 2.0e6, 3.0, true, 5.0e7));
	RadarAntennas.Add(CosmSignal::MakeAntenna(
		TEXT("X"), 8.4e9, 300.0, 45.0, 45.0, 5.0e6, 3.0, true, 5.0e9));

	UBuildingDefinition* RadarDefinition = Content
		? Content->ResolveBuilding(TEXT("RadarStation")) : nullptr;
	const double PlanetRadiusM = FMath::Max(Planet->GetRadiusMeters(), 1.0);
	int32 Placed = 0;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI * Index / 3.0;
		const FVector Dir = FQuat(FVector::UpVector, Angle)
			.RotateVector(BaseLocal).GetSafeNormal();
		const int32 Cell = FindCellNear(Dir);
		FVector SiteDir = Dir;
		FCosmTileAttributes Attributes;
		if (IsBuildable(Cell) && Colony->GetTileAttributes(Planet, Cell, Attributes))
		{
			SiteDir = Grid->GetCenterDir(Cell).GetSafeNormal();
			UsedCells.Add(Cell);
		}
		double HeightM = Planet->GetHeightAtDirMeters(SiteDir);
		if (const UPlanetDefinition* Definition = Planet->GetPlanetDefinition())
		{
			if (Definition->bHasOcean)
			{
				HeightM = FMath::Max(HeightM, Definition->SeaLevelMeters);
			}
		}
		const double FootprintZ = RadarDefinition
			? FMath::Max(RadarDefinition->FootprintM.Z, 1.0) : 10.0;
		const FVector BodyRelative =
			SiteDir * (PlanetRadiusM + HeightM + FootprintZ * 0.5);
		const FVector WorldPos = Planet->GetActorTransform()
			.TransformPosition(BodyRelative * 100.0);
		const FVector WorldUp = Planet->GetActorTransform()
			.TransformVectorNoScale(SiteDir).GetSafeNormal();

		if (RadarDefinition)
		{
			ACosmConstructionSite* Site =
				World->SpawnActor<ACosmConstructionSite>();
			if (Site)
			{
				Site->InitFromDefinition(RadarDefinition, false);
				Site->SetSurfaceAnchor(Body, BodyRelative);
				if (Attributes.Id.CellIndex != INDEX_NONE)
				{
					Site->SetTile(Attributes.Id, Attributes);
				}
				Site->SetActorLocationAndRotation(
					WorldPos, FRotationMatrix::MakeFromZ(WorldUp).Rotator());
				Site->SetActorHiddenInGame(false);
				Site->SetActorEnableCollision(true);
				Site->Tags.Add(TEXT("CosmSignalRadar"));
				if (Cell != INDEX_NONE)
				{
					// Radar is not a founding building. Create a district first
					// (or reuse one already claimed at this cell), then register
					// the radar inside it so the colony view can select/zoom it.
					FName SiteColony;
					FString ColonyError;
					const FCosmTileState* ExistingTile =
						Colony->GetTileState(Planet, Cell);
					if (ExistingTile && !ExistingTile->ColonyId.IsNone())
					{
						SiteColony = ExistingTile->ColonyId;
					}
					else if (!Colony->FoundColony(
						Planet, Cell, Site->GetPersistentId(),
						SiteColony, ColonyError))
					{
						UE_LOG(LogTemp, Warning,
							TEXT("CosmSignal: radar colony failed on %s: %s"),
							*Info.Name.ToString(), *ColonyError);
					}
					FName AssignedColony;
					FString PlacementError;
					if (!SiteColony.IsNone()
						&& !Colony->PlaceBuilding(
							Planet, Cell, Site->GetPersistentId(),
							*RadarDefinition, AssignedColony, PlacementError))
					{
						UE_LOG(LogTemp, Warning,
							TEXT("CosmSignal: radar building registration failed on %s: %s"),
							*Info.Name.ToString(), *PlacementError);
					}
					else if (FCosmTileState* RadarTile =
						Colony->GetTileState(Planet, Cell))
					{
						// Demo seed stock so the district building catalog can
						// actually be exercised after CosmSignalRadarDemo.
						RadarTile->Inventory.FindOrAdd(TEXT("Metal")) += 2000.0;
						RadarTile->Inventory.FindOrAdd(TEXT("Concrete")) += 1000.0;
						RadarTile->Inventory.FindOrAdd(TEXT("Parts")) += 500.0;
						RadarTile->Inventory.FindOrAdd(TEXT("Water")) += 500.0;
						RadarTile->Inventory.FindOrAdd(TEXT("Power")) += 2000.0;
					}
				}
				Build->RegisterBuilding(Site);
			}
		}

		Signal->RegisterGroundStationOnBody(
			FName(*FString::Printf(TEXT("RADAR_%d"), Index + 1)),
			Body, BodyRelative, RadarAntennas);
		++Placed;
	}
	Signal->Recalculate();

	// Ensure the link visualizer exists and is visible for this test.
	UE_LOG(LogTemp, Display,
		TEXT("CosmSignal: radar demo placed %d stations on %s (colonies=%d districts=%d buildings=%d)"),
		Placed, *Info.Name.ToString(),
		Colony->GetBodySummary(Info.Name).ColonyCount,
		Colony->GetBodySummary(Info.Name).DistrictCount,
		Colony->GetBodySummary(Info.Name).BuildingCount);
	// Signal links are a map-only diagnostic; never leave a world-space line
	// actor in the flight view.
	for (TActorIterator<ACosmSignalLinkActor> It(World); It; ++It)
	{
		It->Destroy();
	}
	if (MapPawn)
	{
		MapPawn->SetSignalLinksVisible(true);
	}
	CosmShowMessage(FString::Printf(
		TEXT("Signal radar demo: %d radar stations on %s; open M for links"),
		Placed, *Info.Name.ToString()), FColor::Green);
	UE_LOG(LogTemp, Display,
		TEXT("CosmSignal: radar demo placed %d stations on %s"),
		Placed, *Info.Name.ToString());
}

void ACosmPlayerController::CosmSignalSatelliteStress(int32 Count)
{
	UWorld* World = GetWorld();
	UCosmSignalSubsystem* Signal = World
		? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	if (!World || !Signal || !Orbit || !Swarm)
	{
		return;
	}
	Count = FMath::Clamp(Count, 1, 50000);
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (It->ActorHasTag(TEXT("CosmStressSatellite")))
		{
			It->Destroy();
		}
	}
	Swarm->ClearStressRecords();

	TArray<FCosmBodyInfo> AllBodies;
	Orbit->GetAllBodies(AllBodies);
	TArray<FCosmBodyInfo> Bodies;
	const FCosmBodyInfo* RootBody = nullptr;
	for (const FCosmBodyInfo& Body : AllBodies)
	{
		if (!Body.ParentHandle.IsValid() && Body.GM > 0.0
			&& Body.VisualRadiusM > 0.0)
		{
			RootBody = &Body;
		}
		if (Body.bHasSurface && Body.GM > 0.0
			&& Body.SurfaceRadiusM > 0.0)
		{
			Bodies.Add(Body);
		}
	}
	if (Bodies.IsEmpty())
	{
		CosmShowMessage(TEXT("Satellite stress: no surface bodies"), FColor::Orange);
		return;
	}

	UVesselDefinition* SatelliteDefinition =
		CosmVesselAssembler::CreateSignalSatellite(this, true);
	if (!SatelliteDefinition)
	{
		CosmShowMessage(TEXT("Satellite stress: definition failed"), FColor::Orange);
		return;
	}
	TArray<FCosmAntennaSpec> SatelliteAntennas;
	for (const FCosmVesselPartInstance& Instance : SatelliteDefinition->Parts)
	{
		if (Instance.Part && Instance.Part->HasAntenna())
		{
			SatelliteAntennas.Add(Instance.Part->Antenna);
		}
	}
	if (SatelliteAntennas.IsEmpty())
	{
		CosmShowMessage(TEXT("Satellite stress: no antennas"), FColor::Orange);
		return;
	}

	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	const double EpochSec = Time ? Time->GetUniverseTime() : 0.0;
	const int32 DeepSpaceCount = RootBody
		? FMath::Max(8, Count / 5) : 0;
	FRandomStream Rng(0x5A7E11 + Count * 131);
	const double StartSec = FPlatformTime::Seconds();
	int32 Added = 0;
	int32 AddedDeep = 0;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const bool bDeepSpace = RootBody && Index < DeepSpaceCount;
		const FCosmBodyInfo& Body = bDeepSpace
			? *RootBody
			: Bodies[(Index - DeepSpaceCount) % Bodies.Num()];
		const double BaseRadiusM = Body.bHasSurface
			? Body.SurfaceRadiusM
			: FMath::Max(Body.VisualRadiusM, 1.0);
		const double MinAltM = Body.bHasSurface
			? FMath::Max(80000.0, BaseRadiusM * 0.08) : 0.0;

		const double PeriapsisM = bDeepSpace
			? Rng.FRandRange(0.8e8, 7.0e8)
			: BaseRadiusM + MinAltM * Rng.FRandRange(0.6, 3.0);
		const double Eccentricity = Rng.FRandRange(
			0.0, bDeepSpace ? 0.25 : 0.32);
		double SemiMajorM = PeriapsisM / FMath::Max(1.0 - Eccentricity, 0.05);
		const double ApoapsisM = SemiMajorM * (1.0 + Eccentricity);
		if (Body.SOIRadiusM > 0.0 && ApoapsisM > Body.SOIRadiusM * 0.90)
		{
			SemiMajorM = Body.SOIRadiusM * 0.90
				/ FMath::Max(1.0 + Eccentricity, 1.01);
		}

		FOrbitalElements Elements;
		Elements.SemiMajorAxisM = SemiMajorM;
		Elements.Eccentricity = Eccentricity;
		Elements.InclinationDeg = bDeepSpace
			? Rng.FRandRange(0.0, 22.0)
			: Rng.FRandRange(5.0, 85.0);
		Elements.AscendingNodeDeg = Rng.FRandRange(0.0, 360.0);
		Elements.ArgPeriapsisDeg = Rng.FRandRange(0.0, 360.0);
		Elements.MeanAnomalyAtEpoch = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
		Elements.EpochTimeSec = EpochSec;

		Swarm->AddRecord(
			SatelliteDefinition, Elements, Body.Handle,
			SatelliteAntennas, true, bDeepSpace);
		++Added;
		if (bDeepSpace)
		{
			++AddedDeep;
		}
	}
	Swarm->UpdateOrbits(EpochSec, true);

	Signal->SetRefreshInterval(0.25f);
	Signal->InvalidateRouteCache();
	Signal->Recalculate();
	Signal->WaitForSparseRoutes();
	int32 Connected = 0;
	for (const FCosmSignalStatus& Status : Signal->GetStatuses())
	{
		if (Status.bConnected)
		{
			++Connected;
		}
	}
	const double ElapsedMs =
		(FPlatformTime::Seconds() - StartSec) * 1000.0;
	UE_LOG(LogTemp, Display,
		TEXT("CosmSatNet: records=%d/%d bodies=%d deep=%d routed=%d connected=%d elapsed=%.1fms"),
		Added, Count, Bodies.Num(), AddedDeep,
		Signal->GetStatuses().Num(), Connected, ElapsedMs);
	CosmShowMessage(FString::Printf(
		TEXT("Satellite swarm: %d records / %d bodies / %d deep / %d routed / %d connected"),
		Added, Bodies.Num(), AddedDeep,
		Signal->GetStatuses().Num(), Connected), FColor::Cyan);
}

void ACosmPlayerController::CosmDemoExperience()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	World->GetTimerManager().ClearTimer(DemoExperienceTimer);
	DemoExperienceStep = 0;
	DemoExperienceFailures = 0;
	UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: START"));
	World->GetTimerManager().SetTimer(
		DemoExperienceTimer, this,
		&ACosmPlayerController::RunDemoExperienceStep, 1.5f, true, 0.2f);
}

void ACosmPlayerController::RunDemoExperienceStep()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const int32 Step = DemoExperienceStep++;
	switch (Step)
	{
	case 0:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [1/7] radar colony demo"));
		CosmSignalRadarDemo();
		break;
	case 1:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [2/7] colony district view"));
		if (!bColonyScreenOpen)
		{
			OpenColonyScreen();
		}
		if (!bColonyScreenOpen || !ColonyViewPawn)
		{
			++DemoExperienceFailures;
			UE_LOG(LogTemp, Warning, TEXT("CosmDemoFlow: colony view failed"));
		}
		break;
	case 2:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [3/7] district building placement"));
		if (ColonyViewPawn && ColonyViewPawn->IsDistrictFocus())
		{
			if (!ColonyViewPawn->PlaceBuildingInFocusedDistrict(
				TEXT("CommandCenter"), 0.0f, 0.0f))
			{
				++DemoExperienceFailures;
			}
			if (!ColonyViewPawn->PlaceBuildingInFocusedDistrict(
				TEXT("Solar"), 120.0f, 0.65f))
			{
				++DemoExperienceFailures;
			}
			UE_LOG(LogTemp, Display,
				TEXT("CosmDemoFlow: placed demo buildings in district H%d"),
				ColonyViewPawn->GetSelectedTile().CellIndex);
		}
		else
		{
			++DemoExperienceFailures;
			UE_LOG(LogTemp, Warning, TEXT("CosmDemoFlow: no district focus"));
		}
		break;
	case 3:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [4/7] system map + SAS"));
		CloseColonyScreen();
		OpenMapMode();
		if (AVessel* MapVessel = GetMapVessel())
		{
			MapVessel->ToggleSas();
		}
		if (MapPawn)
		{
			MapPawn->SetSignalLinksVisible(true);
		}
		break;
	case 4:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [5/7] satellite stress 120"));
		CosmSignalSatelliteStress(120);
		break;
	case 5:
	{
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [6/7] network check"));
		int32 Connected = 0;
		int32 Terminals = 0;
		if (UCosmSignalSubsystem* Signal = World->GetSubsystem<UCosmSignalSubsystem>())
		{
			Terminals = Signal->GetTerminals().Num();
			for (const FCosmSignalStatus& Status : Signal->GetStatuses())
			{
				Connected += Status.bConnected ? 1 : 0;
			}
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmDemoFlow: terminals=%d connected=%d"), Terminals, Connected);
		if (Connected <= 0)
		{
			++DemoExperienceFailures;
		}
		break;
	}
	case 6:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [7/7] cleanup"));
		CosmSignalSatelliteClear();
		CloseMapMode();
		break;
	default:
		World->GetTimerManager().ClearTimer(DemoExperienceTimer);
		UE_LOG(LogTemp, Display,
			TEXT("CosmDemoFlow: COMPLETE failures=%d"), DemoExperienceFailures);
		CosmShowMessage(
			DemoExperienceFailures == 0
				? TEXT("Demo experience complete")
				: TEXT("Demo experience complete with failures"),
			DemoExperienceFailures == 0 ? FColor::Green : FColor::Orange);
		break;
	}
}

void ACosmPlayerController::CosmSignalSatelliteClear()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	int32 Removed = 0;
	if (UCosmVesselSimulationSubsystem* Swarm =
		World->GetSubsystem<UCosmVesselSimulationSubsystem>())
	{
		const int32 Before = Swarm->Num();
		Swarm->ClearStressRecords();
		Removed += Before - Swarm->Num();
	}
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (It->ActorHasTag(TEXT("CosmStressSatellite")))
		{
			It->Destroy();
			++Removed;
		}
	}
	if (UCosmSignalSubsystem* Signal =
		World->GetSubsystem<UCosmSignalSubsystem>())
	{
		Signal->SetRefreshInterval(0.0f);
		Signal->InvalidateRouteCache();
		Signal->Recalculate();
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmSatNet: cleared %d stress satellites"), Removed);
	CosmShowMessage(FString::Printf(
		TEXT("Satellite stress cleared (%d)"), Removed), FColor::Cyan);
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
	if (!MapPawn)
	{
		CosmShowMessage(TEXT("Swarm orbits: open the map first"), FColor::Orange);
		return;
	}
	MapPawn->SetShowAllSwarmOrbits(bEnable != 0);
	CosmShowMessage(bEnable != 0
		? TEXT("All swarm orbits ON (heavy at 10k)")
		: TEXT("Swarm orbit LOD ON"), FColor::Cyan);
}

void ACosmPlayerController::CosmSwarmWarpTest()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	World->GetTimerManager().ClearTimer(SwarmWarpTestTimer);
	SwarmWarpTestStep = 0;
	UE_LOG(LogTemp, Display, TEXT("CosmWarpTest: START 10k"));
	World->GetTimerManager().SetTimer(
		SwarmWarpTestTimer, this,
		&ACosmPlayerController::RunSwarmWarpTestStep, 1.5f, true, 0.2f);
}

void ACosmPlayerController::RunSwarmWarpTestStep()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const int32 Step = SwarmWarpTestStep++;
	if (Step == 0)
	{
		CosmSignalSatelliteStress(10000);
		return;
	}
	if (Step == 1)
	{
		if (!bMapMode)
		{
			OpenMapMode();
		}
		return;
	}
	if (Step >= 2 && Step <= 10)
	{
		UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
		const int32 Level = Step - 2;
		if (Time)
		{
			Time->SetWarpIndex(Level);
		}
		const double Fps = FApp::GetDeltaTime() > 0.0
			? 1.0 / FApp::GetDeltaTime() : 0.0;
		UE_LOG(LogTemp, Display,
			TEXT("CosmWarpTest: level=%d fps=%.1f records=10000 map=1"),
			Level, Fps);
		return;
	}
	World->GetTimerManager().ClearTimer(SwarmWarpTestTimer);
	if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
	{
		Time->SetWarpIndex(0);
	}
	UE_LOG(LogTemp, Display, TEXT("CosmWarpTest: COMPLETE"));
}

void ACosmPlayerController::CosmSwarmSwitchTest()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	World->GetTimerManager().ClearTimer(SwarmSwitchTestTimer);
	SwarmSwitchTestStep = 0;
	UE_LOG(LogTemp, Display, TEXT("CosmSwitchTest: START"));
	World->GetTimerManager().SetTimer(
		SwarmSwitchTestTimer, this,
		&ACosmPlayerController::RunSwarmSwitchTestStep, 2.0f, true, 0.2f);
}

void ACosmPlayerController::RunSwarmSwitchTestStep()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const int32 Step = SwarmSwitchTestStep++;
	if (Step == 0)
	{
		CosmSignalSatelliteStress(10000);
		return;
	}
	if (Step == 1)
	{
		OpenMapMode();
		return;
	}
	if (Step == 2)
	{
		if (UCosmVesselSimulationSubsystem* Swarm =
			World->GetSubsystem<UCosmVesselSimulationSubsystem>())
		{
			if (!Swarm->GetRecords().IsEmpty())
			{
				const FName Id = Swarm->GetRecords()[0].Id;
				if (AVessel* Vessel = Swarm->PromoteRecord(Id))
				{
					SwitchToVesselFromMap(Vessel);
					UE_LOG(LogTemp, Display,
						TEXT("CosmSwitchTest: switched %s"), *Id.ToString());
				}
			}
		}
		return;
	}
	World->GetTimerManager().ClearTimer(SwarmSwitchTestTimer);
	CosmSwarmDebug();
	UE_LOG(LogTemp, Display, TEXT("CosmSwitchTest: COMPLETE"));
}

void ACosmPlayerController::CosmSwarmDebug()
{
	AVessel* V = Cast<AVessel>(GetPawn());
	UWorld* World = GetWorld();
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	if (!V)
	{
		UE_LOG(LogTemp, Display, TEXT("CosmSwarmDbg: pawn is not AVessel"));
		return;
	}
	FOrbitalElements Elements;
	FCosmBodyHandle Body;
	const bool bOrbit = V->GetOrbitElements(Elements, Body);
	FVector CameraLoc = FVector::ZeroVector;
	if (PlayerCameraManager)
	{
		CameraLoc = PlayerCameraManager->GetCameraLocation();
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmSwarmDbg: pawn=%s view=%s pos=%s vel=%s onRails=%d orbit=%d a=%.3g e=%.3f body=%d cam=%s"),
		*V->GetName(),
		GetViewTarget() ? *GetViewTarget()->GetName() : TEXT("NONE"),
		*V->GetActorLocation().ToCompactString(),
		*V->GetUniverseVelMps().ToCompactString(), V->IsOnRails() ? 1 : 0,
		bOrbit ? 1 : 0, Elements.SemiMajorAxisM, Elements.Eccentricity,
		Body.Handle, *CameraLoc.ToCompactString());
	if (Swarm && !MapPawn)
	{
		UE_LOG(LogTemp, Display, TEXT("CosmSwarmDbg: records=%d"), Swarm->Num());
	}
}

void ACosmPlayerController::CosmSwarmFocus(FName Id)
{
	FocusSwarmVessel(Id);
}

void ACosmPlayerController::FocusSwarmVessel(FName Id)
{
	UWorld* World = GetWorld();
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	if (!Swarm)
	{
		return;
	}
	AVessel* Vessel = Swarm->PromoteRecord(Id);
	if (!Vessel)
	{
		CosmShowMessage(FString::Printf(
			TEXT("Cannot activate %s"), *Id.ToString()), FColor::Orange);
		return;
	}
	if (bMapMode)
	{
		// Reuse the normal vessel menu switch path: it updates PreMapPawn,
		// closes the map, possesses the promoted satellite and rebases the
		// origin around it.  SetViewTargetWithBlend alone left the old
		// surface pawn in control.
		SwitchToVesselFromMap(Vessel);
		return;
	}
	SetViewTargetWithBlend(Vessel, 0.45f, VTBlend_Cubic);
	CosmShowMessage(FString::Printf(
		TEXT("Viewing %s vessel"), *Id.ToString()), FColor::Cyan);
}

void ACosmPlayerController::CosmSwarmNear()
{
	UWorld* World = GetWorld();
	AVessel* PlayerVessel = Cast<AVessel>(GetPawn());
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!World || !PlayerVessel || !Swarm || !Orbit || !Time)
	{
		CosmShowMessage(TEXT("SwarmNear: need a flown vessel"), FColor::Orange);
		return;
	}
	const FCosmBodyHandle Body = PlayerVessel->GetVelocityReferenceBody();
	FCosmBodyInfo Info;
	const double NowSec = Time->GetUniverseTime();
	if (!Orbit->GetBodyInfoAtTime(Body, NowSec, Info))
	{
		return;
	}
	FOrbitalElements Elements;
	if (!CosmKepler::StateToElements(
		PlayerVessel->GetUniversePosMeters() - Info.UniPosM,
		PlayerVessel->GetUniverseVelMps() - Info.UniVelMps,
		Info.GM, NowSec, Elements))
	{
		CosmShowMessage(TEXT("SwarmNear: state conversion failed"), FColor::Orange);
		return;
	}
	UVesselDefinition* Definition =
		CosmVesselAssembler::CreateSignalSatellite(this, true);
	if (!Definition)
	{
		return;
	}
	TArray<FCosmAntennaSpec> Antennas;
	for (const FCosmVesselPartInstance& Instance : Definition->Parts)
	{
		if (Instance.Part && Instance.Part->HasAntenna())
		{
			Antennas.Add(Instance.Part->Antenna);
		}
	}
	const FName Id = Swarm->AddRecord(
		Definition, Elements, Body, Antennas, true, false);
	Swarm->UpdateOrbits(NowSec, true);
	Swarm->PromoteNearby(PlayerVessel, 5000.0, 8);
	UE_LOG(LogTemp, Display,
		TEXT("CosmSwarm: near record=%s active=%d"),
		*Id.ToString(), Swarm->FindRecord(Id)
			&& Swarm->FindRecord(Id)->IsActive() ? 1 : 0);
}

void ACosmPlayerController::CosmPerfStats()
{
	const double Delta = FApp::GetDeltaTime();
	const double Fps = Delta > 0.0 ? 1.0 / Delta : 0.0;
	int32 Records = 0;
	int32 Active = 0;
	if (UWorld* World = GetWorld())
	{
		if (UCosmVesselSimulationSubsystem* Swarm =
			World->GetSubsystem<UCosmVesselSimulationSubsystem>())
		{
			Records = Swarm->Num();
			for (const FCosmVesselRecord& Record : Swarm->GetRecords())
			{
				Active += Record.IsActive() ? 1 : 0;
			}
		}
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmPerf: fps=%.1f frame=%.2fms records=%d active=%d map=%d"),
		Fps, Delta * 1000.0, Records, Active, bMapMode ? 1 : 0);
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
	if (bVirtualLaunchCreated || !bSurfaceWorld)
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
			return ShouldShowVirtualLaunchButton()
				? EVisibility::Visible : EVisibility::Collapsed;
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
		SurfacePawn->SetMoveInput(VirtualMoveInput
			+ (IsSlateTextInputFocused() ? FVector2D::ZeroVector : KeyboardMove));
	}
	else if (ACosmSurfaceFlyer* Flyer = Cast<ACosmSurfaceFlyer>(CurrentPawn))
	{
		Flyer->SetVirtualInputs(
			VirtualMoveInput.X, VirtualMoveInput.Y, VirtualVerticalInput);
	}
	else if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(CurrentPawn))
	{
		// The panel axis and the physical W/S keys share one throttle path.
		// Without the key polling, staging a burned-out first stage left the
		// next stage at zero throttle even though the HUD advertised W.
		float RocketThrottle = VirtualThrottleAxis;
		if (FMath::IsNearlyZero(RocketThrottle))
		{
			if (IsInputKeyDown(EKeys::W)) RocketThrottle = 1.0f;
			else if (IsInputKeyDown(EKeys::S)) RocketThrottle = -1.0f;
		}
		Rocket->SetVirtualThrottleAxis(RocketThrottle);
		Rocket->SetVirtualAttitude(
			FMath::IsNearlyZero(VirtualAttitudeInput.X) ? MapVesselRollAxis : VirtualAttitudeInput.X,
			FMath::IsNearlyZero(VirtualAttitudeInput.Y) ? MapVesselPitchAxis : VirtualAttitudeInput.Y);
	}
	else if (AVessel* Vessel = Cast<AVessel>(CurrentPawn))
	{
		Vessel->SetVirtualThrottleAxis(VirtualThrottleAxis);
		Vessel->SetVirtualAttitude(
			VirtualAttitudeInput.X, VirtualAttitudeInput.Y, VirtualYawInput);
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
				return bSurfaceWorld ? EVisibility::Visible : EVisibility::Collapsed;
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
			FString Mode = bSurfaceWorld ? TEXT("SURFACE") : TEXT("SPACE");
			if (Cast<ACosmSurfaceRocket>(GetPawn()))
			{
				Mode += TEXT(" / ROCKET");
			}
			else if (Cast<AVessel>(GetPawn()))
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
		.Visibility_Lambda([this]() { return !bSurfaceWorld && !bVabMode && !bEvaMode && GetFlightVessel() ? EVisibility::Visible : EVisibility::Collapsed; })
		.Vessel_Lambda([this]() { return GetFlightVessel(); })];
	Content->AddSlot().AutoHeight()[SNew(SCosmRcsControls)
		.Visibility_Lambda([this]()
		{
			const AVessel* Ship = Cast<AVessel>(GetPawn());
			return Ship && Ship->HasRcs() ? EVisibility::Visible : EVisibility::Collapsed;
		})
		.Vessel_Lambda([this]() { return Cast<AVessel>(GetPawn()); })];
	Content->AddSlot().AutoHeight()[SNew(SCosmLandingControls)
		.Visibility_Lambda([this]() { return !bSurfaceWorld && !bVabMode && !bEvaMode && GetFlightVessel() ? EVisibility::Visible : EVisibility::Collapsed; })
		.Vessel_Lambda([this]() { return GetFlightVessel(); })];
	Content->AddSlot().AutoHeight()[SNew(SCosmRendezvousControls)
		.Visibility_Lambda([this]() { return !bSurfaceWorld && !bVabMode && !bEvaMode && GetFlightVessel() ? EVisibility::Visible : EVisibility::Collapsed; })
		.Vessel_Lambda([this]() { return GetFlightVessel(); })
		.Target_Lambda([this]() { return GetNavigationVesselTarget(); })];

	AddSection(TEXT("ACTIONS"));
	AddRow({
		MakeButton(TEXT("LAUNCH"), [this]() { OnVirtualLaunchClicked(); }),
		MakeButton(TEXT("ROCKET"), [this]() { OnBoardRocket(); }),
		MakeButton(TEXT("STAGE"), [this]()
		{
			if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
			{
				Rocket->StageRocket();
			}
			else if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
			{
				Vessel->StageVessel();
			}
		})
	});
	AddRow({
		MakeButton(TEXT("CUT"), [this]()
		{
			VirtualThrottleAxis = 0.0f;
			if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
			{
				Rocket->CutThrottle();
			}
			else if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
			{
				OnMapVesselCutThrottle();
			}
		}),
		MakeButton(TEXT("RETRO"), [this]()
		{
			if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
			{
				Rocket->SetThrottleFull();
			}
		}),
		MakeButton(TEXT("AIRCRAFT/EVA"), [this]()
		{
			if (bSurfaceWorld)
			{
				OnPossessNearestVessel();
			}
			else
			{
				OnEnterSurfaceEva();
			}
		})
	});
	AddRow({
		MakeButton(TEXT("ORB/LAND"), [this]()
		{
			if (bSurfaceWorld)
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
		MakeButton(TEXT("ZOOM+"), [this]() { OnMapZoom(1.0f); }),
		MakeButton(TEXT("ZOOM-"), [this]() { OnMapZoom(-1.0f); })
	});
	AddRow({
		MakeButton(TEXT("SURVEY"), [this]() { OnReturnToSurveyPawn(); }),
		MakeButton(TEXT("RAILS"), [this]()
		{
			if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
			{
				Vessel->ToggleManual();
			}
		}),
		MakeButton(TEXT("ENTRY"), [this]() { CosmEntry(); })
	});
	AddRow({
		MakeButton(TEXT("SAS"), [this]()
		{
			if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
			{
				Vessel->ToggleSas();
			}
		}),
		MakeButton(TEXT("SAS+"), [this]()
		{
			if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
			{
				Vessel->CycleSasMode();
			}
		}),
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
		MakeButton(TEXT("REENTRY"), [this]() { CosmReentryTest(20.0f); })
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
			if (bSurfaceWorld) { OnReturnToSpace(); }
			else { OnLandOnSurface(); }
		})
	});
	AddRow({
		MakeButton(TEXT("LAUNCH PAD"), [this]() { OnVirtualLaunchClicked(); }),
		MakeButton(TEXT("BOARD ROCKET"), [this]() { OnBoardRocket(); }),
		MakeButton(TEXT("STAGE"), [this]()
		{
			if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
			{
				Rocket->StageRocket();
			}
			else if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
			{
				Vessel->StageVessel();
			}
		})
	});

	AddSection(TEXT("MANEUVER NODE"));
	Content->AddSlot().AutoHeight()[SNew(SCosmOrbitOperations)
		.Visibility_Lambda([this]() { return !bSurfaceWorld && !bVabMode && !bEvaMode && GetFlightVessel() ? EVisibility::Visible : EVisibility::Collapsed; })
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
		MakeButton(TEXT("T-"), [this]() { MoveManeuverNode(-0.125); }),
		MakeButton(TEXT("T+"), [this]() { MoveManeuverNode(0.125); }),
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
		MakeButton(TEXT("PRO-"), [this]() { AdjustManeuverNode(0, -50.0); }),
		MakeButton(TEXT("PRO+"), [this]() { AdjustManeuverNode(0, 50.0); }),
		MakeButton(TEXT("NRM-"), [this]() { AdjustManeuverNode(1, -50.0); }),
		MakeButton(TEXT("NRM+"), [this]() { AdjustManeuverNode(1, 50.0); })
	});
	AddRow({
		MakeButton(TEXT("RAD-"), [this]() { AdjustManeuverNode(2, -50.0); }),
		MakeButton(TEXT("RAD+"), [this]() { AdjustManeuverNode(2, 50.0); }),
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
			if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
			{
				Rocket->CutThrottle();
			}
			else if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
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
			if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
			{
				Rocket->SetThrottleFull();
			}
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
		MakeButton(TEXT("STAGE"), [this]()
		{
			if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
			{
				Rocket->StageRocket();
			}
			else if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
			{
				Vessel->StageVessel();
			}
		})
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
		MakeButton(TEXT("ZOOM+"), [this]() { OnMapZoom(1.0f); }),
		MakeButton(TEXT("ZOOM-"), [this]() { OnMapZoom(-1.0f); })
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
	AddNodeButton(0, 0, TEXT("P-"), [this]() { AdjustManeuverNode(0, -50.0); });
	AddNodeButton(0, 1, TEXT("P+"), [this]() { AdjustManeuverNode(0, 50.0); });
	AddNodeButton(0, 2, TEXT("N-"), [this]() { AdjustManeuverNode(1, -50.0); });
	AddNodeButton(0, 3, TEXT("N+"), [this]() { AdjustManeuverNode(1, 50.0); });
	AddNodeButton(1, 0, TEXT("R-"), [this]() { AdjustManeuverNode(2, -50.0); });
	AddNodeButton(1, 1, TEXT("R+"), [this]() { AdjustManeuverNode(2, 50.0); });
	AddNodeButton(1, 2, TEXT("T-"), [this]() { MoveManeuverNode(-0.125); });
	AddNodeButton(1, 3, TEXT("T+"), [this]() { MoveManeuverNode(0.125); });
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

	SasPanelBox = SNew(SBorder)
		.BorderBackgroundColor(FLinearColor(0.015f, 0.025f, 0.04f, 0.90f))
		.Padding(FMargin(7.0f))
		[
			SasBody
		];
	NodePanelBox = SNew(SBorder)
		.BorderBackgroundColor(FLinearColor(0.03f, 0.015f, 0.04f, 0.92f))
		.Padding(FMargin(7.0f))
		[
			NodeBody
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
	NodePanelBox.Reset();
}

void ACosmPlayerController::RefreshFlightHudVisibility()
{
	if (!FlightHudRoot.IsValid())
	{
		return;
	}
	AVessel* V = bMapMode ? GetMapVessel() : Cast<AVessel>(GetPawn());
	const bool bShowFlight = V && !bMapMode && !bSurfaceWorld && !bEvaMode;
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
	const bool bShowNode = GetFlightState().ActiveManeuverNode.bValid
		&& (bMapMode || (V && !bSurfaceWorld && !bEvaMode));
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
		TEXT("EDIT %d/%d  T%s  dV %.0f m/s\nP %.0f  N %.0f  R %.0f%s  AUTO WARP %s%s%s"),
		GetFlightState().SelectedManeuverStage + 1, Count,
		*CosmTransferPlanner::FormatDuration(FMath::Max(Remaining, 0.0)),
		Node.DeltaVMps.Size(),
		Node.ProgradeMps, Node.NormalMps, Node.RadialMps,
		*Timing,
		bNodeAutoWarp ? TEXT("ON") : TEXT("OFF"),
		*State, *NextLine);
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

void ACosmPlayerController::StartNodeBurn(bool bAutoThrottle)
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
	StartNodeBurnNode(Node, bAutoThrottle, bNodeAutoWarp, FollowUpStages);
}

void ACosmPlayerController::StartNodeBurnNode(const FCosmManeuverNode& Node, bool bAutoThrottle,
	bool bForceAutoWarp, const TArray<FCosmManeuverNode>& FollowUpStages)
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
	if (!Control->BeginNodeBurn(*Vessel, Node, bAutoThrottle, bForceAutoWarp, FollowUpStages, BurnSec, Error))
	{
		CosmShowMessage(Error, FColor::Orange);
		return;
	}
	if (bMapMode)
	{
		CloseMapMode();
	}
	bCameraAnchorValid = false;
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
	if (!bSurfaceWorld)
	{
		return FReply::Handled();
	}

	ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn());
	if (!Rocket)
	{
		OnBoardRocket();
		Rocket = Cast<ACosmSurfaceRocket>(GetPawn());
		if (!Rocket)
		{
			bPendingVirtualLaunch = true;
			return FReply::Handled();
		}
	}

	if (Rocket->IsEntrySpawn() || Rocket->IsOnPad())
	{
		Rocket->SetThrottleFull();
	}
	else
	{
		Rocket->StageRocket();
	}
	return FReply::Handled();
}

FText ACosmPlayerController::GetVirtualLaunchLabel() const
{
	if (!bSurfaceWorld)
	{
		return FText::GetEmpty();
	}
	const ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn());
	if (!Rocket)
	{
		return FText::FromString(TEXT("LAUNCH ROCKET"));
	}
	if (Rocket->IsEntrySpawn())
	{
		return FText::FromString(TEXT("RETRO BURN"));
	}
	if (Rocket->IsOnPad())
	{
		return FText::FromString(TEXT("LAUNCH"));
	}
	return FText::FromString(TEXT("STAGE"));
}

bool ACosmPlayerController::ShouldShowVirtualLaunchButton() const
{
	return bSurfaceWorld && !bMapMode && GetPawn() != nullptr;
}

void ACosmPlayerController::UpdateMapDrag()
{
	if (!MapPawn)
	{
		return;
	}
	if (bVirtualControlPanelOpen
		|| MapBodyMenu.IsValid() || MapVesselMenu.IsValid())
	{
		bMapMouseDragging = false;
		bMapClickPending = false;
		bMapClickMoved = false;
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
		const bool bMoved = bMapClickMoved;
		bMapClickPending = false;
		bMapClickMoved = false;
		if (!bMoved)
		{
			HandleMapClickAtCursor();
		}
	}

	if (!bLookDown)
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
				bMapMouseDragging = true;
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
	if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
	{
		Rocket->StageRocket();
		return;
	}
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

void ACosmPlayerController::OnMapVesselToggleManual()
{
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
		if (IsInputKeyDown(EKeys::E)) YawAxis = 1.0f;
		else if (IsInputKeyDown(EKeys::Q)) YawAxis = -1.0f;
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

	const bool bWantsManual = !FMath::IsNearlyZero(ThrottleAxis)
		|| !FMath::IsNearlyZero(PitchAxis)
		|| !FMath::IsNearlyZero(YawAxis)
		|| !FMath::IsNearlyZero(RollAxis);
	if (bWantsManual) { GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->TakeOverGuidance(*Vessel); }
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
	// near-zero body-relative speed as settled too.
	const double HeightAboveContactM = Vessel.HasGroundContact()
		? DistM - Vessel.GetGroundContactRadiusM()
			- Vessel.GetGroundContactClearanceM()
		: 1.0e9;
	const bool bSettled = SoiInfo.bHasSurface
		&& VelMps.SizeSquared() < 4.0
		&& Vessel.GetThrottle() <= 0.05
		&& (Vessel.IsLandedSleeping()
			|| (Vessel.HasGroundContact()
				&& FMath::Abs(HeightAboveContactM) < 5.0));

	FCosmVesselWarpState State;
	State.bSettledOnGround = bSettled;
	State.bOnRails = Vessel.IsOnRails();
	State.bInAtmosphere = SoiInfo.AtmosphereTopM > 0.0
		&& AltM < SoiInfo.AtmosphereTopM;
	State.bUnderThrust = Vessel.GetThrottle() > 0.01;
	State.AltitudeM = AltM;

	FCosmVesselWarpLimits Limits;
	Limits.MaxSettledGroundRate = SoiInfo.MaxSettledGroundWarpRate;
	Limits.MaxAtmosphereRate = SoiInfo.MaxAtmosphereWarpRate;
	Limits.MaxSpaceRate = SoiInfo.MaxSpaceWarpRate;
	Limits.SafeAltitudeM = SoiInfo.SafeWarpAltitudeM;
	Limits.AtmosphereTopM = SoiInfo.AtmosphereTopM;

	// A conic that dips back into the atmosphere must not be stepped over.
	// Bound orbits stay at live pace; an unbound inbound approach is allowed
	// to warp far out and is throttled as it closes on the boundary.
	bool bBoundOrbit = true;
	bool bUnboundOutbound = false;
	double RadialMps = 0.0;
	if (!bSettled)
	{
		FOrbitalElements Elements;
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
		}
	}

	double Cap = CosmWarpPolicy::ComputeCap(State, Limits);

	// Unbound approach with a low periapsis: far out, allow the space cap;
	// close in, bound each frame to ~20x the time remaining to the safety
	// boundary. Bound low-periapsis orbits stay at atmosphere pace until a
	// burn raises them.
	if (!bSettled && State.bOnRails && !bBoundOrbit
		&& State.PeriapsisAltitudeM < Limits.GetSafeAltitudeM()
		&& State.AltitudeM >= Limits.GetSafeAltitudeM())
	{
		const double BoundaryM = SoiInfo.SurfaceRadiusM
			+ Limits.GetSafeAltitudeM();
		if (bUnboundOutbound)
		{
			Cap = FMath::Max(Cap, Limits.MaxSpaceRate);
		}
		else
		{
			const double ToBoundarySec = FMath::Max(
				(DistM - BoundaryM) / FMath::Max(-RadialMps, 1.0), 0.0);
			const double ApproachCap = FMath::Max(
				ToBoundarySec * 20.0, Limits.MaxAtmosphereRate);
			Cap = FMath::Clamp(
				ApproachCap, 1.0, Limits.MaxSpaceRate);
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
	if (!Time || bSurfaceWorld)
	{
		return;
	}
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
		const bool bHasTarget = Flight.bWarpToTransferWindow
			? Flight.ActiveTransferPlan.bValid && Flight.ActiveTransferPlan.DepartureTimeSec == Flight.WarpTargetSec
				&& Vessel->IsOnRails()
			: Flight.ActiveManeuverNode.bValid;
		if (!bHasTarget)
		{
			CancelTargetWarp(true);
		}
		else
		{
			const double Remaining = Flight.WarpTargetSec - Time->GetUniverseTime();
			if (Remaining <= 0.05)
			{
				const bool bTransferWindow = Flight.bWarpToTransferWindow;
				CancelTargetWarp(false);
				Time->SetWarpIndex(0);
				CosmShowMessage(
					bTransferWindow ? TEXT("Transfer window reached") : TEXT("Warp to node complete - press EXEC to burn"),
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
				if (Vessel->IsOnRails())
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

void ACosmPlayerController::BeginTargetWarp(UCosmTimeSubsystem& Time, const AVessel& Vessel, double TargetSec,
	bool bTransferWindow)
{
	FCosmVesselFlightState& Flight = GetFlightState();
	if (!Flight.bWarpToTargetActive)
	{
		Flight.WarpIndexBeforeTarget = Time.GetWarpRateIndex();
	}
	Flight.WarpTargetSec = TargetSec;
	Flight.bWarpToTransferWindow = bTransferWindow;
	Flight.bWarpToTargetActive = true;
	CurrentSafetyWarpCap = ComputeSafetyWarpCap(Vessel);
	const double RemainingSec = TargetSec - Time.GetUniverseTime();
	Time.SetWarpRateCap(FMath::Min(CurrentSafetyWarpCap, RemainingSec > 2.0 ? RemainingSec : 1.0));
	Time.SetWarpIndex(FMath::Min(UCosmFlightControlSubsystem::MaxNodeWarpIndex, UCosmTimeSubsystem::GetWarpRates().Num() - 1));
}

void ACosmPlayerController::CancelTargetWarp(bool bRestoreWarp)
{
	FCosmVesselFlightState& Flight = GetFlightState();
	Flight.bWarpToTransferWindow = false;
	if (!Flight.bWarpToTargetActive)
	{
		return;
	}
	Flight.bWarpToTargetActive = false;
	if (bRestoreWarp)
	{
		if (UWorld* World = GetWorld())
		{
			if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
			{
				Time->SetWarpIndex(Flight.WarpIndexBeforeTarget);
			}
		}
	}
}

void ACosmPlayerController::CosmWarpNode()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmWarpNode"), TEXT("Node"));
	WarpToManeuverNode();
}

void ACosmPlayerController::UpdateBuildAim()
{
	if (bMapMode || bSurfaceWorld || bColonyScreenOpen)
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
	if (bSurfaceWorld)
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
	if (bSurfaceWorld)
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

void ACosmPlayerController::OnDebugTimeScale()
{
	CosmTimeScale(100.0f);
}

void ACosmPlayerController::OnDebugTransferWarp()
{
	WarpToTransferWindow();
}

void ACosmPlayerController::OnDebugTransferExecute()
{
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
	if (Mods.IsControlDown() || Mods.IsAltDown())
	{
		return;
	}
	CosmReentryTest(20.0f);
}

void ACosmPlayerController::OnDebugNode()
{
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
	AdjustManeuverNode(0, 50.0);
}

void ACosmPlayerController::OnDebugNodeProgradeMinus()
{
	AdjustManeuverNode(0, -50.0);
}

void ACosmPlayerController::OnDebugNodeNormalPlus()
{
	AdjustManeuverNode(1, 50.0);
}

void ACosmPlayerController::OnDebugNodeNormalMinus()
{
	AdjustManeuverNode(1, -50.0);
}

void ACosmPlayerController::OnDebugNodeTimePlus()
{
	MoveManeuverNode(0.125);
}

void ACosmPlayerController::OnDebugNodeTimeMinus()
{
	MoveManeuverNode(-0.125);
}

void ACosmPlayerController::OnDebugPqsTest()
{
	CosmSetOrbit(100.0f);
}

void ACosmPlayerController::OnDebugDropLanding()
{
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
		Dir = Session->Landing.Direction.GetSafeNormal();
	}
	double TerrainH = Planet->GetHeightAtDirMeters(Dir);
	if (Def->bHasOcean)
	{
		TerrainH = FMath::Max(TerrainH, Def->SeaLevelMeters);
	}
	Vessel->SetUniverseState(
		Info.UniPosM + Dir * (Info.SurfaceRadiusM + TerrainH + 20000.0),
		FVector::ZeroVector);
	bEntryHandoffArmed = true;
	bEntryHandoffIssued = false;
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
		// The space world locks exposure for a black sky; the open hangar
		// needs a few stops more to read on the surface.
		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<APostProcessVolume> It(World); It; ++It)
			{
				if (It->ActorHasTag(TEXT("CosmOwned")) && It->bUnbound)
				{
					VabSavedExposureBias = It->Settings.AutoExposureBias;
					bVabSavedExposure = true;
					It->Settings.bOverride_AutoExposureBias = true;
					It->Settings.AutoExposureBias = 0.0f;
					break;
				}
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
		if (bVabSavedExposure)
		{
			if (UWorld* World = GetWorld())
			{
				for (TActorIterator<APostProcessVolume> It(World); It; ++It)
				{
					if (It->ActorHasTag(TEXT("CosmOwned")) && It->bUnbound)
					{
						It->Settings.AutoExposureBias = VabSavedExposureBias;
						break;
					}
				}
			}
			bVabSavedExposure = false;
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
	if (bSurfaceWorld)
	{
		CosmShowMessage(TEXT("VAB is only available from space flight"), FColor::Orange);
		return;
	}
	if (bMapMode)
	{
		return;
	}
	if (UCosmVabSubsystem* Vab = GetWorld()
		? GetWorld()->GetSubsystem<UCosmVabSubsystem>() : nullptr)
	{
		if (Vab->EnterVab(this) && bDemoBaseMode)
		{
			DemoStage = 1;
			CosmShowMessage(GetDemoObjective(), FColor(120, 220, 255));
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
	// does not spawn inside it.
	const FVector PadRight = FVector::CrossProduct(
		PadUp, PadForward).GetSafeNormal();
	const FVector SourceLoc = PadLoc - PadForward * 220.0
		+ PadRight * 120.0;
	const FVector SourceUniM = Origin->ToUniverseM(SourceLoc);
	const FVector RelPosM = SourceUniM - Info.UniPosM;
	// Face the hangar centre instead of looking straight past its side wall,
	// so the base is in frame on the first spawn and after Y returns the view.
	const FVector HangarCentreLoc = PadLoc + PadForward * 280.0;
	FVector LookDir = HangarCentreLoc - SourceLoc;
	LookDir -= PadUp * FVector::DotProduct(LookDir, PadUp);
	LookDir = LookDir.GetSafeNormal();
	if (LookDir.IsNearlyZero())
	{
		LookDir = PadForward;
	}
	Vessel->SetBodyRelativeState(Body, RelPosM, FVector::ZeroVector);
	Vessel->AlignToLaunchPad(PadUp, LookDir);
	Vessel->SetActorLocation(SourceLoc);
	Vessel->SetActorRotation(
		FRotationMatrix::MakeFromXZ(LookDir, PadUp).Rotator());
	Vessel->SetGroundContact(Body, RelPosM.Size(), 0.0);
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
	if (!bDemoBaseMode || !GEngine || bMapMode)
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
	ShowDemoObjective(true);
	CosmShowMessage(
		TEXT("DEMO 3/4 - Flight. Press Y to return the VIEW to Equator Base."),
		FColor(120, 220, 255));
}

void ACosmPlayerController::OnDemoReturnToBase()
{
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

	// Y returns the VIEW, not the craft. A craft that is actually flying gets
	// handed to analytic rails so it coasts without a pilot; one still sitting
	// on the pad is left in its landed rest state.
	if (!FlyingVessel->IsOnRails()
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
	ShowDemoObjective(true);
	CosmShowMessage(
		TEXT("DEMO COMPLETE - view at Equator Base; launched craft continues."),
		FColor(120, 255, 150));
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
	if (bSurfaceWorld)
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange,
				TEXT("Construction is not available in the surface prototype yet"));
		}
		return;
	}

	if (bMapMode)
	{
		return;
	}

	// A possessed vessel opens the dedicated VAB editor. With no vessel the
	// old colony placement prototype keeps its existing behaviour.
	if (Cast<AVessel>(GetPawn()))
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
	if (!Colony || bMapMode || bSurfaceWorld)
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
	if (!Colony || bMapMode || bSurfaceWorld)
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
	UWorld* World = GetWorld();
	UCosmColonySubsystem* Colony = World ? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	if (!Colony || bMapMode || bSurfaceWorld)
	{
		return;
	}

	FVector CamLoc;
	FRotator CamRot;
	GetPlayerViewPoint(CamLoc, CamRot);
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("CosmColonyDemo"), true);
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

	const FName BodyName = Colony->GetBodyName(Planet);
	FCosmBodyColonyState* Body = Colony->FindBodyState(BodyName);
	FName ColonyId;
	FString Error;
	if (!Body || Body->Colonies.IsEmpty())
	{
		if (!Colony->FoundColony(
			Planet, Attributes.Id.CellIndex, FGuid::NewGuid(), ColonyId, Error))
		{
			CosmShowMessage(Error, FColor::Orange);
			return;
		}
	}
	else
	{
		ColonyId = Body->Colonies[0].ColonyId;
	}

	UCosmHexGrid* Grid = Colony->GetGrid(Planet);
	const int32 EffectiveRadius = FMath::Clamp(Radius, 0, 4);
	TArray<TPair<int32, int32>> Queue;
	TSet<int32> Visited;
	Queue.Add(TPair<int32, int32>(Attributes.Id.CellIndex, 0));
	Visited.Add(Attributes.Id.CellIndex);
	int32 Claimed = 0;
	for (int32 Head = 0; Grid && Head < Queue.Num(); ++Head)
	{
		const int32 CellIndex = Queue[Head].Key;
		const int32 Depth = Queue[Head].Value;
		if (Depth > 0 && Colony->ClaimTile(Planet, CellIndex, ColonyId, Error))
		{
			++Claimed;
		}
		if (Depth >= EffectiveRadius)
		{
			continue;
		}
		for (int32 Slot = 0; Slot < Grid->GetNeighborCount(CellIndex); ++Slot)
		{
			const int32 Neighbor = Grid->GetNeighbor(CellIndex, Slot);
			if (Neighbor != INDEX_NONE && !Visited.Contains(Neighbor))
			{
				Visited.Add(Neighbor);
				Queue.Add(TPair<int32, int32>(Neighbor, Depth + 1));
			}
		}
	}

	CosmShowMessage(FString::Printf(
		TEXT("Colony %s: %d new district(s) around H%d"),
		*ColonyId.ToString(), Claimed, Attributes.Id.CellIndex),
		FColor::Green);

	// QA seed so the P2 HUD/panel can be exercised without a content pack.
	if (FCosmTileState* Tile = Colony->GetTileState(Planet, Attributes.Id.CellIndex))
	{
		if (Tile->Inventory.IsEmpty())
		{
			Tile->Inventory.Add(TEXT("Water"), 100.0);
			Tile->Inventory.Add(TEXT("Metal"), 200.0);
			Tile->Inventory.Add(TEXT("Concrete"), 200.0);
		}
	}
	SeedColonyStarterCrew(*Colony, *Planet, ColonyId);
}

void ACosmPlayerController::CosmColonyShowcase()
{
	UWorld* World = GetWorld();
	UCosmColonySubsystem* Colony = World ? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	UCosmBuildManager* Build = World ? World->GetSubsystem<UCosmBuildManager>() : nullptr;
	const UCosmContentCatalog* Content = UCosmContentCatalog::Get(*this);
	if (!Colony || !Build || !Content)
	{
		return;
	}

	FVector CamLoc;
	FRotator CamRot;
	GetPlayerViewPoint(CamLoc, CamRot);

	FCosmSurfaceSample Surface;
	ACosmPlanetActor* Planet = nullptr;
	int32 AimCell = INDEX_NONE;
	FCosmBodyHandle PreferredBody;
	FVector PreferredDir(0.0, 0.0, 1.0);
	bool bHavePreferred = false;

	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmVabSubsystem* Vab = World->GetSubsystem<UCosmVabSubsystem>();
	if (!IsVabMode() && !bMapMode && Origin && Orbit && GetPawn())
	{
		// Put the showcase under the controlled vessel / EVA character so the
		// buildings are around the rocket or astronaut when they spawn.
		const FVector PawnUniM = Origin->ToUniverseM(GetPawn()->GetActorLocation());
		const FCosmBodyHandle Body = Orbit->FindSOIBody(PawnUniM);
		if (Body.IsValid())
		{
			if (ACosmPlanetActor* Candidate =
				UCosmPlanetSceneSubsystem::FindPlanet(World, Body))
			{
				FCosmBodyInfo Info;
				if (Orbit->GetBodyInfo(Body, Info))
				{
					Planet = Candidate;
					PreferredBody = Body;
					PreferredDir = (PawnUniM - Info.UniPosM).GetSafeNormal();
					bHavePreferred = true;
				}
			}
		}
	}
	if (!bHavePreferred && Vab && Origin && Orbit
		&& Vab->GetHomeBodyHandle().IsValid())
	{
		FVector SiteDir;
		if (Vab->GetSelectedSiteLocalDir(SiteDir))
		{
			if (ACosmPlanetActor* Candidate = UCosmPlanetSceneSubsystem::FindPlanet(
				World, Vab->GetHomeBodyHandle()))
			{
				FCosmBodyInfo Info;
				if (Orbit->GetBodyInfo(Vab->GetHomeBodyHandle(), Info))
				{
					Planet = Candidate;
					PreferredBody = Vab->GetHomeBodyHandle();
					PreferredDir = SiteDir.GetSafeNormal();
					bHavePreferred = true;
				}
			}
		}
	}
	if (bHavePreferred)
	{
		Surface.Body = PreferredBody;
		Surface.BodyRelativeM =
			PreferredDir * FMath::Max(Planet->GetRadiusMeters(), 1.0);
	}

	if (!Planet)
	{
		FHitResult Hit;
		FCollisionQueryParams Params(TEXT("CosmColonyShowcase"), true);
		if (World->LineTraceSingleByChannel(
			Hit, CamLoc, CamLoc + CamRot.Vector() * 1.0e7,
			ECC_Visibility, Params)
			&& Hit.bBlockingHit
			&& UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(
				*World, Hit.ImpactPoint, Surface))
		{
			Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Surface.Body);
			PreferredBody = Surface.Body;
			PreferredDir = Surface.BodyRelativeM.GetSafeNormal();
			bHavePreferred = Planet != nullptr;
		}
	}

	if (!Planet)
	{
		// Showcase also works from orbit/looking at space: use the body under
		// the camera and a district on its camera-facing side.
		if (Origin && Orbit)
		{
			const FVector CameraUniM = Origin->ToUniverseM(CamLoc);
			const FCosmBodyHandle Body = Orbit->FindSOIBody(CameraUniM);
			Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Body);
			if (Planet)
			{
				Surface.Body = Body;
				FCosmBodyInfo Info;
				if (Orbit->GetBodyInfo(Body, Info))
				{
					Surface.BodyRelativeM =
						(CameraUniM - Info.UniPosM).GetSafeNormal()
							* FMath::Max(Info.SurfaceRadiusM, 1.0);
				}
				PreferredBody = Body;
				PreferredDir = Surface.BodyRelativeM.GetSafeNormal();
				bHavePreferred = true;
			}
		}
	}
	if (!Planet)
	{
		CosmShowMessage(TEXT("Showcase needs a planet under the camera"), FColor::Orange);
		return;
	}
	UCosmHexGrid* Grid = Colony->GetGrid(Planet);
	if (!Grid)
	{
		CosmShowMessage(TEXT("No colony grid on this body"), FColor::Orange);
		return;
	}
	if (!Surface.Body.IsValid() && Surface.BodyRelativeM.IsNearlyZero())
	{
		Surface.Body = FCosmBodyHandle();
		Surface.BodyRelativeM = FVector(0.0, 0.0, 1.0);
	}
	AimCell = Colony->FindTileAtDir(Planet, Surface.BodyRelativeM);
	auto ReadAttrs = [&](int32 Cell, FCosmTileAttributes& Out)
	{
		return Colony->GetTileAttributes(Planet, Cell, Out);
	};
	auto IsBuildable = [&](int32 Cell)
	{
		FCosmTileAttributes Attrs;
		return ReadAttrs(Cell, Attrs)
			&& Attrs.Terrain != ECosmTileTerrain::Ocean
			&& Attrs.BuildableFraction > 0.08
			&& Attrs.MeanSlopeDeg < 28.0;
	};

	// Find a nearby flat land district, even when the cursor is over water.
	int32 BaseCell = INDEX_NONE;
	if (AimCell != INDEX_NONE && IsBuildable(AimCell))
	{
		BaseCell = AimCell;
	}
	else if (AimCell != INDEX_NONE)
	{
		TArray<TPair<int32, int32>> Queue;
		TSet<int32> Visited;
		Queue.Add(TPair<int32, int32>(AimCell, 0));
		Visited.Add(AimCell);
		for (int32 Head = 0; Head < Queue.Num() && BaseCell == INDEX_NONE; ++Head)
		{
			const int32 Cell = Queue[Head].Key;
			const int32 Depth = Queue[Head].Value;
			if (IsBuildable(Cell))
			{
				BaseCell = Cell;
				break;
			}
			if (Depth >= 4)
			{
				continue;
			}
			for (int32 Slot = 0; Slot < Grid->GetNeighborCount(Cell); ++Slot)
			{
				const int32 Neighbor = Grid->GetNeighbor(Cell, Slot);
				if (Neighbor != INDEX_NONE && !Visited.Contains(Neighbor))
				{
					Visited.Add(Neighbor);
					Queue.Add(TPair<int32, int32>(Neighbor, Depth + 1));
				}
			}
		}
	}
	if (BaseCell == INDEX_NONE)
	{
		CosmShowMessage(TEXT("No flat land district near the cursor"), FColor::Orange);
		return;
	}

	// Collect a contiguous buildable cluster. BFS never crosses water/slope.
	TArray<int32> Cells;
	TArray<int32> Queue;
	TSet<int32> Visited;
	Queue.Add(BaseCell);
	Visited.Add(BaseCell);
	for (int32 Head = 0; Head < Queue.Num() && Cells.Num() < 1; ++Head)
	{
		const int32 Cell = Queue[Head];
		if (!IsBuildable(Cell))
		{
			continue;
		}
		Cells.Add(Cell);
		if (Cells.Num() >= 1)
		{
			break;
		}
		for (int32 Slot = 0; Slot < Grid->GetNeighborCount(Cell); ++Slot)
		{
			const int32 Neighbor = Grid->GetNeighbor(Cell, Slot);
			if (Neighbor != INDEX_NONE && !Visited.Contains(Neighbor)
				&& IsBuildable(Neighbor))
			{
				Visited.Add(Neighbor);
				Queue.Add(Neighbor);
			}
		}
	}
	if (Cells.IsEmpty())
	{
		CosmShowMessage(TEXT("Not enough flat land for the showcase"), FColor::Orange);
		return;
	}

	FName ColonyId;
	int32 BuildingCount = 0;
	const double RadiusM = FMath::Max(Planet->GetRadiusMeters(), 1.0);
	const UPlanetDefinition* PlanetDefinition = Planet->GetPlanetDefinition();

	const FVector BlockOriginDir =
		(BaseCell == AimCell && !Surface.BodyRelativeM.IsNearlyZero())
			? Surface.BodyRelativeM.GetSafeNormal()
			: Grid->GetCenterDir(BaseCell).GetSafeNormal();

	auto SpawnBuilding = [&](
		FName DefinitionId, int32 CellIndex, int32 SlotIndex, int32 SlotCount) -> bool
	{
		UBuildingDefinition* Definition = Content->ResolveBuilding(DefinitionId);
		if (!Definition)
		{
			return false;
		}
		FCosmTileAttributes Attributes;
		if (!ReadAttrs(CellIndex, Attributes))
		{
			return false;
		}

		const FVector CentreDir = BlockOriginDir.GetSafeNormal();
		FVector Dir = CentreDir;
		if (SlotCount > 1)
		{
			// Single mixed-use block: pack the buildings into a compact 3x3
			// compound within the district, directly around the rocket/EVA.
			const FVector Ref = FMath::Abs(CentreDir.Z) > 0.9
				? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
			const FVector East = FVector::CrossProduct(CentreDir, Ref).GetSafeNormal();
			const FVector North = FVector::CrossProduct(CentreDir, East).GetSafeNormal();
			constexpr double SpacingM = 70.0;
			const double OffsetEastM = (SlotIndex % 3 - 1) * SpacingM;
			const double OffsetNorthM = (SlotIndex / 3 - 1) * SpacingM;
			Dir = (CentreDir
				+ (East * OffsetEastM + North * OffsetNorthM)
					/ RadiusM).GetSafeNormal();
		}

		double HeightM = Planet->GetHeightAtDirMeters(Dir);
		if (PlanetDefinition && PlanetDefinition->bHasOcean)
		{
			HeightM = FMath::Max(HeightM, PlanetDefinition->SeaLevelMeters);
		}
		const double CentreM = RadiusM + HeightM
			+ FMath::Max(Definition->FootprintM.Z * 0.5, 1.0);
		const FVector BodyRelative = Dir * CentreM;
		const FVector WorldUp =
			Planet->GetActorTransform().TransformVectorNoScale(Dir).GetSafeNormal();
		const FVector WorldPos =
			Planet->GetActorTransform().TransformPosition(BodyRelative * 100.0);

		ACosmConstructionSite* Site = World->SpawnActor<ACosmConstructionSite>();
		if (!Site)
		{
			return false;
		}
		Site->InitFromDefinition(Definition, false);
		Site->SetTile(Attributes.Id, Attributes);
		Site->SetSurfaceAnchor(Surface.Body, BodyRelative);
		Site->SetActorLocationAndRotation(
			WorldPos, FRotationMatrix::MakeFromZ(WorldUp).Rotator());
		Site->SetActorHiddenInGame(false);
		Site->SetActorEnableCollision(true);

		FName AssignedColony;
		FString Error;
		if (!Colony->PlaceBuilding(
			Planet, CellIndex, Site->GetPersistentId(), *Definition,
			AssignedColony, Error))
		{
			UE_LOG(LogTemp, Warning, TEXT("Showcase placement failed for %s: %s"),
				*DefinitionId.ToString(), *Error);
			Site->Destroy();
			return false;
		}
		ColonyId = AssignedColony;
		Build->RegisterBuilding(Site);
		++BuildingCount;
		return true;
	};

	// One mixed-use district containing every requested building.
	const TArray<TArray<FName>> DistrictTypes = {
		{ TEXT("CommandCenter"), TEXT("RadarStation"), TEXT("Mine"),
		  TEXT("TransportLauncher"), TEXT("ProductionZone"), TEXT("Hangar"),
		  TEXT("ResearchLab"), TEXT("LaunchPad") }
	};
	for (int32 Index = 0; Index < Cells.Num() && Index < DistrictTypes.Num(); ++Index)
	{
		const int32 CellIndex = Cells[Index];
		const TArray<FName>& BuildingIds = DistrictTypes[Index];
		for (int32 Slot = 0; Slot < BuildingIds.Num(); ++Slot)
		{
			SpawnBuilding(BuildingIds[Slot], CellIndex, Slot, BuildingIds.Num());
		}
		if (BuildingCount == 0)
		{
			CosmShowMessage(TEXT("Could not place the Command Center"), FColor::Orange);
			return;
		}
	}

	// Seed stock so production, storage and transport are immediately visible.
	for (int32 CellIndex : Cells)
	{
		if (FCosmTileState* Tile = Colony->GetTileState(Planet, CellIndex))
		{
			Tile->Inventory.FindOrAdd(TEXT("Power")) += 600.0;
			Tile->Inventory.FindOrAdd(TEXT("Water")) += 200.0;
			Tile->Inventory.FindOrAdd(TEXT("Metal")) += 300.0;
			Tile->Inventory.FindOrAdd(TEXT("Concrete")) += 200.0;
			Tile->Inventory.FindOrAdd(TEXT("Research")) += 50.0;
			Tile->Inventory.FindOrAdd(TEXT("Parts")) += 50.0;
		}
	}
	SeedColonyStarterCrew(*Colony, *Planet, ColonyId);

	const FString Message = FString::Printf(
		TEXT("Showcase: 1 mixed-use district, %d buildings  |  launch or EVA nearby to inspect"),
		BuildingCount);
	UE_LOG(LogTemp, Display, TEXT("CosmShowcase: %s"), *Message);
	CosmShowMessage(Message, FColor::Green);

	// Keep the current flight/surface view so the real building meshes are
	// visible during launch or EVA; Q opens the colony map on demand.
	if (ColonyViewPawn)
	{
		ColonyViewPawn->SetViewDirection(BlockOriginDir);
		ColonyViewPawn->SetViewDistance(180000.0);
		ColonyViewPawn->SetStatus(Message);
	}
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

	if (!bMapMode && !bSurfaceWorld)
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
		|| MapBodyMenu.IsValid() || MapVesselMenu.IsValid())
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

	// Node-stage orbit click -> select that stage and move its node point.
	// Every stage's base orbit is clickable: stage 0 is the live vessel orbit,
	// stage n is the previous stage's predicted result orbit. The final
	// preview orbit appends a new stage when no base orbit was hit.
	int32 StageIndex = INDEX_NONE;
	double NodeTimeSec = 0.0;
	bool bAppendStage = false;
	const bool bLargeSwarm = [this]()
	{
		if (UWorld* W = GetWorld())
		{
			if (const UCosmVesselSimulationSubsystem* S =
				W->GetSubsystem<UCosmVesselSimulationSubsystem>())
			{
				return S->Num() > 512;
			}
		}
		return false;
	}();
	if (!bLargeSwarm && MapPawn->HitTestManeuverOrbitAtScreen(
		this, StageIndex, NodeTimeSec, bAppendStage))
	{
		bool bApplied = false;
		if (bAppendStage)
		{
			TArray<FCosmManeuverNode> Stages;
			GetManeuverNodeChain(Stages);
			if (Stages.Num() > 0)
			{
				FCosmManeuverNode NewNode;
				NewNode.BaseElements = Stages.Last().ResultElements;
				NewNode.ParentBody = Stages.Last().ParentBody;
				NewNode.NodeTimeSec = NodeTimeSec;
				Stages.Add(NewNode);
				SetManeuverStages(Stages);
				GetFlightState().SelectedManeuverStage = Stages.Num() - 1;
				bApplied = RebuildManeuverChain(GetFlightState().SelectedManeuverStage);
			}
		}
		else if (FCosmManeuverNode* Stage =
			GetManeuverStagePtr(StageIndex))
		{
			GetFlightState().SelectedManeuverStage = StageIndex;
			Stage->NodeTimeSec = NodeTimeSec;
			bApplied = RebuildManeuverChain(StageIndex);
		}
		FCosmManeuverNode Selected;
		if (bApplied && GetSelectedManeuverNode(Selected))
		{
			CosmShowMessage(Selected.Status, FColor(200, 140, 255));
		}
		else
		{
			CosmShowMessage(
				TEXT("Could not place the node on that stage orbit"),
				FColor::Orange);
		}
		CloseMapBodyMenu();
		return;
	}

	// Orbit click -> create a maneuver node at that orbit point.
	if (MapPawn->HitTestVesselOrbitAtScreen(this, NodeTimeSec))
	{
		// Clicking the orbit creates a fresh plan; do not inherit the last
		// node's dV components.
		GetFlightState().ActiveManeuverNode = FCosmManeuverNode();
		GetFlightState().ManeuverNodeChain.Reset();
		GetFlightState().SelectedManeuverStage = 0;
		if (RebuildManeuverNode(NodeTimeSec))
		{
			CosmShowMessage(GetFlightState().ActiveManeuverNode.Status,
				FColor(200, 140, 255));
		}
		CloseMapBodyMenu();
		return;
	}

	CloseMapBodyMenu();
}

void ACosmPlayerController::OnConfirmPlacement()
{
	if (IsArchWindowPointerOver() || bColonyScreenOpen)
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

	if (bSurfaceWorld)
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
	if (IsArchWindowPointerOver())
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
		CloseMapBodyMenu();
		CloseMapVesselMenu();
		return;
	}
	if (bSurfaceWorld)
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

	if (bSurfaceWorld)
	{
		ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn());
		if (!Rocket)
		{
			OnBoardRocket();
			return;
		}

		ACosmSurfaceFlyer* Flyer = nullptr;
		for (TActorIterator<ACosmSurfaceFlyer> It(World); It; ++It)
		{
			Flyer = *It;
			break;
		}
		const FVector SpawnWorldCm = Rocket->GetActorLocation() + FVector(0.0, 0.0, 3000.0);
		if (!Flyer)
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Flyer = World->SpawnActor<ACosmSurfaceFlyer>(
				ACosmSurfaceFlyer::StaticClass(), FTransform(SpawnWorldCm), Params);
		}
		if (Flyer)
		{
			Flyer->SetActorLocation(SpawnWorldCm);
			Possess(Flyer);
			SetControlRotation(FRotator(-10.0, GetControlRotation().Yaw, 0.0));
		}
		return;
	}

	if (GetPawn() && GetPawn()->IsA<AVessel>())
	{
		// Already flying: V is the KSP-style camera cycle
		// Auto -> Free -> Orbital -> Chase -> Auto.
		CycleCameraViewMode();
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
	if (bEvaMode)
	{
		ExitEvaInWorld();
		return;
	}
	if (bSurfaceWorld)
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

	const FVector Dir = LandingDir.GetSafeNormal();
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
	const double AltitudeAboveSeaM = FMath::Max(
		SurfaceHeightM - Definition->SeaLevelMeters, 0.0);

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
	if (bVabMode)
	{
		return;
	}
	if (bEvaMode)
	{
		return;
	}
	if (bSurfaceWorld)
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
	if (bSeamlessLanded)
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

	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	if (!Origin || !Orbit)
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
						TEXT("LANDING BLOCKED: you are at %s, not %s.\nPress L again within 6 s to land at %s; [9] clears the route."),
						*Info.Name.ToString(), *IntendedName,
						*Info.Name.ToString()));
			}
			return;
		}
	}
	bLandConfirmPending = false;

	FVector LandingDir = Relative / DistanceM;

	// Pick a usable landing tile: not open ocean, not a high mountain, and (on
	// temperate worlds) not a frozen high-altitude site. Search a spiral of
	// nearby directions around the current sub-vehicle point, strict lowland
	// first and a relaxed fallback second.
	const bool bTemperateWorld = Definition->BaseTemperatureC > 5.0;
	const FVector AroundDir = LandingDir;
	UCosmPlanetGeography* LandingGeography = PlanetActor->GetGeography();

	auto MatchesSite = [PlanetActor, Definition, bTemperateWorld, LandingGeography](
		const FVector& Direction, double MaxHeightAboveSeaM, double MinTempC)
	{
		const double HeightM = PlanetActor->GetHeightAtDirMeters(Direction);
		if (Definition->bHasOcean && HeightM < Definition->SeaLevelMeters + 25.0)
		{
			return false;
		}
		if (HeightM > Definition->SeaLevelMeters + MaxHeightAboveSeaM)
		{
			return false;
		}
		if (bTemperateWorld)
		{
			double CandidateTempC = 0.0;
			double CandidateMoisture = 0.0;
			if (LandingGeography && LandingGeography->IsInitialized())
			{
				LandingGeography->EvalClimate(Direction,
					FMath::Max(HeightM - Definition->SeaLevelMeters, 0.0),
					CandidateTempC, CandidateMoisture);
			}
			else
			{
				Definition->EvalClimate(Direction,
					FMath::Max(HeightM - Definition->SeaLevelMeters, 0.0),
					CandidateTempC, CandidateMoisture);
			}
			if (CandidateTempC < MinTempC)
			{
				return false;
			}
		}
		return true;
	};

	FVector AxisA = FVector::CrossProduct(AroundDir, FVector(0.0, 0.0, 1.0));
	if (AxisA.IsNearlyZero())
	{
		AxisA = FVector::CrossProduct(AroundDir, FVector(1.0, 0.0, 0.0));
	}
	AxisA = AxisA.GetSafeNormal();
	const FVector AxisB = FVector::CrossProduct(AroundDir, AxisA).GetSafeNormal();

	auto SearchSite = [&](double MaxHeightAboveSeaM, double MinTempC, FVector& OutDirection)
	{
		for (int32 Ring = 1; Ring <= 14; ++Ring)
		{
			const double ConeDegrees = 0.75 * Ring;
			for (int32 Step = 0; Step < 16; ++Step)
			{
				const double Angle = 2.0 * UE_DOUBLE_PI * static_cast<double>(Step) / 16.0;
				FVector Candidate = AroundDir.RotateAngleAxis(
					ConeDegrees * FMath::Cos(Angle), AxisA);
				Candidate = Candidate.RotateAngleAxis(
					ConeDegrees * FMath::Sin(Angle), AxisB).GetSafeNormal();
				if (MatchesSite(Candidate, MaxHeightAboveSeaM, MinTempC))
				{
					OutDirection = Candidate;
					return true;
				}
			}
		}
		return false;
	};

	FVector CandidateDir;
	if (SearchSite(1200.0, 5.0, CandidateDir) ||
		SearchSite(3200.0, -8.0, CandidateDir))
	{
		LandingDir = CandidateDir;
	}

	FCosmLandingSite Site;
	if (!MakeLandingSiteForDirection(PlanetActor, LandingDir, Site))
	{
		ShowMessage(TEXT("Could not build a landing site for this direction"), FColor::Red);
		return;
	}

	FCosmSurfaceSample Surface;
	if (!PlanetActor->SampleSurface(Soi, Info.UniverseTimeSec, LandingDir * Info.SurfaceRadiusM, Surface))
	{
		ShowMessage(TEXT("Could not sample the landing surface"), FColor::Red);
		return;
	}
	const double TouchdownRadiusM = Surface.DatumRadiusM + Surface.GetSurfaceHeightM()
		+ Lander->GetGroundContactClearanceM();
	Lander->SetBodyRelativeState(Soi, LandingDir * TouchdownRadiusM, FVector::ZeroVector);
	Lander->AlignToLaunchPad(LandingDir, Lander->GetActorForwardVector());
	Lander->SetLandedSleep(true);
	bSeamlessLanded = true;
	SeamlessTouchdownDir = LandingDir;
	SeamlessTouchdownRadiusM = TouchdownRadiusM;
	if (UGameInstance* GameInstance = World->GetGameInstance())
	{
		if (UCosmSessionSubsystem* Session = GameInstance->GetSubsystem<UCosmSessionSubsystem>())
		{
			Session->Landing = Site;
		}
	}

	UE_LOG(LogTemp, Display,
		TEXT("CosmLand: landing body=%s target=%s alt=%.1f km tile=%s"),
		*Info.Name.ToString(), IntendedName.IsEmpty() ? TEXT("none") : *IntendedName,
		AltitudeM / 1000.0, *Site.TileName);

	if (!EnterEvaAtSite(Site, *PlanetActor, Info, *Lander))
	{
		ShowMessage(TEXT("Landed. Press E to retry EVA"), FColor::Orange);
	}
}

void ACosmPlayerController::OnReturnToSpace()
{
	if (!bSurfaceWorld)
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
	if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
	{
		Rocket->SetThrottleFull();
		return;
	}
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
	bCameraAnchorValid = false;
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
		TerrainHeightM = TargetPlanet->GetHeightAtDirMeters(Up);
		if (const UPlanetDefinition* Def = TargetPlanet->GetPlanetDefinition())
		{
			if (Def->bHasOcean)
			{
				TerrainHeightM = FMath::Max(TerrainHeightM, Def->SeaLevelMeters);
			}
		}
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
		const FString Message = Save->GetPendingSurfaceState()
			? FString::Printf(TEXT("Opening saved surface for '%s'"), *SlotName)
			: FString::Printf(TEXT("Loaded '%s'"), *SlotName);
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
	COSM_ARCH_SCOPE_CAT(TEXT("CosmStage"), TEXT("Debug"));
	if (AVessel* Vessel = Cast<AVessel>(GetPawn()))
	{
		Vessel->StageVessel();
	}
}

void ACosmPlayerController::CosmDrop(float AltitudeKm)
{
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

void ACosmPlayerController::CosmFlyer()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmFlyer"), TEXT("Debug"));
	if (!bSurfaceWorld)
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange,
				TEXT("CosmFlyer is only available in the surface world"));
		}
		return;
	}

	OnPossessNearestVessel();
}

void ACosmPlayerController::CosmTravel1km()
{
	if (!bSurfaceWorld)
	{
		return;
	}
	if (APawn* CurrentPawn = GetPawn())
	{
		const FRotator YawRot(0.0, GetControlRotation().Yaw, 0.0);
		const FVector Forward = FRotationMatrix(YawRot).GetUnitAxis(EAxis::X);
		CurrentPawn->SetActorLocation(CurrentPawn->GetActorLocation() + Forward * 100000.0);
	}
}

void ACosmPlayerController::CosmTravel10km()
{
	if (!bSurfaceWorld)
	{
		return;
	}
	if (APawn* CurrentPawn = GetPawn())
	{
		const FRotator YawRot(0.0, GetControlRotation().Yaw, 0.0);
		const FVector Forward = FRotationMatrix(YawRot).GetUnitAxis(EAxis::X);
		CurrentPawn->SetActorLocation(CurrentPawn->GetActorLocation() + Forward * 1000000.0);
	}
}

void ACosmPlayerController::CosmFlyerHigh()
{
	if (!bSurfaceWorld)
	{
		return;
	}
	if (APawn* CurrentPawn = GetPawn())
	{
		CurrentPawn->SetActorLocation(CurrentPawn->GetActorLocation() + FVector(0.0, 0.0, 300000.0));
	}
}

void ACosmPlayerController::CosmFlyerAlt(float AltitudeKm)
{
	if (!bSurfaceWorld)
	{
		CosmShowMessage(TEXT("CosmFlyerAlt is only available in the surface world"), FColor::Orange);
		return;
	}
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
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	UGameInstance* GameInstance = World->GetGameInstance();
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	if (!Session)
	{
		return;
	}

	// Keep the landing record: the space world restores the observer in near
	// orbit above that site. The surface world is discarded.
	Session->bSurfaceMode = false;

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 3.0f, FColor::Green,
			TEXT("Returning to near orbit above the landing site"));
	}

	UGameplayStatics::OpenLevel(this, FName(CosmSurface::TransitionLevel));
}

void ACosmPlayerController::OnToggleOrbitMap()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnToggleOrbitMap"), TEXT("Map"));
	if (bColonyScreenOpen || bVabMode)
	{
		return;
	}
	if (bSurfaceWorld)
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
		OpenMapMode();
	}
}

void ACosmPlayerController::OpenMapMode()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OpenMapMode"), TEXT("Map"));
	UWorld* World = GetWorld();
	if (!World || bMapMode || bSurfaceWorld)
	{
		return;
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
		MapPawn->CycleFocus(1);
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
	if (IsArchWindowPointerOver())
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
			MapPawn->ZoomBy(Value);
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
	else if (ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(GetPawn()))
	{
		Rocket->AddCameraZoom(Value);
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
							MapPawn->SetFocusBody(Body);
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
					.OnClicked_Lambda([this, Body, BodyName]()
					{
						SetNavigationTarget(Body);
						PlanTransferToBody(Body);
						CosmShowMessage(
							FString::Printf(TEXT("Transfer route planned to %s"), *BodyName),
							FColor(130, 245, 170));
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
}

bool ACosmPlayerController::IsAutoTransferActive() const
{
	return GetFlightState().bAutoTransferActive;
}

void ACosmPlayerController::PrepareForWorldRestore()
{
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
