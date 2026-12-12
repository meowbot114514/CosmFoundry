#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Components/InputComponent.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmSessionSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"

namespace CosmGameplayTest
{
	inline constexpr EAutomationTestFlags GameplayFlags =
		EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
	inline constexpr double StepTimeoutSec = 60.0;
	inline const FName HomeBodyName(TEXT("Foundry-1"));

	inline UWorld* FindGameWorld()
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

		~FGameplayScenario() override
		{
			if (Cleanup) { Cleanup(); }
		}

		void SetCleanup(TFunction<void()> InCleanup)
		{
			Cleanup = MoveTemp(InCleanup);
		}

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
		TFunction<void()> Cleanup;
		TWeakObjectPtr<UWorld> PreviousWorld;
		int32 StepIndex = 0;
		double Deadline = 0.0;
		bool bRequestedTravel = false;
		bool bStarted = false;
	};

	inline bool InvokeAction(FAutomationTestBase& Test, ACosmPlayerController& Controller, FName Name)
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

	inline bool GetHomeBody(FAutomationTestBase& Test, UWorld& World, FCosmBodyInfo& OutBody)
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
}

#endif
