#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmArchTrace.h"
#include "CosmKepler.h"
#include "CosmLambert.h"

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
	FCosmLambertTransferTest,
	"CosmFoundry.Orbital.LambertTransfer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmLambertTransferTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const FVector R1(TestRadiusM, 0.0, 0.0);
	const FVector R2(0.0, TestRadiusM, 0.0);
	const double TimeOfFlightSec = 3000.0;
	const double TransferAngleRad = UE_DOUBLE_PI * 0.5;

	FVector V1 = FVector::ZeroVector;
	FVector V2 = FVector::ZeroVector;
	if (!TestTrue(
		TEXT("Lambert solver returns velocities for a quarter-orbit arc"),
		CosmLambert::LambertVelocities(
			R1, R2, TimeOfFlightSec, TestMu,
			TransferAngleRad, V1, V2)))
	{
		return false;
	}

	FOrbitalElements Elements;
	if (!TestTrue(
		TEXT("Lambert departure state converts to elements"),
		CosmKepler::StateToElements(
			R1, V1, TestMu, 0.0, Elements)))
	{
		return false;
	}

	CosmKepler::FOrbitalState Arrival;
	if (!TestTrue(
		TEXT("Lambert transfer propagates to arrival"),
		CosmKepler::SolveState(
			Elements, TestMu, TimeOfFlightSec, Arrival)))
	{
		return false;
	}

	TestTrue(
		TEXT("Lambert arrives at the requested position"),
		FVector::Dist(Arrival.PosM, R2) < 1000.0);
	TestTrue(
		TEXT("Lambert arrival velocity matches the returned V2"),
		(Arrival.VelMps - V2).Size() < 1.0);

	FVector BadV1 = FVector::ZeroVector;
	FVector BadV2 = FVector::ZeroVector;
	TestFalse(
		TEXT("Lambert rejects collinear geometry"),
		CosmLambert::LambertVelocities(
			R1, R1 * 2.0, TimeOfFlightSec, TestMu, 0.0,
			BadV1, BadV2));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSoiRerootMathTest,
	"CosmFoundry.Orbital.SoiRerootMath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSoiRerootMathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// The absolute state must be converted through the parent chain before
	// building elements around the new SOI body. This mirrors the vessel's
	// SOI re-root math without requiring a UWorld.
	const FVector ParentPosM(1.5e11, 0.0, 0.0);
	const FVector ParentVelMps(0.0, 30000.0, 0.0);
	const FVector MoonRelM(3.84e8, 0.0, 0.0);
	const FVector MoonRelVelMps(0.0, 1022.0, 0.0);
	const FVector MoonPosM = ParentPosM + MoonRelM;
	const FVector MoonVelMps = ParentVelMps + MoonRelVelMps;

	const double MoonGM = 4.9048695e12;
	const FVector VesselRelPosM(1.0e7, 0.0, 0.0);
	const FVector VesselRelVelMps(0.0, 700.0, 0.0);
	const FVector VesselAbsPosM = MoonPosM + VesselRelPosM;
	const FVector VesselAbsVelMps = MoonVelMps + VesselRelVelMps;

	const FVector RerootedPosM = VesselAbsPosM - MoonPosM;
	const FVector RerootedVelMps = VesselAbsVelMps - MoonVelMps;

	FOrbitalElements BoundElements;
	TestTrue(
		TEXT("SOI re-root freezes a bound moon-relative state"),
		CosmKepler::StateToElements(
			RerootedPosM, RerootedVelMps, MoonGM, 1000.0,
			BoundElements));
	TestTrue(
		TEXT("Bound moon-relative state has e < 1"),
		BoundElements.Eccentricity >= 0.0
			&& BoundElements.Eccentricity < 1.0);
	TestTrue(
		TEXT("Bound moon-relative state has positive semi-major axis"),
		BoundElements.SemiMajorAxisM > 0.0);

	const FVector FastRelVelMps(0.0, 2000.0, 0.0);
	const FVector FastAbsVelMps = MoonVelMps + FastRelVelMps;
	const FVector FastRerootedVelMps = FastAbsVelMps - MoonVelMps;
	FOrbitalElements HyperbolicElements;
	TestTrue(
		TEXT("SOI re-root detects an unbound moon-relative state"),
		CosmKepler::StateToElements(
			RerootedPosM, FastRerootedVelMps, MoonGM, 1000.0,
			HyperbolicElements));
	TestTrue(
		TEXT("Unbound moon-relative state has e > 1"),
		HyperbolicElements.Eccentricity > 1.0);
	TestTrue(
		TEXT("Unbound moon-relative state has negative semi-major axis"),
		HyperbolicElements.SemiMajorAxisM < 0.0);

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
