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
	const FVector& InertiaDiagonalLocalKgM2, bool bApplyAeroDamping, double DtSec)
{
	AngularVelocityLocalRadPerSec += (TorqueLocalNm / InertiaDiagonalLocalKgM2) * DtSec;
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
