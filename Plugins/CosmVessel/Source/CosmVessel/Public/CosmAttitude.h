#pragma once

#include "CoreMinimal.h"
#include "CosmInertia.h"

/**
 * Torque-domain attitude math shared by the flight integrator and its tests.
 *
 * The vessel consumes this module so that SAS, stick input and autopilots all
 * follow one path:
 *
 *   error quaternion -> rate command -> body torque -> angular velocity -> attitude
 *
 * Every function is a pure function of its arguments (no world or actor
 * access), so the behaviour can be unit-tested and replayed at a fixed step.
 * Directions are craft-local unless stated otherwise.
 */
namespace CosmAttitude
{
	/** Per-axis torque limit in craft-local axes, N·m. A zero axis has no authority. */
	struct FCosmControlAuthority
	{
		FVector MaxTorqueNm = FVector::ZeroVector;

		bool IsValid() const { return MaxTorqueNm.GetAbsMax() > 0.0; }
	};

	/** Shortest-arc rotation that takes Current to Desired, expressed in body axes. */
	COSMVESSEL_API FQuat ErrorQuat(const FQuat& Current, const FQuat& Desired);

	/** Unit axis and angle (0..pi) of an error quaternion. Angle 0 clears the axis. */
	COSMVESSEL_API void ToAxisAngle(const FQuat& Error, FVector& OutAxis, double& OutAngleRad);

	/**
	 * Rate command toward the target: axis * min(MaxRate, Angle / StepSec).
	 * Dividing by the step makes the last substep land exactly on the target
	 * instead of overshooting, which matches the legacy constant-rate slew.
	 */
	/**
 * Angle error to rate command. The third argument is the closed-loop bandwidth,
 * not the step length: passing 1/dt makes the rate loop chase a target that moves
 * as fast as the torque loop can correct, which is a marginally damped double
 * integrator and slews with several rings. A bandwidth below the torque gain
 * gives the usual second-order response, damping ratio about 0.5*sqrt(K/k).
 */
COSMVESSEL_API FVector RateCommand(const FQuat& Error, double MaxRateRadPerSec, double AngleToRateGainPerSec);

	/**
	 * Inertia-scaled rate-error torque, clamped per axis by Authority.
	 * With RateGainPerSec = 1/Dt the applied torque changes the rate to the
	 * command within one step when the authority allows it; lower gains give
	 * the actuator lag expected from real gimbals or RCS.
	 */
	COSMVESSEL_API FVector TorqueCommand(const FVector& RateCommand, const FVector& Rate,
		const FVector& InertiaKgM2, const FCosmControlAuthority& Authority, double RateGainPerSec);

	/**
	 * Full mass-distribution form of the rate-error torque: I * alpha plus
	 * gyroscopic compensation so the rigid-body solver's Euler term does not
	 * bend an asymmetric hull off the commanded axis. Per-axis clamp applies
	 * after the tensor multiply.
	 */
	COSMVESSEL_API FVector TorqueCommandTensor(const FVector& RateCommand, const FVector& Rate,
		const FCosmInertiaTensor& InertiaKgM2, const FCosmControlAuthority& Authority,
		double RateGainPerSec, bool bCompensateGyroscopic = true);

	/** Rate integration with a diagonal inertia; optional gyroscopic term. */
	COSMVESSEL_API FVector IntegrateRate(const FVector& Rate, const FVector& TorqueNm,
		const FVector& InertiaKgM2, double Dt, bool bGyroscopic = true);

	/** Apply a body rate over Dt to an orientation (q * dq, normalized). */
	COSMVESSEL_API FQuat IntegrateRotation(const FQuat& Current, const FVector& Rate, double Dt);
}