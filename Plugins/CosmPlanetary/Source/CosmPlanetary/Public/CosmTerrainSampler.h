#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetTypes.h"
#include "CosmTerrainSampler.generated.h"

/**
 * Terrain height / density sampling abstraction. This is the SEAM where the
 * future voxel backend plugs in:
 *
 *  - v1: UCosmNoiseTerrainSampler (heightfield, what the quadtree consumes).
 *  - P-later: UCosmVoxelTerrainSampler overrides GetDensity() for
 *    dual-contouring chunks with caves/overhangs; the quadtree, collision
 *    and colony placement code keep working unchanged because they only
 *    talk to this interface.
 */
UCLASS(Abstract)
class COSMPLANETARY_API UCosmTerrainSampler : public UObject
{
	GENERATED_BODY()

public:
	/** Surface displacement (meters) for a unit direction in planet-local space. */
	virtual double GetHeightMeters(const FVector& LocalUnitDir) const PURE_VIRTUAL(UCosmTerrainSampler::GetHeightMeters, return 0.0;);

	/**
	 * Signed distance-like density (positive above surface) in planet-local
	 * meters. Default heightfield implementation; override for voxel terrain.
	 */
	virtual double GetDensityMeters(const FVector& LocalPosM) const
	{
		const double R = LocalPosM.Size();
		if (R < 1.0)
		{
			return 1.0e6;
		}
		const FVector Dir = LocalPosM / R;
		return (GetDatumRadiusMeters() + GetHeightMeters(Dir)) - R;
	}

	/** Radius of the datum sphere (planet "sea level" reference). */
	virtual double GetDatumRadiusMeters() const PURE_VIRTUAL(UCosmTerrainSampler::GetDatumRadiusMeters, return 0.0;);
};

/** v1 implementation: pure noise-stack heightfield, fully data driven. */
UCLASS(BlueprintType)
class COSMPLANETARY_API UCosmNoiseTerrainSampler : public UCosmTerrainSampler
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sampler")
	TObjectPtr<UCosmNoiseStackDef> ShapeStack = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sampler")
	double DatumRadiusMeters = 2000000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sampler")
	double SeaLevelMeters = 0.0;

	/** Optional planet-scale continents/oceans model. Takes precedence over ShapeStack. */
	UPROPERTY(Transient)
	TObjectPtr<UCosmPlanetGeography> Geography = nullptr;

	/** Optional craters / domain-warped detail layered on top of Geography. */
	UPROPERTY(Transient)
	TObjectPtr<UCosmNoiseStackDef> DetailNoiseStack = nullptr;

	UPROPERTY(Transient)
	double DetailNoiseScale = 1.0;

	/** When set, ShapeStack is a radius-scaled SurfaceProfile stack and must
	 *  take precedence over Geography. */
	UPROPERTY(Transient)
	bool bUseProfileHeight = false;

	virtual double GetHeightMeters(const FVector& LocalUnitDir) const override
	{
		// Isolation experiment A: pure sphere, no height displacement.
		static const bool bFlatTerrain = FParse::Param(
			FCommandLine::Get(), TEXT("CosmFlatTerrain"));
		if (bFlatTerrain)
		{
			return 0.0;
		}

		if (Geography && Geography->UsesLayeredTerrain())
		{
			// Geography owns all detail in v2, and returns sea-relative heights.
			return SeaLevelMeters + Geography->GetElevationMeters(LocalUnitDir);
		}
		double Height = 0.0;
		if (bUseProfileHeight)
		{
			if (ShapeStack)
			{
				Height = ShapeStack->EvalHeightMeters(LocalUnitDir, DatumRadiusMeters);
			}
		}
		else if (Geography && Geography->IsInitialized())
		{
			Height = Geography->GetElevationMeters(LocalUnitDir);
		}
		else if (ShapeStack)
		{
			Height = ShapeStack->EvalHeightMeters(LocalUnitDir, DatumRadiusMeters);
		}
		if (DetailNoiseStack)
		{
			Height += DetailNoiseStack->EvalHeightMeters(LocalUnitDir, DatumRadiusMeters)
				* DetailNoiseScale;
		}
		return Height;
	}

	virtual double GetDatumRadiusMeters() const override
	{
		return DatumRadiusMeters;
	}
};

/**
 * Build the authoritative height sampler for a planet definition. Both the
 * space-world planet actor and the separate EVA surface world use this so the
 * same Profile noise, relief scaling and detail stack are sampled everywhere.
 */
inline UCosmNoiseTerrainSampler* CreateNoiseTerrainSamplerForPlanet(
	UObject* Outer,
	const UPlanetDefinition* Planet,
	UCosmPlanetGeography* Geography = nullptr)
{
	if (!Planet)
	{
		return nullptr;
	}

	UCosmNoiseTerrainSampler* Sampler =
		NewObject<UCosmNoiseTerrainSampler>(Outer);
	Sampler->DatumRadiusMeters = Planet->RadiusMeters;
	Sampler->SeaLevelMeters = Planet->SeaLevelMeters;
	if (Planet->Recipe.IsLayered())
	{
		if (!Geography || !Geography->UsesLayeredTerrain())
		{
			Geography = NewObject<UCosmPlanetGeography>(Outer);
			Geography->InitializeForPlanet(*Planet);
		}
		Sampler->Geography = Geography;
		return Sampler;
	}
	Sampler->Geography = Geography;
	Sampler->DetailNoiseScale = Planet->DetailNoiseScale;

	const int32 FallbackSeed = static_cast<int32>(
		FCrc::StrCrc32(*Planet->DisplayName.ToString()) & 0x7fffffff);

	const FCosmPlanetSurfaceProfile& Profile = Planet->SurfaceProfile;
	if (Profile.bEnabled && Profile.Layers.Num() > 0)
	{
		UCosmNoiseStackDef* ProfileShape = NewObject<UCosmNoiseStackDef>(Outer);
		ProfileShape->BaseSeed = Planet->Shape
			? Planet->Shape->BaseSeed : FallbackSeed;
		const double Relief = FMath::Max(Profile.ReliefMeters, 1.0);
		for (const FCosmProfileNoiseLayer& Src : Profile.Layers)
		{
			FCosmNoiseLayer& Layer = ProfileShape->Layers.AddDefaulted_GetRef();
			Layer.Type = Src.Type;
			Layer.Frequency = FMath::Max(Src.Frequency, 0.0001);
			Layer.Amplitude = Src.AmplitudeFraction * Relief;
			Layer.Octaves = FMath::Clamp(Src.Octaves, 1, 12);
			Layer.Lacunarity = FMath::Max(Src.Lacunarity, 1.0);
			Layer.Gain = FMath::Clamp(Src.Gain, 0.0, 1.0);
			Layer.WarpAmount = FMath::Max(Src.WarpAmount, 0.0);
			Layer.BaseOffset = Src.OffsetFraction * Relief;
			Layer.SeedOffset = Src.SeedOffset;
		}
		Sampler->ShapeStack = ProfileShape;
		Sampler->bUseProfileHeight = true;
	}
	else
	{
		Sampler->ShapeStack = Planet->Shape;
	}

	if (!Planet->DetailNoiseStack)
	{
		UCosmNoiseStackDef* Detail = NewObject<UCosmNoiseStackDef>(Outer);
		Detail->BaseSeed = Planet->Shape
			? Planet->Shape->BaseSeed + 9001 : 9001;
		const bool bLunarProfile = Planet->SurfaceProfile.bEnabled
			&& Planet->SurfaceProfile.StyleId == TEXT("regolith");
		if (!Planet->bHasOcean && !bLunarProfile)
		{
			FCosmNoiseLayer& Craters = Detail->Layers.AddDefaulted_GetRef();
			Craters.Type = ECosmNoiseType::Crater;
			Craters.Frequency = 5.5;
			Craters.Amplitude = 180.0;
			Craters.Octaves = 1;
		}
		FCosmNoiseLayer& Warp = Detail->Layers.AddDefaulted_GetRef();
		Warp.Type = ECosmNoiseType::FBM;
		Warp.Frequency = Planet->bHasOcean ? 2.4 : 2.2;
		Warp.Amplitude = Planet->bHasOcean ? 35.0 : 65.0;
		Warp.Octaves = 4;
		Warp.WarpAmount = 0.35;
		// The runtime detail stack belongs to the shared definition so later
		// level transitions (space <-> EVA) sample the exact same relief.
		const_cast<UPlanetDefinition*>(Planet)->DetailNoiseStack = Detail;
	}
	Sampler->DetailNoiseStack = Planet->DetailNoiseStack;
	return Sampler;
}
