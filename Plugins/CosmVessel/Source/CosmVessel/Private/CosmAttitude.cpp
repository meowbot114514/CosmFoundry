#include "CosmAttitude.h"

namespace
{
	constexpr double MinAngleRad = 1.e-6;
	constexpr double MinInertia = 1.e-3;

	FQuat Sanitized(const FQuat& Quat)
	{
		return Quat.GetNormalized();
	}

	FQuat ShortestArc(FQuat Error)
	{
		if (Error.W < 0.0)
		{
			Error = FQuat(-Error.X, -Error.Y, -Error.Z, -Error.W);
		}
		return Error;
	}
}

FQuat CosmAttitude::ErrorQuat(const FQuat& Current, const FQuat& Desired)
{
	// Current maps body -> world, so Current^-1 * Desired is the body-frame
	// rotation that carries the current stack onto the desired one.
	const FQuat Error = Sanitized(Current).Inverse() * Sanitized(Desired);
	return Sanitized(ShortestArc(Error));
}

void CosmAttitude::ToAxisAngle(const FQuat& Error, FVector& OutAxis, double& OutAngleRad)
{
	const FQuat Q = ShortestArc(Sanitized(Error));
	const double W = FMath::Clamp(Q.W, -1.0, 1.0);
	OutAngleRad = 2.0 * FMath::Acos(W);
	const double SinHalf = FMath::Sqrt(FMath::Max(0.0, 1.0 - W * W));
	if (OutAngleRad < MinAngleRad || SinHalf < MinAngleRad)
	{
		OutAxis = FVector::ZeroVector;
		OutAngleRad = 0.0;
		return;
	}
	OutAxis = FVector(Q.X, Q.Y, Q.Z) / SinHalf;
}

FVector CosmAttitude::RateCommand(const FQuat& Error, double MaxRateRadPerSec, double AngleToRateGainPerSec)
{
	FVector Axis;
	double AngleRad = 0.0;
	ToAxisAngle(Error, Axis, AngleRad);
	if (AngleRad <= 0.0 || MaxRateRadPerSec <= 0.0)
	{
		return FVector::ZeroVector;
	}
	double Rate = MaxRateRadPerSec;
	if (AngleToRateGainPerSec > UE_DOUBLE_SMALL_NUMBER)
	{
		Rate = FMath::Min(Rate, AngleRad * AngleToRateGainPerSec);
	}
	return Axis * Rate;
}

FVector CosmAttitude::TorqueCommand(const FVector& RateCommand, const FVector& Rate,
	const FVector& InertiaKgM2, const FCosmControlAuthority& Authority, double RateGainPerSec)
{
	if (!Authority.IsValid())
	{
		return FVector::ZeroVector;
	}
	const FVector Error = RateCommand - Rate;
	const FVector Command = InertiaKgM2 * (Error * RateGainPerSec);
	const FVector Limit = Authority.MaxTorqueNm;
	return FVector(
		FMath::Clamp(Command.X, -FMath::Abs(Limit.X), FMath::Abs(Limit.X)),
		FMath::Clamp(Command.Y, -FMath::Abs(Limit.Y), FMath::Abs(Limit.Y)),
		FMath::Clamp(Command.Z, -FMath::Abs(Limit.Z), FMath::Abs(Limit.Z)));
}

FVector CosmAttitude::TorqueCommandTensor(const FVector& RateCommand, const FVector& Rate,
	const FCosmInertiaTensor& InertiaKgM2, const FCosmControlAuthority& Authority,
	double RateGainPerSec, bool bCompensateGyroscopic)
{
	if (!Authority.IsValid())
	{
		return FVector::ZeroVector;
	}
	const FVector Alpha = (RateCommand - Rate) * RateGainPerSec;
	FVector Command = InertiaKgM2.Multiply(Alpha);
	if (bCompensateGyroscopic)
	{
		// The rigid-body solver integrates I^-1 (tau - w x (I w)). Cancel the
		// gyroscopic term so the requested rate change is what the hull gets.
		Command += FVector::CrossProduct(Rate, InertiaKgM2.Multiply(Rate));
	}
	const FVector Limit = Authority.MaxTorqueNm;
	return FVector(
		FMath::Clamp(Command.X, -FMath::Abs(Limit.X), FMath::Abs(Limit.X)),
		FMath::Clamp(Command.Y, -FMath::Abs(Limit.Y), FMath::Abs(Limit.Y)),
		FMath::Clamp(Command.Z, -FMath::Abs(Limit.Z), FMath::Abs(Limit.Z)));
}

FVector CosmAttitude::IntegrateRate(const FVector& Rate, const FVector& TorqueNm,
	const FVector& InertiaKgM2, double Dt, bool bGyroscopic)
{
	if (Dt <= 0.0)
	{
		return Rate;
	}
	const FVector Inertia = InertiaKgM2.ComponentMax(FVector(MinInertia));
	FVector NetTorque = TorqueNm;
	if (bGyroscopic)
	{
		// Euler's equation: I*wdot = tau - w x (I*w).
		NetTorque -= FVector::CrossProduct(Rate, Inertia * Rate);
	}
	return Rate + (NetTorque / Inertia) * Dt;
}

FQuat CosmAttitude::IntegrateRotation(const FQuat& Current, const FVector& Rate, double Dt)
{
	const double SpeedRad = Rate.Size();
	const double StepRad = SpeedRad * Dt;
	if (StepRad < 1.e-12)
	{
		return Sanitized(Current);
	}
	return (Sanitized(Current) * FQuat(Rate / SpeedRad, StepRad)).GetNormalized();
}