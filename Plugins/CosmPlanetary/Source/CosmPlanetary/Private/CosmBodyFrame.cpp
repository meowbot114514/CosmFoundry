#include "CosmBodyFrame.h"

#include "CosmBodyRotation.h"

FVector FCosmBodyFrame::AngularVelocityRadPerSec(double RotationPeriodSec, double AxialTiltDeg)
{
	if (!FMath::IsFinite(RotationPeriodSec) || RotationPeriodSec < 1.0
		|| !FMath::IsFinite(AxialTiltDeg))
	{
		return FVector::ZeroVector;
	}
	// The tilt rotates the pole about local +X, exactly like FCosmBodyRotation.
	const FQuat Tilt(FVector::ForwardVector, FMath::DegreesToRadians(AxialTiltDeg));
	const FVector Axis = Tilt.RotateVector(FVector::UpVector).GetSafeNormal();
	return Axis * (2.0 * UE_DOUBLE_PI / RotationPeriodSec);
}

FVector FCosmBodyFrame::SurfaceVelocityMps(
	const FVector& UniversePosM, const FVector& BodyCenterM,
	const FVector& AngularVelocityRadPerSec)
{
	// A real planet spins at ~1e-5 rad/s, which FVector::IsNearlyZero would
	// mistake for zero with its 1e-4 default tolerance.
	if (AngularVelocityRadPerSec.SizeSquared() <= 0.0)
	{
		return FVector::ZeroVector;
	}
	return FVector::CrossProduct(AngularVelocityRadPerSec, UniversePosM - BodyCenterM);
}

FVector FCosmBodyFrame::ToBodyFixed(
	const FVector& UniverseRelM, double RotationPeriodSec, double AxialTiltDeg, double UniverseTimeSec)
{
	// Inverse of the local->universe quaternion.
	const FQuat Spin = FCosmBodyRotation::Evaluate(RotationPeriodSec, AxialTiltDeg, UniverseTimeSec);
	return Spin.UnrotateVector(UniverseRelM);
}

FVector FCosmBodyFrame::ToInertial(
	const FVector& BodyFixedM, double RotationPeriodSec, double AxialTiltDeg, double UniverseTimeSec)
{
	const FQuat Spin = FCosmBodyRotation::Evaluate(RotationPeriodSec, AxialTiltDeg, UniverseTimeSec);
	return Spin.RotateVector(BodyFixedM);
}

double FCosmBodyFrame::TurnsIn(double ElapsedSec, double RotationPeriodSec)
{
	if (!FMath::IsFinite(ElapsedSec) || !FMath::IsFinite(RotationPeriodSec) || RotationPeriodSec < 1.0)
	{
		return 0.0;
	}
	const double Turns = ElapsedSec / RotationPeriodSec;
	return FMath::Fmod(Turns, 1.0) + (Turns < 0.0 ? 1.0 : 0.0);
}