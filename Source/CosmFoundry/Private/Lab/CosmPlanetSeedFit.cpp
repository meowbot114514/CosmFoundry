#include "CosmPlanetSeedFit.h"

#include "Async/ParallelFor.h"
#include "HAL/PlatformMisc.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Math/RandomStream.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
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
			else if (S.Label == 1 || S.Label == 3)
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
			else if (Labels[I] == 2 || Labels[I] == 3)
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
		else if (Label == 3) { ++Stats.Relief; }
	}
	Stats.Painted = Stats.Primary + Stats.Secondary + Stats.Relief;
	Stats.PrimaryFraction = double(Stats.Primary) / double(N);
	Stats.SecondaryFraction = double(Stats.Secondary) / double(N);
	Stats.ReliefFraction = double(Stats.Relief) / double(N);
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
	Workers.Foundation.Reset(NewObject<UCosmPlanetGeography>(GetTransientPackage()));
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
	int32 PrimaryCount = 0, SecondaryCount = 0, ReliefCount = 0;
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
		else if (Label == 3) { ++ReliefCount; }
		if (Label != 0)
		{
			FDirectionLabel& S = Samples.AddDefaulted_GetRef();
			S.Dir = Dir;
			S.Label = Label;
		}
	}
	const int32 PaintedCount = PrimaryCount + SecondaryCount + ReliefCount;
	Out.PaintedSampleCount = PaintedCount;
	const bool bEnough = Kind == ECosmPainterKind::Earth
		? (PrimaryCount + ReliefCount >= 16 && SecondaryCount >= 16)
		: (PrimaryCount >= 16 && SecondaryCount + ReliefCount >= 16);
	if (!bEnough)
	{
		Out.Error = Kind == ECosmPainterKind::Earth
			? TEXT("Paint both Land and Ocean before fitting")
			: TEXT("Paint both Maria and Highland before fitting");
		return Out;
	}

	const double OceanFraction = FMath::Clamp(
		FMath::RoundToDouble(double(SecondaryCount) / double(PaintedCount) * 100.0) / 100.0, 0.05, 0.95);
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

namespace
{
	struct FReliefScore
	{
		double Balanced = 0.0;
		double Accuracy = 0.0;
	};

	FReliefScore ScoreReliefHeights(const TArray<double>& PosHeights, const TArray<double>& NegHeights,
		bool bPositiveHigh)
	{
		struct FItem
		{
			double Height = 0.0;
			bool bPositive = false;
		};
		TArray<FItem> Items;
		Items.Reserve(PosHeights.Num() + NegHeights.Num());
		for (const double H : PosHeights) { Items.Add({ H, true }); }
		for (const double H : NegHeights) { Items.Add({ H, false }); }
		Items.Sort([bPositiveHigh](const FItem& A, const FItem& B)
		{
			if (A.Height != B.Height)
			{
				return bPositiveHigh ? A.Height > B.Height : A.Height < B.Height;
			}
			return A.bPositive && !B.bPositive;
		});

		const int32 PosTotal = PosHeights.Num();
		const int32 NegTotal = NegHeights.Num();
		int32 PosSeen = 0, NegSeen = 0;
		FReliefScore Best;
		double BestBalanced = -1.0;
		for (int32 I = 0; I < Items.Num(); )
		{
			int32 J = I;
			while (J < Items.Num() && Items[J].Height == Items[I].Height)
			{
				if (Items[J].bPositive) { ++PosSeen; }
				else { ++NegSeen; }
				++J;
			}
			const double Balanced = 0.5 * (double(PosSeen) / FMath::Max(1, PosTotal)
				+ double(NegTotal - NegSeen) / FMath::Max(1, NegTotal));
			if (Balanced > BestBalanced)
			{
				BestBalanced = Balanced;
				Best.Balanced = Balanced;
				Best.Accuracy = double(PosSeen + (NegTotal - NegSeen)) / FMath::Max(1, PosTotal + NegTotal);
			}
			I = J;
		}
		return Best;
	}

	struct FReliefLess
	{
		bool operator()(const FCosmPainterReliefCandidate& A, const FCosmPainterReliefCandidate& B) const
		{
			if (A.Score != B.Score) { return A.Score > B.Score; }
			if (A.Accuracy != B.Accuracy) { return A.Accuracy > B.Accuracy; }
			if (A.RangeSeed != B.RangeSeed) { return A.RangeSeed < B.RangeSeed; }
			if (A.HillSeed != B.HillSeed) { return A.HillSeed < B.HillSeed; }
			return A.DetailSeed < B.DetailSeed;
		}
	};
}

FCosmPainterReliefResult FitPainterRelief(
	const FCosmPlanetRecipe& BaseRecipe,
	ECosmPainterKind Kind,
	const FCosmPainterTarget& Target,
	const FCosmPainterReliefOptions& Options,
	FCosmPainterFitWorkers* Workers,
	TFunction<void(int32, int32)> Progress)
{
	FCosmPainterReliefResult Out;
	Out.Kind = Kind;
	FCosmPainterReliefOptions Opt = Options;
	Opt.CandidateCount = FMath::Clamp(Options.CandidateCount, 16, 20000);
	Opt.SampleCount = FMath::Clamp(Options.SampleCount, 512, 16384);
	Opt.KeepTop = FMath::Clamp(Options.KeepTop, 1, 16);

	if (Target.Labels.Num() != Target.Width * Target.Height)
	{
		Out.Error = TEXT("Target canvas is not initialized");
		return Out;
	}

	const int32 N = Opt.SampleCount;
	TArray<FVector> PosDirs, NegDirs;
	PosDirs.Reserve(N / 8 + 16);
	NegDirs.Reserve(N / 4 + 16);
	for (int32 I = 0; I < N; ++I)
	{
		const double Z = 1.0 - 2.0 * (double(I) + 0.5) / double(N);
		const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const double A = double(I) * 2.399963229728653;
		const FVector Dir(R * FMath::Cos(A), R * FMath::Sin(A), Z);
		const uint8 Label = Target.LabelAt(Dir);
		if (Label == 3) { PosDirs.Add(Dir); }
		else if (Kind == ECosmPainterKind::Earth && Label == 1) { NegDirs.Add(Dir); }
		else if (Kind == ECosmPainterKind::Moon && Label == 2) { NegDirs.Add(Dir); }
	}
	Out.PositiveSamples = PosDirs.Num();
	Out.NegativeSamples = NegDirs.Num();
	Out.bRequested = PosDirs.Num() > 0;
	if (!Out.bRequested)
	{
		return Out;
	}
	if (PosDirs.Num() < 16 || NegDirs.Num() < 16)
	{
		Out.Error = Kind == ECosmPainterKind::Earth
			? TEXT("Paint Land and Mountain areas large enough before relief fitting")
			: TEXT("Paint Highland and Crater areas large enough before relief fitting");
		return Out;
	}

	uint32 Hash = 2166136261u;
	for (int32 I = 0; I < Target.Labels.Num(); ++I)
	{
		Hash ^= Target.Labels[I];
		Hash *= 16777619u;
	}
	Hash ^= uint32(Kind) * 2654435761u;
	Hash ^= 0x52454c46u; // "RELF"
	const int32 SearchSeed = Opt.SearchSeed != 0
		? Opt.SearchSeed : FMath::Max(1, int32(Hash & 0x7fffffff));
	FRandomStream Rng(SearchSeed);

	FCosmPainterFitWorkers LocalWorkers;
	FCosmPainterFitWorkers* Use = Workers;
	if (!Use || Use->Num() <= 0 || !Use->Foundation.IsValid())
	{
		AllocatePainterFitWorkers(LocalWorkers, DefaultPainterFitWorkerCount());
		Use = &LocalWorkers;
	}
	const int32 WorkerCount = FMath::Max(1, Use->Num());

	FCosmPlanetRecipe Base = BaseRecipe;
	Base.Kind = Kind == ECosmPainterKind::Earth
		? FCosmPlanetRecipe::EKind::Earth : FCosmPlanetRecipe::EKind::Moon;
	UCosmPlanetGeography& Foundation = *Use->Foundation.Get();
	Foundation.Initialize(int32(Base.NoiseSeed), int32(Base.TectonicPlates), Base.ContinentalFraction,
		Opt.RadiusMeters, Opt.SeaLevelMeters, Opt.BaseTemperatureC,
		Kind == ECosmPainterKind::Earth, Kind == ECosmPainterKind::Earth ? Base.OceanFraction : 0.0,
		Base, true, true);

	auto EvalRelief = [&](UCosmPlanetGeography& Geo, int32 RangeSeed, int32 HillSeed,
		int32 DetailSeed, double& OutAccuracy) -> double
	{
		FCosmPlanetRecipe R = Base;
		R.RangeSeed = RangeSeed;
		R.HillSeed = HillSeed;
		if (Kind == ECosmPainterKind::Moon)
		{
			R.DetailSeed = DetailSeed;
		}
		Geo.InitializeReliefFrom(Foundation, R);
		TArray<double> PosHeights, NegHeights;
		PosHeights.Reserve(PosDirs.Num());
		NegHeights.Reserve(NegDirs.Num());
		for (const FVector& Dir : PosDirs) { PosHeights.Add(Geo.GetElevationMeters(Dir)); }
		for (const FVector& Dir : NegDirs) { NegHeights.Add(Geo.GetElevationMeters(Dir)); }
		const FReliefScore Score = ScoreReliefHeights(PosHeights, NegHeights,
			Kind == ECosmPainterKind::Earth);
		OutAccuracy = Score.Accuracy;
		return Score.Balanced;
	};

	std::atomic<int32> DoneCounter{ 0 };
	TArray<FCosmPainterReliefCandidate> All;
	const int32 TotalSteps = 1 + Opt.CandidateCount;
	auto TickProgress = [&]()
	{
		const int32 Done = ++DoneCounter;
		if (Progress) { Progress(Done, TotalSteps); }
	};

	const int32 Range0 = Base.Resolve(Base.RangeSeed);
	const int32 Hill0 = Base.Resolve(Base.HillSeed);
	const int32 Detail0 = Base.Resolve(Base.DetailSeed);
	const int32 StoredDetail0 = Kind == ECosmPainterKind::Earth ? 0 : Detail0;
	FCosmPainterReliefCandidate Best;
	{
		double Accuracy = 0.0;
		const double Score = EvalRelief(*Use->Geos[0].Get(), Range0, Hill0, Detail0, Accuracy);
		Best.RangeSeed = Range0;
		Best.HillSeed = Hill0;
		Best.DetailSeed = StoredDetail0;
		Best.Score = Score;
		Best.Accuracy = Accuracy;
		All.Add(Best);
		TickProgress();
	}

	auto DrawSeeds = [&](int32 Count)
	{
		TArray<int32> Seeds;
		Seeds.Reserve(Count);
		for (int32 I = 0; I < Count; ++I) { Seeds.Add(Rng.RandRange(1, 999999999)); }
		return Seeds;
	};
	const int32 NRangeA = FMath::Max(1, Opt.CandidateCount * 50 / 100);
	const int32 NHill = FMath::Max(1, Opt.CandidateCount * 30 / 100);
	const int32 NLast = FMath::Max(0, Opt.CandidateCount - NRangeA - NHill);
	const TArray<int32> RangeSeedsA = DrawSeeds(NRangeA);
	const TArray<int32> HillSeeds = DrawSeeds(NHill);
	const TArray<int32> LastSeeds = DrawSeeds(NLast);

	auto RunPhase = [&](const TArray<int32>& Seeds, int32 Layer, int32 FixedRange, int32 FixedHill,
		int32 FixedDetail)
	{
		const int32 M = Seeds.Num();
		if (M <= 0) { return; }
		TArray<FCosmPainterReliefCandidate> Phase;
		Phase.SetNum(M);
		ParallelFor(WorkerCount, [&](int32 W)
		{
			UCosmPlanetGeography& Geo = *Use->Geos[W].Get();
			for (int32 I = W; I < M; I += WorkerCount)
			{
				const int32 RangeSeed = Layer == 0 ? Seeds[I] : FixedRange;
				const int32 HillSeed = Layer == 1 ? Seeds[I] : FixedHill;
				const int32 DetailSeed = Layer == 2 ? Seeds[I] : FixedDetail;
				double Accuracy = 0.0;
				const double Score = EvalRelief(Geo, RangeSeed, HillSeed, DetailSeed, Accuracy);
				FCosmPainterReliefCandidate C;
				C.RangeSeed = RangeSeed;
				C.HillSeed = HillSeed;
				C.DetailSeed = Kind == ECosmPainterKind::Earth ? 0 : DetailSeed;
				C.Score = Score;
				C.Accuracy = Accuracy;
				Phase[I] = C;
				TickProgress();
			}
		});
		for (const FCosmPainterReliefCandidate& C : Phase)
		{
			if (C.Score > Best.Score) { Best = C; }
		}
		All.Append(Phase);
	};

	if (Kind == ECosmPainterKind::Earth)
	{
		// Range -> Hill -> refine Range.
		RunPhase(RangeSeedsA, 0, Range0, Hill0, Detail0);
		RunPhase(HillSeeds, 1, Best.RangeSeed, Hill0, Detail0);
		RunPhase(LastSeeds, 0, Range0, Best.HillSeed, Detail0);
	}
	else
	{
		// Basins (Range) -> medium craters (Hill) -> small pits (Detail).
		RunPhase(RangeSeedsA, 0, Range0, Hill0, Detail0);
		RunPhase(HillSeeds, 1, Best.RangeSeed, Hill0, Detail0);
		RunPhase(LastSeeds, 2, Best.RangeSeed, Best.HillSeed, Detail0);
	}

	All.Sort(FReliefLess());
	TSet<FString> Seen;
	for (const FCosmPainterReliefCandidate& C : All)
	{
		const FString Key = FString::Printf(TEXT("%d_%d_%d"), C.RangeSeed, C.HillSeed, C.DetailSeed);
		if (Seen.Contains(Key)) { continue; }
		Seen.Add(Key);
		Out.Candidates.Add(C);
		if (Out.Candidates.Num() >= Opt.KeepTop) { break; }
	}
	Out.Evaluated = All.Num();
	Out.bValid = !Out.Candidates.IsEmpty();
	if (!Out.bValid)
	{
		Out.Error = TEXT("No relief seed candidate evaluated");
	}
	return Out;
}

FCosmPlanetRecipe ApplyPainterRelief(
	const FCosmPlanetRecipe& Base,
	ECosmPainterKind Kind,
	const FCosmPainterReliefCandidate& Candidate)
{
	FCosmPlanetRecipe R = Base;
	if (Kind == ECosmPainterKind::Earth)
	{
		R.Kind = FCosmPlanetRecipe::EKind::Earth;
		R.RangeSeed = Candidate.RangeSeed;
		R.HillSeed = Candidate.HillSeed;
	}
	else
	{
		R.Kind = FCosmPlanetRecipe::EKind::Moon;
		R.RangeSeed = Candidate.RangeSeed;
		R.HillSeed = Candidate.HillSeed;
		R.DetailSeed = Candidate.DetailSeed;
	}
	return R;
}

namespace
{
	uint8 ClassifyPainterRgb(int32 R, int32 G, int32 B, ECosmPainterKind Kind)
	{
		const int32 Max = FMath::Max3(R, G, B);
		const int32 Min = FMath::Min3(R, G, B);
		if (Max <= 12) { return 0; }
		if (Kind == ECosmPainterKind::Earth)
		{
			// Blue water: clearly blue-dominant.
			if (B > R && B > G && B - FMath::Max(R, G) >= 24) { return 2; }
			// Warm rock / soil (orange-brown) or light neutral rock and snow.
			const bool bWarmRelief = R * 4 >= G * 5 && R - B >= 60;
			const bool bNeutralRelief = Max - Min <= 28 && Max >= 140;
			if (bWarmRelief || bNeutralRelief) { return 3; }
			return 1;
		}
		// Moon: purple, red or orange marks craters inside highland. Check this
		// before blue so purple (B > R but R > G) is not mistaken for Maria.
		if (R >= G + 20 && (B >= G + 8 || R >= B + 20)) { return 3; }
		// Dark plains (dark neutral or blue-dominant) are Maria.
		if ((B > G && B > R) || (Max <= 96 && Max - Min <= 40)) { return 1; }
		return 2;
	}
}

uint8 ClassifyPainterPixel(const FColor& Pixel, ECosmPainterKind Kind)
{
	if (Pixel.A < 128)
	{
		return 0;
	}
	return ClassifyPainterRgb(Pixel.R, Pixel.G, Pixel.B, Kind);
}

bool ImportPainterImagePixels(TArrayView64<const FColor> Pixels, int32 SrcWidth, int32 SrcHeight,
	ECosmPainterKind Kind, FCosmPainterTarget& OutTarget, FString* OutError)
{
	auto Fail = [OutError](const TCHAR* Message)
	{
		if (OutError) { *OutError = Message; }
		return false;
	};
	if (SrcWidth <= 0 || SrcHeight <= 0 || Pixels.Num() < int64(SrcWidth) * int64(SrcHeight))
	{
		return Fail(TEXT("Image has no readable pixels"));
	}
	OutTarget.Reset(FCosmPainterTarget::DefaultWidth, FCosmPainterTarget::DefaultHeight);
	const int32 Width = OutTarget.Width;
	const int32 Height = OutTarget.Height;
	int32 Painted = 0;
	for (int32 Y = 0; Y < Height; ++Y)
	{
		// Clamp the sample coordinate to the pixel grid before splitting into
		// cell + fraction so polar rows never blend with the opposite edge.
		const double V = FMath::Clamp((double(Y) + 0.5) / double(Height) * double(SrcHeight) - 0.5,
			0.0, double(SrcHeight - 1));
		const int32 Y0 = FMath::FloorToInt32(V);
		const int32 Y1 = FMath::Min(Y0 + 1, SrcHeight - 1);
		const double TY = V - double(Y0);
		for (int32 X = 0; X < Width; ++X)
		{
			const double U = FMath::Clamp((double(X) + 0.5) / double(Width) * double(SrcWidth) - 0.5,
				0.0, double(SrcWidth - 1));
			const int32 X0 = FMath::FloorToInt32(U);
			const int32 X1 = FMath::Min(X0 + 1, SrcWidth - 1);
			const double TX = U - double(X0);
			const FColor& P00 = Pixels[int64(Y0) * SrcWidth + X0];
			const FColor& P10 = Pixels[int64(Y0) * SrcWidth + X1];
			const FColor& P01 = Pixels[int64(Y1) * SrcWidth + X0];
			const FColor& P11 = Pixels[int64(Y1) * SrcWidth + X1];
			const double W00 = (1.0 - TX) * (1.0 - TY), W10 = TX * (1.0 - TY);
			const double W01 = (1.0 - TX) * TY, W11 = TX * TY;
			// Alpha-weighted colour keeps transparent edges from bleeding black
			// into the sampled target cell.
			const double Alpha = W00 * P00.A + W10 * P10.A + W01 * P01.A + W11 * P11.A;
			if (Alpha < 128.0) { continue; }
			const double Inv = 1.0 / Alpha;
			const int32 R = FMath::RoundToInt32((W00 * P00.R * P00.A + W10 * P10.R * P10.A
				+ W01 * P01.R * P01.A + W11 * P11.R * P11.A) * Inv);
			const int32 G = FMath::RoundToInt32((W00 * P00.G * P00.A + W10 * P10.G * P10.A
				+ W01 * P01.G * P01.A + W11 * P11.G * P11.A) * Inv);
			const int32 B = FMath::RoundToInt32((W00 * P00.B * P00.A + W10 * P10.B * P10.A
				+ W01 * P01.B * P01.A + W11 * P11.B * P11.A) * Inv);
			const uint8 Label = ClassifyPainterRgb(R, G, B, Kind);
			if (Label != 0)
			{
				OutTarget.Labels[Y * Width + X] = Label;
				++Painted;
			}
		}
	}
	if (Painted == 0)
	{
		return Fail(TEXT("Image contains no painted pixels (all transparent or black)"));
	}
	return true;
}

bool ImportPainterImageFile(const FString& Path, ECosmPainterKind Kind,
	FCosmPainterTarget& OutTarget, FString& OutError)
{
	OutError.Reset();
	TArray<uint8> Compressed;
	if (!FFileHelper::LoadFileToArray(Compressed, *Path))
	{
		OutError = FString::Printf(TEXT("Cannot read %s"), *FPaths::GetCleanFilename(Path));
		return false;
	}
	IImageWrapperModule& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	if (Module.DetectImageFormat(Compressed.GetData(), Compressed.Num()) == EImageFormat::Invalid)
	{
		OutError = TEXT("Unsupported image format (use PNG, JPG, BMP or TGA)");
		return false;
	}
	FImage Image;
	if (!Module.DecompressImage(Compressed.GetData(), Compressed.Num(), Image))
	{
		OutError = TEXT("Cannot decode image");
		return false;
	}
	if (Image.Format != ERawImageFormat::BGRA8)
	{
		Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	}
	if (Image.Format != ERawImageFormat::BGRA8 || Image.SizeX <= 0 || Image.SizeY <= 0)
	{
		OutError = TEXT("Cannot convert image to 8-bit RGBA");
		return false;
	}
	const FImage& ConstImage = Image;
	return ImportPainterImagePixels(ConstImage.AsBGRA8(), Image.SizeX, Image.SizeY, Kind, OutTarget, &OutError);
}
