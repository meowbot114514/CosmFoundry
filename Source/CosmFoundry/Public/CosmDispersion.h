#pragma once

#include "CoreMinimal.h"
#include "Math/RandomStream.h"
#include "CosmFlightContracts.h"
#include "CosmKepler.h"

/**
 * Monte Carlo dispersion prediction (Phase 6, goal specification sections 4.7,
 * 6.8 and 12.1). Pure two-body Kepler propagation around the current SOI body:
 * no thrust, drag or third bodies. Every result carries its sample count,
 * confidence level, seed, method and model assumption so UI/export never shows
 * uncertainty as a decorative label.
 */
namespace CosmDispersion
{
	struct FOptions
	{
		/** Number of Monte Carlo samples (clamped 4..256). */
		int32 SampleCount = 32;
		/** Confidence/quantile level used for EnvelopeRadiusM, in (0, 1]. */
		double ConfidenceLevel = 0.95;
		/** Deterministic seed: same seed + inputs = identical result. */
		int32 Seed = 12345;
		/** Number of propagation time samples across the horizon. */
		int32 TimeSamples = 12;
		/** 1-sigma initial position perturbation per axis, metres. */
		double PositionSigmaM = 50.0;
		/** 1-sigma initial velocity perturbation per axis, m/s. */
		double VelocitySigmaMps = 0.5;
		/** Prediction horizon from now, seconds (> 0). */
		double HorizonSec = 600.0;
		FString Method;
		FString ModelAssumption;
	};

	struct FPoint
	{
		double EpochSec = 0.0;
		FVector NominalPosM = FVector::ZeroVector;
		FVector NominalVelMps = FVector::ZeroVector;
		FVector MeanPosM = FVector::ZeroVector;
		/** RMS position spread about the sample mean, metres. */
		double PositionSigmaM = 0.0;
		/** RMS velocity spread about the sample mean, m/s. */
		double VelocitySigmaMps = 0.0;
		/** Confidence-level quantile of |sample position - nominal position|, metres. */
		double EnvelopeRadiusM = 0.0;
	};

	struct FResult
	{
		bool bValid = false;
		int32 SampleCount = 0;
		double ConfidenceLevel = 0.0;
		int32 Seed = 0;
		FString Method;
		FString ModelAssumption;
		/** RMS position/velocity spread at the horizon (last point). */
		double PositionSigmaM = 0.0;
		double VelocitySigmaMps = 0.0;
		double HorizonSec = 0.0;
		/** Chronological from now to now + HorizonSec. */
		TArray<FPoint> Points;

		/** Common-contract uncertainty summary. IsPublishable() is true for a valid result. */
		FCosmUncertaintySummary ToSummary() const
		{
			FCosmUncertaintySummary Summary;
			Summary.bEnabled = bValid;
			Summary.SampleCount = SampleCount;
			Summary.ConfidenceLevel = ConfidenceLevel;
			Summary.Method = Method;
			Summary.ModelAssumption = ModelAssumption;
			Summary.PositionSigmaM = PositionSigmaM;
			Summary.VelocitySigmaMps = VelocitySigmaMps;
			return Summary;
		}
	};

	inline const TCHAR* DefaultMethod()
	{
		return TEXT("Monte Carlo (two-body Kepler, Gaussian state dispersion)");
	}

	inline FString DefaultAssumption(double PositionSigmaM, double VelocitySigmaMps)
	{
		return FString::Printf(
			TEXT("Two-body Kepler around the current SOI body; 1-sigma position %.1f m and velocity %.2f m/s per axis at epoch; no thrust, drag or third bodies"),
			PositionSigmaM, VelocitySigmaMps);
	}

	inline double GaussianSample(FRandomStream& Rng)
	{
		const double U1 = FMath::Clamp(static_cast<double>(Rng.FRand()), 1.0e-6, 1.0 - 1.0e-6);
		const double U2 = static_cast<double>(Rng.FRand());
		return FMath::Sqrt(-2.0 * FMath::Loge(U1)) * FMath::Cos(2.0 * UE_DOUBLE_PI * U2);
	}

	inline FResult Build(const FOrbitalElements& Elements, double ParentGM, double NowSec, const FOptions& InOptions)
	{
		FResult Result;
		const int32 SampleCount = FMath::Clamp(InOptions.SampleCount, 4, 256);
		const int32 TimeSamples = FMath::Clamp(InOptions.TimeSamples, 2, 64);
		const double Confidence = FMath::Clamp(InOptions.ConfidenceLevel, 0.01, 1.0);
		Result.SampleCount = SampleCount;
		Result.ConfidenceLevel = Confidence;
		Result.Seed = InOptions.Seed;
		Result.Method = InOptions.Method.IsEmpty() ? FString(DefaultMethod()) : InOptions.Method;
		Result.ModelAssumption = InOptions.ModelAssumption.IsEmpty()
			? DefaultAssumption(InOptions.PositionSigmaM, InOptions.VelocitySigmaMps) : InOptions.ModelAssumption;
		if (!(ParentGM > 0.0) || !FMath::IsFinite(NowSec) || !(InOptions.HorizonSec > 0.0) || !FMath::IsFinite(InOptions.HorizonSec))
		{
			return Result;
		}
		CosmKepler::FOrbitalState Base;
		if (!CosmKepler::SolveState(Elements, ParentGM, NowSec, Base))
		{
			return Result;
		}

		struct FSample
		{
			FOrbitalElements Elements;
			bool bValid = false;
		};
		TArray<FSample> Samples;
		Samples.Reserve(SampleCount);
		FRandomStream Rng(InOptions.Seed);
		int32 ValidSamples = 0;
		for (int32 Index = 0; Index < SampleCount; ++Index)
		{
			const FVector DeltaPos(
				InOptions.PositionSigmaM * GaussianSample(Rng),
				InOptions.PositionSigmaM * GaussianSample(Rng),
				InOptions.PositionSigmaM * GaussianSample(Rng));
			const FVector DeltaVel(
				InOptions.VelocitySigmaMps * GaussianSample(Rng),
				InOptions.VelocitySigmaMps * GaussianSample(Rng),
				InOptions.VelocitySigmaMps * GaussianSample(Rng));
			FSample Sample;
			Sample.bValid = CosmKepler::StateToElements(Base.PosM + DeltaPos, Base.VelMps + DeltaVel, ParentGM, NowSec, Sample.Elements);
			if (Sample.bValid)
			{
				++ValidSamples;
			}
			Samples.Add(Sample);
		}
		if (ValidSamples < FMath::Max(2, SampleCount / 2))
		{
			return Result;
		}

		Result.Points.Reserve(TimeSamples + 1);
		TArray<FVector> Positions;
		TArray<FVector> Velocities;
		TArray<double> Distances;
		for (int32 Step = 0; Step <= TimeSamples; ++Step)
		{
			const double Dt = InOptions.HorizonSec * Step / TimeSamples;
			const double Epoch = NowSec + Dt;
			CosmKepler::FOrbitalState Nominal;
			if (!CosmKepler::SolveState(Elements, ParentGM, Epoch, Nominal))
			{
				continue;
			}
			Positions.Reset();
			Velocities.Reset();
			Distances.Reset();
			for (const FSample& Sample : Samples)
			{
				if (!Sample.bValid) { continue; }
				CosmKepler::FOrbitalState State;
				if (!CosmKepler::SolveState(Sample.Elements, ParentGM, Epoch, State))
				{
					continue;
				}
				Positions.Add(State.PosM);
				Velocities.Add(State.VelMps);
				Distances.Add(FVector::Dist(State.PosM, Nominal.PosM));
			}
			if (Positions.Num() < 2)
			{
				continue;
			}
			FVector MeanPos = FVector::ZeroVector;
			FVector MeanVel = FVector::ZeroVector;
			for (int32 Index = 0; Index < Positions.Num(); ++Index)
			{
				MeanPos += Positions[Index];
				MeanVel += Velocities[Index];
			}
			MeanPos /= static_cast<double>(Positions.Num());
			MeanVel /= static_cast<double>(Velocities.Num());
			double VarPos = 0.0;
			double VarVel = 0.0;
			for (int32 Index = 0; Index < Positions.Num(); ++Index)
			{
				VarPos += FVector::DistSquared(Positions[Index], MeanPos);
				VarVel += FVector::DistSquared(Velocities[Index], MeanVel);
			}
			FPoint Point;
			Point.EpochSec = Epoch;
			Point.NominalPosM = Nominal.PosM;
			Point.NominalVelMps = Nominal.VelMps;
			Point.MeanPosM = MeanPos;
			Point.PositionSigmaM = FMath::Sqrt(VarPos / static_cast<double>(Positions.Num()));
			Point.VelocitySigmaMps = FMath::Sqrt(VarVel / static_cast<double>(Velocities.Num()));
			Distances.Sort();
			const int32 QuantileIndex = FMath::Clamp(
				FMath::CeilToInt(Confidence * static_cast<double>(Distances.Num())) - 1, 0, Distances.Num() - 1);
			Point.EnvelopeRadiusM = Distances[QuantileIndex];
			Result.Points.Add(Point);
		}
		if (Result.Points.Num() < 2)
		{
			Result.Points.Reset();
			return Result;
		}
		Result.bValid = true;
		Result.HorizonSec = InOptions.HorizonSec;
		Result.PositionSigmaM = Result.Points.Last().PositionSigmaM;
		Result.VelocitySigmaMps = Result.Points.Last().VelocitySigmaMps;
		return Result;
	}
} // namespace CosmDispersion
