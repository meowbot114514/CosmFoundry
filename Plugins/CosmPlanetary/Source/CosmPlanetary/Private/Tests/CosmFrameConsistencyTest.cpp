// Frame consistency across the two rotation entry points (handoff S8c item 3).
//
// The planet actor is posed with FCosmBodyRotation::Evaluate while the vessel
// rides the surface with FCosmBodyFrame::AngularVelocityRadPerSec. Those must
// describe the same motion, otherwise a spinning world and a co-rotating ship
// drift apart. This test pins the equivalence and the body-fixed invariance.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmBodyFrame.h"
#include "CosmBodyRotation.h"

namespace
{
	constexpr EAutomationTestFlags FrameConsistencyFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmFrameConsistencyTest,
	"CosmFoundry.Planetary.FrameConsistency",
	FrameConsistencyFlags)

bool FCosmFrameConsistencyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const double SpinPeriodSec = 43200.0;   // 12 h, fast enough to see motion
	const double TiltDeg = 20.0;
	const double Epoch = 3600.0;
	const double DtSec = 120.0;

	const FQuat SpinNow = FCosmBodyRotation::Evaluate(SpinPeriodSec, TiltDeg, Epoch);
	const FQuat SpinLater = FCosmBodyRotation::Evaluate(SpinPeriodSec, TiltDeg, Epoch + DtSec);
	const FVector Omega = FCosmBodyFrame::AngularVelocityRadPerSec(SpinPeriodSec, TiltDeg);

	// 1) Quaternion step vs angular velocity: rotating by dq and integrating
	//    omega * dt must land on the same orientation.
	const FVector SurfacePointM(0.0, 1000000.0, 250000.0);
	const FVector ByQuat = SpinLater.RotateVector(SurfacePointM);
	// A single Euler step traces a chord, so compare the velocity it implies
	// over a short step instead of the chord itself.
	constexpr double ProbeDtSec = 0.05;
	const FVector QuatStep = FCosmBodyRotation::Evaluate(SpinPeriodSec, TiltDeg, Epoch + ProbeDtSec)
		.RotateVector(SurfacePointM);
	const FVector NumericVel = (QuatStep - SpinNow.RotateVector(SurfacePointM)) / ProbeDtSec;
	const FVector AnalyticVel = FCosmBodyFrame::SurfaceVelocityMps(
		SpinNow.RotateVector(SurfacePointM), FVector::ZeroVector, Omega);
	const double VelDriftMps = FVector::Dist(NumericVel, AnalyticVel);
	AddInfo(FString::Printf(TEXT("Quaternion path vs omega x r: %.6f m/s (%.0f s chord would drift %.1f m)"),
		VelDriftMps, DtSec, FVector::Dist(ByQuat, SpinNow.RotateVector(SurfacePointM))));
	TestTrue(TEXT("The two rotation entries agree on the surface velocity"), VelDriftMps < 0.05);

	// 2) Body-fixed invariance: a point attached to the surface keeps its local
	//    coordinates no matter how much universe time passes.
	const FVector BodyFixed = FCosmBodyFrame::ToBodyFixed(
		SpinNow.RotateVector(SurfacePointM), SpinPeriodSec, TiltDeg, Epoch);
	for (const double Step : {1.0, 600.0, 86400.0, 3.0 * 86400.0})
	{
		const FVector Universe = FCosmBodyFrame::ToInertial(BodyFixed, SpinPeriodSec, TiltDeg, Epoch + Step);
		const FVector BackLocal = FCosmBodyFrame::ToBodyFixed(Universe, SpinPeriodSec, TiltDeg, Epoch + Step);
		TestTrue(*FString::Printf(TEXT("Body-fixed point is invariant after %.0f s"), Step),
			BackLocal.Equals(BodyFixed, 1.0e-6));
	}

	// 3) A static world leaves both entries at identity/zero.
	TestTrue(TEXT("A static, untilted world does not rotate the scene"),
		FCosmBodyRotation::Evaluate(0.0, 0.0, Epoch).Equals(FQuat::Identity, 1.0e-12));
	TestTrue(TEXT("A static world has no surface velocity"),
		FCosmBodyFrame::AngularVelocityRadPerSec(0.0, TiltDeg).IsNearlyZero());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS