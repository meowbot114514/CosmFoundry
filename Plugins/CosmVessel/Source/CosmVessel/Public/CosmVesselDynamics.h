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

	/** Advance local angular velocity with the full tensor (Phase 1B).
	 *  Off-axis torque therefore excites the coupled axes. */
	static TOptional<FQuat> AdvanceRotation(
		FVector& AngularVelocityLocalRadPerSec, const FVector& TorqueLocalNm,
		const FCosmInertiaTensor& InverseInertiaLocalKgM2, bool bApplyAeroDamping, double DtSec);

	/** Advance local angular velocity with the legacy diagonal inertia model.
	 *  Returns a local attitude increment only when the vessel rotates. */
	static TOptional<FQuat> AdvanceRotation(
		FVector& AngularVelocityLocalRadPerSec, const FVector& TorqueLocalNm,
		const FVector& InertiaDiagonalLocalKgM2, bool bApplyAeroDamping, double DtSec);
};
