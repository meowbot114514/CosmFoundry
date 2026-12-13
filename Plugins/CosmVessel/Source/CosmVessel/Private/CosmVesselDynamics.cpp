#include "CosmVesselDynamics.h"

FCosmVesselIntegrationSlice FCosmVesselDynamics::MakeManualSlice(double RequestedSec, bool bUseGroundContact)
{
	constexpr double MaxSubstepSec = 1.0 / 120.0;
	constexpr int32 MaxSubsteps = 16;
	const double DurationSec = bUseGroundContact
		? FMath::Min(RequestedSec, MaxSubstepSec * MaxSubsteps)
		: FMath::Min(RequestedSec, 0.5);
	const int32 Substeps = FMath::Clamp(
		FMath::CeilToInt32(static_cast<float>(DurationSec / MaxSubstepSec)), 1, MaxSubsteps);
	return {DurationSec, Substeps};
}

void FCosmVesselDynamics::AdvanceTranslation(
	FVector& PositionRelM, FVector& VelocityRelMps, const FVector& AccelerationRelMps2, double DtSec)
{
	VelocityRelMps += AccelerationRelMps2 * DtSec;
	PositionRelM += VelocityRelMps * DtSec;
}

TOptional<FQuat> FCosmVesselDynamics::AdvanceRotation(
	FVector& AngularVelocityLocalRadPerSec, const FVector& TorqueLocalNm,
	const FCosmInertiaTensor& InverseInertiaLocalKgM2, bool bApplyAeroDamping, double DtSec)
{
	AngularVelocityLocalRadPerSec += InverseInertiaLocalKgM2.Multiply(TorqueLocalNm) * DtSec;
	if (bApplyAeroDamping)
	{
		AngularVelocityLocalRadPerSec *= FMath::Exp(-1.4 * DtSec);
	}
	AngularVelocityLocalRadPerSec = AngularVelocityLocalRadPerSec.GetClampedToMaxSize(1.8);
	const double AngularSpeedRadPerSec = AngularVelocityLocalRadPerSec.Size();
	if (AngularSpeedRadPerSec > UE_DOUBLE_SMALL_NUMBER)
	{
		return FQuat(AngularVelocityLocalRadPerSec / AngularSpeedRadPerSec, AngularSpeedRadPerSec * DtSec);
	}
	return {};
}

TOptional<FQuat> FCosmVesselDynamics::AdvanceRotation(
	FVector& AngularVelocityLocalRadPerSec, const FVector& TorqueLocalNm,
	const FVector& InertiaDiagonalLocalKgM2, bool bApplyAeroDamping, double DtSec)
{
	const FVector Safe = InertiaDiagonalLocalKgM2.ComponentMax(FVector(UE_DOUBLE_SMALL_NUMBER));
	const FCosmInertiaTensor Inverse = FCosmInertiaTensor::FromDiagonal(
		FVector(1.0 / Safe.X, 1.0 / Safe.Y, 1.0 / Safe.Z));
	return AdvanceRotation(
		AngularVelocityLocalRadPerSec, TorqueLocalNm, Inverse, bApplyAeroDamping, DtSec);
}
