#pragma once

#include "CoreMinimal.h"

/**
 * Planet spin model. Pure function of (period, tilt, universe time): no actor or
 * world access, so lighting, VAB site selection and the surface world can share
 * one implementation instead of each rotating the planet on its own.
 *
 * Convention: local +Z is the pole. Axial tilt rotates the pole about local +X.
 * The returned quaternion maps planet-local vectors into the universe frame.
 */
struct COSMPLANETARY_API FCosmBodyRotation
{
	/** Spin about local +Z. Period <= 0 or non-finite time returns identity. */
	static FQuat Spin(double RotationPeriodSec, double UniverseTimeSec);

	/**
	 * Axial tilt alone: the constant rotation that takes the body's equator
	 * frame into the universe frame. It does not depend on time, which is what
	 * makes it usable as an authoring frame (no daily phase, no surface speed).
	 */
	static FQuat Tilt(double AxialTiltDeg);

	/** Tilt * Spin, normalized. */
	static FQuat Evaluate(double RotationPeriodSec, double AxialTiltDeg, double UniverseTimeSec);
};