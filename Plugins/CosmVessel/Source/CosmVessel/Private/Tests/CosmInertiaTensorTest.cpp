// Physics Phase 1B inertia regression (handoff 2026-12-13, S2).
//
// The assembly used to integrate rotation with a diagonal inertia vector.
// A full symmetric tensor keeps the diagonal numbers for a symmetric stack
// but adds products of inertia as soon as a part sits off the stack axes or
// is docked at an angle, which couples the angular axes.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmInertia.h"
#include "CosmVesselActor.h"
#include "CosmVesselDynamics.h"

namespace
{
	constexpr EAutomationTestFlags InertiaTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	bool NearlyEqual(double A, double B, double Tolerance = 1.0e-6)
	{
		return FMath::IsNearlyEqual(A, B, Tolerance);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmInertiaTensorMathTest,
	"CosmFoundry.Vessel.InertiaTensor",
	InertiaTestFlags)

bool FCosmInertiaTensorMathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// A quarter turn about Z swaps the X and Y axes of a diagonal tensor.
	const FCosmInertiaTensor Base = FCosmInertiaTensor::FromDiagonal(FVector(1.0, 2.0, 3.0));
	const FCosmInertiaTensor Turned = Base.RotatedBy(FQuat(FVector::UpVector, UE_DOUBLE_HALF_PI));
	TestTrue(TEXT("Quarter turn about Z swaps X and Y inertia"),
		NearlyEqual(Turned.XX, 2.0) && NearlyEqual(Turned.YY, 1.0) && NearlyEqual(Turned.ZZ, 3.0));
	TestTrue(TEXT("Axis-aligned rotation leaves no products of inertia"), Turned.IsNearlyDiagonal());

	// An off-axis part does produce products of inertia.
	const FCosmInertiaTensor Tilted = FCosmInertiaTensor::FromDiagonal(FVector(1.0, 3.0, 2.0))
		.RotatedBy(FQuat(FVector::UpVector, UE_DOUBLE_PI * 0.25));
	AddInfo(FString::Printf(TEXT("Tilted tensor: xx %.3f yy %.3f zz %.3f xy %.3f"),
		Tilted.XX, Tilted.YY, Tilted.ZZ, Tilted.XY));
	TestTrue(TEXT("A 45 degree yaw creates an XY product of inertia"), FMath::Abs(Tilted.XY) > 0.5);
	TestTrue(TEXT("The rotated tensor keeps the same trace"),
		NearlyEqual(Tilted.XX + Tilted.YY + Tilted.ZZ, 6.0));

	// Two point masses on the X axis: parallel axis only.
	FCosmMassDistribution PointMasses;
	const FCosmInertiaTensor NoInertia;
	PointMasses.Add(10.0, FVector(5.0, 0.0, 0.0), NoInertia);
	PointMasses.Add(10.0, FVector(-5.0, 0.0, 0.0), NoInertia);
	TestTrue(TEXT("Point masses keep their total mass"), NearlyEqual(PointMasses.MassKg, 20.0));
	TestTrue(TEXT("Point masses meet at their midpoint"), PointMasses.CenterM.IsNearlyZero(1.0e-9));
	TestTrue(TEXT("Parallel axis gives zero inertia about the line of the masses"),
		NearlyEqual(PointMasses.InertiaKgM2.XX, 0.0, 1.0e-9));
	TestTrue(TEXT("Parallel axis gives m*d^2 about the perpendicular axes"),
		NearlyEqual(PointMasses.InertiaKgM2.YY, 500.0) && NearlyEqual(PointMasses.InertiaKgM2.ZZ, 500.0));

	// Two point masses offset in XZ: analytic tensor with a product of inertia.
	FCosmMassDistribution OffsetPair;
	OffsetPair.Add(100.0, FVector(2.0, 0.0, 1.0), NoInertia);
	OffsetPair.Add(100.0, FVector(0.0, 0.0, -1.0), NoInertia);
	AddInfo(FString::Printf(TEXT("Offset pair tensor: xx %.3f yy %.3f zz %.3f xz %.3f"),
		OffsetPair.InertiaKgM2.XX, OffsetPair.InertiaKgM2.YY, OffsetPair.InertiaKgM2.ZZ,
		OffsetPair.InertiaKgM2.XZ));
	TestTrue(TEXT("Offset masses meet at their midpoint"), OffsetPair.CenterM.Equals(FVector(1.0, 0.0, 0.0), 1.0e-9));
	TestTrue(TEXT("Offset masses keep their diagonal terms"),
		NearlyEqual(OffsetPair.InertiaKgM2.XX, 200.0)
		&& NearlyEqual(OffsetPair.InertiaKgM2.YY, 400.0)
		&& NearlyEqual(OffsetPair.InertiaKgM2.ZZ, 200.0));
	TestTrue(TEXT("Offset masses have the analytic XZ product of inertia"),
		NearlyEqual(OffsetPair.InertiaKgM2.XZ, -200.0));

	// A non-degenerate eccentric assembly for the inverse and coupling checks.
	FCosmMassDistribution Eccentric;
	Eccentric.Add(500.0, FVector(0.0, 0.0, 3.0),
		FCosmInertiaTensor::FromDiagonal(FVector(1000.0, 1000.0, 400.0)));
	Eccentric.Add(300.0, FVector(4.0, 0.0, 0.0),
		FCosmInertiaTensor::FromDiagonal(FVector(150.0, 150.0, 80.0)));
	AddInfo(FString::Printf(TEXT("Eccentric tensor: xx %.3f yy %.3f zz %.3f xz %.3f"),
		Eccentric.InertiaKgM2.XX, Eccentric.InertiaKgM2.YY, Eccentric.InertiaKgM2.ZZ,
		Eccentric.InertiaKgM2.XZ));
	TestTrue(TEXT("The eccentric assembly has a product of inertia"),
		FMath::Abs(Eccentric.InertiaKgM2.XZ) > 1.0);

	// Inverting the tensor must round-trip.
	const FCosmInertiaTensor Inverse = Eccentric.InertiaKgM2.Inverse();
	const FVector Probe(1.0, -2.0, 0.5);
	const FVector RoundTrip = Inverse.Multiply(Eccentric.InertiaKgM2.Multiply(Probe));
	AddInfo(FString::Printf(TEXT("Inverse round trip: (%.6f, %.6f, %.6f)"),
		RoundTrip.X, RoundTrip.Y, RoundTrip.Z));
	TestTrue(TEXT("The inverse undoes the tensor"), RoundTrip.Equals(Probe, 1.0e-6));

	// Near-singular assembly: a needle-thin inertia is floored, not exploded.
	FCosmInertiaTensor Needle = FCosmInertiaTensor::FromDiagonal(FVector(0.0, 50.0, 50.0));
	const FCosmInertiaTensor SafeInverse = Needle.Inverse(1.0e-2);
	const FVector ThinAccel = SafeInverse.Multiply(FVector(1000.0, 0.0, 0.0));
	AddInfo(FString::Printf(TEXT("Needle inverse response: %.1f rad/s^2"), ThinAccel.X));
	TestTrue(TEXT("The floored inverse stays finite"), !ThinAccel.ContainsNaN());
	TestTrue(TEXT("The floored inverse is bounded by the floor"), ThinAccel.X <= 1.0e5 + 1.0e-6);

	FVector Spin = FVector::ZeroVector;
	const TOptional<FQuat> Step = FCosmVesselDynamics::AdvanceRotation(
		Spin, FVector(1000.0, 0.0, 0.0), SafeInverse, false, 0.1);
	TestTrue(TEXT("An over-powered torque step still returns a valid rotation"), Step.IsSet());
	TestTrue(TEXT("Angular speed stays clamped for a singular assembly"),
		Spin.Size() <= 1.8 + 1.0e-9 && FMath::IsFinite(Spin.Size()));

	// Symmetric stack: the tensor matches the old diagonal model exactly, and
	// both integration entry points agree.
	FCosmMassDistribution Stack;
	FCosmMassDistribution Fuel;
	Stack.Add(500.0, FVector(0.0, 0.0, 0.0),
		FCosmInertiaTensor::FromDiagonal(FVector(
			500.0 * (2.0 * 2.0 + 6.0 * 6.0) / 12.0,
			500.0 * (2.0 * 2.0 + 6.0 * 6.0) / 12.0,
			500.0 * (2.0 * 2.0 + 2.0 * 2.0) / 12.0)));
	Stack.Add(300.0, FVector(0.0, 0.0, -4.0),
		FCosmInertiaTensor::FromDiagonal(FVector(
			300.0 * (1.2 * 1.2 + 2.0 * 2.0) / 12.0,
			300.0 * (1.2 * 1.2 + 2.0 * 2.0) / 12.0,
			300.0 * (1.2 * 1.2 + 1.2 * 1.2) / 12.0)));
	Fuel.Add(400.0, FVector(0.0, 0.0, 0.0), FCosmInertiaTensor::FromDiagonal(FVector(10.0, 10.0, 4.0)));
	FCosmMassDistribution Wet = Stack;
	Wet.Add(Fuel.MassKg * 0.5, Fuel.CenterM, Fuel.InertiaKgM2.Scaled(0.5));

	// Expected diagonal from the per-part box inertias plus parallel axis.
	const double ExpectedXx = 500.0 * (4.0 + 36.0) / 12.0 + 300.0 * (1.44 + 4.0) / 12.0
		+ 500.0 * 1.5 * 1.5 + 300.0 * 2.5 * 2.5
		+ 5.0 + (800.0 * 200.0 / 1000.0) * 1.5 * 1.5;
	const double ExpectedZz = 500.0 * (4.0 + 4.0) / 12.0 + 300.0 * (1.44 + 1.44) / 12.0 + 2.0;
	AddInfo(FString::Printf(TEXT("Stack tensor: xx %.3f yy %.3f zz %.3f (expected xx %.3f zz %.3f)"),
		Wet.InertiaKgM2.XX, Wet.InertiaKgM2.YY, Wet.InertiaKgM2.ZZ, ExpectedXx, ExpectedZz));
	TestTrue(TEXT("Symmetric stack keeps its diagonal inertia"),
		NearlyEqual(Wet.InertiaKgM2.XX, ExpectedXx, 1.0e-6)
		&& NearlyEqual(Wet.InertiaKgM2.YY, ExpectedXx, 1.0e-6)
		&& NearlyEqual(Wet.InertiaKgM2.ZZ, ExpectedZz, 1.0e-6));
	TestTrue(TEXT("Symmetric stack has no products of inertia"), Wet.InertiaKgM2.IsNearlyDiagonal(1.0e-9));

	const FVector Torque(1200.0, -300.0, 60.0);
	FVector TensorSpin = FVector(0.1, 0.0, -0.05);
	FVector DiagonalSpin = TensorSpin;
	FCosmVesselDynamics::AdvanceRotation(TensorSpin, Torque, Wet.InertiaKgM2.Inverse(), false, 0.05);
	FCosmVesselDynamics::AdvanceRotation(DiagonalSpin, Torque,
		Wet.InertiaKgM2.GetDiagonal(), false, 0.05);
	TestTrue(TEXT("Symmetric integration matches the legacy diagonal model"),
		TensorSpin.Equals(DiagonalSpin, 1.0e-9));

	// Coupled response: the same eccentric mass, torque about Z, and the
	// resulting X spin must be non-zero only for the tensor model.
	FVector CoupledSpin = FVector::ZeroVector;
	FVector UnoupledSpin = FVector::ZeroVector;
	FCosmVesselDynamics::AdvanceRotation(CoupledSpin, FVector(0.0, 0.0, 1000.0),
		Eccentric.InertiaKgM2.Inverse(), false, 0.01);
	FCosmVesselDynamics::AdvanceRotation(UnoupledSpin, FVector(0.0, 0.0, 1000.0),
		Eccentric.InertiaKgM2.GetDiagonal(), false, 0.01);
	AddInfo(FString::Printf(TEXT("Coupled spin after Z torque: x %.5f rad/s (diagonal %.5f)"),
		CoupledSpin.X, UnoupledSpin.X));
	TestTrue(TEXT("Torque about Z excites the coupled X axis"), FMath::Abs(CoupledSpin.X) > 1.0e-3);
	TestTrue(TEXT("The diagonal model cannot couple the axes"), FMath::IsNearlyZero(UnoupledSpin.X));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS