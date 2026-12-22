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

namespace
{
	FVector RigidBodyAngularAccel(const FCosmInertiaTensor& Inertia,
		const FCosmInertiaTensor& InverseInertia, const FVector& Omega, const FVector& Torque)
	{
		const FVector Gyro = FVector::CrossProduct(Omega, Inertia.Multiply(Omega));
		return InverseInertia.Multiply(Torque - Gyro);
	}

	/** Right multiplication by the angular velocity quaternion, halved. */
	FQuat QuatDerivative(const FQuat& Attitude, const FVector& Omega)
	{
		const FQuat Spin(Omega.X, Omega.Y, Omega.Z, 0.0);
		const FQuat Product = Attitude * Spin;
		return FQuat(Product.X * 0.5, Product.Y * 0.5, Product.Z * 0.5, Product.W * 0.5);
	}
}

TOptional<FQuat> FCosmVesselDynamics::AdvanceRotation(
	FVector& AngularVelocityLocalRadPerSec, const FVector& TorqueLocalNm,
	const FCosmInertiaTensor& InertiaLocalKgM2,
	const FCosmInertiaTensor& InverseInertiaLocalKgM2,
	bool bApplyAeroDamping, double DtSec)
{
	if (DtSec <= 0.0)
	{
		return {};
	}
	FVector Omega = AngularVelocityLocalRadPerSec;
	FQuat Delta = FQuat::Identity;
	const auto Acceleration = [&](const FVector& W)
	{
		return RigidBodyAngularAccel(InertiaLocalKgM2, InverseInertiaLocalKgM2, W, TorqueLocalNm);
	};

	// RK4 on (omega, attitude increment). Intermediate attitudes are normalized
	// before use so the quaternion derivative sees a unit rotation.
	const FVector K1W = Acceleration(Omega);
	const FQuat K1Q = QuatDerivative(Delta, Omega);

	const FVector W2 = Omega + K1W * (0.5 * DtSec);
	const FQuat Q2 = FQuat(Delta.X + K1Q.X * (0.5 * DtSec), Delta.Y + K1Q.Y * (0.5 * DtSec),
		Delta.Z + K1Q.Z * (0.5 * DtSec), Delta.W + K1Q.W * (0.5 * DtSec)).GetNormalized();
	const FVector K2W = Acceleration(W2);
	const FQuat K2Q = QuatDerivative(Q2, W2);

	const FVector W3 = Omega + K2W * (0.5 * DtSec);
	const FQuat Q3 = FQuat(Delta.X + K2Q.X * (0.5 * DtSec), Delta.Y + K2Q.Y * (0.5 * DtSec),
		Delta.Z + K2Q.Z * (0.5 * DtSec), Delta.W + K2Q.W * (0.5 * DtSec)).GetNormalized();
	const FVector K3W = Acceleration(W3);
	const FQuat K3Q = QuatDerivative(Q3, W3);

	const FVector W4 = Omega + K3W * DtSec;
	const FQuat Q4 = FQuat(Delta.X + K3Q.X * DtSec, Delta.Y + K3Q.Y * DtSec,
		Delta.Z + K3Q.Z * DtSec, Delta.W + K3Q.W * DtSec).GetNormalized();
	const FVector K4W = Acceleration(W4);
	const FQuat K4Q = QuatDerivative(Q4, W4);

	const double Scale = DtSec / 6.0;
	Omega += (K1W + K2W * 2.0 + K3W * 2.0 + K4W) * Scale;
	Delta = FQuat(Delta.X + (K1Q.X + K2Q.X * 2.0 + K3Q.X * 2.0 + K4Q.X) * Scale,
		Delta.Y + (K1Q.Y + K2Q.Y * 2.0 + K3Q.Y * 2.0 + K4Q.Y) * Scale,
		Delta.Z + (K1Q.Z + K2Q.Z * 2.0 + K3Q.Z * 2.0 + K4Q.Z) * Scale,
		Delta.W + (K1Q.W + K2Q.W * 2.0 + K3Q.W * 2.0 + K4Q.W) * Scale).GetNormalized();
	if (bApplyAeroDamping)
	{
		Omega *= FMath::Exp(-1.4 * DtSec);
	}
	Omega = Omega.GetClampedToMaxSize(1.8);
	AngularVelocityLocalRadPerSec = Omega;
	if (Omega.SizeSquared() <= UE_DOUBLE_SMALL_NUMBER * UE_DOUBLE_SMALL_NUMBER)
	{
		return {};
	}
	return Delta;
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
