#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "CosmPlanetRecipe.h"
#include "CosmEcologyField.h"
#include "CosmPlanetGeography.generated.h"

/**
 * Deterministic planet-scale geography.
 *
 * This is the single source of truth for "where are the continents/oceans and
 * what is the climate" on a surface body. It is sampled by:
 *  - the whole-planet shell seen from orbit (continents, oceans, ice, biomes)
 *  - the separate surface tile world (the local patch around a landing site)
 *
 * Model (a lightweight plate-tectonics scheme):
 *  - N spherical Voronoi plates, each continental or oceanic, with a base
 *    elevation and a deterministic seed.
 *  - domain-warped plate lookup -> organic coastlines.
 *  - continental collision belts raise mountain ranges; oceanic-oceanic
 *    boundaries raise mid-ocean ridges; continental-oceanic boundaries carve
 *    trenches and coastal ranges.
 *  - multi-scale FBM detail + latitude/altitude climate.
 *
 * Everything is a pure function of (seed, plate count, continental fraction,
 * radius, sea level, base temperature) so the space and surface worlds can
 * reproduce the same planet without sharing actors or world coordinates.
 */
UCLASS(BlueprintType)
class COSMPLANETARY_API UCosmPlanetGeography : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(
		int32 InSeed,
		int32 InPlateCount,
		double InContinentalFraction,
		double InRadiusM,
		double InSeaLevelM,
		double InBaseTemperatureC,
		bool bInHasOcean,
		double InOceanFraction,
		const FCosmPlanetRecipe& InRecipe = FCosmPlanetRecipe(),
		bool bQuick = false,
		bool bSkipClimate = false);

	void InitializeForPlanet(const UPlanetDefinition& Planet, bool bQuick = false, bool bSkipClimate = false);
	bool UsesLayeredTerrain() const { return Recipe.IsLayered(); }
	int32 PlateIndex(const FVector& LocalUnitDir) const;

	/** Fast foundation-layer land/ocean test (Earth-like v2 worlds). Ignores relief and climate. */
	bool IsFoundationOcean(const FVector& LocalUnitDir) const;

	/**
	 * Reuse plate layout and the sea-level quantile from Foundation, replacing
	 * only the recipe (relief/detail seeds). Foundation must use the same
	 * foundation/coast fields and planet radius.
	 */
	void InitializeReliefFrom(const UCosmPlanetGeography& Foundation, const FCosmPlanetRecipe& NewRecipe);

	bool IsInitialized() const { return bInitialized; }
	const FCosmPlanetRecipe& GetRecipe() const { return Recipe; }
	/** Lazily built coarse ecology/hydrology bake (Earth recipes). */
	TSharedPtr<FCosmPlanetEcologyField> EnsureEcologyField(int32 PreferredWidth = 0) const;
	const FCosmPlanetEcologyField* GetEcologyField() const { return EcologyField.Get(); }
	int32 GetSeed() const { return Seed; }
	int32 GetPlateCount() const { return PlateCount; }
	double GetContinentalFraction() const { return ContinentalFraction; }
	double GetRadiusM() const { return RadiusM; }
	double GetSeaLevelM() const { return SeaLevelM; }
	double GetBaseTemperatureC() const { return BaseTemperatureC; }
	bool HasOcean() const { return bHasOcean; }
	double GetOceanFraction() const { return OceanFraction; }

	/** Elevation (m) above the datum sea level. Negative = ocean basin. */
	double GetElevationMeters(const FVector& LocalUnitDir) const;

	/** Body-fixed direction, elevation above sea (m). Optional annual
	 * precipitation index [0,1] before evaporation and humidity bias. */
	void EvalClimate(
		const FVector& LocalUnitDir,
		double AltitudeAboveSeaM,
		double& OutTempC,
		double& OutMoisture,
		double* OutRainIndex = nullptr) const;

	bool IsOcean(const FVector& LocalUnitDir) const;

	static constexpr int32 DefaultPlateCount = 18;
	static constexpr double DefaultContinentalFraction = 0.42;

private:
	struct FPlate
	{
		FVector Center = FVector(0.0, 0.0, 1.0);
		bool bContinental = false;
		double BaseElevationM = 0.0;
	};

	TArray<FPlate> Plates;
	FCosmPlanetRecipe Recipe;
	struct FRegion
	{
		double BaseM = 0.0;
		double Gap = 0.0;
		double Continental = 0.0;
		int32 Nearest = 0;
	};
	FRegion RegionAt(const FVector& Up) const;
	double Sculpt(const FVector& Up, const FRegion& Region) const;

	int32 Seed = 0;
	int32 PlateCount = 0;
	double ContinentalFraction = DefaultContinentalFraction;
	double RadiusM = 2000000.0;
	double SeaLevelM = 0.0;
	double BaseTemperatureC = 26.0;
	bool bHasOcean = true;
	bool bInitialized = false;

	double OceanFraction = 0.68;

	/** Source definition when built via InitializeForPlanet (weak, for ecology bake). */
	TWeakObjectPtr<UPlanetDefinition> SourcePlanet;
	/** Coarse ecology/hydrology field built on demand; independent of Geo lifetime after bake. */
	mutable TSharedPtr<FCosmPlanetEcologyField> EcologyField;

	// ---- wind / rain-shadow climate grid (built once in Initialize) ----

	int32 ClimateLon = 0;
	int32 ClimateLat = 0;
	bool bClimateReady = false;
	TArray<float> ClimateSeaTempC;
	TArray<float> ClimateMoisture;
	TArray<float> ClimateRain;

	void BuildClimateGrid(bool bQuick);
	bool SampleClimateGrid(
		const FVector& LocalUnitDir,
		double AltitudeAboveSeaM,
		double& OutTempC,
		double& OutMoisture,
		double* OutRainIndex) const;

	/** Raw datum elevation chosen by the ocean-fraction quantile. */
	double RawSeaLevelM = 0.0;

	/** Land raw heights sorted ascending, and the Earth-hypsometry target for
	 *  each rank. GetElevationMeters() monotonically maps raw -> target. */
	TArray<double> SortedLandRawM;
	TArray<double> SortedLandTargetM;

	void BuildPlates();
	void BuildElevationDistribution();
	double GetRawElevationMeters(const FVector& LocalUnitDir) const;
	static double EarthHypsometry(double Rank01);
};
