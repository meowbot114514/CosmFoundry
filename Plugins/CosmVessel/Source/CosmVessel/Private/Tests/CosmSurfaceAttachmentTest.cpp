// Body-fixed surface attachment (handoff 2026-12-16, S8f).
//
// A parked vessel is bolted to a rotating body. Its authoritative state is the
// body-fixed anchor, so position, velocity and attitude are pure functions of
// universe time: no integration error accumulates, and the anchor never slides
// across the ground as the body turns.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmBodyFrame.h"
#include "CosmBodyRotation.h"
#include "CosmSurfaceAttachment.h"

namespace
{
	constexpr EAutomationTestFlags AttachmentTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	constexpr double AttachmentPeriodSec = 21600.0;   // 6 h spinner
	constexpr double AttachmentTiltDeg = 15.0;
	constexpr double AttachmentEpochSec = 7200.0;
	constexpr double AttachmentRadiusM = 600000.0;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSurfaceAttachmentMathTest,
	"CosmFoundry.Vessel.SurfaceAttachmentMath",
	AttachmentTestFlags)

bool FCosmSurfaceAttachmentMathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmBodyHandle Body;
	Body.Handle = 7;

	const FVector Omega = FCosmBodyFrame::AngularVelocityRadPerSec(AttachmentPeriodSec, AttachmentTiltDeg);
	TestTrue(TEXT("The test body really spins"), Omega.SizeSquared() > 0.0);

	// A vessel parked on the equator: capture keeps it parked (u = 0), and the
	// anchor is body-fixed, so evaluating later rotates it with the body.
	CosmAttachment::FCosmInertialState Parked;
	Parked.RelPosM = FVector(AttachmentRadiusM, 0.0, 0.0);
	const FCosmSurfaceAttachment Anchor = CosmAttachment::Capture(
		Body, Parked, AttachmentPeriodSec, AttachmentTiltDeg, AttachmentEpochSec);
	TestTrue(TEXT("A parked anchor starts with no surface speed"),
		CosmAttachment::SurfaceSpeedMps(Anchor) < 1.0e-9);

	const auto AtEpoch = CosmAttachment::Evaluate(Anchor, AttachmentPeriodSec, AttachmentTiltDeg, AttachmentEpochSec);
	TestTrue(TEXT("Evaluating at the capture epoch reproduces the position"),
		AtEpoch.RelPosM.Equals(Parked.RelPosM, 1.0e-6));
	TestTrue(TEXT("A parked vessel still carries the surface velocity"),
		FMath::IsNearlyEqual(AtEpoch.RelVelMps.Size(), Omega.Size() * AttachmentRadiusM, 1.0e-3));

	const double LaterSec = AttachmentEpochSec + 0.25 * AttachmentPeriodSec;
	const auto Later = CosmAttachment::Evaluate(Anchor, AttachmentPeriodSec, AttachmentTiltDeg, LaterSec);
	TestTrue(TEXT("The vessel stays the same distance from the body centre"),
		FMath::IsNearlyEqual(Later.RelPosM.Size(), AttachmentRadiusM, 1.0e-6));
	TestFalse(TEXT("A quarter turn moves it in universe space"),
		Later.RelPosM.Equals(AtEpoch.RelPosM, 1.0));

	// The anchor itself is unchanged: re-capturing the later state returns the
	// same body-fixed numbers. This is the property that stops ground sliding.
	const FCosmSurfaceAttachment ReCaptured = CosmAttachment::Capture(
		Body, Later, AttachmentPeriodSec, AttachmentTiltDeg, LaterSec);
	TestTrue(TEXT("The body-fixed position is invariant over time"),
		ReCaptured.BodyFixedPosM.Equals(Anchor.BodyFixedPosM, 1.0e-6));
	TestTrue(TEXT("The body-fixed attitude is invariant over time"),
		ReCaptured.BodyFixedAttitude.Equals(Anchor.BodyFixedAttitude, 1.0e-9));

	// One full period returns to exactly the same universe position.
	const auto NextPeriod = CosmAttachment::Evaluate(
		Anchor, AttachmentPeriodSec, AttachmentTiltDeg, AttachmentEpochSec + AttachmentPeriodSec);
	AddInfo(FString::Printf(TEXT("One period drift: %.3e m"),
		(NextPeriod.RelPosM - AtEpoch.RelPosM).Size()));
	TestTrue(TEXT("A full rotation returns to the same universe position"),
		NextPeriod.RelPosM.Equals(AtEpoch.RelPosM, 1.0e-3));

	// Pole vs equator: the same anchor at the pole carries no spin speed.
	CosmAttachment::FCosmInertialState Pole;
	Pole.RelPosM = FCosmBodyRotation::Tilt(AttachmentTiltDeg).RotateVector(FVector(0.0, 0.0, AttachmentRadiusM));
	const auto PoleState = CosmAttachment::Evaluate(
		CosmAttachment::Capture(Body, Pole, AttachmentPeriodSec, AttachmentTiltDeg, AttachmentEpochSec),
		AttachmentPeriodSec, AttachmentTiltDeg, AttachmentEpochSec);
	TestTrue(TEXT("A polar anchor has no spin speed"),
		PoleState.RelVelMps.Size() < 1.0e-6 * FMath::Max(1.0, Omega.Size() * AttachmentRadiusM));

	// Attitude rides with the body: the body-fixed attitude is constant while
	// the universe attitude turns.
	CosmAttachment::FCosmInertialState Tilted;
	Tilted.RelPosM = FVector(AttachmentRadiusM, 0.0, 0.0);
	Tilted.Attitude = FQuat(FVector::RightVector, FMath::DegreesToRadians(10.0));
	const FCosmSurfaceAttachment AttitudeAnchor = CosmAttachment::Capture(
		Body, Tilted, AttachmentPeriodSec, AttachmentTiltDeg, AttachmentEpochSec, FVector(5.0, 0.0, 0.0));
	const auto AttitudeLater = CosmAttachment::Evaluate(
		AttitudeAnchor, AttachmentPeriodSec, AttachmentTiltDeg, LaterSec);
	TestFalse(TEXT("The universe attitude turns with the body"),
		AttitudeLater.Attitude.Equals(Tilted.Attitude, 1.0e-6));
	TestTrue(TEXT("A moving anchor reports its surface speed"),
		FMath::IsNearlyEqual(CosmAttachment::SurfaceSpeedMps(AttitudeAnchor), 5.0, 1.0e-9));

	// A static body is the identity case: nothing rotates, nothing gains speed.
	const FCosmSurfaceAttachment StaticAnchor = CosmAttachment::Capture(
		Body, Parked, 0.0, 0.0, AttachmentEpochSec);
	const auto StaticState = CosmAttachment::Evaluate(StaticAnchor, 0.0, 0.0, AttachmentEpochSec + 12345.0);
	TestTrue(TEXT("A static body leaves the anchor exactly where it was"),
		StaticState.RelPosM.Equals(Parked.RelPosM, 1.0e-9)
		&& StaticState.RelVelMps.IsNearlyZero(1.0e-12));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
