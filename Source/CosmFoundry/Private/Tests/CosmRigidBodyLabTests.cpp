// T3 rendered Rigid Body Lab test: all nine stations run for fixed simulated
// durations, assert their analytic/守恒 criteria and save fixed-camera shots.
#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Lab/CosmRigidBodyLab.h"
#include "Misc/Paths.h"

using namespace CosmGameplayTest;

namespace
{
	struct FLabRenderedData
	{
		TWeakObjectPtr<ACosmRigidBodyLab> Lab;
		FString ScreenshotPath;
		int32 CaptureWaitFrames = 0;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRenderedRigidBodyLabTest, "CosmFoundry.Rendered.RigidBodyLab", GameplayFlags)
bool FCosmRenderedRigidBodyLabTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("RBTest:Lab:Rendered skipped without a rendering device"));
		return true;
	}

	// Optional station filter for RunRigidBodyLab.ps1: environment variable holds
	// "all" or a comma-separated list of station names/numbers.
	TArray<int32> Selected;
	const FString Filter = FPlatformMisc::GetEnvironmentVariable(TEXT("COSM_RIGID_BODY_LAB_STATION")).TrimStartAndEnd();
	if (Filter.IsEmpty() || Filter.Equals(TEXT("all"), ESearchCase::IgnoreCase))
	{
		for (int32 I = 0; I < ACosmRigidBodyLab::StationCount; ++I) { Selected.Add(I); }
	}
	else
	{
		TArray<FString> Parts;
		Filter.ParseIntoArray(Parts, TEXT(","), true);
		for (const FString& Part : Parts)
		{
			Selected.AddUnique(ACosmRigidBodyLab::StationIndexFromName(Part.TrimStartAndEnd()));
		}
	}
	if (Selected.IsEmpty()) { Selected.Add(0); }

	auto Data = MakeShared<FLabRenderedData>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([Data]()
	{
		if (Data->Lab.IsValid()) { Data->Lab->Destroy(); }
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.RigidBody.Lab")))
		{
			Var->Set(0, ECVF_SetByCode);
		}
	});

	Scenario->AddStep(TEXT("spawning the Rigid Body Lab at a fixed camera"), [this, Data](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		int32 BeforeCount = 0;
		for (TActorIterator<ACosmRigidBodyLab> It(&World); It; ++It) { ++BeforeCount; }
		TestEqual(TEXT("No lab actor exists before the console command"), BeforeCount, 0);
		Controller.ConsoleCommand(TEXT("CosmRigidBodyLab station=all"));
		int32 AfterCount = 0;
		for (TActorIterator<ACosmRigidBodyLab> It(&World); It; ++It) { ++AfterCount; }
		ACosmRigidBodyLab* Lab = ACosmRigidBodyLab::FindOrSpawn(&World, TEXT("all"));
		TestEqual(TEXT("Console command spawns a single lab actor"), AfterCount, 1);
		if (!TestNotNull(TEXT("Rigid Body Lab actor spawned"), Lab)) { return true; }
		Data->Lab = Lab;
		if (const APawn* Pawn = Controller.GetPawn())
		{
			Lab->SetActorLocation(Pawn->GetActorLocation() + FVector(0.0, 0.0, 50000.0));
		}
		Lab->SetAutoViewTarget(true);
		Lab->AttachViewTarget(&Controller);
		TestTrue(TEXT("Lab starts at station 1 (FALL)"), Lab->GetStationIndex() == 0);
		Lab->SetStationByName(TEXT("top"));
		TestEqual(TEXT("Station name lookup selects TOP"), Lab->GetStationIndex(), 2);
		Lab->SetStationByIndex(0, true);
		const bool bLegacyBefore = Lab->IsLegacyCompare();
		Lab->ToggleLegacyCompare();
		TestTrue(TEXT("Legacy compare toggle flips lab-only state"), Lab->IsLegacyCompare() != bLegacyBefore);
		Lab->ToggleLegacyCompare();
		Lab->TogglePaused();
		const int32 StepsBefore = Lab->GetFixedStepCount();
		Lab->StepOnce();
		TestEqual(TEXT("Paused single-step advances one fixed step"), Lab->GetFixedStepCount(), StepsBefore + 1);
		Lab->TogglePaused();
		AddInfo(TEXT("RBTest:Lab:Rendered spawn stationCount=9 fixedStep=1/120 substeps=2"));
		return true;
	});

	auto TargetSec = [](int32 Station)
	{
		switch (Station)
		{
		case 2: return 5.0; // TOP
		case 4: return 4.0; // PAD
		default: return 2.0;
		}
	};

	for (const int32 Station : Selected)
	{
		const FString Name(ACosmRigidBodyLab::StationName(Station));
		const double Target = TargetSec(Station);
		Scenario->AddStep(*FString::Printf(TEXT("starting %s station"), *Name), [this, Data, Station](ACosmPlayerController& Controller)
		{
			ACosmRigidBodyLab* Lab = Data->Lab.Get();
			if (!Lab) { AddError(TEXT("Lab actor missing")); return true; }
			Lab->SetStationByIndex(Station, true);
			Lab->AttachViewTarget(&Controller);
			Data->ScreenshotPath.Reset();
			return true;
		}, 15.0);
		Scenario->AddStep(*FString::Printf(TEXT("running %s station to %.1f s"), *Name, Target),
			[this, Data, Station, Target](ACosmPlayerController& Controller)
		{
			ACosmRigidBodyLab* Lab = Data->Lab.Get();
			if (!Lab) { AddError(TEXT("Lab actor missing")); return true; }
			Lab->AttachViewTarget(&Controller);
			FCosmLaboratoryStatus S = Lab->GetStatus();
			if (S.StationTime < Target) { return false; }
			const FString Name(ACosmRigidBodyLab::StationName(Station));
			const bool bFinite = FMath::IsFinite(S.KE) && FMath::IsFinite(S.Residual) && FMath::IsFinite(S.MaxError)
				&& FMath::IsFinite(S.MaxDamage) && !S.P.ContainsNaN() && !S.L.ContainsNaN();
			TestTrue(FString::Printf(TEXT("%s station meets its analytic/守恒 criteria"), *Name), S.bPassed);
			TestTrue(FString::Printf(TEXT("%s station metrics stay finite"), *Name), bFinite);
			const int32 StepIndex = FMath::RoundToInt(S.StationTime / S.StepSec);
			Lab->RequestStationScreenshot(FString::FromInt(StepIndex));
			Data->ScreenshotPath = Lab->GetLastScreenshotPath();
			Data->CaptureWaitFrames = 5;
			AddInfo(FString::Printf(
				TEXT("RBTest:Lab:Rendered station=%s time=%.3f alpha=%.3f KE=%.4f P=(%.3e,%.3e,%.3e) L=(%.3e,%.3e,%.3e) residual=%.3e contacts=%d islands=%d rebases=%d damage=%.4f reaction=%.3f error=%.3e passed=%d detail=%s shot=%s"),
				*Name, S.StationTime, S.Alpha, S.KE, S.P.X, S.P.Y, S.P.Z, S.L.X, S.L.Y, S.L.Z,
				S.Residual, S.Contacts, S.Islands, S.Rebases, S.MaxDamage, S.Reaction, S.MaxError,
				S.bPassed ? 1 : 0, *S.Detail, *Data->ScreenshotPath));
			return true;
		}, 30.0);
		Scenario->AddStep(*FString::Printf(TEXT("capturing %s screenshot"), *Name), [this, Data](ACosmPlayerController&)
		{
			if (Data->CaptureWaitFrames > 0)
			{
				--Data->CaptureWaitFrames;
				return false;
			}
			if (!Data->ScreenshotPath.IsEmpty())
			{
				const bool bExists = IFileManager::Get().FileExists(*Data->ScreenshotPath);
				AddInfo(FString::Printf(TEXT("RBTest:Lab:Rendered screenshot path=%s exists=%d"), *Data->ScreenshotPath, bExists ? 1 : 0));
				TestTrue(TEXT("Fixed-camera lab screenshot file exists"), bExists);
			}
			return true;
		}, 15.0);
	}
	AddCommand(Scenario);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
