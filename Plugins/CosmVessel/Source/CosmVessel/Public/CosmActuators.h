#pragma once

#include "CoreMinimal.h"
#include "CosmRcs.h"

/**
 * Actuator authority for attitude control (handoff 2026-12-13, S3).
 *
 * SAS produces a torque request; this module says how much torque the ship can
 * actually make and which source would supply it:
 *
 *   gimbal  thrust-vector tilt while the current stage burns (fuel-bound)
 *   RCS     pure-torque jets, already requiring power and stage fuel
 *   wheel   reaction wheel / CMG, power-bound and momentum-limited
 *
 * Everything is a pure function of the inputs so the limits can be unit-tested
 * and displayed without touching the world.
 */
struct FCosmActuatorInputs
{
	/** Current applied engine thrust (N); 0 = engines off. */
	double ThrustN = 0.0;

	/** Thrust centre minus wet centre of mass (m, craft-local). */
	FVector ThrustArmM = FVector::ZeroVector;

	/** Gimbal range of the burning engines (radians). */
	double GimbalRangeRad = 0.0;

	TConstArrayView<FCosmRcsJet> Jets;
	FVector CenterOfMassM = FVector::ZeroVector;
	TConstArrayView<double> StageFuelKg;
	int32 CurrentStage = 0;

	double WheelTorqueNm = 0.0;
	double WheelMomentumCapacityNms = 0.0;
	FVector WheelMomentumNms = FVector::ZeroVector;

	bool bPowered = false;
};

struct FCosmActuatorAuthority
{
	FVector GimbalTorqueNm = FVector::ZeroVector;
	FVector RcsTorqueNm = FVector::ZeroVector;
	FVector WheelTorqueNm = FVector::ZeroVector;
	FVector MaxTorqueNm = FVector::ZeroVector;
	/** Stored momentum as a fraction of capacity per axis (0..1). */
	FVector WheelSaturation01 = FVector::ZeroVector;
	bool bPowered = false;
	bool bHasFuel = false;
	bool IsValid() const { return MaxTorqueNm.GetAbsMax() > 0.0; }
};

namespace CosmActuators
{
	/** Stored momentum restricts spin-up, never braking in the opposite direction. */
	COSMVESSEL_API void AllowWheelBraking(FCosmActuatorAuthority& Authority, const FVector& Momentum,
		const FVector& RequestedDirection, double RatedTorqueNm);
	COSMVESSEL_API FCosmActuatorAuthority ComputeAuthority(const FCosmActuatorInputs& Inputs);

	/**
	 * Per-axis clamp of a torque request. OutWheelTorqueNm receives the share
	 * the reaction wheel can supply, for momentum bookkeeping.
	 */
	COSMVESSEL_API FVector ClampTorque(
		const FCosmActuatorAuthority& Authority, const FVector& RequestedNm,
		FVector& OutWheelTorqueNm);

	/** Wheel momentum after a step; saturates at capacity and slowly bleeds off when idle. */
	COSMVESSEL_API FVector IntegrateWheelMomentum(
		const FVector& MomentumNms, const FVector& WheelTorqueNm,
		double CapacityNms, double DtSec);
}