#pragma once

#include "CosmKepler.h"

namespace CosmEncounterWindow
{
	struct FSearch
	{
		double EarliestDepartureSec = 0.0;
		double LatestDepartureSec = 0.0;
		double MinDurationSec = 0.0;
		double MaxDurationSec = 0.0;
		double MinimumPeriapsisM = 0.0;
		/** Circular speeds of local parking orbits. Zero selects a free vessel at that endpoint. */
		double DepartureParkingMps = 0.0;
		double ArrivalParkingMps = 0.0;
	};

	struct FWindow
	{
		double DepartureSec = 0.0;
		double DurationSec = 0.0;
		CosmKepler::FOrbitalState Origin, Destination;
		FVector DepartureVelocityMps = FVector::ZeroVector;
		FVector ArrivalVelocityMps = FVector::ZeroVector;
		double DepartureCostMps = 0.0;
		double ArrivalCostMps = 0.0;
		double TotalCostMps() const { return DepartureCostMps + ArrivalCostMps; }
	};

	/** Unpowered transfer between two conics in the same parent inertial frame. All epochs are universe seconds. */
	COSMORBITAL_API bool Find(const FOrbitalElements& From, const FOrbitalElements& To, double ParentGM,
		const FSearch& Range, FWindow& Out);

	/** Finite-radius escape velocity for the outgoing excess velocity at infinity. All vectors are
	 *  in the parking body's inertial frame (m, m/s). Choose the least impulse that clears periapsis. */
	COSMORBITAL_API bool EscapeVelocity(const CosmKepler::FOrbitalState& Parking, double GM, const FVector& ExcessMps,
		double MinimumPeriapsisM, FVector& OutVelocityMps);
}
