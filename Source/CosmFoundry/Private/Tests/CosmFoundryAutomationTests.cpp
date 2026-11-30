#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmArchTrace.h"
#include "CosmKepler.h"

namespace
{
	constexpr double TestMu = 3.986004418e14;
	constexpr double TestRadiusM = 7.0e6;

	bool NearlyEqual(double A, double B, double Tolerance)
	{
		return FMath::Abs(A - B) <= Tolerance;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmKeplerEllipticRoundTripTest,
	"CosmFoundry.Orbital.KeplerRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmKeplerEllipticRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const double CircularSpeed = FMath::Sqrt(TestMu / TestRadiusM);
	const FVector PositionM(TestRadiusM, 0.0, 0.0);
	const FVector VelocityMps(0.0, CircularSpeed, 0.0);
	const double EpochSec = 1200.0;

	FOrbitalElements Elements;
	if (!TestTrue(
		TEXT("StateToElements accepts a circular two-body state"),
		CosmKepler::StateToElements(
			PositionM, VelocityMps, TestMu, EpochSec, Elements)))
	{
		return false;
	}

	TestTrue(
		TEXT("Circular state produces a positive semi-major axis"),
		Elements.SemiMajorAxisM > 0.0);
	TestTrue(
		TEXT("Circular state produces near-zero eccentricity"),
		Elements.Eccentricity < 1.0e-3);
	TestTrue(
		TEXT("Circular state radius matches"),
		NearlyEqual(Elements.SemiMajorAxisM, TestRadiusM, 10.0));

	CosmKepler::FOrbitalState Solved;
	if (!TestTrue(
		TEXT("SolveState solves the circular conic"),
		CosmKepler::SolveState(Elements, TestMu, EpochSec + 600.0, Solved)))
	{
		return false;
	}

	TestTrue(
		TEXT("Solved radius stays on the circular orbit"),
		NearlyEqual(Solved.PosM.Size(), TestRadiusM, 1.0));
	TestTrue(
		TEXT("Solved speed stays circular"),
		NearlyEqual(Solved.VelMps.Size(), CircularSpeed, 1.0e-3));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmKeplerHyperbolicRoundTripTest,
	"CosmFoundry.Orbital.HyperbolicRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmKeplerHyperbolicRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const double EscapeSpeed = FMath::Sqrt(2.0 * TestMu / TestRadiusM);
	const FVector PositionM(TestRadiusM, 0.0, 0.0);
	const FVector VelocityMps(0.0, EscapeSpeed * 1.45, 0.0);
	const double EpochSec = 2400.0;

	FOrbitalElements Elements;
	if (!TestTrue(
		TEXT("StateToElements accepts a hyperbolic two-body state"),
		CosmKepler::StateToElements(
			PositionM, VelocityMps, TestMu, EpochSec, Elements)))
	{
		return false;
	}

	TestTrue(
		TEXT("Hyperbolic state has eccentricity above one"),
		Elements.Eccentricity > 1.0);
	TestTrue(
		TEXT("Hyperbolic state has negative semi-major axis"),
		Elements.SemiMajorAxisM < 0.0);

	CosmKepler::FOrbitalState Solved;
	if (!TestTrue(
		TEXT("SolveState solves the hyperbolic conic"),
		CosmKepler::SolveState(Elements, TestMu, EpochSec + 300.0, Solved)))
	{
		return false;
	}

	TestTrue(
		TEXT("Hyperbolic solved position is finite"),
		Solved.PosM.ContainsNaN() == false && Solved.PosM.Size() > 0.0);
	TestTrue(
		TEXT("Hyperbolic solved velocity is finite"),
		Solved.VelMps.ContainsNaN() == false);

	FOrbitalElements Rebuilt;
	TestTrue(
		TEXT("Hyperbolic state/elements round-trip remains hyperbolic"),
		CosmKepler::StateToElements(
			Solved.PosM, Solved.VelMps, TestMu,
			EpochSec + 300.0, Rebuilt)
		&& Rebuilt.Eccentricity > 1.0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmArchTraceCaptureTest,
	"CosmFoundry.Arch.TraceCapture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmArchTraceCaptureTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const bool bWasEnabled = CosmArchTrace::IsEnabled();
	CosmArchTrace::SetEnabled(false);
	CosmArchTrace::Clear();

	CosmArchTrace::SetEnabled(true);
	{
		FCosmArchScope RootScope(
			TEXT("CosmFoundry/TestRoot"), TEXT("Input"));
		{
			FCosmArchScope ChildScope(
				TEXT("CosmFoundry/TestChild"), TEXT("Node"));
		}
	}
	CosmArchTrace::SetEnabled(false);

	FCosmArchSnapshot Snapshot;
	CosmArchTrace::GetSnapshot(Snapshot);

	TestTrue(
		TEXT("Trace records at least one operation"),
		Snapshot.Operations.Num() >= 1);
	TestTrue(
		TEXT("Trace records the nested spans"),
		Snapshot.Stats.TotalSpans >= 2);

	bool bFoundRoot = false;
	for (const FCosmArchOperationSummary& Operation : Snapshot.Operations)
	{
		if (Operation.Name == FName(TEXT("CosmFoundry/TestRoot")))
		{
			bFoundRoot = true;
			TestEqual(
				TEXT("Root operation contains root and child spans"),
				Operation.SpanCount, 2);
			break;
		}
	}
	TestTrue(TEXT("Trace operation name is preserved"), bFoundRoot);

	CosmArchTrace::Clear();
	CosmArchTrace::SetEnabled(bWasEnabled);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
