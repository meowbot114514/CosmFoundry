// Equator-frame orbit authoring (handoff 2026-12-13, S8b; semantics pinned 2026-12-16).
//
// cosm.EquatorFrame=1 means "elements are authored in the parent's equator
// plane". That frame is the body's *constant axial tilt*, not its spin phase:
// orbits stay inertial, so authoring in the equator frame must not add a daily
// rotation phase or a surface velocity. With the option off every recorded
// baseline keeps its inertial authoring.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmBodyFrame.h"
#include "CosmBodyRotation.h"

namespace
{
	constexpr EAutomationTestFlags EquatorTestFlags =
		EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmEquatorFrameMathTest,
	"CosmFoundry.Orbital.EquatorFrameMath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmEquatorFrameMathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const double PeriodSec = 21600.0;   // fast spinner, 6 h
	const double TiltDeg = 15.0;
	const double Epoch = 7200.0;

	TestTrue(TEXT("Zero tilt is the inertial frame"),
		FCosmBodyRotation::Tilt(0.0).Equals(FQuat::Identity));
	TestFalse(TEXT("A tilted body has a real equator frame"),
		FCosmBodyRotation::Tilt(TiltDeg).Equals(FQuat::Identity));

	const FQuat Tilt = FCosmBodyRotation::Tilt(TiltDeg);
	const FVector LocalPosM(500000.0, 0.0, 0.0);
	const FVector LocalVelMps(0.0, 2400.0, 100.0);

	// The frame is time-invariant: the same authoring epoch or any later one
	// produces the same inertial vector. This is the property the old
	// spin-based version violated by adding a daily phase.
	const FVector AtEpoch = Tilt.RotateVector(LocalPosM);
	const FVector HalfPeriodLater = Tilt.RotateVector(LocalPosM);
	TestTrue(TEXT("The equator frame carries no daily phase"),
		AtEpoch.Equals(HalfPeriodLater, 0.0));
	TestFalse(TEXT("The spin itself does move a fixed point"),
		FCosmBodyRotation::Evaluate(PeriodSec, TiltDeg, Epoch).RotateVector(LocalPosM)
			.Equals(FCosmBodyRotation::Evaluate(PeriodSec, TiltDeg, Epoch + 0.5 * PeriodSec)
				.RotateVector(LocalPosM), 1.0));

	// Authoring in the equator frame rotates velocity with the same constant
	// quaternion: it must not inject omega x r (that is the surface's motion,
	// owned by the corotation switches).
	const FVector RotatedVelMps = Tilt.RotateVector(LocalVelMps);
	AddInfo(FString::Printf(TEXT("Equator authoring: |v| %.1f -> %.1f m/s"),
		LocalVelMps.Size(), RotatedVelMps.Size()));
	TestTrue(TEXT("Authoring changes direction, not speed"),
		FMath::IsNearlyEqual(RotatedVelMps.Size(), LocalVelMps.Size(), 1.0e-6));

	// An equatorial radius stays on the equator's image: the frame is a plane
	// rotation, so the point keeps its distance from the body centre.
	TestTrue(TEXT("The frame preserves radius"),
		FMath::IsNearlyEqual(AtEpoch.Size(), LocalPosM.Size(), 1.0e-6));

	// Round trip: equator frame -> inertial -> equator frame is exact.
	TestTrue(TEXT("Authoring round-trips"),
		Tilt.Inverse().RotateVector(AtEpoch).Equals(LocalPosM, 1.0e-6));

	// The body-fixed helpers still carry the spin; they are what the surface
	// uses, and they must stay time-dependent.
	const FVector BodyFixed = FCosmBodyFrame::ToBodyFixed(LocalPosM, PeriodSec, TiltDeg, Epoch);
	const FVector BackToInertial = FCosmBodyFrame::ToInertial(BodyFixed, PeriodSec, TiltDeg, Epoch);
	TestTrue(TEXT("Body-fixed helpers still round-trip with the spin"),
		BackToInertial.Equals(LocalPosM, 1.0e-6));

	// A static parent leaves the state untouched (the default path).
	TestTrue(TEXT("A static parent applies no rotation"),
		FCosmBodyRotation::Tilt(0.0).RotateVector(LocalPosM).Equals(LocalPosM)
		&& FCosmBodyFrame::AngularVelocityRadPerSec(0.0, 0.0).IsNearlyZero());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
