#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"

#include "CosmCameraRigComponent.h"
#include "CosmKepler.h"
#include "CosmOriginSubsystem.h"
#include "CosmSignalSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselSimulationSubsystem.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/OutputDeviceNull.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SEditableTextBox.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmReentryProbe, "CosmFoundry.Flight.ReentryProbe", GameplayFlags)

bool FCosmReentryProbe::RunTest(const FString&)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("start a descending atmospheric entry from the sandbox command"),
		[this](ACosmPlayerController& Controller)
	{
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Home)) { return true; }
		auto* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		Controller.CosmReentryTest(0.0f);
		FVector PositionM, VelocityMps;
		if (!TestTrue(TEXT("Manual body state"), !Vessel->IsOnRails()
			&& Vessel->GetBodyRelativeState(Home.Handle, PositionM, VelocityMps))) { return true; }
		FOrbitalElements Orbit;
		if (!TestTrue(TEXT("Bound descending orbit"), (PositionM | VelocityMps) < 0.0
			&& CosmKepler::StateToElements(PositionM, VelocityMps, Home.GM, Home.UniverseTimeSec, Orbit)))
		{
			return true;
		}
		TestEqual(TEXT("Entry at top"), PositionM.Size() - Home.SurfaceRadiusM, Home.AtmosphereTopM, 0.01);
		TestEqual(TEXT("Periapsis"), Orbit.SemiMajorAxisM * (1.0 - Orbit.Eccentricity) - Home.SurfaceRadiusM, 35000.0, 0.1);
		TestEqual(TEXT("Apoapsis"), Orbit.SemiMajorAxisM * (1.0 + Orbit.Eccentricity) - Home.SurfaceRadiusM, 200000.0, 0.1);
		TestTrue(TEXT("Retrograde ignition-free entry"), Vessel->GetSasMode() == ECosmVesselSasMode::Retrograde
			&& Vessel->GetThrottle() == 0.0 && (Vessel->GetPhysicsUpVector() | VelocityMps.GetSafeNormal()) < -0.999);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDevCommandsCompatibility, "CosmFoundry.PlayerController.DevCommands",
	GameplayFlags)

bool FCosmDevCommandsCompatibility::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("running the legacy QA console entry points"), [this](ACosmPlayerController& Controller)
	{
		FOutputDeviceNull Output;
		APawn* Pawn = Controller.GetPawn();
		TestTrue(TEXT("ColonyDemo still dispatches through the controller's Exec interface"),
			Controller.ProcessConsoleExec(TEXT("CosmColonyDemo 1"), Output, Pawn));
		TestTrue(TEXT("SignalRadarDemo still dispatches"),
			Controller.ProcessConsoleExec(TEXT("CosmSignalRadarDemo"), Output, Pawn));
		const auto* Signal = Controller.GetWorld()->GetSubsystem<UCosmSignalSubsystem>();
		int32 RadarCount = 0;
		for (const FCosmSignalTerminal& Terminal : Signal->GetTerminals())
		{
			RadarCount += Terminal.bGroundStation && Terminal.Id.ToString().StartsWith(TEXT("RADAR_"));
		}
		TestEqual(TEXT("The radar demo still registers three stations"), RadarCount, 3);

		const auto* Swarm = Controller.GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>();
		TestTrue(TEXT("SatelliteStress still dispatches its count argument"),
			Controller.ProcessConsoleExec(TEXT("CosmSignalSatelliteStress 12"), Output, Pawn));
		TestEqual(TEXT("The console command deploys the requested count"), Swarm->Num(), 12);
		Controller.CosmSignalSatelliteClear();
		TestEqual(TEXT("The existing C++ facade can clear console-created records"), Swarm->Num(), 0);

		FCosmBodyInfo Home;
		if (GetHomeBody(*this, *Controller.GetWorld(), Home))
		{
			TestTrue(TEXT("ReentryTest still dispatches its altitude argument"),
				Controller.ProcessConsoleExec(TEXT("CosmReentryTest 250"), Output, Pawn));
			const auto* Ship = CastChecked<AVessel>(Pawn);
			TestEqual(TEXT("The reentry probe puts the vessel at the requested altitude in metres"),
				(Ship->GetUniversePosMeters() - Home.UniPosM).Size() - Home.SurfaceRadiusM, 250000.0, 1.0);
		}
		TestTrue(TEXT("DemoExperience still dispatches"),
			Controller.ProcessConsoleExec(TEXT("CosmDemoExperience"), Output, Pawn));
		return true;
	});
	Scenario->AddStep(TEXT("the timed demo reaching its map and satellite step"), [](ACosmPlayerController& Controller)
	{
		const auto* Swarm = Controller.GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>();
		return Controller.IsMapMode() && Swarm->Num() == 120;
	});
	Scenario->AddStep(TEXT("the timed demo cleaning up satellites and returning from the map"),
		[](ACosmPlayerController& Controller)
	{
		const auto* Swarm = Controller.GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>();
		return !Controller.IsMapMode() && Swarm->Num() == 0;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPlayerTextFocus, "CosmFoundry.PlayerController.InputTextFocus",
	GameplayFlags | EAutomationTestFlags::NonNullRHI)

bool FCosmPlayerTextFocus::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("typing flight shortcuts into a focused Slate text box"), [this](ACosmPlayerController& Controller)
	{
		UGameViewportClient* Viewport = GEngine->GameViewport;
		if (!TestNotNull(TEXT("Rendered gameplay viewport"), Viewport))
		{
			return true;
		}
		FSlateApplication& Slate = FSlateApplication::Get();
		const TSharedPtr<SWidget> PreviousFocus = Slate.GetKeyboardFocusedWidget();
		const TSharedRef<SEditableTextBox> TextBox = SNew(SEditableTextBox);
		Viewport->AddViewportWidgetContent(TextBox, 700);
		ON_SCOPE_EXIT
		{
			Viewport->RemoveViewportWidgetContent(TextBox);
			Slate.SetKeyboardFocus(PreviousFocus, EFocusCause::SetDirectly);
		};
		Slate.SetKeyboardFocus(TextBox, EFocusCause::SetDirectly);
		if (!TestTrue(TEXT("The controller detects the focused Slate editor"), Controller.IsSlateTextInputFocused()))
		{
			return true;
		}

		const TPair<FKey, TCHAR> Keys[] = {
			{EKeys::Zero, TEXT('0')}, {EKeys::Six, TEXT('6')}, {EKeys::Seven, TEXT('7')},
			{EKeys::Eight, TEXT('8')}, {EKeys::Nine, TEXT('9')}, {EKeys::M, TEXT('m')}
		};
		const FModifierKeysState Modifiers;
		for (const auto& Key : Keys)
		{
			const FKeyEvent Event(Key.Key, Modifiers, uint32(0), false, Key.Value, 0);
			Slate.ProcessKeyDownEvent(Event);
			TestFalse(FString::Printf(TEXT("%s is not pressed in game input"), *Key.Key.ToString()),
				Controller.IsInputKeyDown(Key.Key));
			Slate.ProcessKeyCharEvent(FCharacterEvent(Key.Value, Modifiers, uint32(0), false));
			Slate.ProcessKeyUpEvent(Event);
		}
		TestEqual(TEXT("All shortcut characters were typed into the editor"), TextBox->GetText().ToString(),
			FString(TEXT("06789m")));
		TestFalse(TEXT("Typing the map shortcut left the player in flight"), Controller.IsMapMode());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPlayerCameraModes, "CosmFoundry.PlayerController.CameraModes", GameplayFlags)

bool FCosmPlayerCameraModes::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("requesting the Free camera from a stable parking orbit"),
		[this](ACosmPlayerController& Controller)
	{
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Home))
		{
			return true;
		}
		auto* Ship = CastChecked<AVessel>(Controller.GetPawn());
		const double RadiusM = Home.SurfaceRadiusM + 220000.0;
		TestTrue(TEXT("The camera test vessel is parked above the atmosphere"),
			Ship->ForceRailsStateAround(Home.Handle, Home.UniPosM + FVector(RadiusM, 0, 0),
				FVector(0, FMath::Sqrt(Home.GM / RadiusM), 0)));
		InvokeAction(*this, Controller, TEXT("PossessNearestVessel"));
		return true;
	});
	Scenario->AddStep(TEXT("checking Free alignment and requesting the Orbital camera"),
		[this](ACosmPlayerController& Controller)
	{
		const auto* Rig = Controller.FindComponentByClass<UCosmCameraRigComponent>();
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("The controller owns a camera rig"), Rig)
			|| !GetHomeBody(*this, *Controller.GetWorld(), Home))
		{
			return true;
		}
		const auto* Ship = CastChecked<AVessel>(Controller.GetPawn());
		const FVector SurfaceUp = (Ship->GetUniversePosMeters() - Home.UniPosM).GetSafeNormal();
		const FVector ViewUp = Controller.GetControlRotation().RotateVector(FVector::UpVector);
		TestTrue(TEXT("Free mode aligns the view with the local surface"),
			Rig->GetEffectiveMode() == ECosmCameraViewMode::Free && FVector::DotProduct(ViewUp, SurfaceUp) > 0.9);
		Controller.AimAnchoredCameraAt(Ship->GetActorLocation() + SurfaceUp * 10000.0);
		TestEqual(TEXT("Aiming above the ship still clamps pitch"), Rig->GetAnchorAngles().Pitch, 70.0, 0.01);
		InvokeAction(*this, Controller, TEXT("PossessNearestVessel"));
		return true;
	});
	Scenario->AddStep(TEXT("checking Orbital alignment and returning from the map"),
		[this](ACosmPlayerController& Controller)
	{
		const auto* Rig = Controller.FindComponentByClass<UCosmCameraRigComponent>();
		const FRotator BeforeMap = Controller.GetControlRotation();
		const FVector ViewUp = BeforeMap.RotateVector(FVector::UpVector);
		TestTrue(TEXT("Orbital mode aligns the view with celestial north"),
			Rig->GetEffectiveMode() == ECosmCameraViewMode::Orbital && ViewUp.Z > 0.9);

		APawn* Ship = Controller.GetPawn();
		auto* Time = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
		Time->SetWarpIndex(1);
		TestEqual(TEXT("The flight time warp preset is active"), Time->GetWarpRateIndex(), 1);
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		TestTrue(TEXT("The map owns the view and resets the time warp preset"),
			Controller.IsMapMode() && Time->GetWarpRateIndex() == 0);
		InvokeAction(*this, Controller, TEXT("PossessNearestVessel"));
		TestTrue(TEXT("The flight camera cycle leaves the map view active"), Controller.IsMapMode());
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		TestTrue(TEXT("Closing the map restores the vessel, camera, origin focus and warp preset"),
			!Controller.IsMapMode() && Controller.GetPawn() == Ship
			&& Controller.GetControlRotation().Equals(BeforeMap, 0.01)
			&& Controller.GetWorld()->GetSubsystem<UCosmOriginSubsystem>()->GetFocusActor() == Ship
			&& Time->GetWarpRateIndex() == 1);
		Time->SetWarpIndex(0);

		InvokeAction(*this, Controller, TEXT("PossessNearestVessel"));
		TestTrue(TEXT("The next camera mode is Chase"), Rig->GetEffectiveMode() == ECosmCameraViewMode::Chase);
		InvokeAction(*this, Controller, TEXT("PossessNearestVessel"));
		TestTrue(TEXT("Auto selects Orbital again in a stable high orbit"),
			Rig->GetEffectiveMode() == ECosmCameraViewMode::Orbital);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
