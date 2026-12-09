#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "CosmHexGrid.generated.h"

/**
 * Geodesic hex grid on the unit sphere.
 *
 * The grid is the dual of a subdivided icosahedron: every triangle vertex owns
 * one polygon (12 pentagons, the rest hexagons). It is the single source of
 * tile geometry for the whole-planet map and for colony districts.
 *
 * All directions are planet-local unit vectors. Cell indices are stable for a
 * given Frequency because generation is deterministic and serial.
 */
UCLASS(Transient)
class COSMPLANETARY_API UCosmHexGrid : public UObject
{
	GENERATED_BODY()

public:
	/** Build (or rebuild) the grid. Frequency is clamped to [4, 96]. */
	void Build(int32 InFrequency);

	bool IsBuilt() const { return bBuilt; }
	int32 GetFrequency() const { return Frequency; }
	int32 GetCellCount() const { return Centers.Num(); }
	int32 Num() const { return Centers.Num(); }

	const FVector& GetCenterDir(int32 CellIndex) const;
	int32 GetCornerCount(int32 CellIndex) const;
	void CopyCorners(int32 CellIndex, TArray<FVector>& OutCorners) const;

	int32 GetNeighborCount(int32 CellIndex) const;
	int32 GetNeighbor(int32 CellIndex, int32 NeighborSlot) const;

	/** Nearest cell center (Voronoi cell containing the direction). */
	int32 FindCellAtDir(const FVector& PlanetLocalUnitDir) const;

	/** Vertex-to-vertex span of the cell in meters (2 * circumradius). */
	double GetSpanM(int32 CellIndex, double RadiusM) const;

	/** Spherical polygon area of the cell in square meters. */
	double GetAreaM2(int32 CellIndex, double RadiusM) const;

	/**
	 * Colony tile frequency for a target cell span.
	 * span ~= 1.214 * Radius / Frequency for the icosahedral dual.
	 */
	static int32 ComputeFrequency(double RadiusM, double TargetSpanM);

private:
	UPROPERTY(Transient)
	TArray<FVector> Centers;

	UPROPERTY(Transient)
	TArray<FVector> CornerDirs;

	/** CornerOffsets[i] .. CornerOffsets[i+1] index into CornerDirs. */
	UPROPERTY(Transient)
	TArray<int32> CornerOffsets;

	UPROPERTY(Transient)
	TArray<int32> NeighborIndices;

	/** NeighborOffsets[i] .. NeighborOffsets[i+1] index into NeighborIndices. */
	UPROPERTY(Transient)
	TArray<int32> NeighborOffsets;

	/** Direction buckets for O(1)-ish nearest-center queries. */
	TArray<TArray<int32>> LookupBuckets;

	int32 Frequency = 0;
	bool bBuilt = false;

	static constexpr int32 LookupResolution = 32;

	int32 MakeLookupKey(const FVector& Dir) const;
	void BuildLookupBuckets();
};