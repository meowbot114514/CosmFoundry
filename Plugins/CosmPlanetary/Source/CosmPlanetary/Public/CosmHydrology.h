#pragma once

#include "CoreMinimal.h"

class UCosmPlanetGeography;

/** One local hydrology/erosion sample (meters, local tangent plane, no curvature). */
struct FCosmHydrologySample
{
	/** Eroded/carved terrain elevation. */
	double HeightM = 0.0;

	/** Water surface elevation; equals HeightM on dry land. */
	double WaterSurfaceM = 0.0;

	/** Upstream cell count (dimensionless; one cell = CellSizeM^2). */
	double Flow = 0.0;

	bool bWater = false;
	bool bLake = false;
	bool bRiver = false;
};

/**
 * Local erosion + hydrology grid around one landing site.
 *
 * The grid is built once when the surface world loads, then read-only, so the
 * chunk/LOD builders can sample it from ParallelFor. It is intentionally a
 * flat tangent grid: planet curvature is applied by the consumer, and the
 * outer fade band blends back to the analytic planet height so the grid edge
 * is invisible.
 *
 * Pipeline: thermal erosion -> priority-flood depression filling -> D8 flow
 * direction + accumulation -> lake/river masks -> river channel carving.
 */
class COSMPLANETARY_API FCosmHydrologyGrid
{
public:
	void Reset();

	/**
	 * Build the grid.
	 *
	 * @param Geography      Planet geography (thread-safe height/elevation source).
	 * @param LandingDir     Unit direction of the tile world origin.
	 * @param East/North     Tangent basis matching the local map axes.
	 * @param LocalBaseM     Elevation subtracted so local z=0 is the local water table.
	 * @param PlanetRadiusM  Planet radius for mapping local meters back to directions.
	 * @param ExtentM        Full grid width/height in meters (centered on 0,0).
	 * @param Resolution     Vertices per side (odd recommended; cell = Extent/(N-1)).
	 * @param Seed           Decorrelation seed.
	 * @param WaterLevelM    Local sea level (0 for wet worlds, very low for dry worlds).
	 * @param HeightSampler  Analytic base height callback (erosion input), no curvature.
	 */
	void Build(
		const UCosmPlanetGeography* Geography,
		const FVector& LandingDir,
		const FVector& East,
		const FVector& North,
		double LocalBaseM,
		double PlanetRadiusM,
		double ExtentM,
		int32 Resolution,
		int32 Seed,
		double WaterLevelM,
		const TFunction<double(double, double)>& HeightSampler);

	bool IsValid() const { return N >= 2 && Heights.Num() == N * N; }
	int32 GetResolution() const { return N; }
	double GetExtentM() const { return ExtentM; }
	double GetCellSizeM() const { return CellM; }
	int32 GetRiverCellCount() const { return RiverCells; }
	int32 GetLakeCellCount() const { return LakeCells; }
	double GetBuildTimeMs() const { return BuildTimeMs; }

	bool IsInside(double LocalX, double LocalY) const
	{
		const double Half = ExtentM * 0.5;
		return LocalX >= -Half && LocalX <= Half && LocalY >= -Half && LocalY <= Half;
	}

	/** Bilinear sample. Returns false outside the grid. */
	bool Sample(double LocalX, double LocalY, FCosmHydrologySample& OutSample) const;

	/** Terrain height only (eroded/carved). Returns false outside the grid. */
	bool SampleHeight(double LocalX, double LocalY, double& OutHeightM) const;

	/** Save/load a pre-baked ground-layer grid (aligned with the planet asset). */
	bool SaveToFile(const FString& Path) const;
	bool LoadFromFile(
		const FString& Path,
		int32 ExpectedSeed,
		const FVector& ExpectedLandingDir,
		double ExpectedExtentM,
		int32 ExpectedResolution,
		double ExpectedWaterLevelM);

private:
	int32 N = 0;
	double ExtentM = 0.0;
	double CellM = 0.0;
	double LocalBaseM = 0.0;
	double WaterLevelM = 0.0;
	double PlanetRadiusM = 0.0;
	int32 Seed = 0;

	FVector LandingDir = FVector(0.0, 0.0, 1.0);
	FVector East = FVector(1.0, 0.0, 0.0);
	FVector North = FVector(0.0, 1.0, 0.0);

	/** Analytic base (erosion input), eroded/carved terrain, and water surface. */
	TArray<float> BaseHeights;
	TArray<float> Heights;
	TArray<float> WaterSurface;
	TArray<float> Flow;

	/** Smooth river mask (positive inside the channel) and its water surface. */
	TArray<float> RiverField;
	TArray<float> RiverSurface;

	/** Bit 0 = water, bit 1 = lake, bit 2 = river. */
	TArray<uint8> Flags;

	int32 RiverCells = 0;
	int32 LakeCells = 0;
	double BuildTimeMs = 0.0;

	int32 Index(int32 I, int32 J) const { return J * N + I; }
	FVector DirAt(double LocalX, double LocalY) const;
	float EdgeFade(double LocalX, double LocalY) const;
	void ThermalErosion(float TalusM, int32 Passes);
};
