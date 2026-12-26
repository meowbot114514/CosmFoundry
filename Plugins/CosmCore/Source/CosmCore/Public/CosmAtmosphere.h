#pragma once

#include "CoreMinimal.h"

/** Static conditions in the rotating air frame. Zero sound speed denotes vacuum. */
struct FCosmAirSample
{
	double TemperatureK = 3.0;
	double DensityKgM3 = 0.0;
	double SoundSpeedMps = 0.0;
	double PressurePa = 0.0;
};

namespace CosmAtmosphere
{
	/** Altitude and top measured in metres above the body's datum sphere.
	 *  Density is anchored at the old datum, temperature at the physical sea surface. */
	COSMCORE_API FCosmAirSample Sample(double DatumAltitudeM, double TopM, double DatumDensityKgM3,
		double ScaleHeightM, double SeaLevelM, double SeaTemperatureK);
}
