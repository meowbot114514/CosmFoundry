#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "CosmTypes.h"
#include "CosmNoise.h"
#include "CosmPlanetRecipe.h"
#include "CosmPlanetTypes.generated.h"

class UTexture2D;

/** Surface material parameters reserved for the PQS blend material. */
USTRUCT(BlueprintType)
struct FCosmTerrainSurfaceParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terrain")
	float Roughness = 0.85f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terrain")
	float Metallic = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terrain")
	float NormalStrength = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terrain")
	float DetailTiling = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terrain")
	int32 Seed = 0;
};

/** Atmosphere description. Rendering (raymarched scattering) is P3; parameters live here from day one. */
USTRUCT(BlueprintType)
struct FCosmAtmosphereParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Atmosphere")
	bool bHasAtmosphere = true;

	/** Above this altitude: rails mode allowed, sky fades to space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Atmosphere")
	double TopAltitudeMeters = 140000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Atmosphere")
	double SeaLevelDensity = 1.225;

	/** Density falloff scale height. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Atmosphere")
	double ScaleHeightMeters = 8500.0;

	/** Optional sea-level air temperature in degrees Celsius for SampleAir. When false, BaseTemperatureC is used. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Atmosphere")
	bool bOverrideSeaLevelTemperature = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Atmosphere")
	double SeaLevelTemperatureC = 15.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Atmosphere")
	FLinearColor TintColor = FLinearColor(0.30f, 0.50f, 0.90f, 1.0f);

	bool IsInAtmosphere(double AltitudeMeters) const
	{
		return bHasAtmosphere && AltitudeMeters < TopAltitudeMeters;
	}
};

/**
 * One color stop for height-driven terrain color. HeightMeters is altitude
 * above the planet's sea level (negative = underwater terrain).
 */
USTRUCT(BlueprintType)
struct FCosmHeightColorStop
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	double HeightMeters = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	FLinearColor Color = FLinearColor(0.4f, 0.6f, 0.3f, 1.0f);
};

/**
 * Radius-normalized surface noise layer. Frequency is cycles over the sphere;
 * amplitude/offset are fractions of SurfaceProfile.ReliefMeters. This keeps a
 * planet style reusable at any radius (the main world is 2000 km).
 */
USTRUCT(BlueprintType)
struct FCosmProfileNoiseLayer
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	ECosmNoiseType Type = ECosmNoiseType::FBM;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	double Frequency = 2.0;

	/** Fraction of ReliefMeters, e.g. 0.55. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	double AmplitudeFraction = 0.5;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	int32 Octaves = 5;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	double Lacunarity = 2.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	double Gain = 0.5;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	double WarpAmount = 0.0;

	/** Fraction of ReliefMeters added as a constant bias. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	double OffsetFraction = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	int32 SeedOffset = 0;
};

/**
 * Data-driven planet surface style. A planet can opt in with bEnabled; other
 * planets may keep the legacy geography/biome path. This is the extension seam
 * for new world archetypes (Earth-like, desert, ice, volcanic...).
 */
USTRUCT(BlueprintType)
struct FCosmPlanetSurfaceProfile
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "SurfaceProfile")
	bool bEnabled = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "SurfaceProfile")
	FName StyleId = TEXT("earthlike");

	/** Peak-to-trough relief scale in meters; amplitudes are fractions of it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "SurfaceProfile")
	double ReliefMeters = 12000.0;

	/** Use a smooth ocean sphere at SeaLevel instead of flattening terrain. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "SurfaceProfile")
	bool bUseOceanSphere = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "SurfaceProfile")
	TArray<FCosmProfileNoiseLayer> Layers;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "SurfaceProfile")
	TArray<FCosmHeightColorStop> HeightColors;
};

/**
 * Altitude windows for the rendering layers. The shell and PQS overlap
 * between the per-planet thresholds so visible coverage can stream in.
 */
USTRUCT(BlueprintType)
struct FCosmLayerTransitionSettings
{
	GENERATED_BODY()

	/** At or above this altitude the shell is restored on ascent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rendering")
	double ShellPqsFadeStartM = 100000.0;

	/** At or below this altitude complete PQS coverage can hide the shell. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rendering")
	double ShellPqsFadeEndM = 95000.0;

	/** PQS starts streaming this far above FadeStart. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rendering")
	double ShellPqsBufferM = 10000.0;

	double GetPqsPreheatAltitudeM() const
	{
		return FMath::Max(ShellPqsFadeStartM, 1.0) + FMath::Max(ShellPqsBufferM, 0.0);
	}

	/** Keep a warmed stream alive through small oscillations at the outer boundary. */
	bool IsAbovePqsRange(double AltitudeM, bool bStreaming) const
	{
		return AltitudeM > GetPqsPreheatAltitudeM() + (bStreaming ? 150.0 : 0.01);
	}

	bool ShouldUsePqsOnly(double AltitudeM, bool bHasCoverage, bool bWasPqsOnly) const
	{
		const double ShellRestoreAltitudeM = FMath::Max(ShellPqsFadeStartM, 1.0);
		const double ShellHideAltitudeM = FMath::Clamp(ShellPqsFadeEndM, 1.0, ShellRestoreAltitudeM);
		return bHasCoverage && AltitudeM < ShellRestoreAltitudeM
			&& (bWasPqsOnly || AltitudeM <= ShellHideAltitudeM);
	}

	/** At/below this altitude the local tile starts prewarming hidden. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rendering")
	double PqsTileFadeStartM = 32000.0;

	/** At/below this altitude the local tile takes over. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rendering")
	double PqsTileFadeEndM = 28000.0;
};

/**
 * Climate window: a biome claims terrain by temperature / moisture / altitude.
 * The Whittaker-style matrix lives in UPlanetDefinition::Biomes, ordered by
 * priority (first match wins; convention: last entry is the catch-all default).
 */
USTRUCT(BlueprintType)
struct FCosmClimateWindow
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Climate")
	double TempMinC = -1000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Climate")
	double TempMaxC = 1000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Climate", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	double MoistureMin = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Climate", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	double MoistureMax = 1.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Climate")
	double AltitudeMinM = -1.0e7;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Climate")
	double AltitudeMaxM = 1.0e7;

	bool Matches(double TempC, double Moisture, double AltitudeM) const
	{
		return TempC >= TempMinC && TempC <= TempMaxC
			&& Moisture >= MoistureMin && Moisture <= MoistureMax
			&& AltitudeM >= AltitudeMinM && AltitudeM <= AltitudeMaxM;
	}
};

/** One scatter (decoration) entry: rocks, trees, grass. Meshes are soft refs so content packs stay optional. */
USTRUCT(BlueprintType)
struct FCosmScatterEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter")
	TSoftObjectPtr<UStaticMesh> Mesh;

	/** Instances per hectare, before slope/biome modifiers. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter")
	double DensityPerHectare = 4.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter")
	double MinScale = 0.8;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter")
	double MaxScale = 1.6;

	/** Scatter skips slopes steeper than this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter")
	double MaxSlopeDegrees = 35.0;
};

/**
 * A biome. Drives terrain tint (v1), surface material (v2, RVT blending),
 * scatter content, harvestable resources and ambient audio (v3).
 * New biomes = new assets.
 */
UCLASS(BlueprintType)
class COSMPLANETARY_API UBiomeDefinition : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biome")
	FName BiomeId = TEXT("grassland");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biome")
	FText DisplayName = NSLOCTEXT("Cosm", "BiomeGrassland", "Grassland");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Climate")
	FCosmClimateWindow ClimateWindow;

	/** Vertex tint used by the framework terrain material. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render")
	FLinearColor TerrainTint = FLinearColor(0.30f, 0.55f, 0.25f, 1.0f);

	/** Optional per-biome surface material override (falls back to planet default). */
	UPROPERTY(EditAnywhere, Category = "Render")
	TSoftObjectPtr<UMaterialInterface> TerrainMaterial;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter")
	TArray<FCosmScatterEntry> Scatter;

	/** Resource abundance map, e.g. { "Water": 0.8, "Ore": 0.1 }. CosmColony consumes this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resources")
	TMap<FName, double> ResourceAbundance;
};

/**
 * Complete definition of one celestial body's surface + physical parameters.
 * A whole planet is data. Extensibility: everything a designer needs to add
 * a world lives in this asset (+ a UCosmNoiseStackDef + biome assets).
 */
UCLASS(BlueprintType)
class COSMPLANETARY_API UPlanetDefinition : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet")
	FText DisplayName = NSLOCTEXT("Cosm", "PlanetDefault", "Foundry-1");

	FCosmPlanetRecipe Recipe;

	/** Body radius. 2,000,000 m by default (project decision: ~2000 km worlds). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet")
	double RadiusMeters = 2000000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet")
	double SurfaceGravity = 9.81;

	/** Terrain displacement below this is treated as water floor. Rendering of water: P3. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet")
	double SeaLevelMeters = 0.0;

	/** Flatten + tint terrain below sea level as an ocean surface. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean")
	bool bHasOcean = false;

	/** Target fraction of the sphere covered by ocean (quantile sea level). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean", meta = (ClampMin = "0.05", ClampMax = "0.95"))
	double OceanFraction = 0.68;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean")
	FLinearColor OceanColor = FLinearColor(0.010f, 0.050f, 0.140f, 1.0f);

	/** Width of the sandy coastal band above sea level (m). 0 disables. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean")
	double BeachHeightMeters = 250.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean")
	FLinearColor BeachColor = FLinearColor(0.760f, 0.660f, 0.460f, 1.0f);

	/** Slope (1 - dot(normal, up)) above which rock is blended in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	double RockSlopeThreshold = 0.35;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	FLinearColor RockColor = FLinearColor(0.240f, 0.220f, 0.200f, 1.0f);

	/** Altitude above sea level where snow starts (m). 0 disables. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	double SnowLineMeters = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Surface")
	FLinearColor SnowColor = FLinearColor(0.900f, 0.930f, 0.960f, 1.0f);

	/** Number of spherical tectonic plates used by the planet geography model. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Geography", meta = (ClampMin = "4", ClampMax = "64"))
	int32 TectonicPlateCount = 18;

	/** Fraction of plates that are continental (the rest are ocean basins). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Geography", meta = (ClampMin = "0.05", ClampMax = "0.95"))
	double ContinentalPlateFraction = 0.42;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet")
	double RotationPeriodSec = 86400.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet")
	double AxialTiltDeg = 23.4;

	/**
	 * Baseline equatorial temperature (C). Drives biome selection; a scorched
	 * inner world can be +90 while an outer ice world is -30, with the same
	 * latitude/lapse model. Rendering-independent (pure sim data).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet")
	double BaseTemperatureC = 26.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Atmosphere")
	FCosmAtmosphereParams Atmosphere;

	// ---- time-warp policy ------------------------------------------------
	// Each body owns its safe warp band. Near the ground a craft may warp
	// only while it is resting on the surface (the body-relative rest state
	// keeps it pinned); above the safe altitude analytic rail propagation is
	// used. The atmosphere band always stays at live-physics rates.

	/** Maximum warp rate while the craft is settled on the ground. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Warp",
		meta = (ClampMin = "1.0", ClampMax = "100000.0"))
	double MaxSettledGroundWarpRate = 1000.0;

	/** Maximum warp rate while flying inside the atmosphere/safety buffer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Warp",
		meta = (ClampMin = "1.0", ClampMax = "100000.0"))
	double MaxAtmosphereWarpRate = 4.0;

	/** Maximum warp rate above the safe altitude while inside this SOI. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Warp",
		meta = (ClampMin = "1.0", ClampMax = "100000.0"))
	double MaxSpaceWarpRate = 1000.0;

	/**
	 * Altitude above the surface where space warp becomes safe. 0 = auto:
	 * atmosphere top + 10 km, or 50 km on airless bodies.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Warp",
		meta = (ClampMin = "0.0"))
	double SafeWarpAltitudeM = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shape")
	TObjectPtr<UCosmNoiseStackDef> Shape = nullptr;

	/** Optional height/color/ocean-sphere style. When enabled, this replaces
	 *  Geography/Shape for the visual height field and height-color ramp. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "SurfaceProfile")
	FCosmPlanetSurfaceProfile SurfaceProfile;

	/** Shell/PQS/tile fade windows; every planet can tune its own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rendering")
	FCosmLayerTransitionSettings LayerTransitions;

	/** Optional PlanetGen-style detail stack evaluated on top of Geography:
	 *  Cellular craters, ridged mountains, domain-warped macro variation. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Shape")
	TObjectPtr<UCosmNoiseStackDef> DetailNoiseStack = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shape")
	double DetailNoiseScale = 1.0;

	// ---- colony district grid -------------------------------------------

	/** Target colony district span (m). 0 = keep the legacy visual-map rule. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Colony",
		meta = (ClampMin = "0.0"))
	double ColonyTileSpanM = 38000.0;

	/** False for gas giants / stars: no surface grid or colony state. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Colony")
	bool bColonizable = true;

	/** Ruleset id resolved by the content catalog. Empty = stock default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Colony")
	FName ColonyRulesetId = TEXT("default");

	/** Priority-ordered biomes; last one should have a full-range window. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes")
	TArray<TObjectPtr<UBiomeDefinition>> Biomes;

	/** Default terrain material; biomes may override. Vertex color is the tint channel. */
	UPROPERTY(EditAnywhere, Category = "Render")
	TSoftObjectPtr<UMaterialInterface> TerrainMaterial;

	/** Optional PlanetGen-style weight material. When set, vertex color is
	 *  (Grass, Rock, Snow, Water) for texture blending. */
	UPROPERTY(EditAnywhere, Category = "Render")
	TSoftObjectPtr<UMaterialInterface> WeightMaterial;

	/**
	 * Reserved PQS surface parameters. The stock build still renders with the
	 * vertex-color debug material, which ignores them; the blended terrain
	 * material reads them through FCosmTerrainSurfaceParams.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render|Surface")
	double TerrainRoughness = 0.85;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render|Surface")
	double TerrainMetallic = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render|Surface")
	double TerrainNormalStrength = 1.0;

	UPROPERTY(EditAnywhere, Category = "Render|Surface")
	TSoftObjectPtr<UTexture2D> TerrainNormalTexture;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Render|Surface")
	double TerrainDetailTiling = 1.0;

	FCosmTerrainSurfaceParams GetTerrainSurfaceParams() const
	{
		FCosmTerrainSurfaceParams Params;
		Params.Roughness = static_cast<float>(TerrainRoughness);
		Params.Metallic = static_cast<float>(TerrainMetallic);
		Params.NormalStrength = static_cast<float>(TerrainNormalStrength);
		Params.DetailTiling = static_cast<float>(TerrainDetailTiling);
		Params.Seed = Shape ? static_cast<int32>(Shape->BaseSeed) : 0;
		return Params;
	}

	/** SOI radius override (m). 0 = auto (KSP-style: a * (m/mstar)^0.4 is computed by CosmOrbital). */
	UPROPERTY(EditAnywhere, Category = "Orbit")
	double SOIRadiusOverrideM = 0.0;

	/** Standard gravitational parameter mu = g * r^2 (m^3/s^2). Surfaces define gravity, not mass. */
	UFUNCTION(BlueprintPure, Category = "Planet")
	double GetGM() const { return SurfaceGravity * RadiusMeters * RadiusMeters; }

	/** Pick a biome for the given climate. Returns nullptr when the list is empty. */
	UFUNCTION(BlueprintPure, Category = "Biomes")
	UBiomeDefinition* SelectBiome(double TempC, double Moisture, double AltitudeM) const
	{
		for (UBiomeDefinition* Biome : Biomes)
		{
			if (Biome && Biome->ClimateWindow.Matches(TempC, Moisture, AltitudeM))
			{
				return Biome;
			}
		}
		return Biomes.IsEmpty() ? nullptr : Biomes.Last().Get();
	}

	/**
	 * Climate sampling for a point on the surface.
	 * v1 model: latitude bands + altitude lapse + noise variation.
	 * Extension point: swap for the atmospheric sim's output in P3.
	 */
	void EvalClimate(const FVector& LocalUnitDir, double AltitudeAboveSeaM, double& OutTempC, double& OutMoisture) const
	{
		const double Lat = FMath::Asin(FMath::Clamp(LocalUnitDir.Z, -1.0, 1.0));
		const double LatFactor = FMath::Pow(FMath::Abs(FMath::Sin(Lat)), 2.0);

		const int32 Seed = Shape ? static_cast<int32>(Shape->BaseSeed) : 0;
		const double NoiseP = 0.9;
		const double TempNoise = UCosmNoiseStackDef::FBM3(
			LocalUnitDir * NoiseP, 3, 2.0, 0.5, Seed + 505);
		const double MoistNoise = UCosmNoiseStackDef::FBM3(
			LocalUnitDir * 1.7, 3, 2.0, 0.5, Seed + 909);

		OutTempC = BaseTemperatureC - 55.0 * LatFactor
			- FMath::Max(AltitudeAboveSeaM, 0.0) * 0.0065
			+ TempNoise * 4.0;

		OutMoisture = FMath::Clamp(0.55 + 0.45 * MoistNoise, 0.0, 1.0);
	}
};
