// Long-step continuity (handoff 2026-12-13, S8c item 1).
//
// The reported failure was a velocity jump when a vessel left rails after a long
// wait. Two things can produce it: the analytic state lagging the universe clock,
// and precision loss when a conic is rebuilt after a very long step. This test
// pins the second one (which the rebuild path controls) with an independent
// reconstruction at T and T+long.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmKepler.h"
#include "CosmOrbitalTypes.h"

namespace
{
	constexpr EAutomationTestFlags ContinuityFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** Deterministic small LCG so the fixture is reproducible across runs. */
	struct FRng
	{
		uint32 State = 0x9E3779B9u;
		double Next01()
		{
			State = State * 1664525u + 1013904223u;
			return static_cast<double>(State >> 8) / static_cast<double>(1u << 24);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmTransitionContinuityTest,
	"CosmFoundry.Orbital.TransitionContinuity",
	ContinuityFlags)

bool FCosmTransitionContinuityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	constexpr double GM = 3.986004418e14;          // Earth-like
	constexpr double StartSec = 1234.5;
	// The step the field report called out, plus a short one as a control.
	const double StepsSec[] = {60.0, 48196.0, 250000.0};

	FRng Rng;
	int32 Cases = 0;
	double WorstRelVelError = 0.0;
	double WorstRelPosError = 0.0;

	for (int32 Case = 0; Case < 24; ++Case)
	{
		FOrbitalElements Elements;
		const double PeriapsisM = 7.0e6 + Rng.Next01() * 2.0e6;
		const double Eccentricity = Rng.Next01() * 0.35;
		Elements.SemiMajorAxisM = PeriapsisM / (1.0 - Eccentricity);
		Elements.Eccentricity = Eccentricity;
		Elements.InclinationDeg = Rng.Next01() * 60.0;
		Elements.AscendingNodeDeg = Rng.Next01() * 360.0;
		Elements.ArgPeriapsisDeg = Rng.Next01() * 360.0;
		Elements.MeanAnomalyAtEpoch = Rng.Next01() * 6.28;
		Elements.EpochTimeSec = StartSec;

		for (const double StepSec : StepsSec)
		{
			CosmKepler::FOrbitalState Direct;
			if (!TestTrue(TEXT("Elements propagate to the target epoch"),
				CosmKepler::SolveState(Elements, GM, StartSec + StepSec, Direct)))
			{
				return false;
			}

			// Rebuild the conic at the start epoch and propagate again: this is
			// what the vessel does when it converts a saved/rail state.
			CosmKepler::FOrbitalState AtStart;
			FOrbitalElements Rebuilt;
			CosmKepler::FOrbitalState RebuiltState;
			if (!TestTrue(TEXT("The start epoch resolves"),
				CosmKepler::SolveState(Elements, GM, StartSec, AtStart)
				&& CosmKepler::StateToElements(AtStart.PosM, AtStart.VelMps, GM, StartSec, Rebuilt)
				&& CosmKepler::SolveState(Rebuilt, GM, StartSec + StepSec, RebuiltState)))
			{
				return false;
			}

			const double PosErrorM = FVector::Dist(RebuiltState.PosM, Direct.PosM);
			const double VelErrorMps = FVector::Dist(RebuiltState.VelMps, Direct.VelMps);
			const double VelScale = FMath::Max(Direct.VelMps.Size(), 1.0);
			WorstRelPosError = FMath::Max(WorstRelPosError, PosErrorM);
			WorstRelVelError = FMath::Max(WorstRelVelError, VelErrorMps / VelScale);
			++Cases;

			// A rebuild must not inject a speed discontinuity: allow millimetres
			// per second at these step sizes, not metres.
			TestTrue(*FString::Printf(
				TEXT("Rebuild at %.0f s keeps position within 1 km (e=%.2f, got %.3f m)"),
				StepSec, Eccentricity, PosErrorM), PosErrorM < 1000.0);
			TestTrue(*FString::Printf(
				TEXT("Rebuild at %.0f s keeps velocity within 1e-6 relative (e=%.2f, got %.2e)"),
				StepSec, Eccentricity, VelErrorMps / VelScale), VelErrorMps / VelScale < 1.0e-6);
		}
	}

	AddInfo(FString::Printf(
		TEXT("Continuity: %d cases, worst position %.3f m, worst relative velocity %.2e"),
		Cases, WorstRelPosError, WorstRelVelError));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmTimeToInboundRadiusTest,
	"CosmFoundry.Orbital.TimeToInboundRadius",
	ContinuityFlags)

bool FCosmTimeToInboundRadiusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr double GM = 3.986004418e14;
	constexpr double Epoch = 100.0;
	constexpr double TargetR = 9.0e6;

	// Elliptic suborbital-style conic: a=10,000 km, e=0.2, target 9,000 km.
	FOrbitalElements Ellipse;
	Ellipse.SemiMajorAxisM = 1.0e7;
	Ellipse.Eccentricity = 0.2;
	Ellipse.InclinationDeg = 30.0;
	Ellipse.AscendingNodeDeg = 40.0;
	Ellipse.ArgPeriapsisDeg = 50.0;
	Ellipse.MeanAnomalyAtEpoch = UE_DOUBLE_PI;
	Ellipse.EpochTimeSec = Epoch;

	double Dt = -1.0;
	if (!TestTrue(TEXT("Apoapsis on an ellipse finds the inbound crossing"),
		CosmKepler::TimeToInboundRadius(Ellipse, GM, Epoch, TargetR, Dt)))
	{
		return false;
	}
	TestTrue(TEXT("Elliptic crossing time is positive"), Dt > 0.0);
	CosmKepler::FOrbitalState AtCross;
	if (!TestTrue(TEXT("Crossing state solves"),
		CosmKepler::SolveState(Ellipse, GM, Epoch + Dt, AtCross)))
	{
		return false;
	}
	TestTrue(TEXT("Elliptic crossing lands on the target radius"),
		FMath::Abs(AtCross.PosM.Size() - TargetR) < 1.0e-2);
	TestTrue(TEXT("Elliptic crossing is on the inbound leg"),
		FVector::DotProduct(AtCross.PosM, AtCross.VelMps) < 0.0);

	// Starting outbound past the target radius must return the future inbound crossing.
	FOrbitalElements Outbound = Ellipse;
	Outbound.MeanAnomalyAtEpoch = 1.5;
	double DtOutbound = -1.0;
	if (!TestTrue(TEXT("Outbound arc finds its future inbound crossing"),
		CosmKepler::TimeToInboundRadius(Outbound, GM, Epoch, TargetR, DtOutbound)))
	{
		return false;
	}
	CosmKepler::FOrbitalState OutCross;
	TestTrue(TEXT("Outbound crossing state solves"),
		CosmKepler::SolveState(Outbound, GM, Epoch + DtOutbound, OutCross));
	TestTrue(TEXT("Outbound crossing lands on the target radius"),
		FMath::Abs(OutCross.PosM.Size() - TargetR) < 1.0e-2);
	TestTrue(TEXT("Outbound crossing is on the inbound leg"),
		FVector::DotProduct(OutCross.PosM, OutCross.VelMps) < 0.0);

	// A target below periapsis is never reached.
	double Unused = -1.0;
	TestFalse(TEXT("Target below periapsis has no crossing"),
		CosmKepler::TimeToInboundRadius(Ellipse, GM, Epoch, 7.5e6, Unused));

	// Circular orbit above the target never crosses it.
	FOrbitalElements Circular;
	Circular.SemiMajorAxisM = 1.0e7;
	Circular.Eccentricity = 0.0;
	Circular.EpochTimeSec = Epoch;
	TestFalse(TEXT("Circular orbit has no inbound crossing"),
		CosmKepler::TimeToInboundRadius(Circular, GM, Epoch, TargetR, Unused));

	// Hyperbolic inbound vs outbound.
	FOrbitalElements HyperbolaIn;
	TestTrue(TEXT("Inbound hyperbolic state converts"),
		CosmKepler::StateToElements(
			FVector(2.0e7, 0.0, 0.0), FVector(-3000.0, 8000.0, 0.0),
			GM, Epoch, HyperbolaIn));
	TestTrue(TEXT("Hyperbolic hyperbola uses e>1"),
		HyperbolaIn.Eccentricity > 1.0 && HyperbolaIn.SemiMajorAxisM < 0.0);
	double HyperDt = -1.0;
	if (TestTrue(TEXT("Inbound hyperbola finds the target crossing"),
		CosmKepler::TimeToInboundRadius(HyperbolaIn, GM, Epoch, 1.9e7, HyperDt)))
	{
		CosmKepler::FOrbitalState HyperCross;
		TestTrue(TEXT("Hyperbolic crossing state solves"),
			CosmKepler::SolveState(HyperbolaIn, GM, Epoch + HyperDt, HyperCross));
		TestTrue(TEXT("Hyperbolic crossing lands on the target radius"),
			FMath::Abs(HyperCross.PosM.Size() - 1.9e7) < 1.0e-1);
		TestTrue(TEXT("Hyperbolic crossing is inbound"),
			FVector::DotProduct(HyperCross.PosM, HyperCross.VelMps) < 0.0);
	}
	FOrbitalElements HyperbolaOut;
	TestTrue(TEXT("Outbound hyperbolic state converts"),
		CosmKepler::StateToElements(
			FVector(2.0e7, 0.0, 0.0), FVector(3000.0, 8000.0, 0.0),
			GM, Epoch, HyperbolaOut));
	TestFalse(TEXT("Outbound hyperbola never returns"),
		CosmKepler::TimeToInboundRadius(HyperbolaOut, GM, Epoch, 1.9e7, Unused));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS