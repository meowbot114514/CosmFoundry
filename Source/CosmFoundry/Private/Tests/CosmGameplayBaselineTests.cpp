#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Camera/CameraTypes.h"
#include "Components/InputComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Cosm3DMapPawn.h"
#include "CosmBuildManager.h"
#include "CosmColonyState.h"
#include "CosmColonySubsystem.h"
#include "CosmContentCatalog.h"
#include "CosmConstructionSite.h"
#include "CosmEvaCharacter.h"
#include "CosmFlightControlSubsystem.h"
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
#include "CosmSessionSubsystem.h"
#include "CosmSurfaceRocket.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselActor.h"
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
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Math/RandomStream.h"
#include "Serialization/JsonSerializer.h"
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

	// Poll real game ticks, normally after creating a fresh space world. Restart
	// tests keep the launch arguments and observe the game's own world selection.
	class FGameplayScenario final : public IAutomationLatentCommand
	{
	public:
		explicit FGameplayScenario(FAutomationTestBase& InTest, bool bOpenFreshSpace = true)
			: Test(InTest), bRequestedTravel(!bOpenFreshSpace), bStarted(!bOpenFreshSpace) {}

		void AddStep(const TCHAR* Description, TFunction<bool(ACosmPlayerController&)> Run, double TimeoutSec = StepTimeoutSec)
		{
			Steps.Add({Description, MoveTemp(Run), TimeoutSec});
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
				Deadline = Now + Steps[StepIndex].TimeoutSec;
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
					Session->FlightHandoff = FCosmFlightHandoff{};
					Session->HandoffCraft = nullptr;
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
				Deadline = 0.0;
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
			double TimeoutSec;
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

	bool HasVisibleHull(const AVessel& Vessel)
	{
		TInlineComponentArray<UStaticMeshComponent*> Meshes(&Vessel);
		return !Vessel.IsHidden() && Meshes.ContainsByPredicate([&Vessel](const UStaticMeshComponent* Mesh)
		{
			return Mesh != Vessel.BodyMesh && Mesh->GetStaticMesh() && Mesh->IsVisible();
		});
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
				OutNormal = Dir;
				OutWorldCm = Origin->ToWorldCm(
					Home.UniPosM + Dir * (Definition->RadiusMeters + HeightM));
				return true;
			}
		}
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
		double UserThrottleTimeSec = 0.0;
		double IdleCheckTimeSec = 0.0;
	};

	enum class EBurnCheck { Auto, Cancel, Manual };

	void AddNodeBurnSteps(FAutomationTestBase& Test, FGameplayScenario& Scenario, EBurnCheck Check)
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
			Start->UserThrottleTimeSec = Node.NodeTimeSec + 0.3;
			Test.TestTrue(TEXT("The test vessel has fuel"), Start->FuelKg > 0.0);

			// Set the initial clock and attitude near ignition. The execution itself
			// advances through the normal simulation and burns real propellant.
			UWorld* World = Controller.GetWorld();
			World->GetSubsystem<UCosmTimeSubsystem>()->SetUniverseTime(Node.NodeTimeSec - 1.0);
			World->GetSubsystem<UCosmOrbitSubsystem>()->UpdatePositionsNow();
			Vessel->SetActorRotation(FRotationMatrix::MakeFromZ(Node.DeltaVMps.GetSafeNormal()).Rotator());
			return true;
		});
		Scenario.AddStep(TEXT("executing the finite burn"), [Check](ACosmPlayerController& Controller)
		{
			if (Check == EBurnCheck::Manual)
			{
				Controller.CosmNodeManualBurn();
			}
			else
			{
				Controller.CosmNodeExecute();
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
		TestEqual(TEXT("Default full rocket uses the wet assembly centre"), Vessel->CenterOfMassLocalM.Z, 10.495849, 1.0e-5);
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
		Vessel->CutThrottle();
		const double UpperStageFuelKg = Vessel->GetStageFuelKgArray().IsValidIndex(1) ? Vessel->GetStageFuelKgArray()[1] : 0.0;
		Controller.CosmStage();
		TestEqual(TEXT("The launched craft can separate its first stage"), Vessel->GetCurrentStage(), 1);
		TestEqual(TEXT("Staging computes a new wet centre for the surviving stack"),
			Vessel->CenterOfMassLocalM.Z, 18.213983, 1.0e-5);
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
			TestTrue(TEXT("The active site follows its body in the same ephemeris and origin"),
				(Origin->ToUniverseM(Site->GetActorLocation()) - Home.UniPosM).Equals(Site->GetAnchorPositionM(), 0.02));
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
		Vessel->SetBodyRelativeState(Home.Handle, PadRelM + PadUp * (Vessel->GetGroundContactClearanceM() + 15.0), -PadUp * 3.0);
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
			&& Controller.GetPawn() == Lander->Get() && !Controller.IsSurfaceWorld()))
		{
			return true;
		}
		TestEqual(TEXT("Landing site is on the home planet"), Session->Landing.PlanetName, HomeBodyName.ToString());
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
			*StartRelM = Origin->ToUniverseM(Exterior->Get()->GetActorLocation()) - Home.UniPosM;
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
		if (FVector::VectorPlaneProject(RelM - *StartRelM, StartRelM->GetSafeNormal()).Size() < 1.0)
		{
			return false;
		}
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
		FCosmSurfaceSample Surface;
		const ACosmPlanetActor* Planet = Exterior->Get()->GetSurfacePlanet();
		if (TestTrue(TEXT("The planet provides ground at the character's position"),
			Planet && Planet->SampleSurface(Home.Handle, Home.UniverseTimeSec, RelM, Surface)))
		{
			const double ClearanceM = RelM.Size() - Surface.DatumRadiusM - Surface.GetSurfaceHeightM();
			TestTrue(TEXT("The character walks at standing height above PQS"), FMath::IsNearlyEqual(ClearanceM, 0.9, 0.05));
		}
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
		const double ClearanceM = Surface.BodyRelativeM.Size() - Surface.DatumRadiusM - Surface.GetSurfaceHeightM();
		if (ClearanceM < 1.1)
		{
			return false;
		}
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Released, 0.0f));
		return true;
	});
	Scenario->AddStep(TEXT("boarding the original vessel after EVA"), [this, Lander, Exterior](ACosmPlayerController& Controller)
	{
		InvokeAction(*this, Controller, TEXT("ReturnToSurveyPawn"));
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
		TestTrue(TEXT("Home periapsis at the stock epoch"), Home.UniPosM.Equals(FVector(247500000.0, 0.0, 0.0), 0.01));
		TestEqual(TEXT("Home orbital speed at the stock epoch"), Home.UniVelMps.Size(), 12370.542, 0.01);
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
		TestTrue(TEXT("The full tank carries its wet mass"),
			Vessel->GetPartMassStates().ContainsByPredicate([](const FCosmPartMassState& Part)
			{
				return Part.DefinitionIndex == 1 && Part.FuelKg == 1800.0 && Part.MassKg == 1950.0;
			}));
		TestTrue(TEXT("Full-fuel centre follows the three-part mass distribution"),
			Vessel->CenterOfMassLocalM.Equals(FVector(0.044554, 0.0, 2.918812), 1.0e-5));

		Vessel->RestoreStageFuelState(0, {900.0});
		TestTrue(TEXT("Restoring half fuel moves the centre toward the dry parts"),
			Vessel->CenterOfMassLocalM.Equals(FVector(0.063380, 0.0, 3.095775), 1.0e-5));
		Vessel->RestoreStageFuelState(0, {0.0});
		TestTrue(TEXT("Empty fuel state uses the dry distribution"),
			Vessel->CenterOfMassLocalM.Equals(FVector(0.109756, 0.0, 3.531707), 1.0e-5));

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
		TestTrue(TEXT("Only the attached tank supplies fuel"), Tank && Vessel->GetFuelKg() < 1800.0
			&& FMath::IsNearlyEqual(Tank->FuelKg, Vessel->GetFuelKg()));
		TestEqual(TEXT("The offset engine produces the expected lateral moment"),
			Vessel->GetThrustTorqueLocalNm().Y / Vessel->GetThrottle(), -56435.64, 20.0);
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
	const TSharedRef<TWeakObjectPtr<UWorld>> SurfaceWorld = MakeShared<TWeakObjectPtr<UWorld>>();
	const TSharedRef<FGuid> VesselId = MakeShared<FGuid>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("requesting a body-relative entry into the separate surface world"), [this, VesselId](ACosmPlayerController& Controller)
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
		Controller.CosmEntry();
		return true;
	});
	Scenario->AddStep(TEXT("checking the entry rocket's restored pose, velocity and fuel"), [this, SurfaceWorld, VesselId](ACosmPlayerController& Controller)
	{
		if (!Controller.IsSurfaceWorld())
		{
			return false;
		}
		ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(Controller.GetPawn());
		TActorIterator<ACosmLocalMapActor> Maps(Controller.GetWorld());
		if (!Rocket || !Maps)
		{
			return false;
		}
		*SurfaceWorld = Controller.GetWorld();
		const UCosmSessionSubsystem* Session = Controller.GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>();
		const FCosmFlightHandoff& Snapshot = Session->FlightHandoff;
		const ACosmLocalMapActor* Map = *Maps;
		const FVector BodyPosition = Map->ToBodyPositionM(Rocket->GetTilePositionM());
		const FVector BodyVelocity = Map->ToBodyVector(Rocket->GetTileVelocityMps());
		const FQuat TileAttitude = Map->GetActorQuat().Inverse() * Rocket->GetActorQuat();
		TestTrue(TEXT("Entry consumed the Foundry-1 snapshot at its epoch"),
			Snapshot.Mode == ECosmHandoffMode::None && Snapshot.BodyName == HomeBodyName && Rocket->IsEntrySpawn());
		TestEqual(TEXT("Entry snapshot epoch"), Snapshot.EpochSec, 42.0, 0.001);
		TestTrue(TEXT("Entry retains the vessel instance ID"), VesselId->IsValid() && Rocket->GetPersistentId() == *VesselId);
		TestTrue(TEXT("Entry position survives the change to a local tile"), BodyPosition.Equals(Snapshot.BodyPositionM, 3.0));
		TestTrue(TEXT("Entry preserves lateral and vertical velocity"), BodyVelocity.Equals(Snapshot.BodyVelocityMps, 1.0));
		TestTrue(TEXT("Entry preserves the rocket's attitude"),
			Map->ToBodyVector(TileAttitude.GetAxisX()).Equals(Snapshot.BodyAttitude.GetAxisX(), 0.001)
			&& Map->ToBodyVector(TileAttitude.GetAxisZ()).Equals(Snapshot.BodyAttitude.GetAxisZ(), 0.001));
		TestEqual(TEXT("Entry preserves the current stage"), Rocket->GetCurrentStage(), 1);
		TestEqual(TEXT("Entry preserves remaining fuel"), Rocket->GetFuelKg(), 121.0, 0.001);
		return true;
	});
	Scenario->AddStep(TEXT("letting the entry rocket touch down, then exercising the 100 km launch handoff"), [this](ACosmPlayerController& Controller)
	{
		ACosmSurfaceRocket* Rocket = CastChecked<ACosmSurfaceRocket>(Controller.GetPawn());
		if (Rocket->IsEntrySpawn() || !Rocket->IsOnPad())
		{
			return false;
		}
		InvokeAction(*this, Controller, TEXT("BoardRocket"));
		TestTrue(TEXT("The isolated flight scenario cannot switch to the old tile EVA pawn"), Controller.GetPawn() == Rocket);
		TestFalse(TEXT("The isolated flight scenario has no EVA pawn"), static_cast<bool>(TActorIterator<ACosmEvaCharacter>(Controller.GetWorld())));
		Rocket->SetTestAltitude(100000.0);
		return true;
	});
	Scenario->AddStep(TEXT("checking the inherited vessel in the reloaded space world"), [this, SurfaceWorld, VesselId](ACosmPlayerController& Controller)
	{
		if (Controller.IsSurfaceWorld() || Controller.GetWorld() == SurfaceWorld->Get())
		{
			return false;
		}
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		if (!Vessel)
		{
			return false;
		}
		const FCosmFlightHandoff& Snapshot = Controller.GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>()->FlightHandoff;
		FCosmBodyInfo Home;
		FVector Position, Velocity;
		if (GetHomeBody(*this, *Controller.GetWorld(), Home)
			&& TestTrue(TEXT("Space restores the launch vessel in the home body's frame"), Vessel->GetBodyRelativeState(Home.Handle, Position, Velocity)))
		{
			TestTrue(TEXT("Space consumed the launch handoff from the same body"),
				Snapshot.Mode == ECosmHandoffMode::None && Snapshot.BodyName == Home.Name);
			TestTrue(TEXT("Space restores the same vessel instance ID"), Vessel->GetPersistentId() == *VesselId);
			TestTrue(TEXT("Launch position agrees with the snapshot plus one tick of motion"), Position.Equals(Snapshot.BodyPositionM, 60.0));
			TestTrue(TEXT("Launch retains the local rocket's velocity"), Velocity.Equals(Snapshot.BodyVelocityMps, 1.0));
			TestTrue(TEXT("Launch retains the local rocket's attitude"), Vessel->GetActorQuat().Equals(Snapshot.BodyAttitude, 0.001));
			TestEqual(TEXT("Launch restores the stage"), Vessel->GetCurrentStage(), 1);
			TestEqual(TEXT("Launch restores the fuel"), Vessel->GetFuelKg(), 121.0, 0.001);
		}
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSaveSurfaceFlight, "CosmFoundry.Persistence.SaveSurfaceFlight", GameplayFlags)
bool FCosmSaveSurfaceFlight::RunTest(const FString& Parameters)
{
	FString Slot;
	if (!TestTrue(TEXT("A new slot is named with -CosmRoundTripSlot"), FParse::Value(FCommandLine::Get(), TEXT("CosmRoundTripSlot="), Slot)))
	{
		return false;
	}
	FGameplayScenario* Scenario = new FGameplayScenario(*this, false);
	Scenario->AddStep(TEXT("boarding and launching the independent surface rocket"), [this](ACosmPlayerController& Controller)
	{
		if (!TestTrue(TEXT("The first process starts with -CosmSurface"), Controller.IsSurfaceWorld()))
		{
			return true;
		}
		Controller.CosmRocket();
		if (Cast<ACosmSurfaceRocket>(Controller.GetPawn()))
		{
			Controller.CosmLaunch();
			return true;
		}
		return false;
	});
	Scenario->AddStep(TEXT("liftoff before applying a pitch input"), [](ACosmPlayerController& Controller)
	{
		const ACosmSurfaceRocket* Rocket = CastChecked<ACosmSurfaceRocket>(Controller.GetPawn());
		if (Rocket->GetAGLM() < 8.0)
		{
			return false;
		}
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Pressed, 1.0f));
		return true;
	});
	Scenario->AddStep(TEXT("a small pitch change before releasing the input"), [this](ACosmPlayerController& Controller)
	{
		const ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(Controller.GetPawn());
		if (!TestTrue(TEXT("Pitch input moves the surface rocket before it climbs past 1 km"), Rocket && Rocket->GetAGLM() < 1000.0))
		{
			return true;
		}
		FCosmSurfaceRocketState Live;
		Rocket->CaptureSaveState(Live);
		if (Live.ThrustPitchDeg < 6.0)
		{
			return false;
		}
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Released, 0.0f));
		return true;
	});
	Scenario->AddStep(TEXT("saving under thrust after real liftoff"), [this, Slot](ACosmPlayerController& Controller)
	{
		ACosmSurfaceRocket* Rocket = CastChecked<ACosmSurfaceRocket>(Controller.GetPawn());
		if (Rocket->GetAGLM() < 40.0)
		{
			return false;
		}
		Controller.CosmSaveSlot(Slot);
		const UCosmSaveGame* DiskSave = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
		if (TestNotNull(TEXT("The gameplay save entry writes the slot"), DiskSave))
		{
			const FCosmSurfaceRocketState& Saved = DiskSave->SurfaceRocket;
			TestTrue(TEXT("The airborne rocket's identity and control are saved"),
				Saved.PersistentId == Rocket->GetPersistentId() && Saved.bControlled && !Saved.bOnPad);
			TestTrue(TEXT("The flight snapshot records powered climb and steering in the saved tile"),
				Saved.VelocityMps.Z > 1.0 && Saved.ThrustPitchDeg > 1.0 && Saved.Throttle > 0.9);
			TestTrue(TEXT("The in-flight save contains the design and the exact remaining stage fuel"),
				!Saved.Parts.IsEmpty() && Saved.StageFuelKg == Rocket->GetStageFuelKgArray());
		}
		return true;
	});
	Scenario->AddStep(TEXT("rejecting surface saves that reference a missing planet"), [this, Slot](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		UCosmSaveSubsystem* Save = World->GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
		APawn* Rocket = Controller.GetPawn();
		const double EpochSec = Time->GetUniverseTime();
		UCosmSaveGame* Invalid = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
		if (!TestNotNull(TEXT("Read the valid flight snapshot before corrupting a copy"), Invalid))
		{
			return true;
		}

		const FString InvalidSlot = TEXT("InvalidSurfacePlanet-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		ON_SCOPE_EXIT { UGameplayStatics::DeleteGameInSlot(InvalidSlot, 0); };
		const FString SavedPlanetName = Invalid->Session.Landing.PlanetName;
		for (const bool bHasMissingBodyId : { false, true })
		{
			Invalid->Session.Landing.PlanetName = bHasMissingBodyId ? SavedPlanetName : TEXT("Missing-1");
			Invalid->Session.FlightHandoff.BodyName = bHasMissingBodyId ? FName(TEXT("Missing-1")) : NAME_None;
			if (!TestTrue(TEXT("Write a separate slot with an unknown landing reference"),
				UGameplayStatics::SaveGameToSlot(Invalid, InvalidSlot, 0)))
			{
				return true;
			}
			FString Error;
			TestFalse(TEXT("An unresolved landing reference does not queue travel"), Save->LoadSlot(InvalidSlot, Error));
			TestTrue(TEXT("The error identifies the missing planet"), Error.Contains(TEXT("Missing-1")));
			TestNull(TEXT("No new surface state is pending"), Save->GetPendingSurfaceState());
			TestEqual(TEXT("A rejected surface save preserves the universe epoch"), Time->GetUniverseTime(), EpochSec);
			TestTrue(TEXT("The current surface rocket stays possessed"), Controller.GetPawn() == Rocket);
		}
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
	const FCosmSurfaceRocketState Expected = DiskSave->SurfaceRocket;
	const double SavedTime = DiskSave->Header.UniverseTimeSec;
	const double GravityMps2 = DiskSave->Session.Landing.SurfaceGravity;
	FGameplayScenario* Scenario = new FGameplayScenario(*this, false);
	Scenario->AddStep(TEXT("the startup loader to enter the saved site and possess its rocket"), [this, Expected, SavedTime, GravityMps2](ACosmPlayerController& Controller)
	{
		ACosmSurfaceRocket* Rocket = Cast<ACosmSurfaceRocket>(Controller.GetPawn());
		if (!Controller.IsSurfaceWorld() || !Rocket)
		{
			return false;
		}
		FCosmSurfaceRocketState Restored;
		Rocket->CaptureSaveState(Restored);
		TestTrue(TEXT("The new process resumes the same airborne rocket and stage"),
			Restored.PersistentId == Expected.PersistentId && Restored.Stage == Expected.Stage && !Restored.bOnPad);
		TestEqual(TEXT("The saved steering angle survives restart"), Restored.ThrustPitchDeg, Expected.ThrustPitchDeg, 0.01);
		TestEqual(TEXT("The throttle stays applied after restart"), Restored.Throttle, Expected.Throttle, 0.01);
		if (TestTrue(TEXT("The restored stage has a fuel record"), Restored.StageFuelKg.IsValidIndex(Restored.Stage)
			&& Expected.StageFuelKg.IsValidIndex(Expected.Stage)))
		{
			const double Elapsed = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime() - SavedTime;
			const FCosmVesselStats& Stats = Rocket->GetStats();
			const double ThrustN = Stats.MaxThrustN * Expected.Throttle;
			const double FlowKgSec = ThrustN / (Stats.IspSec * 9.80665);
			const double BurnedKg = Expected.StageFuelKg[Expected.Stage] - Restored.StageFuelKg[Restored.Stage];
			TestTrue(TEXT("Restart retains the saved fuel apart from the first few simulation ticks"),
				Elapsed >= 0.0 && Elapsed < 1.0 && FMath::IsNearlyEqual(BurnedKg, FlowKgSec * Elapsed, FlowKgSec * 0.06));
			const FVector ThrustAxis = (Expected.EntryAttitude * FRotator(Expected.ThrustPitchDeg, 0.0, Expected.ThrustYawDeg).Quaternion()).GetAxisZ();
			const double AverageMassKg = FMath::Max(1.0, Stats.DryMassKg + Rocket->GetFuelKg() + BurnedKg * 0.5);
			const FVector Acceleration = ThrustAxis * (ThrustN / AverageMassKg) - FVector::UpVector * GravityMps2;
			const FVector PredictedVelocity = Expected.VelocityMps + Acceleration * Elapsed;
			const FVector PredictedPosition = Expected.PositionM + (Expected.VelocityMps + PredictedVelocity) * (0.5 * Elapsed);
			TestTrue(TEXT("Position and velocity follow the saved trajectory after live ticks"),
				Restored.PositionM.Equals(PredictedPosition, 0.5 + PredictedVelocity.Size() * 0.06)
				&& Restored.VelocityMps.Equals(PredictedVelocity, 0.5 + Acceleration.Size() * 0.06));
		}
		return true;
	});
	Scenario->AddStep(TEXT("the restored rocket to keep climbing and consuming propellant"), [Expected](ACosmPlayerController& Controller)
	{
		const ACosmSurfaceRocket* Rocket = CastChecked<ACosmSurfaceRocket>(Controller.GetPawn());
		return Rocket->GetTilePositionM().Z > Expected.PositionM.Z + 15.0
			&& Rocket->GetCurrentStageFuelKg() < Expected.StageFuelKg[Expected.Stage] - 1.0;
	});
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
		if (!TestTrue(TEXT("The original craft has settled on its pad"), Vessel && Controller.GetPawn() == Vessel
			&& Vessel->HasGroundContact()
			&& Vessel->GetBodyRelativeState(Flight->Home.Handle, Flight->LastPositionM, Flight->LastVelocityMps)
			&& Flight->LastVelocityMps.Size() < 1.0))
		{
			return true;
		}
		Flight->PadRadiusM = Flight->LastPositionM.Size();
		Flight->LastTimeSec = NowSec;
		Vessel->SetSasMode(static_cast<int32>(ECosmVesselSasMode::Node));
		Vessel->SetAutomationCommand({Flight->LastPositionM.GetSafeNormal(), 1.0f});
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
			Controller.CosmWarp(3);
		}
		if (Flight->bLiftedOff && !TestTrue(TEXT("The craft remains above the launch pad"), RiseM > 0.0))
		{
			return true;
		}
		const int32 Stage = Vessel->GetCurrentStage();
		if (Vessel->GetCurrentStageFuelKg() < 1.0)
		{
			if (!TestTrue(TEXT("The craft has another stage before reaching orbit"), Stage < 2))
			{
				return true;
			}
			Controller.CosmStage();
			TestEqual(TEXT("Normal staging ignites a fresh upper stage"), Vessel->GetCurrentStage(), Stage + 1);
			TestTrue(TEXT("The upper stage has its original fuel"), Vessel->GetCurrentStageFuelKg() > 0.0);
			return false;
		}

		const FVector Up = PositionM / RadiusM;
		const FVector Tangent = FVector::CrossProduct(Flight->MoonOrbitNormal, Up).GetSafeNormal();
		const FVector CrossTrack = FVector::CrossProduct(Up, Tangent);
		const double RadialSpeedMps = FVector::DotProduct(VelocityMps, Up);
		const double TangentialSpeedMps = FVector::DotProduct(VelocityMps, Tangent);
		const double CrossTrackSpeedMps = FVector::DotProduct(VelocityMps, CrossTrack);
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
		if (Stage > 0 && bBound && Elements.Eccentricity < 0.06
			&& PeriapsisAltitudeM > Flight->Home.AtmosphereTopM + 25000.0)
		{
			Vessel->SetAutomationCommand({});
			Vessel->CutThrottle();
			if (Stage == 1)
			{
				Controller.CosmStage();
				TestEqual(TEXT("The transfer starts with the separated upper stage"), Vessel->GetCurrentStage(), 2);
			}
			Controller.CosmWarp(0);
			if (!Vessel->IsOnRails())
			{
				Vessel->ToggleManual();
			}
			TestTrue(TEXT("Normal rails insertion accepts the orbit produced by the ascent"), Vessel->IsOnRails());
			TestTrue(TEXT("The craft lifted off and consumed fuel to achieve orbit"),
				Flight->bLiftedOff && Vessel->GetTotalActiveFuelKg() < Flight->FuelOnPadKg);
			Flight->FuelInOrbitKg = Vessel->GetTotalActiveFuelKg();
			AddInfo(FString::Printf(TEXT("VAB ascent achieved %.1f km periapsis at T=%.1f s with %.0f kg remaining"),
				PeriapsisAltitudeM / 1000.0, NowSec, Flight->FuelInOrbitKg));
			return true;
		}
		if (Stage == 0)
		{
			// Start vertically and turn only after clearing the pad. The dense
			// part of the atmosphere is crossed before pitching toward orbit.
			const double TiltRad = FMath::DegreesToRadians(52.0 * FMath::Clamp((RiseM - 1500.0) / 42000.0, 0.0, 1.0));
			Vessel->SetAutomationCommand({Up * FMath::Cos(TiltRad) + Tangent * FMath::Sin(TiltRad), 1.0f});
		}
		else
		{
			const double ParkingAltitudeM = Flight->Home.AtmosphereTopM + 105000.0;
			const double CircularSpeedMps = FMath::Sqrt(Flight->Home.GM / RadiusM);
			const double AvailableAccel = Vessel->MaxThrustN / (Vessel->DryMassKg + Vessel->GetFuelKg());
			// Account for gravity and the outward acceleration of curved flight,
			// then use altitude and climb rate to settle into the parking orbit.
			constexpr double AltitudeResponse = 0.012;
			const double TangentialTargetMps = FMath::Sqrt(FMath::Max(0.0,
				FMath::Square(CircularSpeedMps) - FMath::Square(CrossTrackSpeedMps)));
			const double RadialAccel = (FMath::Square(TangentialTargetMps) - FMath::Square(TangentialSpeedMps)) / RadiusM
				+ FMath::Square(AltitudeResponse) * (ParkingAltitudeM - AltitudeM) - 2.0 * AltitudeResponse * RadialSpeedMps;
			const double TangentAccel = FMath::Clamp((TangentialTargetMps - TangentialSpeedMps) / 12.0,
				-AvailableAccel, AvailableAccel);
			const double CrossAccel = FMath::Clamp(-FVector::DotProduct(PositionM, Flight->MoonOrbitNormal) * 0.00005
				- CrossTrackSpeedMps * 0.016, -2.5, 2.5);
			const FVector RequestedAccel = RadialAccel * Up + TangentAccel * Tangent + CrossAccel * CrossTrack;
			const double Throttle = FMath::Clamp(RequestedAccel.Size() / AvailableAccel, 0.0, 1.0);
			Vessel->SetAutomationCommand({RequestedAccel.GetSafeNormal(),
				static_cast<float>(FMath::Clamp(4.0 * (Throttle - Vessel->GetThrottle()), -1.0, 1.0))});
		}
		return false;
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

#endif
