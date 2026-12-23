// Phase 7: porkchop plot grid (Lambert x departure/TOF), cancel/timeout
// handling, controller clamping/caching and the planning JSON export.

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmFlightContracts.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmPorkchop.h"
#include "CosmTimeSubsystem.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"

using namespace CosmGameplayTest;

namespace
{
	const FCosmBodyInfo* FindPorkchopBody(const TArray<FCosmBodyInfo>& Bodies, const TCHAR* Name)
	{
		return Bodies.FindByPredicate([Name](const FCosmBodyInfo& Body) { return Body.Name == Name; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPorkchopPlotTest, "CosmFoundry.Flight.PorkchopPlot", GameplayFlags)

bool FCosmPorkchopPlotTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("porkchop grid computation, cancellation, timeout, controller clamping and export"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!World || !Orbit || !Time || !Ship || Time->GetUniverseTime() < 2.0)
		{
			return false;
		}
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		const FCosmBodyInfo* Dustmoon = FindPorkchopBody(Bodies, TEXT("Dustmoon"));
		const FCosmBodyInfo* Ceria = FindPorkchopBody(Bodies, TEXT("Ceria"));
		if (!TestNotNull(TEXT("Dustmoon exists"), Dustmoon) || !TestNotNull(TEXT("Ceria exists"), Ceria))
		{
			return true;
		}

		CosmPorkchop::FOptions Options;
		Options.DepartureSamples = 10;
		Options.TofSamples = 6;
		Options.DepartureSpanSec = 360.0 * 86400.0;
		Options.MaxComputeMs = 1000.0;

		// Local moon target is not a sibling interplanetary window.
		const CosmPorkchop::FGrid Local = CosmPorkchop::Compute(*Orbit, *Ship, Dustmoon->Handle, Options);
		TestFalse(TEXT("Local moon target is rejected by the porkchop plot"), Local.bValid);
		TestTrue(TEXT("Rejection names the sibling/same-parent requirement"),
			Local.Error.Contains(TEXT("sibling")) || Local.Error.Contains(TEXT("same parent")));

		const CosmPorkchop::FGrid Grid = CosmPorkchop::Compute(*Orbit, *Ship, Ceria->Handle, Options);
		TestTrue(TEXT("Sibling target produces a valid porkchop grid"), Grid.bValid);
		TestEqual(TEXT("Grid dimensions match the options"), Grid.Cells.Num(), 60);
		TestEqual(TEXT("All 60 cells were visited"), Grid.ComputedCells, 60);
		TestTrue(TEXT("Some cells are valid"), Grid.ValidCells > 0 && Grid.ValidCells <= 60);
		TestTrue(TEXT("Best cell is selected"), Grid.BestDepIndex >= 0 && Grid.BestTofIndex >= 0 && Grid.BestTotalDeltaVMps > 0.0);
		TestTrue(TEXT("Best departure sits inside the search range"),
			Grid.BestDepartureSec >= Grid.DepartureStartSec - 1.0 && Grid.BestDepartureSec <= Grid.DepartureEndSec + 1.0);
		TestTrue(TEXT("Best TOF sits inside the TOF range"),
			Grid.BestTofSec >= Grid.TofStartSec - 1.0 && Grid.BestTofSec <= Grid.TofEndSec + 1.0);
		TestTrue(TEXT("Objective label and model assumption are defined"),
			Grid.ObjectiveLabel.Contains(TEXT("TOTAL dV")) && Grid.ModelAssumption.Contains(TEXT("Lambert")));
		TestTrue(TEXT("Compute timing is recorded"), Grid.ComputeMs >= 0.0 && FMath::IsFinite(Grid.ComputeMs));
		TestTrue(TEXT("Out-of-range cell lookup returns null"), Grid.CellAt(-1, 0) == nullptr && Grid.CellAt(0, 99) == nullptr);
		bool bCellMathOk = true;
		for (const CosmPorkchop::FCell& C : Grid.Cells)
		{
			if (!C.bValid) { continue; }
			bCellMathOk &= FMath::IsFinite(C.TotalDeltaVMps) && FMath::IsFinite(C.DepartureVInfMps) && FMath::IsFinite(C.ArrivalVInfMps)
				&& FMath::IsNearlyEqual(C.TotalDeltaVMps, C.DepartureDeltaVMps + C.ArrivalDeltaVMps, 1.0e-6)
				&& FMath::IsNearlyEqual(C.ArrivalSec, C.DepartureSec + C.TofSec, 1.0e-6)
				&& C.TotalDeltaVMps >= Grid.BestTotalDeltaVMps - 1.0e-6;
		}
		TestTrue(TEXT("Valid cells satisfy total = departure + arrival and respect the best cell"), bCellMathOk);
		UE_LOG(LogTemp, Display,
			TEXT("CosmPorkchopTest: valid=%d cells=%d/%d best=%.0f m/s depT+=%.1f d tof=%.1f d in %.1f ms"),
			Grid.bValid ? 1 : 0, Grid.ValidCells, Grid.ComputedCells, Grid.BestTotalDeltaVMps,
			(Grid.BestDepartureSec - Grid.NowSec) / 86400.0, Grid.BestTofSec / 86400.0, Grid.ComputeMs);

		// Deterministic grid for identical inputs.
		const CosmPorkchop::FGrid Again = CosmPorkchop::Compute(*Orbit, *Ship, Ceria->Handle, Options);
		TestTrue(TEXT("Porkchop grid is deterministic"), Again.bValid
			&& FMath::IsNearlyEqual(Again.BestTotalDeltaVMps, Grid.BestTotalDeltaVMps, 1.0e-6)
			&& Again.ValidCells == Grid.ValidCells);

		// Cancel predicate interrupts after the first departure row.
		const TSharedRef<int32> Calls = MakeShared<int32>(0);
		const CosmPorkchop::FGrid Cancelled = CosmPorkchop::Compute(*Orbit, *Ship, Ceria->Handle, Options,
			[Calls]() { return (*Calls)++ >= 1; });
		TestTrue(TEXT("Cancellation interrupts the grid"), Cancelled.bCancelled
			&& Cancelled.ComputedCells < 60 && Cancelled.ComputedCells >= 0);
		TestTrue(TEXT("Cancelled grid explains itself"), Cancelled.Error.Contains(TEXT("cancelled")));

		// Wall-clock timeout interrupts the grid.
		CosmPorkchop::FOptions TimeoutOptions = Options;
		TimeoutOptions.MaxComputeMs = 1.0e-6;
		const CosmPorkchop::FGrid TimedOut = CosmPorkchop::Compute(*Orbit, *Ship, Ceria->Handle, TimeoutOptions);
		TestTrue(TEXT("Timeout interrupts the grid"), TimedOut.bCancelled && TimedOut.Error.Contains(TEXT("timed out")));

		// Controller options clamp, invalidate cache and compute.
		Controller.OpenTransferPlanner(Ceria->Handle);
		TestTrue(TEXT("Planner opens on the sibling target"), Controller.IsTransferPlannerOpen());
		CosmPorkchop::FOptions ClampOptions = Options;
		ClampOptions.DepartureSamples = 999;
		ClampOptions.TofSamples = 1;
		ClampOptions.DepartureSpanSec = 1.0;
		ClampOptions.TofMinFactor = 5.0;
		ClampOptions.TofMaxFactor = 0.1;
		ClampOptions.MaxComputeMs = 1.0;
		Controller.SetPorkchopOptions(ClampOptions);
		TestEqual(TEXT("Departure samples clamp to 64"), Controller.GetPorkchopOptions().DepartureSamples, 64);
		TestEqual(TEXT("TOF samples clamp to 4"), Controller.GetPorkchopOptions().TofSamples, 4);
		TestTrue(TEXT("Departure span clamps to 7 days"),
			FMath::IsNearlyEqual(Controller.GetPorkchopOptions().DepartureSpanSec, 7.0 * 86400.0, 1.0e-3));
		TestTrue(TEXT("TOF min factor clamps to 2.0"), FMath::IsNearlyEqual(Controller.GetPorkchopOptions().TofMinFactor, 2.0, 1.0e-9));
		TestTrue(TEXT("TOF max factor stays above TOF min"), Controller.GetPorkchopOptions().TofMaxFactor >= 2.1 - 1.0e-9);
		TestTrue(TEXT("Timeout clamps to 10 ms"), FMath::IsNearlyEqual(Controller.GetPorkchopOptions().MaxComputeMs, 10.0, 1.0e-9));
		TestFalse(TEXT("Setting options invalidates the cached grid"), Controller.IsPorkchopComputed());
		Controller.SetPorkchopOptions(Options);
		TestFalse(TEXT("Changing options again keeps the grid uncomputed"), Controller.IsPorkchopComputed());
		Controller.ComputePorkchop();
		TestTrue(TEXT("Controller computes a valid porkchop grid"),
			Controller.IsPorkchopComputed() && Controller.GetPorkchopGrid().bValid
				&& Controller.GetPorkchopGrid().BestTotalDeltaVMps > 0.0);

		// Planning JSON export for external analysis.
		FString ExportPath;
		TestTrue(TEXT("Planning report exports JSON"), Controller.ExportPlanningReport(ExportPath));
		TestTrue(TEXT("Exported plan JSON exists"), IFileManager::Get().FileExists(*ExportPath));
		FString Json;
		FFileHelper::LoadFileToString(Json, *ExportPath);
		TestTrue(TEXT("Export has contract schema/model and sections"),
			Json.Contains(TEXT("\"contract_schema\": 1")) && Json.Contains(CosmFlightContracts::ModelVersion())
				&& Json.Contains(TEXT("\"planning_options\"")) && Json.Contains(TEXT("\"candidates\""))
				&& Json.Contains(TEXT("\"uncertainty\"")) && Json.Contains(TEXT("\"execution\""))
				&& Json.Contains(TEXT("\"porkchop\"")) && Json.Contains(TEXT("\"explanation\"")));
		TestTrue(TEXT("Export carries the porkchop objective, best metric and state version"),
			Json.Contains(TEXT("\"best_total_dv_mps\"")) && Json.Contains(TEXT("\"TOTAL dV"))
				&& Json.Contains(TEXT("\"state_version\"")) && Json.Contains(TEXT("\"objective\"")));
		TestTrue(TEXT("Export carries candidate plan identities"),
			Json.Contains(TEXT("\"plan_id\"")) && Json.Contains(TEXT("\"plan_version\""))
				&& Json.Contains(TEXT("\"source_state_version\"")));
		UE_LOG(LogTemp, Display, TEXT("CosmPorkchopTest: exported=%s"), *ExportPath);
		Controller.CloseTransferPlanner();
		return true;
	}, 90.0);
	AddCommand(Scenario);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
