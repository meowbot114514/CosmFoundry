#pragma once

#include "CoreMinimal.h"
#include "CosmSun.h"

/** Inputs for one lighting evaluation. Positions in universe metres at one epoch. */
struct FCosmLightingInput
{
	FVector ShipUniM = FVector::ZeroVector;
	FVector StarUniM = FVector::ZeroVector;
	FVector BodyUniM = FVector::ZeroVector;
	double BodyRadiusM = 0.0;
	double AtmosphereTopM = 0.0;
	/** All bodies that can eclipse the star (current SOI body included). */
	TArray<CosmSun::FCosmSunOccluder> Occluders;
};

/** Pure lighting result consumed by the render lighting rig and by tests. */
struct FCosmLightingState
{
	FVector SunDirectionUni = FVector::ForwardVector;
	/** Sun elevation above the local horizon at the observer, radians. */
	double SunElevationRad = 0.0;
	/** 0 = day, 1 = night, smooth through twilight. */
	double NightFactor = 0.0;
	double EclipseFraction = 0.0;
	/** 1 - eclipse; multiply the key light and solar generation by this. */
	double SunIntensityScale = 1.0;
	bool bInAtmosphere = false;
	double AltitudeM = 0.0;
};

namespace CosmLighting
{
	FCosmLightingState BuildState(const FCosmLightingInput& Input);

	/**
	 * Directional light travel direction for a surface whose frame has Z up.
	 * SunDirectionTile points from the surface toward the star, so the light
	 * travels along -SunDirectionTile. Flipping only the vertical component
	 * through an elevation angle points the light at the wrong azimuth.
	 */
	FVector SurfaceLightDirection(const FVector& SunDirectionTile);
}