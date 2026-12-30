#include "CosmWarpPolicy.h"

namespace CosmWarpPolicy
{
	double ComputeApproachCap(
		double SecondsToBoundary,
		double MinRate,
		double MaxRate,
		double RampSec)
	{
		const double Lo = FMath::Clamp(MinRate, 1.0, 100000.0);
		const double Hi = FMath::Clamp(MaxRate, 1.0, 100000.0);
		const double Low = FMath::Min(Lo, Hi);
		const double High = FMath::Max(Lo, Hi);
		if (FMath::IsNaN(SecondsToBoundary) || !(SecondsToBoundary > 0.0))
		{
			return Low;
		}
		if (SecondsToBoundary == TNumericLimits<double>::Max())
		{
			return High;
		}
		const double SafeRamp = FMath::Max(RampSec, 0.05);
		return FMath::Clamp(SecondsToBoundary / SafeRamp, Low, High);
	}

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
			// live-physics event. Above the safe altitude the vessel hands
			// itself to analytic rails when a high warp is requested; until
			// that handoff happens this frame stays at the fine rate, because
			// the manual integrator cannot consume a rail-sized universe delta.
			if (State.bUnderThrust || State.bInAtmosphere
				|| State.AltitudeM < SafeAltitudeM)
			{
				return 1.0;
			}
			return FMath::Clamp(
				FMath::Min(AtmosphereCap, SpaceCap), 1.0, 100000.0);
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
