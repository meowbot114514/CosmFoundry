// Phase 6: Monte Carlo dispersion prediction (two-body Kepler propagation).
// Verifies deterministic sampling, statistics, publishable uncertainty summary
// and degenerate-input handling.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmDispersion.h"
#include "CosmKepler.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDispersionTest, "CosmFoundry.Viz.Dispersion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmDispersionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double GM = 1.0e14;
	const double Now = 1000.0;
	const double RadiusM = 7.0e6;
	const FVector Pos(RadiusM, 0.0, 0.0);
	const FVector Vel(0.0, FMath::Sqrt(GM / RadiusM), 0.0);
	FOrbitalElements Elements;
	if (!TestTrue(TEXT("Circular orbit converts to elements"),
		CosmKepler::StateToElements(Pos, Vel, GM, Now, Elements)))
	{
		return true;
	}

	CosmDispersion::FOptions Options;
	Options.SampleCount = 32;
	Options.ConfidenceLevel = 0.95;
	Options.Seed = 1234;
	Options.TimeSamples = 8;
	Options.HorizonSec = 600.0;
	const CosmDispersion::FResult First = CosmDispersion::Build(Elements, GM, Now, Options);
	TestTrue(TEXT("Dispersion prediction is valid"), First.bValid);
	TestEqual(TEXT("Sample count is recorded"), First.SampleCount, 32);
	TestTrue(TEXT("Confidence level is recorded"), FMath::IsNearlyEqual(First.ConfidenceLevel, 0.95, 1.0e-9));
	TestEqual(TEXT("Seed is recorded"), First.Seed, 1234);
	TestTrue(TEXT("Method is named"), !First.Method.IsEmpty() && First.Method.Contains(TEXT("Monte Carlo")));
	TestTrue(TEXT("Model assumption is named"), !First.ModelAssumption.IsEmpty() && First.ModelAssumption.Contains(TEXT("Kepler")));
	TestEqual(TEXT("Time samples include now plus the horizon"), First.Points.Num(), 9);
	TestTrue(TEXT("First sample is at the current epoch"), FMath::IsNearlyEqual(First.Points[0].EpochSec, Now, 1.0e-9));
	TestTrue(TEXT("Last sample is at the horizon"), FMath::IsNearlyEqual(First.Points.Last().EpochSec, Now + Options.HorizonSec, 1.0e-9));
	TestTrue(TEXT("Nominal position matches the propagated orbit at now"),
		FVector::Dist(First.Points[0].NominalPosM, Pos) < 1.0e-3);
	bool bFinite = true;
	for (const CosmDispersion::FPoint& Point : First.Points)
	{
		bFinite &= FMath::IsFinite(Point.PositionSigmaM) && FMath::IsFinite(Point.VelocitySigmaMps)
			&& FMath::IsFinite(Point.EnvelopeRadiusM) && Point.PositionSigmaM >= 0.0
			&& Point.VelocitySigmaMps >= 0.0 && Point.EnvelopeRadiusM >= 0.0;
	}
	TestTrue(TEXT("All dispersion statistics are finite and non-negative"), bFinite);
	TestTrue(TEXT("Dispersion grows from now to the horizon"),
		First.Points.Last().PositionSigmaM > First.Points[0].PositionSigmaM
			&& First.Points.Last().EnvelopeRadiusM > First.Points[0].EnvelopeRadiusM);
	TestTrue(TEXT("Horizon dispersion is significant"), First.PositionSigmaM > 100.0 && First.PositionSigmaM < 1.0e7);
	TestTrue(TEXT("Envelope radius is reported at the horizon"), First.Points.Last().EnvelopeRadiusM > 0.0);
	TestTrue(TEXT("Summary is publishable"), First.ToSummary().IsPublishable());

	// Deterministic: same seed gives identical statistics.
	const CosmDispersion::FResult Second = CosmDispersion::Build(Elements, GM, Now, Options);
	TestTrue(TEXT("Same seed gives identical results"), Second.bValid
		&& FMath::IsNearlyEqual(Second.PositionSigmaM, First.PositionSigmaM, 1.0e-9)
		&& FMath::IsNearlyEqual(Second.Points.Last().EnvelopeRadiusM, First.Points.Last().EnvelopeRadiusM, 1.0e-9));
	// Different seed changes the sampled statistics.
	Options.Seed = 4321;
	const CosmDispersion::FResult Third = CosmDispersion::Build(Elements, GM, Now, Options);
	TestTrue(TEXT("Different seed changes the sample statistics"), Third.bValid
		&& !FMath::IsNearlyEqual(Third.PositionSigmaM, First.PositionSigmaM, 1.0e-6));

	// Zero initial perturbation collapses the envelope (no fake uncertainty).
	Options.Seed = 1234;
	Options.PositionSigmaM = 0.0;
	Options.VelocitySigmaMps = 0.0;
	const CosmDispersion::FResult Degenerate = CosmDispersion::Build(Elements, GM, Now, Options);
	TestTrue(TEXT("Zero perturbation yields zero dispersion"),
		Degenerate.bValid && Degenerate.PositionSigmaM < 1.0e-6 && Degenerate.Points.Last().EnvelopeRadiusM < 1.0e-3);

	// Sample count is clamped to the supported range.
	Options.SampleCount = 1;
	Options.PositionSigmaM = 50.0;
	Options.VelocitySigmaMps = 0.5;
	const CosmDispersion::FResult Clamped = CosmDispersion::Build(Elements, GM, Now, Options);
	TestEqual(TEXT("Tiny sample counts clamp to 4"), Clamped.SampleCount, 4);

	// Invalid inputs fail cleanly and stay non-publishable.
	CosmDispersion::FOptions Bad = Options;
	Bad.HorizonSec = 0.0;
	TestFalse(TEXT("Zero horizon is rejected"), CosmDispersion::Build(Elements, GM, Now, Bad).bValid);
	TestFalse(TEXT("Zero GM is rejected"), CosmDispersion::Build(Elements, 0.0, Now, Options).bValid);
	TestFalse(TEXT("Invalid result is not publishable"), CosmDispersion::Build(Elements, GM, Now, Bad).ToSummary().IsPublishable());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
