#pragma once

#include "CoreMinimal.h"

/**
 * Body-fixed / inertial frame helpers for a spinning planet (handoff S8a).
 *
 * Conventions match FCosmBodyRotation: planet-local +Z is the pole, the spin
 * quaternion maps planet-local into the universe frame. Everything here is a
 * pure function so lighting, surface physics, maps and tests share one frame
 * definition instead of each inventing its own.
 */
struct COSMPLANETARY_API FCosmBodyFrame
{
	/** Angular velocity vector in the universe frame (rad/s), zero when static. */
	static FVector AngularVelocityRadPerSec(double RotationPeriodSec, double AxialTiltDeg);

	/** Velocity of a point rigidly attached to the spinning body (m/s). */
	static FVector SurfaceVelocityMps(
		const FVector& UniversePosM, const FVector& BodyCenterM,
		const FVector& AngularVelocityRadPerSec);

	/** Universe position -> body-fixed offset from the body centre. */
	static FVector ToBodyFixed(
		const FVector& UniverseRelM, double RotationPeriodSec, double AxialTiltDeg, double UniverseTimeSec);

	/** Body-fixed offset -> universe position relative to the body centre. */
	static FVector ToInertial(
		const FVector& BodyFixedM, double RotationPeriodSec, double AxialTiltDeg, double UniverseTimeSec);

	/** Degrees of rotation accumulated in one period; used by map heading tests. */
	static double TurnsIn(double ElapsedSec, double RotationPeriodSec);
};