#include "CosmPlanetSeedFit.h"

#include "Async/ParallelFor.h"
#include "HAL/PlatformMisc.h"
#include "Math/RandomStream.h"
#include "UObject/Package.h"

#include <atomic>

namespace
{
	FVector DirectionFromLatLon(double LatDeg, double LonDeg)
	{
		return FRotator(LatDeg, LonDeg, 0.0).Vector();
	}

	struct FDirectionLabel
	{
		FVector Dir;
		uint8 Label = 0;
	};

	struct FScore
	{
		double Balanced = 0.0;
		double Accuracy = 0.0;
	};

	FCosmPainterCandidate MakeCandidate(ECosmPainterKind Kind, const FCosmPlanetRecipe& Base,
		int32 LandSeed, int32 CoastSeed, double OceanFraction, double Maria, const FScore& Score)
	{
		FCosmPainterCandidate C;
		C.LandSeed = LandSeed;
		C.CoastSeed = CoastSeed;
		C.OceanFraction = OceanFraction;
		C.Maria = Maria;
		C.Score = Score.Balanced;
		C.Accuracy = Score.Accuracy;
		(void)Base;
		(void)Kind;
		return C;
	}

	FScore EvalEarth(UCosmPlanetGeography& Geo, const FCosmPlanetRecipe& Base,
		const TArray<FDirectionLabel>& Samples, int32 LandSeed, int32 CoastSeed, double OceanFraction)
	{
		FCosmPlanetRecipe R = Base;
		R.Kind = FCosmPlanetRecipe::EKind::Earth;
		R.LandSeed = LandSeed;
		R.CoastSeed = CoastSeed;
		R.OceanFraction = FMath::Clamp(OceanFraction, 0.05, 0.95);
		// The final ocean threshold uses the same 16,384-point quantile as the
		// game. Climate grids are irrelevant for the land mask, so skip them.
		Geo.Initialize(int32(R.NoiseSeed), int32(R.TectonicPlates), R.ContinentalFraction,
			2000000.0, R.SeaLevel, R.BaseTemperature, true, R.OceanFraction, R, true, true);

		int32 LandTotal = 0, LandHit = 0, OceanTotal = 0, OceanHit = 0;
		for (const FDirectionLabel& S : Samples)
		{
			const bool bOcean = Geo.IsFoundationOcean(S.Dir);
			if (S.Label == 2)
			{
				++OceanTotal;
				if (bOcean) { ++OceanHit; }
			}
			else if (S.Label == 1)
			{
				++LandTotal;
				if (!bOcean) { ++LandHit; }
			}
		}
		FScore Out;
		if (LandTotal + OceanTotal <= 0)
		{
			return Out;
		}
		Out.Accuracy = double(LandHit + OceanHit) / double(LandTotal + OceanTotal);
		Out.Balanced = 0.5 * (double(LandHit) / FMath::Max(1, LandTotal)
			+ double(OceanHit) / FMath::Max(1, OceanTotal));
		return Out;
	}

	FScore EvalMoon(const FCosmPlanetRecipe& Base, const TArray<FVector>& Dirs,
		const TArray<uint8>& Labels, int32 PrimaryCount, int32 PaintedCount,
		int32 CoastSeed, double& OutMaria, TArray<double>& Fields, TArray<double>& Sorted)
	{
		FScore Out;
		if (Dirs.IsEmpty() || PaintedCount <= 0)
		{
			return Out;
		}
		const int32 N = Dirs.Num();
		FCosmPlanetRecipe MareRecipe = Base;
		MareRecipe.CoastSeed = CoastSeed == 0 ? Base.Resolve(Base.CoastSeed) : double(CoastSeed);
		Fields.SetNumUninitialized(N);
		for (int32 I = 0; I < N; ++I)
		{
			Fields[I] = MareRecipe.MareField(Dirs[I]);
		}

		// Choose the Maria threshold whose global maria share matches the
		// painted primary share. MareWeight crosses 0.5 exactly at Threshold.
		const double TargetMariaShare = FMath::Clamp(double(PrimaryCount) / double(PaintedCount), 0.0, 1.0);
		Sorted = Fields;
		Sorted.Sort();
		const int32 ThresholdIndex = FMath::Clamp(
			FMath::FloorToInt32((1.0 - TargetMariaShare) * double(N)), 0, N - 1);
		const double Threshold = Sorted[ThresholdIndex];
		double Maria = FMath::Clamp((1.18 - Threshold) / 2.36, 0.0, 1.0);
		Maria = FMath::Clamp(FMath::RoundToDouble(Maria * 100.0) / 100.0, 0.0, 1.0);
		OutMaria = Maria;
		const double ActualThreshold = 1.18 - 2.36 * Maria;

		int32 MariaTotal = 0, MariaHit = 0, HighlandTotal = 0, HighlandHit = 0;
		for (int32 I = 0; I < N; ++I)
		{
			if (Labels[I] == 0) { continue; }
			const bool bMaria = Fields[I] >= ActualThreshold;
			if (Labels[I] == 1)
			{
				++MariaTotal;
				if (bMaria) { ++MariaHit; }
			}
			else if (Labels[I] == 2)
			{
				++HighlandTotal;
				if (!bMaria) { ++HighlandHit; }
			}
		}
		if (MariaTotal + HighlandTotal <= 0)
		{
			return Out;
		}
		Out.Accuracy = double(MariaHit + HighlandHit) / double(MariaTotal + HighlandTotal);
		Out.Balanced = 0.5 * (double(MariaHit) / FMath::Max(1, MariaTotal)
			+ double(HighlandHit) / FMath::Max(1, HighlandTotal));
		return Out;
	}

	struct FCandidateLess
	{
		bool operator()(const FCosmPainterCandidate& A, const FCosmPainterCandidate& B) const
		{
			if (A.Score != B.Score) { return A.Score > B.Score; }
			if (A.Accuracy != B.Accuracy) { return A.Accuracy > B.Accuracy; }
			if (A.LandSeed != B.LandSeed) { return A.LandSeed < B.LandSeed; }
			return A.CoastSeed < B.CoastSeed;
		}
	};
}

void FCosmPainterTarget::Reset(int32 InWidth, int32 InHeight)
{
	Width = FMath::Clamp(InWidth, 8, 2048);
	Height = FMath::Clamp(InHeight, 4, 1024);
	Labels.Init(0, Width * Height);
}

void FCosmPainterTarget::Clear()
{
	if (Labels.Num() != Width * Height)
	{
		Labels.Init(0, Width * Height);
	}
	else
	{
		FMemory::Memzero(Labels.GetData(), Labels.Num());
	}
}

uint8 FCosmPainterTarget::LabelAt(const FVector& Dir) const
{
	if (Labels.Num() != Width * Height || Dir.IsNearlyZero())
	{
		return 0;
	}
	const FVector D = Dir.GetSafeNormal();
	const double Lat = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(D.Z, -1.0, 1.0)));
	const double Lon = FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X));
	const int32 X = FMath::Clamp(FMath::FloorToInt32((Lon + 180.0) / 360.0 * double(Width)), 0, Width - 1);
	const int32 Y = FMath::Clamp(FMath::FloorToInt32((90.0 - Lat) / 180.0 * double(Height)), 0, Height - 1);
	return Labels[Y * Width + X];
}

void FCosmPainterTarget::Paint(const FVector& CenterDir, double RadiusDeg, uint8 Label)
{
	if (Labels.Num() != Width * Height || CenterDir.IsNearlyZero())
	{
		return;
	}
	const FVector Center = CenterDir.GetSafeNormal();
	const double Radius = FMath::Clamp(RadiusDeg, 0.25, 180.0);
	const double CenterLat = Center.Rotation().Pitch;
	const double LatMin = FMath::Max(-90.0, CenterLat - Radius);
	const double LatMax = FMath::Min(90.0, CenterLat + Radius);
	const int32 Y0 = FMath::Clamp(FMath::FloorToInt32((90.0 - LatMax) / 180.0 * double(Height)), 0, Height - 1);
	const int32 Y1 = FMath::Clamp(FMath::FloorToInt32((90.0 - LatMin) / 180.0 * double(Height)), 0, Height - 1);
	const double CosRadius = FMath::Cos(FMath::DegreesToRadians(Radius));

	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		const double Lat = 90.0 - (double(Y) + 0.5) * 180.0 / double(Height);
		// Cheap row rejection: at most 180 degrees of longitude can be covered.
		for (int32 X = 0; X < Width; ++X)
		{
			const double Lon = -180.0 + (double(X) + 0.5) * 360.0 / double(Width);
			const FVector Cell = DirectionFromLatLon(Lat, Lon);
			if (FVector::DotProduct(Cell, Center) >= CosRadius)
			{
				Labels[Y * Width + X] = Label;
			}
		}
	}
}

FCosmPainterTargetStats MeasurePainterTarget(const FCosmPainterTarget& Target, int32 SampleCount)
{
	FCosmPainterTargetStats Stats;
	const int32 N = FMath::Clamp(SampleCount, 256, 32768);
	Stats.Samples = N;
	for (int32 I = 0; I < N; ++I)
	{
		const double Z = 1.0 - 2.0 * (double(I) + 0.5) / double(N);
		const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const double A = double(I) * 2.399963229728653;
		const FVector Dir(R * FMath::Cos(A), R * FMath::Sin(A), Z);
		const uint8 Label = Target.LabelAt(Dir);
		if (Label == 1) { ++Stats.Primary; }
		else if (Label == 2) { ++Stats.Secondary; }
	}
	Stats.Painted = Stats.Primary + Stats.Secondary;
	Stats.PrimaryFraction = double(Stats.Primary) / double(N);
	Stats.SecondaryFraction = double(Stats.Secondary) / double(N);
	Stats.UnpaintedFraction = double(N - Stats.Painted) / double(N);
	if (Stats.Painted > 0)
	{
		Stats.PrimaryShareOfPainted = double(Stats.Primary) / double(Stats.Painted);
		const double OceanShare = double(Stats.Secondary) / double(Stats.Painted);
		Stats.SuggestedOceanFraction = FMath::Clamp(
			FMath::RoundToDouble(OceanShare * 100.0) / 100.0, 0.05, 0.95);
	}
	return Stats;
}

int32 DefaultPainterFitWorkerCount()
{
	return FMath::Clamp(FPlatformMisc::NumberOfCores(), 2, 8);
}

void AllocatePainterFitWorkers(FCosmPainterFitWorkers& Workers, int32 Count)
{
	Workers.Geos.Reset();
	const int32 N = FMath::Clamp(Count, 1, 32);
	for (int32 I = 0; I < N; ++I)
	{
		UCosmPlanetGeography* Geo = NewObject<UCosmPlanetGeography>(GetTransientPackage());
		Workers.Geos.Emplace(Geo);
	}
}

FCosmPainterFitResult FitPainterSeeds(
	const FCosmPlanetRecipe& BaseRecipe,
	ECosmPainterKind Kind,
	const FCosmPainterTarget& Target,
	const FCosmPainterFitOptions& Options,
	FCosmPainterFitWorkers* Workers,
	TFunction<void(int32, int32)> Progress)
{
	FCosmPainterFitResult Out;
	Out.Kind = Kind;

	FCosmPainterFitOptions Opt = Options;
	Opt.CandidateCount = FMath::Clamp(Options.CandidateCount, 16, 20000);
	Opt.SampleCount = FMath::Clamp(Options.SampleCount, 512, 16384);
	Opt.KeepTop = FMath::Clamp(Options.KeepTop, 1, 16);

	if (Target.Labels.Num() != Target.Width * Target.Height)
	{
		Out.Error = TEXT("Target canvas is not initialized");
		return Out;
	}

	const int32 N = Opt.SampleCount;
	Out.SampleCount = N;
	Out.PaintedSampleCount = 0;
	TArray<FVector> Dirs;
	TArray<uint8> Labels;
	TArray<FDirectionLabel> Samples;
	Dirs.SetNumUninitialized(N);
	Labels.SetNumUninitialized(N);
	Samples.Reserve(N);
	int32 PrimaryCount = 0, SecondaryCount = 0;
	for (int32 I = 0; I < N; ++I)
	{
		const double Z = 1.0 - 2.0 * (double(I) + 0.5) / double(N);
		const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const double A = double(I) * 2.399963229728653;
		const FVector Dir(R * FMath::Cos(A), R * FMath::Sin(A), Z);
		Dirs[I] = Dir;
		const uint8 Label = Target.LabelAt(Dir);
		Labels[I] = Label;
		if (Label == 1) { ++PrimaryCount; }
		else if (Label == 2) { ++SecondaryCount; }
		if (Label != 0)
		{
			FDirectionLabel& S = Samples.AddDefaulted_GetRef();
			S.Dir = Dir;
			S.Label = Label;
		}
	}
	const int32 PaintedCount = PrimaryCount + SecondaryCount;
	Out.PaintedSampleCount = PaintedCount;
	if (PrimaryCount < 16 || SecondaryCount < 16)
	{
		Out.Error = Kind == ECosmPainterKind::Earth
			? TEXT("Paint both Land and Ocean before fitting")
			: TEXT("Paint both Maria and Highland before fitting");
		return Out;
	}

	const double PrimaryShare = double(PrimaryCount) / double(PaintedCount);
	const double OceanFraction = FMath::Clamp(
		FMath::RoundToDouble((1.0 - PrimaryShare) * 100.0) / 100.0, 0.05, 0.95);
	Out.SuggestedOceanFraction = OceanFraction;
	Out.SuggestedMaria = 0.32;

	uint32 Hash = 2166136261u;
	for (int32 I = 0; I < Target.Labels.Num(); ++I)
	{
		Hash ^= Target.Labels[I];
		Hash *= 16777619u;
	}
	Hash ^= uint32(Kind) * 2654435761u;
	const int32 SearchSeed = Opt.SearchSeed != 0
		? Opt.SearchSeed : FMath::Max(1, int32(Hash & 0x7fffffff));
	FRandomStream Rng(SearchSeed);

	std::atomic<int32> DoneCounter{ 0 };
	TArray<FCosmPainterCandidate> All;
	const int32 TotalSteps = 1 + Opt.CandidateCount;
	auto TickProgress = [&]()
	{
		const int32 Done = ++DoneCounter;
		if (Progress) { Progress(Done, TotalSteps); }
	};

	if (Kind == ECosmPainterKind::Earth)
	{
		FCosmPainterFitWorkers LocalWorkers;
		FCosmPainterFitWorkers* Use = Workers;
		if (!Use || Use->Num() <= 0)
		{
			AllocatePainterFitWorkers(LocalWorkers, DefaultPainterFitWorkerCount());
			Use = &LocalWorkers;
		}
		const int32 WorkerCount = FMath::Max(1, Use->Num());

		FCosmPlanetRecipe Base = BaseRecipe;
		Base.Kind = FCosmPlanetRecipe::EKind::Earth;
		const int32 InitialLand = Base.Resolve(Base.LandSeed);
		const int32 InitialCoast = Base.Resolve(Base.CoastSeed);

		FCosmPainterCandidate Best;
		{
			const FScore Score = EvalEarth(*Use->Geos[0].Get(), Base, Samples, InitialLand, InitialCoast, OceanFraction);
			Best = MakeCandidate(Kind, Base, InitialLand, InitialCoast, OceanFraction, 0.0, Score);
			All.Add(Best);
			TickProgress();
		}

		const int32 NLandA = FMath::Max(1, Opt.CandidateCount * 40 / 100);
		const int32 NCoast = FMath::Max(1, Opt.CandidateCount * 35 / 100);
		const int32 NLandB = FMath::Max(0, Opt.CandidateCount - NLandA - NCoast);
		auto DrawSeeds = [&](int32 Count)
		{
			TArray<int32> Seeds;
			Seeds.Reserve(Count);
			for (int32 I = 0; I < Count; ++I)
			{
				Seeds.Add(Rng.RandRange(1, 999999999));
			}
			return Seeds;
		};
		const TArray<int32> LandSeedsA = DrawSeeds(NLandA);
		const TArray<int32> CoastSeeds = DrawSeeds(NCoast);
		const TArray<int32> LandSeedsB = DrawSeeds(NLandB);

		auto RunPhase = [&](const TArray<int32>& Seeds, bool bVaryLand, int32 FixedSeed)
		{
			const int32 M = Seeds.Num();
			if (M <= 0) { return; }
			TArray<FCosmPainterCandidate> Phase;
			Phase.SetNum(M);
			ParallelFor(WorkerCount, [&](int32 W)
			{
				UCosmPlanetGeography& Geo = *Use->Geos[W].Get();
				for (int32 I = W; I < M; I += WorkerCount)
				{
					const int32 LandSeed = bVaryLand ? Seeds[I] : FixedSeed;
					const int32 CoastSeed = bVaryLand ? FixedSeed : Seeds[I];
					const FScore Score = EvalEarth(Geo, Base, Samples, LandSeed, CoastSeed, OceanFraction);
					Phase[I] = MakeCandidate(Kind, Base, LandSeed, CoastSeed, OceanFraction, 0.0, Score);
					TickProgress();
				}
			});
			for (const FCosmPainterCandidate& C : Phase)
			{
				if (C.Score > Best.Score) { Best = C; }
			}
			All.Append(Phase);
		};

		// Coordinate search: Land -> Coast -> refine Land with the best Coast.
		RunPhase(LandSeedsA, true, InitialCoast);
		RunPhase(CoastSeeds, false, Best.LandSeed);
		RunPhase(LandSeedsB, true, Best.CoastSeed);
	}
	else
	{
		FCosmPlanetRecipe Base = BaseRecipe;
		Base.Kind = FCosmPlanetRecipe::EKind::Moon;
		const int32 InitialCoast = Base.Resolve(Base.CoastSeed);
		const int32 WorkerCount = FMath::Clamp(DefaultPainterFitWorkerCount(), 1,
			FMath::Max(1, Opt.CandidateCount));

		TArray<double> InitFields, InitSorted;
		double InitMaria = Base.Maria;
		const FScore InitScore = EvalMoon(Base, Dirs, Labels, PrimaryCount, PaintedCount,
			InitialCoast, InitMaria, InitFields, InitSorted);
		FCosmPainterCandidate Best = MakeCandidate(Kind, Base, 0, InitialCoast, 0.7, InitMaria, InitScore);
		All.Add(Best);
		Out.SuggestedMaria = InitMaria;
		TickProgress();

		TArray<int32> CoastSeeds;
		CoastSeeds.Reserve(Opt.CandidateCount);
		for (int32 I = 0; I < Opt.CandidateCount; ++I)
		{
			CoastSeeds.Add(Rng.RandRange(1, 999999999));
		}
		TArray<FCosmPainterCandidate> Phase;
		Phase.SetNum(Opt.CandidateCount);
		ParallelFor(WorkerCount, [&](int32 W)
		{
			TArray<double> Fields, Sorted;
			for (int32 I = W; I < CoastSeeds.Num(); I += WorkerCount)
			{
				double Maria = 0.32;
				const FScore Score = EvalMoon(Base, Dirs, Labels, PrimaryCount, PaintedCount,
					CoastSeeds[I], Maria, Fields, Sorted);
				Phase[I] = MakeCandidate(Kind, Base, 0, CoastSeeds[I], 0.7, Maria, Score);
				TickProgress();
			}
		});
		for (const FCosmPainterCandidate& C : Phase)
		{
			if (C.Score > Best.Score)
			{
				Best = C;
				Out.SuggestedMaria = Best.Maria;
			}
		}
		All.Append(Phase);
	}

	All.Sort(FCandidateLess());
	TSet<uint64> Seen;
	for (const FCosmPainterCandidate& C : All)
	{
		const uint64 Key = Kind == ECosmPainterKind::Earth
			? (uint64(uint32(C.LandSeed)) << 32) | uint64(uint32(C.CoastSeed))
			: uint64(uint32(C.CoastSeed));
		if (Seen.Contains(Key)) { continue; }
		Seen.Add(Key);
		Out.Candidates.Add(C);
		if (Out.Candidates.Num() >= Opt.KeepTop) { break; }
	}
	Out.Evaluated = All.Num();
	Out.bValid = !Out.Candidates.IsEmpty();
	if (!Out.bValid)
	{
		Out.Error = TEXT("No seed candidate evaluated");
	}
	return Out;
}

FCosmPlanetRecipe ApplyPainterCandidate(
	const FCosmPlanetRecipe& Base,
	ECosmPainterKind Kind,
	const FCosmPainterCandidate& Candidate)
{
	FCosmPlanetRecipe R = Base;
	if (Kind == ECosmPainterKind::Earth)
	{
		R.Kind = FCosmPlanetRecipe::EKind::Earth;
		R.LandSeed = Candidate.LandSeed;
		R.CoastSeed = Candidate.CoastSeed;
		R.OceanFraction = FMath::Clamp(Candidate.OceanFraction, 0.05, 0.95);
	}
	else
	{
		R.Kind = FCosmPlanetRecipe::EKind::Moon;
		R.CoastSeed = Candidate.CoastSeed;
		R.Maria = FMath::Clamp(Candidate.Maria, 0.0, 1.0);
	}
	return R;
}
