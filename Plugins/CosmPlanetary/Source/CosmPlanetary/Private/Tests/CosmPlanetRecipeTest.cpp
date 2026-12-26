#include "CosmPlanetGeography.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "CosmTerrainSampler.h"
#include "CosmLayerNoise.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLayerIsolation, "CosmFoundry.PlanetLab.LayerIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmLayerIsolation::RunTest(const FString&)
{
	// At a simplex face x=y the active corner changes. A left/right
	// discontinuity here is amplified into an artificial cliff by mountain lift.
	double MaxJump = 0;
	for (int32 I = 0; I < 100; ++I)
	{
		const double A = CosmLayerNoise::Sample(0.33333333, 0.33333334, -0.16666666, I);
		const double B = CosmLayerNoise::Sample(0.33333334, 0.33333333, -0.16666666, I);
		MaxJump = FMath::Max(MaxJump, FMath::Abs(A - B));
	}
	TestTrue(TEXT("Noise is continuous across cell faces"), MaxJump < 1.e-6);
	auto* Planet = NewObject<UPlanetDefinition>();
	Planet->bHasOcean = true;
	FCosmPlanetRecipe R;
	R.Kind = FCosmPlanetRecipe::EKind::Earth;
	auto Create = [&]()
	{
		R.Apply(*Planet);
		auto* G = NewObject<UCosmPlanetGeography>();
		G->InitializeForPlanet(*Planet, true);
		return G;
	};
	auto* Stock = Create();
	const FString Key = R.CacheKey();
	R.MountainM = 0;
	auto* Lower = Create();
	TestNotEqual(TEXT("Lift participates in bake key"), R.CacheKey(), Key);
	R.DetailSeed = 6427;
	R.HillSeed = 722;
	R.RangeSeed = 201;
	auto* Other = Create();
	R.OceanFraction = 0.4;
	auto* Dry = Create();
	int32 CoastChanges = 0, Lowered = 0, Raised = 0, Water = 0;
	for (int32 I = 0; I < 16384; ++I)
	{
		const double Z = (I + 0.25) / 8192.0 - 1;
		const double T = I * 2.399963229728653;
		const double XY = FMath::Sqrt(1 - Z * Z);
		const FVector D(XY * FMath::Cos(T), XY * FMath::Sin(T), Z);
		const double A = Stock->GetElevationMeters(D), B = Lower->GetElevationMeters(D);
		CoastChanges += (A < 0) != Other->IsOcean(D);
		Lowered += B < A - 50;
		Raised += B > A;
		Water += Dry->IsOcean(D);
	}
	TestEqual(TEXT("Detail, hills and mountain edits preserve shore"), CoastChanges, 0);
	TestTrue(TEXT("Mountain control lowers terrain monotonically"), Lowered > 50 && Raised == 0);
	TestTrue(TEXT("Alternative water target"), FMath::Abs(Water / 16384.0 - 0.40) < 0.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMoonControls, "CosmFoundry.PlanetLab.ImpactRelief",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmMoonControls::RunTest(const FString&)
{
	FCosmPlanetRecipe R;
	R.Kind = FCosmPlanetRecipe::EKind::Moon;
	R.NoiseSeed = 411;
	R.Maria = R.HighlandM = R.Roughness = R.Pits = R.Basins = R.Craters = 0;
	int32 Nonzero = 0, Craters = 0;
	double Deepest = 0;
	FCosmPlanetRecipe Pits = R;
	Pits.Pits = 0.8;
	for (int32 I = 0; I < 4096; ++I)
	{
		const FVector D = FRotator(0, I * 0.08, 0).Vector();
		Nonzero += !FMath::IsNearlyZero(R.LunarElevationM(D, 600000));
		const double Relief = Pits.LunarElevationM(D, 600000);
		Deepest = FMath::Min(Deepest, Relief);
		Craters += Relief < -25;
	}
	TestEqual(TEXT("Zero density removes all hidden impact layers"), Nonzero, 0);
	TestTrue(TEXT("Kilometre-scale pits stay shallow"), Craters > 20 && Deepest > -1000);
	return true;
}
#endif
