#pragma once

#include "CosmTypes.h"

class AVessel;
class ACosmPlanetActor;

namespace CosmFlightSurface
{
	/** Contact velocity before collision response, relative to the surface body in m/s. */
	bool IsSoftContact(const FVector& RadialUp, const FVector& IncomingRelMps);
	/** A settled ship with a safe first contact, or a vehicle parked on a pad. */
	bool CanRecover(const AVessel& Ship);

	/** PQS plus analytic walkable decks. Body-relative inertial metres. */
	bool SampleFloor(const ACosmPlanetActor& Planet, FCosmBodyHandle Body, double EpochSec, const FVector& RelativeM, FCosmSurfaceSample& Out);

	/** Applies the same near-ground footprint and ocean level as the flight contact solver. */
	bool SampleContact(const ACosmPlanetActor& Planet, FCosmBodyHandle Body, double EpochSec, const FVector& RelativeM, FCosmSurfaceSample& Out);

	struct FCoastContact
	{
		double EpochSec = 0.0;
		FVector RelativeM = FVector::ZeroVector;
		FVector VelocityMps = FVector::ZeroVector;
	};

	/** Unpowered coast in the current SOI with the ship's current fixed attitude and mass. */
	bool PredictCoast(const AVessel& Ship, FCoastContact& Out, FString& Error);
}
