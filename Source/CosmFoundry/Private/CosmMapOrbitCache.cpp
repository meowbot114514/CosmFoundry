#include "CosmMapOrbitCache.h"

#include "CosmKepler.h"
#include "Performance/CosmPerf.h"

namespace
{
	bool SameMapShape(const FOrbitalElements& A, const FOrbitalElements& B)
	{
		return A.SemiMajorAxisM == B.SemiMajorAxisM && A.Eccentricity == B.Eccentricity
			&& A.InclinationDeg == B.InclinationDeg && A.AscendingNodeDeg == B.AscendingNodeDeg
			&& A.ArgPeriapsisDeg == B.ArgPeriapsisDeg;
	}

	bool SameMapEphemeris(const FOrbitalElements& A, const FOrbitalElements& B)
	{
		return SameMapShape(A, B) && A.MeanAnomalyAtEpoch == B.MeanAnomalyAtEpoch
			&& A.EpochTimeSec == B.EpochTimeSec;
	}

	bool IsMapEllipse(const FOrbitalElements& E)
	{
		return E.SemiMajorAxisM > 0 && E.Eccentricity >= 0 && E.Eccentricity < 1;
	}

	template<typename T>
	T& AllocateMapEntry(TArray<T>& Entries, int32 Limit)
	{
		if (Entries.Num() < Limit) { return Entries.AddDefaulted_GetRef(); }
		T* Oldest = &Entries[0];
		for (T& Entry : Entries) { if (Entry.Access < Oldest->Access) { Oldest = &Entry; } }
		return *Oldest;
	}

	double PeriapsisSpeed(const FOrbitalElements& E, double GM)
	{
		return FMath::Sqrt(GM * (1 + E.Eccentricity) / (E.SemiMajorAxisM * (1 - E.Eccentricity)));
	}

	// A sliding window only removes a prefix and adds a suffix. Retain an interior
	// minimum iff it still lies inside, and the fastest possible relative motion
	// cannot reach its separation anywhere in the new suffix. Recheck from the
	// original solve time on each hit. Never extend the validity via cache hits.
	bool MapSuffixIsClear(const FOrbitalElements& Ship, const FOrbitalElements& Target, double GM,
		double PreviousEnd, double Advance, double BestDistance)
	{
		if (!IsMapEllipse(Ship) || !IsMapEllipse(Target)) { return false; }
		CosmKepler::FOrbitalState A, B;
		if (!CosmKepler::SolveState(Ship, GM, PreviousEnd, A)
			|| !CosmKepler::SolveState(Target, GM, PreviousEnd, B)) { return false; }
		const double Reach = Advance * (PeriapsisSpeed(Ship, GM) + PeriapsisSpeed(Target, GM));
		return FVector::Dist(A.PosM, B.PosM) > BestDistance + Reach + 0.01;
	}
}

FCosmMapOrbitCache::FOutline* FCosmMapOrbitCache::Ellipse(
	const FOrbitalElements& E, int32 Segments, double MeanSampleGM)
{
	if (Segments < 3 || Segments > MaxSegments || !IsMapEllipse(E)) { return nullptr; }
	++ShapeStats.Queries;
	for (FOutline& Shape : Outlines)
	{
		if (Shape.PointsM.Num() == Segments + 1 && Shape.MeanSampleGM == MeanSampleGM
			&& SameMapShape(Shape.Elements, E))
		{
			++ShapeStats.Hits;
			Shape.Access = ++Sequence;
			return &Shape;
		}
	}
	FOutline& Shape = AllocateMapEntry(Outlines, MaxOutlines);
	Shape.Elements = E;
	Shape.MeanSampleGM = MeanSampleGM;
	Shape.Access = ++Sequence;
	Shape.Pixels.Reset();
	Shape.PointsM.SetNumUninitialized(Segments + 1);
	if (MeanSampleGM > 0.0)
	{
		FOrbitalElements Sample = E;
		Sample.EpochTimeSec = 0;
		for (int32 I = 0; I < Segments; ++I)
		{
			Sample.MeanAnomalyAtEpoch = 2.0 * UE_DOUBLE_PI * I / Segments;
			CosmKepler::FOrbitalState State;
			if (!CosmKepler::SolveState(Sample, MeanSampleGM, 0.0, State))
			{
				Shape.PointsM.Reset();
				return nullptr;
			}
			Shape.PointsM[I] = State.PosM;
		}
		Shape.PointsM.Last() = Shape.PointsM[0];
	}
	else if (!CosmKepler::SampleEllipseOutline(E, Shape.PointsM))
	{
		Shape.PointsM.Reset();
		return nullptr;
	}
	return &Shape;
}

void FCosmMapOrbitCache::Project(FOutline& Path, FVector OriginCm, double CmPerM, FIntRect Rect,
	const FMatrix& Matrix, bool bRelative, TFunctionRef<bool(FVector, FVector2D&)> ProjectPoint)
{
	++ProjectionStats.Queries;
	if (!Path.Pixels.IsEmpty() && OriginCm == Path.OriginCm && CmPerM == Path.Scale
		&& Rect == Path.Rect && Matrix == Path.Matrix && bRelative == Path.bRelative)
	{
		++ProjectionStats.Hits;
		return;
	}
	Path.OriginCm = OriginCm;
	Path.Scale = CmPerM;
	Path.Rect = Rect;
	Path.Matrix = Matrix;
	Path.bRelative = bRelative;
	const int32 Count = Path.PointsM.Num();
	Path.Pixels.SetNumUninitialized(Count);
	Path.Visible.SetNumUninitialized(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		Path.Visible[I] = ProjectPoint(OriginCm + Path.PointsM[I] * CmPerM, Path.Pixels[I]);
	}
	Path.Blocks.Reset();
	for (int32 First = 0; First < Count-1; First += FOutline::BlockSize)
	{
		FBox2D& Box = Path.Blocks.Emplace_GetRef(ForceInit);
		const int32 End = FMath::Min(Count-1, First + FOutline::BlockSize);
		for (int32 I = First; I <= End; ++I)
		{
			if (Path.Visible[I]) { Box += Path.Pixels[I]; }
		}
	}
}

int32 FCosmMapOrbitCache::FOutline::NearestChord(FVector2D Mouse, double RadiusPx) const
{
	double BestSq = FMath::Square(RadiusPx);
	int32 Best = INDEX_NONE;
	for (int32 B = 0; B < Blocks.Num(); ++B)
	{
		if (!Blocks[B].bIsValid || Blocks[B].ComputeSquaredDistanceToPoint(Mouse) >= BestSq) { continue; }
		const int32 End = FMath::Min(Pixels.Num()-1, (B+1)*BlockSize);
		for (int32 I = B*BlockSize; I < End; ++I)
		{
			if (!Visible[I] || !Visible[I+1]) { continue; }
			const FVector2D D = Pixels[I+1] - Pixels[I];
			const double Alpha = FMath::Clamp(FVector2D::DotProduct(Mouse - Pixels[I], D)
				/ FMath::Max(D.SizeSquared(), 1.e-12), 0.0, 1.0);
			const double Sq = (Pixels[I] + D * Alpha - Mouse).SizeSquared();
			if (Sq < BestSq) { BestSq = Sq; Best = I; }
		}
	}
	return Best;
}

int32 FCosmMapOrbitCache::FOutline::NearestVertex(FVector2D Mouse, double& OutDistanceSq) const
{
	OutDistanceSq = TNumericLimits<double>::Max();
	int32 Best = INDEX_NONE;
	for (int32 B = 0; B < Blocks.Num(); ++B)
	{
		if (!Blocks[B].bIsValid || Blocks[B].ComputeSquaredDistanceToPoint(Mouse) >= OutDistanceSq) { continue; }
		const int32 End = FMath::Min(Pixels.Num()-1, (B+1)*BlockSize);
		for (int32 I = B*BlockSize; I < End; ++I)
		{
			if (!Visible[I]) { continue; }
			const double Sq = (Pixels[I] - Mouse).SizeSquared();
			if (Sq < OutDistanceSq) { OutDistanceSq = Sq; Best = I; }
		}
	}
	return Best;
}

bool FCosmMapOrbitCache::ClosestApproach(const FOrbitalElements& Ship, const FOrbitalElements& Target,
	double GM, double StartSec, double HorizonSec, int32 Samples, CosmMapOrbit::FClosestApproach& Out)
{
	++ForecastStats.Queries;
	FForecast* Previous = nullptr;
	for (FForecast& Entry : Forecasts)
	{
		if (Entry.GM != GM || Entry.Samples != Samples || Entry.HorizonSec != HorizonSec
			|| !SameMapEphemeris(Ship, Entry.Ship) || !SameMapEphemeris(Target, Entry.Target)) { continue; }
		const double Advance = StartSec - Entry.StartSec;
		const double End = Entry.StartSec + Entry.HorizonSec;
		if (Advance == 0 || (Advance > 0 && Advance <= 1 && Entry.Result.TimeSec > StartSec
			&& Entry.Result.TimeSec < End && MapSuffixIsClear(Ship, Target, GM, End,
				Advance, Entry.Result.DistanceM)))
		{
			Entry.Access = ++Sequence;
			Out = Entry.Result;
			++ForecastStats.Hits;
			return true;
		}
		Previous = &Entry;
		break;
	}
	if (!CosmMapOrbit::ClosestApproach(Ship, Target, GM, StartSec, HorizonSec, Samples, Out)) { return false; }
	FForecast& Entry = Previous ? *Previous : AllocateMapEntry(Forecasts, MaxForecasts);
	Entry = FForecast{Ship, Target, GM, StartSec, HorizonSec, Samples, Out, ++Sequence};
	return true;
}

bool FCosmMapOrbitCache::EncounterWithBody(const FOrbitalElements& Ship, const FOrbitalElements& Target,
	double GM, double StartSec, double HorizonSec, double BodyGM, double SurfaceM, double SoiM,
	int32 Samples, CosmMapOrbit::FEncounter& Out)
{
	Out = {};
	if (SoiM > 0 && IsMapEllipse(Ship) && IsMapEllipse(Target))
	{
		const double Inner = FMath::Max(Ship.SemiMajorAxisM * (1 - Ship.Eccentricity),
			Target.SemiMajorAxisM * (1 - Target.Eccentricity));
		const double Outer = FMath::Min(Ship.SemiMajorAxisM * (1 + Ship.Eccentricity),
			Target.SemiMajorAxisM * (1 + Target.Eccentricity));
		if (Inner > Outer + SoiM + 0.01)
		{
			++RadialRejects;
			return false;
		}
	}
	CosmMapOrbit::FClosestApproach Closest;
	return BodyGM > 0 && ClosestApproach(Ship, Target, GM, StartSec, HorizonSec, Samples, Closest)
		&& CosmMapOrbit::ClassifyEncounter(Closest, BodyGM, SurfaceM, SoiM, Out);
}

void FCosmMapOrbitCache::PublishFrame(int32 SegmentCount)
{
	if (CosmPerf::IsCapturing())
	{
		using namespace CosmPerf;
		static const auto Entries = RegisterMetric(TEXT("cosm.map.orbit_cache_entries"), ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Map"));
		static const auto Geometry = RegisterMetric(TEXT("cosm.map.geometry_hit_ratio"), ECosmPerfMetricType::Gauge, TEXT("ratio"), TEXT("Map"));
		static const auto Projection = RegisterMetric(TEXT("cosm.map.projection_hit_ratio"), ECosmPerfMetricType::Gauge, TEXT("ratio"), TEXT("Map"));
		static const auto Forecast = RegisterMetric(TEXT("cosm.map.prediction_hit_ratio"), ECosmPerfMetricType::Gauge, TEXT("ratio"), TEXT("Map"));
		static const auto Rejects = RegisterMetric(TEXT("cosm.map.encounter_rejects"), ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Map"));
		static const auto Segments = RegisterMetric(TEXT("cosm.map.dynamic_segments"), ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Map"));
		SetGauge(Entries, Outlines.Num() + Forecasts.Num());
		if (ShapeStats.Queries) { SetGauge(Geometry, ShapeStats.Ratio()); }
		if (ProjectionStats.Queries) { SetGauge(Projection, ProjectionStats.Ratio()); }
		if (ForecastStats.Queries) { SetGauge(Forecast, ForecastStats.Ratio()); }
		SetGauge(Rejects, RadialRejects);
		SetGauge(Segments, SegmentCount);
	}
	ShapeStats = ProjectionStats = ForecastStats = {};
	RadialRejects = 0;
}
