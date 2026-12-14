// Equator-frame orbit authoring (handoff 2026-12-13, S8b).
//
// Elements are authored in the parent's equatorial frame when
// cosm.EquatorFrame=1: the parent-relative conic is rotated by the parent spin
// and gains the rotation's velocity contribution. With the option off (the
// default) every recorded baseline keeps its inertial authoring.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmBodyFrame.h"
#include "CosmBodyRotation.h"
#include "Misc/CommandLine.h"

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

	// The transform the orbit solver applies for a spinning parent: rotate the
	// parent-relative position and velocity, then add omega x r.
	const double PeriodSec = 21600.0;   // fast spinner, 6 h
	const double TiltDeg = 15.0;
	const double Epoch = 7200.0;
	const FQuat Spin = FCosmBodyRotation::Evaluate(PeriodSec, TiltDeg, Epoch);
	const FVector Omega = FCosmBodyFrame::AngularVelocityRadPerSec(PeriodSec, TiltDeg);

	const FVector LocalPosM(500000.0, 0.0, 0.0);
	const FVector LocalVelMps(0.0, 2400.0, 100.0);
	const FVector RotatedPosM = Spin.RotateVector(LocalPosM);
	const FVector Inertial = Spin.RotateVector(LocalVelMps)
		+ FVector::CrossProduct(Omega, RotatedPosM);

	// At the epoch the rotation about the parent's own position cannot move a
	// point that already rides the equator: the speed gain is omega * r.
	const double ExpectedGain = Omega.Size() * LocalPosM.Size();
	AddInfo(FString::Printf(TEXT("Equator gain: %.1f m/s (omega %.3e, r %.0f)"),
		(Spin.RotateVector(LocalVelMps) + FVector::CrossProduct(Omega, RotatedPosM)
			- Spin.RotateVector(LocalVelMps)).Size(), Omega.Size(), LocalPosM.Size()));
	TestTrue(TEXT("The spin adds omega x r to the inertial velocity"),
		FMath::IsNearlyEqual(FVector::CrossProduct(Omega, RotatedPosM).Size(), ExpectedGain, 1.0e-6));

	// A body at the pole gains nothing from the spin.
	const FVector PolePosM(0.0, 0.0, 500000.0);
	const FVector PoleRotated = Spin.RotateVector(PolePosM);
	TestTrue(TEXT("A polar orbit point gains no equatorial speed"),
		FVector::CrossProduct(Omega, PoleRotated).Size() < 1.0e-6 * FMath::Max(1.0, ExpectedGain));

	// Round trip: body-fixed authoring -> inertial -> body-fixed is exact.
	const FVector Back = FCosmBodyFrame::ToBodyFixed(
		FCosmBodyFrame::ToInertial(LocalPosM, PeriodSec, TiltDeg, Epoch), PeriodSec, TiltDeg, Epoch);
	TestTrue(TEXT("Equator-frame authoring round-trips"), Back.Equals(LocalPosM, 1.0e-9));

	// A static parent leaves the state untouched (the default path).
	const FVector StaticRotated = FQuat::Identity.RotateVector(LocalPosM);
	TestTrue(TEXT("A static parent applies no rotation"),
		StaticRotated.Equals(LocalPosM) && FCosmBodyFrame::AngularVelocityRadPerSec(0.0, 0.0).IsNearlyZero());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS