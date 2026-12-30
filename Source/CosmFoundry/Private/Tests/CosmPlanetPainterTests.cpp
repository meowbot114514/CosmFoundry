#if WITH_DEV_AUTOMATION_TESTS

#include "Lab/CosmPlanetLabDocument.h"
#include "Lab/CosmPlanetSeedFit.h"
#include "HAL/FileManager.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"

namespace
{
	FVector TestDirection(double LatDeg, double LonDeg)
	{
		return FRotator(LatDeg, LonDeg, 0.0).Vector();
	}

	FCosmPainterTarget MakeBlobTarget(uint8 BackgroundLabel, std::initializer_list<FVector> Centers, double Radius)
	{
		FCosmPainterTarget Target;
		Target.Reset(180, 90);
		Target.Labels.Init(BackgroundLabel, Target.Labels.Num());
		for (const FVector& Center : Centers)
		{
			Target.Paint(Center, Radius, 1);
		}
		return Target;
	}

	FCosmPainterTarget MakeEarthBlobTarget()
	{
		return MakeBlobTarget(2, { TestDirection(8.0, -24.0), TestDirection(-24.0, 118.0) }, 36.0);
	}

	FCosmPainterTarget MakeMoonBlobTarget()
	{
		return MakeBlobTarget(2, { TestDirection(12.0, -20.0), TestDirection(-18.0, 122.0) }, 38.0);
	}

	double MoonFitScore(const FCosmPlanetRecipe& Recipe, const FCosmPainterTarget& Target, int32 SampleCount)
	{
		const int32 N = SampleCount;
		const double Threshold = 1.18 - 2.36 * Recipe.Maria;
		int32 MariaTotal = 0, MariaHit = 0, HighlandTotal = 0, HighlandHit = 0;
		for (int32 I = 0; I < N; ++I)
		{
			const double Z = 1.0 - 2.0 * (double(I) + 0.5) / double(N);
			const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
			const double A = double(I) * 2.399963229728653;
			const FVector Dir(R * FMath::Cos(A), R * FMath::Sin(A), Z);
			const uint8 Label = Target.LabelAt(Dir);
			if (Label == 0) { continue; }
			const bool bMaria = Recipe.MareField(Dir) >= Threshold;
			if (Label == 1) { ++MariaTotal; if (bMaria) { ++MariaHit; } }
			else if (Label == 2 || Label == 3) { ++HighlandTotal; if (!bMaria) { ++HighlandHit; } }
		}
		return 0.5 * (double(MariaHit) / FMath::Max(1, MariaTotal)
			+ double(HighlandHit) / FMath::Max(1, HighlandTotal));
	}

	double ReliefFitRecheckScore(const FCosmPlanetRecipe& Base, ECosmPainterKind Kind,
		const FCosmPainterReliefCandidate& Candidate, const FCosmPainterTarget& Target, int32 SampleCount,
		double RadiusMeters, double SeaLevelMeters, double BaseTemperatureC)
	{
		const FCosmPlanetRecipe Applied = ApplyPainterRelief(Base, Kind, Candidate);
		UCosmPlanetGeography* Foundation = NewObject<UCosmPlanetGeography>();
		Foundation->Initialize(int32(Applied.NoiseSeed), int32(Applied.TectonicPlates), Applied.ContinentalFraction,
			RadiusMeters, SeaLevelMeters, BaseTemperatureC, Kind == ECosmPainterKind::Earth,
			Kind == ECosmPainterKind::Earth ? Applied.OceanFraction : 0.0, Applied, true, true);
		UCosmPlanetGeography* Eval = NewObject<UCosmPlanetGeography>();
		Eval->InitializeReliefFrom(*Foundation, Applied);
		struct FItem
		{
			double Height = 0.0;
			bool bPositive = false;
		};
		TArray<FItem> Items;
		int32 PosTotal = 0, NegTotal = 0;
		for (int32 I = 0; I < SampleCount; ++I)
		{
			const double Z = 1.0 - 2.0 * (double(I) + 0.5) / double(SampleCount);
			const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
			const double A = double(I) * 2.399963229728653;
			const FVector Dir(R * FMath::Cos(A), R * FMath::Sin(A), Z);
			const uint8 Label = Target.LabelAt(Dir);
			bool bUse = false, bPositive = false;
			if (Label == 3) { bUse = true; bPositive = true; }
			else if (Kind == ECosmPainterKind::Earth && Label == 1) { bUse = true; }
			else if (Kind == ECosmPainterKind::Moon && Label == 2) { bUse = true; }
			if (!bUse) { continue; }
			FItem Item;
			Item.Height = Eval->GetElevationMeters(Dir);
			Item.bPositive = bPositive;
			Items.Add(Item);
			if (bPositive) { ++PosTotal; } else { ++NegTotal; }
		}
		const bool bPositiveHigh = Kind == ECosmPainterKind::Earth;
		Items.Sort([bPositiveHigh](const FItem& A, const FItem& B)
		{
			if (A.Height != B.Height) { return bPositiveHigh ? A.Height > B.Height : A.Height < B.Height; }
			return A.bPositive && !B.bPositive;
		});
		int32 PosSeen = 0, NegSeen = 0;
		double Best = 0.0;
		for (int32 I = 0; I < Items.Num(); )
		{
			int32 J = I;
			while (J < Items.Num() && Items[J].Height == Items[I].Height)
			{
				if (Items[J].bPositive) { ++PosSeen; } else { ++NegSeen; }
				++J;
			}
			const double Balanced = 0.5 * (double(PosSeen) / FMath::Max(1, PosTotal)
				+ double(NegTotal - NegSeen) / FMath::Max(1, NegTotal));
			Best = FMath::Max(Best, Balanced);
			I = J;
		}
		return Best;
	}

	FCosmPainterTarget MakeEarthReliefTarget()
	{
		FCosmPainterTarget Target = MakeBlobTarget(2, { TestDirection(8.0, -24.0), TestDirection(-24.0, 118.0) }, 36.0);
		Target.Paint(TestDirection(10.0, -18.0), 14.0, 3);
		Target.Paint(TestDirection(-22.0, 120.0), 8.0, 3);
		return Target;
	}

	FCosmPainterTarget MakeMoonReliefTarget()
	{
		FCosmPainterTarget Target = MakeMoonBlobTarget();
		Target.Paint(TestDirection(42.0, 60.0), 14.0, 3);
		Target.Paint(TestDirection(-42.0, -80.0), 10.0, 3);
		return Target;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPlanetPainterFitTest, "CosmFoundry.PlanetLab.PainterFit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmPlanetPainterFitTest::RunTest(const FString&)
{
	const FString SystemPath = FPaths::ProjectConfigDir() / TEXT("CosmSystem.json");

	// Target paint wraps around the antimeridian and erases cleanly.
	{
		FCosmPainterTarget Target;
		Target.Reset(360, 180);
		Target.Paint(TestDirection(0.0, 179.5), 10.0, 1);
		TestEqual(TEXT("Paint wraps across the antimeridian"), int32(Target.LabelAt(TestDirection(0.0, -179.5))), 1);
		TestEqual(TEXT("Unpainted cells stay empty"), int32(Target.LabelAt(TestDirection(0.0, 100.0))), 0);
		Target.Paint(TestDirection(0.0, 179.5), 10.0, 0);
		TestEqual(TEXT("Erase clears painted cells"), int32(Target.LabelAt(TestDirection(0.0, 179.5))), 0);
	}

	FCosmPlanetLabDocument Doc;
	FString Error;
	if (!TestTrue(TEXT("Open Foundry-1"), Doc.Open(SystemPath, TEXT("Foundry-1"), Error)))
	{
		return false;
	}

	const FString BaseName = FPaths::ProjectSavedDir() / TEXT("Automation") / FGuid::NewGuid().ToString();
	const FString PresetPath = BaseName + TEXT("-painter.json");
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*PresetPath);
	};

	// ---- Earth land/ocean fitting ----
	FCosmPainterTarget EarthTarget = MakeEarthBlobTarget();
	const FCosmPainterTargetStats EarthStats = MeasurePainterTarget(EarthTarget, 4096);
	TestTrue(TEXT("Earth target has both labels"), EarthStats.HasBothLabels());
	TestTrue(TEXT("Earth suggested ocean cover is a valid step"), EarthStats.SuggestedOceanFraction >= 0.05
		&& EarthStats.SuggestedOceanFraction <= 0.95);
	FCosmPainterFitOptions EarthOptions;
	EarthOptions.CandidateCount = 128;
	EarthOptions.SampleCount = 1024;
	EarthOptions.KeepTop = 6;
	const double EarthStart = FPlatformTime::Seconds();
	const FCosmPainterFitResult Earth = FitPainterSeeds(Doc.Draft, ECosmPainterKind::Earth, EarthTarget, EarthOptions);
	const double EarthMs = 1000.0 * (FPlatformTime::Seconds() - EarthStart);
	if (!TestTrue(TEXT("Earth fit succeeds"), Earth.bValid && !Earth.Candidates.IsEmpty()))
	{
		AddError(Earth.Error);
		return false;
	}
	const FCosmPainterCandidate EarthBest = Earth.Candidates[0];
	AddInfo(FString::Printf(TEXT("Earth fit: score=%.4f accuracy=%.4f land=%d coast=%d ocean=%.2f evaluated=%d %.0f ms"),
		EarthBest.Score, EarthBest.Accuracy, EarthBest.LandSeed, EarthBest.CoastSeed,
		EarthBest.OceanFraction, Earth.Evaluated, EarthMs));
	TestTrue(TEXT("Earth best score beats chance"), EarthBest.Score > 0.60);
	TestTrue(TEXT("Earth best seeds in range"), EarthBest.LandSeed >= 1 && EarthBest.LandSeed <= 999999999
		&& EarthBest.CoastSeed >= 1 && EarthBest.CoastSeed <= 999999999);
	TestEqual(TEXT("Earth evaluates baseline plus candidates"), Earth.Evaluated, EarthOptions.CandidateCount + 1);
	TestTrue(TEXT("Earth candidates sorted"), Earth.Candidates.Num() >= 2
		&& Earth.Candidates[0].Score >= Earth.Candidates[1].Score);
	{
		// Verify the reported score by re-running the foundation evaluation.
		const FCosmPlanetRecipe Applied = ApplyPainterCandidate(Doc.Draft, ECosmPainterKind::Earth, EarthBest);
		UCosmPlanetGeography* Geo = NewObject<UCosmPlanetGeography>();
		Geo->Initialize(int32(Applied.NoiseSeed), int32(Applied.TectonicPlates), Applied.ContinentalFraction,
			2000000.0, Applied.SeaLevel, Applied.BaseTemperature, true, Applied.OceanFraction, Applied, true, true);
		int32 LandTotal = 0, LandHit = 0, OceanTotal = 0, OceanHit = 0;
		const int32 N = EarthOptions.SampleCount;
		for (int32 I = 0; I < N; ++I)
		{
			const double Z = 1.0 - 2.0 * (double(I) + 0.5) / double(N);
			const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
			const double A = double(I) * 2.399963229728653;
			const FVector Dir(R * FMath::Cos(A), R * FMath::Sin(A), Z);
			const uint8 Label = EarthTarget.LabelAt(Dir);
			if (Label == 0) { continue; }
			const bool bOcean = Geo->IsFoundationOcean(Dir);
			if (Label == 1) { ++LandTotal; if (!bOcean) { ++LandHit; } }
			else { ++OceanTotal; if (bOcean) { ++OceanHit; } }
		}
		const double Rechecked = 0.5 * (double(LandHit) / FMath::Max(1, LandTotal)
			+ double(OceanHit) / FMath::Max(1, OceanTotal));
		TestTrue(TEXT("Earth reported score matches geography"), FMath::IsNearlyEqual(EarthBest.Score, Rechecked, 1.0e-9));
	}
	{
		const FCosmPlanetRecipe Applied = ApplyPainterCandidate(Doc.Draft, ECosmPainterKind::Earth, EarthBest);
		TestEqual(TEXT("Apply sets foundation seed"), Applied.LandSeed, double(EarthBest.LandSeed));
		TestEqual(TEXT("Apply sets coast seed"), Applied.CoastSeed, double(EarthBest.CoastSeed));
		TestTrue(TEXT("Apply sets ocean cover"), FMath::IsNearlyEqual(Applied.OceanFraction, EarthBest.OceanFraction));
		Doc.Draft = Applied;
		TestTrue(TEXT("Save fitted preset"), Doc.SavePreset(PresetPath));
		const FCosmPlanetRecipe Saved = Doc.Draft;
		Doc.Draft = Doc.Source->Recipe;
		TestTrue(TEXT("Reload fitted preset"), Doc.LoadPreset(PresetPath, Error));
		TestEqual(TEXT("Fitted preset keeps foundation seed"), Doc.Draft.LandSeed, double(Saved.LandSeed));
		TestEqual(TEXT("Fitted preset keeps coast seed"), Doc.Draft.CoastSeed, double(Saved.CoastSeed));
		TestTrue(TEXT("Fitted preset keeps ocean cover"),
			FMath::IsNearlyEqual(Doc.Draft.OceanFraction, Saved.OceanFraction));
	}
	{
		// Determinism: the same target and options produce the same best candidate.
		FCosmPainterFitOptions Small = EarthOptions;
		Small.CandidateCount = 48;
		Small.SampleCount = 512;
		const FCosmPainterFitResult A = FitPainterSeeds(Doc.Source->Recipe, ECosmPainterKind::Earth, EarthTarget, Small);
		const FCosmPainterFitResult B = FitPainterSeeds(Doc.Source->Recipe, ECosmPainterKind::Earth, EarthTarget, Small);
		TestTrue(TEXT("Earth deterministic fit succeeds"), A.bValid && B.bValid);
		TestEqual(TEXT("Earth deterministic foundation seed"), A.Candidates[0].LandSeed, B.Candidates[0].LandSeed);
		TestEqual(TEXT("Earth deterministic coast seed"), A.Candidates[0].CoastSeed, B.Candidates[0].CoastSeed);
		TestTrue(TEXT("Earth deterministic score"), FMath::IsNearlyEqual(A.Candidates[0].Score, B.Candidates[0].Score, 1.0e-12));
	}

	// ---- Earth relief (Mountain) fitting ----
	{
		FCosmPainterTarget ReliefTarget = MakeEarthReliefTarget();
		const FCosmPainterTargetStats ReliefStats = MeasurePainterTarget(ReliefTarget, 4096);
		TestTrue(TEXT("Earth relief target has land, ocean and mountain"), ReliefStats.Primary > 0
			&& ReliefStats.Secondary > 0 && ReliefStats.Relief > 0);
		TestTrue(TEXT("Earth ocean cover counts mountain as land"),
			FMath::IsNearlyEqual(ReliefStats.SuggestedOceanFraction,
				FMath::Clamp(FMath::RoundToDouble(double(ReliefStats.Secondary) / double(ReliefStats.Painted) * 100.0) / 100.0,
					0.05, 0.95), 1.0e-9));

		FCosmPainterFitOptions BaseOpts;
		BaseOpts.CandidateCount = 64;
		BaseOpts.SampleCount = 1024;
		BaseOpts.KeepTop = 4;
		const FCosmPainterFitResult BaseFit = FitPainterSeeds(Doc.Source->Recipe, ECosmPainterKind::Earth, ReliefTarget, BaseOpts);
		if (!TestTrue(TEXT("Earth relief target base fit succeeds"), BaseFit.bValid && !BaseFit.Candidates.IsEmpty()))
		{
			return false;
		}
		const FCosmPlanetRecipe BaseDraft = ApplyPainterCandidate(
			Doc.Source->Recipe, ECosmPainterKind::Earth, BaseFit.Candidates[0]);

		FCosmPainterReliefOptions ReliefOpts;
		ReliefOpts.CandidateCount = 64;
		ReliefOpts.SampleCount = 1024;
		ReliefOpts.KeepTop = 4;
		ReliefOpts.RadiusMeters = Doc.Source->RadiusMeters;
		ReliefOpts.SeaLevelMeters = BaseDraft.SeaLevel;
		ReliefOpts.BaseTemperatureC = BaseDraft.BaseTemperature;
		const double ReliefStart = FPlatformTime::Seconds();
		const FCosmPainterReliefResult EarthRelief = FitPainterRelief(
			BaseDraft, ECosmPainterKind::Earth, ReliefTarget, ReliefOpts);
		const double ReliefMs = 1000.0 * (FPlatformTime::Seconds() - ReliefStart);
		if (!TestTrue(TEXT("Earth relief fit succeeds"), EarthRelief.bRequested && EarthRelief.bValid
			&& !EarthRelief.Candidates.IsEmpty()))
		{
			AddError(EarthRelief.Error);
			return false;
		}
		const FCosmPainterReliefCandidate EarthReliefBest = EarthRelief.Candidates[0];
		AddInfo(FString::Printf(TEXT("Earth relief fit: score=%.4f accuracy=%.4f range=%d hill=%d evaluated=%d %.0f ms"),
			EarthReliefBest.Score, EarthReliefBest.Accuracy, EarthReliefBest.RangeSeed, EarthReliefBest.HillSeed,
			EarthRelief.Evaluated, ReliefMs));
		TestTrue(TEXT("Earth relief score beats chance"), EarthReliefBest.Score > 0.60);
		TestTrue(TEXT("Earth relief seeds in range"), EarthReliefBest.RangeSeed >= 1 && EarthReliefBest.RangeSeed <= 999999999
			&& EarthReliefBest.HillSeed >= 1 && EarthReliefBest.HillSeed <= 999999999);
		TestEqual(TEXT("Earth relief evaluates baseline plus candidates"), EarthRelief.Evaluated, ReliefOpts.CandidateCount + 1);
		{
			const double Rechecked = ReliefFitRecheckScore(BaseDraft, ECosmPainterKind::Earth, EarthReliefBest,
				ReliefTarget, ReliefOpts.SampleCount, ReliefOpts.RadiusMeters, ReliefOpts.SeaLevelMeters,
				ReliefOpts.BaseTemperatureC);
			TestTrue(TEXT("Earth relief score matches re-evaluation"),
				FMath::IsNearlyEqual(EarthReliefBest.Score, Rechecked, 1.0e-9));
			const FCosmPlanetRecipe Applied = ApplyPainterRelief(BaseDraft, ECosmPainterKind::Earth, EarthReliefBest);
			TestEqual(TEXT("Earth relief preserves foundation seed"), Applied.LandSeed, BaseDraft.LandSeed);
			TestEqual(TEXT("Earth relief preserves coast seed"), Applied.CoastSeed, BaseDraft.CoastSeed);
			TestEqual(TEXT("Earth relief sets range seed"), Applied.RangeSeed, double(EarthReliefBest.RangeSeed));
			TestEqual(TEXT("Earth relief sets hill seed"), Applied.HillSeed, double(EarthReliefBest.HillSeed));
			TestEqual(TEXT("Earth relief leaves detail seed"), Applied.DetailSeed, BaseDraft.DetailSeed);
		}
		{
			FCosmPainterReliefOptions Small = ReliefOpts;
			Small.CandidateCount = 24;
			Small.SampleCount = 1024;
			const FCosmPainterReliefResult A = FitPainterRelief(BaseDraft, ECosmPainterKind::Earth, ReliefTarget, Small);
			const FCosmPainterReliefResult B = FitPainterRelief(BaseDraft, ECosmPainterKind::Earth, ReliefTarget, Small);
			if (TestTrue(TEXT("Earth relief deterministic fit succeeds"), A.bValid && B.bValid
				&& !A.Candidates.IsEmpty() && !B.Candidates.IsEmpty()))
			{
				TestEqual(TEXT("Earth relief deterministic range seed"), A.Candidates[0].RangeSeed, B.Candidates[0].RangeSeed);
				TestEqual(TEXT("Earth relief deterministic hill seed"), A.Candidates[0].HillSeed, B.Candidates[0].HillSeed);
				TestTrue(TEXT("Earth relief deterministic score"),
					FMath::IsNearlyEqual(A.Candidates[0].Score, B.Candidates[0].Score, 1.0e-12));
			}
		}
		{
			const FCosmPainterReliefResult None = FitPainterRelief(
				BaseDraft, ECosmPainterKind::Earth, EarthTarget, ReliefOpts);
			TestFalse(TEXT("No relief marks means no relief fit"), None.bRequested || None.bValid);
			TestTrue(TEXT("No relief candidates without relief marks"), None.Candidates.IsEmpty());
		}
	}

	// ---- Moon maria/highland fitting ----
	if (!TestTrue(TEXT("Open Dustmoon"), Doc.Open(SystemPath, TEXT("Dustmoon"), Error)))
	{
		return false;
	}
	FCosmPainterTarget MoonTarget = MakeMoonBlobTarget();
	const FCosmPainterTargetStats MoonStats = MeasurePainterTarget(MoonTarget, 4096);
	TestTrue(TEXT("Moon target has both labels"), MoonStats.HasBothLabels());
	TestTrue(TEXT("Moon target maria share is valid"), MoonStats.PrimaryShareOfPainted > 0.0 && MoonStats.PrimaryShareOfPainted < 1.0);
	FCosmPainterFitOptions MoonOptions;
	MoonOptions.CandidateCount = 512;
	MoonOptions.SampleCount = 1024;
	MoonOptions.KeepTop = 6;
	const double MoonStart = FPlatformTime::Seconds();
	const FCosmPainterFitResult Moon = FitPainterSeeds(Doc.Draft, ECosmPainterKind::Moon, MoonTarget, MoonOptions);
	const double MoonMs = 1000.0 * (FPlatformTime::Seconds() - MoonStart);
	if (!TestTrue(TEXT("Moon fit succeeds"), Moon.bValid && !Moon.Candidates.IsEmpty()))
	{
		AddError(Moon.Error);
		return false;
	}
	const FCosmPainterCandidate MoonBest = Moon.Candidates[0];
	AddInfo(FString::Printf(TEXT("Moon fit: score=%.4f accuracy=%.4f coast=%d maria=%.2f evaluated=%d %.0f ms"),
		MoonBest.Score, MoonBest.Accuracy, MoonBest.CoastSeed, MoonBest.Maria, Moon.Evaluated, MoonMs));
	TestTrue(TEXT("Moon best score beats chance"), MoonBest.Score > 0.52);
	TestTrue(TEXT("Moon coast seed in range"), MoonBest.CoastSeed >= 1 && MoonBest.CoastSeed <= 999999999);
	TestTrue(TEXT("Moon Maria is a valid step"), MoonBest.Maria >= 0.0 && MoonBest.Maria <= 1.0
		&& FMath::IsNearlyEqual(MoonBest.Maria * 100.0, FMath::RoundToDouble(MoonBest.Maria * 100.0), 1.0e-9));
	TestEqual(TEXT("Moon evaluates baseline plus candidates"), Moon.Evaluated, MoonOptions.CandidateCount + 1);
	{
		const FCosmPlanetRecipe Applied = ApplyPainterCandidate(Doc.Draft, ECosmPainterKind::Moon, MoonBest);
		TestEqual(TEXT("Moon apply sets coast seed"), Applied.CoastSeed, double(MoonBest.CoastSeed));
		TestTrue(TEXT("Moon apply sets maria"), FMath::IsNearlyEqual(Applied.Maria, MoonBest.Maria));
		const double Rechecked = MoonFitScore(Applied, MoonTarget, MoonOptions.SampleCount);
		TestTrue(TEXT("Moon reported score matches MareField"), FMath::IsNearlyEqual(MoonBest.Score, Rechecked, 1.0e-9));
	}
	{
		FCosmPainterFitOptions Small = MoonOptions;
		Small.CandidateCount = 48;
		Small.SampleCount = 512;
		const FCosmPainterFitResult A = FitPainterSeeds(Doc.Source->Recipe, ECosmPainterKind::Moon, MoonTarget, Small);
		const FCosmPainterFitResult B = FitPainterSeeds(Doc.Source->Recipe, ECosmPainterKind::Moon, MoonTarget, Small);
		TestTrue(TEXT("Moon deterministic fit succeeds"), A.bValid && B.bValid);
		TestEqual(TEXT("Moon deterministic coast seed"), A.Candidates[0].CoastSeed, B.Candidates[0].CoastSeed);
		TestTrue(TEXT("Moon deterministic score"), FMath::IsNearlyEqual(A.Candidates[0].Score, B.Candidates[0].Score, 1.0e-12));
	}

	// ---- Moon relief (Crater) fitting ----
	{
		FCosmPainterTarget ReliefTarget = MakeMoonReliefTarget();
		const FCosmPainterTargetStats ReliefStats = MeasurePainterTarget(ReliefTarget, 4096);
		TestTrue(TEXT("Moon relief target has maria, highland and crater"), ReliefStats.Primary > 0
			&& ReliefStats.Secondary > 0 && ReliefStats.Relief > 0);

		FCosmPainterFitOptions BaseOpts;
		BaseOpts.CandidateCount = 128;
		BaseOpts.SampleCount = 1024;
		BaseOpts.KeepTop = 4;
		const FCosmPainterFitResult BaseFit = FitPainterSeeds(Doc.Source->Recipe, ECosmPainterKind::Moon, ReliefTarget, BaseOpts);
		if (!TestTrue(TEXT("Moon relief target base fit succeeds"), BaseFit.bValid && !BaseFit.Candidates.IsEmpty()))
		{
			return false;
		}
		const FCosmPlanetRecipe BaseDraft = ApplyPainterCandidate(
			Doc.Source->Recipe, ECosmPainterKind::Moon, BaseFit.Candidates[0]);

		FCosmPainterReliefOptions ReliefOpts;
		ReliefOpts.CandidateCount = 64;
		ReliefOpts.SampleCount = 1024;
		ReliefOpts.KeepTop = 4;
		ReliefOpts.RadiusMeters = Doc.Source->RadiusMeters;
		ReliefOpts.SeaLevelMeters = BaseDraft.SeaLevel;
		ReliefOpts.BaseTemperatureC = BaseDraft.BaseTemperature;
		const double ReliefStart = FPlatformTime::Seconds();
		const FCosmPainterReliefResult MoonRelief = FitPainterRelief(
			BaseDraft, ECosmPainterKind::Moon, ReliefTarget, ReliefOpts);
		const double ReliefMs = 1000.0 * (FPlatformTime::Seconds() - ReliefStart);
		if (!TestTrue(TEXT("Moon relief fit succeeds"), MoonRelief.bRequested && MoonRelief.bValid
			&& !MoonRelief.Candidates.IsEmpty()))
		{
			AddError(MoonRelief.Error);
			return false;
		}
		const FCosmPainterReliefCandidate MoonReliefBest = MoonRelief.Candidates[0];
		AddInfo(FString::Printf(TEXT("Moon relief fit: score=%.4f accuracy=%.4f range=%d hill=%d detail=%d evaluated=%d %.0f ms"),
			MoonReliefBest.Score, MoonReliefBest.Accuracy, MoonReliefBest.RangeSeed, MoonReliefBest.HillSeed,
			MoonReliefBest.DetailSeed, MoonRelief.Evaluated, ReliefMs));
		TestTrue(TEXT("Moon relief score beats chance"), MoonReliefBest.Score > 0.52);
		TestTrue(TEXT("Moon relief seeds in range"), MoonReliefBest.RangeSeed >= 1 && MoonReliefBest.RangeSeed <= 999999999
			&& MoonReliefBest.HillSeed >= 1 && MoonReliefBest.HillSeed <= 999999999
			&& MoonReliefBest.DetailSeed >= 1 && MoonReliefBest.DetailSeed <= 999999999);
		TestEqual(TEXT("Moon relief evaluates baseline plus candidates"), MoonRelief.Evaluated, ReliefOpts.CandidateCount + 1);
		{
			const double Rechecked = ReliefFitRecheckScore(BaseDraft, ECosmPainterKind::Moon, MoonReliefBest,
				ReliefTarget, ReliefOpts.SampleCount, ReliefOpts.RadiusMeters, ReliefOpts.SeaLevelMeters,
				ReliefOpts.BaseTemperatureC);
			TestTrue(TEXT("Moon relief score matches re-evaluation"),
				FMath::IsNearlyEqual(MoonReliefBest.Score, Rechecked, 1.0e-9));
			const FCosmPlanetRecipe Applied = ApplyPainterRelief(BaseDraft, ECosmPainterKind::Moon, MoonReliefBest);
			TestEqual(TEXT("Moon relief preserves coast seed"), Applied.CoastSeed, BaseDraft.CoastSeed);
			TestTrue(TEXT("Moon relief preserves maria"), FMath::IsNearlyEqual(Applied.Maria, BaseDraft.Maria));
			TestEqual(TEXT("Moon relief sets range seed"), Applied.RangeSeed, double(MoonReliefBest.RangeSeed));
			TestEqual(TEXT("Moon relief sets hill seed"), Applied.HillSeed, double(MoonReliefBest.HillSeed));
			TestEqual(TEXT("Moon relief sets detail seed"), Applied.DetailSeed, double(MoonReliefBest.DetailSeed));
		}
		{
			FCosmPainterReliefOptions Small = ReliefOpts;
			Small.CandidateCount = 24;
			Small.SampleCount = 1024;
			const FCosmPainterReliefResult A = FitPainterRelief(BaseDraft, ECosmPainterKind::Moon, ReliefTarget, Small);
			const FCosmPainterReliefResult B = FitPainterRelief(BaseDraft, ECosmPainterKind::Moon, ReliefTarget, Small);
			if (TestTrue(TEXT("Moon relief deterministic fit succeeds"), A.bValid && B.bValid
				&& !A.Candidates.IsEmpty() && !B.Candidates.IsEmpty()))
			{
				TestEqual(TEXT("Moon relief deterministic range seed"), A.Candidates[0].RangeSeed, B.Candidates[0].RangeSeed);
				TestEqual(TEXT("Moon relief deterministic hill seed"), A.Candidates[0].HillSeed, B.Candidates[0].HillSeed);
				TestEqual(TEXT("Moon relief deterministic detail seed"), A.Candidates[0].DetailSeed, B.Candidates[0].DetailSeed);
				TestTrue(TEXT("Moon relief deterministic score"),
					FMath::IsNearlyEqual(A.Candidates[0].Score, B.Candidates[0].Score, 1.0e-12));
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPlanetPainterImportTest, "CosmFoundry.PlanetLab.PainterImport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmPlanetPainterImportTest::RunTest(const FString&)
{
	auto Pixel = [](int32 R, int32 G, int32 B, int32 A = 255)
	{
		return FColor(uint8(R), uint8(G), uint8(B), uint8(A));
	};

	// Pixel legend for both world kinds.
	TestEqual(TEXT("Earth blue is ocean"), int32(ClassifyPainterPixel(Pixel(28, 74, 132), ECosmPainterKind::Earth)), 2);
	TestEqual(TEXT("Earth green is land"), int32(ClassifyPainterPixel(Pixel(62, 142, 84), ECosmPainterKind::Earth)), 1);
	TestEqual(TEXT("Earth orange is mountain"), int32(ClassifyPainterPixel(Pixel(198, 126, 54), ECosmPainterKind::Earth)), 3);
	TestEqual(TEXT("Earth light gray is mountain"), int32(ClassifyPainterPixel(Pixel(210, 210, 206), ECosmPainterKind::Earth)), 3);
	TestEqual(TEXT("Earth tan is land"), int32(ClassifyPainterPixel(Pixel(205, 175, 125), ECosmPainterKind::Earth)), 1);
	TestEqual(TEXT("Earth transparent is unpainted"), int32(ClassifyPainterPixel(Pixel(62, 142, 84, 0), ECosmPainterKind::Earth)), 0);
	TestEqual(TEXT("Earth black is unpainted"), int32(ClassifyPainterPixel(Pixel(0, 0, 0), ECosmPainterKind::Earth)), 0);
	TestEqual(TEXT("Moon dark plains are maria"), int32(ClassifyPainterPixel(Pixel(58, 60, 68), ECosmPainterKind::Moon)), 1);
	TestEqual(TEXT("Moon blue is maria"), int32(ClassifyPainterPixel(Pixel(30, 70, 160), ECosmPainterKind::Moon)), 1);
	TestEqual(TEXT("Moon light gray is highland"), int32(ClassifyPainterPixel(Pixel(176, 172, 160), ECosmPainterKind::Moon)), 2);
	TestEqual(TEXT("Moon purple is crater"), int32(ClassifyPainterPixel(Pixel(126, 84, 156), ECosmPainterKind::Moon)), 3);
	TestEqual(TEXT("Moon red is crater"), int32(ClassifyPainterPixel(Pixel(200, 60, 50), ECosmPainterKind::Moon)), 3);

	// Equirectangular resampling, orientation and transparent regions.
	{
		TArray<FColor> Src;
		Src.Init(Pixel(28, 74, 132), 8);
		for (int32 X = 2; X < 4; ++X)
		{
			Src[0 * 4 + X] = Pixel(62, 142, 84);
			Src[1 * 4 + X] = Pixel(62, 142, 84);
		}
		Src[0 * 4 + 2] = Pixel(198, 126, 54);
		Src[0 * 4 + 3] = Pixel(198, 126, 54);
		Src[1 * 4 + 0] = Pixel(0, 0, 0, 0);
		Src[1 * 4 + 1] = Pixel(0, 0, 0, 0);
		FCosmPainterTarget Target;
		FString Error;
		TestTrue(TEXT("Pixels import"),
			ImportPainterImagePixels(TArrayView64<const FColor>(Src.GetData(), Src.Num()), 4, 2,
				ECosmPainterKind::Earth, Target, &Error));
		TestEqual(TEXT("Target width is 360"), Target.Width, 360);
		TestEqual(TEXT("Target height is 180"), Target.Height, 180);
		TestEqual(TEXT("North-west is ocean"), int32(Target.LabelAt(TestDirection(45.0, -90.0))), 2);
		TestEqual(TEXT("North-east is mountain"), int32(Target.LabelAt(TestDirection(45.0, 90.0))), 3);
		TestEqual(TEXT("South-east is land"), int32(Target.LabelAt(TestDirection(-45.0, 90.0))), 1);
		TestEqual(TEXT("South-west transparent stays unpainted"), int32(Target.LabelAt(TestDirection(-45.0, -90.0))), 0);
		TestEqual(TEXT("North pole row keeps the top source row"), int32(Target.LabelAt(TestDirection(89.5, -90.0))), 2);
		const FCosmPainterTargetStats Stats = MeasurePainterTarget(Target, 4096);
		TestTrue(TEXT("Imported target has painted classes"),
			Stats.Primary > 0 && Stats.Secondary > 0 && Stats.Relief > 0 && Stats.UnpaintedFraction > 0.0);
	}

	// File decode round trip and error handling.
	{
		IImageWrapperModule& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		TArray<FColor> Src;
		Src.Init(Pixel(28, 74, 132), 32 * 16);
		for (int32 Y = 0; Y < 16; ++Y)
		{
			for (int32 X = 16; X < 32; ++X)
			{
				Src[Y * 32 + X] = Pixel(62, 142, 84);
			}
		}
		FImage Image(32, 16, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		FMemory::Memcpy(Image.RawData.GetData(), Src.GetData(), Src.Num() * sizeof(FColor));
		TArray64<uint8> Encoded;
		TestTrue(TEXT("Encode PNG fixture"), Module.CompressImage(Encoded, EImageFormat::PNG, Image));
		const FString Dir = FPaths::ProjectSavedDir() / TEXT("Automation");
		const FString PngPath = Dir / (FGuid::NewGuid().ToString() + TEXT("-painter-import.png"));
		const FString BadPath = Dir / (FGuid::NewGuid().ToString() + TEXT("-painter-import-bad.png"));
		ON_SCOPE_EXIT
		{
			IFileManager::Get().Delete(*PngPath);
			IFileManager::Get().Delete(*BadPath);
		};
		TestTrue(TEXT("Write PNG fixture"), FFileHelper::SaveArrayToFile(Encoded, *PngPath));
		FCosmPainterTarget Target;
		FString Error;
		TestTrue(TEXT("Import PNG file"), ImportPainterImageFile(PngPath, ECosmPainterKind::Earth, Target, Error));
		TestEqual(TEXT("PNG west is ocean"), int32(Target.LabelAt(TestDirection(0.0, -90.0))), 2);
		TestEqual(TEXT("PNG east is land"), int32(Target.LabelAt(TestDirection(0.0, 90.0))), 1);
		TestFalse(TEXT("Missing file fails"), ImportPainterImageFile(BadPath, ECosmPainterKind::Earth, Target, Error));
		TestTrue(TEXT("Missing file explains failure"), Error.Contains(TEXT("Cannot read")));
		const TArray<uint8> Garbage = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
		TestTrue(TEXT("Write garbage fixture"), FFileHelper::SaveArrayToFile(Garbage, *BadPath));
		TestFalse(TEXT("Unsupported bytes fail"), ImportPainterImageFile(BadPath, ECosmPainterKind::Earth, Target, Error));
		TestTrue(TEXT("Unsupported bytes explain failure"), Error.Contains(TEXT("Unsupported image format")));
	}
	return true;
}

#endif
