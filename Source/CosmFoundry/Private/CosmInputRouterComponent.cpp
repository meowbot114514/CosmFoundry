#include "CosmInputRouterComponent.h"

#include "Components/InputComponent.h"
#include "CosmMonitorSubsystem.h"
#include "Engine/World.h"
#include "CosmCameraRigComponent.h"
#include "CosmPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/InputSettings.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWidget.h"

void UCosmInputRouterComponent::RegisterDefaultMappings()
{
	static bool bDefaultMappingsRegistered = false;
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
	AddAxis("MoveUp", EKeys::SpaceBar, 1.f); AddAxis("MoveUp", EKeys::LeftControl, -1.f);
	AddAxis("Turn", EKeys::MouseX, 1.f);
	AddAxis("LookUp", EKeys::MouseY, -1.f);

	// Vessel flight.
	AddAxis("VesselThrottle", EKeys::W, 1.f);  AddAxis("VesselThrottle", EKeys::S, -1.f);
	AddAxis("VesselRoll", EKeys::A, 1.f);      AddAxis("VesselRoll", EKeys::D, -1.f);
	AddAxis("VesselPitch", EKeys::Up, 1.f);    AddAxis("VesselPitch", EKeys::Down, -1.f);
	AddAxis("VesselYaw", EKeys::Left, -1.f);   AddAxis("VesselYaw", EKeys::Right, 1.f);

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
	// G is Landing; the KSP-style RCS translation cluster owns H/N/I/K/J/L.
	AddAction("LandOnSurface", EKeys::G);
	AddAction("EnterSurfaceEva", EKeys::E);
	AddAction("RequestEva", EKeys::Enter);

	AddAction("BoardRocket", EKeys::R);
	AddAction("ToggleOrbitMap", EKeys::M);
	AddAction("MapCycleFocus", EKeys::Tab);
	AddAction("MapRefit", EKeys::R);
	// Debug shortcuts that shared the KSP RCS / landing keys moved to Ctrl chords.
	// Legacy mappings can fire without the modifier, so the handlers also check Ctrl.
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugHyperbola"), EKeys::H, false, true));
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugTransfer"), EKeys::T, false, true));
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugTransferWarp"), EKeys::G, false, true));
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugTransferExecute"), EKeys::J, false, true));
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugReentry"), EKeys::N, false, true));
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugReentry"), EKeys::N, true, false));
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugNode"), EKeys::K, false, true));
	AddAction("DebugNodeNext", EKeys::Semicolon);
	AddAction("DebugNodeStagePrev", EKeys::LeftBracket);
	AddAction("DebugNodeStageNext", EKeys::RightBracket);
	AddAction("DebugNodeExecute", EKeys::Backslash);
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugNodeProgradePlus"), EKeys::U, false, true));
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugNodeProgradeMinus"), EKeys::I, false, true));
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugNodeNormalPlus"), EKeys::O, false, true));
	Settings->AddActionMapping(FInputActionKeyMapping(TEXT("DebugNodeNormalMinus"), EKeys::P, false, true));
	AddAction("DebugNodeTimePlus", EKeys::PageUp);
	AddAction("DebugNodeTimeMinus", EKeys::PageDown);
	AddAction("DebugPqsTest", EKeys::F8);
	AddAction("DebugDropLanding", EKeys::C);
	AddAction("VesselCutThrottle", EKeys::X);
	AddAction("ToggleManualPhysics", EKeys::Z);
	AddAction("Jump", EKeys::SpaceBar);
	// F6 keeps the canopy key off P, which stays the debug node binding.
	AddAction("DeployChutes", EKeys::F6);
	AddAction("JettisonFairing", EKeys::F9);
	// F/A-18D systems. G/F/Y share keys with landing/return shortcuts; those
	// handlers ignore an aircraft with flight-control surfaces so each press
	// reaches exactly one action while piloting the Hornet.
	AddAction("AircraftGear", EKeys::G);
	AddAction("AircraftFlaps", EKeys::F);
	AddAction("AircraftBrake", EKeys::J);
	AddAction("AircraftHook", EKeys::H);
	AddAction("AircraftCanopy", EKeys::U);
	AddAction("AircraftLadder", EKeys::N);
	AddAction("AircraftWingFold", EKeys::Y);

	// Shift+T / Ctrl+T are distinguished inside the T handler. Shift+N is
	// handled by OnDebugReentry; no second action is bound to either key.
	AddAction("ToggleSAS", EKeys::T);
	// KSP-style RCS master switch. The translation keys (H/N forward/back,
	// I/K down/up, J/L left/right) are polled in ApplyMapVesselInputs so holding
	// them applies continuous thrust; each press only fires while RCS is armed.
	AddAction("ToggleRCS", EKeys::R);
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
	AddAction("ToggleAeroInfo", EKeys::O);
	// Transfer planner window: plain F3 plus the Ctrl chord, mirroring F10.
	AddAction("ToggleTransferPlanner", EKeys::F3);
	Settings->AddActionMapping(FInputActionKeyMapping(
		TEXT("ToggleTransferPlanner"), EKeys::F3, false, true));
	AddAction("ToggleVisualizationHub", EKeys::F2);
	Settings->AddActionMapping(FInputActionKeyMapping(
		TEXT("ToggleVisualizationHub"), EKeys::F2, false, true));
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

	Settings->ForceRebuildKeymaps();
}

void UCosmInputRouterComponent::BindActions(UInputComponent& Input) const
{
	ACosmPlayerController* Controller = CastChecked<ACosmPlayerController>(GetOwner());
	Input.BindAxis(TEXT("Turn"), Controller, &ACosmPlayerController::OnTurnInput);
	Input.BindAxis(TEXT("LookUp"), Controller, &ACosmPlayerController::OnLookUpInput);

	Input.BindAction(TEXT("TimeWarpUp"), IE_Pressed, Controller, &ACosmPlayerController::OnTimeWarpUp);
	Input.BindAction(TEXT("TimeWarpDown"), IE_Pressed, Controller, &ACosmPlayerController::OnTimeWarpDown);
	Input.BindAction(TEXT("FlySpeedUp"), IE_Pressed, Controller, &ACosmPlayerController::OnFlySpeedUp);
	Input.BindAction(TEXT("FlySpeedDown"), IE_Pressed, Controller, &ACosmPlayerController::OnFlySpeedDown);
	Input.BindAction(TEXT("ToggleBuildMode"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleBuildMode);
	Input.BindAction(TEXT("DemoReturnToBase"), IE_Pressed, Controller, &ACosmPlayerController::OnDemoReturnToBase);
	Input.BindAction(TEXT("ConfirmPlacement"), IE_Pressed, Controller, &ACosmPlayerController::OnConfirmPlacement);
	Input.BindAction(TEXT("CancelPlacement"), IE_Pressed, Controller, &ACosmPlayerController::OnCancelPlacement);
	Input.BindAction(TEXT("PossessNearestVessel"), IE_Pressed, Controller, &ACosmPlayerController::OnPossessNearestVessel);
	Input.BindAction(TEXT("ReturnToSurveyPawn"), IE_Pressed, Controller, &ACosmPlayerController::OnReturnToSurveyPawn);
	Input.BindAction(TEXT("LandOnSurface"), IE_Pressed, Controller, &ACosmPlayerController::OnLandOnSurface);
	Input.BindAction(TEXT("EnterSurfaceEva"), IE_Pressed, Controller, &ACosmPlayerController::OnEnterSurfaceEva);
	Input.BindAction(TEXT("RequestEva"), IE_Pressed, Controller, &ACosmPlayerController::OnRequestEva);

	Input.BindAction(TEXT("BoardRocket"), IE_Pressed, Controller, &ACosmPlayerController::OnBoardRocket);
	Input.BindAction(TEXT("SurfaceLook"), IE_Pressed, Controller, &ACosmPlayerController::OnSurfaceLookPressed);
	Input.BindAction(TEXT("SurfaceLook"), IE_Released, Controller, &ACosmPlayerController::OnSurfaceLookReleased);
	Input.BindAction(TEXT("ToggleOrbitMap"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleOrbitMap);
	Input.BindAction(TEXT("MapCycleFocus"), IE_Pressed, Controller, &ACosmPlayerController::OnMapCycleFocus);
	Input.BindAction(TEXT("MapRefit"), IE_Pressed, Controller, &ACosmPlayerController::OnMapRefit);
	Input.BindAction(TEXT("DebugHyperbola"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugHyperbola);
	Input.BindAction(TEXT("DebugTransfer"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugTransfer);
	Input.BindAction(TEXT("DebugTransferWarp"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugTransferWarp);
	Input.BindAction(TEXT("DebugTransferExecute"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugTransferExecute);
	// Shift+N is handled inside OnDebugReentry; a separate Shift+N action
	// also triggered plain-N reentry on the same keypress.
	Input.BindAction(TEXT("DebugReentry"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugReentry);
	Input.BindAction(TEXT("DebugNode"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNode);
	Input.BindAction(TEXT("DebugNodeNext"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNodeNext);
	Input.BindAction(TEXT("DebugNodeStagePrev"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNodeStagePrev);
	Input.BindAction(TEXT("DebugNodeStageNext"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNodeStageNext);
	Input.BindAction(TEXT("DebugNodeExecute"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNodeExecute);
	Input.BindAction(TEXT("DebugNodeProgradePlus"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNodeProgradePlus);
	Input.BindAction(TEXT("DebugNodeProgradeMinus"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNodeProgradeMinus);
	Input.BindAction(TEXT("DebugNodeNormalPlus"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNodeNormalPlus);
	Input.BindAction(TEXT("DebugNodeNormalMinus"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNodeNormalMinus);
	Input.BindAction(TEXT("DebugNodeTimePlus"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNodeTimePlus);
	Input.BindAction(TEXT("DebugNodeTimeMinus"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugNodeTimeMinus);
	Input.BindAction(TEXT("DebugPqsTest"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugPqsTest);
	Input.BindAction(TEXT("DebugDropLanding"), IE_Pressed, Controller, &ACosmPlayerController::OnDebugDropLanding);
	Input.BindAxis(TEXT("MapZoom"), Controller, &ACosmPlayerController::OnMapZoom);

	// While the map owns the pawn the vessel's InputComponent is inactive;
	// these handlers forward flight input to the map's return vessel.
	Input.BindAxis(TEXT("VesselThrottle"), Controller, &ACosmPlayerController::OnMapVesselThrottleAxis);
	Input.BindAxis(TEXT("VesselPitch"), Controller, &ACosmPlayerController::OnMapVesselPitchAxis);
	Input.BindAxis(TEXT("VesselYaw"), Controller, &ACosmPlayerController::OnMapVesselYawAxis);
	Input.BindAxis(TEXT("VesselRoll"), Controller, &ACosmPlayerController::OnMapVesselRollAxis);
	Input.BindAction(TEXT("VesselCutThrottle"), IE_Pressed, Controller, &ACosmPlayerController::OnMapVesselCutThrottle);
	Input.BindAction(TEXT("Jump"), IE_Pressed, Controller, &ACosmPlayerController::OnMapVesselStage);
	Input.BindAction(TEXT("DeployChutes"), IE_Pressed, Controller, &ACosmPlayerController::OnDeployChutes);
	Input.BindAction(TEXT("JettisonFairing"), IE_Pressed, Controller, &ACosmPlayerController::OnJettisonFairing);
	Input.BindAction(TEXT("AircraftGear"), IE_Pressed, Controller, &ACosmPlayerController::OnAircraftLandingGear);
	Input.BindAction(TEXT("AircraftFlaps"), IE_Pressed, Controller, &ACosmPlayerController::OnAircraftFlaps);
	Input.BindAction(TEXT("AircraftBrake"), IE_Pressed, Controller, &ACosmPlayerController::OnAircraftSpeedBrake);
	Input.BindAction(TEXT("AircraftHook"), IE_Pressed, Controller, &ACosmPlayerController::OnAircraftHook);
	Input.BindAction(TEXT("AircraftCanopy"), IE_Pressed, Controller, &ACosmPlayerController::OnAircraftCanopy);
	Input.BindAction(TEXT("AircraftLadder"), IE_Pressed, Controller, &ACosmPlayerController::OnAircraftLadder);
	Input.BindAction(TEXT("AircraftWingFold"), IE_Pressed, Controller, &ACosmPlayerController::OnAircraftWingFold);
	Input.BindAction(TEXT("ToggleManualPhysics"), IE_Pressed, Controller, &ACosmPlayerController::OnMapVesselToggleManual);
	// One binding owns T. Shift is inspected in the handler: a separate
	// Shift+T action fired together with plain T and toggled SAS off while
	// trying to cycle modes.
	Input.BindAction(TEXT("ToggleSAS"), IE_Pressed, Controller, &ACosmPlayerController::OnMapVesselToggleSas);
	Input.BindAction(TEXT("ToggleRCS"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleRcs);
	Input.BindAction(TEXT("MissionMoon"), IE_Pressed, Controller, &ACosmPlayerController::MissionMoonTransfer);
	Input.BindAction(TEXT("MissionCapture"), IE_Pressed, Controller, &ACosmPlayerController::MissionCaptureCurrent);
	Input.BindAction(TEXT("MissionReturn"), IE_Pressed, Controller, &ACosmPlayerController::MissionReturnHome);
	Input.BindAction(TEXT("AutoTransfer"), IE_Pressed, Controller, &ACosmPlayerController::CosmAutoTransfer);
	Input.BindAction(TEXT("ToggleControlPanel"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleControlPanel);
	if (auto* Monitor = Controller->GetWorld()->GetSubsystem<UCosmMonitorSubsystem>())
	{
		Input.BindKey(EKeys::F4, IE_Pressed, Monitor, &UCosmMonitorSubsystem::Toggle);
	}
	Input.BindAction(TEXT("ToggleArchWindow"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleArchWindow);
	Input.BindAction(TEXT("ToggleAeroInfo"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleAeroInfo);
	Input.BindAction(TEXT("ToggleTransferPlanner"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleTransferPlanner);
	Input.BindAction(TEXT("ToggleVisualizationHub"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleVisualizationHub);
	Input.BindAction(TEXT("ToggleColonyScreen"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleColonyScreen);
	Input.BindAction(TEXT("ToggleDevConsole"), IE_Pressed, Controller, &ACosmPlayerController::ToggleDevConsole);
	Input.BindAction(TEXT("ToggleColonyOverview"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleColonyOverview);
	Input.BindAction(TEXT("DebugShowcase"), IE_Pressed, Controller, &ACosmPlayerController::CosmColonyShowcase);
	Input.BindAction(TEXT("Circularize"), IE_Pressed, Controller, &ACosmPlayerController::MissionCircularize);
	Input.BindAction(TEXT("FullThrottle"), IE_Pressed, Controller, &ACosmPlayerController::MissionFullThrottle);
	Input.BindAction(TEXT("PlanTransfer"), IE_Pressed, Controller, &ACosmPlayerController::CosmTransfer);
	Input.BindAction(TEXT("WarpTransfer"), IE_Pressed, Controller, &ACosmPlayerController::CosmTransferWarp);
	Input.BindAction(TEXT("ExecuteTransfer"), IE_Pressed, Controller, &ACosmPlayerController::CosmTransferExecute);
	Input.BindAction(TEXT("ClearTransfer"), IE_Pressed, Controller, &ACosmPlayerController::CosmTransferClear);
	Input.BindAction(TEXT("ToggleLookButton"), IE_Pressed, Controller, &ACosmPlayerController::OnToggleLookButton);
}

bool UCosmInputRouterComponent::IsSlateTextInputFocused()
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

void UCosmInputRouterComponent::ApplyCameraInputMode(const UCosmCameraRigComponent& CameraRig) const
{
	ACosmPlayerController& Controller = *CastChecked<ACosmPlayerController>(GetOwner());
	if (Controller.IsSurveying() || Controller.IsMapMode())
	{
		return;
	}

	const ECosmCameraViewMode EffectiveCameraMode = CameraRig.GetEffectiveMode();
	UE_LOG(LogTemp, Display, TEXT("CosmCam: apply mode=%d eva=%d"),
		static_cast<int32>(EffectiveCameraMode), CameraRig.UsesAnchoredCamera() ? 1 : 0);
	Controller.bSurfaceLookActive = false;
	Controller.bLookMouseValid = false;

	// Cursor is always visible; look is explicit (hold LMB). GameAndUI keeps
	// the control panel clickable while flight axes still reach the pawn.
	Controller.bShowMouseCursor = true;
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	if (GEngine && GEngine->GameViewport)
	{
		InputMode.SetWidgetToFocus(GEngine->GameViewport->GetGameViewportWidget());
	}
	Controller.SetInputMode(InputMode);
	// Keep the cursor but collapse the big panel by default. The CONTROLS
	// button reopens it; leaving it expanded made Slate eat W/S throttle keys.
	Controller.SetVirtualControlPanelOpen(false);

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
				Label, Controller.IsLeftMouseLook() ? TEXT("LMB") : TEXT("RMB")));
	}
}
