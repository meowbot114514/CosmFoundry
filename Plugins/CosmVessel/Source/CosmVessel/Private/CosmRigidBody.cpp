#include "CosmRigidBody.h"
#include "CosmVesselDynamics.h"

void FCosmVesselFixedStepClock::Reset()
{
	AccumulatorSec = 0.0;
	DroppedSec = 0.0;
}

int32 FCosmVesselFixedStepClock::Advance(double FrameDeltaSec)
{
	if (!(StepSec > 0.0) || !FMath::IsFinite(StepSec))
	{
		return 0;
	}
	const double SafeMaxFrame = FMath::Max(MaxFrameSec, 0.0);
	double Delta = FMath::IsFinite(FrameDeltaSec) ? FMath::Max(FrameDeltaSec, 0.0) : 0.0;
	if (SafeMaxFrame > 0.0 && Delta > SafeMaxFrame)
	{
		DroppedSec += Delta - SafeMaxFrame;
		Delta = SafeMaxFrame;
	}
	AccumulatorSec += Delta;
	const int32 CapSteps = FMath::Max(MaxCatchupSteps, 1);
	const double MaxPending = StepSec * CapSteps;
	if (AccumulatorSec > MaxPending)
	{
		DroppedSec += AccumulatorSec - MaxPending;
		AccumulatorSec = MaxPending;
	}
	// The small epsilon absorbs frame/step floating-point error (e.g. 1/60 s
	// should be exactly two 1/120 s steps, not one-point-nine-nine-nine steps).
	const int32 Steps = FMath::Clamp(FMath::FloorToInt((AccumulatorSec + 1.0e-9) / StepSec), 0, CapSteps);
	AccumulatorSec = FMath::Max(0.0, AccumulatorSec - Steps * StepSec);
	if (AccumulatorSec >= StepSec)
	{
		// Floating-point residue after subtraction; drop it into the next step budget.
		AccumulatorSec = 0.0;
	}
	return Steps;
}

double FCosmVesselFixedStepClock::GetAlpha() const
{
	if (!(StepSec > 0.0) || !FMath::IsFinite(StepSec) || !FMath::IsFinite(AccumulatorSec))
	{
		return 0.0;
	}
	return FMath::Clamp(AccumulatorSec / StepSec, 0.0, 1.0);
}

FVector FCosmVesselRigidBodyState::GetCenterOfMassPositionM() const
{
	return PositionM + Attitude.RotateVector(CenterOfMassLocalM);
}

FVector FCosmVesselRigidBodyState::GetCenterOfMassVelocityMps() const
{
	return LinearVelocityMps + Attitude.RotateVector(
		FVector::CrossProduct(AngularVelocityLocalRadPerSec, CenterOfMassLocalM));
}

FVector FCosmVesselRigidBodyState::GetPointVelocityMps(const FVector& PointLocalM) const
{
	return LinearVelocityMps + Attitude.RotateVector(
		FVector::CrossProduct(AngularVelocityLocalRadPerSec, PointLocalM));
}

void FCosmVesselRigidBodyState::ClampAttitude()
{
	if (!Attitude.IsNormalized())
	{
		Attitude.Normalize();
	}
}

void FCosmVesselRigidBodyState::AdvanceTranslationSymplectic(const FVector& AccelerationInertialMps2, double DtSec)
{
	if (!(DtSec > 0.0))
	{
		return;
	}
	LinearVelocityMps += AccelerationInertialMps2 * DtSec;
	PositionM += LinearVelocityMps * DtSec;
}

void FCosmVesselRigidBodyState::AdvanceRotation(const FVector& TorqueLocalNm, bool bApplyAeroDamping, double DtSec)
{
	if (!(DtSec > 0.0))
	{
		return;
	}
	const TOptional<FQuat> Delta = FCosmVesselDynamics::AdvanceRotation(
		AngularVelocityLocalRadPerSec, TorqueLocalNm, InertiaLocalKgM2, InverseInertiaLocalKgM2,
		bApplyAeroDamping, DtSec);
	if (Delta.IsSet())
	{
		Attitude = (Attitude * Delta.GetValue()).GetNormalized();
	}
}

void FCosmVesselRigidBodyState::ApplyImpulseAtPointLocal(const FVector& ImpulseLocalNs, const FVector& PointLocalM)
{
	// Use a tight threshold: tiny resting-contact and block-solver impulses are
	// physically meaningful even when below FVector's default IsNearlyZero().
	if (ImpulseLocalNs.SizeSquared() <= 1.0e-24)
	{
		return;
	}
	const double SafeMass = FMath::Max(MassKg, UE_DOUBLE_SMALL_NUMBER);
	const FVector Arm = PointLocalM - CenterOfMassLocalM;
	const FVector DeltaOmegaLocal = InverseInertiaLocalKgM2.Multiply(FVector::CrossProduct(Arm, ImpulseLocalNs));
	const FVector DeltaVComLocal = ImpulseLocalNs / SafeMass;
	// Reference-origin velocity v_ref = v_com - w x c in body-local axes.
	const FVector DeltaVRefLocal = DeltaVComLocal - FVector::CrossProduct(DeltaOmegaLocal, CenterOfMassLocalM);
	AngularVelocityLocalRadPerSec += DeltaOmegaLocal;
	LinearVelocityMps += Attitude.RotateVector(DeltaVRefLocal);
}

namespace
{
	FVector SafeInterpolationVector(const FVector& Value, const FVector& Fallback)
	{
		return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z)
			? Value : Fallback;
	}

	FQuat SafeInterpolationQuaternion(const FQuat& Value)
	{
		if (!FMath::IsFinite(Value.W) || !FMath::IsFinite(Value.X)
			|| !FMath::IsFinite(Value.Y) || !FMath::IsFinite(Value.Z))
		{
			return FQuat::Identity;
		}
		const double SizeSq = Value.SizeSquared();
		if (SizeSq <= 1.0e-24 || !FMath::IsFinite(SizeSq))
		{
			return FQuat::Identity;
		}
		return Value.GetNormalized();
	}
}

FCosmVesselPose CosmInterpolatePose(
	const FCosmVesselPose& Previous, const FCosmVesselPose& Current, double Alpha)
{
	FCosmVesselPose Out;
	const double T = FMath::IsFinite(Alpha) ? FMath::Clamp(Alpha, 0.0, 1.0) : 0.0;
	const FVector PrevPosition = SafeInterpolationVector(Previous.PositionM, FVector::ZeroVector);
	const FVector CurrPosition = SafeInterpolationVector(Current.PositionM, PrevPosition);
	Out.PositionM = PrevPosition + (CurrPosition - PrevPosition) * T;
	const FQuat PrevRotation = SafeInterpolationQuaternion(Previous.Attitude);
	const FQuat CurrRotation = SafeInterpolationQuaternion(Current.Attitude);
	Out.Attitude = FQuat::Slerp(PrevRotation, CurrRotation, T).GetNormalized();
	return Out;
}
