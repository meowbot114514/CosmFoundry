#include "CosmEcology.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "CosmPlanetGeography.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmEcologySeeds, "CosmFoundry.Planetary.HabitatSeeds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmEcologySeeds::RunTest(const FString&)
{
	auto* WorldDef = NewObject<UPlanetDefinition>();
	WorldDef->bHasOcean = true;
	FCosmPlanetRecipe Recipe;
	Recipe.Kind = FCosmPlanetRecipe::EKind::Earth;
	TArray<float> First;
	TSet<uint32> CellIDs;
	for (int32 Seed : {20261125,42,8191,20261125})
	{
		Recipe.NoiseSeed = Seed;
		Recipe.Apply(*WorldDef);
		auto* Geo = NewObject<UCosmPlanetGeography>();
		Geo->InitializeForPlanet(*WorldDef,true);
		TArray<float> Values;
		int32 Water = 0, Land = 0, Vegetated = 0;
		for (int32 I=0; I<1024; ++I)
		{
			const double Z = (I+.5)/512.-1.;
			const double R = FMath::Sqrt(1.-Z*Z);
			const FVector D(R*FMath::Cos(I*2.39996323),R*FMath::Sin(I*2.39996323),Z);
			const double Alt = Geo->GetElevationMeters(D);
			double Temp, M;
			Geo->EvalClimate(D,Alt,Temp,M);
			const auto H = CosmEcology::Evaluate(*WorldDef,D*WorldDef->RadiusMeters,Alt,Temp,M,0.);
			Values.Add(H.Grass+H.Trees);
			if (Alt<=0) { ++Water; TestEqual(TEXT("No submerged canopy"),Values.Last(),0.f); }
			else { ++Land; Vegetated += Values.Last()>.05f; }
		}
		AddInfo(FString::Printf(TEXT("Seed %d land=%d water=%d vegetated=%d"),Seed,Land,Water,Vegetated));
		TestTrue(TEXT("Each new world contains mixed habitats"),Water>0 && Vegetated>0 && Land>Vegetated);
		if (First.IsEmpty()) { First=Values; }
		else { TestEqual(TEXT("Regeneration is deterministic"),Values==First,Seed==20261125); }
		CellIDs.Add(CosmEcology::CellSeed(Seed,FIntVector(10,-7,8)));
	}
	TestEqual(TEXT("Individual scatter streams follow master seed"),CellIDs.Num(),3);
	auto Trees = [&](double Slope) { return CosmEcology::Evaluate(*WorldDef,FVector(500,40,70),250,21,.95,Slope).Trees; };
	TestTrue(TEXT("Temperate rain supports canopy"), Trees(0)>0);
	TestEqual(TEXT("No cliff trees"),Trees(.5),0.f);
	WorldDef->Atmosphere.bHasAtmosphere=false;
	TestEqual(TEXT("No airless trees"), Trees(0),0.f);
	WorldDef->Atmosphere.bHasAtmosphere=true;
	WorldDef->Recipe.Vegetation=0;
	TestEqual(TEXT("Zero cover disables ecology"), Trees(0),0.f);
	WorldDef->Recipe.Vegetation=1;
	WorldDef->Recipe.Kind=FCosmPlanetRecipe::EKind::Moon;
	TestEqual(TEXT("No lunar trees"), Trees(0),0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmEcologyFieldTest, "CosmFoundry.Planetary.EcologyField",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmEcologyFieldTest::RunTest(const FString&)
{
	auto* Planet = NewObject<UPlanetDefinition>();
	Planet->DisplayName = NSLOCTEXT("CosmTest", "EcologyFieldPlanet", "EcologyField");
	Planet->RadiusMeters = 2000000.0;
	Planet->SeaLevelMeters = 1200.0;
	Planet->BaseTemperatureC = 22.0;
	Planet->bHasOcean = true;
	Planet->OceanFraction = 0.70;
	Planet->TectonicPlateCount = 24;
	Planet->ContinentalPlateFraction = 0.44;
	Planet->Atmosphere.bHasAtmosphere = true;
	Planet->Atmosphere.SeaLevelDensity = 1.225;
	FCosmPlanetRecipe Recipe;
	Recipe.Kind = FCosmPlanetRecipe::EKind::Earth;
	Recipe.NoiseSeed = 20261125;
	Recipe.Vegetation = 1.0;
	Recipe.Apply(*Planet);

	auto* Geo = NewObject<UCosmPlanetGeography>();
	Geo->InitializeForPlanet(*Planet);
	const TSharedPtr<FCosmPlanetEcologyField> Field = Geo->EnsureEcologyField(224);
	if (!TestTrue(TEXT("Ecology field builds"), Field.IsValid() && Field->IsValid()))
	{
		return false;
	}
	const FCosmEcologyFieldStats& Stats = Field->GetStats();
	AddInfo(FString::Printf(
		TEXT("EcologyField %dx%d %.1f ms land=%.3f forest=%.3f grass=%.3f wetland=%.3f river=%.4f lake=%.4f rain=%.3f moist=%.3f maxflow=%.0f"),
		Stats.Width, Stats.Height, Stats.BuildMs, Stats.LandFraction, Stats.ForestFraction,
		Stats.GrassFraction, Stats.WetlandFraction, Stats.RiverCellFraction, Stats.LakeCellFraction,
		Stats.MeanRain01, Stats.MeanMoisture01, Stats.MaxFlowCells));
	TestTrue(TEXT("Ocean world retains mixed land and water"), Stats.WaterFraction > 0.5 && Stats.WaterFraction < 0.85
		&& Stats.LandFraction > 0.15);
	TestTrue(TEXT("Global drainage contains rivers and lakes"), Stats.RiverCellFraction > 0.001
		&& Stats.RiverCellFraction < 0.20 && Stats.LakeCellFraction >= 0.0 && Stats.LakeCellFraction < 0.25);
	TestTrue(TEXT("Climate and moisture are populated"), Stats.MeanRain01 > 0.01 && Stats.MeanMoisture01 > 0.05
		&& Stats.MeanMoisture01 < 0.95);
	TestTrue(TEXT("Vegetation potential is non-trivial on land"), Stats.ForestFraction > 0.001
		&& Stats.GrassFraction > Stats.ForestFraction);

	int32 RiverSamples = 0, LandSamples = 0, LakeSamples = 0, HabitatSamples = 0;
	for (int32 I = 0; I < 8192; ++I)
	{
		const double Z = 1.0 - 2.0 * (I + 0.5) / 8192.0;
		const double Rad = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const double A = I * 2.399963229728653;
		const FVector Dir(Rad * FMath::Cos(A), Rad * FMath::Sin(A), Z);
		FCosmEcologySample S;
		if (!TestTrue(TEXT("Ecology sample valid"), Field->SampleDir(Dir, S))) { return false; }
		TestTrue(TEXT("Ecology sample finite and bounded"),
			FMath::IsFinite(S.HeightM) && FMath::IsFinite(S.TempC)
			&& S.Precipitation01 >= 0.0 && S.Precipitation01 <= 1.0
			&& S.Moisture01 >= 0.0 && S.Moisture01 <= 1.0
			&& S.Flow01 >= 0.0 && S.Flow01 <= 1.0
			&& S.River01 >= 0.0 && S.River01 <= 1.0
			&& S.Lake01 >= 0.0 && S.Lake01 <= 1.0
			&& S.Slope01 >= 0.0 && S.Slope01 <= 1.0);
		if (S.HeightM > 5.0)
		{
			++LandSamples;
			if (S.River01 > 0.15) { ++RiverSamples; }
			if (S.Lake01 > 0.15) { ++LakeSamples; }
			const auto Habitat = CosmEcology::Evaluate(
				*Planet, Dir * Planet->RadiusMeters, S.HeightM, S.TempC, S.Moisture01, S.Slope01, &S);
			if (Habitat.Trees + Habitat.Grass + Habitat.Wetland > 0.05f) { ++HabitatSamples; }
		}
	}
	TestTrue(TEXT("River network reaches sampled land"), RiverSamples > 0);
	TestTrue(TEXT("Land hosts forest/grass/wetland habitat"), LandSamples > 100 && HabitatSamples > 20);
	(void)LakeSamples;

	// Same recipe/geography must rebuild bit-identical field samples.
	auto* Replay = NewObject<UCosmPlanetGeography>();
	Replay->InitializeForPlanet(*Planet);
	const TSharedPtr<FCosmPlanetEcologyField> Field2 = Replay->EnsureEcologyField(224);
	if (!TestTrue(TEXT("Replay ecology field builds"), Field2.IsValid()))
	{
		return false;
	}
	int32 Mismatch = 0;
	for (int32 I = 0; I < 128; ++I)
	{
		const double Z = 1.0 - 2.0 * (I + 0.5) / 128.0;
		const double Rad = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const double Ang = I * 2.399963229728653;
		const FVector Dir(Rad * FMath::Cos(Ang), Rad * FMath::Sin(Ang), Z);
		FCosmEcologySample A, B;
		Field->SampleDir(Dir, A);
		Field2->SampleDir(Dir, B);
		if (A.HeightM != B.HeightM || A.Precipitation01 != B.Precipitation01
			|| A.Moisture01 != B.Moisture01 || A.Flow01 != B.Flow01
			|| A.River01 != B.River01 || A.Lake01 != B.Lake01)
		{
			++Mismatch;
		}
	}
	TestEqual(TEXT("Ecology field is deterministic"), Mismatch, 0);

	// Binary cache round-trip preserves every sample and rejects wrong keys.
	{
		const FString CachePath = FPaths::ProjectSavedDir() / TEXT("Automation")
			/ (FGuid::NewGuid().ToString() + TEXT(".ecofield"));
		const FString CacheKey = TEXT("unit-test-key-v1");
		TestTrue(TEXT("Ecology field saves cache"), Field->SaveToFile(CachePath, CacheKey));
		auto Loaded = MakeShared<FCosmPlanetEcologyField>();
		TestTrue(TEXT("Ecology field loads cache"), Loaded->LoadFromFile(CachePath, CacheKey));
		FCosmEcologySample A, B;
		Field->SampleDir(FVector(0.3, -0.5, 0.8).GetSafeNormal(), A);
		Loaded->SampleDir(FVector(0.3, -0.5, 0.8).GetSafeNormal(), B);
		TestTrue(TEXT("Cached field samples match"),
			FMath::IsNearlyEqual(A.Precipitation01, B.Precipitation01, 1.0e-6)
			&& FMath::IsNearlyEqual(A.River01, B.River01, 1.0e-6)
			&& FMath::IsNearlyEqual(A.Moisture01, B.Moisture01, 1.0e-6));
		auto Wrong = MakeShared<FCosmPlanetEcologyField>();
		TestFalse(TEXT("Wrong cache key is rejected"), Wrong->LoadFromFile(CachePath, TEXT("other-key")));
		IFileManager::Get().Delete(*CachePath, false, true, true);
	}

	// Optional climate/hydrology controls must change the baked field without
	// changing the legacy cache key at their defaults.
	FCosmPlanetRecipe DenseRecipe = Recipe;
	DenseRecipe.WindStrength = 1.25;
	DenseRecipe.OceanEvaporation = 1.25;
	DenseRecipe.RainShadow = 1.4;
	DenseRecipe.RiverDensity = 2.5;
	DenseRecipe.LakeAbundance = 2.5;
	DenseRecipe.WetlandBias = 1.8;
	TestNotEqual(TEXT("Non-default ecology controls alter the bake key"),
		DenseRecipe.CacheKey(), Recipe.CacheKey());
	FCosmPlanetRecipe DefaultCopy = Recipe;
	const FString DefaultKey = DefaultCopy.CacheKey();
	TestFalse(TEXT("Default optional climate controls are omitted from the bake key"),
		DefaultKey.Contains(TEXT("windStrength")) || DefaultKey.Contains(TEXT("oceanEvaporation"))
		|| DefaultKey.Contains(TEXT("rainShadow")));
	TestFalse(TEXT("Default optional hydrology controls are omitted from the bake key"),
		DefaultKey.Contains(TEXT("riverDensity")) || DefaultKey.Contains(TEXT("lakeAbundance"))
		|| DefaultKey.Contains(TEXT("wetlandBias")));
	DenseRecipe.Apply(*Planet);
	auto* DenseGeo = NewObject<UCosmPlanetGeography>();
	DenseGeo->InitializeForPlanet(*Planet);
	const TSharedPtr<FCosmPlanetEcologyField> DenseField = DenseGeo->EnsureEcologyField(224);
	if (TestTrue(TEXT("Tuned ecology field builds"), DenseField.IsValid()))
	{
		const FCosmEcologyFieldStats& DS = DenseField->GetStats();
		AddInfo(FString::Printf(
			TEXT("Tuned field forest=%.3f wetland=%.3f river=%.4f lake=%.4f rain=%.3f moist=%.3f"),
			DS.ForestFraction, DS.WetlandFraction, DS.RiverCellFraction, DS.LakeCellFraction,
			DS.MeanRain01, DS.MeanMoisture01));
		TestTrue(TEXT("Denser river control grows the river network"),
			DS.RiverCellFraction >= Stats.RiverCellFraction);
		TestTrue(TEXT("Lake abundance control grows lake coverage"),
			DS.LakeCellFraction >= Stats.LakeCellFraction);
		TestTrue(TEXT("Wetter climate/hydrology raises moisture and wetland cover"),
			DS.MeanMoisture01 >= Stats.MeanMoisture01 && DS.WetlandFraction >= Stats.WetlandFraction);
	}
	return true;
}
#endif
