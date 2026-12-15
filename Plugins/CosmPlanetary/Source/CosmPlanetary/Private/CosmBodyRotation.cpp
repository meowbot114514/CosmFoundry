#include "CosmBodyRotation.h"

namespace
{
	constexpr double MinPeriodSec = 1.0;
}

FQuat FCosmBodyRotation::Spin(double RotationPeriodSec, double UniverseTimeSec)
{
	if (RotationPeriodSec < MinPeriodSec || !FMath::IsFinite(UniverseTimeSec))
	{
		return FQuat::Identity;
	}

	// Wrap before scaling so a long-running universe time keeps its precision.
	double Turns = FMath::Fmod(UniverseTimeSec / RotationPeriodSec, 1.0);
	if (Turns < 0.0)
	{
		Turns += 1.0;
	}
	return FQuat(FVector::UpVector, Turns * 2.0 * UE_DOUBLE_PI);
}

FQuat FCosmBodyRotation::Tilt(double AxialTiltDeg)
{
	if (!FMath::IsFinite(AxialTiltDeg) || AxialTiltDeg == 0.0)
	{
		return FQuat::Identity;
	}
	return FQuat(FVector::ForwardVector, FMath::DegreesToRadians(AxialTiltDeg)).GetNormalized();
}

FQuat FCosmBodyRotation::Evaluate(double RotationPeriodSec, double AxialTiltDeg,
	double UniverseTimeSec)
{
	return (Tilt(AxialTiltDeg) * Spin(RotationPeriodSec, UniverseTimeSec)).GetNormalized();
}