#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "CosmNoise.generated.h"

/**
 * Deterministic, stateless, thread-safe procedural noise.
 *
 * Everything here is a pure function of (position, seed). No permutation
 * tables to mutate, no globals. This is the foundation for:
 *  - multithreaded terrain generation (P2 upgrade: move builds to Task threads)
 *  - save-file compactness (a planet is just a seed + layer parameters)
 *  - eventual multiplayer determinism (same seed => same planet on every peer)
 */

UENUM(BlueprintType)
enum class ECosmNoiseType : uint8
{
	/** Classic fractal brownian motion. Good for continents / rolling hills. */
	FBM,
	/** 1 - |n| octaves. Sharp mountain ridges. */
	Ridged,
	/** |n| octaves. Puffy billow shapes. */
	Billow,
	/** Cheap cellular crater approximation. Legacy shape kept for old worlds. */
	Crater,
	/** Constant offset plane. Useful as a base / plateau. */
	Constant,
	/** Multi-scale lunar morphology: maria, simple/complex craters and ejecta. */
	LunarCrater
};

/** One layer in a UCosmNoiseStackDef. Evaluated top to bottom, summed. */
USTRUCT(BlueprintType)
struct FCosmNoiseLayer
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Layer")
	bool bEnabled = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Layer")
	ECosmNoiseType Type = ECosmNoiseType::FBM;

	/** Base frequency applied to the unit direction vector (cycles per unit sphere). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Layer", meta = (ClampMin = "0.0001"))
	double Frequency = 4.0;

	/** Peak output displacement in meters. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Layer")
	double Amplitude = 3000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Layer", meta = (ClampMin = "1", ClampMax = "12"))
	int32 Octaves = 6;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Layer")
	double Lacunarity = 2.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Layer")
	double Gain = 0.5;

	/** Domain warping strength in input units; 0 disables. Adds 3 noise evals. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Layer")
	double WarpAmount = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Layer")
	double BaseOffset = 0.0;

	/** Added to the stack's BaseSeed so each layer decorrelates. */
	UPROPERTY(EditAnywhere, Category = "Layer")
	int32 SeedOffset = 0;
};

/**
 * A data-defined stack of noise layers = the "shape" of a planet.
 * New planet shapes = new instances of this asset, zero code.
 */
UCLASS(BlueprintType)
class COSMPLANETARY_API UCosmNoiseStackDef : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shape")
	TArray<FCosmNoiseLayer> Layers;

	/** Master seed. Everything below derives from this + per-layer offsets. */
	UPROPERTY(EditAnywhere, Category = "Shape")
	int64 BaseSeed = 1337;

	/**
	 * Evaluate surface displacement (meters, may be negative) for a unit
	 * direction in planet-local space. Pure function, thread safe.
	 * ReferenceRadiusMeters is required by physical-scale layers (LunarCrater);
	 * non-positive values fall back to the 600 km Dustmoon reference radius.
	 */
	double EvalHeightMeters(const FVector& UnitDir, double ReferenceRadiusMeters = 0.0) const;

	/** Convenience: single FBM sample of the given coordinates. */
	static double FBM3(const FVector& P, int32 Octaves, double Lacunarity, double Gain, int32 Seed);
};

namespace CosmNoise
{
	/** One cell scale only. Body-local unit direction, datum radius and result in metres. */
	double ImpactReliefM(const FVector& Up, double RadiusM, double Cells, double Density,
		double DepthRatio, double Rim, double Age, int32 Seed);
	/** 3D simplex noise, roughly [-1,1]. Stateless; seed decorrelates regions. */
	COSMPLANETARY_API double Simplex3(double X, double Y, double Z, int32 Seed);

	/** Ridged multifractal, roughly [0,1]. */
	COSMPLANETARY_API double Ridged3(const FVector& P, int32 Octaves, double Lacunarity, double Gain, int32 Seed);

	/** Billow, roughly [0,1]. */
	COSMPLANETARY_API double Billow3(const FVector& P, int32 Octaves, double Lacunarity, double Gain, int32 Seed);

	/**
	 * Cheap crater field: one possible crater per cell of a sparse 3D grid over
	 * the sphere coordinates. Returns depth contribution in [-1,0] plus a
	 * small rim bump. Multiply by amplitude at the call site.
	 */
	COSMPLANETARY_API double CraterField(const FVector& P, double Frequency, int32 Seed);

	/** Lunar simple -> complex transition and empirical depth/rim ratios. */
	struct FLunarCraterMorphology
	{
		bool bComplex = false;
		double DepthRatio = 0.18;
		double RimRatio = 0.045;
	};
	COSMPLANETARY_API FLunarCraterMorphology LunarCraterMorphology(
		double DiameterM, double TransitionDiameterM = 16000.0);

	/**
	 * Single crater height profile in metres (relative to the pre-impact
	 * surface, visual-scale compressed) at NormalizedRadius = r / crater rim radius.
	 * Simple craters are bowls with raised rims; complex craters add a flat
	 * floor, wall terraces, a central peak and an ejecta blanket.
	 */
	COSMPLANETARY_API double LunarCraterProfileMeters(
		double NormalizedRadius, double DiameterM, double Freshness,
		int32 Seed, bool bForceComplex = false);

	/**
	 * Multi-scale lunar terrain sample normalized around [-1, 1].
	 * Combines highlands and smooth dark mare basins, a deterministic sparse
	 * population of large simple/complex craters (D up to ~0.16 R) and
	 * log-spaced cellular crater bands whose count scales as N(>D) ~ D^-2.
	 * The physical crater depth/rim scaling uses ReferenceRadiusMeters.
	 */
	COSMPLANETARY_API double LunarCraterField(
		const FVector& UnitDir, double ReferenceRadiusMeters,
		double BaseCellFrequency, int32 Bands, double BandLacunarity,
		double Density, int32 Seed);
}
