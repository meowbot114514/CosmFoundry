#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/PlayerCameraManager.h"
#include "CosmGameplayScenario.h"
#include "Cosm3DMapPawn.h"
#include "CosmMapOrbitCache.h"
#include "CosmMapLineComponent.h"
#include "CosmKepler.h"
#include "CosmBuildManager.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmPlanetShellComponent.h"
#include "CosmPlayerController.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputKeyEventArgs.h"
#include "CosmFlightState.h"
#include "Layout/Geometry.h"
#include "Misc/ScopeExit.h"
#include "UnrealClient.h"

using namespace CosmGameplayTest;

namespace
{
	FPointerEvent MakePointerEvent(
		const FVector2D& ScreenPos, const FVector2D& LastScreenPos,
		bool bLeftDown, bool bEffectingLeft)
	{
		TSet<FKey> Pressed;
		if (bLeftDown)
		{
			Pressed.Add(EKeys::LeftMouseButton);
		}
		return FPointerEvent(0, ScreenPos, LastScreenPos, Pressed,
			bEffectingLeft ? EKeys::LeftMouseButton : FKey(), 0.0f, FModifierKeysState());
	}

	const FCosmBodyInfo* FindBodyByName(const TArray<FCosmBodyInfo>& Bodies, const FName Name)
	{
		return Bodies.FindByPredicate([Name](const FCosmBodyInfo& Body)
		{
			return Body.Name == Name;
		});
	}

	void InvokeActionNoFail(ACosmPlayerController& Controller, FName Name)
	{
		const UInputComponent* Input = Controller.InputComponent;
		if (!Input) { return; }
		for (int32 Index = 0; Index < Input->GetNumActionBindings(); ++Index)
		{
			const FInputActionBinding& Binding = Input->GetActionBinding(Index);
			if (Binding.GetActionName() == Name && Binding.KeyEvent == IE_Pressed
				&& Binding.ActionDelegate.IsBound())
			{
				Binding.ActionDelegate.Execute(FKey());
				return;
			}
		}
	}

	void CleanupModes(ACosmPlayerController& Controller)
	{
		if (Controller.IsMapMode())
		{
			InvokeActionNoFail(Controller, TEXT("ToggleOrbitMap"));
		}
		for (int32 Attempt = 0; Attempt < 2 && Controller.IsColonyScreenOpen(); ++Attempt)
		{
			Controller.CosmColonyScreen();
		}
		if (UCosmVabSubsystem* Vab = Controller.GetWorld()
			? Controller.GetWorld()->GetSubsystem<UCosmVabSubsystem>() : nullptr)
		{
			if (Vab->IsInVab()) { Vab->ExitVab(false); }
		}
		if (Controller.IsTransferPlannerOpen())
		{
			Controller.CloseTransferPlanner();
		}
		Controller.CloseAllVisualizationPanels();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVisualizationWindowDragTest,
	"CosmFoundry.Flight.VisualizationWindowDrag",
	GameplayFlags)

bool FCosmVisualizationWindowDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<FVector2D> StartPos = MakeShared<FVector2D>(80.0, 140.0);
	const TSharedRef<FVector2D> DragDelta = MakeShared<FVector2D>(45.0, 70.0);
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				CleanupModes(*PC);
			}
		}
	});
	Scenario->AddStep(TEXT("open two overlapping-order visualization windows"), [this, StartPos](ACosmPlayerController& Controller)
	{
		Controller.CloseAllVisualizationPanels();
		Controller.OpenVisualizationPanel(ECosmVizPanel::Vessel);
		Controller.OpenVisualizationPanel(ECosmVizPanel::Orbit);
		Controller.SetVisualizationPanelPosition(ECosmVizPanel::Vessel, *StartPos);
		Controller.SetVisualizationPanelPosition(ECosmVizPanel::Orbit, FVector2D(340.0, 180.0));
		if (!Controller.IsVisualizationPanelOpen(ECosmVizPanel::Vessel)
			|| !Controller.IsVisualizationPanelOpen(ECosmVizPanel::Orbit))
		{
			return false;
		}
		return true;
	});
	Scenario->AddStep(TEXT("dragging a lower-Z window by its title follows the cursor without snapping to centre"),
		[this, StartPos, DragDelta, Frames = 0](ACosmPlayerController& Controller) mutable
	{
		if (Frames < 4) { ++Frames; return false; }
		TSharedPtr<SWidget> Panel = Controller.GetVisualizationPanelContentWidget(ECosmVizPanel::Vessel);
		if (!Panel.IsValid())
		{
			TestTrue(TEXT("Vessel visualization panel widget exists"), false);
			return true;
		}
		const FGeometry& Geo = Panel->GetCachedGeometry();
		if (Geo.GetAbsoluteSize().X < 100.0f)
		{
			if (Frames < 60) { ++Frames; return false; }
			AddInfo(TEXT("Visualization panel geometry was not laid out"));
			return true;
		}
		const FVector2D LocalTitle(60.0, 12.0);
		const FVector2D ScreenStart = Geo.LocalToAbsolute(LocalTitle);
		const FVector2D ScreenEnd = ScreenStart + *DragDelta;

		const FReply Down = Panel->OnMouseButtonDown(Geo, MakePointerEvent(ScreenStart, ScreenStart, true, true));
		TestTrue(TEXT("Mouse down on the title starts the drag"), Down.IsEventHandled());
		const FReply Move = Panel->OnMouseMove(Geo, MakePointerEvent(ScreenEnd, ScreenStart, true, false));
		TestTrue(TEXT("Mouse move is consumed while dragging"), Move.IsEventHandled());
		Panel->OnMouseButtonUp(Geo, MakePointerEvent(ScreenEnd, ScreenEnd, false, true));

		const FVector2D EndPos = Controller.GetVisualizationPanelPosition(ECosmVizPanel::Vessel);
		const FVector2D Expected = *StartPos + *DragDelta;
		TestTrue(FString::Printf(TEXT("Dragged panel moved by the cursor delta (got %.1f,%.1f expected %.1f,%.1f)"),
			EndPos.X, EndPos.Y, Expected.X, Expected.Y),
			FVector2D::DistSquared(EndPos, Expected) < 4.0);
		TestTrue(TEXT("Dragged panel did not jump to the viewport centre"),
			FVector2D::DistSquared(EndPos, *StartPos) > 100.0);
		Controller.CloseAllVisualizationPanels();
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmTransferPlannerDragTest,
	"CosmFoundry.Flight.TransferPlannerDrag",
	GameplayFlags)

bool FCosmTransferPlannerDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<FVector2D> DragDelta = MakeShared<FVector2D>(48.0, 62.0);
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				CleanupModes(*PC);
			}
		}
	});
	Scenario->AddStep(TEXT("open the transfer planner on a nearby moon"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home, Moon;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		TArray<FCosmBodyInfo> Bodies;
		World.GetSubsystem<UCosmOrbitSubsystem>()->GetAllBodies(Bodies);
		const FCosmBodyInfo* Found = FindBodyByName(Bodies, TEXT("Dustmoon"));
		if (!TestNotNull(TEXT("Dustmoon target exists"), Found)) { return true; }
		Moon = *Found;
		Controller.OpenTransferPlanner(Moon.Handle);
		return true;
	});
	Scenario->AddStep(TEXT("dragging the transfer planner title bar moves the panel"),
		[this, DragDelta, Frames = 0](ACosmPlayerController& Controller) mutable
	{
		if (Frames < 6) { ++Frames; return false; }
		if (!Controller.IsTransferPlannerOpen())
		{
			if (Frames < 90) { ++Frames; return false; }
			TestTrue(TEXT("Transfer planner opened"), false);
			return true;
		}
		TSharedPtr<SWidget> Panel = Controller.GetTransferPlannerPanelWidget();
		if (!Panel.IsValid())
		{
			if (Frames < 90) { ++Frames; return false; }
			TestTrue(TEXT("Transfer planner panel widget exists"), false);
			return true;
		}
		const FGeometry& Geo = Panel->GetCachedGeometry();
		if (Geo.GetAbsoluteSize().X < 100.0f)
		{
			if (Frames < 90) { ++Frames; return false; }
			AddInfo(TEXT("Transfer planner geometry was not laid out"));
			return true;
		}
		const FVector2D StartPos = Controller.GetTransferPlannerWindowPosition();
		const FVector2D ScreenStart = Geo.LocalToAbsolute(FVector2D(90.0, 22.0));
		const FVector2D ScreenEnd = ScreenStart + *DragDelta;
		const FReply Down = Panel->OnMouseButtonDown(Geo, MakePointerEvent(ScreenStart, ScreenStart, true, true));
		TestTrue(TEXT("Transfer planner title drag starts"), Down.IsEventHandled());
		const FReply Move = Panel->OnMouseMove(Geo, MakePointerEvent(ScreenEnd, ScreenStart, true, false));
		TestTrue(TEXT("Transfer planner drag move is consumed"), Move.IsEventHandled());
		Panel->OnMouseButtonUp(Geo, MakePointerEvent(ScreenEnd, ScreenEnd, false, true));
		const FVector2D EndPos = Controller.GetTransferPlannerWindowPosition();
		const FVector2D Expected = StartPos + *DragDelta;
		TestTrue(FString::Printf(TEXT("Transfer planner moved by the drag delta (got %.1f,%.1f expected %.1f,%.1f)"),
			EndPos.X, EndPos.Y, Expected.X, Expected.Y),
			FVector2D::DistSquared(EndPos, Expected) < 4.0);
		Controller.CloseTransferPlanner();
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmMapFocusAndPresentationTest,
	"CosmFoundry.Flight.MapFocusAndPresentation",
	GameplayFlags)

bool FCosmMapFocusAndPresentationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				CleanupModes(*PC);
			}
		}
	});
	Scenario->AddStep(TEXT("open the map on an orbiting vessel and check previews, tessellation and vessel focus"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Controlled vessel is in orbit"), Ship)) { return true; }
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		ACosm3DMapPawn* Map = Controller.GetMapPawn();
		if (!TestTrue(TEXT("Map mode opened"), Controller.IsMapMode() && Map != nullptr)) { return true; }

		TestTrue(TEXT("Map starts focused on a body"), Map->GetFocusKind() == ECosmMapFocusKind::Body);
		TestTrue(TEXT("Detailed planet preview is active for the home planet"),
			Map->GetPlanetPreviewCount() > 0 && Map->IsPlanetPreviewActive(Home.Handle));
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		if (TestNotNull(TEXT("Home planet actor exists"), Planet))
		{
			TestTrue(TEXT("Planet actor follows map preview at map scale"),
				Planet->IsMapPreviewActive() && !Planet->GetActorScale3D().Equals(FVector::OneVector, 0.01));
			TestTrue(TEXT("Detailed far shell is visible in the map"),
				Planet->FarShell && Planet->FarShell->IsVisible());
		}

		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		if (TestTrue(TEXT("Controlled vessel has elements"), Ship->GetOrbitElements(Elements, Parent)))
		{
			Map->ZoomBy(-4.0f);
			Map->Tick(0.016f);
			const double FarDist = Map->GetOrbitDistanceCm();
			const int32 FarSegs = Map->GetAdaptiveOrbitSegments(Elements, Home.SurfaceRadiusM, 48, 512, Parent);
			Map->ZoomBy(10.0f);
			Map->Tick(0.016f);
			const double NearDist = Map->GetOrbitDistanceCm();
			const int32 NearSegs = Map->GetAdaptiveOrbitSegments(Elements, Home.SurfaceRadiusM, 48, 512, Parent);
			AddInfo(FString::Printf(TEXT("Map tessellation: far dist=%.0f segs=%d near dist=%.0f segs=%d"),
				FarDist, FarSegs, NearDist, NearSegs));
			TestTrue(TEXT("Zooming in changes the adaptive orbit segment count"),
				NearDist < FarDist && NearSegs > FarSegs);
		}

		Map->SetFocusVessel(Ship);
		TestTrue(TEXT("Vessel focus is a first-class map focus"),
			Map->IsFocusVessel() && Map->GetFocusVessel() == Ship
			&& Map->GetFocusKind() == ECosmMapFocusKind::Vessel);
		TestTrue(TEXT("Focus label names the focused vessel"),
			Map->GetFocusLabel().Contains(Ship->GetName()));
		const FVector FocusBefore = Map->GetFocusMapPosCm();
		FVector ShipPos, ShipVel;
		Ship->GetBodyRelativeState(Home.Handle, ShipPos, ShipVel);
		const double R = ShipPos.Size();
		Ship->SetBodyRelativeState(Home.Handle,
			FVector(R * 0.94, R * 0.342, 0.0), FVector(0.0, 0.0, 0.0));
		Map->Tick(0.016f);
		const FVector FocusAfter = Map->GetFocusMapPosCm();
		TestTrue(FString::Printf(TEXT("Vessel focus follows the craft (moved %.1f map cm)"),
			FVector::Dist(FocusBefore, FocusAfter)),
			FVector::Dist(FocusBefore, FocusAfter) > 5.0);

		bool bCycleReachedVessel = false;
		for (int32 Step = 0; Step < 16 && !bCycleReachedVessel; ++Step)
		{
			Map->CycleFocus(1);
			bCycleReachedVessel = Map->GetFocusKind() == ECosmMapFocusKind::Vessel;
		}
		TestTrue(TEXT("TAB focus cycle includes vessels"), bCycleReachedVessel);
		Map->SetFocusBody(Parent);
		TestTrue(TEXT("Body focus can be selected again"),
			Map->GetFocusKind() == ECosmMapFocusKind::Body && Map->GetFocusHandle().Handle == Parent.Handle);

		// Exercise the escape-path map details (post-escape orbit conversion).
		FVector EscapePos, EscapeVel;
		if (Ship->GetBodyRelativeState(Home.Handle, EscapePos, EscapeVel))
		{
			const double EscapeR = FMath::Max(EscapePos.Size(), 1.0);
			FVector Tangent = FVector::CrossProduct(FVector::UpVector, EscapePos).GetSafeNormal();
			if (Tangent.IsNearlyZero())
			{
				Tangent = FVector::CrossProduct(FVector::ForwardVector, EscapePos).GetSafeNormal();
			}
			const FVector EscapeDirection = Tangent.IsNearlyZero()
				? FVector::ForwardVector : Tangent;
			const FVector EscapeSpeed = EscapeDirection
				* (FMath::Sqrt(2.0 * Home.GM / EscapeR) * 1.08);
			TestTrue(TEXT("Hyperbolic escape test state is accepted"),
				Ship->ForceRailsStateAround(Home.Handle, Home.UniPosM + EscapePos, EscapeSpeed));
			FOrbitalElements EscapeElements;
			FCosmBodyHandle EscapeParent;
			if (TestTrue(TEXT("Escape state has elements"), Ship->GetOrbitElements(EscapeElements, EscapeParent)))
			{
				TestTrue(TEXT("Escape state is hyperbolic"), EscapeElements.Eccentricity > 1.0);
			}
			Map->Tick(0.016f);
		}

		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		TestFalse(TEXT("Map closes cleanly"), Controller.IsMapMode());
		if (Planet)
		{
			TestFalse(TEXT("Planet preview is restored after closing the map"), Planet->IsMapPreviewActive());
			TestTrue(TEXT("Planet actor returns to true scale"),
				Planet->GetActorScale3D().Equals(FVector::OneVector, 0.01));
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmScreenPriorityTest,
	"CosmFoundry.Flight.ScreenPriority",
	GameplayFlags)

bool FCosmScreenPriorityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				CleanupModes(*PC);
			}
		}
	});
	Scenario->AddStep(TEXT("B hangar, Q colony and M map switch cleanly with deterministic precedence"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		UCosmBuildManager* Build = World.GetSubsystem<UCosmBuildManager>();
		if (!TestNotNull(TEXT("VAB subsystem"), Vab) || !TestNotNull(TEXT("Build manager"), Build))
		{
			return true;
		}

		InvokeAction(*this, Controller, TEXT("ToggleBuildMode"));
		TestTrue(TEXT("B from flight opens the hangar"), Controller.IsVabMode() && Vab->IsInVab());

		InvokeAction(*this, Controller, TEXT("ToggleColonyScreen"));
		TestTrue(TEXT("Q from the hangar opens the colony view"),
			Controller.IsColonyScreenOpen() && !Controller.IsVabMode());

		InvokeAction(*this, Controller, TEXT("ToggleBuildMode"));
		TestTrue(TEXT("B from the colony view switches to the hangar"),
			Controller.IsVabMode() && !Controller.IsColonyScreenOpen() && !Build->IsPlacing());

		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		TestTrue(TEXT("M from the hangar switches to the map"),
			Controller.IsMapMode() && !Controller.IsVabMode());

		InvokeAction(*this, Controller, TEXT("ToggleBuildMode"));
		TestTrue(TEXT("B from the map switches to the hangar"),
			Controller.IsVabMode() && !Controller.IsMapMode());

		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		TestTrue(TEXT("M from the hangar switches to the map after VAB close"),
			Controller.IsMapMode() && !Controller.IsVabMode());
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		TestFalse(TEXT("M closes the map"), Controller.IsMapMode());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmManeuverNodeTimeDragTest,
	"CosmFoundry.Flight.ManeuverNodeTimeDrag",
	GameplayFlags)

bool FCosmManeuverNodeTimeDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				CleanupModes(*PC);
			}
		}
	});
	Scenario->AddStep(TEXT("open the map and set up a maneuver node for T+/T- hub dragging"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		if (!TestTrue(TEXT("Map mode is open for the node time drag test"), Controller.IsMapMode())) { return true; }
		Controller.CosmNode();
		Controller.CosmNodeAdjust(0, 120.0f);
		Controller.CosmNodeAdjust(1, -35.0f);
		Controller.CosmNodeAdjust(2, 25.0f);
		FCosmManeuverNode Node;
		if (TestTrue(TEXT("Maneuver node is valid before dragging"),
			Controller.GetSelectedManeuverNode(Node) && Node.bValid && Node.PeriodSec > 10.0))
		{
			TestTrue(TEXT("Node delta-v components are set"),
				FMath::IsNearlyEqual(Node.ProgradeMps, 120.0, 1.0e-3)
				&& FMath::IsNearlyEqual(Node.NormalMps, -35.0, 1.0e-3)
				&& FMath::IsNearlyEqual(Node.RadialMps, 25.0, 1.0e-3));
		}
		return true;
	});
	Scenario->AddStep(TEXT("dragging the hub scrubs time continuously, clamps and cancels"),
		[this](ACosmPlayerController& Controller)
	{
		FCosmManeuverNode Start;
		if (!TestTrue(TEXT("Node exists for the drag"), Controller.GetSelectedManeuverNode(Start) && Start.bValid))
		{
			return true;
		}
		const double Period = Start.PeriodSec;
		const double StartTime = Start.NodeTimeSec;
		TestTrue(TEXT("Time drag starts on the selected stage"), Controller.BeginManeuverTimeDrag(0));
		TestTrue(TEXT("Controller reports an active node time drag"), Controller.IsManeuverTimeDragging());
		const double MinTime = Controller.GetManeuverTimeDragMinSec();
		const double MaxTime = Controller.GetManeuverTimeDragMaxSec();
		TestTrue(TEXT("Drag window covers the node time with a 1.5-period forward limit"),
			MinTime < StartTime && StartTime < MaxTime
			&& MaxTime <= StartTime + Period * 1.5 + 5.0);
		const double TargetTime = FMath::Clamp(StartTime + Period * 0.2, MinTime, MaxTime);
		TestTrue(TEXT("Target time differs from the start"), TargetTime > StartTime + 1.0);
		Controller.UpdateManeuverTimeDrag(TargetTime);
		FCosmManeuverNode Moved;
		if (TestTrue(TEXT("Selected node is readable after drag update"), Controller.GetSelectedManeuverNode(Moved)))
		{
			TestTrue(TEXT("NodeTimeSec follows the drag target"),
				FMath::IsNearlyEqual(Moved.NodeTimeSec, TargetTime, 1.0e-3));
			TestTrue(TEXT("Hub drag preserves all three delta-v components"),
				FMath::IsNearlyEqual(Moved.ProgradeMps, Start.ProgradeMps, 1.0e-6)
				&& FMath::IsNearlyEqual(Moved.NormalMps, Start.NormalMps, 1.0e-6)
				&& FMath::IsNearlyEqual(Moved.RadialMps, Start.RadialMps, 1.0e-6));
			TestTrue(TEXT("Node point moves along the same base orbit"),
				FVector::Dist(Moved.BasePosRelM, Start.BasePosRelM) > 100.0
				&& FMath::IsNearlyEqual(Moved.BasePosRelM.Size(), Start.BasePosRelM.Size(), 1.0));
			TestTrue(TEXT("Status reports the shifted burn time"), Moved.Status.Contains(TEXT("NODE T+")));
		}
		Controller.UpdateManeuverTimeDrag(MaxTime + Period * 3.0);
		TestTrue(TEXT("Dragging past the end clamps to the latest allowed node time"),
			Controller.GetSelectedManeuverNode(Moved)
			&& FMath::IsNearlyEqual(Moved.NodeTimeSec, MaxTime, 1.0e-3));
		Controller.EndManeuverTimeDrag(true);
		TestFalse(TEXT("Cancel ends the drag"), Controller.IsManeuverTimeDragging());
		FCosmManeuverNode Restored;
		TestTrue(TEXT("Cancel restores the original node time, point and delta-v"),
			Controller.GetSelectedManeuverNode(Restored)
			&& FMath::IsNearlyEqual(Restored.NodeTimeSec, StartTime, 1.0e-6)
			&& FMath::IsNearlyEqual(Restored.ProgradeMps, Start.ProgradeMps, 1.0e-6)
			&& FMath::IsNearlyEqual(Restored.NormalMps, Start.NormalMps, 1.0e-6)
			&& FMath::IsNearlyEqual(Restored.RadialMps, Start.RadialMps, 1.0e-6)
			&& FVector::Dist(Restored.BasePosRelM, Start.BasePosRelM) < 1.0e-3);

		// Releasing commits the scrubbed time.
		const double CommitTime = FMath::Clamp(StartTime + Period * 0.12, MinTime, MaxTime);
		TestTrue(TEXT("Time drag restarts after cancel"), Controller.BeginManeuverTimeDrag(0));
		Controller.UpdateManeuverTimeDrag(CommitTime);
		Controller.EndManeuverTimeDrag(false);
		FCosmManeuverNode Committed;
		TestTrue(TEXT("Releasing commits the new node time"),
			!Controller.IsManeuverTimeDragging()
			&& Controller.GetSelectedManeuverNode(Committed)
			&& FMath::IsNearlyEqual(Committed.NodeTimeSec, CommitTime, 1.0e-3));
		return true;
	});
	Scenario->AddStep(TEXT("multi-stage drag shifts later stages and stage 1 respects the previous node time"),
		[this](ACosmPlayerController& Controller)
	{
		Controller.CosmAddNextNode();
		if (!TestEqual(TEXT("NODE+ appends a second stage"), Controller.GetManeuverStageCount(), 2))
		{
			return true;
		}
		TArray<FCosmManeuverNode> Before;
		Controller.GetManeuverNodeChain(Before);
		if (!TestEqual(TEXT("Two stages are exposed"), Before.Num(), 2)) { return true; }
		Controller.CycleManeuverStage(1);
		if (!TestEqual(TEXT("Stage 0 can be selected"), Controller.GetSelectedManeuverStage(), 0)) { return true; }
		const double Delta = -Before[0].PeriodSec * 0.1;
		const double Target0 = Before[0].NodeTimeSec + Delta;
		TestTrue(TEXT("Stage 0 drag starts"), Controller.BeginManeuverTimeDrag(0));
		TestTrue(TEXT("Stage 0 target stays inside the drag window"),
			Target0 > Controller.GetManeuverTimeDragMinSec()
			&& Target0 < Controller.GetManeuverTimeDragMaxSec());
		Controller.UpdateManeuverTimeDrag(Target0);
		Controller.EndManeuverTimeDrag(false);
		TArray<FCosmManeuverNode> After;
		Controller.GetManeuverNodeChain(After);
		if (TestEqual(TEXT("Both stages remain after the drag"), After.Num(), 2))
		{
			TestTrue(TEXT("Stage 0 reaches the target time"),
				FMath::IsNearlyEqual(After[0].NodeTimeSec, Target0, 1.0e-2));
			TestTrue(TEXT("Stage 1 shifts by the same time delta"),
				FMath::IsNearlyEqual(After[1].NodeTimeSec, Before[1].NodeTimeSec + Delta, 2.0));
		}
		Controller.CycleManeuverStage(1);
		if (After.Num() == 2
			&& TestEqual(TEXT("Stage 1 is selected for its own drag"), Controller.GetSelectedManeuverStage(), 1)
			&& TestTrue(TEXT("Stage 1 drag starts"), Controller.BeginManeuverTimeDrag(1)))
		{
			const double Stage1Min = Controller.GetManeuverTimeDragMinSec();
			TestTrue(TEXT("Stage 1 earliest time leaves a gap after stage 0"),
				Stage1Min >= After[0].NodeTimeSec + 5.0 - 1.0e-6);
			Controller.UpdateManeuverTimeDrag(After[0].NodeTimeSec - 500.0);
			FCosmManeuverNode Clamped;
			TestTrue(TEXT("Dragging stage 1 before stage 0 clamps to its earliest time"),
				Controller.GetSelectedManeuverNode(Clamped)
				&& FMath::IsNearlyEqual(Clamped.NodeTimeSec, Stage1Min, 1.0e-3));
			Controller.EndManeuverTimeDrag(true);
			TArray<FCosmManeuverNode> Cancelled;
			Controller.GetManeuverNodeChain(Cancelled);
			TestTrue(TEXT("Cancel restores both stages"),
				Cancelled.Num() == 2
				&& FMath::IsNearlyEqual(Cancelled[0].NodeTimeSec, Target0, 1.0e-2)
				&& FMath::IsNearlyEqual(Cancelled[1].NodeTimeSec, After[1].NodeTimeSec, 1.0e-2));
		}
		Controller.CosmNodeClear();
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		TestFalse(TEXT("Map closes after the node time drag test"), Controller.IsMapMode());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmRenderedMapOrbitControlsTest,
	"CosmFoundry.Rendered.MapOrbitControls",
	GameplayFlags | EAutomationTestFlags::NonNullRHI)

bool FCosmRenderedMapOrbitControlsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				CleanupModes(*PC);
			}
		}
	});
	Scenario->AddStep(TEXT("open the map and create a maneuver node"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		if (!TestTrue(TEXT("Map mode is open for the node gizmo test"), Controller.IsMapMode())) { return true; }
		Controller.CosmNode();
		FCosmManeuverNode Node;
		TestTrue(TEXT("Maneuver node is created in the map"), Controller.GetSelectedManeuverNode(Node) && Node.bValid);
		return true;
	});
	Scenario->AddStep(TEXT("gizmo handles keep a bounded screen size across zoom and the camera focuses vessels"),
		[this, Frames = 0](ACosmPlayerController& Controller) mutable
	{
		if (Frames < 3) { ++Frames; return false; }
		ACosm3DMapPawn* Map = Controller.GetMapPawn();
		if (!TestTrue(TEXT("Map pawn exists"), Map != nullptr)) { return true; }
		const double RadiusPx = CosmVisualizationMath::ManeuverHandleScreenRadiusPx();
		auto CheckGizmo = [&](const TCHAR* Stage) -> bool
		{
			FCosmManeuverHandleScreen Gizmo;
			if (!TestTrue(*FString::Printf(TEXT("Gizmo is valid (%s)"), Stage),
				Map->GetManeuverHandleScreen(&Controller, Gizmo) && Gizmo.bValid))
			{
				return false;
			}
			TestTrue(*FString::Printf(TEXT("Gizmo world proxy is finite (%s)"), Stage),
				FMath::IsFinite(Gizmo.HandleLengthM) && Gizmo.HandleLengthM > 0.0);
			for (int32 H = 0; H < 6; ++H)
			{
				const double Length = FVector2D::Distance(Gizmo.Center, Gizmo.Handle[H]);
				TestTrue(*FString::Printf(TEXT("Handle %d length is clamped to %.0f px (%s, got %.2f)"),
					H, RadiusPx, Stage, Length),
					FMath::IsNearlyEqual(Length, RadiusPx, 0.5));
			}
			return true;
		};
		CheckGizmo(TEXT("initial zoom"));
		TestTrue(TEXT("Opening a map populates the local cache"),
			Map->OrbitCache.IsValid() && Map->OrbitCache->NumOutlines() > 0);
		TestTrue(TEXT("Visible orbits are batched into a line layer"), Map->LiveOrbitLines->GetLineCount() > 0);
		FCosmManeuverNode Initial;
		FCosmBodyInfo Primary;
		if (Controller.GetSelectedManeuverNode(Initial)
			&& Controller.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Initial.ParentBody, Primary))
		{
			// Sample the visible half of the projected ellipse; the far half can be occluded.
			TArray<FCosmMapPick> Hits;
			bool bApsis = false, bOverlap = false, bPoint = false;
			FCosmMapPick Point;
			for (int32 I = 0; I < 24; ++I)
			{
				double Passage = 0;
				CosmKepler::FOrbitalState State;
				FVector2D Screen;
				if (!CosmKepler::NextTrueAnomalyTime(Initial.BaseElements, Primary.GM, I * UE_DOUBLE_PI / 12,
					Initial.CreatedTimeSec + 10, Passage)
					|| !CosmKepler::SolveState(Initial.BaseElements, Primary.GM, Passage, State)
					|| !Map->ProjectUniverseToScreen(Primary.UniPosM + State.PosM, Screen)) { continue; }
				Map->CollectMapPicks(Controller, Screen, Hits);
				bApsis |= Hits.ContainsByPredicate([](const FCosmMapPick& P)
					{ return P.Stage == 0 && P.bEvent && (P.Label.EndsWith(TEXT("Ap")) || P.Label.EndsWith(TEXT("Pe"))); });
				const FCosmMapPick* Live = Hits.FindByPredicate([](const FCosmMapPick& P) { return P.Stage == 0 && !P.bEvent; });
				if (Live)
				{
					bOverlap |= Hits.ContainsByPredicate([](const FCosmMapPick& P) { return P.Stage == 1; });
					if (Live->DistancePx < 1 && Live->TimeSec > Initial.CreatedTimeSec + 60)
					{
						Point = *Live;
						bPoint = true;
					}
				}
			}
			TestTrue(TEXT("A visible apsis is interactive"), bApsis);
			TestTrue(TEXT("Coincident live and zero-dV preview remain separately selectable"), bOverlap);
			if (TestTrue(TEXT("An interpolated live point is selectable within one pixel"), bPoint))
			{
				Controller.MapPicks = {Point};
				Controller.MapPickIndex = 0;
				Controller.OpenOrbitMenu(Point.Screen, false);
				TestTrue(TEXT("The orbit menu takes pointer ownership"), Controller.MapPointerBlocked());
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Escape, IE_Pressed, 1.f));
				FCosmManeuverNode Check;
				TestTrue(TEXT("Dismissing a pick does not move a node"), !Controller.MapBodyMenu.IsValid()
					&& Controller.GetSelectedManeuverNode(Check) && Check.NodeTimeSec == Initial.NodeTimeSec);
				Controller.ApplyOrbitPick(Point);
				TestTrue(TEXT("Explicit move commits the picked passage"), Controller.GetSelectedManeuverNode(Check)
					&& FMath::Abs(Check.NodeTimeSec - Point.TimeSec) < 0.01);
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Delete, IE_Pressed, 1.f));
				TestEqual(TEXT("Delete removes just the selected node"), Controller.GetManeuverStageCount(), 0);
				Point.WarpLeadSec = 5.0;
				Controller.WarpToMapEvent(Point);
				TestTrue(TEXT("Boundary warp stops before the event"),
					FMath::Abs(Controller.GetFlightState().WarpTargetSec - Point.TimeSec + 5.0) < 0.01);
				TestTrue(TEXT("Warp to point needs no fabricated node"), Controller.GetFlightState().bWarpToMapEvent
					&& Controller.GetManeuverStageCount() == 0);
				Controller.CancelTargetWarp(true);
				Controller.UndoMapEdit();
				TestTrue(TEXT("Undo restores the deleted node"), Controller.GetSelectedManeuverNode(Check)
					&& FMath::Abs(Check.NodeTimeSec - Point.TimeSec) < 0.01);
				Controller.UndoMapEdit();
				TestTrue(TEXT("Second undo restores the prior plan"), Controller.GetSelectedManeuverNode(Check)
					&& Check.NodeTimeSec == Initial.NodeTimeSec);
			}
			if (TestTrue(TEXT("A map handle drag starts"), Controller.BeginManeuverHandleDrag(0,
				FVector2D::ZeroVector, FVector2D(1, 0), 1.0)))
			{
				Controller.UpdateManeuverHandleDrag(FVector2D(5, 0));
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Escape, IE_Pressed, 1.f));
				FCosmManeuverNode Restored;
				TestTrue(TEXT("Escape rolls back the handle without opening pause"),
					!Controller.IsManeuverHandleDragging() && Controller.GetSelectedManeuverNode(Restored)
					&& Restored.ProgradeMps == Initial.ProgradeMps);
			}
			const auto OriginalFocus = Map->GetFocusKind();
			Map->SmoothFocus([&] { Map->SetFocusVessel(Cast<AVessel>(Map->GetReturnPawn())); });
			Map->PanPixels(FVector2D(22, -14));
			TestTrue(TEXT("Pan preserves the tracked craft and back restores focus"), Map->IsFocusVessel()
				&& Map->PreviousFocus() && Map->GetFocusKind() == OriginalFocus);
			Map->Tick(0.1f);
			Map->Tick(0.1f);
			Map->Tick(0.1f);
		}
		Map->ZoomBy(-5.0f);
		Map->Tick(0.016f);
		CheckGizmo(TEXT("zoomed out"));
		Map->ZoomBy(10.0f);
		Map->Tick(0.016f);
		CheckGizmo(TEXT("zoomed in"));

		// Screen-to-orbit time mapping for the center T+/T- hub.
		{
			FCosmManeuverNode Node;
			FCosmManeuverHandleScreen Gizmo;
			if (TestTrue(TEXT("Node and gizmo exist for the T+/T- drag mapping"),
				Controller.GetSelectedManeuverNode(Node) && Node.bValid
				&& Map->GetManeuverHandleScreen(&Controller, Gizmo) && Gizmo.bValid))
			{
				const int32 StageIndex = Controller.GetSelectedManeuverStage();
				const double Period = Node.PeriodSec;
				double MappedTime = 0.0;
				double HubDistPx = 0.0;
				if (TestTrue(TEXT("Hub screen position maps back onto the node's base orbit"),
					Map->FindManeuverStageTimeAtScreen(&Controller, StageIndex, Gizmo.Center,
						Node.NodeTimeSec, Node.NodeTimeSec - Period, Node.NodeTimeSec + Period,
						MappedTime, &HubDistPx)))
				{
					TestTrue(FString::Printf(
						TEXT("Hub position round-trips to the node time (error %.1f s of %.1f s)"),
						FMath::Abs(MappedTime - Node.NodeTimeSec), Period),
						FMath::Abs(MappedTime - Node.NodeTimeSec) < Period * 0.02);
				}
				FCosmBodyInfo Parent;
				if (TestTrue(TEXT("Node parent body is available"),
					Controller.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()
						->GetBodyInfo(Node.ParentBody, Parent)))
				{
					double LaterTime = 0.0;
					FVector2D LaterScreen = FVector2D::ZeroVector;
					bool bProjected = false;
					const double Offsets[] = { 0.2, -0.2, 0.35 };
					for (const double Offset : Offsets)
					{
						const double CandidateTime = Node.NodeTimeSec + Period * Offset;
						CosmKepler::FOrbitalState CandidateState;
						FVector2D CandidateScreen;
						if (CosmKepler::SolveState(Node.BaseElements, Parent.GM, CandidateTime, CandidateState)
							&& Map->ProjectUniverseToScreen(Parent.UniPosM + CandidateState.PosM, CandidateScreen))
						{
							LaterTime = CandidateTime;
							LaterScreen = CandidateScreen;
							bProjected = true;
							break;
						}
					}
					if (TestTrue(TEXT("A later orbit point solves and projects into the viewport"), bProjected))
					{
						double DraggedTime = 0.0;
						if (TestTrue(TEXT("Cursor on the later orbit point maps to that orbit time"),
							Map->FindManeuverStageTimeAtScreen(&Controller, StageIndex, LaterScreen,
								Node.NodeTimeSec, Node.NodeTimeSec - Period, Node.NodeTimeSec + Period,
								DraggedTime)))
						{
							const double Error = FMath::Abs(DraggedTime - LaterTime);
							TestTrue(FString::Printf(TEXT("Orbit drag target tracks the cursor (error %.1f s)"), Error),
								Error < Period * 0.03);
							if (TestTrue(TEXT("Hub drag starts from the rendered map"),
								Controller.BeginManeuverTimeDrag(StageIndex)))
							{
								Controller.UpdateManeuverTimeDrag(DraggedTime);
								FCosmManeuverNode Dragged;
								TestTrue(TEXT("Dragged node time matches the cursor orbit time"),
									Controller.GetSelectedManeuverNode(Dragged)
									&& FMath::IsNearlyEqual(Dragged.NodeTimeSec, DraggedTime, 1.0e-3)
									&& FVector::Dist(Dragged.BasePosRelM, Node.BasePosRelM) > 100.0);
								Controller.EndManeuverTimeDrag(true);
								FCosmManeuverNode Restored;
								TestTrue(TEXT("Cancelled hub drag restores the node"),
									Controller.GetSelectedManeuverNode(Restored)
									&& FMath::IsNearlyEqual(Restored.NodeTimeSec, Node.NodeTimeSec, 1.0e-3));
							}
						}
					}
				}
			}
		}

		// Set a body target so closest-approach annotations run for real.
		TArray<FCosmBodyInfo> Bodies;
		Controller.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetAllBodies(Bodies);
		if (const FCosmBodyInfo* Moon = FindBodyByName(Bodies, TEXT("Dustmoon")))
		{
			Controller.SetNavigationTarget(Moon->Handle);
			Map->Tick(0.016f);
			// With a live transfer preview the map also draws candidate arcs and
			// the selected candidate's predicted capture orbit around the target.
			Controller.OpenTransferPlanner(Moon->Handle);
			if (TestTrue(TEXT("Transfer planner opens on the map target"),
				Controller.IsTransferPlannerOpen() && Controller.HasTransferPlannerPreview()))
			{
				Map->Tick(0.016f);
			}
			Controller.CloseTransferPlanner();
		}

		AVessel* Ship = Cast<AVessel>(Map->GetReturnPawn());
		if (TestNotNull(TEXT("Controlled vessel exists"), Ship))
		{
			Map->SetFocusVessel(Ship);
			Map->Tick(0.016f);
			if (Controller.PlayerCameraManager)
			{
				Controller.PlayerCameraManager->UpdateCamera(0.0f);
			}
			TestTrue(TEXT("Map is in vessel focus"), Map->GetFocusKind() == ECosmMapFocusKind::Vessel);
			FVector2D Screen;
			const FIntPoint Size = GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport
				? GEngine->GameViewport->Viewport->GetSizeXY() : FIntPoint(1280, 720);
			if (TestTrue(TEXT("Focused vessel projects into the rendered map viewport"),
				Map->ProjectUniverseToScreen(Ship->GetUniversePosMeters(), Screen)))
			{
				const FVector2D Center(Size.X * 0.5, Size.Y * 0.5);
				TestTrue(FString::Printf(TEXT("Vessel focus centres the craft (offset %.1f px)"),
					FVector2D::Distance(Screen, Center)),
					FVector2D::Distance(Screen, Center) < 12.0);
			}
		}
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		TestFalse(TEXT("Map closes after the rendered controls test"), Controller.IsMapMode());
		TestTrue(TEXT("Closing releases map-only forecast, pick and line storage"),
			!Map->OrbitCache.IsValid() && Map->PickOrbits.IsEmpty() && Map->PickEvents.IsEmpty()
			&& Map->SwarmBodyOrbitLines.IsEmpty() && Map->LiveOrbitLines->GetLineCount() == 0);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
