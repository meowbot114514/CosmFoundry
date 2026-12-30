#pragma once

#include "CoreMinimal.h"

class UPlanetDefinition;
struct FCosmPlanetParameter;

/** Value snapshot for the v2 sampler. Seeds set to zero inherit the master. */
struct COSMPLANETARY_API FCosmPlanetRecipe
{
	enum class EKind : uint8 { Legacy, Earth, Moon };
	EKind Kind = EKind::Legacy;
	static constexpr int32 Version = 2;
	bool IsMoon() const { return Kind == EKind::Moon; }
	bool IsLayered() const { return Kind != EKind::Legacy; }

	double NoiseSeed = 20261125;
	double LandSeed = 0;
	double CoastSeed = 0;
	double RangeSeed = 0;
	double HillSeed = 0;
	double DetailSeed = 0;
	double TintSeed = 0;
	double OceanFraction = 0.7;
	double TectonicPlates = 24;
	double ContinentalFraction = 0.44;
	double Clustering = 0.42;
	double CoastWarp = 0.65;
	double Islands = 0.38;
	double IslandSize = 1;
	double Shelf = 1;
	double MountainM = 7800;
	double BeltWidth = 1;
	double Ranges = 0.8;
	double Sharpness = 1.45;
	double Plateau = 0.34;
	double Plains = 0.56;
	double HillM = 340;
	double Maria = 0.32;
	double HighlandM = 1800;
	double MareTint = 0.48;
	double Basins = 0.29;
	double Craters = 0.52;
	double Pits = 0.36;
	double Diameter = 1;
	double Depth = 1;
	double Rim = 1;
	double Age = 0.31;
	double Roughness = 1;
	double BaseTemperature = 22;
	double PolarDrop = 55;
	double Humidity = 0;
	double SnowLine = 6000;
	double Vegetation = 0.67;
	double Aridity = 0.58;
	double SeaHue = 0;
	double BeachHue = 0;
	double RockHue = 0;
	double GreenHue = 0;
	double SnowTint = 0;
	double Albedo = 1;
	double TintStrength = 1;
	double Frequency = 112;
	double Octaves = 4;
	double Gain = 0.48;
	double Lacunarity = 2;
	double Warp = 0.23;
	double SeaLevel = 1200;
	// Optional ecology/hydrology controls (Earth). Defaults leave legacy output unchanged.
	double WindStrength = 1;
	double OceanEvaporation = 1;
	double RainShadow = 1;
	double RiverDensity = 1;
	double LakeAbundance = 1;
	double WetlandBias = 1;

	int32 Resolve(double LayerSeed) const { return int32(LayerSeed == 0 ? NoiseSeed : LayerSeed); }
	static TConstArrayView<FCosmPlanetParameter> Parameters();
	void Apply(UPlanetDefinition& Planet) const;
	FString CacheKey() const;

	/** Planet-local unit vector. Relief above the lunar datum, in metres. */
	double LunarElevationM(const FVector& Up, double RadiusM) const;
	/** Raw low-frequency maria field; MareWeight is a threshold band around it. */
	double MareField(const FVector& Up) const;
	double MareWeight(const FVector& Up) const;
	double Detail(const FVector& Up) const;
};

/** Single parameter contract for JSON validation, editing and cache invalidation. */
struct FCosmPlanetParameter
{
	const TCHAR* Key;
	const TCHAR* Label;
	const TCHAR* Group;
	FCosmPlanetRecipe::EKind Kind;
	double FCosmPlanetRecipe::*Field;
	double Min;
	double Max;
	double Step;
	bool bPlanetField;
	/** Optional parameters may be absent from older presets and are skipped
	 *  from CacheKey while they equal Default (keeps old bake hashes stable). */
	bool bOptional = false;
	double Default = 0.0;
	bool Supports(const FCosmPlanetRecipe& R) const
	{
		return Kind == FCosmPlanetRecipe::EKind::Legacy || Kind == R.Kind;
	}
};
