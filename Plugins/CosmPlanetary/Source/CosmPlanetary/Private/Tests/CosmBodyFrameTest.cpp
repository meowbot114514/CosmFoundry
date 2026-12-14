// Body-fixed frame and surface co-rotation (handoff 2026-12-13, S8a).
//
// Rotation defaults to off, but the frame math has to be correct before it can
// be switched on: a landed vessel must ride the surface (omega x r), and the
// body-fixed <-> inertial round trip must be exact.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmBodyFrame.h"
#include "CosmBodyRotation.h"

namespace
{
	constexpr EAutomationTestFlags FrameTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
	constexpr double EarthPeriodSec = 86400.0;
	constexpr double EarthRadiusM = 2000000.0;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmBodyFrameTest,
	"CosmFoundry.Planetary.BodyFrame",
	FrameTestFlags)

bool FCosmBodyFrameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// A static body has no angular velocity and no surface velocity.
	TestTrue(TEXT("A zero period is static"),
		FCosmBodyFrame::AngularVelocityRadPerSec(0.0, 0.0).IsNearlyZero());
	TestTrue(TEXT("A static body does not move its surface"),
		FCosmBodyFrame::SurfaceVelocityMps(FVector(EarthRadiusM, 0.0, 0.0), FVector::ZeroVector,
			FVector::ZeroVector).IsNearlyZero());

	// Untilted spin: omega points along +Z with magnitude 2*pi/T.
	const FVector Omega = FCosmBodyFrame::AngularVelocityRadPerSec(EarthPeriodSec, 0.0);
	AddInfo(FString::Printf(TEXT("Omega: (%.3e, %.3e, %.3e) rad/s"), Omega.X, Omega.Y, Omega.Z));
	TestTrue(TEXT("Omega points along the pole"),
		FMath::Abs(Omega.X) < 1.0e-12 && FMath::Abs(Omega.Y) < 1.0e-12 && Omega.Z > 0.0);
	TestTrue(TEXT("Omega magnitude is 2*pi/T"),
		FMath::IsNearlyEqual(Omega.Size(), 2.0 * UE_DOUBLE_PI / EarthPeriodSec, 1.0e-15));

	// Surface speed at the equator is omega * R (~145 m/s on a 2000 km world).
	const FVector EquatorPoint(EarthRadiusM, 0.0, 0.0);
	const FVector SurfaceVel = FCosmBodyFrame::SurfaceVelocityMps(
		EquatorPoint, FVector::ZeroVector, Omega);
	AddInfo(FString::Printf(TEXT("Equator surface speed: %.1f m/s"), SurfaceVel.Size()));
	TestTrue(TEXT("Equator surface speed is omega times radius"),
		FMath::IsNearlyEqual(SurfaceVel.Size(), Omega.Size() * EarthRadiusM, 1.0e-6));
	TestTrue(TEXT("Equator surface velocity is tangential (+Y for a +Z spin)"),
		FMath::Abs(SurfaceVel.Z) < 1.0e-9 && SurfaceVel.Y > 0.0);
	TestTrue(TEXT("The poles do not move"),
		FCosmBodyFrame::SurfaceVelocityMps(FVector(0.0, 0.0, EarthRadiusM), FVector::ZeroVector, Omega).IsNearlyZero(1.0e-9));

	// Tilt rotates the spin axis off +Z but keeps its magnitude.
	const FVector TiltedOmega = FCosmBodyFrame::AngularVelocityRadPerSec(EarthPeriodSec, 23.4);
	TestTrue(TEXT("Tilt keeps the spin magnitude"),
		FMath::IsNearlyEqual(TiltedOmega.Size(), Omega.Size(), 1.0e-12));
	TestTrue(TEXT("Tilt pulls the axis away from +Z"), TiltedOmega.Z < Omega.Z);
	AddInfo(FString::Printf(TEXT("Tilted omega: (%.3e, %.3e, %.3e)"), TiltedOmega.X, TiltedOmega.Y, TiltedOmega.Z));

	// Body-fixed <-> inertial round trip is exact and matches the rotation quat.
	const double Epoch = 12345.678;
	const FVector Local(1000.0, -2500.0, 500.0);
	const FVector Inertial = FCosmBodyFrame::ToInertial(Local, EarthPeriodSec, 23.4, Epoch);
	const FVector Back = FCosmBodyFrame::ToBodyFixed(Inertial, EarthPeriodSec, 23.4, Epoch);
	TestTrue(TEXT("Body-fixed round trip is exact"), Back.Equals(Local, 1.0e-9));
	const FQuat Spin = FCosmBodyRotation::Evaluate(EarthPeriodSec, 23.4, Epoch);
	TestTrue(TEXT("ToInertial agrees with the rotation quaternion"),
		Inertial.Equals(Spin.RotateVector(Local), 1.0e-9));

	// A point fixed in the body has an inertial velocity equal to omega x r.
	const double DtSec = 60.0;
	const FVector Later = FCosmBodyFrame::ToInertial(Local, EarthPeriodSec, 23.4, Epoch + DtSec);
	const FVector NumericVel = (Later - Inertial) / DtSec;
	const FVector AnalyticVel = FCosmBodyFrame::SurfaceVelocityMps(Inertial, FVector::ZeroVector,
		FCosmBodyFrame::AngularVelocityRadPerSec(EarthPeriodSec, 23.4));
	AddInfo(FString::Printf(TEXT("Numeric %.4f m/s vs analytic %.4f m/s"), NumericVel.Size(), AnalyticVel.Size()));
	TestTrue(TEXT("Rotation rate matches the analytic omega x r"),
		NumericVel.Equals(AnalyticVel, 1.0e-2));

	// Turns wrap within one period and stay positive for negative time.
	TestTrue(TEXT("One period is one turn"), FMath::IsNearlyEqual(FCosmBodyFrame::TurnsIn(EarthPeriodSec, EarthPeriodSec), 0.0, 1.0e-9));
	TestTrue(TEXT("Half a period is half a turn"), FMath::IsNearlyEqual(FCosmBodyFrame::TurnsIn(43200.0, EarthPeriodSec), 0.5, 1.0e-12));
	TestTrue(TEXT("Negative time stays in [0,1)"), FCosmBodyFrame::TurnsIn(-43200.0, EarthPeriodSec) >= 0.0
		&& FCosmBodyFrame::TurnsIn(-43200.0, EarthPeriodSec) < 1.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS