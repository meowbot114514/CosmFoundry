#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/PlayerCameraManager.h"
#include "CosmGameplayScenario.h"
#include "Cosm3DMapPawn.h"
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
		Map->ZoomBy(-5.0f);
		Map->Tick(0.016f);
		CheckGizmo(TEXT("zoomed out"));
		Map->ZoomBy(10.0f);
		Map->Tick(0.016f);
		CheckGizmo(TEXT("zoomed in"));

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
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
