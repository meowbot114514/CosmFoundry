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

	/** Next crossing of a true anomaly (rad), at or after EarliestSec on a bound parent-centred orbit. */
	COSMORBITAL_API bool NextTrueAnomalyTime(const FOrbitalElements& E, double ParentGM, double AnomalyRad,
		double EarliestSec, double& OutUniverseSec);
	/** Next passage over the projection of a parent-frame direction onto a bound orbit's plane. */
	COSMORBITAL_API bool NextDirectionTime(const FOrbitalElements& E, double ParentGM, const FVector& Direction,
		double EarliestSec, double& OutUniverseSec);

	/**
	 * Seconds from FromTimeSec to the next inbound crossing of TargetRadiusM on
	 * an elliptic or hyperbolic conic (parent-relative metres). Returns false
	 * when the trajectory never reaches that radius on an inbound leg (periapsis
	 * above the target, or a hyperbolic outbound leg). OutTimeSec is 0 when the
	 * state at FromTimeSec is already at or below TargetRadiusM.
	 */
	COSMORBITAL_API bool TimeToInboundRadius(const FOrbitalElements& E, double ParentGM,
		double FromTimeSec, double TargetRadiusM, double& OutTimeSec);

	/** Sample a closed ellipse in parent-relative meters, uniformly in eccentric anomaly.
	 *  The last point repeats periapsis. At least three segments are required. */
	COSMORBITAL_API bool SampleEllipseOutline(
		const FOrbitalElements& Elements, TArrayView<FVector> OutPointsM);

	/**
	 * Orbital determination: convert a state (position + velocity relative to
	 * the parent) into elements. Returns elliptic elements for bound states and
	 * hyperbolic elements (negative a, e > 1) for escape/flyby states.
	 */
	COSMORBITAL_API bool StateToElements(const FVector& PosM, const FVector& VelMps, double ParentGM, double UniverseTimeSec, FOrbitalElements& OutElements);
}
