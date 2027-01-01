#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "CosmGameplayScenario.h"
#include "CosmPartModule.h"

#include "Camera/CameraTypes.h"
#include "Components/InputComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Cosm3DMapPawn.h"
#include "CosmBuildManager.h"
#include "CosmColonyState.h"
#include "CosmColonySubsystem.h"
#include "CosmContentCatalog.h"
#include "CosmConstructionSite.h"
#include "CosmEvaCharacter.h"
#include "CosmFlightCheckpoint.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmFlightRecorderSubsystem.h"
#include "CosmFlightSurface.h"
#include "CosmKepler.h"
#include "CosmHexGrid.h"
#include "CosmLocalMapActor.h"
#include "CosmManeuverNode.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmSaveGame.h"
#include "CosmSaveSubsystem.h"
#include "CosmMonitorSubsystem.h"
#include "CosmSessionSubsystem.h"
#include "CosmSignalSubsystem.h"
#include "CosmSurfaceFlyer.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselSimulationSubsystem.h"
#include "CosmVesselSwarmRenderer.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UnrealClient.h"
#include "CosmosLightingRig.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Math/RandomStream.h"
#include "Serialization/JsonSerializer.h"
#include "Slate/SceneViewport.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

using namespace CosmGameplayTest;

namespace
{
	bool HasVisibleHull(const AVessel& Vessel)
	{
		TInlineComponentArray<UStaticMeshComponent*> Meshes(&Vessel);
		return !Vessel.IsHidden() && Meshes.ContainsByPredicate([&Vessel](const UStaticMeshComponent* Mesh)
		{
			return Mesh != Vessel.BodyMesh && Mesh->GetStaticMesh() && Mesh->IsVisible();
		});
	}


	/** Find a dry-land surface point for colony placement tests. */
	bool FindLandPoint(
		FAutomationTestBase& Test, UWorld& World, const FCosmBodyInfo& Home,
		FVector& OutWorldCm, FVector& OutNormal)
	{
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		const UPlanetDefinition* Definition = Planet ? Planet->GetPlanetDefinition() : nullptr;
		if (!Test.TestNotNull(TEXT("Home planet actor"), Planet)
			|| !Test.TestNotNull(TEXT("Origin subsystem"), Origin)
			|| !Test.TestNotNull(TEXT("Planet definition"), Definition))
		{
			return false;
		}

		const double SeaLevel = Definition->SeaLevelMeters;
		FRandomStream Stream(20261207);
		for (int32 Attempt = 0; Attempt < 8192; ++Attempt)
		{
			const FVector Dir = FVector(
				Stream.FRandRange(-1.0, 1.0),
				Stream.FRandRange(-1.0, 1.0),
				Stream.FRandRange(-1.0, 1.0)).GetSafeNormal();
			if (Dir.IsNearlyZero())
			{
				continue;
			}
			const double HeightM = Planet->GetHeightAtDirMeters(Dir);
			if (HeightM > SeaLevel + 100.0)
			{
				// Keep the test site gentle: sample two nearby points and reject
				// anything that would exceed the default 35 degree slope limit.
				const FVector Ref = FMath::Abs(Dir.Z) > 0.9
					? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
				const FVector East = FVector::CrossProduct(Dir, Ref).GetSafeNormal();
				const FVector North = FVector::CrossProduct(Dir, East).GetSafeNormal();
				const double StepRad = 500.0 / FMath::Max(Definition->RadiusMeters, 1.0);
				const double EastHeight = Planet->GetHeightAtDirMeters(
					(Dir + East * StepRad).GetSafeNormal());
				const double NorthHeight = Planet->GetHeightAtDirMeters(
					(Dir + North * StepRad).GetSafeNormal());
				if (FMath::Abs(EastHeight - HeightM) > 30.0
					|| FMath::Abs(NorthHeight - HeightM) > 30.0)
				{
					continue;
				}
				// A dry point can be on an islet in a water district. This fixture
				// needs buildable land and a world-space hit on the rotating body.
				auto* Colony = World.GetSubsystem<UCosmColonySubsystem>();
				FCosmTileAttributes District;
				if (!Colony || !Colony->GetTileAttributesAtDir(Planet, Dir, District)
					|| District.BuildableFraction * District.AreaM2 * 0.6 < 1200.0)
				{
					continue;
				}
				OutNormal = Planet->GetActorQuat().RotateVector(Dir);
				OutWorldCm = Origin->ToWorldCm(
					Home.UniPosM + OutNormal * (Definition->RadiusMeters + HeightM));
				return true;
			}
		}
		Test.AddError(TEXT("No gentle, buildable home district for placement fixture"));
		return false;
	}

	bool GetDustmoon(FAutomationTestBase& Test, const UCosmOrbitSubsystem& Orbit, FCosmBodyInfo& OutBody)
	{
		TArray<FCosmBodyInfo> Bodies;
		Orbit.GetAllBodies(Bodies);
		const FCosmBodyInfo* Moon = Bodies.FindByPredicate(
			[](const FCosmBodyInfo& Body) { return Body.Name == TEXT("Dustmoon"); });
		if (!Test.TestNotNull(TEXT("Dustmoon is registered"), Moon))
		{
			return false;
		}
		OutBody = *Moon;
		return true;
	}

	void CheckDustmoonCapture(FAutomationTestBase& Test, AVessel& Vessel, FCosmBodyHandle Target)
	{
		const UCosmOrbitSubsystem& Orbit = *Vessel.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
		FCosmBodyHandle Parent;
		FOrbitalElements Elements;
		FCosmBodyInfo Moon;
		if (Test.TestTrue(TEXT("The vessel arrives at the selected moon"), Orbit.FindSOIBody(Vessel.GetUniversePosMeters()) == Target)
			&& Test.TestTrue(TEXT("Arrival is a bound orbit about Dustmoon"), Vessel.GetOrbitElements(Elements, Parent)
				&& Parent == Target && Elements.SemiMajorAxisM > 0.0 && Elements.Eccentricity < 1.0
				&& Orbit.GetBodyInfo(Target, Moon)))
		{
			const double PeriapsisM = Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity);
			const double ApoapsisM = Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity);
			Test.TestTrue(TEXT("The captured orbit clears Dustmoon's surface"), PeriapsisM > Moon.SurfaceRadiusM);
			Test.TestTrue(TEXT("The captured orbit stays inside Dustmoon's SOI"), ApoapsisM < Moon.SOIRadiusM);
			Test.AddInfo(FString::Printf(TEXT("Dustmoon capture: Pe %.1f km, Ap %.1f km"),
				(PeriapsisM - Moon.SurfaceRadiusM) / 1000.0, (ApoapsisM - Moon.SurfaceRadiusM) / 1000.0));
		}
	}

	bool MoveCursorToMapObject(FAutomationTestBase& Test, ACosmPlayerController& Controller, const FVector& PositionM)
	{
		ACosm3DMapPawn* Map = Controller.GetMapPawn();
		UGameViewportClient* Client = GEngine->GameViewport;
		FSceneViewport* Viewport = Client ? Client->GetGameViewport() : nullptr;
		TSharedPtr<SViewport> Widget = Client ? Client->GetGameViewportWidget() : nullptr;
		if (!Test.TestNotNull(TEXT("Game viewport is available"), Viewport)
			|| !Test.TestTrue(TEXT("Slate viewport is available"), Widget.IsValid()))
		{
			return false;
		}
		if (Viewport->GetSizeXY() == FIntPoint::ZeroValue)
		{
			return false;
		}
		FVector2D Screen;
		if (!Test.TestTrue(TEXT("Target projects onto the map"), Map && Map->ProjectUniverseToScreen(PositionM, Screen)))
		{
			return false;
		}
		// Update the in-game viewport's cached cursor without moving the desktop pointer.
		const FGeometry& Geometry = Widget->GetCachedGeometry();
		const FVector2D LocalToPixels = UE::Slate::Viewport::GetViewportLocalToPixelScale(Geometry,
			FVector2D(Viewport->GetSizeXY()));
		const FVector2D Cursor = Geometry.LocalToAbsolute(Screen / LocalToPixels);
		Viewport->OnMouseMove(Geometry, FPointerEvent(0, Cursor, Cursor, TSet<FKey>(),
			FKey(), 0.0f, FModifierKeysState()));
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		const bool bHaveMouse = Controller.GetMousePosition(MouseX, MouseY);
		return Test.TestTrue(FString::Printf(TEXT("Viewport cursor is at the target (projected %s, cached %d,%d, mouse attached %d)"),
			*Screen.ToString(), Viewport->GetMouseX(), Viewport->GetMouseY(), FSlateApplication::Get().IsMouseAttached()),
			bHaveMouse && FVector2D::DistSquared(Screen, FVector2D(MouseX, MouseY)) < 4.0);
	}

	TSharedPtr<SWidget> FindDescendant(const TSharedRef<SWidget>& Widget, TFunctionRef<bool(const TSharedRef<SWidget>&)> Matches)
	{
		if (Matches(Widget)) { return Widget; }
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SWidget> Found = FindDescendant(Children->GetChildAt(Index), Matches))
			{
				return Found;
			}
		}
		return nullptr;
	}

	TSharedPtr<SButton> FindButtonWithLabel(const TSharedRef<SWidget>& Root, const TCHAR* Label)
	{
		return StaticCastSharedPtr<SButton>(FindDescendant(Root, [Label](const TSharedRef<SWidget>& W)
		{
			if (W->GetType() != TEXT("SButton")) { return false; }
			const auto& Content = StaticCastSharedRef<SButton>(W)->GetContent();
			return Content->GetType() == TEXT("STextBlock") && StaticCastSharedRef<STextBlock>(Content)->GetText().ToString() == Label;
		}));
	}

	TSharedPtr<SWidget> FindAncestor(TSharedPtr<SWidget> Widget, FName Type)
	{
		while (Widget && Widget->GetType() != Type) { Widget = Widget->GetParentWidget(); }
		return Widget;
	}

	struct FBurnStart
	{
		double FuelKg = 0.0;
		double UserThrottleTimeSec = 0.0;
		double IdleCheckTimeSec = 0.0;
	};

	enum class EBurnCheck { Auto, Cancel, Manual, Restore };

	bool RoundTripNodeBurn(FAutomationTestBase& Test, ACosmPlayerController& Controller, bool bFiring)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmSaveSubsystem& Saves = *World.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		UCosmFlightControlSubsystem& Flight = *World.GetSubsystem<UCosmFlightControlSubsystem>();
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		const FGuid VesselId = Vessel->GetPersistentId();
		const FCosmVesselFlightState Before = Flight.ReadState(Vessel);
		const double Throttle = Vessel->GetThrottle();
		const double FuelKg = Vessel->GetFuelKg();
		const FString Slot = TEXT("qa-node-") + FGuid::NewGuid().ToString();
		const FString InvalidSlot = Slot + TEXT("-bad-body");
		ON_SCOPE_EXIT { Saves.DeleteSlot(Slot); Saves.DeleteSlot(InvalidSlot); };
		FString Error;
		if (!Test.TestTrue(TEXT("Save a real flight program"), Saves.SaveSlot(Slot, Error)))
		{
			Test.AddError(Error);
			return false;
		}
		if (bFiring)
		{
			UCosmSaveGame* Broken = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
			if (!Test.TestTrue(TEXT("Only the working vessel has a program"), Broken && Broken->FlightPrograms.Num() == 1
				&& !Broken->FlightPrograms[0].BodyNames.IsEmpty())) { return false; }
			Broken->FlightPrograms[0].BodyNames[0] = TEXT("Missing-Flying-Body");
			if (!Test.TestTrue(TEXT("Store invalid reference in isolated slot"), UGameplayStatics::SaveGameToSlot(Broken, InvalidSlot, 0)))
			{
				return false;
			}
			Test.TestFalse(TEXT("Reject a program with a missing body"), Saves.LoadSlot(InvalidSlot, Error));
			Test.TestTrue(TEXT("Rejected load preserves the running burn"), Flight.ReadState(Vessel).bNodeBurnIgnitionSet);
			Test.TestEqual(TEXT("Rejected load preserves throttle"), Vessel->GetThrottle(), Throttle);
		}
		Controller.CosmNodeClear();
		Test.TestFalse(TEXT("Clearing removes the original program"), Flight.ReadState(Vessel).bNodeBurnActive);
		Error.Reset();
		if (!Test.TestTrue(TEXT("Load the isolated slot"), Saves.LoadSlot(Slot, Error)))
		{
			Test.AddError(Error);
			return false;
		}
		Vessel = CastChecked<AVessel>(Controller.GetPawn());
		const FCosmVesselFlightState& After = Flight.ReadState(Vessel);
		Test.TestEqual(TEXT("Restore the program to its vessel"), Vessel->GetPersistentId(), VesselId);
		Test.TestTrue(TEXT("Resume the same execution phase"), After.bNodeBurnActive
			&& After.bNodeBurnIgnitionSet == bFiring && After.bNodeBurnWaiting == Before.bNodeBurnWaiting);
		Test.TestEqual(TEXT("Preserve scheduled ignition"), After.NodeBurnIgnitionTime, Before.NodeBurnIgnitionTime);
		Test.TestEqual(TEXT("Preserve original velocity at ignition"), After.NodeBurnStartVel, Before.NodeBurnStartVel);
		Test.TestEqual(TEXT("Preserve remaining propellant"), Vessel->GetFuelKg(), FuelKg, 0.001);
		Test.TestEqual(TEXT("Preserve applied throttle"), Vessel->GetThrottle(), Throttle, 1e-6);
		return !Test.HasAnyErrors();
	}

	void AddNodeBurnSteps(FAutomationTestBase& Test, FGameplayScenario& Scenario, EBurnCheck Check)
	{
		const TSharedRef<FBurnStart> Start = MakeShared<FBurnStart>();
		Scenario.AddStep(TEXT("placing the vessel in a Foundry-1 parking orbit"), [](ACosmPlayerController& Controller)
		{
			Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
			return true;
		});
		Scenario.AddStep(TEXT("preparing a 20 m/s prograde node"), [&Test, Start, Check](ACosmPlayerController& Controller)
		{
			AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
			Test.TestTrue(TEXT("Parking orbit is on rails"), Vessel->IsOnRails());
			Controller.CosmNode();
			Controller.CosmNodeAdjust(0, 20.0f);
			FCosmManeuverNode Node;
			if (!Test.TestTrue(TEXT("Prograde node is valid"), Controller.GetActiveManeuverNode(Node)))
			{
				return true;
			}
			Test.TestEqual(TEXT("Requested node delta-v"), Node.DeltaVMps.Size(), 20.0, 0.01);
			Start->FuelKg = Vessel->GetFuelKg();
			Start->UserThrottleTimeSec = Node.NodeTimeSec + 0.3;
			Test.TestTrue(TEXT("The test vessel has fuel"), Start->FuelKg > 0.0);

			// Set the initial clock and attitude near ignition. The execution itself
			// advances through the normal simulation and burns real propellant.
			UWorld* World = Controller.GetWorld();
			World->GetSubsystem<UCosmTimeSubsystem>()->SetUniverseTime(Node.NodeTimeSec - (Check == EBurnCheck::Restore ? 10.0 : 1.0));
			World->GetSubsystem<UCosmOrbitSubsystem>()->UpdatePositionsNow();
			Vessel->SetActorRotation(FRotationMatrix::MakeFromZ(Node.DeltaVMps.GetSafeNormal()).Rotator());
			return true;
		});
		Scenario.AddStep(TEXT("executing the finite burn"), [&Test, Check](ACosmPlayerController& Controller)
		{
			if (Check == EBurnCheck::Manual)
			{
				Controller.CosmNodeManualBurn();
			}
			else
			{
				Controller.CosmNodeExecute();
			}
			if (Check == EBurnCheck::Restore)
			{
				Test.TestTrue(TEXT("Save during coast before ignition"), Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()
					->ReadState(CastChecked<AVessel>(Controller.GetPawn())).bNodeBurnWaiting);
				RoundTripNodeBurn(Test, Controller, false);
			}
			return true;
		});
		if (Check == EBurnCheck::Manual)
		{
			Scenario.AddStep(TEXT("waiting past ignition for player throttle input"), [&Test, Start](ACosmPlayerController& Controller)
			{
				AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
				Test.TestEqual(TEXT("Manual guidance leaves throttle under player control"), Vessel->GetThrottle(), 0.0);
				Test.TestEqual(TEXT("Manual guidance waits with full initial fuel"), Vessel->GetFuelKg(), Start->FuelKg, 0.001);
				const UCosmTimeSubsystem* Time = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
				if (Time->GetUniverseTime() < Start->UserThrottleTimeSec)
				{
					return false;
				}
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
				return true;
			});
		}
		Scenario.AddStep(TEXT("observing thrust and propellant consumption before the node clears"), [&Test, Start, Check](ACosmPlayerController& Controller)
		{
			AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
			FCosmManeuverNode Node;
			if (!Test.TestTrue(TEXT("Node stays queued until thrust is observed"), Controller.GetActiveManeuverNode(Node)))
			{
				return true;
			}
			const double MinThrottle = Check == EBurnCheck::Manual ? 0.35 : 0.0;
			if (Vessel->GetFuelKg() >= Start->FuelKg || Vessel->GetThrottle() <= MinThrottle)
			{
				return false;
			}
			if (Check == EBurnCheck::Cancel)
			{
				Controller.CosmNodeClear();
			}
			if (Check == EBurnCheck::Restore)
			{
				RoundTripNodeBurn(Test, Controller, true);
			}
			if (Check == EBurnCheck::Manual)
			{
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
			}
			return true;
		});
		Scenario.AddStep(TEXT("the node to clear and the throttle to remain off"), [&Test, Start](ACosmPlayerController& Controller)
		{
			FCosmManeuverNode Node;
			if (Controller.GetActiveManeuverNode(Node))
			{
				return false;
			}
			AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
			const double Now = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
			Test.TestEqual(TEXT("Throttle cut after execution"), Vessel->GetThrottle(), 0.0);
			Test.TestTrue(TEXT("Finite burn consumed propellant"), Vessel->GetFuelKg() < Start->FuelKg);
			if (Start->IdleCheckTimeSec == 0.0)
			{
				Start->IdleCheckTimeSec = Now + 0.25;
			}
			return Now >= Start->IdleCheckTimeSec;
		});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineFiniteNodeBurn, "CosmFoundry.Baseline.FiniteNodeBurn", GameplayFlags)
bool FCosmBaselineFiniteNodeBurn::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	AddNodeBurnSteps(*this, *Scenario, EBurnCheck::Auto);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineCancelNodeBurn, "CosmFoundry.Baseline.CancelNodeBurn", GameplayFlags)
bool FCosmBaselineCancelNodeBurn::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	AddNodeBurnSteps(*this, *Scenario, EBurnCheck::Cancel);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineManualNodeBurn, "CosmFoundry.Baseline.ManualNodeBurn", GameplayFlags)
bool FCosmBaselineManualNodeBurn::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	AddNodeBurnSteps(*this, *Scenario, EBurnCheck::Manual);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRestoreNodeBurn, "CosmFoundry.Flight.RestoreNodeBurn", GameplayFlags)
bool FCosmRestoreNodeBurn::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	AddNodeBurnSteps(*this, *Scenario, EBurnCheck::Restore);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineAssemblyLaunch, "CosmFoundry.Baseline.AssemblyLaunch", GameplayFlags)
bool FCosmBaselineAssemblyLaunch::RunTest(const FString& Parameters)
{
	struct FLaunchState
	{
		FCosmBodyHandle Body;
		double PadRadiusM = 0.0;
		double FuelKg = 0.0;
		double SavedThrottle = 0.0;
	};
	const TSharedRef<FLaunchState> Launch = MakeShared<FLaunchState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("assembling and rolling the stock craft out of the VAB"), [this, Launch](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		TWeakObjectPtr<AVessel> Original = CastChecked<AVessel>(Controller.GetPawn());
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("The existing vessel can enter VAB"), Vab && Vab->EnterVab(&Controller)))
		{
			return true;
		}
		TestFalse(TEXT("The stock craft passes VAB validation"), Vab->HasErrors());
		const int32 PartCount = Vab->GetStats().PartCount;
		TestTrue(TEXT("The stock craft contains multiple parts"), PartCount > 1);
		Vab->StartLaunch();
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Launch possesses a vessel"), Vessel))
		{
			return true;
		}
		TestTrue(TEXT("Launch creates and possesses a new vessel, retaining the original"), Original.IsValid() && Original.Get() != Vessel);
		TestFalse(TEXT("Launching closes VAB"), Vab->IsInVab());
		TestEqual(TEXT("Launched part count equals the editor's craft"), Vessel->GetPartStates().Num(), PartCount);
		TestEqual(TEXT("Fresh vessel starts on stage zero"), Vessel->GetCurrentStage(), 0);
		// Full 143384 kg craft: the 2.6 m and 1.6 m upper engines now occupy
		// their own bays rather than intersecting the preceding tanks.
		TestEqual(TEXT("Default stack retains all four radial fins and six instruments"), PartCount, 21);
		// Round/tapered catalog parts carry their model-derived COM (frustum/cone
	// integration), the four radial fins use their GLB convex hull COM and the
	// multi-band hull parts (pods/engines/heat shields) use their integrated
	// two-band hull COM; the stack centre moved 10.819617 -> 10.807046 ->
	// 10.806976 -> 10.805793 m with unchanged masses.
	TestEqual(TEXT("Default full rocket uses the wet assembly centre"), Vessel->CenterOfMassLocalM.Z, 10.805793, 1.0e-5);
		TestTrue(TEXT("Fresh vessel starts parked on the pad"), Vessel->IsLandedSleeping());
		FVector Position;
		FVector Velocity;
		if (TestTrue(TEXT("Pad state is relative to the home planet"), Vessel->GetBodyRelativeState(Home.Handle, Position, Velocity)))
		{
			TestTrue(TEXT("Pad has zero body-relative speed"), Velocity.Size() < 0.01);
			Launch->Body = Home.Handle;
			Launch->PadRadiusM = Position.Size();
		}
		Launch->FuelKg = Vessel->GetFuelKg();
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
		// Hold the throttle axis explicitly: a simulated key press is a one-shot
		// event, and a hull that is asleep when it arrives never sees the axis.
		Vessel->SetVirtualThrottleAxis(1.0f);
		return true;
	});
	Scenario->AddStep(TEXT("the launched craft to burn fuel and rise above its pad"), [this, Launch](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		FVector Position;
		FVector Velocity;
		if (!Vessel->GetBodyRelativeState(Launch->Body, Position, Velocity)
			|| Position.Size() < Launch->PadRadiusM + 5.0 || Vessel->GetFuelKg() >= Launch->FuelKg)
		{
			return false;
		}
		Vessel->SetSasMode(int32(ECosmVesselSasMode::Stability));
		const FCosmVesselSteeringState Before = Vessel->CaptureSteeringState();
		Launch->SavedThrottle = Before.Throttle;
		TestTrue(TEXT("Manual ascent is under power"), Before.Throttle > 0.0);

		UCosmSaveSubsystem* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const FString Slot = TEXT("CosmManualFlight_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		const bool bSaved = Saves->SaveSlot(Slot, Error);
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
		Vessel->SetVirtualThrottleAxis(0.0f);
		Vessel->CutThrottle();
		Vessel->SetSasMode(int32(ECosmVesselSasMode::Off));
		if (!bSaved || !Saves->LoadSlot(Slot, Error)) { AddError(Error); return true; }
		const auto After = CastChecked<AVessel>(Controller.GetPawn())->CaptureSteeringState();
		TestEqual(TEXT("Manual throttle survives reload"), After.Throttle, Before.Throttle, 1.e-6);
		TestTrue(TEXT("Manual attitude hold survives reload"), After.SasMode == Before.SasMode
			&& After.SasHoldRotation.Equals(Before.SasHoldRotation, 1.e-5));
		TestTrue(TEXT("Angular velocity survives reload"),
			After.ManualAngularVelocityLocalRad.Equals(Before.ManualAngularVelocityLocalRad, 1.e-6));
		return true;
	});
	Scenario->AddStep(TEXT("staging after resuming a manual ascent"), [this, Launch](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		TestEqual(TEXT("Released throttle key stays released"), Vessel->GetThrottle(), Launch->SavedThrottle, 1.e-6);
		Vessel->CutThrottle();
		Vessel->SetSasMode(int32(ECosmVesselSasMode::Off));
		const double UpperStageFuelKg = Vessel->GetStageFuelKgArray().IsValidIndex(1) ? Vessel->GetStageFuelKgArray()[1] : 0.0;
		Controller.CosmStage();
		TestEqual(TEXT("The launched craft can separate its first stage"), Vessel->GetCurrentStage(), 1);
		// The 36809 kg surviving stack uses the same original pad datum.
		TestEqual(TEXT("Staging computes a new wet centre for the surviving stack"),
			Vessel->CenterOfMassLocalM.Z, 19.702561, 1.0e-5);
		TestTrue(TEXT("Separation retains the upper stage propellant"), UpperStageFuelKg > 0.0
			&& Vessel->GetStageFuelKgArray().IsValidIndex(1)
			&& FMath::IsNearlyEqual(Vessel->GetStageFuelKgArray()[1], UpperStageFuelKg));
		return true;
	});
	Scenario->AddStep(TEXT("engaging rails from a near-orbit ascent state on the same staged craft"), [this, Launch](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (GetHomeBody(*this, *Controller.GetWorld(), Home))
		{
			const double RadiusM = Home.SurfaceRadiusM + 240000.0;
			const double SpeedMps = FMath::Sqrt(Home.GM / RadiusM);
			Vessel->SetBodyRelativeState(Launch->Body, FVector::ForwardVector * RadiusM,
				FVector::RightVector * SpeedMps + FVector::ForwardVector * 5.0);
			Vessel->ToggleManual();
			FCosmBodyHandle Parent;
			FOrbitalElements Elements;
			TestTrue(TEXT("The staged craft can enter a stable home orbit"), Vessel->IsOnRails()
				&& Vessel->GetOrbitElements(Elements, Parent) && Parent == Launch->Body
				&& Elements.Eccentricity < 1.0
				&& Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) > Home.SurfaceRadiusM + Home.AtmosphereTopM);
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

namespace
{
	AVessel* PrepareMapRoundTrip(FAutomationTestBase& Test, ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* First = CastChecked<AVessel>(Controller.GetPawn());
		AVessel* Second = World.SpawnActor<AVessel>();
		FCosmBodyInfo Home;
		if (!Test.TestNotNull(TEXT("Second independent vessel"), Second) || !GetHomeBody(Test, World, Home))
		{
			return nullptr;
		}
		const double RadiusM = Home.SurfaceRadiusM + 220000.0;
		Test.TestTrue(TEXT("Second vessel is in a stable parking orbit"), Second->ForceRailsStateAround(Home.Handle,
			Home.UniPosM + FVector(RadiusM, 0.0, 0.0), FVector(0.0, FMath::Sqrt(Home.GM / RadiusM), 0.0)));
		const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		if (!InvokeAction(Test, Controller, TEXT("ToggleOrbitMap")))
		{
			return nullptr;
		}
		Test.TestTrue(TEXT("Map owns the camera pawn"), Controller.IsMapMode() && Controller.GetPawn() == Controller.GetMapPawn());
		Test.TestTrue(TEXT("Map retains the original ship as terrain focus"), Origin->GetFocusActor() == First);
		Test.TestFalse(TEXT("Rebase pauses while the map is open"), Origin->IsRebaseEnabled());
		InvokeAction(Test, Controller, TEXT("ToggleOrbitMap"));
		Test.TestFalse(TEXT("Closing the map leaves flight view active"), Controller.IsMapMode());
		Test.TestTrue(TEXT("Closing the map restores the original pawn"), Controller.GetPawn() == First);
		Test.TestTrue(TEXT("Rebase resumes in flight view"), Origin->IsRebaseEnabled());
		Controller.SetNavigationVesselTarget(Second);
		return Second;
	}

	void CheckVesselSwitch(FAutomationTestBase& Test, ACosmPlayerController& Controller, const AVessel* Target)
	{
		const UCosmOriginSubsystem* Origin = Controller.GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
		Test.TestFalse(TEXT("Switching control leaves flight view active"), Controller.IsMapMode());
		Test.TestTrue(TEXT("Possession and origin focus follow the selected vessel"),
			Target && Controller.GetPawn() == Target && Origin->GetFocusActor() == Target);
		Test.TestTrue(TEXT("Rebase is enabled for the selected vessel"), Origin->IsRebaseEnabled());
		Test.TestNull(TEXT("Switching clears the former navigation target"), Controller.GetNavigationVesselTarget());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineMapAndVesselSwitch, "CosmFoundry.Baseline.MapAndVesselSwitch", GameplayFlags)
bool FCosmBaselineMapAndVesselSwitch::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("opening and closing the map and switching the active ship"), [this](ACosmPlayerController& Controller)
	{
		if (AVessel* Target = PrepareMapRoundTrip(*this, Controller))
		{
			Controller.CosmNextVessel();
			CheckVesselSwitch(*this, Controller, Target);
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSwarmMapRoundTrip, "CosmFoundry.Baseline.SwarmMapRoundTrip", GameplayFlags)
bool FCosmSwarmMapRoundTrip::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("creating the 10k satellite network and opening its map"), [this](ACosmPlayerController& Controller)
	{
		Controller.CosmSignalSatelliteStress(10000);
		const auto* Swarm = Controller.GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>();
		const auto* Signal = Controller.GetWorld()->GetSubsystem<UCosmSignalSubsystem>();
		if (TestNotNull(TEXT("Vessel records"), Swarm) && TestNotNull(TEXT("Signal graph"), Signal))
		{
			TestEqual(TEXT("All satellites were deployed"), Swarm->Num(), 10000);
			int32 Connected = 0;
			for (const FCosmSignalStatus& Status : Signal->GetStatuses())
			{
				Connected += Status.bConnected ? 1 : 0;
			}
			TestTrue(TEXT("At least 97% of the seeded network can reach a ground station"), Connected >= 9700);
			InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		}
		return true;
	});
	Scenario->AddStep(TEXT("observing repeated foreground map marker updates"),
		[this, FirstFrame = uint64(0), StartSec = 0.0, RecordId = FName(), FirstScreen = FVector2D::ZeroVector]
		(ACosmPlayerController& Controller) mutable
	{
		ACosm3DMapPawn* Map = Controller.GetMapPawn();
		if (!Map)
		{
			return false;
		}
		if (!FApp::CanEverRender())
		{
			// Foreground markers are projected through the player view. The
			// null-RHI baseline cannot exercise that path; the RenderedGame
			// Swarm group covers it with a real 1280x720 viewport.
			AddInfo(TEXT("NullRHI: foreground marker projection deferred to RenderedGame"));
			return true;
		}
		if (FirstFrame == 0)
		{
			TArray<FCosmMapVesselMarker> Markers;
			Map->GetVesselMarkers(Controller, Markers);
			const FCosmMapVesselMarker* Marker = Markers.FindByPredicate([](const FCosmMapVesselMarker& Candidate)
			{
				return !Candidate.RecordId.IsNone() && !Candidate.Vessel.IsValid();
			});
			if (!Marker)
			{
				return false;
			}
			RecordId = Marker->RecordId;
			FirstScreen = Marker->Screen;
			FirstFrame = GFrameCounter;
			StartSec = FPlatformTime::Seconds();
		}
		const uint64 Frames = GFrameCounter - FirstFrame;
		if (Frames < 180)
		{
			return false;
		}
		const auto* Swarm = Controller.GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>();
		const FCosmVesselRecord* Record = Swarm->FindRecord(RecordId);
		FVector2D Updated;
		if (TestNotNull(TEXT("The sampled satellite record remains available"), Record)
			&& TestTrue(TEXT("The sampled satellite projects onto the camera plane"),
				Map->ProjectUniverseToScreen(Record->PositionM, Updated)))
		{
			TestFalse(TEXT("Map positions follow orbit propagation"), Updated.Equals(FirstScreen, 0.01));
		}
		const double Elapsed = FPlatformTime::Seconds() - StartSec;
		AddInfo(FString::Printf(TEXT("10k map: %llu engine frames in %.3f wall seconds (%.2f ms/frame)"),
			Frames, Elapsed, Elapsed * 1000.0 / Frames));
		return true;
	});
	Scenario->AddStep(TEXT("round-tripping a satellite around a moving parent"),
		[this](ACosmPlayerController& Controller)
	{
		ACosm3DMapPawn* Map = Controller.GetMapPawn();
		if (!TestNotNull(TEXT("Map opened through player input"), Map))
		{
			return true;
		}
		UWorld* World = Controller.GetWorld();
		auto* Swarm = World->GetSubsystem<UCosmVesselSimulationSubsystem>();
		const auto* Time = World->GetSubsystem<UCosmTimeSubsystem>();
		const FCosmVesselRecord* Sample = Swarm->GetRecords().FindByPredicate([](const FCosmVesselRecord& Record)
		{
			return !Record.bDeepSpace && !Record.IsActive();
		});
		if (TestNotNull(TEXT("A planetary satellite is available"), Sample))
		{
			const FName Id = Sample->Id;
			Map->FocusSwarmRecord(Id);
			TestEqual(TEXT("The map selects this satellite"), Map->GetSelectedSwarmId(), Id);
			Swarm->UpdateOrbits(Time->GetUniverseTime(), true);
			const FVector BeforePosM = Sample->PositionM;
			const FVector BeforeVelMps = Sample->VelocityMps;
			if (TestNotNull(TEXT("Selected satellite can become a full vessel"), Swarm->PromoteRecord(Id))
				&& TestTrue(TEXT("Vessel can return to its record"), Swarm->DemoteRecord(Id)))
			{
				Swarm->UpdateOrbits(Time->GetUniverseTime(), true);
				TestTrue(TEXT("Universe position survives promotion and demotion"),
					Sample->PositionM.Equals(BeforePosM, 0.02));
				TestTrue(TEXT("Body-relative velocity survives promotion and demotion"),
					Sample->VelocityMps.Equals(BeforeVelMps, 0.001));
			}
		}
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		// Include the whole seeded network to exercise both presentation caps.
		Swarm->PromoteNearby(Controller.GetPawn(), 1.0e13, 8);
		int32 Active = 0;
		for (const FCosmVesselRecord& Record : Swarm->GetRecords())
		{
			Active += Record.IsActive() ? 1 : 0;
		}
		TestEqual(TEXT("Only eight nearby records acquire actors"), Active, 8);
		Swarm->UpdateNearFieldRenderer(FVector::ZeroVector, 1.0e13);
		TActorIterator<ACosmVesselSwarmRenderer> NearRenderer(World);
		if (TestTrue(TEXT("Nearby records create the instance renderer"), static_cast<bool>(NearRenderer)))
		{
			const auto* Instances = Cast<UInstancedStaticMeshComponent>(NearRenderer->GetRootComponent());
			if (TestNotNull(TEXT("Near-field instances"), Instances))
			{
				TestEqual(TEXT("Near-field instances are capped"), Instances->GetInstanceCount(), 512);
				Swarm->UpdateNearFieldRenderer(FVector(1.0e15), 1.0);
				TestEqual(TEXT("Leaving the near field clears its proxies"), Instances->GetInstanceCount(), 0);
			}
		}
		Controller.CosmSignalSatelliteClear();
		TestEqual(TEXT("Clearing the stress network removes all records"), Swarm->Num(), 0);
		TestEqual(TEXT("The route graph returns to the original vessel"),
			World->GetSubsystem<UCosmSignalSubsystem>()->GetStatuses().Num(), 1);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineSeparateVesselPlans, "CosmFoundry.Baseline.SeparateVesselPlans", GameplayFlags)
bool FCosmBaselineSeparateVesselPlans::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("creating and clearing independent maneuver plans after changing vessels"), [this](ACosmPlayerController& Controller)
	{
		AVessel* First = CastChecked<AVessel>(Controller.GetPawn());
		AVessel* Second = PrepareMapRoundTrip(*this, Controller);
		if (!Second)
		{
			return true;
		}
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		Controller.CosmNode();
		Controller.CosmNodeAdjust(0, 20.0f);
		FCosmManeuverNode Node;
		TestTrue(TEXT("The first vessel has a plan"), Controller.GetActiveManeuverNode(Node));
		Controller.CosmNextVessel();
		TestTrue(TEXT("The second vessel is controlled"), Controller.GetPawn() == Second);
		TestFalse(TEXT("The second vessel starts with its own empty plan"), Controller.GetActiveManeuverNode(Node));
		Controller.CosmNode();
		Controller.CosmNodeAdjust(0, 10.0f);
		TestTrue(TEXT("The second vessel creates its own plan"), Controller.GetActiveManeuverNode(Node));
		TestEqual(TEXT("The second vessel's requested delta-v"), Node.DeltaVMps.Size(), 10.0, 0.01);
		Controller.CosmNodeClear();
		TestFalse(TEXT("Clearing affects the selected vessel"), Controller.GetActiveManeuverNode(Node));
		Controller.CosmNextVessel();
		TestTrue(TEXT("The first vessel is controlled again"), Controller.GetPawn() == First);
		TestTrue(TEXT("The first vessel still has its plan"), Controller.GetActiveManeuverNode(Node));
		TestEqual(TEXT("The first vessel retains its requested delta-v"), Node.DeltaVMps.Size(), 20.0, 0.01);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFlightRecorderRoundTrip, "CosmFoundry.Flight.RecorderRoundTrip", GameplayFlags)
bool FCosmFlightRecorderRoundTrip::RunTest(const FString& Parameters)
{
	struct FRecording { FGuid Ship; FGuid Observer; int32 RestoredCount = 0; };
	const TSharedRef<FRecording> Recording = MakeShared<FRecording>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("starting a recorder and switching ships"), [this, Recording](ACosmPlayerController& Controller)
	{
		AVessel* Ship = CastChecked<AVessel>(Controller.GetPawn());
		AVessel* Observer = PrepareMapRoundTrip(*this, Controller);
		if (!Observer) { return true; }
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Home)) { return true; }
		const double RadiusM = Home.SurfaceRadiusM + 200000.0;
		if (!TestTrue(TEXT("Place the recorder at a known datum altitude"), Ship->ForceRailsStateAround(Home.Handle,
			Home.UniPosM + FVector(RadiusM, 0, 0), FVector(0, FMath::Sqrt(Home.GM / RadiusM), 0)))) { return true; }
		Recording->Ship = Ship->GetPersistentId();
		Recording->Observer = Observer->GetPersistentId();
		auto* Recorder = Ship->GetWorld()->GetSubsystem<UCosmFlightRecorderSubsystem>();
		if (!TestTrue(TEXT("First measurement starts a recording"), Recorder->SetRecording(*Ship, true))) { return true; }
		const FCosmFlightSample& Initial = Recorder->Find(Recording->Ship)->Sample(0);
		TestEqual(TEXT("Measurement uses the orbit's reference body"), Initial.Body, HomeBodyName);
		TestEqual(TEXT("Instrument reports parking altitude in metres"), Initial.AltitudeM, 200000.0, 1.0);
		TestEqual(TEXT("Measurement uses the vessel's own epoch"), Initial.EpochSec, Ship->GetStateUniverseTimeSec());
		TestEqual(TEXT("Radial speed in circular parking orbit"), Initial.VerticalSpeedMps(), 0.0, 0.05);
		Controller.CosmNextVessel();
		TestTrue(TEXT("Observer becomes the active vessel"), Controller.GetPawn() == Observer);
		return true;
	});
	Scenario->AddStep(TEXT("saving and restoring a background recording"), [this, Recording](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		auto* Recorder = World.GetSubsystem<UCosmFlightRecorderSubsystem>();
		const FCosmFlightLog* Log = Recorder->Find(Recording->Ship);
		if (!TestNotNull(TEXT("Recorder still belongs to first ship"), Log)) { return true; }
		if (Log->Samples.Num() < 3) { return false; }
		Recording->RestoredCount = Log->Samples.Num();
		const double FirstEpoch = Log->Sample(0).EpochSec;
		const double LastEpoch = Log->Sample(Recording->RestoredCount - 1).EpochSec;
		TestNull(TEXT("Switching vessels never starts the observer's recorder"), Recorder->Find(Recording->Observer));
		const FString Slot = TEXT("qa-recorder-") + FGuid::NewGuid().ToString();
		auto* Saves = World.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!TestTrue(TEXT("Write recording to slot"), Saves->SaveSlot(Slot, Error))) { AddError(Error); return true; }
		Controller.CosmNextVessel();
		Recorder->SetRecording(*CastChecked<AVessel>(Controller.GetPawn()), false);
		if (!TestTrue(TEXT("Restore saved recording"), Saves->LoadSlot(Slot, Error))) { AddError(Error); return true; }
		TestEqual(TEXT("Load possesses the original observer"), CastChecked<AVessel>(Controller.GetPawn())->GetPersistentId(), Recording->Observer);
		Log = Recorder->Find(Recording->Ship);
		if (!TestTrue(TEXT("Read restores recording flag and count"), Log && Log->bRecording && Log->Samples.Num() == Recording->RestoredCount)) { return true; }
		TestEqual(TEXT("Read retains first measurement"), Log->Sample(0).EpochSec, FirstEpoch);
		TestEqual(TEXT("Read does not add a duplicate measurement"), Log->Sample(Recording->RestoredCount - 1).EpochSec, LastEpoch);
		return true;
	});
	Scenario->AddStep(TEXT("exporting the resumed recording"), [this, Recording](ACosmPlayerController& Controller)
	{
		auto* Recorder = Controller.GetWorld()->GetSubsystem<UCosmFlightRecorderSubsystem>();
		const FCosmFlightLog* Log = Recorder->Find(Recording->Ship);
		if (!Log || Log->Samples.Num() <= Recording->RestoredCount) { return false; }
		Controller.CosmNextVessel();
		auto* Ship = CastChecked<AVessel>(Controller.GetPawn());
		if (!TestEqual(TEXT("Board the recording ship"), Ship->GetPersistentId(), Recording->Ship)) { return true; }
		Recorder->SetRecording(*Ship, false);
		TestFalse(TEXT("STOP freezes the recording"), Log->bRecording);
		FString File;
		if (!TestTrue(TEXT("Export flight CSV"), Recorder->ExportCsv(Recording->Ship, File))) { AddError(File); return true; }
		ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };
		TArray<FString> Lines;
		if (!TestTrue(TEXT("Read CSV back from disk"), FFileHelper::LoadFileToStringArray(Lines, *File))
			|| !TestEqual(TEXT("Every retained sample exported exactly once"), Lines.Num(), Log->Samples.Num() + 1)) { return true; }
		TestTrue(TEXT("Header declares frame, units and epoch"), Lines[0].StartsWith(TEXT("vessel_guid,universe_s,reference_body,x_m")));
		for (int32 I = 0; I < Log->Samples.Num(); ++I)
		{
			TArray<FString> Columns;
			Lines[I + 1].ParseIntoArray(Columns, TEXT(","), false);
			if (!TestEqual(TEXT("All telemetry columns exported"), Columns.Num(), 18)) { break; }
			TestEqual(TEXT("Exported vessel ID"), Columns[0], Recording->Ship.ToString());
			TestEqual(TEXT("Chronological sample epoch"), FCString::Atod(*Columns[1]), Log->Sample(I).EpochSec, 1e-7);
			TestEqual(TEXT("Exported reference body"), Columns[2], FString(TEXT("\"Foundry-1\"")));
			TestEqual(TEXT("Exported fuel"), FCString::Atod(*Columns[14]), Log->Sample(I).FuelKg, 1e-5);
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmInstrumentControls, "CosmFoundry.Rendered.FlightInstruments",
	GameplayFlags | EAutomationTestFlags::NonNullRHI)
bool FCosmInstrumentControls::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("opening the virtual controls"), [this](ACosmPlayerController& Controller)
	{
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		InvokeAction(*this, Controller, TEXT("ToggleControlPanel"));
		return true;
	});
	Scenario->AddStep(TEXT("operating the flight instruments in the real control panel"), [this](ACosmPlayerController& Controller)
	{
		TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow();
		if (!Window) { return false; }
		TSharedPtr<SButton> Record = FindButtonWithLabel(Window->GetContent(), TEXT("REC"));
		if (!Record) { return false; }
		TSharedPtr<SWidget> Parent = FindAncestor(Record, TEXT("SExpandableArea"));
		if (!TestTrue(TEXT("Recorder is part of the expandable instrument panel"), Parent.IsValid())) { return true; }
		StaticCastSharedPtr<SExpandableArea>(Parent)->SetExpanded(true);
		Record->SimulateClick();
		auto* Ship = CastChecked<AVessel>(Controller.GetPawn());
		const FCosmFlightLog* Log = Ship->GetWorld()->GetSubsystem<UCosmFlightRecorderSubsystem>()->Find(Ship->GetPersistentId());
		if (!TestTrue(TEXT("REC starts measurement on the controlled ship"), Log && Log->bRecording)) { return true; }
		TSharedPtr<SButton> Stop = FindButtonWithLabel(Parent.ToSharedRef(), TEXT("STOP"));
		if (TestTrue(TEXT("The same control changes to STOP"), Stop.IsValid())) { Stop->SimulateClick(); }
		TestFalse(TEXT("STOP ends the recording"), Log->bRecording);
		if (auto Scroll = StaticCastSharedPtr<SScrollBox>(FindAncestor(Parent, TEXT("SScrollBox"))))
		{
			Scroll->ScrollDescendantIntoView(Record, false);
		}
		return true;
	});
	Scenario->AddStep(TEXT("changing a visible instrument in the game viewport"), [this](ACosmPlayerController&)
	{
		auto Window = GEngine->GameViewport->GetWindow();
		auto Record = Window ? FindButtonWithLabel(Window->GetContent(), TEXT("REC")) : nullptr;
		auto Parent = FindAncestor(Record, TEXT("SExpandableArea"));
		if (!Parent) { return false; }
		auto Fields = FindButtonWithLabel(Parent.ToSharedRef(), TEXT("FIELDS"));
		if (!TestTrue(TEXT("Instrument field selector exists"), Fields.IsValid())) { return true; }
		Fields->SimulateClick();
		const auto Altitude = FindDescendant(Parent.ToSharedRef(), [](const auto& W)
		{
			return W->GetType() == TEXT("STextBlock") && StaticCastSharedRef<STextBlock>(W)->GetText().ToString() == TEXT("Altitude");
		});
		auto Checkbox = StaticCastSharedPtr<SCheckBox>(FindAncestor(Altitude, TEXT("SCheckBox")));
		auto FieldList = FindAncestor(Checkbox, TEXT("SBox"));
		if (!TestTrue(TEXT("Altitude choices expand in the panel"), Checkbox && FieldList && FieldList->GetVisibility().IsVisible())) { return true; }
		const TCHAR* Section = TEXT("CosmFoundry.FlightInstruments");
		int32 Original = 0;
		const bool bHadSetting = GConfig->GetInt(Section, TEXT("Fields"), Original, GGameUserSettingsIni);
		const bool bInitial = Checkbox->IsChecked();
		Checkbox->ToggleCheckedState();
		int32 SavedFields = 0;
		TestTrue(TEXT("Real field selector persists altitude bit"), GConfig->GetInt(Section, TEXT("Fields"), SavedFields, GGameUserSettingsIni)
			&& bool(SavedFields & 1) != bInitial && Checkbox->IsChecked() != bInitial);
		const auto AltitudeReadout = FindDescendant(Parent.ToSharedRef(), [](const auto& W)
		{
			return W->GetType() == TEXT("STextBlock")
				&& StaticCastSharedRef<STextBlock>(W)->GetText().ToString().Contains(TEXT("\nAltitude   "));
		});
		TestEqual(TEXT("Live readout changes with the selected field"), AltitudeReadout.IsValid(), !bInitial);
		const auto SpeedChoice = FindDescendant(Parent.ToSharedRef(), [](const auto& W)
		{
			return W->GetType() == TEXT("STextBlock")
				&& StaticCastSharedRef<STextBlock>(W)->GetText().ToString() == TEXT("Orbital / surface speed");
		});
		auto SpeedCheckbox = StaticCastSharedPtr<SCheckBox>(FindAncestor(SpeedChoice, TEXT("SCheckBox")));
		if (TestTrue(TEXT("Speed field choice is exposed"), SpeedCheckbox.IsValid()))
		{
			const bool bHadSpeed = SpeedCheckbox->IsChecked();
			if (!bHadSpeed) { SpeedCheckbox->ToggleCheckedState(); }
			const auto SpeedReadout = FindDescendant(Parent.ToSharedRef(), [](const auto& W)
			{
				if (W->GetType() != TEXT("STextBlock")) { return false; }
				const FString Text = StaticCastSharedRef<STextBlock>(W)->GetText().ToString();
				return Text.Contains(TEXT("\nOrbital / surface speed   "))
					&& Text.Contains(TEXT(" / ")) && Text.Contains(TEXT("m/s"));
			});
			TestTrue(TEXT("Instrument readout shows both orbital and surface speed"), SpeedReadout.IsValid());
			if (!bHadSpeed) { SpeedCheckbox->ToggleCheckedState(); }
		}
		Checkbox->ToggleCheckedState();
		Fields->SimulateClick();
		TestTrue(TEXT("Field choices collapse after editing"), FieldList->GetVisibility() == EVisibility::Collapsed);
		if (bHadSetting) { GConfig->SetInt(Section, TEXT("Fields"), Original, GGameUserSettingsIni); }
		else { GConfig->RemoveKey(Section, TEXT("Fields"), GGameUserSettingsIni); }
		GConfig->Flush(false, GGameUserSettingsIni);
		return true;
	});
	Scenario->AddStep(TEXT("editing, executing and stopping a mission from its Slate panel"), [this](ACosmPlayerController& Controller)
	{
		auto Window = GEngine->GameViewport->GetWindow();
		auto Run = Window ? FindButtonWithLabel(Window->GetContent(), TEXT("RUN SCRIPT")) : nullptr;
		auto Area = StaticCastSharedPtr<SExpandableArea>(FindAncestor(Run, TEXT("SExpandableArea")));
		if (!TestTrue(TEXT("Mission panel available"), Area.IsValid())) { return true; }
		Area->SetExpanded(true);
		auto Editor = StaticCastSharedPtr<SMultiLineEditableTextBox>(FindDescendant(Area.ToSharedRef(),
			[](const auto& W) { return W->GetType() == TEXT("SMultiLineEditableTextBox"); }));
		auto Stop = FindButtonWithLabel(Area.ToSharedRef(), TEXT("STOP SCRIPT"));
		if (!TestTrue(TEXT("Script editor and stop button available"), Editor && Stop)) { return true; }
		Editor->SetText(FText::FromString(TEXT("WAIT 30\nRECORD ON")));
		Run->SimulateClick();
		auto* Ship = CastChecked<AVessel>(Controller.GetPawn());
		auto* Flight = Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		TestTrue(TEXT("RUN SCRIPT submits the editor contents for this vessel"), Flight->ReadState(Ship).HasRunningScript());
		Stop->SimulateClick();
		TestFalse(TEXT("STOP SCRIPT releases the controls"), Flight->ReadState(Ship).HasRunningScript());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRenderedRcsHud, "CosmFoundry.Rendered.RcsHud",
	GameplayFlags | EAutomationTestFlags::NonNullRHI)
bool FCosmRenderedRcsHud::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("loading an RCS-equipped probe into flight view"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		Ship.ApplyCraftDefinition(CosmVesselAssembler::CreateSignalSatellite(&Ship));
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		return true;
	});
	Scenario->AddStep(TEXT("the RCS panel sits beside SAS with a start switch and six translation buttons"),
		[this](ACosmPlayerController& Controller)
	{
		TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow();
		if (!Window) { return false; }
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const TSharedPtr<SWidget> SasPanel = Controller.GetSasPanelWidget();
		const TSharedPtr<SWidget> RcsPanel = Controller.GetRcsPanelWidget();
		if (!TestTrue(TEXT("Both SAS and RCS flight HUD panels exist"), SasPanel.IsValid() && RcsPanel.IsValid()))
		{
			return true;
		}
		const TSharedPtr<SWidget> SasParent = SasPanel->GetParentWidget();
		const TSharedPtr<SWidget> RcsParent = RcsPanel->GetParentWidget();
		TestTrue(TEXT("RCS panel shares the bottom HUD row with SAS"),
			SasParent.IsValid() && SasParent == RcsParent);
		int32 SasIndex = INDEX_NONE, RcsIndex = INDEX_NONE;
		if (SasParent.IsValid())
		{
			if (FChildren* Children = SasParent->GetChildren())
			{
				for (int32 Index = 0; Index < Children->Num(); ++Index)
				{
					if (Children->GetChildAt(Index) == SasPanel) { SasIndex = Index; }
					if (Children->GetChildAt(Index) == RcsPanel) { RcsIndex = Index; }
				}
			}
		}
		TestEqual(TEXT("RCS panel is placed immediately to the right of SAS"), RcsIndex, SasIndex + 1);
		TestTrue(TEXT("SAS panel is visible in flight"), SasPanel->GetVisibility().IsVisible());
		TestTrue(TEXT("RCS panel is visible in flight"), RcsPanel->GetVisibility().IsVisible());
		TSharedPtr<SButton> Toggle = FindButtonWithLabel(RcsPanel.ToSharedRef(), TEXT("RCS ON"));
		if (!TestTrue(TEXT("Flight HUD has an RCS ON start/toggle button"), Toggle.IsValid())) { return true; }
		TestTrue(TEXT("SAS keeps its own toggle in the neighbouring panel"),
			FindButtonWithLabel(SasPanel.ToSharedRef(), TEXT("SAS OFF")).IsValid()
			|| FindButtonWithLabel(SasPanel.ToSharedRef(), TEXT("SAS ON")).IsValid());
		for (const TCHAR* Label : {TEXT("FWD [H]"), TEXT("BACK [N]"), TEXT("LEFT [J]"),
			TEXT("RIGHT [L]"), TEXT("DOWN [I]"), TEXT("UP [K]")})
		{
			TestTrue(FString::Printf(TEXT("RCS panel exposes the %s translation button"), Label),
				FindButtonWithLabel(RcsPanel.ToSharedRef(), Label).IsValid());
		}
		Toggle->SimulateClick();
		TestFalse(TEXT("Clicking RCS ON switches the vessel's RCS off"), Ship.IsRcsEnabled());
		return true;
	});
	Scenario->AddStep(TEXT("the HUD switch shows RCS OFF and re-arms the vessel"),
		[this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const TSharedPtr<SWidget> RcsPanel = Controller.GetRcsPanelWidget();
		if (!RcsPanel.IsValid()) { return true; }
		TestFalse(TEXT("Vessel stays switched off after the click"), Ship.IsRcsEnabled());
		TSharedPtr<SButton> Toggle = FindButtonWithLabel(RcsPanel.ToSharedRef(), TEXT("RCS OFF"));
		if (!TestTrue(TEXT("The HUD RCS button label flips to RCS OFF"), Toggle.IsValid())) { return true; }
		Toggle->SimulateClick();
		TestTrue(TEXT("Clicking RCS OFF re-arms the vessel"), Ship.IsRcsEnabled());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRenderedMapVesselMenu, "CosmFoundry.Rendered.MapVesselMenu",
	GameplayFlags | EAutomationTestFlags::NonNullRHI)
bool FCosmRenderedMapVesselMenu::RunTest(const FString& Parameters)
{
	const TSharedRef<TWeakObjectPtr<AVessel>> Target = MakeShared<TWeakObjectPtr<AVessel>>();
	const TSharedRef<FName> SatelliteId = MakeShared<FName>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("opening the map in a two-vessel world"), [this, Target](ACosmPlayerController& Controller)
	{
		*Target = PrepareMapRoundTrip(*this, Controller);
		if (Target->IsValid())
		{
			FCosmBodyInfo Home;
			if (GetHomeBody(*this, *Controller.GetWorld(), Home))
			{
				const double RadiusM = Home.SurfaceRadiusM + 220000.0;
				TestTrue(TEXT("Both ships share the same map marker"),
					CastChecked<AVessel>(Controller.GetPawn())->ForceRailsStateAround(Home.Handle,
						Home.UniPosM + FVector(RadiusM, 0.0, 0.0),
						FVector(0.0, FMath::Sqrt(Home.GM / RadiusM), 0.0)));
			}
			InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		}
		return true;
	});
	Scenario->AddStep(TEXT("selecting the second vessel's projected marker in the real map"), [this, Target](ACosmPlayerController& Controller)
	{
		ACosm3DMapPawn* Map = Controller.GetMapPawn();
		if (!Target->IsValid() || !MoveCursorToMapObject(*this, Controller, Target->Get()->GetUniversePosMeters()))
		{
			return false;
		}
		TArray<FCosmMapVesselMarker> Candidates;
		Map->GetVesselMarkersAtCursor(Controller, Candidates);
		if (!TestEqual(TEXT("Both overlapping ships can be picked"), Candidates.Num(), 2)
			|| !TestTrue(TEXT("The target ship is in the candidate list"), Candidates.ContainsByPredicate(
				[Target](const FCosmMapVesselMarker& Marker) { return Marker.Vessel.Get() == Target->Get(); })))
		{
			return true;
		}
		InvokeAction(*this, Controller, TEXT("ConfirmPlacement"));
		return true;
	});
	Scenario->AddStep(TEXT("the map context menu to offer SWITCH TO VESSEL"), [this, Target](ACosmPlayerController& Controller)
	{
		TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow();
		if (Target->IsValid() && Window)
		{
			if (const TSharedPtr<SButton> Candidate = FindButtonWithLabel(Window->GetContent(), *Target->Get()->GetName()))
			{
				Candidate->SimulateClick();
			}
		}
		TSharedPtr<SButton> Switch = Window ? FindButtonWithLabel(Window->GetContent(), TEXT("SWITCH TO VESSEL")) : nullptr;
		if (!Switch)
		{
			return false;
		}
		TestTrue(TEXT("Vessel context menu offers FOCUS VESSEL"),
			FindButtonWithLabel(Window->GetContent(), TEXT("FOCUS VESSEL")).IsValid());
		Switch->SimulateClick();
		CheckVesselSwitch(*this, Controller, Target->Get());
		return true;
	});
	Scenario->AddStep(TEXT("opening the map with a distant data-only satellite"), [this, SatelliteId](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *World, Home))
		{
			return true;
		}
		auto* Swarm = World->GetSubsystem<UCosmVesselSimulationSubsystem>();
		const double Now = World->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		FOrbitalElements Orbit;
		Orbit.SemiMajorAxisM = Home.SurfaceRadiusM + 220000.0;
		Orbit.Eccentricity = 0.0;
		Orbit.EpochTimeSec = Now;
		// The foreground ship starts on +X. Place the background record a quarter
		// orbit away so the two pointer hit regions cannot overlap.
		Orbit.MeanAnomalyAtEpoch = UE_DOUBLE_PI * 0.5;
		*SatelliteId = Swarm->AddRecord(CosmVesselAssembler::CreateSignalSatellite(World), Orbit, Home.Handle, {}, true, false);
		Swarm->UpdateOrbits(Now, true);
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		return true;
	});
	auto ClickRecord = [this, SatelliteId](ACosmPlayerController& Controller, bool bSecondClick)
	{
		auto* Swarm = Controller.GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>();
		const FCosmVesselRecord* Record = Swarm->FindRecord(*SatelliteId);
		ACosm3DMapPawn* Map = Controller.GetMapPawn();
		if (!TestNotNull(TEXT("Data-only satellite exists"), Record) || !TestNotNull(TEXT("Map is open"), Map))
		{
			return true;
		}
		if (bSecondClick && Map->GetSelectedSwarmId() != *SatelliteId)
		{
			return false;
		}
		TestFalse(TEXT("Satellite is still data-only before this click"), Record->IsActive());
		TArray<FCosmMapVesselMarker> Candidates;
		if (!bSecondClick)
		{
			FCosmBodyInfo Home;
			if (!GetHomeBody(*this, *Controller.GetWorld(), Home))
			{
				return true;
			}
			// The only satellite is at 90 degrees on this planar circle. At 25
			// degrees the displayed arc lies between the old six-point vertices.
			const double Angle = FMath::DegreesToRadians(25.0);
			const FVector ArcPointM = Home.UniPosM + Record->Elements.SemiMajorAxisM *
				FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
			if (!MoveCursorToMapObject(*this, Controller, ArcPointM))
			{
				return false;
			}
			Map->GetVesselMarkersAtCursor(Controller, Candidates);
			TestTrue(TEXT("The arc point is clear of foreground markers"), Candidates.IsEmpty());
			TestEqual(TEXT("A point on the displayed arc hits its orbit"), Map->HitTestSwarmOrbitAtScreen(&Controller), *SatelliteId);
		}
		if (!MoveCursorToMapObject(*this, Controller, Record->PositionM))
		{
			return false;
		}
		Map->GetVesselMarkersAtCursor(Controller, Candidates);
		if (TestEqual(TEXT("The pointer hits exactly one marker"), Candidates.Num(), 1))
		{
			TestEqual(TEXT("The pointer hits the satellite record"), Candidates[0].RecordId, *SatelliteId);
		}
		InvokeAction(*this, Controller, TEXT("ConfirmPlacement"));
		return true;
	};
	Scenario->AddStep(TEXT("selecting the data-only satellite marker"), [ClickRecord](ACosmPlayerController& Controller)
	{
		return ClickRecord(Controller, false);
	});
	Scenario->AddStep(TEXT("clicking the selected satellite marker again"), [ClickRecord](ACosmPlayerController& Controller)
	{
		return ClickRecord(Controller, true);
	});
	const TSharedRef<double> MenuOpenedSec = MakeShared<double>(0.0);
	Scenario->AddStep(TEXT("switching to the promoted satellite through its Slate menu"), [this, SatelliteId, MenuOpenedSec](ACosmPlayerController& Controller)
	{
		TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow();
		TSharedPtr<SButton> Switch = Window ? FindButtonWithLabel(Window->GetContent(), TEXT("SWITCH TO VESSEL")) : nullptr;
		if (!Switch)
		{
			return false;
		}
		// A player can read the menu longer than the 0.25-second flight LOD
		// interval. The scaled map camera must not evict the selected vessel.
		if (*MenuOpenedSec == 0.0)
		{
			*MenuOpenedSec = FPlatformTime::Seconds();
		}
		if (FPlatformTime::Seconds() - *MenuOpenedSec < 0.6)
		{
			return false;
		}
		auto* Swarm = Controller.GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>();
		const FCosmVesselRecord* Record = Swarm->FindRecord(*SatelliteId);
		AVessel* Promoted = Record ? Record->ActiveActor.Get() : nullptr;
		if (TestNotNull(TEXT("The second click promoted the selected satellite"), Promoted))
		{
			Switch->SimulateClick();
			CheckVesselSwitch(*this, Controller, Promoted);
			InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
			*MenuOpenedSec = FPlatformTime::Seconds();
		}
		return true;
	});
	Scenario->AddStep(TEXT("retaining the controlled satellite while the map is open"), [this, SatelliteId, Target, MenuOpenedSec](ACosmPlayerController& Controller)
	{
		if (FPlatformTime::Seconds() - *MenuOpenedSec < 0.6)
		{
			return false;
		}
		auto* Swarm = Controller.GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>();
		const FCosmVesselRecord* Record = Swarm->FindRecord(*SatelliteId);
		if (!TestTrue(TEXT("Opening the map retains the ship to return to"), Record && Record->IsActive()))
		{
			return true;
		}
		AVessel* Satellite = Record->ActiveActor.Get();
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		CheckVesselSwitch(*this, Controller, Satellite);
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		auto* Recorder = Controller.GetWorld()->GetSubsystem<UCosmFlightRecorderSubsystem>();
		const FGuid SatelliteGuid = Satellite->GetPersistentId();
		if (TestTrue(TEXT("Start recording the promoted satellite"), Recorder->SetRecording(*Satellite, true)))
		{
			TestFalse(TEXT("Active recording keeps the physical vessel"), Swarm->DemoteRecord(*SatelliteId));
			Recorder->SetRecording(*Satellite, false);
		}
		Controller.SwitchToVesselFromMap(Target->Get());
		CheckVesselSwitch(*this, Controller, Target->Get());
		TestFalse(TEXT("A stopped recording permits demotion"), Record->IsActive());
		TestNotNull(TEXT("The satellite history remains available"), Recorder->Find(SatelliteGuid));
		Swarm->ClearStressRecords();
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineColonyPlacement, "CosmFoundry.Baseline.ColonyPlacement", GameplayFlags)
bool FCosmBaselineColonyPlacement::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("placing a construction site through the building manager"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		UCosmBuildManager* Build = World.GetSubsystem<UCosmBuildManager>();
		const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UBuildingDefinition* Definition = NewObject<UBuildingDefinition>(&World);
		Definition->BuildTimeSec = 0.5;
		Definition->ProductionPerSec.Add(TEXT("Power"), 2.0);
		Definition->ConsumptionPerSec.Add(TEXT("Water"), 0.25);
		Definition->bFoundsColony = true;
		Build->BeginPlaceMode(Definition);
		FVector LandWorldCm;
		FVector LandNormal;
		if (!FindLandPoint(*this, World, Home, LandWorldCm, LandNormal))
		{
			return true;
		}
		FHitResult Hit;
		Hit.bBlockingHit = true;
		Hit.ImpactPoint = LandWorldCm;
		FCosmSurfaceSample Surface;
		if (!TestTrue(TEXT("Placement resolves the home planet sample"),
			UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(World, Hit.ImpactPoint, Surface)))
		{
			return true;
		}
		TestTrue(TEXT("Placement receives the correct body and radial direction"),
			Surface.Body == Home.Handle && Surface.GetRadialUp().Equals(LandNormal, 0.01));
		FVector SteepNormal = FVector::CrossProduct(LandNormal, FVector::UpVector).GetSafeNormal();
		if (SteepNormal.IsNearlyZero())
		{
			SteepNormal = FVector::ForwardVector;
		}
		Hit.ImpactNormal = SteepNormal;
		Build->UpdateGhostPlacement(Hit, Surface);
		TestFalse(TEXT("A steep placement surface cannot be confirmed"), Build->ConfirmPlacement());
		TestEqual(TEXT("Rejected placement creates no building"), Build->GetBuildingCount(), 0);
		Hit.ImpactNormal = LandNormal;
		Build->UpdateGhostPlacement(Hit, Surface);
		TestTrue(TEXT("Level site can be confirmed"), Build->ConfirmPlacement());
		TestEqual(TEXT("One building is registered"), Build->GetBuildingCount(), 1);
		TMap<FName, double> Produced;
		TMap<FName, double> Consumed;
		Build->GetNetworkFlows(Produced, Consumed);
		TestTrue(TEXT("Construction does not contribute active resource rates"), Produced.IsEmpty() && Consumed.IsEmpty());
		return true;
	});
	Scenario->AddStep(TEXT("construction to finish and publish active resource rates"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		const UCosmBuildManager* Build = World.GetSubsystem<UCosmBuildManager>();
		TMap<FName, double> Produced;
		TMap<FName, double> Consumed;
		Build->GetNetworkFlows(Produced, Consumed);
		if (!Produced.Contains(TEXT("Power")))
		{
			return false;
		}
		TestEqual(TEXT("Active power production per second"), Produced.FindRef(TEXT("Power")), 2.0);
		TestEqual(TEXT("Active water consumption per second"), Consumed.FindRef(TEXT("Water")), 0.25);
		FCosmBodyInfo Home;
		if (GetHomeBody(*this, World, Home))
		{
			const ACosmConstructionSite* Site = Build->GetPlacedBuildings()[0];
			const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
			const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
			// The anchor is body-fixed, so the body's own pose carries it into the
			// universe: the planet's spin is part of the expected position.
			const FVector AnchorUniM = Home.UniPosM + (Planet
				? Planet->GetActorQuat().RotateVector(Site->GetAnchorPositionM())
				: Site->GetAnchorPositionM());
			TestTrue(TEXT("The active site follows its body in the same ephemeris and origin"),
				(Origin->ToUniverseM(Site->GetActorLocation()) - AnchorUniM).Size() <= 0.02);
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineLandingAndEva, "CosmFoundry.Baseline.LandingAndEva", GameplayFlags)
bool FCosmBaselineLandingAndEva::RunTest(const FString& Parameters)
{
	const TSharedRef<TWeakObjectPtr<AVessel>> Lander = MakeShared<TWeakObjectPtr<AVessel>>();
	const TSharedRef<TWeakObjectPtr<AVessel>> Companion = MakeShared<TWeakObjectPtr<AVessel>>();
	const TSharedRef<TWeakObjectPtr<ACosmEvaCharacter>> Exterior = MakeShared<TWeakObjectPtr<ACosmEvaCharacter>>();
	const TSharedRef<FVector> StartRelM = MakeShared<FVector>(FVector::ZeroVector);
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("setting up a short drop over the existing equator base"), [this, Lander](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!Vab->HasHangar() && !Vab->PlaceSunlitEquatorBase())
		{
			return false;
		}
		FVector PadWorld;
		FVector PadUp;
		FVector PadForward;
		if (!TestTrue(TEXT("The base has a world-space pad"), Vab->GetBasePadWorld(PadWorld, PadUp, PadForward)))
		{
			return true;
		}
		const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		const FVector PadRelM = Origin->ToUniverseM(PadWorld) - Home.UniPosM;
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		*Lander = Vessel;
		Controller.CosmWarp(0);
		Vessel->CutThrottle();
		const auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		FCosmSurfaceSample Contact;
		if (!TestTrue(TEXT("Resolve the physical pad footprint"), Planet && CosmFlightSurface::SampleContact(
			*Planet, Home.Handle, Vessel->GetStateUniverseTimeSec(), PadRelM, Contact))) { return true; }
		// The EVA sequence needs a safe touchdown. High-energy impacts are covered by HardContact and CoastForecast.
		const double RadiusM = Contact.DatumRadiusM + Contact.GetSurfaceHeightM() + Vessel->GetGroundContactClearanceM();
		Vessel->SetBodyRelativeState(Home.Handle, PadRelM.GetSafeNormal() * (RadiusM + 0.04), -PadUp * 0.15);
		Vessel->AlignToLaunchPad(PadUp, PadForward);
		Vessel->AddCameraZoom(30.0f);
		return true;
	});
	Scenario->AddStep(TEXT("PQS touchdown and the shared-world EVA entry"), [this, Lander, Companion, Exterior](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		const UCosmSessionSubsystem* Session = World.GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>();
		if (!Session->Landing.bValid)
		{
			return false;
		}
		if (!TestTrue(TEXT("The landed vessel stays in the space world"), Lander->IsValid()
			&& Controller.GetPawn() == Lander->Get() && Lander->Get()->GetWorld() == Controller.GetWorld()))
		{
			return true;
		}
		TestEqual(TEXT("Landing site is on the home planet"), Session->Landing.PlanetName, HomeBodyName.ToString());
		TestTrue(TEXT("Ship is safe to board"), CosmFlightSurface::CanRecover(*Lander->Get()));
		TestFalse(TEXT("The lander's own first-person camera hides its hull"), HasVisibleHull(*Lander->Get()));
		ACosmEvaCharacter* OtherCharacter = World.SpawnActor<ACosmEvaCharacter>();
		*Companion = World.SpawnActor<AVessel>(Lander->Get()->GetActorLocation() + Lander->Get()->GetActorRightVector() * 3000.0,
			Lander->Get()->GetActorRotation());
		InvokeAction(*this, Controller, TEXT("EnterSurfaceEva"));
		ACosmEvaCharacter* Character = Cast<ACosmEvaCharacter>(Controller.GetPawn());
		if (!TestNotNull(TEXT("EVA possesses a newly spawned exterior character"), Character))
		{
			return true;
		}
		*Exterior = Character;
		const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		TestTrue(TEXT("The same origin now follows the exterior character"), Origin->GetFocusActor() == Character);
		TestTrue(TEXT("The original vessel and EVA remain in the same world"), Controller.GetEvaVessel() == Lander->Get()
			&& Character->GetWorld() == Lander->Get()->GetWorld());
		TestTrue(TEXT("The ship's visible hull is restored on egress"), HasVisibleHull(*Lander->Get()));
		TestTrue(TEXT("Other vehicles stay visible in the same world"), Companion->IsValid()
			&& Companion->Get()->GetWorld() == Character->GetWorld() && HasVisibleHull(*Companion->Get()));
		TestTrue(TEXT("EVA does not reuse an existing character"), IsValid(OtherCharacter) && Character != OtherCharacter);
		TestFalse(TEXT("EVA creates no replacement terrain tile"), static_cast<bool>(TActorIterator<ACosmLocalMapActor>(&World)));
		InvokeAction(*this, Controller, TEXT("EnterSurfaceEva"));
		TestTrue(TEXT("Repeated egress keeps the current exterior character"), Controller.GetPawn() == Character);
		return true;
	});
	Scenario->AddStep(TEXT("initial EVA camera and walking input"), [this, Exterior, Lander, StartRelM](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (GetHomeBody(*this, World, Home) && Exterior->IsValid() && Lander->IsValid())
		{
			FVector ViewWorldCm;
			FRotator ViewRotation;
			Controller.GetPlayerViewPoint(ViewWorldCm, ViewRotation);
			const FVector ToHull = (Lander->Get()->GetStructureCenterWorldCm() - ViewWorldCm).GetSafeNormal();
			TestTrue(TEXT("The initial EVA camera faces the ship"), (ViewRotation.Vector() | ToHull) > 0.90);
			const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
			const auto* SurfacePlanet = Exterior->Get()->GetSurfacePlanet();
			if (!TestNotNull(TEXT("Walking reference body"), SurfacePlanet)) { return true; }
			*StartRelM = SurfacePlanet->GetActorQuat().UnrotateVector(
				Origin->ToUniverseM(Exterior->Get()->GetActorLocation()) - Home.UniPosM);
		}
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
		return true;
	});
	Scenario->AddStep(TEXT("walking on the planet's own surface"), [this, Exterior, StartRelM](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)
			|| !TestTrue(TEXT("The exterior character remains controlled while walking"),
				Exterior->IsValid() && Controller.GetPawn() == Exterior->Get()))
		{
			return true;
		}
		const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		const FVector RelM = Origin->ToUniverseM(Exterior->Get()->GetActorLocation()) - Home.UniPosM;
		const auto* SurfacePlanet = Exterior->Get()->GetSurfacePlanet();
		if (!TestNotNull(TEXT("Current walking reference body"), SurfacePlanet)) { return true; }
		const FVector FixedM = SurfacePlanet->GetActorQuat().UnrotateVector(RelM);
		if (FVector::VectorPlaneProject(FixedM - *StartRelM, StartRelM->GetSafeNormal()).Size() < 1.0)
		{
			return false;
		}
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
		FCosmSurfaceSample Surface;
		const ACosmPlanetActor* Planet = Exterior->Get()->GetSurfacePlanet();
		if (TestTrue(TEXT("The planet provides ground at the character's position"),
			Planet && CosmFlightSurface::SampleFloor(*Planet, Home.Handle, Home.UniverseTimeSec, RelM, Surface)))
		{
			const double ClearanceM = RelM.Size() - Surface.DatumRadiusM - Surface.GetSurfaceHeightM();
			TestTrue(TEXT("The character walks at standing height above PQS"), FMath::IsNearlyEqual(ClearanceM, 0.9, 0.05));
		}
		return true;
	});
	Scenario->AddStep(TEXT("waiting for rendered PQS and sky capture"), [Frames = 0](ACosmPlayerController&) mutable
	{
		return !FApp::CanEverRender() || ++Frames >= 90;
	});
	Scenario->AddStep(TEXT("logging the surface lighting state"), [this](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		FString Info = FString::Printf(TEXT("SurfaceLight world=%s"), *World->GetMapName());
		if (APawn* Pawn = Controller.GetPawn())
		{
			Info += FString::Printf(TEXT(" pawn=%s pawnPos=%s"), *Pawn->GetName(),
				*Pawn->GetActorLocation().ToString());
		}
		for (TActorIterator<ACosmLocalMapActor> MapIt(World); MapIt; ++MapIt)
		{
			FVector BoundsOrigin;
			FVector BoundsExtent;
			MapIt->GetActorBounds(false, BoundsOrigin, BoundsExtent);
			Info += FString::Printf(TEXT(" mapPos=%s boundsOrigin=%s boundsExtent=%s"),
				*MapIt->GetActorLocation().ToString(),
				*BoundsOrigin.ToString(), *BoundsExtent.ToString());
		}
		int32 RigCount = 0;
		if (APlayerCameraManager* Camera = Controller.PlayerCameraManager)
		{
			Info += FString::Printf(TEXT(" camPos=%s camRot=%s"),
				*Camera->GetCameraLocation().ToString(), *Camera->GetCameraRotation().ToString());
		}
		for (TActorIterator<ACosmosLightingRig> It(World); It; ++It)
		{
			++RigCount;
			Info += FString::Printf(TEXT(" rigPos=%s"), *It->GetActorLocation().ToString());
			if (UDirectionalLightComponent* Sun = It->GetSunLight())
			{
				Info += FString::Printf(TEXT(" sunI=%.1f sunRot=%s sunColor=%s"),
					Sun->Intensity, *Sun->GetComponentRotation().ToString(),
					*Sun->GetLightColor().ToString());
			}
			if (USkyLightComponent* Sky = It->GetSkyLight())
			{
				Info += FString::Printf(TEXT(" skyI=%.2f"), Sky->Intensity);
			}
			Info += FString::Printf(TEXT(" atmo=%d"), It->IsAtmosphereVisible() ? 1 : 0);
		}
		Info += FString::Printf(TEXT(" rigs=%d"), RigCount);
		AddInfo(Info);
		return true;
	});
	Scenario->AddStep(TEXT("capturing the surface EVA reference"), [this](ACosmPlayerController& Controller)
	{
		if (FApp::CanEverRender()) { FScreenshotRequest::RequestScreenshot(FString(TEXT("SurfaceEva")), false, false); }
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Pressed, 1.0f));
		return true;
	});
	Scenario->AddStep(TEXT("jump input raises the exterior character"), [this, Exterior](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmSurfaceSample Surface;
		if (!TestTrue(TEXT("The EVA character has a planetary surface beneath it"), Exterior->IsValid()
			&& UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(World, Exterior->Get()->GetActorLocation(), Surface)))
		{
			return true;
		}
		const FVector PositionM = Surface.BodyRelativeM;
		if (auto* Planet = Exterior->Get()->GetSurfacePlanet())
		{
			CosmFlightSurface::SampleFloor(*Planet, Surface.Body, Surface.UniverseTimeSec, PositionM, Surface);
		}
		const double ClearanceM = Surface.BodyRelativeM.Size() - Surface.DatumRadiusM - Surface.GetSurfaceHeightM();
		if (ClearanceM < 1.1)
		{
			return false;
		}
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Released, 0.0f));
		return true;
	});
	const TSharedRef<bool> BoardRequested = MakeShared<bool>(false);
	Scenario->AddStep(TEXT("boarding the original vessel after EVA"), [this, Lander, Exterior, BoardRequested](ACosmPlayerController& Controller)
	{
		// Possession is not guaranteed inside the action call, and the suit may still
		// be settling after the jump, so keep asking until the pawn comes back
		// instead of sampling the single frame that asked for it.
		if (!*BoardRequested && Exterior->IsValid())
		{
			*BoardRequested = true;
			AddInfo(Exterior->Get()->GetStatus());
		}
		if (!Lander->IsValid() || Controller.GetPawn() != Lander->Get())
		{
			InvokeAction(*this, Controller, TEXT("ReturnToSurveyPawn"));
			return false;
		}
		TestTrue(TEXT("Boarding returns to the original landed vessel"), Lander->IsValid() && Controller.GetPawn() == Lander->Get());
		const UCosmOriginSubsystem* Origin = Controller.GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
		TestTrue(TEXT("Boarding returns origin focus to the vessel"), Origin->GetFocusActor() == Lander->Get());
		TestFalse(TEXT("Boarding destroys the exterior character"), Exterior->IsValid());
		InvokeAction(*this, Controller, TEXT("EnterSurfaceEva"));
		TestNotNull(TEXT("A second EVA spawns a new exterior character"), Cast<ACosmEvaCharacter>(Controller.GetPawn()));
		InvokeAction(*this, Controller, TEXT("ReturnToSurveyPawn"));
		TestTrue(TEXT("Repeated EVA still boards the original vessel"), Controller.GetPawn() == Lander->Get());
		return true;
	});
	Scenario->AddStep(TEXT("capturing the surface lighting reference"), [Frames = 0](ACosmPlayerController&) mutable
	{
		if (!FApp::CanEverRender()) { return true; }
		if (++Frames < 30) { return false; }
		FScreenshotRequest::RequestScreenshot(FString(TEXT("SurfaceLanding")), false, false);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

namespace
{
	constexpr double FixtureEpochSec = 1234.5;
	constexpr double LegacyFuelKg = 137.0;
	constexpr double ControlledFuelKg = 83.0;
	constexpr double CompanionFuelKg = 41.0;

	FString SaveFixturePath(int32 Schema)
	{
		return FPaths::Combine(FPaths::ProjectDir(), TEXT("Tests/Fixtures/Stage0"),
			FString::Printf(TEXT("WorldSchema%d.sav"), Schema));
	}

	bool RestoreFixture(FAutomationTestBase& Test, ACosmPlayerController& Controller, int32 Schema)
	{
		TArray<uint8> Data;
		if (!Test.TestTrue(FString::Printf(TEXT("Read checked-in schema %d fixture"), Schema),
			FFileHelper::LoadFileToArray(Data, *SaveFixturePath(Schema))))
		{
			return false;
		}
		const FString Slot = TEXT("CosmBaseline_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!Test.TestTrue(TEXT("Copy fixture bytes into an isolated test slot"), UGameplayStatics::SaveDataToSlot(Data, Slot, 0)))
		{
			return false;
		}
		UCosmSaveSubsystem* Save = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		FString Error;
		const bool bLoaded = Save->LoadSlot(Slot, Error);
		Test.TestTrue(TEXT("Remove the isolated test slot"), Save->DeleteSlot(Slot));
		return Test.TestTrue(FString::Printf(TEXT("Restore schema %d (%s)"), Schema, *Error), bLoaded);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineLegacySaveRestore, "CosmFoundry.Baseline.LegacySaveRestore", GameplayFlags)
bool FCosmBaselineLegacySaveRestore::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("restoring the schema 1 and schema 2 snapshots"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		Time->SetUniverseTime(FixtureEpochSec + 700.0);
		if (!RestoreFixture(*this, Controller, 1))
		{
			return true;
		}
		TestEqual(TEXT("Legacy restore applies the saved epoch"), Time->GetUniverseTime(), FixtureEpochSec, 0.001);
		AVessel* Controlled = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Schema 1 restores a controlled vessel"), Controlled))
		{
			return true;
		}
		TestTrue(TEXT("Schema 1 restores rails"), Controlled->IsOnRails());
		TestEqual(TEXT("Schema 1 restores the saved fuel"), Controlled->GetFuelKg(), LegacyFuelKg, 0.001);

		if (!RestoreFixture(*this, Controller, 2))
		{
			return true;
		}
		Controlled = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Schema 2 restores the controlled vessel"), Controlled))
		{
			return true;
		}
		TestEqual(TEXT("Schema 2 restores fuel on the controlled ship"), Controlled->GetFuelKg(), ControlledFuelKg, 0.001);
		TestEqual(TEXT("Schema 2 reconstructs the craft from its parts"), Controlled->GetPartStates().Num(), 3);
		int32 VesselCount = 0;
		bool bFoundCompanion = false;
		for (TActorIterator<AVessel> It(&World); It; ++It)
		{
			++VesselCount;
			bFoundCompanion |= *It != Controlled && FMath::IsNearlyEqual(It->GetFuelKg(), CompanionFuelKg, 0.001);
		}
		TestEqual(TEXT("Schema 2 replaces the world with the two saved ships"), VesselCount, 2);
		TestTrue(TEXT("Schema 2 restores the second ship with its own fuel"), bFoundCompanion);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineEphemerisAndRebase, "CosmFoundry.Baseline.EphemerisAndRebase", GameplayFlags)
bool FCosmBaselineEphemerisAndRebase::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("validating the stock ephemeris at its epoch and rebasing a vessel"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		World.GetSubsystem<UCosmTimeSubsystem>()->SetUniverseTime(0.0);
		Orbit->UpdatePositionsNow();

		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		TMap<FName, FCosmBodyHandle> Handles;
		for (const FCosmBodyInfo& Body : Bodies)
		{
			Handles.Add(Body.Name, Body.Handle);
		}
		const TPair<FName, FName> ExpectedParents[] = {
			{TEXT("Foundry"), NAME_None}, {TEXT("Ember"), TEXT("Foundry")},
			{TEXT("Foundry-1"), TEXT("Foundry")}, {TEXT("Dustmoon"), TEXT("Foundry-1")},
			{TEXT("Ceria"), TEXT("Foundry")}, {TEXT("Vesper"), TEXT("Ceria")},
			{TEXT("Cinder"), TEXT("Foundry")}
		};
		TestEqual(TEXT("Stock system body count"), Bodies.Num(), static_cast<int32>(UE_ARRAY_COUNT(ExpectedParents)));
		for (const auto& Pair : ExpectedParents)
		{
			FCosmBodyInfo Body;
			if (TestTrue(FString::Printf(TEXT("Registered body %s"), *Pair.Key.ToString()), Orbit->GetBodyInfo(Handles.FindRef(Pair.Key), Body)))
			{
				TestTrue(FString::Printf(TEXT("Parent of %s"), *Pair.Key.ToString()), Body.ParentHandle == Handles.FindRef(Pair.Value));
			}
		}
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		TestEqual(TEXT("Home surface datum in metres"), Home.SurfaceRadiusM, 2000000.0, 0.01);
		TestTrue(TEXT("Home periapsis at the stock epoch"), Home.UniPosM.Equals(FVector(6130575000.0, 0.0, 0.0), 2.0));
		TestEqual(TEXT("Home orbital speed at the stock epoch"), Home.UniVelMps.Size(), 2485.568, 0.01);
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		if (!TestNotNull(TEXT("The home body has a surface actor"), Planet))
		{
			return true;
		}
		TestTrue(TEXT("The scene receives the resolved planet centre"), Planet->GetUniversePosMeters().Equals(Home.UniPosM, 0.01));

		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		Origin->SetFocusActor(Vessel);
		Origin->SetFrameDragEnabled(false);
		Origin->SetRebaseEnabled(true);
		Origin->SetSurfaceClearanceM(200000.0);
		for (const double OffsetCm : {8000000.0, -6500000.0})
		{
			const FVector Position = Origin->ToUniverseM(FVector(OffsetCm, 0.0, 0.0));
			Vessel->SetBodyRelativeState(Home.Handle, Position - Home.UniPosM, FVector::ZeroVector);
			const double InitialDistanceM = FVector::Dist(Vessel->GetActorLocation(), Planet->GetActorLocation()) / 100.0;
			const int32 InitialRebaseCount = Origin->GetRebaseCount();
			Origin->TickAfterOrbit(0.0f);

			TestEqual(TEXT("The focused vessel triggers a real UE origin shift"), Origin->GetRebaseCount(), InitialRebaseCount + 1);
			TestEqual(TEXT("Altitude over the home datum survives the origin shift"),
				FVector::Dist(Vessel->GetActorLocation(), Planet->GetActorLocation()) / 100.0, InitialDistanceM, 0.02);
			TestTrue(TEXT("Vessel actor maps to the same universe point"), Origin->ToUniverseM(Vessel->GetActorLocation()).Equals(Position, 0.02));
			TestTrue(TEXT("Surface actor maps to the solved ephemeris"), Origin->ToUniverseM(Planet->GetActorLocation()).Equals(Home.UniPosM, 0.02));
		}
		Origin->SetFrameDragEnabled(true);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselinePartMassAndThrust,
	"CosmFoundry.Baseline.PartMassAndThrust", GameplayFlags)

bool FCosmBaselinePartMassAndThrust::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("launching the three-part mass test craft"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		AVessel* Original = CastChecked<AVessel>(Controller.GetPawn());
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("Enter the VAB"), Vab && Vab->EnterVab(&Controller)))
		{
			return true;
		}

		const FString Name = TEXT("CosmPartMass_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString CraftDir = FPaths::ProjectSavedDir() / TEXT("Crafts");
		IFileManager::Get().MakeDirectory(*CraftDir, true);
		const FString CraftPath = CraftDir / (Name + TEXT(".json"));
		ON_SCOPE_EXIT
		{
			IFileManager::Get().Delete(*CraftPath);
		};
		const FString Fixture = FPaths::ProjectDir() / TEXT("Tests/Fixtures/PartPhysics/ThreePartCraft.json");
		FString Craft;
		if (!TestTrue(TEXT("Copy the three-part craft to an isolated slot"),
			FFileHelper::LoadFileToString(Craft, *Fixture) && FFileHelper::SaveStringToFile(Craft, *CraftPath)))
		{
			return true;
		}
		Vab->SetCraftName(Name);
		Vab->LoadCraft();
		if (!TestTrue(TEXT("VAB accepts the three-part craft"), Vab->GetStats().PartCount == 3 && !Vab->HasErrors()))
		{
			return true;
		}
		Vab->StartLaunch();
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		if (!TestTrue(TEXT("VAB launches and possesses the fixture"), Vessel && Vessel != Original))
		{
			return true;
		}

		TestEqual(TEXT("Three attached parts have mass state"), Vessel->GetPartMassStates().Num(), 3);
		// Re-measured 2026-12-23 for the real-scale catalog: FL-T200 carries
		// 170 kg dry + 2054 kg propellant and the Terrier delivers 130 kN.
		TestTrue(TEXT("The full tank carries its wet mass"),
			Vessel->GetPartMassStates().ContainsByPredicate([](const FCosmPartMassState& Part)
			{
				return Part.DefinitionIndex == 1 && Part.FuelKg == 2054.0 && Part.MassKg == 2224.0;
			}));
		// Use the installed transforms (legacy craft import can shift the reference)
		// and independent fixture masses. Visual scale must not scale a physical offset.
		const auto& Parts = Vessel->GetVesselDefinition()->Parts;
		if (!TestEqual(TEXT("Fixture mounts"), Parts.Num(), 3)) { return true; }
		auto CenterAt = [&Parts](int32 Index)
		{
			const auto& Mount = Parts[Index];
			return Mount.RelTransform.TransformPositionNoScale(Mount.Part->Physics.CenterOfMassM * 100.0) * 0.01;
		};
		const FVector DryMoment = CenterAt(0) * 900.0 + CenterAt(1) * 170.0 + CenterAt(2) * 200.0;
		const auto ExpectedCenter = [&](double FuelKg)
		{
			return (DryMoment + CenterAt(1) * FuelKg) / (1270.0 + FuelKg);
		};
		AddInfo(FString::Printf(TEXT("Three-part COM in m: actual %s, expected %s"),
			*Vessel->CenterOfMassLocalM.ToString(), *ExpectedCenter(2054.0).ToString()));
		TestTrue(TEXT("Full-fuel centre follows the three-part mass distribution"),
			Vessel->CenterOfMassLocalM.Equals(ExpectedCenter(2054.0), 1.0e-5));

		Vessel->RestoreStageFuelState(0, {900.0});
		TestTrue(TEXT("Restoring 900 kg of fuel moves the centre toward the dry parts"),
			Vessel->CenterOfMassLocalM.Equals(ExpectedCenter(900.0), 1.0e-5));
		Vessel->RestoreStageFuelState(0, {0.0});
		TestTrue(TEXT("Empty fuel state uses the dry distribution"),
			Vessel->CenterOfMassLocalM.Equals(ExpectedCenter(0.0), 1.0e-5));

		Vessel->RefillAllStageFuel();
		const double OrbitRadiusM = Home.SurfaceRadiusM + FMath::Max(300000.0, Home.AtmosphereTopM + 50000.0);
		const double OrbitSpeedMps = FMath::Sqrt(Home.GM / OrbitRadiusM);
		Vessel->SetBodyRelativeState(Home.Handle, FVector(OrbitRadiusM, 0.0, 0.0),
			FVector(0.0, OrbitSpeedMps, 0.0));
		Vessel->SetActorRotation(FQuat::Identity);
		Vessel->SetRemoteControlActive(true);
		Vessel->SetSasMode(static_cast<int32>(ECosmVesselSasMode::Off));
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
		return true;
	});
	Scenario->AddStep(TEXT("producing torque from the offset engine in vacuum"), [this](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		if (Vessel->GetThrottle() < 0.15 || Vessel->GetThrustTorqueLocalNm().IsNearlyZero())
		{
			return false;
		}
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
		TestTrue(TEXT("The test vessel is still in manual flight"), !Vessel->IsOnRails());
		const FCosmPartMassState* Tank = Vessel->GetPartMassStates().FindByPredicate(
			[](const FCosmPartMassState& Part) { return Part.DefinitionIndex == 1; });
		TestTrue(TEXT("Only the attached tank supplies fuel"), Tank && Vessel->GetFuelKg() < 2054.0
			&& FMath::IsNearlyEqual(Tank->FuelKg, Vessel->GetFuelKg()));
		// The vertical thrust acts 0.75 m off axis. The lever arm changes as fuel burns.
		const double ExpectedMomentNm = (Vessel->CenterOfMassLocalM.X - 0.75) * 130000.0;
		TestEqual(TEXT("The offset engine produces the expected lateral moment"),
			Vessel->GetThrustTorqueLocalNm().Y / Vessel->GetThrottle(), ExpectedMomentNm, 20.0);
		TestTrue(TEXT("The thrust rotates the craft toward negative X"), Vessel->GetActorUpVector().X < -0.001);
		Vessel->SetRemoteControlActive(false);
		Vessel->CutThrottle();
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineLegacyCraft, "CosmFoundry.Baseline.LegacyCraft", GameplayFlags)
bool FCosmBaselineLegacyCraft::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("loading and round-tripping the schema 1 craft through the VAB"), [this](ACosmPlayerController& Controller)
	{
		const FString Source = FPaths::ProjectDir() / TEXT("Tests/Fixtures/Stage0/CraftSchema1.json");
		FString Before;
		if (!TestTrue(TEXT("Read the schema 1 craft fixture"), FFileHelper::LoadFileToString(Before, *Source)))
		{
			return true;
		}
		UCosmVabSubsystem* Vab = Controller.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("Open the VAB through its normal entry"), Vab->EnterVab(&Controller)))
		{
			return true;
		}
		const FString CraftName = TEXT("CosmBaseline_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString CraftDir = FPaths::ProjectSavedDir() / TEXT("Crafts");
		IFileManager::Get().MakeDirectory(*CraftDir, true);
		const FString TemporaryCraft = CraftDir / (CraftName + TEXT(".json"));
		if (!TestTrue(TEXT("Copy the fixture into an isolated craft slot"), FFileHelper::SaveStringToFile(Before, *TemporaryCraft)))
		{
			return true;
		}
		Vab->SetCraftName(CraftName);
		Vab->LoadCraft();
		TestEqual(TEXT("All legacy part definitions were resolved"), Vab->GetStats().PartCount, 6);
		TestEqual(TEXT("Legacy stage layout is retained"), Vab->GetMaxStage(), 1);
		Vab->SaveCraft();
		FString After;
		const bool bReadOutput = FFileHelper::LoadFileToString(After, *TemporaryCraft);
		TestTrue(TEXT("Remove the isolated craft slot"), IFileManager::Get().Delete(*TemporaryCraft));
		TSharedPtr<FJsonObject> Expected;
		TSharedPtr<FJsonObject> Actual;
		if (TestTrue(TEXT("Read the saved craft JSON"), bReadOutput
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Before), Expected)
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(After), Actual)))
		{
			const auto& ExpectedParts = Expected->GetArrayField(TEXT("parts"));
			const auto& ActualParts = Actual->GetArrayField(TEXT("parts"));
			TSet<FGuid> InstanceIds;
			for (const auto& Item : ActualParts)
			{
				FGuid Id;
				TestTrue(TEXT("Legacy craft receives unique persistent identities"),
					FGuid::Parse(Item->AsObject()->GetStringField(TEXT("instance_id")), Id)
					&& Id.IsValid() && !InstanceIds.Contains(Id));
				InstanceIds.Add(Id);
			}
			if (TestEqual(TEXT("Craft part list survives the round trip"), ActualParts.Num(), ExpectedParts.Num()))
			{
				for (int32 Index = 0; Index < ExpectedParts.Num(); ++Index)
				{
					const FJsonObject& ExpectedPart = *ExpectedParts[Index]->AsObject();
					const FJsonObject& ActualPart = *ActualParts[Index]->AsObject();
					for (const auto& Field : ExpectedPart.Values)
					{
						const FString Label = FString::Printf(TEXT("Part %d retains %s"), Index, *Field.Key);
						if (Field.Key == TEXT("rot_deg"))
						{
							const auto& Angles = ActualPart.GetArrayField(Field.Key);
							if (TestEqual(Label, Angles.Num(), 3))
							{
								for (int32 Axis = 0; Axis < Angles.Num(); ++Axis)
								{
									TestEqual(Label, Angles[Axis]->AsNumber(), Field.Value->AsArray()[Axis]->AsNumber(), 0.0001);
								}
							}
						}
						else if (const TSharedPtr<FJsonValue> Saved = ActualPart.TryGetField(Field.Key))
						{
							TestTrue(Label, *Saved == *Field.Value);
						}
						else
						{
							AddError(Label);
						}
					}
				}
			}
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBraceRoundTrip, "CosmFoundry.Baseline.VabBraceRoundTrip", GameplayFlags)
bool FCosmBraceRoundTrip::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("attaching and reloading a VAB strut"), [this](ACosmPlayerController& Controller)
	{
		auto* Vab = Controller.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("Open VAB"), Vab->EnterVab(&Controller))) { return true; }
		const FString Name = TEXT("Brace_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString Path = FPaths::ProjectSavedDir() / TEXT("Crafts") / (Name + TEXT(".json"));
		FString Json;
		if (!TestTrue(TEXT("Read stack"), FFileHelper::LoadFileToString(Json, *(FPaths::ProjectDir() / TEXT("Tests/Fixtures/Stage0/CraftSchema1.json"))))) { return true; }
		Json.ReplaceInline(TEXT("engine_reliant"), TEXT("strut"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		if (!TestTrue(TEXT("Write isolated stack"), FFileHelper::SaveStringToFile(Json, *Path))) { return true; }
		ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
		Vab->SetCraftName(Name);
		Vab->LoadCraft();
		Vab->SetSelectedIndex(5);
		TestFalse(TEXT("Cannot brace a part to itself"), Vab->ToggleSelectedBrace(5));
		if (!TestTrue(TEXT("Brace spans the stack"), Vab->ToggleSelectedBrace(0))) { return true; }
		Vab->Undo();
		Vab->Redo();
		Vab->SetCraftName(Name);
		Vab->SaveCraft();
		TSharedPtr<FJsonObject> Saved;
		if (!TestTrue(TEXT("Read saved stack"), FFileHelper::LoadFileToString(Json, *Path)
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Saved))) { return true; }
		const auto& Items = Saved->GetArrayField(TEXT("parts"));
		if (!TestEqual(TEXT("All mounts saved"), Items.Num(), 6)) { return true; }
		const FString StrutId = Items[5]->AsObject()->GetStringField(TEXT("instance_id"));
		const auto& Supports = Items[5]->AsObject()->GetArrayField(TEXT("braces"));
		if (!TestEqual(TEXT("One extra support"), Supports.Num(), 1)) { return true; }
		TestEqual(TEXT("Targets pod identity"), Supports[0]->AsString(), Items[0]->AsObject()->GetStringField(TEXT("instance_id")));
		Vab->NewEmptyCraft();
		Vab->SetCraftName(Name);
		Vab->LoadCraft();
		Vab->ExitVab(true);
		auto* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Fly edited vessel"), Ship)) { return true; }
		TestTrue(TEXT("Runtime topology includes brace"), Ship->GetStructureGraph().Joints.ContainsByPredicate(
			[](const CosmStructure::FCosmJoint& Edge) { return Edge.bBrace && Edge.ChildIndex == 5 && Edge.ParentIndex == 0; }));
		TestTrue(TEXT("Flight module retains strut identity"), Ship->GetPartStates().ContainsByPredicate(
			[&](const FCosmPartState& State) { return State.InstanceId.ToString() == StrutId; }));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineSoiContinuity, "CosmFoundry.Baseline.SoiContinuity", GameplayFlags)
bool FCosmBaselineSoiContinuity::RunTest(const FString& Parameters)
{
	struct FCrossing
	{
		FCosmBodyHandle Moon;
		FVector PositionM;
		FVector VelocityMps;
		double EpochSec = 0.0;
	};
	const TSharedRef<FCrossing> Crossing = MakeShared<FCrossing>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("placing a coasting vessel just outside the Dustmoon SOI"), [this, Crossing](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		Orbit->UpdatePositionsNow();
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		const FCosmBodyInfo* Moon = Bodies.FindByPredicate([](const FCosmBodyInfo& Body) { return Body.Name == TEXT("Dustmoon"); });
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("Dustmoon is registered"), Moon) || !GetHomeBody(*this, World, Home))
		{
			return true;
		}
		const FVector Outward = (Moon->UniPosM - Home.UniPosM).GetSafeNormal();
		Crossing->Moon = Moon->Handle;
		Crossing->PositionM = Moon->UniPosM + Outward * (Moon->SOIRadiusM + 15.0);
		Crossing->VelocityMps = Moon->UniVelMps - Outward * 120.0;
		TestTrue(TEXT("The initial point is in Foundry-1's SOI"), Orbit->FindSOIBody(Crossing->PositionM) == Home.Handle);
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		Controller.CosmWarp(0);
		Vessel->CutThrottle();
		Vessel->SetBodyRelativeState(Home.Handle, Crossing->PositionM - Home.UniPosM, Crossing->VelocityMps - Home.UniVelMps);
		Crossing->EpochSec = Vessel->GetStateUniverseTimeSec();
		return true;
	});
	Scenario->AddStep(TEXT("entering the moon frame without a position or velocity jump"), [this, Crossing](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		const UCosmOrbitSubsystem* Orbit = Controller.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
		FVector Position;
		FVector Velocity;
		if (!TestTrue(TEXT("Vessel state can be compared in the star's inertial frame"),
			Vessel->GetBodyRelativeState(Orbit->GetRootBodyHandle(), Position, Velocity)))
		{
			return true;
		}
		const double EpochSec = Vessel->GetStateUniverseTimeSec();
		const double StepSec = EpochSec - Crossing->EpochSec;
		if (StepSec <= 0.0)
		{
			return false;
		}
		const double PositionErrorM = FVector::Dist(Position, Crossing->PositionM + Crossing->VelocityMps * StepSec);
		const double VelocityChangeMps = FVector::Dist(Velocity, Crossing->VelocityMps);
		TestTrue(FString::Printf(TEXT("Propagated universe position differs by %.3f m between %.5f and %.5f s"),
			PositionErrorM, Crossing->EpochSec, EpochSec), PositionErrorM < 0.6);
		TestTrue(FString::Printf(TEXT("Absolute velocity changes by %.3f m/s"), VelocityChangeMps), VelocityChangeMps < 0.15);
		Crossing->PositionM = Position;
		Crossing->VelocityMps = Velocity;
		Crossing->EpochSec = EpochSec;
		FCosmBodyInfo Moon;
		return Orbit->FindSOIBodyAtTime(Position, EpochSec) == Crossing->Moon && Orbit->GetBodyInfoAtTime(Crossing->Moon, EpochSec, Moon)
			&& (Vessel->GetUniverseVelMps() + Moon.UniVelMps).Equals(Velocity, 0.05);
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineCrossWorldFlight, "CosmFoundry.Baseline.CrossWorldFlight", GameplayFlags)
bool FCosmBaselineCrossWorldFlight::RunTest(const FString& Parameters)
{
	const auto InitialWorld = MakeShared<TWeakObjectPtr<UWorld>>();
	const auto Original = MakeShared<TWeakObjectPtr<AVessel>>();
	const TSharedRef<FGuid> VesselId = MakeShared<FGuid>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("entering PQS with the original vessel"), [this, VesselId, InitialWorld, Original](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		World.GetSubsystem<UCosmTimeSubsystem>()->SetUniverseTime(42.0);
		World.GetSubsystem<UCosmOrbitSubsystem>()->UpdatePositionsNow();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		const FVector Up = -Home.UniPosM.GetSafeNormal();
		*VesselId = Vessel->GetPersistentId();
		const FVector East = FVector::CrossProduct(FVector::UpVector, Up).GetSafeNormal();
		Vessel->CutThrottle();
		Vessel->RestoreStageFuelState(1, {0.0, 121.0});
		Vessel->SetBodyRelativeState(Home.Handle, Up * (Home.SurfaceRadiusM + 25000.0), East * 45.0 - Up * 20.0);
		Vessel->SetActorRotation(FRotationMatrix::MakeFromXZ(East, (Up + FVector::UpVector * 0.12).GetSafeNormal()).ToQuat());
		*Original = Vessel;
		*InitialWorld = &World;
		const FQuat Before = Vessel->GetActorQuat();
		Controller.CosmEntry();
		TestTrue(TEXT("Entry preserves attitude"), Vessel->GetActorQuat().Equals(Before, 1.e-6));
		FVector P, V;
		TestTrue(TEXT("Entry preserves velocity"), Vessel->GetBodyRelativeState(Home.Handle, P,V) && V.Equals(East * 45.0 - Up * 20.0, 0.01));
		TestTrue(TEXT("Entry preserves altitude"), FMath::Abs(P.Size() - Home.SurfaceRadiusM - 25000.) < 0.1);
		return true;
	});
	Scenario->AddStep(TEXT("checking uninterrupted PQS flight"), [this, Original, InitialWorld](ACosmPlayerController& Controller)
	{
		if (!TestTrue(TEXT("No map travel or replacement pawn"), Original->IsValid() &&
			Controller.GetWorld() == InitialWorld->Get() && Controller.GetPawn() == Original->Get())) { return true; }
		TestFalse(TEXT("No local terrain actor"), static_cast<bool>(TActorIterator<ACosmLocalMapActor>(Controller.GetWorld())));
		Controller.CosmRocketAlt(100.0f);
		return true;
	});
	Scenario->AddStep(TEXT("checking the same vessel after ascent"), [this, VesselId, Original, InitialWorld](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestTrue(TEXT("Ascent keeps the same actor, id and world"), Ship && Ship == Original->Get()
			&& Ship->GetPersistentId() == *VesselId && Controller.GetWorld() == InitialWorld->Get())) { return true; }
		TestEqual(TEXT("Stage retained"), Ship->GetCurrentStage(), 1);
		TestEqual(TEXT("Fuel retained"), Ship->GetFuelKg(), 121.0, 0.001);
		FCosmBodyInfo Home;
		FVector P, V;
		TestTrue(TEXT("Cleared the surface"), GetHomeBody(*this, *Controller.GetWorld(), Home)
			&& Ship->GetBodyRelativeState(Home.Handle, P, V) && P.Size() - Home.SurfaceRadiusM > 95000.);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineSchema3WorldRestore, "CosmFoundry.Baseline.Schema3WorldRestore", GameplayFlags)
bool FCosmBaselineSchema3WorldRestore::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("saving and restoring stable vessel and colony state atomically"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmSaveSubsystem* Save = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		UCosmBuildManager* Build = World.GetSubsystem<UCosmBuildManager>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		Time->SetUniverseTime(55.0);
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		Vessel->RestoreStageFuelState(0, {231.0, 43.0});
		const FGuid VesselId = Vessel->GetPersistentId();
		const TArray<FCosmPartState> ExpectedParts = Vessel->GetPartStates();

		Controller.CosmPlaceBuilding(TEXT("cosmfoundry.base:habitat"));
		FVector LandWorldCm;
		FVector LandNormal;
		if (!FindLandPoint(*this, World, Home, LandWorldCm, LandNormal))
		{
			return true;
		}
		FHitResult Hit;
		Hit.bBlockingHit = true;
		Hit.ImpactPoint = LandWorldCm;
		Hit.ImpactNormal = LandNormal;
		FCosmSurfaceSample Surface;
		UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(World, Hit.ImpactPoint, Surface);
		Build->UpdateGhostPlacement(Hit, Surface);
		if (!TestTrue(TEXT("Commit the stock colony building"), Build->ConfirmPlacement()))
		{
			return true;
		}
		const FGuid BuildingId = Build->GetPlacedBuildings()[0]->GetPersistentId();
		const FString Slot = TEXT("CosmBaseline_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString InvalidSlot = Slot + TEXT("_invalid");
		ON_SCOPE_EXIT
		{
			Save->DeleteSlot(Slot);
			Save->DeleteSlot(InvalidSlot);
		};
		FString Error;
		const bool bSaved = Save->SaveSlot(Slot, Error);
		if (!TestTrue(FString::Printf(TEXT("Write the world save (%s)"), *Error), bSaved))
		{
			return true;
		}
		// The space fields used by schema 3 are unchanged. Exercise that header
		// version explicitly so this test also runs after the surface format bump.
		UCosmSaveGame* Legacy = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
		if (!TestNotNull(TEXT("Read the space payload"), Legacy))
		{
			return true;
		}
		Legacy->Header.Schema = 3;
		if (!TestTrue(TEXT("Write a schema 3 fixture"), UGameplayStatics::SaveGameToSlot(Legacy, Slot, 0)))
		{
			return true;
		}

		Time->SetUniverseTime(71.0);
		Vessel->RestoreStageFuelState(0, {19.0, 23.0});
		const bool bLoaded = Save->LoadSlot(Slot, Error);
		if (!TestTrue(FString::Printf(TEXT("Restore schema 3 (%s)"), *Error), bLoaded))
		{
			return true;
		}
		TestTrue(TEXT("The existing vessel is matched by its persistent ID"),
			Controller.GetPawn() == Vessel && Vessel->GetPersistentId() == VesselId);
		TestEqual(TEXT("The universe epoch is restored"), Time->GetUniverseTime(), 55.0, 0.001);
		TestEqual(TEXT("The vessel's active fuel is restored"), Vessel->GetFuelKg(), 274.0, 0.001);
		const TArray<FCosmPartState> RestoredParts = Vessel->GetPartStates();
		if (TestEqual(TEXT("The procedural stock design keeps all parts"), RestoredParts.Num(), ExpectedParts.Num()))
		{
			for (int32 Index = 0; Index < RestoredParts.Num(); ++Index)
			{
				TestTrue(TEXT("Procedural part ID and engine specification survive"), RestoredParts[Index].PartId == ExpectedParts[Index].PartId
					&& RestoredParts[Index].MaxThrustN == ExpectedParts[Index].MaxThrustN
					&& RestoredParts[Index].FuelCapacityKg == ExpectedParts[Index].FuelCapacityKg);
			}
		}
		if (TestEqual(TEXT("Exactly one colony building is restored"), Build->GetBuildingCount(), 1))
		{
			TestTrue(TEXT("The colony building keeps its ID and operating state"),
				Build->GetPlacedBuildings()[0]->GetPersistentId() == BuildingId
				&& Build->GetPlacedBuildings()[0]->State == EConstructionState::Active);
		}

		UCosmSaveGame* Invalid = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
		if (!TestTrue(TEXT("Read a copy of the on-disk save"), Invalid && !Invalid->Vessels.IsEmpty() && !Invalid->Vessels[0].Parts.IsEmpty()))
		{
			return true;
		}
		Invalid->Header.UniverseTimeSec = 300000.0;
		Invalid->Vessels[0].Parts[0].PartId = TEXT("uninstalled.pack:missing_part");
		Invalid->Vessels[0].Parts[0].StockGeneratedDefinition.Reset();
		if (TestTrue(TEXT("Write the invalid copy into a separate slot"), UGameplayStatics::SaveGameToSlot(Invalid, InvalidSlot, 0)))
		{
			TestFalse(TEXT("Unresolved content prevents the restore"), Save->LoadSlot(InvalidSlot, Error));
			TestTrue(TEXT("The error identifies the missing definition"), Error.Contains(TEXT("uninstalled.pack:missing_part")));
			TestEqual(TEXT("A rejected restore leaves the epoch unchanged"), Time->GetUniverseTime(), 55.0, 0.001);
			TestTrue(TEXT("A rejected restore leaves the same vessel possessed"), Controller.GetPawn() == Vessel);
			TestEqual(TEXT("A rejected restore leaves all fuel unchanged"), Vessel->GetFuelKg(), 274.0, 0.001);
			TestEqual(TEXT("A rejected restore leaves the existing colony active"), Build->GetBuildingCount(), 1);
			TestTrue(TEXT("The rejected slot is still readable"), Save->DoesSlotExist(InvalidSlot));
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmModPartLaunch, "CosmFoundry.Mods.LocalPartLaunch", GameplayFlags)
bool FCosmModPartLaunch::RunTest(const FString& Parameters)
{
	struct FLaunch
	{
		FCosmBodyHandle Body;
		double FuelKg = 0.0;
		double PadRadiusM = 0.0;
	};
	const TSharedRef<FLaunch> Launch = MakeShared<FLaunch>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("loading a package craft from the session catalog and launching at the base"), [this, Launch](ACosmPlayerController& Controller)
	{
		const UCosmContentCatalog* Content = UCosmContentCatalog::Get(Controller);
		const FName PartId(TEXT("example.flightpack:engine_small"));
		const FName CraftId(TEXT("example.flightpack:launch_vehicle"));
		if (!TestTrue(TEXT("The flight pack was discovered using -CosmModsDir"), Content && Content->ResolvePart(PartId)))
		{
			return true;
		}
		UPartDefinition* StockPod = Content->ResolvePart(TEXT("pod_mk1"));
		TestTrue(TEXT("Legacy and namespaced stock IDs resolve to the same definition"),
			StockPod && StockPod == Content->ResolvePart(TEXT("cosmfoundry.base:pod_mk1")));
		Controller.CosmLoadModCraft(CraftId.ToString());
		UWorld& World = *Controller.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("The VAB loaded the three-part catalog craft"), Vab->IsInVab() && Vab->GetStats().PartCount == 3))
		{
			return true;
		}
		Vab->StartLaunch();
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("The mod craft became a vessel"), Vessel))
		{
			return true;
		}
		const TArray<FCosmPartState> Parts = Vessel->GetPartStates();
		const FCosmPartState* Engine = Parts.FindByPredicate([PartId](const FCosmPartState& Part) { return Part.PartId == PartId; });
		if (!TestNotNull(TEXT("The runtime vessel includes the registered engine"), Engine))
		{
			return true;
		}
		TestEqual(TEXT("Engine uses the package thrust"), Engine->MaxThrustN, 420000.0, 0.01);
		TestEqual(TEXT("Engine uses the package specific impulse"), Engine->IspSec, 315.0, 0.01);
		FCosmBodyInfo Home;
		FVector Position, Velocity;
		if (GetHomeBody(*this, World, Home)
			&& TestTrue(TEXT("The vessel begins beside the launch pad"), Vessel->GetBodyRelativeState(Home.Handle, Position, Velocity)))
		{
			Launch->Body = Home.Handle;
			Launch->PadRadiusM = Position.Size();
			Launch->FuelKg = Vessel->GetFuelKg();
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
		}
		return true;
	});
	Scenario->AddStep(TEXT("the package engine to burn fuel and lift the vessel"), [this, Launch](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		FVector Position, Velocity;
		if (!Vessel->GetBodyRelativeState(Launch->Body, Position, Velocity)
			|| Position.Size() < Launch->PadRadiusM + 5.0 || Vessel->GetFuelKg() >= Launch->FuelKg)
		{
			return false;
		}
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
		FString Slot, Error;
		if (FParse::Value(FCommandLine::Get(), TEXT("CosmRoundTripSlot="), Slot))
		{
			Vessel->CutThrottle();
			UCosmSaveSubsystem* Save = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
			const bool bSaved = Save->SaveSlot(Slot, Error);
			TestTrue(FString::Printf(TEXT("Write the modded vessel for a process restart (%s)"), *Error), bSaved);
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmModSaveRestart, "CosmFoundry.Mods.RestoreSavedLaunch", GameplayFlags)
bool FCosmModSaveRestart::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("restoring a modded flight saved by a previous game process"), [this](ACosmPlayerController& Controller)
	{
		FString Slot;
		if (!TestTrue(TEXT("A previous save is named with -CosmRoundTripSlot"), FParse::Value(FCommandLine::Get(), TEXT("CosmRoundTripSlot="), Slot)))
		{
			return true;
		}
		const UCosmSaveGame* DiskSave = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
		if (!TestNotNull(TEXT("Read the previous process save"), DiskSave))
		{
			return true;
		}
		TestEqual(TEXT("The save uses the current schema"), DiskSave->Header.Schema, UCosmSaveGame::CurrentSchema);
		TestEqual(TEXT("The save pins the required package version"),
			DiskSave->Header.RequiredPackages.FindRef(TEXT("example.flightpack")), FString(TEXT("1.0.0")));
		const FCosmVesselSave* Expected = DiskSave->Vessels.FindByPredicate([](const FCosmVesselSave& Vessel) { return Vessel.bControlled; });
		if (!TestNotNull(TEXT("The saved fleet identifies its controlled vessel"), Expected))
		{
			return true;
		}
		UCosmSaveSubsystem* Save = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		FString Error;
		const bool bLoaded = Save->LoadSlot(Slot, Error);
		if (!TestTrue(FString::Printf(TEXT("Read the save through the gameplay loader (%s)"), *Error), bLoaded))
		{
			return true;
		}
		AVessel* Restored = CastChecked<AVessel>(Controller.GetPawn());
		TestTrue(TEXT("The saved persistent vessel ID survives restart"), Restored->GetPersistentId() == Expected->PersistentId);
		TestEqual(TEXT("Stage survives restart"), Restored->GetCurrentStage(), Expected->CurrentStage);
		TestTrue(TEXT("Every stage retains its saved fuel"), Restored->GetStageFuelKgArray() == Expected->StageFuelKg);
		TestTrue(TEXT("Engine ID and thrust survive restart"), Restored->GetPartStates().ContainsByPredicate([](const FCosmPartState& Part)
		{
			return Part.PartId == TEXT("example.flightpack:engine_small") && FMath::IsNearlyEqual(Part.MaxThrustN, 420000.0, 0.01);
		}));
		FCosmBodyInfo Home;
		FVector Position, Velocity;
		if (GetHomeBody(*this, *Controller.GetWorld(), Home)
			&& TestTrue(TEXT("The ship uses the saved reference body"), Restored->GetBodyRelativeState(Home.Handle, Position, Velocity)))
		{
			TestTrue(TEXT("Body-relative position survives restart"), Position.Equals(Expected->BodyPositionM, 0.01));
			TestTrue(TEXT("Body-relative velocity survives restart"), Velocity.Equals(Expected->BodyVelocityMps, 0.01));
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmModSaveMissingPackage, "CosmFoundry.Mods.RejectMissingForSavedLaunch", GameplayFlags)
bool FCosmModSaveMissingPackage::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("rejecting a missing mod without applying any saved state"), [this](ACosmPlayerController& Controller)
	{
		FString Slot;
		if (!TestTrue(TEXT("A previous save is named with -CosmRoundTripSlot"), FParse::Value(FCommandLine::Get(), TEXT("CosmRoundTripSlot="), Slot)))
		{
			return true;
		}
		UCosmSaveSubsystem* Save = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const UCosmTimeSubsystem* Time = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
		const AVessel* Original = CastChecked<AVessel>(Controller.GetPawn());
		const double Epoch = Time->GetUniverseTime();
		const double Fuel = Original->GetFuelKg();
		FString Error;
		TestFalse(TEXT("The missing dependency prevents restore"), Save->LoadSlot(Slot, Error));
		TestTrue(TEXT("Diagnostic names the missing flight pack"), Error.Contains(TEXT("example.flightpack")));
		TestTrue(TEXT("The same vessel remains under control"), Controller.GetPawn() == Original);
		TestEqual(TEXT("Rejected restore preserves the clock"), Time->GetUniverseTime(), Epoch);
		TestEqual(TEXT("Rejected restore preserves the vessel's fuel"), Original->GetFuelKg(), Fuel);
		TestTrue(TEXT("The rejected save remains available on disk"), Save->DoesSlotExist(Slot));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLegacySurfaceImport, "CosmFoundry.Baseline.LegacySurfaceImport", GameplayFlags)
bool FCosmLegacySurfaceImport::RunTest(const FString&)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("converting the old surface slot without map travel"), [this](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const FString Slot = TEXT("qa-pqs-legacy-") + FGuid::NewGuid().ToString();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!TestTrue(TEXT("Capture source parts"), Saves->SaveSlot(Slot, Error))) { AddError(Error); return true; }
		auto* Save = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("Fixture has a ship"), Save && Save->Vessels.Num() > 0) || !GetHomeBody(*this,*World,Home)) { return true; }
		const FCosmVesselSave Ship = Save->Vessels[0];
		auto& State = Save->SurfaceRocket;
		State.PersistentId = Ship.PersistentId;
		State.Parts = Ship.Parts;
		State.Stage = Ship.CurrentStage;
		State.StageFuelKg = Ship.StageFuelKg;
		State.bControlled = true;
		State.bOnPad = true;
		Save->Vessels.Reset();
		Save->Session.bSurfaceMode = true;
		Save->Session.Landing.bValid = true;
		Save->Session.Landing.Direction = FVector::ForwardVector;
		Save->Session.Landing.PlanetName = Home.Name.ToString();
		Save->Session.FlightHandoff.BodyName = FName(TEXT("Missing-1"));
		const auto* Time = World->GetSubsystem<UCosmTimeSubsystem>();
		const double Epoch = Time->GetUniverseTime();
		const APawn* Pawn = Controller.GetPawn();
		if (!TestTrue(TEXT("Write invalid body fixture"), UGameplayStatics::SaveGameToSlot(Save, Slot, 0))) { return true; }
		TestFalse(TEXT("Reject unknown planet"), Saves->LoadSlot(Slot, Error));
		TestTrue(TEXT("Rejected save leaves clock and ship untouched"), Epoch == Time->GetUniverseTime() && Pawn == Controller.GetPawn());
		Save->Session.FlightHandoff.BodyName = Home.Name;
		if (!TestTrue(TEXT("Write valid legacy fixture"), UGameplayStatics::SaveGameToSlot(Save, Slot, 0))
			|| !TestTrue(TEXT("Import legacy rocket"), Saves->LoadSlot(Slot, Error))) { AddError(Error); return true; }
		AVessel* Loaded = Cast<AVessel>(Controller.GetPawn());
		if (!TestTrue(TEXT("PQS vessel retains identity"), Loaded && Loaded->GetPersistentId() == Ship.PersistentId)) { return true; }
		TestTrue(TEXT("Ground support restored"), Loaded->HasGroundContact() && Loaded->IsLandedSleeping());
		TestTrue(TEXT("Fuel retained"), Loaded->GetStageFuelKgArray() == Ship.StageFuelKg);
		TestTrue(TEXT("No map travel"), Controller.GetWorld() == World && !World->IsInSeamlessTravel());
		if (!TestTrue(TEXT("Save converted vessel"), Saves->SaveSlot(Slot, Error))) { AddError(Error); return true; }
		auto* Converted = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
		TestTrue(TEXT("Re-save uses shared fleet"), Converted && !Converted->Session.bSurfaceMode &&
			Converted->Vessels.Num() == 1 && Converted->Vessels[0].PersistentId == Ship.PersistentId);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSaveSurfaceFlight, "CosmFoundry.Persistence.SaveSurfaceFlight", GameplayFlags)
bool FCosmSaveSurfaceFlight::RunTest(const FString& Parameters)
{
	FString Slot;
	if (!TestTrue(TEXT("A new slot is named with -CosmRoundTripSlot"), FParse::Value(FCommandLine::Get(), TEXT("CosmRoundTripSlot="), Slot)))
	{
		return false;
	}
	FGameplayScenario* Scenario = new FGameplayScenario(*this, false);
	Scenario->AddStep(TEXT("saving the shared PQS vessel"), [this, Slot](ACosmPlayerController& Controller)
	{
		auto* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!Ship) { return false; }
		TestTrue(TEXT("PQS start is supported"), Ship->HasGroundContact());
		Controller.CosmLaunch();
		return true;
	});
	Scenario->AddStep(TEXT("saving after powered liftoff"), [this, Slot](ACosmPlayerController& Controller)
	{
		auto* Ship = Cast<AVessel>(Controller.GetPawn());
		FVector P, V;
		if (!Ship || !Ship->GetBodyRelativeState(Ship->GetVelocityReferenceBody(), P, V) ||
			P.Size() - Ship->GetGroundContactRadiusM() - Ship->GetGroundContactClearanceM() < 40.0) { return false; }
		TestTrue(TEXT("Vehicle climbed under thrust"), (V | P.GetSafeNormal()) > 1.0 && Ship->GetThrottle() > 0.9);
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		FString Error;
		auto* Monitor = Controller.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
		if (!Monitor->Runtime.Tasks.IsEmpty() && Monitor->Runtime.Tasks[0].Status!=CosmObjectives::EStatus::Running)
		{
			Monitor->Run(0);
		}
		if (!TestTrue(TEXT("Save airborne vessel"), Saves->SaveSlot(Slot, Error))) { AddError(Error); return true; }
		const auto* Saved = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
		TestTrue(TEXT("Running objective included in slot"), Saved && !Saved->Objectives.IsEmpty());
		TestTrue(TEXT("Shared fleet owns surface craft"), Saved && !Saved->Session.bSurfaceMode &&
			Saved->Vessels.Num() && Saved->Vessels[0].PersistentId == Ship->GetPersistentId());
		TestTrue(TEXT("Saved launch contains a core distinct from its skin"), Saved && !Saved->Vessels.IsEmpty()
			&& Saved->Vessels[0].Systems.ThermalParts.ContainsByPredicate([](const FCosmPartHeat& Part)
			{
				return Part.CoreTemperatureK > 0.0 && FMath::Abs(Part.CoreTemperatureK - Part.TemperatureK) > 1.e-6;
			}));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmResumeSurfaceFlight, "CosmFoundry.Persistence.ResumeSurfaceFlight", GameplayFlags)
bool FCosmResumeSurfaceFlight::RunTest(const FString& Parameters)
{
	FString Slot;
	if (!TestTrue(TEXT("Restart requests the saved slot with -CosmLoadSlot"), FParse::Value(FCommandLine::Get(), TEXT("CosmLoadSlot="), Slot)))
	{
		return false;
	}
	const UCosmSaveGame* DiskSave = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
	if (!TestNotNull(TEXT("Read the surface snapshot from the previous process"), DiskSave))
	{
		return false;
	}
	if (!TestTrue(TEXT("Shared flight record"), !DiskSave->Vessels.IsEmpty())) { return false; }
	const FCosmVesselSave Expected = DiskSave->Vessels[0];
	FGameplayScenario* Scenario = new FGameplayScenario(*this, false);
	Scenario->AddStep(TEXT("resuming the shared flight"), [this, Expected, Slot](ACosmPlayerController& Controller)
	{
		auto* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!Ship || Ship->GetPersistentId() != Expected.PersistentId) { return false; }
		const auto& Tasks = Controller.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>()->Runtime.Tasks;
		TestTrue(TEXT("Mission resumed in a new process"),!Tasks.IsEmpty() && Tasks[0].Status!=CosmObjectives::EStatus::Ready);
		TestTrue(TEXT("Restored climb continues under thrust"), Ship->GetThrottle() > 0.9);
		if (!TestTrue(TEXT("Flight has active stage data"), Expected.StageFuelKg.IsValidIndex(Expected.CurrentStage))) { return true; }
		const double InitialKg = Expected.StageFuelKg[Expected.CurrentStage];
		const auto& Stats = Ship->GetStats();
		const int32 Stage = Expected.CurrentStage;
		if (!TestTrue(TEXT("Restored propulsion"), Stats.StageThrustN.IsValidIndex(Stage)
			&& Stats.StageIspSec.IsValidIndex(Stage) && Stats.StageIspSec[Stage] > 0.0)) { return true; }
		const double FlowKgSec = Stats.StageThrustN[Stage] / (9.80665 * Stats.StageIspSec[Stage]);
		const double Elapsed = FMath::Max(0.0, Ship->GetStateUniverseTimeSec() - Expected.StateTimeSec);
		const double BurnedKg = InitialKg - Ship->GetCurrentStageFuelKg();
		AddInfo(FString::Printf(TEXT("PQS restart: initial %.4f kg, burn %.4f kg in %.5f s at %.4f kg/s"),
			InitialKg, BurnedKg, Elapsed, FlowKgSec));
		TestTrue(TEXT("Climb consumes only the simulated propellant"), BurnedKg >= 0.0
			&& FMath::Abs(BurnedKg - FlowKgSec * Elapsed) <= FlowKgSec / 60.0 + 0.001);
		TestEqual(TEXT("Stage retained"), Ship->GetCurrentStage(), Expected.CurrentStage);
		FVector P, V;
		// The body-centred frame is inertial. Include both co-rotation and the
		// powered climb between load and the first automation callback.
		if (TestTrue(TEXT("Recovered body-relative state"), Ship->GetBodyRelativeState(Ship->GetVelocityReferenceBody(), P, V)))
		{
			// TickChaosSurface samples the previous physics step's pose before
			// charging this frame's propellant. Account for that single frame
			// only when the near-ground rigid body has taken over.
			const double PoseElapsed = Ship->IsChaosSurfaceActive()
				? FMath::Max(0.0, Elapsed - Controller.GetWorld()->GetDeltaSeconds()) : Elapsed;
			const FVector TravelM = (Expected.BodyVelocityMps + V) * (0.5 * PoseElapsed);
			const double ErrorM = (P - Expected.BodyPositionM - TravelM).Size();
			AddInfo(FString::Printf(TEXT("PQS restart: pose %.5f s, travel %.3f m, residual %.4f m"), PoseElapsed, TravelM.Size(), ErrorM));
			TestTrue(TEXT("Recovered position follows inertial motion during startup"), ErrorM < 1.0);
		}
		// Startup may already be several ticks into the burn. Verify the exact
		// persisted state separately, before the next physics tick can consume it.
		FString Error;
		if (!Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>()->LoadSlot(Slot, Error))
		{
			AddError(Error);
			return true;
		}
		const auto* Snapshot = Cast<AVessel>(Controller.GetPawn());
		TestTrue(TEXT("Exact stage fuel at the saved epoch"), Snapshot && Snapshot->GetStageFuelKgArray() == Expected.StageFuelKg);
		TestTrue(TEXT("Exact saved pose and velocity"), Snapshot && Snapshot->GetActorQuat().Equals(Expected.Rotation.Quaternion(), 1.e-5)
			&& Snapshot->GetBodyRelativeState(Snapshot->GetVelocityReferenceBody(), P, V)
			&& P.Equals(Expected.BodyPositionM, 0.01) && V.Equals(Expected.BodyVelocityMps, 0.01));
		if (Snapshot)
		{
			const FCosmVesselSystemsState Restored = Snapshot->CaptureSystemsState();
			TestTrue(TEXT("Saved flight has part temperatures"), !Expected.Systems.ThermalParts.IsEmpty());
			TestEqual(TEXT("Restored thermal node count"), Restored.ThermalParts.Num(), Expected.Systems.ThermalParts.Num());
			for (const FCosmPartHeat& Part : Expected.Systems.ThermalParts)
			{
				const FCosmPartHeat* Found = Restored.ThermalParts.FindByPredicate(
					[&Part](const FCosmPartHeat& Other) { return Part.InstanceId == Other.InstanceId; });
				TestTrue(TEXT("Skin and core temperatures and ablated mass survive restart"), Found && Found->PartId == Part.PartId
					&& Found->TemperatureK == Part.TemperatureK && Found->CoreTemperatureK == Part.CoreTemperatureK
					&& Found->AblatedKg == Part.AblatedKg);
			}
		}
		return true;
	}, 60.0);

	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFullTransfer, "CosmFoundry.Flight.AutoTransferToDustmoon", GameplayFlags)
bool FCosmFullTransfer::RunTest(const FString& Parameters)
{
	const TSharedRef<FCosmBodyHandle> Target = MakeShared<FCosmBodyHandle>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("requesting the existing auto transfer from a Foundry-1 parking orbit"), [this, Target](ACosmPlayerController& Controller)
	{
		if (Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime() < 2.0)
		{
			return false;
		}
		const UCosmOrbitSubsystem* Orbit = Controller.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
		FCosmBodyInfo Moon;
		if (GetDustmoon(*this, *Orbit, Moon))
		{
			*Target = Moon.Handle;
			AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
			FCosmBodyHandle Parent;
			FOrbitalElements Elements;
			if (!TestTrue(TEXT("The stock startup has a parking orbit around Foundry-1"),
				Vessel->GetOrbitElements(Elements, Parent) && Parent == Moon.ParentHandle))
			{
				return true;
			}
			if (!Vessel->IsOnRails())
			{
				Vessel->ToggleManual();
			}
			if (!TestTrue(TEXT("MOON XFER starts from a rails orbit"), Vessel->IsOnRails()))
			{
				return true;
			}
			const UCosmTimeSubsystem* Time = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
			const double EpochSec = Time->GetUniverseTime();
			if (!InvokeAction(*this, Controller, TEXT("MissionMoon")))
			{
				return true;
			}
			const UCosmFlightControlSubsystem* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
			const FCosmVesselFlightState& Mission = Control->ReadState(Vessel);
			TestEqual(TEXT("MOON XFER does not advance the clock in the input handler"), Time->GetUniverseTime(), EpochSec);
			TestTrue(TEXT("The lunar test starts outside the old 180 second jump threshold"),
				Mission.ActiveTransferPlan.DepartureTimeSec > EpochSec + 180.0);
			TestTrue(TEXT("MOON XFER arms a finite burn and schedules warp to ignition"),
				Mission.bNodeBurnActive && Mission.bNodeBurnWaiting && Mission.bWarpToTargetActive);
			Controller.CosmNodeClear();

			Controller.SetNavigationTarget(*Target);
			Controller.CosmAutoTransfer();
			TestTrue(TEXT("Parking orbit accepted the auto transfer request"), Controller.IsAutoTransferActive());
		}
		return true;
	});
	Scenario->AddStep(TEXT("the automatic finite burns to deliver a bound Dustmoon orbit"), [this, Target](ACosmPlayerController& Controller)
	{
		if (Controller.IsAutoTransferActive())
		{
			return false;
		}
		CheckDustmoonCapture(*this, *CastChecked<AVessel>(Controller.GetPawn()), *Target);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBackgroundTransfer, "CosmFoundry.Flight.BackgroundTransferAfterSwitch", GameplayFlags)
bool FCosmBackgroundTransfer::RunTest(const FString& Parameters)
{
	struct FFlight
	{
		TWeakObjectPtr<AVessel> Original;
		TWeakObjectPtr<AVessel> Observer;
		FCosmBodyHandle Target;
		FCosmBodyHandle ObserverParent;
		double OriginalFuelKg = 0.0;
		double ObserverFuelKg = 0.0;
		double ObserverWindowSec = 0.0;
	};
	const TSharedRef<FFlight> Flight = MakeShared<FFlight>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("starting a transfer with two ships in orbit"), [this, Flight](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		if (World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime() < 2.0)
		{
			return false;
		}
		FCosmBodyInfo Moon, Home;
		if (!GetDustmoon(*this, *World.GetSubsystem<UCosmOrbitSubsystem>(), Moon)
			|| !GetHomeBody(*this, World, Home))
		{
			return true;
		}
		AVessel* Original = CastChecked<AVessel>(Controller.GetPawn());
		AVessel* Observer = World.SpawnActor<AVessel>();
		const double RadiusM = Home.SurfaceRadiusM + 300000.0;
		if (!TestTrue(TEXT("The second ship can park around Foundry-1"), Observer
			&& Observer->ForceRailsStateAround(Home.Handle, Home.UniPosM + FVector(RadiusM, 0.0, 0.0),
				FVector(0.0, FMath::Sqrt(Home.GM / RadiusM), 0.0))))
		{
			return true;
		}
		Flight->Original = Original;
		Flight->Observer = Observer;
		Flight->Target = Moon.Handle;
		Flight->ObserverParent = Home.Handle;
		Flight->OriginalFuelKg = Original->GetTotalActiveFuelKg();
		Flight->ObserverFuelKg = Observer->GetTotalActiveFuelKg();
		Controller.SetNavigationTarget(Moon.Handle);
		Controller.CosmAutoTransfer();
		TestTrue(TEXT("The original ship accepts the transfer"), Controller.IsAutoTransferActive());
		return true;
	});
	Scenario->AddStep(TEXT("switching ships during the powered departure burn"), [this, Flight](ACosmPlayerController& Controller)
	{
		AVessel* Original = Flight->Original.Get();
		AVessel* Observer = Flight->Observer.Get();
		if (!TestTrue(TEXT("The two ships are available at departure"), Original && Observer
			&& Controller.GetPawn() == Original))
		{
			return true;
		}
		UCosmFlightControlSubsystem* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		const FCosmVesselFlightState& Departure = Control->ReadState(Original);
		if (!Departure.bNodeBurnIgnitionSet || Original->GetThrottle() < 0.25)
		{
			return false;
		}
		Controller.CosmNextVessel();
		TestTrue(TEXT("Normal vessel switching leaves the second ship possessed"), Controller.GetPawn() == Observer);
		TestTrue(TEXT("The original ship is still in a powered transfer"),
			Departure.bAutoTransferActive && Departure.bNodeBurnActive && !Original->IsOnRails());
		if (!Observer->IsOnRails())
		{
			Observer->ToggleManual();
		}
		if (!TestTrue(TEXT("The controlled ship can request warp from rails"), Observer->IsOnRails()))
		{
			return true;
		}
		auto* Saves = Controller.GetWorld()->GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const FString Slot = TEXT("qa-background-") + FGuid::NewGuid().ToString();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!TestTrue(TEXT("Save while the unpossessed ship is firing"), Saves->SaveSlot(Slot, Error))
			|| !TestTrue(TEXT("Read back the two-ship flight"), Saves->LoadSlot(Slot, Error)))
		{
			AddError(Error);
			return true;
		}
		TestTrue(TEXT("Background route and guidance resume on the same ship"),
			Controller.GetPawn() == Observer && Control->ReadState(Original).bNodeBurnIgnitionSet
			&& Control->ReadState(Original).AutoTransferTarget == Flight->Target);
		const UCosmTimeSubsystem* Time = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
		const double EpochSec = Time->GetUniverseTime();
		Flight->ObserverWindowSec = EpochSec + 3.0;
		FCosmVesselFlightState& ObserverState = Control->EditState(Observer);
		ObserverState.ActiveTransferPlan.bValid = true;
		ObserverState.ActiveTransferPlan.DepartureTimeSec = Flight->ObserverWindowSec;
		Controller.CosmTransferWarp();
		TestEqual(TEXT("Transfer window command leaves the clock at its current epoch"), Time->GetUniverseTime(), EpochSec);
		TestTrue(TEXT("The selected ship starts a timed warp to its window"),
			ObserverState.bWarpToTargetActive && ObserverState.bWarpToTransferWindow);
		TestEqual(TEXT("The unpossessed powered ship still caps the shared warp rate"), Time->GetEffectiveWarpRate(), 1.0);
		return true;
	});
	Scenario->AddStep(TEXT("waiting for the second ship's transfer window without skipping the first ship's burn"), [this, Flight](ACosmPlayerController& Controller)
	{
		const UCosmFlightControlSubsystem* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		if (Control->ReadState(Flight->Observer.Get()).bWarpToTargetActive)
		{
			return false;
		}
		const UCosmTimeSubsystem* Time = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
		TestEqual(TEXT("Warp finishes at the transfer window"), Time->GetUniverseTime(), Flight->ObserverWindowSec, 0.25);
		TestEqual(TEXT("Warp returns to 1x at the window"), Time->GetWarpRateIndex(), 0);
		Controller.CosmWarp(6);
		return true;
	});
	Scenario->AddStep(TEXT("the unpossessed ship to execute every burn and capture at Dustmoon"), [this, Flight](ACosmPlayerController& Controller)
	{
		AVessel* Original = Flight->Original.Get();
		AVessel* Observer = Flight->Observer.Get();
		if (!TestTrue(TEXT("Both ships still exist and the player stays on the second"), Original && Observer
			&& Controller.GetPawn() == Observer && Original->GetController() == nullptr))
		{
			return true;
		}
		if (Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Original).bAutoTransferActive)
		{
			return false;
		}
		CheckDustmoonCapture(*this, *Original, Flight->Target);
		TestTrue(TEXT("The original ship used propellant while unpossessed"), Original->GetTotalActiveFuelKg() < Flight->OriginalFuelKg);
		FCosmBodyHandle Parent;
		FOrbitalElements Elements;
		TestTrue(TEXT("The second ship remains in its own parking orbit"), Observer->GetOrbitElements(Elements, Parent)
			&& Parent == Flight->ObserverParent);
		TestEqual(TEXT("The second ship used no propellant"), Observer->GetTotalActiveFuelKg(), Flight->ObserverFuelKg, 0.001);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPadToDustmoon, "CosmFoundry.Flight.PadToDustmoon", GameplayFlags)
bool FCosmPadToDustmoon::RunTest(const FString& Parameters)
{
	struct FFlight
	{
		TWeakObjectPtr<AVessel> Vessel;
		FGuid VesselId;
		FCosmBodyInfo Home;
		FCosmBodyHandle Target;
		FVector MoonOrbitNormal;
		FVector LastPositionM;
		FVector LastVelocityMps;
		double PadRadiusM = 0.0;
		double LastTimeSec = 0.0;
		double NextReportSec = 0.0;
		double FuelOnPadKg = 0.0;
		double FuelInOrbitKg = 0.0;
		int32 LastStage = 0;
		bool bLiftedOff = false;
	};
	const TSharedRef<FFlight> Flight = MakeShared<FFlight>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("rolling the stock three-stage VAB craft out onto its launch pad"), [this, Flight](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Moon;
		if (!GetHomeBody(*this, World, Flight->Home)
			|| !GetDustmoon(*this, *World.GetSubsystem<UCosmOrbitSubsystem>(), Moon))
		{
			return true;
		}
		Flight->Target = Moon.Handle;
		Flight->MoonOrbitNormal = FVector::CrossProduct(Moon.UniPosM - Flight->Home.UniPosM,
			Moon.UniVelMps - Flight->Home.UniVelMps).GetSafeNormal();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		AVessel* Original = CastChecked<AVessel>(Controller.GetPawn());
		if (!TestTrue(TEXT("Enter the normal VAB"), Vab->EnterVab(&Controller)))
		{
			return true;
		}
		Vab->BuildDefaultCraft();
		TestEqual(TEXT("The stock VAB design has three stages"), Vab->GetStageCount(), 3);
		Vab->StartLaunch();
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		if (!TestTrue(TEXT("The VAB created a new, fuelled vessel resting on the pad"),
			Vessel && Vessel != Original && Vessel->IsLandedSleeping() && Vessel->GetCurrentStage() == 0
			&& Vessel->GetBodyRelativeState(Flight->Home.Handle, Flight->LastPositionM, Flight->LastVelocityMps)
			&& Flight->LastVelocityMps.IsNearlyZero()))
		{
			return true;
		}
		Flight->Vessel = Vessel;
		Flight->VesselId = Vessel->GetPersistentId();
		Flight->FuelOnPadKg = Vessel->GetTotalActiveFuelKg();
		Flight->LastTimeSec = World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		return true;
	});
	Scenario->AddStep(TEXT("settling on the terrain at zero throttle before ignition"), [this, Flight](ACosmPlayerController& Controller)
	{
		const double NowSec = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		if (NowSec - Flight->LastTimeSec < 0.25)
		{
			return false;
		}
		AVessel* Vessel = Flight->Vessel.Get();

		// Settled means stationary over the ground. On a co-rotating body the
		// body-relative velocity is omega x r, which is not motion.
		bool bSettled = Vessel && Controller.GetPawn() == Vessel && Vessel->HasGroundContact()
			&& Vessel->GetBodyRelativeState(Flight->Home.Handle, Flight->LastPositionM, Flight->LastVelocityMps);
		if (bSettled)
		{
			FVector SettledVelMps = Flight->LastVelocityMps;
			const FVector SpinRad = Vessel->GetBodyAngularVelocityRadPerSec();
			if (SpinRad.SizeSquared() > 0.0)
			{
				SettledVelMps -= FVector::CrossProduct(SpinRad, Flight->LastPositionM);
			}
			bSettled = SettledVelMps.Size() < 1.0;
		}
		if (!TestTrue(TEXT("The original craft has settled on its pad"), bSettled))
		{
			return true;
		}
		Flight->PadRadiusM = Flight->LastPositionM.Size();
		Flight->LastTimeSec = NowSec;
		auto* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		FString Error;
		if (!Control->StartAscent(*Vessel, Error)) { AddError(Error); }
		return true;
	});
	Scenario->AddStep(TEXT("flying, staging and inserting the original craft under its own power"), [this, Flight](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = Flight->Vessel.Get();
		if (!TestTrue(TEXT("The launched vessel remains under control throughout ascent"),
			Vessel && Controller.GetPawn() == Vessel && Vessel->GetPersistentId() == Flight->VesselId))
		{
			return true;
		}
		FVector PositionM, VelocityMps;
		if (!TestTrue(TEXT("Ascent remains in the Foundry-1 frame"),
			Vessel->GetBodyRelativeState(Flight->Home.Handle, PositionM, VelocityMps)))
		{
			return true;
		}
		const double NowSec = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		const double DeltaSec = NowSec - Flight->LastTimeSec;
		const double TravelM = FVector::Dist(PositionM, Flight->LastPositionM);
		if (!TestTrue(TEXT("The ascent has no position or velocity jump"), DeltaSec >= 0.0 && DeltaSec < 0.2
			&& TravelM <= FMath::Max(Flight->LastVelocityMps.Size(), VelocityMps.Size()) * DeltaSec + 5.0
			&& FVector::Dist(VelocityMps, Flight->LastVelocityMps) < 150.0 * DeltaSec + 5.0))
		{
			AddInfo(FString::Printf(TEXT("Ascent sample at T=%.3f s: dt %.3f s, travel %.1f m, velocity change %.1f m/s"),
				NowSec, DeltaSec, TravelM, FVector::Dist(VelocityMps, Flight->LastVelocityMps)));
			AddInfo(FString::Printf(TEXT("  from (%.1f, %.1f, %.1f) v (%.1f, %.1f, %.1f) to (%.1f, %.1f, %.1f) v (%.1f, %.1f, %.1f), attached=%d"),
				Flight->LastPositionM.X, Flight->LastPositionM.Y, Flight->LastPositionM.Z,
				Flight->LastVelocityMps.X, Flight->LastVelocityMps.Y, Flight->LastVelocityMps.Z,
				PositionM.X, PositionM.Y, PositionM.Z, VelocityMps.X, VelocityMps.Y, VelocityMps.Z,
				Vessel->IsSurfaceAttached() ? 1 : 0));
			return true;
		}
		Flight->LastPositionM = PositionM;
		Flight->LastVelocityMps = VelocityMps;
		Flight->LastTimeSec = NowSec;

		const double RadiusM = PositionM.Size();
		const double AltitudeM = RadiusM - Flight->Home.SurfaceRadiusM;
		const double RiseM = RadiusM - Flight->PadRadiusM;
		if (!Flight->bLiftedOff && RiseM >= 5.0)
		{
			Flight->bLiftedOff = true;
			TestTrue(TEXT("Liftoff expended first-stage fuel"), Vessel->GetTotalActiveFuelKg() < Flight->FuelOnPadKg);
			auto* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
			TArray<FCosmFlightCheckpoint> Saved;
			FString Error;
			if (!Control->CaptureProgram(*Vessel, Saved, Error)) { AddError(Error); return true; }
			if (!TestEqual(TEXT("One active ascent program"), Saved.Num(), 1)) { return true; }
			TMap<FName, FCosmBodyHandle> Bodies;
			Bodies.Add(Flight->Home.Name, Flight->Home.Handle);
			FCosmVesselFlightState Restored;
			if (!Saved[0].Resolve(Bodies, Restored, Error)) { AddError(Error); return true; }
			TestTrue(TEXT("Ascent checkpoint restores its launch body, pad and plane"),
				Restored.Ascent && Restored.Ascent->IsRunning() && Restored.Ascent->Body == Flight->Home.Handle
				&& FMath::IsNearlyEqual(Restored.Ascent->PadRadiusM, Flight->PadRadiusM, 0.001)
				&& Restored.Ascent->PlaneNormal.Equals(Flight->MoonOrbitNormal, 1.e-6));
			Controller.CosmWarp(3);
		}
		if (Flight->bLiftedOff && !TestTrue(TEXT("The craft remains above the launch pad"), RiseM > 0.0))
		{
			return true;
		}
		const int32 Stage = Vessel->GetCurrentStage();
		if (Stage != Flight->LastStage)
		{
			TestEqual(TEXT("Automatic staging ignites the next stage exactly once"), Stage, Flight->LastStage + 1);
			TestTrue(TEXT("The upper stage has its original fuel"), Vessel->GetCurrentStageFuelKg() > 0.0);
			Flight->LastStage = Stage;
		}

		const FVector Up = PositionM / RadiusM;
		const FVector Tangent = FVector::CrossProduct(Flight->MoonOrbitNormal, Up).GetSafeNormal();
		const double RadialSpeedMps = FVector::DotProduct(VelocityMps, Up);
		const double TangentialSpeedMps = FVector::DotProduct(VelocityMps, Tangent);
		FCosmBodyHandle Parent;
		FOrbitalElements Elements;
		const bool bBound = Vessel->GetOrbitElements(Elements, Parent) && Parent == Flight->Home.Handle
			&& Elements.SemiMajorAxisM > 0.0 && Elements.Eccentricity < 1.0;
		const double PeriapsisAltitudeM = bBound
			? Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) - Flight->Home.SurfaceRadiusM : 0.0;
		if (NowSec >= Flight->NextReportSec)
		{
			Flight->NextReportSec = NowSec + 30.0;
			UE_LOG(LogTemp, Display, TEXT("CosmFlightTest: T=%.1fs stage=%d alt=%.1fkm radial=%.0fm/s tangent=%.0fm/s Pe=%.1fkm fuel=%.0fkg"),
				NowSec, Stage, AltitudeM / 1000.0, RadialSpeedMps, TangentialSpeedMps, PeriapsisAltitudeM / 1000.0,
				Vessel->GetCurrentStageFuelKg());
		}
		const auto& Task = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Vessel).Ascent;
		if (!TestTrue(TEXT("Ascent task remains available"), Task.IsSet())) { return true; }
		if (Task->IsRunning()) { return false; }
		TestTrue(FString::Printf(TEXT("Ascent outcome: %s"), *Task->Reason), Task->Phase == ECosmAscentPhase::Orbit);
		TestTrue(TEXT("Low eccentricity and safe periapsis"), bBound && Elements.Eccentricity < 0.06
			&& PeriapsisAltitudeM > Flight->Home.AtmosphereTopM + 25000.0);
		// The pilot chooses when to drop a still-fuelled insertion stage.
		if (Stage == 1) { Controller.CosmStage(); }
		TestEqual(TEXT("The transfer starts with the separated upper stage"), Vessel->GetCurrentStage(), 2);
		TestTrue(TEXT("Normal rails insertion accepts the orbit produced by the ascent"), Vessel->IsOnRails());
		TestTrue(TEXT("The craft lifted off and consumed fuel to achieve orbit"),
			Flight->bLiftedOff && Vessel->GetTotalActiveFuelKg() < Flight->FuelOnPadKg);
		Flight->FuelInOrbitKg = Vessel->GetTotalActiveFuelKg();
		AddInfo(FString::Printf(TEXT("VAB ascent achieved %.1f km periapsis at T=%.1f s with %.0f kg remaining"),
			PeriapsisAltitudeM / 1000.0, NowSec, Flight->FuelInOrbitKg));
		return true;
	}, 150.0); // Ascent traverses the atmosphere at the game's effective warp rate.
	Scenario->AddStep(TEXT("requesting Dustmoon transfer from the orbit actually flown"), [this, Flight](ACosmPlayerController& Controller)
	{
		Controller.SetNavigationTarget(Flight->Target);
		Controller.CosmAutoTransfer();
		TestTrue(TEXT("The auto transfer accepts the parking orbit flown from the pad"), Controller.IsAutoTransferActive());
		return true;
	});
	Scenario->AddStep(TEXT("the launched vessel to reach a bound orbit around Dustmoon"), [this, Flight](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = Flight->Vessel.Get();
		if (!TestTrue(TEXT("The same launched vessel flies the entire transfer"),
			Vessel && Controller.GetPawn() == Vessel && Vessel->GetPersistentId() == Flight->VesselId))
		{
			return true;
		}
		if (Controller.IsAutoTransferActive())
		{
			return false;
		}
		CheckDustmoonCapture(*this, *Vessel, Flight->Target);
		TestEqual(TEXT("The original upper stage reached Dustmoon"), Vessel->GetCurrentStage(), 2);
		TestTrue(TEXT("Transfer and capture expended some of the fuel left by the ascent"),
			Vessel->GetTotalActiveFuelKg() < Flight->FuelInOrbitKg && Vessel->GetTotalActiveFuelKg() > 0.0);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmBaselineSchema5ColonyRoundTrip,
	"CosmFoundry.Baseline.Schema5ColonyRoundTrip",
	GameplayFlags)

bool FCosmBaselineSchema5ColonyRoundTrip::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("schema 5 save and load keep claimed districts and building tile IDs"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		UCosmBuildManager* Build = World.GetSubsystem<UCosmBuildManager>();
		UCosmColonySubsystem* Colony = World.GetSubsystem<UCosmColonySubsystem>();
		UCosmSaveSubsystem* Save = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const UCosmContentCatalog* Content = UCosmContentCatalog::Get(Controller);
		UBuildingDefinition* Definition = Content
			? Content->ResolveBuilding(UCosmContentCatalog::StockBuildingId) : nullptr;
		if (!TestNotNull(TEXT("Stock building"), Definition)
			|| !TestNotNull(TEXT("Colony subsystem"), Colony)
			|| !TestNotNull(TEXT("Save subsystem"), Save))
		{
			return true;
		}

		FVector LandWorldCm;
		FVector LandNormal;
		if (!FindLandPoint(*this, World, Home, LandWorldCm, LandNormal))
		{
			return true;
		}
		Build->BeginPlaceMode(Definition);
		FHitResult Hit;
		Hit.bBlockingHit = true;
		Hit.ImpactPoint = LandWorldCm;
		Hit.ImpactNormal = LandNormal;
		FCosmSurfaceSample Surface;
		UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(World, Hit.ImpactPoint, Surface);
		Build->UpdateGhostPlacement(Hit, Surface);
		if (!TestTrue(TEXT("Commit a founding building"), Build->ConfirmPlacement())
			|| !TestEqual(TEXT("One building exists"), Build->GetBuildingCount(), 1))
		{
			return true;
		}

		const FGuid BuildingId = Build->GetPlacedBuildings()[0]->GetPersistentId();
		const FCosmTileId TileId = Build->GetPlacedBuildings()[0]->GetTileId();
		TestTrue(TEXT("Building has a district"), TileId.IsValid());

		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		const FName BodyName = Colony->GetBodyName(Planet);
		const FCosmBodyColonyState* Before = Colony->FindBodyState(BodyName);
		if (!TestNotNull(TEXT("Colony state exists"), Before))
		{
			return true;
		}

		// Also exercise route persistence: claim a neighbour and connect it.
		UCosmHexGrid* Grid = Colony->GetGrid(Planet);
		if (Grid && !Before->Colonies.IsEmpty())
		{
			const int32 NeighborCell = Grid->GetNeighbor(TileId.CellIndex, 0);
			FString RouteError;
			if (NeighborCell != INDEX_NONE && !Colony->GetTileState(Planet, NeighborCell))
			{
				Colony->ClaimTile(Planet, NeighborCell, Before->Colonies[0].ColonyId, RouteError);
			}
			if (NeighborCell != INDEX_NONE)
			{
				TArray<FCosmTileId> RoutePath;
				RoutePath.Add(TileId);
				RoutePath.Add(FCosmTileId{ Grid->GetFrequency(), NeighborCell });
				FGuid RouteId;
				Colony->CreateRoute(Planet, RoutePath, RouteId, RouteError);
			}
		}
		const int32 RouteCount = Before->Routes.Num();
		const int32 TileCount = Before->Tiles.Num();
		TestTrue(TEXT("At least one district is claimed"), TileCount >= 1);

		const FString Slot = TEXT("CosmSchema5_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		ON_SCOPE_EXIT { Save->DeleteSlot(Slot); };
		FString Error;
		if (!TestTrue(FString::Printf(TEXT("Write schema 5 (%s)"), *Error), Save->SaveSlot(Slot, Error))
			|| !TestTrue(FString::Printf(TEXT("Read schema 5 (%s)"), *Error), Save->LoadSlot(Slot, Error)))
		{
			return true;
		}

		const FCosmBodyColonyState* After = Colony->FindBodyState(BodyName);
		if (TestNotNull(TEXT("Colony state survives the round trip"), After))
		{
			TestEqual(TEXT("District count survives"), After->Tiles.Num(), TileCount);
			TestEqual(TEXT("Route count survives"), After->Routes.Num(), RouteCount);
			const FCosmTileState* Tile = Colony->GetTileState(Planet, TileId.CellIndex);
			TestNotNull(TEXT("Restored district exists"), Tile);
			TestTrue(TEXT("Restored district still owns the building"),
				Tile && Tile->Buildings.Contains(BuildingId));
		}
		if (TestEqual(TEXT("One building survives"), Build->GetBuildingCount(), 1))
		{
			TestTrue(TEXT("Restored building keeps its district ID"),
				Build->GetPlacedBuildings()[0]->GetTileId() == TileId);
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmBaselineColonyScreen,
	"CosmFoundry.Baseline.ColonyScreen",
	GameplayFlags)

bool FCosmBaselineColonyScreen::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("the dedicated colony screen opens and closes without touching the 3D view"), [this](ACosmPlayerController& Controller)
	{
		TestFalse(TEXT("Screen starts closed"), Controller.IsColonyScreenOpen());
		Controller.CosmColonyScreen();
		TestTrue(TEXT("Screen opens"), Controller.IsColonyScreenOpen());
		Controller.CosmColonyScreen();
		TestFalse(TEXT("Screen closes"), Controller.IsColonyScreenOpen());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmBaselineVabLaunchPartsReservation,
	"CosmFoundry.Baseline.VabLaunchPartsReservation",
	GameplayFlags)

bool FCosmBaselineVabLaunchPartsReservation::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("reserving and committing unheld Parts during VAB rollout"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		UCosmColonySubsystem* Colony = World.GetSubsystem<UCosmColonySubsystem>();
		const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		const UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		const UCosmContentCatalog* Content = UCosmContentCatalog::Get(Controller);
		if (!TestNotNull(TEXT("VAB subsystem"), Vab) || !TestNotNull(TEXT("Colony subsystem"), Colony)
			|| !TestNotNull(TEXT("Origin subsystem"), Origin) || !TestNotNull(TEXT("Orbit subsystem"), Orbit)
			|| !TestNotNull(TEXT("Content catalog"), Content))
		{
			return true;
		}

		TestFalse(TEXT("Launch Parts enforcement is opt-in"), Vab->IsEnforceColonyLaunchPartsEnabled());
		if (!TestTrue(TEXT("The base hangar exists"), Vab->HasHangar() || Vab->PlaceSunlitEquatorBase())
			|| !TestTrue(TEXT("The stock craft enters VAB"), Vab->EnterVab(&Controller)))
		{
			return true;
		}
		ON_SCOPE_EXIT
		{
			Vab->SetEnforceColonyLaunchParts(false);
			if (Vab->IsInVab())
			{
				Vab->ExitVab(false);
			}
		};

		const FCosmBodyHandle Home = Vab->GetHomeBodyHandle();
		FCosmBodyInfo HomeInfo;
		ACosmPlanetActor* Planet = Colony->FindPlanet(Home);
		if (!TestTrue(TEXT("The VAB home body is registered"), Orbit->GetBodyInfo(Home, HomeInfo))
			|| !TestNotNull(TEXT("The home colony planet exists"), Planet))
		{
			return true;
		}

		FCosmTileId PadTileId;
		auto ResolveBuildablePad = [&]()
		{
			FVector PadWorldCm;
			FVector PadUp;
			FVector PadForward;
			FCosmTileAttributes Attributes;
			return Vab->GetBasePadWorld(PadWorldCm, PadUp, PadForward)
				&& Colony->GetTileIdAtDir(Planet, Origin->ToUniverseM(PadWorldCm) - HomeInfo.UniPosM, PadTileId)
				&& Colony->GetTileAttributes(Planet, PadTileId.CellIndex, Attributes)
				&& Attributes.Terrain != ECosmTileTerrain::Ocean && Attributes.BuildableFraction > 0.0;
		};
		bool bBuildablePad = ResolveBuildablePad();
		// A coastal surface point can fall into a district classified as ocean.
		for (int32 Site = 0; !bBuildablePad && Site < Vab->GetSiteCount(); ++Site)
		{
			Vab->SetLaunchSite(Site);
			bBuildablePad = ResolveBuildablePad();
		}
		if (!TestTrue(TEXT("Resolve a buildable district at the selected pad"), bBuildablePad))
		{
			return true;
		}

		const FName BodyName = Colony->GetBodyName(Planet);
		const FName PartsResource = TEXT("Parts");
		for (FName DefinitionId : { FName(TEXT("CommandCenter")), FName(TEXT("LaunchPad")) })
		{
			const UBuildingDefinition* Definition = Content->ResolveBuilding(DefinitionId);
			if (!TestNotNull(TEXT("Stock pad district building"), Definition))
			{
				return true;
			}
			const FGuid BuildingId = FGuid::NewGuid();
			FName ColonyId;
			FString Error;
			if (!Colony->PlaceBuilding(Planet, PadTileId.CellIndex, BuildingId, *Definition, ColonyId, Error))
			{
				AddError(FString::Printf(TEXT("Place %s at the pad district: %s"), *DefinitionId.ToString(), *Error));
				return true;
			}
			Colony->RegisterBuildingRecord(BodyName, PadTileId, BuildingId, *Definition);
		}

		Vab->SetEnforceColonyLaunchParts(true);
		const double Required = Vab->ComputeLaunchPartsCost();
		FCosmTileState* PadTile = Colony->GetTileState(Planet, PadTileId.CellIndex);
		if (!TestTrue(TEXT("The craft requires Parts"), Required > 0.0)
			|| !TestNotNull(TEXT("The claimed pad has an inventory"), PadTile)
			|| !TestFalse(TEXT("The stock craft passes flight validation"), Vab->HasErrors())
			|| !TestTrue(TEXT("The pad can store the craft's Parts plus spare stock"),
				Colony->GetTileStorageCapacity(Planet, PadTileId.CellIndex, PartsResource) >= Required + 15.0))
		{
			return true;
		}
		TestEqual(TEXT("Each connected part costs ten Parts"), Required, Vab->GetStats().PartCount * 10.0);

		auto CountVessels = [&World]()
		{
			int32 Count = 0;
			for (TActorIterator<AVessel> It(&World); It; ++It)
			{
				++Count;
			}
			return Count;
		};
		const int32 VesselCount = CountVessels();
		AVessel* Original = Vab->GetEditingVessel();
		FString Error;
		double StatusRequired = 0.0;
		double StatusAvailable = 0.0;
		PadTile->Inventory.Remove(PartsResource);
		TestFalse(TEXT("Empty stock reports a launch Parts shortfall"),
			Vab->GetLaunchPadPartsStatus(StatusRequired, StatusAvailable, Error));
		TestTrue(TEXT("The status explains the shortfall"), Error.Contains(TEXT("required")));
		TestEqual(TEXT("Status shows the craft's required Parts"), StatusRequired, Required);
		TestEqual(TEXT("Status shows zero available Parts"), StatusAvailable, 0.0);
		Vab->StartLaunch();
		if (!TestEqual(TEXT("A blocked launch spawns no vessel"), CountVessels(), VesselCount)
			|| !TestTrue(TEXT("A blocked launch leaves the player in VAB"), Vab->IsInVab()))
		{
			return true;
		}

		PadTile->Inventory.Add(PartsResource, Required + 15.0);
		const FGuid HoldId = FGuid::NewGuid();
		if (!Colony->ReserveStock(Planet, PadTileId.CellIndex, HoldId, TEXT("OtherWork"),
			{ { PartsResource, 10.0 } }, Error))
		{
			AddError(FString::Printf(TEXT("Reserve spare Parts for other work: %s"), *Error));
			return true;
		}
		TestTrue(TEXT("The launch is affordable after excluding the other hold"),
			Vab->GetLaunchPadPartsStatus(StatusRequired, StatusAvailable, Error));
		TestEqual(TEXT("Available Parts exclude the unrelated hold"), StatusAvailable, Required + 5.0);

		Vab->StartLaunch();
		TestEqual(TEXT("A funded launch spawns one vessel"), CountVessels(), VesselCount + 1);
		const AVessel* Launched = Cast<AVessel>(Controller.GetPawn());
		TestTrue(TEXT("The player controls the new vessel"), Launched && Launched != Original);
		TestFalse(TEXT("Rollout closes VAB"), Vab->IsInVab());
		TestEqual(TEXT("Rollout spends the launch Parts once"), PadTile->Inventory.FindRef(PartsResource), 15.0);
		TestEqual(TEXT("Other work still holds ten Parts"), Colony->GetTileHeldStock(BodyName, PadTileId, PartsResource), 10.0);
		TestEqual(TEXT("Five Parts remain available"), Colony->GetTileAvailableStock(BodyName, PadTileId, PartsResource), 5.0);

		const FCosmBodyColonyState* Body = Colony->FindBodyState(BodyName);
		if (TestNotNull(TEXT("The pad has a reservation ledger"), Body))
		{
			int32 LaunchReservations = 0;
			for (const FCosmStockReservation& Reservation : Body->Reservations)
			{
				if (Reservation.Purpose == TEXT("VabLaunch"))
				{
					++LaunchReservations;
					TestTrue(TEXT("The launch reservation is committed"), Reservation.State == ECosmReservationState::Committed);
					TestTrue(TEXT("The reservation belongs to the pad district"), Reservation.TileId == PadTileId);
					TestEqual(TEXT("The reservation covers the craft cost"), Reservation.Amounts.FindRef(PartsResource), Required);
				}
			}
			TestEqual(TEXT("Exactly one launch reservation was created"), LaunchReservations, 1);
			TestTrue(TEXT("The original hold remains in the ledger"), Body->Reservations.ContainsByPredicate(
				[&HoldId](const FCosmStockReservation& Reservation)
				{
					return Reservation.RequestId == HoldId && Reservation.State == ECosmReservationState::Held;
				}));
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmBaselineColonyGovernanceSaveRoundTrip,
	"CosmFoundry.Baseline.ColonyGovernanceSaveRoundTrip",
	GameplayFlags)

bool FCosmBaselineColonyGovernanceSaveRoundTrip::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("saving and restoring colony governance, stock holds and freight"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		UCosmBuildManager* Build = World.GetSubsystem<UCosmBuildManager>();
		UCosmColonySubsystem* Colony = World.GetSubsystem<UCosmColonySubsystem>();
		UCosmSaveSubsystem* Save = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		const UCosmContentCatalog* Content = UCosmContentCatalog::Get(Controller);
		ACosmPlanetActor* Planet = Colony ? Colony->FindPlanet(Home.Handle) : nullptr;
		const UCosmHexGrid* Grid = Planet ? Colony->GetGrid(Planet) : nullptr;
		if (!TestNotNull(TEXT("Build manager"), Build) || !TestNotNull(TEXT("Save subsystem"), Save)
			|| !TestNotNull(TEXT("Origin subsystem"), Origin) || !TestNotNull(TEXT("Content catalog"), Content)
			|| !TestNotNull(TEXT("Home planet district grid"), Grid))
		{
			return true;
		}
		FVector LandWorldCm;
		FVector LandNormal;
		if (!TestTrue(TEXT("Find a land point on the home planet"), FindLandPoint(*this, World, Home, LandWorldCm, LandNormal)))
		{
			return true;
		}

		const FName BodyName = Colony->GetBodyName(Planet);
		const FVector LandRelM = Origin->ToUniverseM(LandWorldCm) - Home.UniPosM;
		FCosmTileId HomeTile;
		FCosmTileAttributes Attributes;
		if (!TestTrue(TEXT("Resolve the founding district"),
			Colony->GetTileIdAtDir(Planet, Planet->GetActorQuat().UnrotateVector(LandRelM), HomeTile)
			&& Colony->GetTileAttributes(Planet, HomeTile.CellIndex, Attributes)))
		{
			return true;
		}

		FString Error;
		auto Check = [this, &Error](const TCHAR* Description, bool bSucceeded)
		{
			return TestTrue(bSucceeded || Error.IsEmpty() ? FString(Description)
				: FString::Printf(TEXT("%s (%s)"), Description, *Error), bSucceeded);
		};
		FName ColonyId;
		auto PlaceBuilding = [&](FName DefinitionId, double OffsetM) -> FGuid
		{
			UBuildingDefinition* Definition = Content->ResolveBuilding(DefinitionId);
			if (!TestNotNull(TEXT("Stock governance building"), Definition))
			{
				return {};
			}
			ACosmConstructionSite* Site = World.SpawnActor<ACosmConstructionSite>();
			if (!TestNotNull(TEXT("Spawn governance building"), Site))
			{
				return {};
			}
			Site->InitFromDefinition(Definition, false);
			const FGuid Id = Site->GetPersistentId();
			if (!Check(TEXT("Place building in the founding district"),
				Colony->PlaceBuilding(Planet, HomeTile.CellIndex, Id, *Definition, ColonyId, Error)))
			{
				Site->Destroy();
				return {};
			}
			// Set up completed buildings so housing and the production method are immediately usable.
			const FMatrix SurfaceFrame = FRotationMatrix::MakeFromZ(LandNormal);
			const FVector AnchorRelM = LandRelM + SurfaceFrame.GetUnitAxis(EAxis::X) * OffsetM
				+ LandNormal * (Definition->FootprintM.Z * 0.5);
			Site->RestoreProgress(Id, Definition->BuildTimeSec);
			Site->SetTile(HomeTile, Attributes);
			Site->SetSurfaceAnchor(Home.Handle, AnchorRelM);
			Site->SetActorLocationAndRotation(Origin->ToWorldCm(Home.UniPosM + AnchorRelM), SurfaceFrame.Rotator());
			Build->RegisterBuilding(Site);
			return Id;
		};
		if (!PlaceBuilding(TEXT("Habitat"), 0.0).IsValid())
		{
			return true;
		}
		const FGuid MineId = PlaceBuilding(TEXT("MetalMine"), 50.0);
		if (!MineId.IsValid() || !PlaceBuilding(TEXT("ProductionZone"), -50.0).IsValid())
		{
			return true;
		}

		const int32 NeighborCell = Grid->GetNeighbor(HomeTile.CellIndex, 0);
		if (!Check(TEXT("Claim the neighboring district"), Colony->ClaimTile(Planet, NeighborCell, ColonyId, Error)))
		{
			return true;
		}
		TSet<int32> LocalCells;
		LocalCells.Add(HomeTile.CellIndex);
		for (int32 Slot = 0; Slot < Grid->GetNeighborCount(HomeTile.CellIndex); ++Slot)
		{
			LocalCells.Add(Grid->GetNeighbor(HomeTile.CellIndex, Slot));
		}
		int32 RemoteCell = INDEX_NONE;
		for (int32 Slot = 0; Slot < Grid->GetNeighborCount(NeighborCell); ++Slot)
		{
			const int32 Candidate = Grid->GetNeighbor(NeighborCell, Slot);
			if (!LocalCells.Contains(Candidate))
			{
				RemoteCell = Candidate;
				break;
			}
		}
		const FCosmTileId RemoteTile{ HomeTile.Frequency, RemoteCell };
		const FName Metal = TEXT("Metal");
		const FName Method = TEXT("high_power_mining");
		const FGuid ConstructionEvidence = FGuid::NewGuid();
		const FGuid FreightEvidence = FGuid::NewGuid();
		if (!TestTrue(TEXT("Find a district beyond the first neighbor"), RemoteTile.IsValid())
			|| !Check(TEXT("Claim the remote freight destination"), Colony->ClaimTile(Planet, RemoteCell, ColonyId, Error))
			|| !Check(TEXT("Set the mining designation"), Colony->SetColonyDesignation(
				BodyName, ColonyId, ECosmColonyDesignation::MiningOutpost, Error))
			|| !Check(TEXT("Set district specialization"), Colony->SetDistrictSpecialization(
				Planet, HomeTile.CellIndex, ECosmDistrictSpecialization::Extraction, Error))
			|| !Check(TEXT("Set the colony population"), Colony->SetColonyPopulation(BodyName, ColonyId, 4, 4, Error))
			|| !Check(TEXT("Switch the mine method"), Colony->SetBuildingProductionMethod(BodyName, MineId, Method, Error))
			|| !Check(TEXT("Set the mine job policy"), Colony->SetBuildingJobPolicy(BodyName, MineId, 5, 2, 3, Error))
			|| !Check(TEXT("Set the Metal reserve floor"), Colony->SetDistrictReserveFloor(Planet, HomeTile.CellIndex, Metal, 15.0, Error))
			|| !TestTrue(TEXT("Record construction verification"), Colony->RecordDelegationVerification(
				BodyName, ECosmDelegationDomain::Construction, ColonyId, ConstructionEvidence))
			|| !TestTrue(TEXT("Record freight verification"), Colony->RecordDelegationVerification(
				BodyName, ECosmDelegationDomain::Freight, ColonyId, FreightEvidence))
			|| !Check(TEXT("Delegate construction"), Colony->SetColonyDelegation(
				BodyName, ColonyId, ECosmDelegationDomain::Construction, true, Error))
			|| !Check(TEXT("Delegate freight"), Colony->SetColonyDelegation(
				BodyName, ColonyId, ECosmDelegationDomain::Freight, true, Error)))
		{
			return true;
		}

		FCosmTileState* Source = Colony->GetTileState(Planet, HomeTile.CellIndex);
		if (!TestNotNull(TEXT("The founding district has an inventory"), Source))
		{
			return true;
		}
		Source->Inventory.Add(Metal, 60.0);
		FGuid LaneId;
		FGuid BatchId;
		const FGuid HoldId = FGuid::NewGuid();
		ECosmBlockReason BlockReason = ECosmBlockReason::None;
		if (!Check(TEXT("Create the remote Metal lane"), Colony->CreateFreightLane(
			Planet, HomeTile, RemoteTile, Metal, 20.0, 10.0, 10.0, 15.0, LaneId, Error))
			|| !Check(TEXT("Hold Metal for construction"), Colony->ReserveStock(
				Planet, HomeTile.CellIndex, HoldId, TEXT("Construction"), { { Metal, 10.0 } }, Error))
			|| !Check(TEXT("Dispatch the manual freight batch"), Colony->DispatchFreightBatch(
				BodyName, LaneId, true, BatchId, BlockReason, Error)))
		{
			return true;
		}

		const FString Slot = TEXT("CosmGovernance_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		ON_SCOPE_EXIT { Save->DeleteSlot(Slot); };
		if (!Check(TEXT("Save the world with freight in transit"), Save->SaveSlot(Slot, Error)))
		{
			return true;
		}
		Colony->ClearColonyState();
		if (!Check(TEXT("Load the saved governance state"), Save->LoadSlot(Slot, Error)))
		{
			return true;
		}

		const FCosmBodyColonyState* Body = Colony->FindBodyState(BodyName);
		const FCosmColony* Restored = Colony->FindColony(Planet, ColonyId);
		const FCosmTileState* District = Colony->GetTileState(Planet, HomeTile.CellIndex);
		if (!TestNotNull(TEXT("Restored body colony state"), Body) || !TestNotNull(TEXT("Restored colony"), Restored)
			|| !TestNotNull(TEXT("Restored founding district"), District))
		{
			return true;
		}
		TestTrue(TEXT("Mining designation survives"), Restored->Designation == ECosmColonyDesignation::MiningOutpost);
		TestTrue(TEXT("Extraction specialization survives"), District->Specialization == ECosmDistrictSpecialization::Extraction);
		TestEqual(TEXT("Resident population survives"), Restored->Population.ResidentPop, 4);
		TestEqual(TEXT("Employable population survives"), Restored->Population.EmployablePop, 4);
		TestTrue(TEXT("Construction delegation survives"), Restored->bDelegateConstruction);
		TestTrue(TEXT("Freight delegation survives"), Restored->bDelegateFreight);
		auto HasReceipt = [&](ECosmDelegationDomain Domain, const FGuid& Evidence)
		{
			return Body->VerificationReceipts.ContainsByPredicate([&](const FCosmDelegationReceipt& Receipt)
			{
				return Receipt.Domain == Domain && Receipt.ScopeKey == ColonyId && Receipt.EvidenceId == Evidence;
			});
		};
		TestTrue(TEXT("Construction verification evidence survives"), HasReceipt(ECosmDelegationDomain::Construction, ConstructionEvidence));
		TestTrue(TEXT("Freight verification evidence survives"), HasReceipt(ECosmDelegationDomain::Freight, FreightEvidence));

		if (const FCosmBuildingPolicy* Policy = Body->BuildingPolicies.Find(MineId))
		{
			TestEqual(TEXT("Mine method survives"), Policy->ProductionMethodId, Method);
			TestEqual(TEXT("Job priority survives"), Policy->Priority, 5);
			TestEqual(TEXT("Worker lock survives"), Policy->LockedWorkers, 2);
			TestEqual(TEXT("Worker cap survives"), Policy->MaxWorkersCap, 3);
		}
		else
		{
			AddError(TEXT("Mine job and production policy were lost"));
		}
		TestEqual(TEXT("District reserve floor survives"), District->LocalReserveFloors.FindRef(Metal), 15.0);
		TestEqual(TEXT("Held Metal balance survives"), Colony->GetTileHeldStock(BodyName, HomeTile, Metal), 10.0);
		TestEqual(TEXT("Available Metal stays net of freight and holds"),
			Colony->GetTileAvailableStock(BodyName, HomeTile, Metal), 30.0);
		TestTrue(TEXT("The held reservation ID survives"), Body->Reservations.ContainsByPredicate(
			[&HoldId](const FCosmStockReservation& Reservation)
			{
				return Reservation.RequestId == HoldId && Reservation.State == ECosmReservationState::Held;
			}));
		TestTrue(TEXT("The remote freight lane survives"), Body->FreightLanes.ContainsByPredicate(
			[&](const FCosmFreightLane& Lane)
			{
				return Lane.LaneId == LaneId && Lane.From == HomeTile && Lane.To == RemoteTile
					&& Lane.ResourceId == Metal && Lane.LatencySec == 10.0;
			}));
		TestTrue(TEXT("The manual freight batch is still in transit"), Body->FreightBatches.ContainsByPredicate(
			[&](const FCosmFreightBatch& Batch)
			{
				return Batch.BatchId == BatchId && Batch.LaneId == LaneId && Batch.bManual
					&& Batch.Amount == 20.0 && Batch.ArriveEconomySec > Body->EconomyTimeSec;
			}));

		FCosmColonyDashboardView View;
		if (TestTrue(TEXT("Build the dashboard from the restored world"),
			Colony->GetColonyDashboardView(Planet, HomeTile.CellIndex, View)))
		{
			TestEqual(TEXT("The dashboard selects the restored colony"), View.SelectedColonyId, ColonyId);
			TestTrue(TEXT("The dashboard shows the restored designation and specialization"),
				View.Designation == ECosmColonyDesignation::MiningOutpost
				&& View.DistrictSpecialization == ECosmDistrictSpecialization::Extraction);
			TestEqual(TEXT("The dashboard shows the restored housing"), View.HousingCapacity, 16);
			TestEqual(TEXT("The dashboard shows the restored population"), View.Population.ResidentPop, 4);
			TestTrue(TEXT("The dashboard shows verified and enabled delegations"),
				View.bConstructionVerified && View.bConstructionDelegated
				&& View.bFreightVerified && View.bFreightDelegated);
			TestEqual(TEXT("All three buildings appear on the dashboard"), View.DistrictBuildings.Num(), 3);
			TestTrue(TEXT("The dashboard shows the restored mine method and lock"), View.DistrictBuildings.ContainsByPredicate(
				[&](const FCosmBuildingStatusView& Building)
				{
					return Building.BuildingId == MineId && Building.ActiveMethodId == Method
						&& Building.LockedWorkers == 2 && Building.MaxWorkersCap == 3;
				}));
			TestTrue(TEXT("The dashboard shows the held Metal"), View.ResourceFlows.ContainsByPredicate(
				[&Metal](const FCosmResourceFlowView& Flow) { return Flow.ResourceId == Metal && Flow.Held == 10.0; }));
			TestTrue(TEXT("The dashboard shows freight in transit"), View.FreightLanes.ContainsByPredicate(
				[&LaneId](const FCosmFreightLaneView& Lane) { return Lane.LaneId == LaneId && Lane.InTransitAmount == 20.0; }));
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineColonyEndToEndWiring,
	"CosmFoundry.Baseline.ColonyEndToEndWiring", GameplayFlags)

bool FCosmBaselineColonyEndToEndWiring::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("verifying manual construction, projecting delegated buildings and delivering freight"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		UCosmBuildManager* Build = World.GetSubsystem<UCosmBuildManager>();
		UCosmColonySubsystem* Colony = World.GetSubsystem<UCosmColonySubsystem>();
		UCosmPlanetSceneSubsystem* PlanetScene = World.GetSubsystem<UCosmPlanetSceneSubsystem>();
		const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		const UCosmContentCatalog* Content = UCosmContentCatalog::Get(Controller);
		ACosmPlanetActor* Planet = Colony ? Colony->FindPlanet(Home.Handle) : nullptr;
		const UCosmHexGrid* Grid = Planet ? Colony->GetGrid(Planet) : nullptr;
		if (!TestNotNull(TEXT("Build manager"), Build) || !TestNotNull(TEXT("Planet scene"), PlanetScene)
			|| !TestNotNull(TEXT("Origin subsystem"), Origin) || !TestNotNull(TEXT("Content catalog"), Content)
			|| !TestNotNull(TEXT("Home planet district grid"), Grid))
		{
			return true;
		}

		FVector LandWorldCm;
		FVector LandNormal;
		FCosmSurfaceSample Surface;
		FCosmTileId HomeTile;
		if (!TestTrue(TEXT("Find a dry land point"), FindLandPoint(*this, World, Home, LandWorldCm, LandNormal))
			|| !TestTrue(TEXT("Resolve the construction site on the home body"),
				UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(World, LandWorldCm, Surface)
					&& Surface.Body == Home.Handle
					// The colony grid is planet-local; the sample is universe-relative.
					&& Colony->GetTileIdAtDir(Planet, Planet->GetActorQuat().UnrotateVector(Surface.BodyRelativeM), HomeTile)))
		{
			return true;
		}
		// Keep the sample body-fixed: the ground turns, so the world-space point
		// captured here is only valid for this instant.
		const FQuat LandSampleSpin = Planet->GetActorQuat();
		const FVector LandFixedRelM = LandSampleSpin.UnrotateVector(Surface.BodyRelativeM);
		const FVector LandFixedNormal = LandSampleSpin.UnrotateVector(LandNormal);

		const UBuildingDefinition* Habitat = Content->ResolveBuilding(TEXT("Habitat"));
		const UBuildingDefinition* Mine = Content->ResolveBuilding(TEXT("MetalMine"));
		UBuildingDefinition* Solar = Content->ResolveBuilding(TEXT("Solar"));
		if (!TestNotNull(TEXT("Stock Habitat"), Habitat) || !TestNotNull(TEXT("Stock MetalMine"), Mine)
			|| !TestNotNull(TEXT("Stock Solar"), Solar))
		{
			return true;
		}

		FString Error;
		auto Check = [this, &Error](const TCHAR* Description, bool bSucceeded)
		{
			return TestTrue(bSucceeded || Error.IsEmpty() ? FString(Description)
				: FString::Printf(TEXT("%s (%s)"), Description, *Error), bSucceeded);
		};
		const FName BodyName = Colony->GetBodyName(Planet);
		const FName Metal = TEXT("Metal");
		FName ColonyId;
		const FGuid HabitatId = FGuid::NewGuid();
		if (!Check(TEXT("Found a colony with a Habitat"), Colony->SubmitBuildingPlacement(
			Planet, HomeTile.CellIndex, HabitatId, *Habitat, ColonyId, Error)))
		{
			return true;
		}
		Colony->RegisterBuildingRecord(BodyName, HomeTile, HabitatId, *Habitat);
		FCosmTileState* HomeDistrict = Colony->GetTileState(Planet, HomeTile.CellIndex);
		if (!TestNotNull(TEXT("Founding district state"), HomeDistrict))
		{
			return true;
		}
		HomeDistrict->Inventory.Add(Metal, 400.0);
		HomeDistrict->Inventory.Add(TEXT("Power"), 100.0);

		const FGuid MineId = FGuid::NewGuid();
		FName MineColonyId;
		if (!Check(TEXT("Set up a MetalMine"), Colony->SubmitBuildingPlacement(
			Planet, HomeTile.CellIndex, MineId, *Mine, MineColonyId, Error)))
		{
			return true;
		}
		Colony->RegisterBuildingRecord(BodyName, HomeTile, MineId, *Mine);
		if (!Check(TEXT("Set a crew of four"), Colony->SetColonyPopulation(BodyName, ColonyId, 4, 4, Error))
			|| !Check(TEXT("Pick the mining designation"), Colony->SetColonyDesignation(
				BodyName, ColonyId, ECosmColonyDesignation::MiningOutpost, Error)))
		{
			return true;
		}
		TestFalse(TEXT("Construction starts unverified after fixture placement"),
			Colony->IsDelegationVerified(BodyName, ECosmDelegationDomain::Construction, ColonyId));

		FHitResult Hit;
		Hit.bBlockingHit = true;
		// The hit was sampled earlier in this step; a spinning body has moved the
		// ground since. Re-derive the world point from the body-fixed sample so
		// the placement lands on the same terrain it was validated against.
		{
			const FQuat SpinNow = Planet->GetActorQuat();
			LandWorldCm = Origin->ToWorldCm(Home.UniPosM + SpinNow.RotateVector(LandFixedRelM));
			LandNormal = SpinNow.RotateVector(LandFixedNormal);
			// The surface sample has to describe the same ground the hit is on.
			UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(World, LandWorldCm, Surface);
		}
		Hit.ImpactPoint = LandWorldCm;
		Hit.ImpactNormal = LandNormal;
		Build->BeginPlaceMode(Solar);
		Build->UpdateGhostPlacement(Hit, Surface);
		const bool bPlacedSolar = Build->ConfirmPlacement();
		Build->CancelPlaceMode();
		if (!TestTrue(TEXT("Confirm a manual Solar placement through the build manager"), bPlacedSolar)
			|| !TestTrue(TEXT("Manual Solar placement verifies construction"),
				Colony->IsDelegationVerified(BodyName, ECosmDelegationDomain::Construction, ColonyId))
			|| !Check(TEXT("Enable verified construction delegation"), Colony->SetColonyDelegation(
				BodyName, ColonyId, ECosmDelegationDomain::Construction, true, Error)))
		{
			return true;
		}

		const int32 BuildingsBeforeProjection = Build->GetBuildingCount();
		Colony->SimulateEconomy(12.0);
		HomeDistrict = Colony->GetTileState(Planet, HomeTile.CellIndex);
		if (!TestTrue(TEXT("Delegation creates a logical building in the founding district"),
			HomeDistrict && !HomeDistrict->DelegatedBuildingDefinitions.IsEmpty()))
		{
			return true;
		}
		TestEqual(TEXT("Delegated buildings wait for scene sync"), Build->GetBuildingCount(), BuildingsBeforeProjection);
		PlanetScene->SyncNow();
		const int32 ExpectedBuildingCount = BuildingsBeforeProjection + HomeDistrict->DelegatedBuildingDefinitions.Num();
		TestEqual(TEXT("Scene sync creates one actor per delegated building"), Build->GetBuildingCount(), ExpectedBuildingCount);
		for (const TPair<FGuid, FName>& Building : HomeDistrict->DelegatedBuildingDefinitions)
		{
			const TObjectPtr<ACosmConstructionSite>* Site = Build->GetPlacedBuildings().FindByPredicate(
				[&Building](const TObjectPtr<ACosmConstructionSite>& Candidate)
				{
					return IsValid(Candidate.Get()) && Candidate->GetPersistentId() == Building.Key;
				});
			if (TestNotNull(TEXT("Find the 3D site by its delegated building ID"), Site))
			{
				const ACosmConstructionSite& Projected = *Site->Get();
				const FVector& AnchorM = Projected.GetAnchorPositionM();
				TestTrue(TEXT("The 3D site is active and anchored to its district and body"),
					Projected.State == EConstructionState::Active && Projected.GetAnchorBody() == Home.Handle
					&& Projected.GetTileId() == HomeTile);
				TestTrue(TEXT("The anchor lies on the sampled terrain"), FMath::IsNearlyEqual(AnchorM.Size(),
					Planet->GetRadiusMeters() + Planet->GetHeightAtDirMeters(AnchorM.GetSafeNormal()), 0.02));
				// The anchor is body-fixed; the body's pose carries it into the
				// universe, so the planet's spin belongs in the expected value.
				const FVector AnchorUniM = Home.UniPosM + Planet->GetActorQuat().RotateVector(AnchorM);
				TestTrue(TEXT("The actor transform matches the body-relative anchor"),
					(Origin->ToUniverseM(Projected.GetActorLocation()) - AnchorUniM).Size() <= 0.02);
			}
		}
		PlanetScene->SyncNow();
		TestEqual(TEXT("Repeated scene sync keeps the existing actors"), Build->GetBuildingCount(), ExpectedBuildingCount);
		if (!Check(TEXT("Pause construction for the freight leg"), Colony->SetColonyDelegation(
			BodyName, ColonyId, ECosmDelegationDomain::Construction, false, Error)))
		{
			return true;
		}
		PlanetScene->SyncNow();
		TestEqual(TEXT("A later colony revision does not duplicate projected actors"),
			Build->GetBuildingCount(), ExpectedBuildingCount);

		const int32 NeighborCell = Grid->GetNeighbor(HomeTile.CellIndex, 0);
		TSet<int32> LocalCells;
		LocalCells.Add(HomeTile.CellIndex);
		for (int32 Slot = 0; Slot < Grid->GetNeighborCount(HomeTile.CellIndex); ++Slot)
		{
			LocalCells.Add(Grid->GetNeighbor(HomeTile.CellIndex, Slot));
		}
		FCosmTileId RemoteTile{ HomeTile.Frequency, INDEX_NONE };
		for (int32 Slot = 0; Slot < Grid->GetNeighborCount(NeighborCell); ++Slot)
		{
			const int32 Candidate = Grid->GetNeighbor(NeighborCell, Slot);
			if (Candidate != INDEX_NONE && !LocalCells.Contains(Candidate))
			{
				RemoteTile.CellIndex = Candidate;
				break;
			}
		}
		FGuid LaneId;
		if (!TestTrue(TEXT("Find a district beyond the first neighbor"), RemoteTile.IsValid())
			|| !Check(TEXT("Claim the neighboring district"), Colony->ClaimTile(Planet, NeighborCell, ColonyId, Error))
			|| !Check(TEXT("Claim the remote district"), Colony->ClaimTile(Planet, RemoteTile.CellIndex, ColonyId, Error))
			|| !Check(TEXT("Keep delivered freight in the remote district"), Colony->SetDistrictReserveFloor(
				Planet, RemoteTile.CellIndex, Metal, 20.0, Error))
			|| !Check(TEXT("Create a remote Metal freight lane"), Colony->CreateFreightLane(
				Planet, HomeTile, RemoteTile, Metal, 20.0, 10.0, 10.0, 15.0, LaneId, Error)))
		{
			return true;
		}
		TestFalse(TEXT("Lane auto-dispatch is locked before manual delivery"),
			Colony->SetFreightLaneAuto(BodyName, LaneId, true, Error));
		FGuid BatchId;
		ECosmBlockReason BlockReason = ECosmBlockReason::None;
		if (!Check(TEXT("Dispatch manual Metal freight"),
			Colony->DispatchFreightBatch(BodyName, LaneId, true, BatchId, BlockReason, Error)))
		{
			return true;
		}
		TestFalse(TEXT("A batch in flight does not verify freight"),
			Colony->IsDelegationVerified(BodyName, ECosmDelegationDomain::Freight, ColonyId));
		Colony->SimulateEconomy(12.0);
		TestTrue(TEXT("The remote district receives the manual cargo"),
			Colony->GetTileAvailableStock(BodyName, RemoteTile, Metal) >= 20.0);
		const FCosmBodyColonyState* Body = Colony->FindBodyState(BodyName);
		TestTrue(TEXT("The Freight receipt identifies the delivered manual batch"),
			Body && Body->VerificationReceipts.ContainsByPredicate([&](const FCosmDelegationReceipt& Receipt)
			{
				return Receipt.Domain == ECosmDelegationDomain::Freight
					&& Receipt.ScopeKey == ColonyId && Receipt.EvidenceId == BatchId;
			}));
		if (!TestTrue(TEXT("Manual delivery verifies Freight delegation"),
			Colony->IsDelegationVerified(BodyName, ECosmDelegationDomain::Freight, ColonyId))
			|| !Check(TEXT("Manual delivery unlocks lane auto-dispatch"),
				Colony->SetFreightLaneAuto(BodyName, LaneId, true, Error)))
		{
			return true;
		}
		Colony->SimulateEconomy(UCosmColonySubsystem::FixedEconomyStepSec);
		TestTrue(TEXT("The verified lane dispatches a new automatic batch"),
			Body && Body->FreightBatches.ContainsByPredicate([&](const FCosmFreightBatch& Batch)
			{
				return Batch.LaneId == LaneId && Batch.BatchId != BatchId && !Batch.bManual;
			}));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
