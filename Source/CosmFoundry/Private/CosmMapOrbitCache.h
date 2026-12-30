#pragma once

#include "CoreMinimal.h"
#include "CosmMapOrbitMath.h"

/** Game-thread, per-open-map presentation data only. No actors or UObject references. */
class FCosmMapOrbitCache
{
public:
	static constexpr int32 MaxOutlines = 64;
	static constexpr int32 MaxForecasts = 48;
	static constexpr int32 MaxSegments = 512;

	struct FOutline
	{
		TArray<FVector> PointsM;
		TArray<FVector2D> Pixels;
		TArray<uint8> Visible;
		uint64 Access = 0;

		// Each block includes its last endpoint and the next block's first endpoint.
		// The arrays remain valid only until the next lookup in the same cache.
		int32 NearestChord(FVector2D Mouse, double RadiusPx) const;
		int32 NearestVertex(FVector2D Mouse, double& OutDistanceSq) const;
	private:
		friend class FCosmMapOrbitCache;
		static constexpr int32 BlockSize = 16;
		FOrbitalElements Elements;
		double MeanSampleGM = 0;
		FMatrix Matrix = FMatrix::Identity;
		FIntRect Rect = FIntRect(0,0,0,0);
		FVector OriginCm = FVector::ZeroVector;
		double Scale = 0;
		bool bRelative = false;
		TArray<FBox2D> Blocks;
	};

	// MeanSampleGM > 0 uses the existing uniform mean-anomaly spacing of node handles.
	// Other paths use uniform eccentric anomaly. Phase does not change a closed outline.
	FOutline* Ellipse(const FOrbitalElements& E, int32 Segments, double MeanSampleGM = 0);
	void Project(FOutline& Path, FVector OriginCm, double CmPerM, FIntRect Rect,
		const FMatrix& Matrix, bool bRelative, TFunctionRef<bool(FVector, FVector2D&)> ProjectPoint);

	bool ClosestApproach(const FOrbitalElements& Ship, const FOrbitalElements& Target,
		double GM, double StartSec, double HorizonSec, int32 Samples, CosmMapOrbit::FClosestApproach& Out);
	bool EncounterWithBody(const FOrbitalElements& Ship, const FOrbitalElements& Target,
		double GM, double StartSec, double HorizonSec, double BodyGM, double SurfaceM,
		double SoiM, int32 Samples, CosmMapOrbit::FEncounter& Out);

	int32 NumOutlines() const { return Outlines.Num(); }
	int32 NumForecasts() const { return Forecasts.Num(); }
	int32 ForecastHits() const { return ForecastStats.Hits; }
	int32 RejectedPairs() const { return RadialRejects; }
	void PublishFrame(int32 SegmentCount);

private:
	struct FForecast
	{
		FOrbitalElements Ship;
		FOrbitalElements Target;
		double GM = 0;
		double StartSec = 0;
		double HorizonSec = 0;
		int32 Samples = 0;
		CosmMapOrbit::FClosestApproach Result;
		uint64 Access = 0;
	};

	struct FStats
	{
		int32 Queries = 0, Hits = 0;
		double Ratio() const { return Queries ? double(Hits) / Queries : 0.0; }
	};
	FStats ShapeStats, ProjectionStats, ForecastStats;
	int32 RadialRejects = 0;
	uint64 Sequence = 0;
	TArray<FOutline> Outlines;
	TArray<FForecast> Forecasts;
};
