#pragma once

#include "CoreMinimal.h"

class UCosmPlanetGeography;
class UPlanetDefinition;

/** One bilinear sample of the baked coarse planet ecology/hydrology field. */
struct FCosmEcologySample
{
	double HeightM = 0.0;
	double TempC = 0.0;
	/** Climate rain index from UCosmPlanetGeography::EvalClimate, 0..1. */
	double Precipitation01 = 0.0;
	/** Combined soil/riparian/lake moisture, 0..1. */
	double Moisture01 = 0.0;
	/** Normalised log flow accumulation, 0..1. */
	double Flow01 = 0.0;
	/** Smooth river mask, 0..1. */
	double River01 = 0.0;
	/** Smooth lake mask, 0..1. */
	double Lake01 = 0.0;
	double LakeDepthM = 0.0;
	/** Slope metric (1 - radial dot normal), matching CosmPlanetVisual::ShellSlope. */
	double Slope01 = 0.0;
	/** 1 - moisture: cheap aridity index for colour/ecology layers. */
	double Aridity01 = 0.0;
};

struct FCosmEcologyFieldStats
{
	int32 Width = 0;
	int32 Height = 0;
	double LandFraction = 0.0;
	double WaterFraction = 0.0;
	double ForestFraction = 0.0;
	double GrassFraction = 0.0;
	double WetlandFraction = 0.0;
	double RiverCellFraction = 0.0;
	double LakeCellFraction = 0.0;
	double MeanRain01 = 0.0;
	double MeanMoisture01 = 0.0;
	double MaxFlowCells = 0.0;
	double BuildMs = 0.0;
};

/**
 * Coarse deterministic Earth ecology/hydrology bake.
 *
 * Builds from UCosmPlanetGeography's height and climate fields once per
 * geography/recipe: global elevation, temperature, rain, slope, priority-flood
 * depressions -> lakes, D8-style steepest descent -> flow accumulation +
 * rivers, then soil moisture/riparian wetness. Runtime PQS, Planet Lab
 * previews, Planet Painter and vegetation instancing all sample this same
 * field, so biome colour and actual plants no longer disagree about where
 * forests, wetlands and river corridors are.
 */
class COSMPLANETARY_API FCosmPlanetEcologyField
{
public:
	void Reset();

	/** Bump when the baked field layout/algorithm changes incompatibly. */
	static constexpr int32 CacheFormatVersion = 2;

	/**
	 * Build the field. PreferredWidth <= 0 derives a resolution from radius
	 * (same ~0.7 degree grid as the geography climate grid, clamped 64..512).
	 * Only Earth recipes with oceans run the hydrology pass.
	 */
	bool Build(const UCosmPlanetGeography& Geography, const UPlanetDefinition* Planet, int32 PreferredWidth = 0);

	/** Persist/restore a deterministic coarse-field cache. Key covers every
	 *  input that can change the field (recipe cache key, radius, datum, seeds). */
	bool SaveToFile(const FString& Path, const FString& CacheKey) const;
	bool LoadFromFile(const FString& Path, const FString& ExpectedCacheKey);

	bool IsValid() const
	{
		return Width >= 2 && Height >= 2 && HeightsM.Num() == Width * Height;
	}

	int32 GetWidth() const { return Width; }
	int32 GetHeight() const { return Height; }
	const FCosmEcologyFieldStats& GetStats() const { return Stats; }

	bool SampleDir(const FVector& LocalUnitDir, FCosmEcologySample& OutSample) const;

private:
	int32 Width = 0;
	int32 Height = 0;
	FCosmEcologyFieldStats Stats;

	TArray<float> HeightsM;
	TArray<float> TempsC;
	TArray<float> Slopes01;
	TArray<float> Rain01;
	TArray<float> Moisture01;
	TArray<float> Flow01;
	TArray<float> River01;
	TArray<float> Lake01;
	TArray<float> LakeDepthM;

	int32 Index(int32 X, int32 Y) const { return Y * Width + X; }
};
