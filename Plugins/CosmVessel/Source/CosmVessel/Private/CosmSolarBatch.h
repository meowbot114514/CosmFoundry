#pragma once

#include "CosmVesselSystems.h"
#include "CosmOrbitalTypes.h"

// Lifetime is exactly one swarm propagation pass. Only the ephemeris is shared:
// visibility is evaluated at each ship's own inertial position at every midpoint.
class FCosmSolarBatch
{
public:
	FCosmSolarBatch(const UCosmOrbitSubsystem& InOrbit, TConstArrayView<FCosmBodyInfo> InBodies);
	void Settle(FCosmElectricalBus& Bus, double StartEpochSec, double ElapsedSec, bool bSas,
		TFunctionRef<FVector(double)> ShipAtSec);
	int32 NumSnapshots() const { return Snapshots.Num(); }

private:
	struct FSnapshot
	{
		FVector StarUniM = FVector::ZeroVector;
		TArray<CosmSun::FCosmSunOccluder> Occluders;
		bool bValid = false;
	};
	const UCosmOrbitSubsystem& Orbit;
	TConstArrayView<FCosmBodyInfo> Bodies;
	FCosmBodyHandle Star;
	TMap<double, FSnapshot> Snapshots;
	FSnapshot Scratch;
};
