#pragma once

#include "CoreMinimal.h"

/**
 * Pure per-body warp policy.
 *
 * Warp is split into three bands per body:
 *  - settled on the ground: the vessel is pinned in the body frame, so the
 *    planet may be advanced at the body's ground cap;
 *  - inside the atmosphere or its safety buffer: live-physics rates only;
 *  - above the safe altitude: analytic rail propagation may use the body's
 *    space cap.
 *
 * The controller fills these structs from FCosmBodyInfo and adds the
 * cross-body and maneuver-node guards on top.
 */
struct FCosmVesselWarpLimits
{
	double MaxSettledGroundRate = 1000.0;
	double MaxAtmosphereRate = 4.0;
	double MaxSpaceRate = 1000.0;

	/** Authored safe altitude (m). <= 0 = auto from atmosphere/surface. */
	double SafeAltitudeM = 0.0;
	double AtmosphereTopM = 0.0;

	double GetSafeAltitudeM() const
	{
		if (SafeAltitudeM > 0.0)
		{
			return SafeAltitudeM;
		}
		return AtmosphereTopM > 0.0
			? AtmosphereTopM + 10000.0
			: 50000.0;
	}
};

/** Snapshot needed to choose a body's warp band. */
struct FCosmVesselWarpState
{
	/** Altitude above the surface of the body that owns the state (m). */
	double AltitudeM = 0.0;

	/**
	 * Periapsis altitude relative to the same body (m). Use a large value
	 * when the conic is unknown; it then behaves as a safe space orbit.
	 */
	double PeriapsisAltitudeM = TNumericLimits<double>::Max();

	bool bSettledOnGround = false;
	bool bOnRails = false;
	bool bInAtmosphere = false;
	/** An active engine holds manual flight at 1x; high warp would skip the burn. */
	bool bUnderThrust = false;
};

namespace CosmWarpPolicy
{
	/**
	 * Real-time time constant for a boundary approach. A cap of
	 * SecondsToBoundary / RampSec keeps roughly this many real seconds of
	 * margin while still allowing high warp during a long coast; the minimum
	 * rate lets the craft actually reach the boundary and finish the approach.
	 */
	inline constexpr double ApproachRampSec = 0.5;

	COSMFOUNDRY_API double ComputeApproachCap(
		double SecondsToBoundary,
		double MinRate,
		double MaxRate,
		double RampSec = ApproachRampSec);

	/**
	 * Base cap for the current body. Ground rest wins over the rail check:
	 * the manual integrator freezes a landed craft in the body frame, so
	 * universe time may advance without physics/collision work.
	 */
	COSMFOUNDRY_API double ComputeCap(
		const FCosmVesselWarpState& State,
		const FCosmVesselWarpLimits& Limits);
}
