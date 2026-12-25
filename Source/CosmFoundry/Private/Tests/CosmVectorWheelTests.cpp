#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmVesselActor.h"
#include "CosmVesselTypes.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "Engine/World.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVesselVectorWheelTest, "CosmFoundry.Flight.VectorEngineWheel", GameplayFlags)

bool FCosmVesselVectorWheelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		bool bInitialized = false;
		int32 Phase = 0;
		double StartSec = 0.0;
		double PhaseStartSec = 0.0;
		int32 EnginePart = INDEX_NONE;
		FVector InitialWheelMomentumNms = FVector::ZeroVector;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("pitch input deflects the nozzle and reaction wheels turn the hull"),
		[this, State](ACosmPlayerController& Controller) -> bool
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Player vessel"), Ship))
		{
			return true;
		}
		if (!State->bInitialized)
		{
			UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
			UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
			FCosmBodyInfo Home;
			if (!TestTrue(TEXT("Orbit, origin and home body"), Orbit && Origin
				&& GetHomeBody(*this, World, Home)))
			{
				return true;
			}
			if (!TestNotNull(TEXT("Default vessel definition"), Ship->GetVesselDefinition()))
			{
				return true;
			}
			Ship->CutThrottle();
			Ship->StopRcs();
			Ship->SetSasMode(0);
			Ship->SetAutomationCommand({});
			Ship->SetLandedSleep(false);
			if (!Ship->IsManualControlOverride())
			{
				Ship->ToggleManual();
			}
			const double RadiusM = Home.SurfaceRadiusM
				+ FMath::Max(Home.AtmosphereTopM + 60000.0, 120000.0);
			const double CircularSpeed = FMath::Sqrt(Home.GM / RadiusM);
			Ship->SetBodyRelativeState(Home.Handle, FVector(RadiusM, 0.0, 0.0),
				FVector(0.0, CircularSpeed, 0.0));
			Ship->SetActorRotation(FQuat::Identity);
			Ship->SetVirtualAttitude(0.0f, 0.0f, 0.0f);
			Origin->SetFocusActor(Ship);

			const UVesselDefinition* Definition = Ship->GetVesselDefinition();
			for (int32 Index = 0; Index < Definition->Parts.Num(); ++Index)
			{
				const FCosmVesselPartInstance& Instance = Definition->Parts[Index];
				if (Instance.Part && Instance.Stage >= Ship->GetCurrentStage()
					&& Instance.Part->Engine.MaxThrustN > 0.0
					&& Instance.Part->Engine.GimbalRangeDeg > 0.0)
				{
					State->EnginePart = Index;
					break;
				}
			}
			if (!TestTrue(TEXT("Default vessel has a gimballing engine"), State->EnginePart != INDEX_NONE))
			{
				return true;
			}
			State->InitialWheelMomentumNms = Ship->GetWheelMomentumNms();
			State->StartSec = Ship->GetStateUniverseTimeSec();
			State->PhaseStartSec = State->StartSec;
			State->Phase = 0;
			State->bInitialized = true;
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Pressed, 1.0f));
			return false;
		}

		const double ElapsedSec = Ship->GetStateUniverseTimeSec() - State->StartSec;
		if (State->Phase == 0)
		{
			if (ElapsedSec < 0.5)
			{
				return false;
			}
			const FVector Deflection = Ship->GetEngineGimbalDeflectionRad();
			const FVector NozzleDir = Ship->GetEngineNozzleDirectionLocal(State->EnginePart);
			const FVector RateCmd = Ship->GetLastRateCommandLocalRad();
			const FVector WheelDelta = Ship->GetWheelMomentumNms() - State->InitialWheelMomentumNms;
			TestTrue(TEXT("Positive pitch input tilts the nozzle toward local -X"),
				Deflection.X < -FMath::DegreesToRadians(1.5));
			TestTrue(TEXT("Thrust/nozzle direction follows the deflection"),
				NozzleDir.X < -0.02 && NozzleDir.Z > 0.95);
			TestTrue(TEXT("Pilot pitch commands a local +Y rate"),
				RateCmd.Y > FMath::DegreesToRadians(10.0));
			TestTrue(TEXT("Reaction wheels accumulate momentum while steering"),
				WheelDelta.Size() > 0.1);
			TestTrue(TEXT("The hull actually acquires angular velocity about local +Y"),
				Ship->GetAngularVelocityLocalRad().Y > 0.005);

			State->Phase = 1;
			State->PhaseStartSec = ElapsedSec;
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Released, 0.0f));
			return false;
		}

		if (ElapsedSec - State->PhaseStartSec < 1.5)
		{
			return false;
		}
		const FVector Deflection = Ship->GetEngineGimbalDeflectionRad();
		const FVector NozzleDir = Ship->GetEngineNozzleDirectionLocal(State->EnginePart);
		TestTrue(TEXT("Releasing the stick recentres the nozzle"),
			Deflection.Size() < FMath::DegreesToRadians(0.25));
		TestTrue(TEXT("Recentred nozzle points back along the stack axis"),
			FMath::Abs(NozzleDir.X) < 0.005 && FMath::Abs(NozzleDir.Y) < 0.005 && NozzleDir.Z > 0.9999);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
