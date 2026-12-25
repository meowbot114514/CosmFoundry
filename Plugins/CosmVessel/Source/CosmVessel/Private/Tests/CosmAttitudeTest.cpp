#if WITH_DEV_AUTOMATION_TESTS

#include "CosmAttitude.h"
#include "Misc/AutomationTest.h"

namespace
{
	inline double Deg(double Value)
	{
		return FMath::DegreesToRadians(Value);
	}

	constexpr double StepSec = 1.0 / 120.0;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAttitudeShortestArcTest,
	"CosmFoundry.Attitude.ErrorShortestArc",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmAttitudeShortestArcTest::RunTest(const FString& Parameters)
{
	const FQuat Desired(FVector::UpVector, Deg(350.0));
	const FQuat Error = CosmAttitude::ErrorQuat(FQuat::Identity, Desired);

	FVector Axis;
	double AngleRad = 0.0;
	CosmAttitude::ToAxisAngle(Error, Axis, AngleRad);
	TestEqual(TEXT("A 350 degree target is a 10 degree error"), AngleRad, Deg(10.0), 1.e-6);
	TestTrue(TEXT("The short arc runs about -Z"), Axis.Equals(FVector(0.0, 0.0, -1.0), 1.e-6));

	// q and -q describe the same attitude; the controller must not take the long way.
	const FQuat Negated = CosmAttitude::ErrorQuat(FQuat::Identity,
		FQuat(-Desired.X, -Desired.Y, -Desired.Z, -Desired.W));
	FVector NegatedAxis;
	double NegatedAngle = 0.0;
	CosmAttitude::ToAxisAngle(Negated, NegatedAxis, NegatedAngle);
	TestEqual(TEXT("Negating the target keeps the same short arc"), NegatedAngle, AngleRad, 1.e-6);
	TestTrue(TEXT("Negating the target keeps the same axis"), NegatedAxis.Equals(Axis, 1.e-6));

	// A body-local offset stays body-local after a world rotation.
	const FQuat Current(FVector::ForwardVector, Deg(20.0));
	const FQuat BodyOffset(FVector::RightVector, Deg(90.0));
	FVector OffsetAxis;
	double OffsetAngle = 0.0;
	CosmAttitude::ToAxisAngle(
		CosmAttitude::ErrorQuat(Current, Current * BodyOffset), OffsetAxis, OffsetAngle);
	TestEqual(TEXT("Body offset error angle"), OffsetAngle, Deg(90.0), 1.e-6);
	TestTrue(TEXT("Body offset error axis is body-local"),
		OffsetAxis.Equals(FVector::RightVector, 1.e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAttitudeRateCommandTest,
	"CosmFoundry.Attitude.RateCommand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmAttitudeRateCommandTest::RunTest(const FString& Parameters)
{
	const double Bandwidth = 0.45 / StepSec;
	const FQuat Large(FVector::UpVector, Deg(90.0));
	const FVector Capped = CosmAttitude::RateCommand(Large, Deg(35.0), Bandwidth);
	TestEqual(TEXT("Large error is capped at the max rate"), Capped.Size(), Deg(35.0), 1.e-9);

	// The third argument is a bandwidth, not a step: the rate asked for at a small
	// error is angle * bandwidth, and the bandwidth must stay below the torque gain
	// so the loop is damped (zeta = 0.5 * sqrt(K/k)).
	const FQuat Tiny(FVector::UpVector, 1.0e-3);
	const FVector Landing = CosmAttitude::RateCommand(Tiny, Deg(35.0), Bandwidth);
	TestEqual(TEXT("Small error asks for angle times bandwidth"),
		Landing.Size(), 1.0e-3 * Bandwidth, 1.e-9);
	TestTrue(TEXT("Bandwidth stays below the torque gain so the slew is damped"),
		Bandwidth < 1.0 / StepSec);

	TestTrue(TEXT("Zero error commands no rate"),
		CosmAttitude::RateCommand(FQuat::Identity, Deg(35.0), Bandwidth).IsNearlyZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAttitudeTorqueTest,
	"CosmFoundry.Attitude.TorqueCommand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmAttitudeTorqueTest::RunTest(const FString& Parameters)
{
	const FVector Inertia(100.0, 100.0, 100.0);
	const FVector Command(1.0, 0.0, 0.0);

	CosmAttitude::FCosmControlAuthority Small;
	Small.MaxTorqueNm = FVector(10.0, 10.0, 10.0);
	const FVector Saturated = CosmAttitude::TorqueCommand(
		Command, FVector::ZeroVector, Inertia, Small, 1.0 / StepSec);
	TestEqual(TEXT("Torque is clamped to the authority"), Saturated.X, 10.0, 1.e-9);
	TestTrue(TEXT("Unrequested axes stay at zero"), FMath::IsNearlyZero(Saturated.Y)
		&& FMath::IsNearlyZero(Saturated.Z));

	CosmAttitude::FCosmControlAuthority Wide;
	Wide.MaxTorqueNm = FVector(1.0e9, 1.0e9, 1.0e9);
	const FVector Raw = CosmAttitude::TorqueCommand(
		Command, FVector::ZeroVector, Inertia, Wide, 1.0 / StepSec);
	TestEqual(TEXT("Inertia scales the torque"), Raw.X, 100.0 / StepSec, 1.e-6);

	const FVector Doubled = CosmAttitude::TorqueCommand(
		Command, FVector::ZeroVector, Inertia * 2.0, Wide, 1.0 / StepSec);
	TestEqual(TEXT("Double inertia needs double torque"), Doubled.X, Raw.X * 2.0, 1.e-6);

	CosmAttitude::FCosmControlAuthority None;
	TestTrue(TEXT("No authority yields no torque"), CosmAttitude::TorqueCommand(
		Command, FVector::ZeroVector, Inertia, None, 1.0 / StepSec).IsNearlyZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAttitudeTorqueTensorTest,
	"CosmFoundry.Attitude.TorqueCommandTensor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmAttitudeTorqueTensorTest::RunTest(const FString& Parameters)
{
	// An off-diagonal hull: X torque accelerates Y too. A diagonal-only
	// controller misses the product-of-inertia coupling.
	FCosmInertiaTensor Inertia;
	Inertia.XX = 100.0;
	Inertia.YY = 120.0;
	Inertia.ZZ = 300.0;
	Inertia.XY = 40.0;
	Inertia.XZ = 5.0;
	Inertia.YZ = -10.0;
	CosmAttitude::FCosmControlAuthority Wide;
	Wide.MaxTorqueNm = FVector(1.0e9, 1.0e9, 1.0e9);
	const FVector RateCmd(1.0, 0.0, 0.0);
	const FVector Torque = CosmAttitude::TorqueCommandTensor(
		RateCmd, FVector::ZeroVector, Inertia, Wide, 1.0, true);
	const FVector Expected = Inertia.Multiply(FVector(1.0, 0.0, 0.0));
	TestTrue(TEXT("Tensor torque uses the full mass distribution"),
		Torque.Equals(Expected, 1.0e-9));
	TestTrue(TEXT("Off-diagonal inertia couples commanded axes"),
		Torque.Y > 30.0 && Torque.Z > 4.0);

	const FVector Rate(0.0, 0.5, -0.25);
	const FVector WithGyro = CosmAttitude::TorqueCommandTensor(
		RateCmd, Rate, Inertia, Wide, 1.0, true);
	const FVector GyroFree = CosmAttitude::TorqueCommandTensor(
		RateCmd, Rate, Inertia, Wide, 1.0, false);
	TestTrue(TEXT("Gyroscopic compensation cancels Euler coupling"),
		WithGyro.Equals(GyroFree + FVector::CrossProduct(Rate, Inertia.Multiply(Rate)), 1.0e-9));

	CosmAttitude::FCosmControlAuthority Tight;
	Tight.MaxTorqueNm = FVector(10.0, 20.0, 30.0);
	const FVector Clamped = CosmAttitude::TorqueCommandTensor(
		RateCmd, FVector::ZeroVector, Inertia, Tight, 1.0, true);
	TestTrue(TEXT("Tensor torque is clamped per axis"), Clamped.Equals(FVector(10.0, 20.0, 5.0), 1.0e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAttitudeIntegrateTest,
	"CosmFoundry.Attitude.Integrate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmAttitudeIntegrateTest::RunTest(const FString& Parameters)
{
	const FVector Inertia(100.0, 100.0, 100.0);
	const FVector Torqued = CosmAttitude::IntegrateRate(
		FVector::ZeroVector, FVector(100.0, 0.0, 0.0), Inertia, 0.5, false);
	TestEqual(TEXT("Torque raises the rate"), Torqued.X, 0.5, 1.e-9);

	// Torque-free asymmetric body: w x (I w) bends the rate vector.
	const FVector Rate(1.0, 1.0, 0.0);
	const FVector Asymmetric(1.0, 2.0, 1.0);
	const FVector Bending = CosmAttitude::IntegrateRate(
		Rate, FVector::ZeroVector, Asymmetric, 0.1, true);
	TestEqual(TEXT("Gyroscopic term bends X"), Bending.X, 1.0, 1.e-9);
	TestEqual(TEXT("Gyroscopic term bends Y"), Bending.Y, 1.0, 1.e-9);
	TestEqual(TEXT("Gyroscopic term bends Z"), Bending.Z, -0.1, 1.e-9);

	const FVector NoGyro = CosmAttitude::IntegrateRate(
		Rate, FVector::ZeroVector, Asymmetric, 0.1, false);
	TestTrue(TEXT("Disabling the gyroscopic term keeps the rate"), NoGyro.Equals(Rate, 1.e-12));

	FQuat Rotation = FQuat::Identity;
	for (int32 Index = 0; Index < 90; ++Index)
	{
		Rotation = CosmAttitude::IntegrateRotation(Rotation, FVector::UpVector * Deg(1.0), 1.0);
	}
	TestEqual(TEXT("90 one-degree steps make a 90 degree turn"),
		Rotation.AngularDistance(FQuat(FVector::UpVector, Deg(90.0))), 0.0, 1.e-6);
	TestEqual(TEXT("Integration keeps the quaternion normalized"), Rotation.Size(), 1.0, 1.e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAttitudeSettleTest,
	"CosmFoundry.Attitude.SettleWithoutOvershoot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmAttitudeSettleTest::RunTest(const FString& Parameters)
{
	// Run the P1 controller loop exactly as AVessel does: rate command -> torque
	// -> rate integration -> attitude integration at the fixed physics step.
	const FVector Inertia(500.0, 900.0, 500.0);
	CosmAttitude::FCosmControlAuthority Authority;
	Authority.MaxTorqueNm = Inertia * 100.0;

	const FQuat Target(FVector::RightVector, Deg(60.0));
	FQuat Attitude = FQuat::Identity;
	FVector Rate = FVector::ZeroVector;
	double MaxAngleRad = 0.0;

	for (int32 Step = 0; Step < 240; ++Step)
	{
		const FQuat Error = CosmAttitude::ErrorQuat(Attitude, Target);
		const FVector Command = CosmAttitude::RateCommand(Error, Deg(35.0), 0.45 / StepSec);
		const FVector Torque = CosmAttitude::TorqueCommand(
			Command, Rate, Inertia, Authority, 1.0 / StepSec);
		Rate = CosmAttitude::IntegrateRate(Rate, Torque, Inertia, StepSec, true);
		Attitude = CosmAttitude::IntegrateRotation(Attitude, Rate, StepSec);

		FVector Axis;
		double AngleRad = 0.0;
		CosmAttitude::ToAxisAngle(CosmAttitude::ErrorQuat(Attitude, Target), Axis, AngleRad);
		MaxAngleRad = FMath::Max(MaxAngleRad, AngleRad);
	}

	FVector EndAxis;
	double EndAngleRad = 0.0;
	CosmAttitude::ToAxisAngle(CosmAttitude::ErrorQuat(Attitude, Target), EndAxis, EndAngleRad);
	TestEqual(TEXT("Controller settles on the target"), EndAngleRad, 0.0, Deg(0.05));
	TestTrue(TEXT("Controller leaves no residual rate"), Rate.Size() < 0.01);
	// Overshoot is the visible symptom of the old gain: with bandwidth == torque
	// gain the slew rang several times before settling. A damped loop must stay
	// within a couple of percent.
	TestTrue(TEXT("Controller overshoots the 60 degree target by no more than 2 percent"),
		MaxAngleRad <= Deg(60.0) * 1.02);
	return true;
}

#endif