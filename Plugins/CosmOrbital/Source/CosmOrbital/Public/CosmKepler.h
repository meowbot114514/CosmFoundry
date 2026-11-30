#pragma once

#include "CoreMinimal.h"
#include "CosmOrbitalTypes.h"

namespace CosmKepler
{
	/** Two-body state relative to the parent body (meters, m/s). */
	struct FOrbitalState
	{
		FVector PosM = FVector::ZeroVector;
		FVector VelMps = FVector::ZeroVector;
	};

	/**
	 * Solve the two-body state at universe time t. Elliptical and hyperbolic
	 * conics share the same element set: hyperbolas use a negative
	 * SemiMajorAxisM and Eccentricity > 1. This keeps vessel coasting on
	 * analytic rails while it crosses a moon's SOI on a flyby.
	 */
	COSMORBITAL_API bool SolveState(const FOrbitalElements& E, double ParentGM, double UniverseTimeSec, FOrbitalState& OutState);

	/**
	 * Orbital determination: convert a state (position + velocity relative to
	 * the parent) into elements. Returns elliptic elements for bound states and
	 * hyperbolic elements (negative a, e > 1) for escape/flyby states.
	 */
	COSMORBITAL_API bool StateToElements(const FVector& PosM, const FVector& VelMps, double ParentGM, double UniverseTimeSec, FOrbitalElements& OutElements);
}
