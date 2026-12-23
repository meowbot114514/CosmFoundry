#pragma once

#include "CoreMinimal.h"
#include "CosmInertia.h"

/**
 * Fixed simulation-step accumulator (S24).
 *
 * Manual flight advances only in whole fixed steps; render frames add elapsed
 * simulation time and consume zero or more steps. The remaining fraction is the
 * render-interpolation alpha between the previous and current physics state.
 */
struct COSMVESSEL_API FCosmVesselFixedStepClock
{
	double StepSec = 1.0 / 120.0;
	double MaxFrameSec = 0.5;
	int32 MaxCatchupSteps = 60;
	double AccumulatorSec = 0.0;
	/** Simulation time discarded because a frame or backlog exceeded the caps. */
	double DroppedSec = 0.0;

	void Reset();

	/**
	 * Add one frame's simulation-time delta and return how many fixed steps to
	 * run now. Always leaves 0 <= AccumulatorSec < StepSec (except when StepSec
	 * is invalid).
	 */
	int32 Advance(double FrameDeltaSec);

	/** Remaining fraction of the next step in [0, 1). */
	double GetAlpha() const;
	double GetPendingSec() const { return AccumulatorSec; }
};

/**
 * One rigid body in the manual-flight solver frame (S24 pure core).
 *
 * Frame conventions:
 *  - PositionM / LinearVelocityMps are the state of the body's reference origin
 *    (vessel-local origin) in the parent body's inertial axes, in metres and m/s,
 *    relative to the parent body's centre. This matches the existing manual
 *    integrator's body-relative frame.
 *  - Attitude maps body-local axes to those inertial axes.
 *  - AngularVelocityLocalRadPerSec is expressed in body-local axes.
 *  - CenterOfMassLocalM and the inertia tensors are body-local; the tensors are
 *    about the centre of mass, matching FCosmVesselDynamics::AdvanceRotation.
 *
 * No UObject, world, actor or UI dependency is allowed in this file.
 */
struct COSMVESSEL_API FCosmVesselRigidBodyState
{
	FVector PositionM = FVector::ZeroVector;
	FVector LinearVelocityMps = FVector::ZeroVector;
	FQuat Attitude = FQuat::Identity;
	FVector AngularVelocityLocalRadPerSec = FVector::ZeroVector;
	FVector CenterOfMassLocalM = FVector::ZeroVector;
	double MassKg = 1.0;
	FCosmInertiaTensor InertiaLocalKgM2;
	FCosmInertiaTensor InverseInertiaLocalKgM2;

	/** Centre-of-mass position in the parent-body inertial frame. */
	FVector GetCenterOfMassPositionM() const;

	/** Centre-of-mass velocity in the parent-body inertial frame (includes w x c). */
	FVector GetCenterOfMassVelocityMps() const;

	/** Inertial velocity of the material point at a body-local position. */
	FVector GetPointVelocityMps(const FVector& PointLocalM) const;

	/** Normalise the attitude quaternion. */
	void ClampAttitude();

	/** Symplectic Euler translation: v += a dt, x += v dt (matches the legacy integrator). */
	void AdvanceTranslationSymplectic(const FVector& AccelerationInertialMps2, double DtSec);

	/**
	 * Advance angular velocity and attitude for one step using the existing
	 * RK4 gyroscopic rigid-body integrator. Updates Attitude by the local delta.
	 */
	void AdvanceRotation(const FVector& TorqueLocalNm, bool bApplyAeroDamping, double DtSec);

	/**
	 * Apply an impulse at a body-local point. The impulse is in body-local axes
	 * (N*s). Updates angular velocity about the centre of mass and the reference
	 * origin velocity consistently with v_ref = v_com - w x (R c).
	 */
	void ApplyImpulseAtPointLocal(const FVector& ImpulseLocalNs, const FVector& PointLocalM);
};

/** Rigid pose used by render interpolation and pose tests. */
struct COSMVESSEL_API FCosmVesselPose
{
	FVector PositionM = FVector::ZeroVector;
	FQuat Attitude = FQuat::Identity;
};

/**
 * Interpolate between two fixed-step poses: position lerp and shortest-arc
 * quaternion slerp. Alpha is clamped to [0,1]; non-finite alpha selects the
 * previous pose; non-normalized rotations are normalized before slerp.
 */
COSMVESSEL_API FCosmVesselPose CosmInterpolatePose(
	const FCosmVesselPose& Previous, const FCosmVesselPose& Current, double Alpha);
