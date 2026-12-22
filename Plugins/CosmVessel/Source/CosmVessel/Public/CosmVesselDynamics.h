#pragma once

#include "CoreMinimal.h"
#include "CosmInertia.h"

/** Duration shared by one manual-flight force evaluation and its translation substeps. */
struct FCosmVesselIntegrationSlice
{
	double DurationSec;
	int32 TranslationSubsteps;

	double GetTranslationSubstepSec() const { return DurationSec / TranslationSubsteps; }
};

/** Numerical integration for the existing in-game rigid vessel model. */
struct COSMVESSEL_API FCosmVesselDynamics
{
	static FCosmVesselIntegrationSlice MakeManualSlice(double RequestedSec, bool bUseGroundContact);

	/** Position, velocity and acceleration use the same body-relative inertial axes. */
	static void AdvanceTranslation(
		FVector& PositionRelM, FVector& VelocityRelMps, const FVector& AccelerationRelMps2, double DtSec);

	/**
	 * Advance local angular velocity with the full tensor and the gyroscopic term.
	 *
	 * Solves the rigid-body Euler equation I dw/dt + w x (I w) = tau in the body
	 * frame with RK4, and integrates the attitude increment over the same step.
	 * Without the gyroscopic term a torque-free asymmetric body drifts off its
	 * inertial angular momentum; RK4 keeps that conserved to machine precision.
	 * Aero damping and the angular-speed cap are applied at the end, as before.
	 */
	static TOptional<FQuat> AdvanceRotation(
		FVector& AngularVelocityLocalRadPerSec, const FVector& TorqueLocalNm,
		const FCosmInertiaTensor& InertiaLocalKgM2,
		const FCosmInertiaTensor& InverseInertiaLocalKgM2,
		bool bApplyAeroDamping, double DtSec);

	/**
	 * Legacy torque-only step: w += I^-1 tau dt, without the gyroscopic term.
	 * Kept for recorded parity tests and callers that only have the inverse.
	 */
	static TOptional<FQuat> AdvanceRotation(
		FVector& AngularVelocityLocalRadPerSec, const FVector& TorqueLocalNm,
		const FCosmInertiaTensor& InverseInertiaLocalKgM2, bool bApplyAeroDamping, double DtSec);

	/** Advance local angular velocity with the legacy diagonal inertia model.
	 *  Returns a local attitude increment only when the vessel rotates. */
	static TOptional<FQuat> AdvanceRotation(
		FVector& AngularVelocityLocalRadPerSec, const FVector& TorqueLocalNm,
		const FVector& InertiaDiagonalLocalKgM2, bool bApplyAeroDamping, double DtSec);
};
