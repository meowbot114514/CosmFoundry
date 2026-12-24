// Information visualization (S14): pure screen-space math, telemetry ring, six
// independent windows + F2 hub, KSP-style maneuver handle drag / fine steps,
// rendezvous/docking snapshot and the independent automatic telemetry export.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmTelemetry.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVizMathTest,
	"CosmFoundry.Viz.Math",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVizMathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Handle sensitivity follows map zoom: closer camera -> finer control; far -> coarser.
	const double Near = CosmVisualizationMath::ManeuverHandleMpsPerPixel(1000.0, 1080.0, 75.0, 1.0e-5, 2.2e6, 4223.0);
	const double Mid = CosmVisualizationMath::ManeuverHandleMpsPerPixel(10000.0, 1080.0, 75.0, 1.0e-5, 2.2e6, 4223.0);
	const double Far = CosmVisualizationMath::ManeuverHandleMpsPerPixel(100000.0, 1080.0, 75.0, 1.0e-5, 2.2e6, 4223.0);
	TestTrue(TEXT("Sensitivity is positive at a normal map zoom"), Near > 0.0 && Mid > Near && Far > Mid);
	TestTrue(TEXT("Zooming out by 10x scales sensitivity by ~10x"), FMath::IsNearlyEqual(Far, Mid * 10.0, Mid * 0.01));
	// Wider FOV shows more world per pixel -> larger delta-v per pixel.
	const double WideFov = CosmVisualizationMath::ManeuverHandleMpsPerPixel(10000.0, 1080.0, 100.0, 1.0e-5, 2.2e6, 4223.0);
	const double NarrowFov = CosmVisualizationMath::ManeuverHandleMpsPerPixel(10000.0, 1080.0, 40.0, 1.0e-5, 2.2e6, 4223.0);
	TestTrue(TEXT("Wider FOV increases per-pixel sensitivity"), WideFov > NarrowFov);
	// Degenerate inputs are safe.
	TestEqual(TEXT("Zero camera distance is rejected"), CosmVisualizationMath::ManeuverHandleMpsPerPixel(0.0, 1080.0, 75.0, 1.0e-5, 2.2e6, 4223.0), 0.0);
	TestEqual(TEXT("Zero view height is rejected"), CosmVisualizationMath::ManeuverHandleMpsPerPixel(1000.0, 0.0, 75.0, 1.0e-5, 2.2e6, 4223.0), 0.0);
	// Clamps keep extreme zoom values usable.
	const double ExtremeOut = CosmVisualizationMath::ManeuverHandleMpsPerPixel(1.0e12, 1080.0, 75.0, 1.0e-5, 1.0, 1.0e6);
	const double ExtremeIn = CosmVisualizationMath::ManeuverHandleMpsPerPixel(1.0e-4, 1080.0, 5.0, 1.0e-5, 1.0e12, 1.0);
	TestTrue(TEXT("Extreme zoom out clamps to 2000 m/s per pixel"), FMath::IsNearlyEqual(ExtremeOut, 2000.0, 1.0e-6));
	TestTrue(TEXT("Extreme zoom in clamps to 0.01 m/s per pixel"), FMath::IsNearlyEqual(ExtremeIn, 0.01, 1.0e-6));

	// Fine modifier ladder.
	TestEqual(TEXT("No modifier"), CosmVisualizationMath::FineModifierScale(false, false), 1.0);
	TestEqual(TEXT("Shift is x0.1"), CosmVisualizationMath::FineModifierScale(true, false), 0.1);
	TestEqual(TEXT("Ctrl is x0.01"), CosmVisualizationMath::FineModifierScale(false, true), 0.01);
	TestEqual(TEXT("Shift+Ctrl is x0.001"), CosmVisualizationMath::FineModifierScale(true, true), 0.001);
	TestTrue(TEXT("Drag delta is linear in pixels, sensitivity and modifier"),
		FMath::IsNearlyEqual(CosmVisualizationMath::HandleDragDeltaMps(12.0, 3.0, 0.1), 3.6, 1.0e-9));

	// Overlay flag helpers round-trip every named flag; defaults preserve legacy layers.
	FCosmMapOverlayFlags Flags;
	TestTrue(TEXT("Legacy overlays default on"), Flags.bVesselOrbits && Flags.bManeuverPreview && Flags.bTransferArcs);
	TestTrue(TEXT("New overlays default off"), !Flags.bTrail && !Flags.bGroundTrack && !Flags.bSoiRings && !Flags.bTargetVectors && !Flags.bDockPorts);
	for (int32 I = 0; I < static_cast<int32>(ECosmMapOverlay::Count); ++I)
	{
		const ECosmMapOverlay Overlay = static_cast<ECosmMapOverlay>(I);
		const bool bOriginal = CosmMapOverlayGet(Flags, Overlay);
		CosmMapOverlaySet(Flags, Overlay, !bOriginal);
		TestEqual(*FString::Printf(TEXT("Overlay %d toggles"), I), CosmMapOverlayGet(Flags, Overlay), !bOriginal);
		CosmMapOverlaySet(Flags, Overlay, bOriginal);
		TestEqual(*FString::Printf(TEXT("Overlay %d restores"), I), CosmMapOverlayGet(Flags, Overlay), bOriginal);
	}

	// Fixed-capacity telemetry ring keeps chronological order.
	FCosmVizSampleRing Ring;
	for (int32 I = 0; I < FCosmVizSampleRing::Capacity + 7; ++I)
	{
		FCosmTelemetrySample Sample;
		Sample.EpochSec = static_cast<double>(I);
		Ring.Add(Sample);
	}
	TestEqual(TEXT("Ring holds its fixed capacity"), Ring.Num(), static_cast<int32>(FCosmVizSampleRing::Capacity));
	TestEqual(TEXT("Oldest retained sample is the eighth"), Ring.At(0).EpochSec, 7.0);
	TestEqual(TEXT("Newest sample is last"), Ring.Latest().EpochSec, static_cast<double>(FCosmVizSampleRing::Capacity + 6));

	// Display units only change presentation; internal SI values never change.
	TestTrue(TEXT("Metric lengths convert metres to km"),
		FMath::IsNearlyEqual(CosmDisplayUnits::LengthValue(150000.0, ECosmDisplayUnitSystem::MetricKm), 150.0, 1.0e-9));
	TestTrue(TEXT("SI base keeps metres"),
		FMath::IsNearlyEqual(CosmDisplayUnits::LengthValue(150000.0, ECosmDisplayUnitSystem::SiBase), 150000.0, 1.0e-9));
	TestEqual(TEXT("Metric length formatting"), CosmDisplayUnits::FormatLength(150000.0, ECosmDisplayUnitSystem::MetricKm, 1), FString(TEXT("150.0 km")));
	TestEqual(TEXT("SI length formatting"), CosmDisplayUnits::FormatLength(150000.0, ECosmDisplayUnitSystem::SiBase, 1), FString(TEXT("150000.0 m")));
	TestEqual(TEXT("Speeds use m/s in both systems"),
		CosmDisplayUnits::FormatSpeed(4223.0, ECosmDisplayUnitSystem::MetricKm, 0), FString(TEXT("4223 m/s")));
	TestEqual(TEXT("Speeds match in SI mode"),
		CosmDisplayUnits::FormatSpeed(4223.0, ECosmDisplayUnitSystem::SiBase, 0), FString(TEXT("4223 m/s")));
	TestEqual(TEXT("Non-finite lengths render a placeholder"), CosmDisplayUnits::FormatLength(FMath::Sqrt(-1.0), ECosmDisplayUnitSystem::MetricKm, 1), FString(TEXT("--")));
	TestEqual(TEXT("Unit system labels are stable"), FString(CosmDisplayUnits::SystemLabel(ECosmDisplayUnitSystem::SiBase)), FString(TEXT("SI m")));
	return true;
}

#include "CosmGameplayScenario.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmManeuverNode.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmTelemetrySubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerInput.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Widgets/SWindow.h"

using namespace CosmGameplayTest;

namespace
{
	void BuildPortCraft(AVessel& Vessel)
	{
		UVesselDefinition* Craft = NewObject<UVesselDefinition>(&Vessel);
		auto Add = [Craft](const TCHAR* Id, const FVector& PosM)
		{
			UPartDefinition* Part = CosmPartCatalog::CreatePart(Craft, FName(Id));
			if (!Part) { return; }
			FCosmVesselPartInstance& Inst = Craft->Parts.AddDefaulted_GetRef();
			Inst.Part = Part;
			Inst.Stage = 0;
			Inst.RelTransform = FTransform(FQuat::Identity, PosM * 100.0, Part->GetVisualScaleM());
		};
		Add(TEXT("probe_octo"), FVector(0.0, 0.0, 1.2));
		Add(TEXT("docking_s"), FVector(0.0, 0.0, 0.2));
		Add(TEXT("battery_s"), FVector(0.0, 0.0, 1.7));
		Add(TEXT("rcs_thruster"), FVector(0.0, 0.0, 0.7));
		Vessel.ApplyCraftDefinition(Craft);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVizWindowsTest, "CosmFoundry.Flight.VisualizationWindows", GameplayFlags)

bool FCosmVizWindowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		TWeakObjectPtr<AVessel> Target;
		int32 Retries = 0;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]()
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				PC->CloseAllVisualizationPanels();
				if (PC->IsVisualizationHubOpen()) { PC->ToggleVisualizationHub(); }
			}
		}
	});

	Scenario->AddStep(TEXT("F2 opens the visualization hub without switching the engine view mode"),
		[this, Phase = 0, ViewBefore = -1](ACosmPlayerController& Controller) mutable
	{
		if (Phase == 0)
		{
			if (UPlayerInput* Input = Controller.PlayerInput)
			{
				const bool bHasF2DebugBind = Input->DebugExecBindings.ContainsByPredicate(
					[](const FKeyBind& Bind) { return Bind.Key == EKeys::F2; });
				TestFalse(TEXT("F2 has no engine debug exec binding left"), bHasF2DebugBind);
			}
			UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr;
			ViewBefore = Viewport ? static_cast<int32>(Viewport->ViewModeIndex) : -1;
			Controller.CloseAllVisualizationPanels();
			if (Controller.IsVisualizationHubOpen()) { Controller.ToggleVisualizationHub(); }
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::F2, IE_Pressed, 1.0f));
			Phase = 1;
			return false;
		}
		if (Phase == 1)
		{
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::F2, IE_Released, 0.0f));
			Phase = 2;
			return false;
		}
		TestTrue(TEXT("Pressing F2 opens the visualization hub"), Controller.IsVisualizationHubOpen());
		if (UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr)
		{
			TestEqual(TEXT("F2 does not switch the viewport to unlit view mode"),
				static_cast<int32>(Viewport->ViewModeIndex), ViewBefore);
		}
		return true;
	}, 30.0);

	Scenario->AddStep(TEXT("opening the F2 hub, six independent windows and persisting options"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!Ship || !Time || Time->GetUniverseTime() < 2.0)
		{
			return false;
		}
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		Controller.CloseAllVisualizationPanels();
		if (!Controller.IsVisualizationHubOpen()) { Controller.ToggleVisualizationHub(); }
		TestTrue(TEXT("F2 hub opens"), Controller.IsVisualizationHubOpen());
		TestFalse(TEXT("No panel is open before clicking the hub toggles"), Controller.IsVisualizationOpen());
		for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
		{
			const ECosmVizPanel Panel = static_cast<ECosmVizPanel>(I);
			Controller.OpenVisualizationPanel(Panel);
			TestTrue(*FString::Printf(TEXT("Panel %s opens"), CosmVizPanelShortName(Panel)), Controller.IsVisualizationPanelOpen(Panel));
		}
		TestEqual(TEXT("All independent panels are open at once"), Controller.GetOpenVisualizationPanelCount(),
			static_cast<int32>(ECosmVizPanel::Count));
		TestTrue(TEXT("Panels are reported independently"), Controller.IsVisualizationOpen());

		// Positions / collapsed state persist through the controller API.
		Controller.SetVisualizationPanelPosition(ECosmVizPanel::Vessel, FVector2D(44.0, 130.0));
		TestEqual(TEXT("Panel X position is stored"), Controller.GetVisualizationPanelPosition(ECosmVizPanel::Vessel).X, 44.0, 0.001);
		TestEqual(TEXT("Panel Y position is stored"), Controller.GetVisualizationPanelPosition(ECosmVizPanel::Vessel).Y, 130.0, 0.001);
		Controller.SetVisualizationPanelCollapsed(ECosmVizPanel::Orbit, true);
		TestTrue(TEXT("Panel collapse state is stored"), Controller.IsVisualizationPanelCollapsed(ECosmVizPanel::Orbit));
		Controller.SetVisualizationPanelCollapsed(ECosmVizPanel::Orbit, false);

		// Map overlay flags toggle independently.
		const bool bBefore = Controller.GetMapOverlayFlag(ECosmMapOverlay::Trail);
		Controller.ToggleMapOverlay(ECosmMapOverlay::Trail);
		TestEqual(TEXT("Trail overlay toggles"), Controller.GetMapOverlayFlag(ECosmMapOverlay::Trail), !bBefore);
		Controller.SetMapOverlayFlag(ECosmMapOverlay::Trail, true);
		TestTrue(TEXT("Trail overlay can be forced on"), Controller.GetMapOverlayFlag(ECosmMapOverlay::Trail));
		Controller.SetMapOverlayFlag(ECosmMapOverlay::GroundTrack, true);
		TestTrue(TEXT("Ground track overlay can be forced on"), Controller.GetMapOverlayFlag(ECosmMapOverlay::GroundTrack));

		Controller.CloseVisualizationPanel(ECosmVizPanel::Maneuver);
		TestFalse(TEXT("A closed panel reports closed"), Controller.IsVisualizationPanelOpen(ECosmVizPanel::Maneuver));
		TestEqual(TEXT("Remaining panels stay open"), Controller.GetOpenVisualizationPanelCount(),
			static_cast<int32>(ECosmVizPanel::Count) - 1);
		Controller.CloseAllVisualizationPanels();

		// Named layout presets (configurable info windows): save / restore / delete.
		Controller.SetVisualizationPanelPosition(ECosmVizPanel::Vessel, FVector2D(44.0, 130.0));
		Controller.SetVisualizationPanelCollapsed(ECosmVizPanel::Orbit, true);
		Controller.SetMapOverlayFlag(ECosmMapOverlay::Trail, true);
		Controller.SetDisplayUnitSystem(ECosmDisplayUnitSystem::SiBase);
		TestTrue(TEXT("Layout preset saves"), Controller.SaveVisualizationPreset(TEXT("test_layout")));
		TestTrue(TEXT("Saved preset is listed"), Controller.ListVisualizationPresets().Contains(TEXT("test_layout")));
		Controller.SetVisualizationPanelPosition(ECosmVizPanel::Vessel, FVector2D(111.0, 222.0));
		Controller.SetVisualizationPanelCollapsed(ECosmVizPanel::Orbit, false);
		Controller.SetMapOverlayFlag(ECosmMapOverlay::Trail, false);
		Controller.SetDisplayUnitSystem(ECosmDisplayUnitSystem::MetricKm);
		TestTrue(TEXT("Layout preset loads"), Controller.LoadVisualizationPreset(TEXT("test_layout")));
		TestEqual(TEXT("Preset restores panel X"), Controller.GetVisualizationPanelPosition(ECosmVizPanel::Vessel).X, 44.0, 0.001);
		TestEqual(TEXT("Preset restores panel Y"), Controller.GetVisualizationPanelPosition(ECosmVizPanel::Vessel).Y, 130.0, 0.001);
		TestTrue(TEXT("Preset restores collapse state"), Controller.IsVisualizationPanelCollapsed(ECosmVizPanel::Orbit));
		TestTrue(TEXT("Preset restores overlay flags"), Controller.GetMapOverlayFlag(ECosmMapOverlay::Trail));
		TestTrue(TEXT("Preset restores the unit preference"), Controller.GetDisplayUnitSystem() == ECosmDisplayUnitSystem::SiBase);
		TestFalse(TEXT("Unknown preset is rejected"), Controller.LoadVisualizationPreset(TEXT("missing_preset")));
		TestFalse(TEXT("Empty preset name is rejected"), Controller.SaveVisualizationPreset(TEXT(""), nullptr));
		TestTrue(TEXT("Preset deletes"), Controller.DeleteVisualizationPreset(TEXT("test_layout")));
		TestFalse(TEXT("Deleted preset is no longer listed"), Controller.ListVisualizationPresets().Contains(TEXT("test_layout")));
		Controller.SetVisualizationPanelCollapsed(ECosmVizPanel::Orbit, false);
		Controller.SetMapOverlayFlag(ECosmMapOverlay::Trail, true);
		Controller.SetDisplayUnitSystem(ECosmDisplayUnitSystem::MetricKm);
		Controller.SetVisualizationPanelPosition(ECosmVizPanel::Vessel, FVector2D(44.0, 130.0));
		TestEqual(TEXT("Close all closes every panel"), Controller.GetOpenVisualizationPanelCount(), 0);
		Controller.ToggleVisualizationHub();
		TestFalse(TEXT("The hub itself closes"), Controller.IsVisualizationHubOpen());
		return true;
	}, 60.0);

	Scenario->AddStep(TEXT("window priority, hub Z-order and click-through hit testing"),
		[this, StartWall=0.0, SettleFrames=0](ACosmPlayerController& Controller) mutable
	{
		Controller.OpenVisualizationPanel(ECosmVizPanel::Vessel);
		Controller.OpenVisualizationPanel(ECosmVizPanel::Orbit);
		Controller.OpenVisualizationPanel(ECosmVizPanel::Autopilot);
		if (!Controller.IsVisualizationHubOpen()) { Controller.ToggleVisualizationHub(); }
		Controller.SetVisualizationPanelPosition(ECosmVizPanel::Vessel, FVector2D(20.0, 140.0));
		Controller.SetVisualizationPanelPosition(ECosmVizPanel::Orbit, FVector2D(20.0, 140.0));
		Controller.SetVisualizationPanelPosition(ECosmVizPanel::Autopilot, FVector2D(360.0, 140.0));
		Controller.RaiseVisualizationPanel(ECosmVizPanel::Vessel);
		TestEqual(TEXT("Raising keeps the three windows open"), Controller.GetOpenVisualizationPanelCount(), 3);
		// Let Slate repaint/re-order the viewport overlay hit-test grid after the Z-order change.
		if (SettleFrames < 4) { ++SettleFrames; return false; }
		auto CleanupPanels = [&Controller]()
		{
			Controller.CloseAllVisualizationPanels();
			if (Controller.IsVisualizationHubOpen()) { Controller.ToggleVisualizationHub(); }
		};
		if (!FSlateApplication::IsInitialized() || !GEngine || !GEngine->GameViewport)
		{
			AddInfo(TEXT("Slate hit test skipped: no Slate viewport"));
			CleanupPanels();
			return true;
		}
		const TSharedPtr<SWidget> HubWidget = Controller.GetVisualizationHubWidget();
		const TSharedPtr<SWidget> AutoWidget = Controller.GetVisualizationPanelContentWidget(ECosmVizPanel::Autopilot);
		const TSharedPtr<SWidget> VesselWidget = Controller.GetVisualizationPanelContentWidget(ECosmVizPanel::Vessel);
		if (!HubWidget.IsValid() || !AutoWidget.IsValid() || !VesselWidget.IsValid())
		{
			TestTrue(TEXT("Hub and visualization panel widgets exist"), false);
			CleanupPanels();
			return true;
		}
		const FGeometry& HubGeo = HubWidget->GetCachedGeometry();
		const FGeometry& AutoGeo = AutoWidget->GetCachedGeometry();
		if (HubGeo.GetAbsoluteSize().X < 10.0f || AutoGeo.GetAbsoluteSize().X < 10.0f)
		{
			if (StartWall == 0.0) { StartWall = FPlatformTime::Seconds(); }
			if (FPlatformTime::Seconds() - StartWall < 5.0) { return false; }
			AddInfo(TEXT("Slate hit test skipped: window geometry not laid out"));
			CleanupPanels();
			return true;
		}
		const TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow();
		if (!Window.IsValid())
		{
			AddInfo(TEXT("Slate hit test skipped: no viewport window"));
			CleanupPanels();
			return true;
		}
		const TArray<TSharedRef<SWindow>> Windows = { Window.ToSharedRef() };
		// Autopilot sits at (360,140) and Vessel at (20,140): the right side of the
		// lower-Z Autopilot panel is not covered by the raised Vessel window and
		// must still be the hit target (the old full-viewport Visible host blocked it).
		auto DeepestWidget = [](const FWidgetPath& Path) -> const SWidget*
		{
			return Path.Widgets.Num() > 0 ? &Path.Widgets.Last().Widget.Get() : nullptr;
		};
		const FVector2D AutoScreen = AutoGeo.LocalToAbsolute(FVector2D(AutoGeo.GetLocalSize().X - 90.0f, 120.0f));
		const FWidgetPath AutoPath = FSlateApplication::Get().LocateWindowUnderMouse(AutoScreen, Windows, true, 0);
		TestTrue(TEXT("Lower visualization window receives clicks outside the raised window"),
			DeepestWidget(AutoPath) == AutoWidget.Get());
		// Overlap x=360..540 belongs to both windows; the raised Vessel must win there.
		const FVector2D OverlapScreen = AutoGeo.LocalToAbsolute(FVector2D(90.0f, 160.0f));
		const FWidgetPath OverlapPath = FSlateApplication::Get().LocateWindowUnderMouse(OverlapScreen, Windows, true, 0);
		TestTrue(TEXT("Raised window sits above the overlapping lower window"),
			DeepestWidget(OverlapPath) == VesselWidget.Get());
		// The F2 hub strip stays clickable above every open window.
		const FVector2D HubScreen = HubGeo.LocalToAbsolute(FVector2D(188.0f, 19.0f)); // ORBIT toggle
		const FWidgetPath HubPath = FSlateApplication::Get().LocateWindowUnderMouse(HubScreen, Windows, true, 0);
		TestTrue(TEXT("F2 hub is the hit target over its ORBIT button"),
			DeepestWidget(HubPath) == HubWidget.Get());
		CleanupPanels();
		return true;
	}, 60.0);

	Scenario->AddStep(TEXT("collecting telemetry and starting a mission script"),
		[this](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(&Controller);
		if (!Ship || !Telemetry)
		{
			return true;
		}
		if (Telemetry->GetSampleCount(Ship->GetPersistentId()) < 2)
		{
			return false;
		}
		FString Error;
		UCosmFlightControlSubsystem* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		if (!TestTrue(TEXT("Mission script starts for the autopilot snapshot"),
			Control && Control->StartMissionScript(*Ship, TEXT("WAIT 5"), Error)))
		{
			AddInfo(Error);
		}
		return true;
	}, 60.0);

	Scenario->AddStep(TEXT("snapshot fields, autopilot ownership and independent auto-export files"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(&Controller);
		if (!Ship || !Telemetry)
		{
			return true;
		}
		UCosmFlightControlSubsystem* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		const auto& LiveState = Control->ReadState(Ship);
		const bool bScriptEvent = Telemetry->GetEvents().ContainsByPredicate([Ship](const FCosmTelemetryEvent& Ev)
		{
			return Ev.VesselId == Ship->GetPersistentId() && Ev.KindText == TEXT("SCRIPT");
		});
		if (!LiveState.Mission.IsSet() || !LiveState.Mission->IsRunning() || !bScriptEvent)
		{
			if (++State->Retries > 600)
			{
				AddError(TEXT("Timed out waiting for the SCRIPT telemetry event after starting the script"));
				return true;
			}
			return false;
		}
		Telemetry->SetAutoExportEnabled(true);
		Telemetry->InvalidateSnapshot();
		const FCosmVisualizationSnapshot Snap = Telemetry->BuildSnapshot(Controller);
		TestTrue(TEXT("Snapshot builds for the controlled vessel"), Snap.bValid && Snap.Vessel.bValid);
		TestTrue(TEXT("Vessel state is finite"), FMath::IsFinite(Snap.Vessel.AltitudeM) && FMath::IsFinite(Snap.Vessel.OrbitalSpeedMps)
			&& FMath::IsFinite(Snap.Vessel.MassKg) && Snap.Vessel.MassKg > 0.0 && Snap.Vessel.OrbitalSpeedMps > 0.0);
		TestTrue(TEXT("Stage table and delta-v are populated"), Snap.Vessel.Stages.Num() >= 1 && Snap.Vessel.TotalDeltaVMps > 0.0);
		TestTrue(TEXT("Orbit block has elements and outline points"), Snap.Orbit.bValid && Snap.Orbit.CurrentPointsRelM.Num() > 16);
		TestTrue(TEXT("Altitude/speed series and ground track are populated"),
			Snap.Series.AltitudeM.Num() >= 2 && Snap.Series.SpeedMps.Num() >= 2 && Snap.Orbit.GroundLatLon.Num() > 2);
		TestTrue(TEXT("Autopilot block reports the running script"),
			Snap.Autopilot.bOwnsControls && Snap.Autopilot.bScript && Snap.Autopilot.ProgramName.Contains(TEXT("MISSION")));
		TestEqual(TEXT("Nav task matches the active script"), Snap.Nav.TaskKind, FString(TEXT("MISSION SCRIPT")));
		TestTrue(TEXT("Nav recent events list the guidance transition"), Snap.Nav.Recent.Num() >= 1);
		TestTrue(TEXT("Interlock checklist is populated"), Snap.Autopilot.Checks.Num() >= 4);
		TestTrue(TEXT("Overlay flags are copied into the snapshot"),
			Snap.Overlays.bTrail && Snap.Overlays.bGroundTrack);
		TestTrue(TEXT("Snapshot carries contract validity, model and state version"),
			Snap.Validity == ECosmDataValidity::Valid && Snap.ModelVersion == CosmFlightContracts::ModelVersion()
				&& Snap.SourceStateVersion == Control->GetStateVersionFor(Ship) && Snap.SourceStateVersion >= 1
				&& Snap.DataAgeSec >= 0.0 && FMath::IsFinite(Snap.DataAgeSec));
		TestTrue(TEXT("Snapshot captures the display unit preference"), Snap.DisplayUnits == Controller.GetDisplayUnitSystem());
		TestTrue(TEXT("Snapshot carries Monte Carlo uncertainty with explicit statistics"),
			Snap.Uncertainty.bEnabled && Snap.Uncertainty.SampleCount >= 4
				&& FMath::IsNearlyEqual(Snap.Uncertainty.ConfidenceLevel, 0.95, 1.0e-6)
				&& !Snap.Uncertainty.Method.IsEmpty() && !Snap.Uncertainty.ModelAssumption.IsEmpty()
				&& Snap.Uncertainty.HorizonSec > 0.0 && Snap.Uncertainty.PositionSigmaM > 0.0
				&& Snap.Uncertainty.EnvelopeRadiusM.Num() > 1 && Snap.Uncertainty.VelocitySigmaMps >= 0.0);
		{
			FCosmUncertaintySummary UncertaintySummary;
			UncertaintySummary.bEnabled = Snap.Uncertainty.bEnabled;
			UncertaintySummary.SampleCount = Snap.Uncertainty.SampleCount;
			UncertaintySummary.ConfidenceLevel = Snap.Uncertainty.ConfidenceLevel;
			UncertaintySummary.Method = Snap.Uncertainty.Method;
			UncertaintySummary.ModelAssumption = Snap.Uncertainty.ModelAssumption;
			TestTrue(TEXT("Uncertainty summary passes the publishability gate"), UncertaintySummary.IsPublishable());
		}
		TestTrue(TEXT("Nav carries a decision explanation"), Snap.Nav.Explanation.Num() >= 2
			&& Snap.Nav.Explanation[0].Contains(TEXT("WHY")));

		// Display units are presentation-only and persist through the controller.
		Controller.SetDisplayUnitSystem(ECosmDisplayUnitSystem::SiBase);
		const FCosmVisualizationSnapshot SiSnap = Telemetry->BuildSnapshot(Controller);
		TestTrue(TEXT("SI display preference is captured in the snapshot"),
			SiSnap.DisplayUnits == ECosmDisplayUnitSystem::SiBase && SiSnap.Vessel.AltitudeM == Snap.Vessel.AltitudeM);
		Controller.SetDisplayUnitSystem(ECosmDisplayUnitSystem::MetricKm);
		TestTrue(TEXT("Display units restore to metric"), Controller.GetDisplayUnitSystem() == ECosmDisplayUnitSystem::MetricKm);

		// Time cursor linkage: past from telemetry/prediction, future from orbit prediction.
		Controller.SetVizCursorRelSec(-1.0);
		const FCosmVisualizationSnapshot PastCursor = Telemetry->BuildSnapshot(Controller);
		TestTrue(TEXT("Past time cursor resolves a finite position and readout"),
			FMath::IsNearlyEqual(PastCursor.CursorRelSec, -1.0, 1.0e-6) && PastCursor.Series.bHasCursor && PastCursor.Orbit.bHasCursorPos
				&& PastCursor.Series.CursorSpeedMps > 0.0 && PastCursor.Orbit.CursorPosRelM.Size() > 1.0e5);
		Controller.SetVizCursorRelSec(30.0);
		const FCosmVisualizationSnapshot FutureCursor = Telemetry->BuildSnapshot(Controller);
		TestTrue(TEXT("Future time cursor resolves from the orbit prediction"),
			FMath::IsNearlyEqual(FutureCursor.CursorRelSec, 30.0, 1.0e-6) && FutureCursor.Series.bHasCursor
				&& FutureCursor.Orbit.bHasCursorPos && FutureCursor.Series.CursorAltitudeM > 0.0
				&& FutureCursor.Series.CursorSpeedMps > 0.0);
		TestTrue(TEXT("Past and future cursor markers are distinct"), !PastCursor.Orbit.CursorPosRelM.Equals(FutureCursor.Orbit.CursorPosRelM, 1.0));
		Controller.SetVizCursorRelSec(10000.0);
		TestEqual(TEXT("Time cursor clamps to +300 s"), Controller.GetVizCursorRelSec(), 300.0);
		Controller.SetVizCursorRelSec(-10000.0);
		TestEqual(TEXT("Time cursor clamps to -300 s"), Controller.GetVizCursorRelSec(), -300.0);
		Controller.SetVizCursorRelSec(0.0);
		const FCosmVisualizationSnapshot NowCursor = Telemetry->BuildSnapshot(Controller);
		TestFalse(TEXT("Cursor at now draws no off-now marker"), NowCursor.Series.bHasCursor || NowCursor.Orbit.bHasCursorPos);

		// Independent automatic disk export (does not use the opt-in flight recorder).
		Telemetry->FlushExports();
		const FString SamplePath = Telemetry->GetSampleLogPath();
		const FString EventPath = Telemetry->GetEventLogPath();
		const FString SummaryPath = Telemetry->GetSummaryPath();
		TestTrue(TEXT("Sample log is written under Saved/Telemetry/Flights"),
			SamplePath.Contains(TEXT("Telemetry/Flights")) || SamplePath.Contains(TEXT("Telemetry\\Flights")));
		TestTrue(TEXT("Sample CSV exists"), IFileManager::Get().FileExists(*SamplePath));
		TestTrue(TEXT("Event CSV exists"), IFileManager::Get().FileExists(*EventPath));
		TestTrue(TEXT("Summary JSON exists"), IFileManager::Get().FileExists(*SummaryPath));
		TestTrue(TEXT("Exported sample rows increased"), Telemetry->GetExportedSampleRows() >= 2);
		TestTrue(TEXT("Exported event rows increased"), Telemetry->GetExportedEventRows() >= 1);
		FString SampleCsv, EventCsv, SummaryJson;
		FFileHelper::LoadFileToString(SampleCsv, *SamplePath);
		FFileHelper::LoadFileToString(EventCsv, *EventPath);
		FFileHelper::LoadFileToString(SummaryJson, *SummaryPath);
		TestTrue(TEXT("Sample CSV has the telemetry header and vessel rows"),
			SampleCsv.Contains(TEXT("universe_sec")) && SampleCsv.Contains(TEXT("guidance_kind"))
				&& SampleCsv.Contains(Ship->GetName()));
		TestTrue(TEXT("Event CSV has the event header and a SCRIPT row"),
			EventCsv.Contains(TEXT("kind")) && EventCsv.Contains(TEXT("SCRIPT")));
		TestTrue(TEXT("Event CSV associates events with resource columns"),
			EventCsv.Contains(TEXT("mass_kg")) && EventCsv.Contains(TEXT("fuel_kg")));
		TestTrue(TEXT("Summary JSON reports the schema"), SummaryJson.Contains(TEXT("\"schema\": 1")));

		// Cancelling from the autopilot window releases control.
		Controller.VizCancelAutopilot();
		TestFalse(TEXT("VizCancelAutopilot stops the mission script"), Control->ReadState(Ship).OwnsFlightControls());
		return true;
	}, 60.0);

	Scenario->AddStep(TEXT("fine P/N/R steps, KSP-style handle drag and maneuver snapshot"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(&Controller);
		if (!Ship || !Telemetry)
		{
			return true;
		}
		Controller.CosmNode();
		FCosmManeuverNode Node;
		if (!Controller.GetSelectedManeuverNode(Node))
		{
			if (++State->Retries > 120) { AddError(TEXT("Maneuver node was not created")); return true; }
			return false;
		}
		// Fine step ladder: 50, 10, 5, 1, 0.1 m/s.
		Controller.SetManeuverStepIndex(4);
		TestEqual(TEXT("Finest step is 0.1 m/s"), Controller.GetManeuverStepMps(), 0.1, 1.0e-9);
		const double P0 = Node.ProgradeMps;
		Controller.AdjustManeuverNodeByStep(0, 1.0);
		TestTrue(TEXT("A +1 step adds 0.1 m/s prograde"), Controller.GetSelectedManeuverNode(Node) && FMath::IsNearlyEqual(Node.ProgradeMps, P0 + 0.1, 1.0e-4));
		Controller.SetManeuverStepIndex(2);
		TestEqual(TEXT("Middle step is 5 m/s"), Controller.GetManeuverStepMps(), 5.0, 1.0e-9);
		const double P1 = Node.ProgradeMps;
		Controller.AdjustManeuverNodeByStep(0, 1.0);
		TestTrue(TEXT("A +1 step at index 2 adds 5 m/s"), Controller.GetSelectedManeuverNode(Node) && FMath::IsNearlyEqual(Node.ProgradeMps, P1 + 5.0, 1.0e-4));
		const double N0 = Node.NormalMps;
		Controller.SetManeuverStepIndex(3);
		TestEqual(TEXT("Fine step is 1 m/s"), Controller.GetManeuverStepMps(), 1.0, 1.0e-9);
		Controller.AdjustManeuverNodeByStep(1, -1.0);
		TestTrue(TEXT("Normal fine step is applied"), Controller.GetSelectedManeuverNode(Node) && FMath::IsNearlyEqual(Node.NormalMps, N0 - 1.0, 1.0e-4));
		Controller.CycleManeuverStep();
		TestEqual(TEXT("Cycle advances to the next step index"), Controller.GetManeuverStepIndex(), 4);
		Controller.SetManeuverStepIndex(3);

		// Dragging the prograde handle: 4 px * 10 m/s/px = +40 m/s (scaled by fine modifiers).
		const double Scale = Controller.GetManeuverFineModifierScale();
		const double P2 = Node.ProgradeMps;
		TestTrue(TEXT("Prograde handle drag starts"), Controller.BeginManeuverHandleDrag(0, FVector2D(200.0, 200.0), FVector2D(1.0, 0.0), 10.0));
		TestTrue(TEXT("Handle drag is active"), Controller.IsManeuverHandleDragging() && Controller.GetManeuverHandleAxis() == 0);
		Controller.UpdateManeuverHandleDrag(FVector2D(204.0, 200.0));
		TestTrue(TEXT("Dragging prograde outward raises prograde dV"),
			Controller.GetSelectedManeuverNode(Node) && FMath::IsNearlyEqual(Node.ProgradeMps, P2 + 40.0 * Scale, 0.01));
		Controller.EndManeuverHandleDrag(false);
		TestFalse(TEXT("Handle drag ends on release"), Controller.IsManeuverHandleDragging());

		// Dragging the retrograde handle outward lowers prograde dV.
		const double P3 = Node.ProgradeMps;
		TestTrue(TEXT("Retrograde handle drag starts"), Controller.BeginManeuverHandleDrag(1, FVector2D(200.0, 200.0), FVector2D(-1.0, 0.0), 10.0));
		Controller.UpdateManeuverHandleDrag(FVector2D(195.0, 200.0));
		TestTrue(TEXT("Dragging retrograde outward lowers prograde dV"),
			Controller.GetSelectedManeuverNode(Node) && FMath::IsNearlyEqual(Node.ProgradeMps, P3 - 50.0 * Scale, 0.01));
		Controller.EndManeuverHandleDrag(false);

		// Cancel restores the starting value.
		const double N1 = Node.NormalMps;
		TestTrue(TEXT("Normal handle drag starts"), Controller.BeginManeuverHandleDrag(2, FVector2D(200.0, 200.0), FVector2D(0.0, 1.0), 10.0));
		Controller.UpdateManeuverHandleDrag(FVector2D(200.0, 210.0));
		TestTrue(TEXT("Dragging normal outward raises normal dV"),
			Controller.GetSelectedManeuverNode(Node) && FMath::IsNearlyEqual(Node.NormalMps, N1 + 100.0 * Scale, 0.01));
		Controller.EndManeuverHandleDrag(true);
		TestTrue(TEXT("Cancelled drag restores the normal component"),
			Controller.GetSelectedManeuverNode(Node) && FMath::IsNearlyEqual(Node.NormalMps, N1, 1.0e-6));

		// Snapshot carries the node, result orbit and budget.
		Telemetry->InvalidateSnapshot();
		const FCosmVisualizationSnapshot Snap = Telemetry->BuildSnapshot(Controller);
		TestTrue(TEXT("Maneuver snapshot has the node chain"), Snap.Maneuver.bHasNode && Snap.Maneuver.Nodes.Num() >= 1);
		TestTrue(TEXT("Selected node delta-v and budget are positive"), Snap.Maneuver.SelectedTotalDvMps > 0.5 && Snap.Maneuver.AvailableDvMps > 0.0);
		TestTrue(TEXT("Node result orbit outline is generated for the orbit view"),
			Snap.Orbit.bHasNodeResult && Snap.Orbit.ResultPointsRelM.Num() > 16 && Snap.Maneuver.bResultBound);
		TestTrue(TEXT("Orbit schedule includes the upcoming node burn"),
			Snap.Orbit.Schedule.ContainsByPredicate([](const FCosmVizEvent& Ev) { return Ev.Kind == TEXT("NODE BURN"); }));
		Controller.CosmNodeClear();
		TestFalse(TEXT("Clearing removes the node"), Controller.GetSelectedManeuverNode(Node));
		return true;
	}, 60.0);

	Scenario->AddStep(TEXT("rendezvous and docking snapshot with a nearby port target"),
		[this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(&Controller);
		FCosmBodyInfo Home;
		if (!Ship || !Telemetry || !GetHomeBody(*this, World, Home))
		{
			return true;
		}
		AVessel* Target = State->Target.Get();
		if (!Target)
		{
			Target = World.SpawnActor<AVessel>();
			if (!TestNotNull(TEXT("Target vessel spawned"), Target))
			{
				return true;
			}
			State->Target = Target;
			BuildPortCraft(*Ship);
			BuildPortCraft(*Target);
		}
		const double R = Home.SurfaceRadiusM + 220000.0;
		const FVector P(R, 0.0, 0.0);
		const FVector V(0.0, FMath::Sqrt(Home.GM / R), 0.0);
		Ship->ForceRailsStateAround(Home.Handle, Home.UniPosM + P + FVector(4.0, 0.0, 0.0), V);
		Ship->SetActorRotation(FQuat::Identity);
		Target->ForceRailsStateAround(Home.Handle, Home.UniPosM + P + FVector(-2.0, 0.0, 0.0), V);
		Target->SetActorRotation(FQuat(FVector::ForwardVector, UE_DOUBLE_PI));
		Controller.SetNavigationVesselTarget(Target);
		Telemetry->InvalidateSnapshot();
		const FCosmVisualizationSnapshot Snap = Telemetry->BuildSnapshot(Controller);
		TestTrue(TEXT("Rendezvous block finds the vessel target"), Snap.Rendezvous.bHasTarget && Snap.Rendezvous.TargetName == Target->GetName());
		TestTrue(TEXT("Range and relative speed are finite"), FMath::IsFinite(Snap.Rendezvous.RangeM) && Snap.Rendezvous.RangeM > 1.0
			&& FMath::IsFinite(Snap.Rendezvous.RelSpeedMps) && FMath::IsFinite(Snap.Rendezvous.ClosingRateMps));
		TestTrue(TEXT("Relative motion trace is populated"), Snap.Rendezvous.RelTrack.Num() > 2
			&& Snap.Rendezvous.NowIndex > 0 && Snap.Rendezvous.NowIndex < Snap.Rendezvous.RelTrack.Num());
		TestTrue(TEXT("Closest approach is predicted for two bound orbits"),
			Snap.Rendezvous.bHasTca && FMath::IsFinite(Snap.Rendezvous.TcaSec) && FMath::IsFinite(Snap.Rendezvous.TcaMinRangeM));
		TestTrue(TEXT("Docking port pair is matched"), Snap.Rendezvous.bHasPortPair && Snap.Rendezvous.bDocking);
		TestTrue(TEXT("Same-size aligned ports pass their checks"),
			Snap.Rendezvous.bSizeMatch && Snap.Rendezvous.bAlignOk && Snap.Rendezvous.bClosingOk);
		TestTrue(TEXT("A 6 m separation is not yet in latch range"), !Snap.Rendezvous.bRangeOk);
		TestTrue(TEXT("Passive target and free ports are detected"), Snap.Rendezvous.bTargetPassive && Snap.Rendezvous.bPortFree);
		TestEqual(TEXT("Docking checklist has six items"), Snap.Rendezvous.Checks.Num(), 6);
		TestTrue(TEXT("Lateral offset is measured from the ports"), Snap.Rendezvous.LateralOffsetM > 4.0 && FMath::IsFinite(Snap.Rendezvous.AngleErrorDeg));
		Controller.ClearNavigationTarget();
		if (AVessel* Cleanup = State->Target.Get())
		{
			Cleanup->Destroy();
			State->Target.Reset();
		}
		return true;
	}, 60.0);

	AddCommand(Scenario);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
