#pragma once

#include "CoreMinimal.h"

class UCosmOrbitSubsystem;
struct FCosmAirSample;
struct FCosmBodyHandle;
struct FOrbitalElements;

/** External radiation for one vessel at one epoch. Air temperature still drives convection. */
struct COSMVESSEL_API FCosmThermalEnvironment
{
	/** Effective longwave background temperature, K. */
	double BackgroundK = 3.0;
	/** Direct normal irradiance after eclipse and atmospheric attenuation, before skin absorption. */
	double SolarFluxWm2 = 0.0;
	/** Unit vector toward the star in vessel axes, zero when no direction is available. */
	FVector ToSunLocal = FVector::ZeroVector;

	/** Longwave only. Safe for a bench run or a vessel with no orbit registry. */
	static FCosmThermalEnvironment FromAir(const FCosmAirSample& Air);

	/** Ship position in universe metres, local-to-universe attitude, and universe seconds at the same epoch. */
	static FCosmThermalEnvironment Sample(const UCosmOrbitSubsystem& Orbit, const FVector& ShipUniM,
		const FQuat& Attitude, double EpochSec, const FCosmAirSample& Air);
	/** Sample vacuum on the current Kepler segment, including eclipses between its endpoints. */
	static FCosmThermalEnvironment SampleOrbit(const UCosmOrbitSubsystem& Orbit, const FCosmBodyHandle& Parent,
		const FOrbitalElements& Elements, const FQuat& Attitude, double EpochSec);
};
