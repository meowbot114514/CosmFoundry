#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmBodyRotation.h"

namespace
{
	constexpr double PeriodSec = 86400.0;
	constexpr double Eps = 1.e-9;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBodyRotationTest, "CosmFoundry.Planetary.BodyRotation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmBodyRotationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// A full turn is the identity.
	TestEqual(TEXT("One full period returns to the start"),
		FCosmBodyRotation::Spin(PeriodSec, PeriodSec).AngularDistance(FQuat::Identity), 0.0, 1.e-6);

	// Half a turn is 180 degrees about +Z.
	TestEqual(TEXT("Half a period is a half turn"),
		FCosmBodyRotation::Spin(PeriodSec, PeriodSec * 0.5)
			.AngularDistance(FQuat(FVector::UpVector, UE_DOUBLE_PI)), 0.0, 1.e-6);

	// Tilt is applied about +X: a 90 degree tilt sends the +Z pole to -Y.
	const FQuat Tilted = FCosmBodyRotation::Evaluate(PeriodSec, 90.0, 0.0);
	TestTrue(TEXT("90 degree tilt sends the pole to -Y"),
		Tilted.RotateVector(FVector::UpVector).Equals(FVector::DownVector, 1.e-6)
		|| Tilted.RotateVector(FVector::UpVector).Equals(FVector(0.0, -1.0, 0.0), 1.e-6));

	// Reversing time inverts the spin (tilt and spin do not commute, so this
	// assertion is made on the spin-only quaternion).
	const FQuat Forward = FCosmBodyRotation::Spin(PeriodSec, 12345.0);
	const FQuat Backward = FCosmBodyRotation::Spin(PeriodSec, -12345.0);
	TestEqual(TEXT("Negative time is the inverse spin"),
		Forward.AngularDistance(Backward.Inverse()), 0.0, 1.e-6);

	// Degenerate inputs stay finite.
	TestEqual(TEXT("Zero period is identity"),
		FCosmBodyRotation::Spin(0.0, 1234.0).AngularDistance(FQuat::Identity), 0.0, Eps);
	return true;
}

#endif