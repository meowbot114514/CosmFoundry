#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Components/InputComponent.h"
#include "Cosm3DMapPawn.h"
#include "CosmBuildManager.h"
#include "CosmManeuverNode.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmSaveSubsystem.h"
#include "CosmSessionSubsystem.h"
#include "CosmSurfaceCharacter.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Slate/SceneViewport.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	constexpr EAutomationTestFlags GameplayFlags =
		EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
	constexpr double StepTimeoutSec = 60.0;
	const FName HomeBodyName(TEXT("Foundry-1"));

	UWorld* FindGameWorld()
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::Game && Context.World())
			{
				return Context.World();
			}
		}
		return nullptr;
	}

	// Each scenario travels to a fresh game world and polls real game ticks. All
	// waits use wall time so a stalled simulation fails with the step's name.
	class FGameplayScenario final : public IAutomationLatentCommand
	{
	public:
		explicit FGameplayScenario(FAutomationTestBase& InTest) : Test(InTest) {}

		void AddStep(const TCHAR* Description, TFunction<bool(ACosmPlayerController&)> Run)
		{
			Steps.Add({Description, MoveTemp(Run)});
		}

		bool Update() override
		{
			if (Test.HasAnyErrors() || StepIndex == Steps.Num())
			{
				return true;
			}
			const double Now = FPlatformTime::Seconds();
			if (Deadline == 0.0)
			{
				Deadline = Now + StepTimeoutSec;
			}
			UWorld* World = FindGameWorld();
			if (!bRequestedTravel && World && World->HasBegunPlay())
			{
				PreviousWorld = World;
				bRequestedTravel = true;
				if (UCosmSessionSubsystem* Session = World->GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>())
				{
					Session->bSurfaceMode = false;
					Session->Landing = FCosmLandingSite();
					Session->HandoffMode = ECosmHandoffMode::None;
					Session->SpaceTimeSec = 0.0;
				}
				UGameplayStatics::OpenLevel(World, FName(TEXT("/Engine/Maps/Entry")));
				return false;
			}

			ACosmPlayerController* Controller = World && World != PreviousWorld.Get() && World->HasBegunPlay()
				? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
			if (Controller && bRequestedTravel && !bStarted)
			{
				if (!Cast<AVessel>(Controller->GetPawn()))
				{
					Controller->CosmPossessVessel();
				}
				bStarted = Cast<AVessel>(Controller->GetPawn()) != nullptr;
			}
			if (Controller && bStarted && Steps[StepIndex].Run(*Controller))
			{
				++StepIndex;
				Deadline = Now + StepTimeoutSec;
				return Test.HasAnyErrors() || StepIndex == Steps.Num();
			}
			if (Now >= Deadline)
			{
				Test.AddError(FString::Printf(TEXT("Timed out waiting for %s"),
					bStarted ? *Steps[StepIndex].Description : TEXT("a fresh space world with a possessed vessel")));
				return true;
			}
			return Test.HasAnyErrors();
		}

	private:
		struct FStep
		{
			FString Description;
			TFunction<bool(ACosmPlayerController&)> Run;
		};

		FAutomationTestBase& Test;
		TArray<FStep> Steps;
		TWeakObjectPtr<UWorld> PreviousWorld;
		int32 StepIndex = 0;
		double Deadline = 0.0;
		bool bRequestedTravel = false;
		bool bStarted = false;
	};

	bool InvokeAction(FAutomationTestBase& Test, ACosmPlayerController& Controller, FName Name)
	{
		const UInputComponent* Input = Controller.InputComponent;
		if (Input)
		{
			for (int32 Index = 0; Index < Input->GetNumActionBindings(); ++Index)
			{
				const FInputActionBinding& Binding = Input->GetActionBinding(Index);
				if (Binding.GetActionName() == Name && Binding.KeyEvent == IE_Pressed && Binding.ActionDelegate.IsBound())
				{
					Binding.ActionDelegate.Execute(FKey());
					return true;
				}
			}
		}
		Test.AddError(FString::Printf(TEXT("Missing pressed action: %s"), *Name.ToString()));
		return false;
	}

	bool GetHomeBody(FAutomationTestBase& Test, UWorld& World, FCosmBodyInfo& OutBody)
	{
		TArray<FCosmBodyInfo> Bodies;
		World.GetSubsystem<UCosmOrbitSubsystem>()->GetAllBodies(Bodies);
		const FCosmBodyInfo* Home = Bodies.FindByPredicate([](const FCosmBodyInfo& Body) { return Body.Name == HomeBodyName; });
		if (Test.TestNotNull(TEXT("Foundry-1 is registered"), Home))
		{
			OutBody = *Home;
			return true;
		}
		return false;
	}

	TSharedPtr<SButton> FindSwitchControlButton(const TSharedRef<SWidget>& Widget)
	{
		if (Widget->GetType() == TEXT("SButton"))
		{
			const TSharedRef<SButton> Button = StaticCastSharedRef<SButton>(Widget);
			const TSharedRef<SWidget>& Content = Button->GetContent();
			if (Content->GetType() == TEXT("STextBlock")
				&& StaticCastSharedRef<STextBlock>(Content)->GetText().ToString() == TEXT("SWITCH CONTROL"))
			{
				return Button;
			}
		}
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SButton> Found = FindSwitchControlButton(Children->GetChildAt(Index)))
			{
				return Found;
			}
		}
		return nullptr;
	}

	struct FBurnStart
	{
		double FuelKg = 0.0;
		double IdleCheckTimeSec = 0.0;
	};

	void AddNodeBurnSteps(FAutomationTestBase& Test, FGameplayScenario& Scenario, bool bCancel)
	{
		const TSharedRef<FBurnStart> Start = MakeShared<FBurnStart>();
		Scenario.AddStep(TEXT("placing the vessel in a Foundry-1 parking orbit"), [](ACosmPlayerController& Controller)
		{
			Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
			return true;
		});
		Scenario.AddStep(TEXT("preparing a 20 m/s prograde node"), [&Test, Start](ACosmPlayerController& Controller)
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
			Test.TestTrue(TEXT("The test vessel has fuel"), Start->FuelKg > 0.0);

			// Set the initial clock and attitude near ignition. The execution itself
			// advances through the normal simulation and burns real propellant.
			UWorld* World = Controller.GetWorld();
			World->GetSubsystem<UCosmTimeSubsystem>()->SetUniverseTime(Node.NodeTimeSec - 1.0);
			World->GetSubsystem<UCosmOrbitSubsystem>()->UpdatePositionsNow();
			Vessel->SetActorRotation(FRotationMatrix::MakeFromZ(Node.DeltaVMps.GetSafeNormal()).Rotator());
			return true;
		});
		Scenario.AddStep(TEXT("executing the finite burn"), [](ACosmPlayerController& Controller)
		{
			Controller.CosmNodeExecute();
			return true;
		});
		Scenario.AddStep(TEXT("observing thrust and propellant consumption before the node clears"), [&Test, Start, bCancel](ACosmPlayerController& Controller)
		{
			AVessel* Vessel = CastChecked<AVessel>(Controller.GetPawn());
			FCosmManeuverNode Node;
			if (!Test.TestTrue(TEXT("Node stays queued until thrust is observed"), Controller.GetActiveManeuverNode(Node)))
			{
				return true;
			}
			if (Vessel->GetFuelKg() >= Start->FuelKg || Vessel->GetThrottle() <= 0.0)
			{
				return false;
			}
			if (bCancel)
			{
				Controller.CosmNodeClear();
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
	AddNodeBurnSteps(*this, *Scenario, false);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineCancelNodeBurn, "CosmFoundry.Baseline.CancelNodeBurn", GameplayFlags)
bool FCosmBaselineCancelNodeBurn::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	AddNodeBurnSteps(*this, *Scenario, true);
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
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRenderedMapVesselMenu, "CosmFoundry.Rendered.MapVesselMenu",
	GameplayFlags | EAutomationTestFlags::NonNullRHI)
bool FCosmRenderedMapVesselMenu::RunTest(const FString& Parameters)
{
	const TSharedRef<TWeakObjectPtr<AVessel>> Target = MakeShared<TWeakObjectPtr<AVessel>>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("opening the map in a two-vessel world"), [this, Target](ACosmPlayerController& Controller)
	{
		*Target = PrepareMapRoundTrip(*this, Controller);
		if (Target->IsValid())
		{
			InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		}
		return true;
	});
	Scenario->AddStep(TEXT("selecting the second vessel's projected marker in the real map"), [this, Target](ACosmPlayerController& Controller)
	{
		ACosm3DMapPawn* Map = Controller.GetMapPawn();
		UGameViewportClient* Client = GEngine->GameViewport;
		FSceneViewport* Viewport = Client ? Client->GetGameViewport() : nullptr;
		TSharedPtr<SViewport> Widget = Client ? Client->GetGameViewportWidget() : nullptr;
		if (!TestNotNull(TEXT("Game viewport is available"), Viewport)
			|| !TestTrue(TEXT("Slate viewport is available"), Widget.IsValid()))
		{
			return true;
		}
		if (Viewport->GetSizeXY() == FIntPoint::ZeroValue)
		{
			return false;
		}
		FVector2D Screen;
		if (!TestTrue(TEXT("Target ship projects onto the map"), Map && Target->IsValid()
			&& Map->ProjectUniverseToScreen(Target->Get()->GetUniversePosMeters(), Screen)))
		{
			return true;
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
		TestTrue(FString::Printf(TEXT("Viewport cursor is at the target (projected %s, cached %d,%d, mouse attached %d)"),
			*Screen.ToString(), Viewport->GetMouseX(), Viewport->GetMouseY(), FSlateApplication::Get().IsMouseAttached()),
			bHaveMouse && FVector2D::DistSquared(Screen, FVector2D(MouseX, MouseY)) < 4.0);
		if (!TestTrue(TEXT("Hit-testing selects the target ship"), Map->HitTestVesselMarkerAtScreen(&Controller) == Target->Get()))
		{
			return true;
		}
		InvokeAction(*this, Controller, TEXT("ConfirmPlacement"));
		return true;
	});
	Scenario->AddStep(TEXT("the map context menu to offer SWITCH CONTROL"), [this, Target](ACosmPlayerController& Controller)
	{
		TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow();
		TSharedPtr<SButton> Switch = Window ? FindSwitchControlButton(Window->GetContent()) : nullptr;
		if (!Switch)
		{
			return false;
		}
		Switch->SimulateClick();
		CheckVesselSwitch(*this, Controller, Target->Get());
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
		Build->BeginPlaceMode(Definition);
		FHitResult Hit;
		Hit.bBlockingHit = true;
		Hit.ImpactPoint = Origin->ToWorldCm(Home.UniPosM + FVector(Home.SurfaceRadiusM, 0.0, 0.0));
		Hit.ImpactNormal = FVector::UpVector;
		Build->UpdateGhostPlacement(Hit);
		TestFalse(TEXT("A steep placement surface cannot be confirmed"), Build->ConfirmPlacement());
		TestEqual(TEXT("Rejected placement creates no building"), Build->GetBuildingCount(), 0);
		Hit.ImpactNormal = FVector::ForwardVector;
		Build->UpdateGhostPlacement(Hit);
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
		TMap<FName, double> Produced;
		TMap<FName, double> Consumed;
		Controller.GetWorld()->GetSubsystem<UCosmBuildManager>()->GetNetworkFlows(Produced, Consumed);
		if (!Produced.Contains(TEXT("Power")))
		{
			return false;
		}
		TestEqual(TEXT("Active power production per second"), Produced.FindRef(TEXT("Power")), 2.0);
		TestEqual(TEXT("Active water consumption per second"), Consumed.FindRef(TEXT("Water")), 0.25);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBaselineLandingAndEva, "CosmFoundry.Baseline.LandingAndEva", GameplayFlags)
bool FCosmBaselineLandingAndEva::RunTest(const FString& Parameters)
{
	const TSharedRef<TWeakObjectPtr<AVessel>> Lander = MakeShared<TWeakObjectPtr<AVessel>>();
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
		Vessel->SetBodyRelativeState(Home.Handle, PadRelM + PadUp * (Vessel->GetGroundContactClearanceM() + 15.0), -PadUp * 3.0);
		Vessel->AlignToLaunchPad(PadUp, PadForward);
		return true;
	});
	Scenario->AddStep(TEXT("PQS touchdown and the shared-world EVA entry"), [this, Lander](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		const UCosmSessionSubsystem* Session = World.GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>();
		if (!Session->Landing.bValid)
		{
			return false;
		}
		TestTrue(TEXT("The landed vessel stays in the space world"), Controller.GetPawn() == Lander->Get() && !Controller.IsSurfaceWorld());
		TestEqual(TEXT("Landing site is on the home planet"), Session->Landing.PlanetName, HomeBodyName.ToString());
		InvokeAction(*this, Controller, TEXT("EnterSurfaceEva"));
		TestNotNull(TEXT("EVA possesses a surface character"), Cast<ACosmSurfaceCharacter>(Controller.GetPawn()));
		return true;
	});
	Scenario->AddStep(TEXT("boarding the original vessel after EVA"), [this, Lander](ACosmPlayerController& Controller)
	{
		InvokeAction(*this, Controller, TEXT("ReturnToSurveyPawn"));
		TestTrue(TEXT("Boarding returns to the original landed vessel"), Lander->IsValid() && Controller.GetPawn() == Lander->Get());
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

#endif
