#include "CosmWarpPolicy.h"

namespace CosmWarpPolicy
{
	double ComputeCap(
		const FCosmVesselWarpState& State,
		const FCosmVesselWarpLimits& Limits)
	{
		const double GroundCap = FMath::Clamp(
			Limits.MaxSettledGroundRate, 1.0, 100000.0);
		if (State.bSettledOnGround)
		{
			return GroundCap;
		}
		const double AtmosphereCap = FMath::Clamp(
			Limits.MaxAtmosphereRate, 1.0, 100000.0);
		const double SpaceCap = FMath::Clamp(
			Limits.MaxSpaceRate, 1.0, 100000.0);
		const double SafeAltitudeM = Limits.GetSafeAltitudeM();

		if (!State.bOnRails)
		{
			// Airborne manual flight in the atmosphere or under thrust is a
			// live-physics event. Above the safe altitude the controller may
			// hand the craft to analytic rails for high warp.
			if (State.bUnderThrust || State.bInAtmosphere
				|| State.AltitudeM < SafeAltitudeM)
			{
				return 1.0;
			}
		}

		if (State.bInAtmosphere || State.AltitudeM < SafeAltitudeM)
		{
			return AtmosphereCap;
		}
		if (State.PeriapsisAltitudeM < SafeAltitudeM)
		{
			// A bound orbit that dips into the atmosphere would be skipped
			// by a high-rate frame; keep live-physics pace until it has
			// climbed back out. The controller adds a time-to-boundary cap
			// for unbound impact trajectories.
			return AtmosphereCap;
		}
		return SpaceCap;
	}
}
