#if WITH_DEV_AUTOMATION_TESTS

#include "Lab/CosmPlanetLabDocument.h"
#include "Lab/CosmPlanetSeedFit.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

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
			else if (Label == 2) { ++HighlandTotal; if (!bMaria) { ++HighlandHit; } }
		}
		return 0.5 * (double(MariaHit) / FMath::Max(1, MariaTotal)
			+ double(HighlandHit) / FMath::Max(1, HighlandTotal));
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
	return true;
}

#endif
