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

/** Inputs for the altitude-driven atmosphere / exposure look. */
struct FCosmAtmosphereLookInput
{
	bool bHasAtmosphere = false;
	double AltitudeM = 0.0;
	double AtmosphereTopM = 100000.0;
	FLinearColor AtmosphereTint = FLinearColor(0.47f, 0.67f, 1.0f, 1.0f);
	bool bHasOcean = false;
	FLinearColor OceanColor = FLinearColor(0.04f, 0.19f, 0.41f, 1.0f);
	FLinearColor RockColor = FLinearColor(0.37f, 0.35f, 0.31f, 1.0f);
	bool bHasBiomeTint = false;
	FLinearColor BiomeTint = FLinearColor::White;
	/** Local surface-up dot direction to the star at the observer (+1 = subsolar). */
	double SunElevationSin = 1.0;
};

/**
 * Pure atmosphere scattering + exposure look for one altitude regime. The
 * lighting subsystem is the only writer: the controller computes this struct
 * and submits it; the rig applies it to SkyAtmosphere / SkyLight and the
 * subsystem applies the post-process fields.
 */
struct FCosmAtmosphereLook
{
	bool bHasAtmosphere = false;
	/** Clamped altitude fraction through the atmosphere column (0 ground, 1 top). */
	double H = 1.0;

	FLinearColor Rayleigh = FLinearColor::Black;
	FLinearColor Mie = FLinearColor::Black;
	FLinearColor GroundAlbedo = FLinearColor::Black;
	FLinearColor SkyLuminanceFactor = FLinearColor::White;
	float RayleighScatteringScale = 0.0f;
	float RayleighExponentialDistribution = 8.0f;
	float MieScatteringScale = 0.0f;
	float MieAbsorptionScale = 0.0f;
	float MieAnisotropy = 0.8f;
	float MieExponentialDistribution = 1.2f;
	float MultiScatteringFactor = 1.0f;
	float OtherAbsorptionScale = 0.0f;

	/** Base sky-light intensity before day/night and eclipse modulation. */
	float SkyLightBaseIntensity = 0.01f;
	float ExposureBias = -0.95f;
	float BloomIntensity = 0.035f;
	float ColorSaturation = 1.02f;

	bool Equals(const FCosmAtmosphereLook& Other, float Tolerance = 1.0e-5f) const;

	/** Compare only fields applied to SkyAtmosphere (ignores sky intensity / post process). */
	bool AtmosphereEquals(const FCosmAtmosphereLook& Other, float Tolerance = 1.0e-5f) const;
};

namespace CosmLighting
{
	FCosmLightingState BuildState(const FCosmLightingInput& Input);

	FCosmAtmosphereLook BuildAtmosphereLook(const FCosmAtmosphereLookInput& Input);

	/** Smooth 0=day .. 1=night factor from local-up dot direction-to-star. */
	double NightFactorFromSunElevationSin(double SunElevationSin);

	/** 1 = clear space view, 0 = inside the atmosphere column; shared with the sky dome. */
	double AtmosphereSpaceVisibility(double AltitudeM, double AtmosphereTopM);

	/** Apparent angular diameter of the sun disk (SkyAtmosphere sun + star sphere). */
	inline constexpr double SunVisualDiameterDeg = 1.6;
	/** HDR gain for the SkyAtmosphere sun disk (offsets the larger solid angle). */
	inline constexpr float SunDiskBrightnessScale = 16.0f;

	/**
	 * Directional light travel direction for a surface whose frame has Z up.
	 * SunDirectionTile points from the surface toward the star, so the light
	 * travels along -SunDirectionTile. Flipping only the vertical component
	 * through an elevation angle points the light at the wrong azimuth.
	 */
	FVector SurfaceLightDirection(const FVector& SunDirectionTile);
}