#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmPlanetTypes.h"
#include "CosmPlanetVisual.h"
#include "CosmPlanetShellComponent.h"
#include "CosmNoise.h"
#include "Materials/MaterialInterface.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPqsShellTransitionTest, "CosmFoundry.Planetary.PqsShellAltitudeHandoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPqsShellTransitionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FCosmLayerTransitionSettings Settings;
	TestEqual(TEXT("Default PQS preheat starts at 110 km"), Settings.GetPqsPreheatAltitudeM(), 110000.0);
	TestFalse(TEXT("Centimetre tolerance on entry"), Settings.IsAbovePqsRange(110000.001, false));
	TestFalse(TEXT("Retain warm stream"), Settings.IsAbovePqsRange(110100, true));
	TestTrue(TEXT("Do not start early"), Settings.IsAbovePqsRange(110100, false));
	TestTrue(TEXT("Release above buffer"), Settings.IsAbovePqsRange(110151, true));
	TestFalse(TEXT("Shell remains in the overlap on descent"), Settings.ShouldUsePqsOnly(98000.0, true, false));
	TestFalse(TEXT("Shell covers incomplete terrain below the band"), Settings.ShouldUsePqsOnly(22000.0, false, false));
	TestTrue(TEXT("Complete terrain takes over at 95 km"), Settings.ShouldUsePqsOnly(95000.0, true, false));
	TestTrue(TEXT("Ascent through the overlap keeps PQS-only visibility"), Settings.ShouldUsePqsOnly(98000.0, true, true));
	TestFalse(TEXT("Loss of visible coverage restores the shell"), Settings.ShouldUsePqsOnly(22000.0, false, true));
	TestFalse(TEXT("Shell returns at 100 km before PQS stops streaming"), Settings.ShouldUsePqsOnly(100000.0, true, true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSurfaceChannels, "CosmFoundry.Planetary.SurfaceChannels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSurfaceChannels::RunTest(const FString& Parameters)
{
	auto* Planet = NewObject<UPlanetDefinition>();
	Planet->bHasOcean = true;
	Planet->SnowLineMeters = 1000;
	Planet->SurfaceProfile.bEnabled = false;
	for (double Height : {-20.0, 0.0, 1200.0, 4000.0})
	{
		const auto Shade = CosmPlanetVisual::ResolveSurfaceColor(*Planet, FVector::ForwardVector, Height, 0.85);
		const auto W = Shade.Weights();
		TestEqual(TEXT("Weights normalized"), W.R + W.G + W.B + W.A, 1.f, 1.e-5f);
		TestEqual(TEXT("Coast classification"), W.A, Height < 0 ? 1.f : 0.f);
		TestTrue(TEXT("Linear cache round trip"), Shade.Color.Equals(Shade.Color.ToFColor(false).ReinterpretAsLinear(), 0.004f));
	}
	auto& Profile = Planet->SurfaceProfile;
	Profile.bEnabled = true;
	Profile.HeightColors.AddDefaulted();
	Profile.StyleId = TEXT("earthlike");
	auto ShadeAt = [&](double Slope)
	{
		return CosmPlanetVisual::ResolveSurfaceColor(*Planet, FVector::ForwardVector, 200, Slope);
	};
	const auto Flat = ShadeAt(0);
	const auto Cliff = ShadeAt(0.3);
	TestTrue(TEXT("Steep rock replaces ground cover"), Cliff.RockWeight > Flat.RockWeight);
	TestTrue(TEXT("Stable body-fixed tint"), Flat.Color.Equals(ShadeAt(0).Color));
	Profile.StyleId = TEXT("regolith");
	const auto Rim = ShadeAt(0.3);
	TestTrue(TEXT("No vegetation or snow on regolith"), Rim.RockWeight == 1 && Rim.GrassWeight == 0 && Rim.SnowWeight == 0);
	TestFalse(TEXT("Rim and floor have distinct tones"), Rim.Color.Equals(ShadeAt(0).Color));
	bool bWeights = true;
	auto* Base = CosmPlanetVisual::ResolveSurfaceMaterial(Planet, &bWeights);
	TestFalse(TEXT("No override uses tint"), bWeights);
	if (!TestNotNull(TEXT("Available material"), Base)) { return false; }
	Planet->WeightMaterial = Base;
	TestTrue(TEXT("Loaded override uses weights"), CosmPlanetVisual::ResolveSurfaceMaterial(Planet, &bWeights) == Base && bWeights);
	Planet->WeightMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/G3Missing.G3Missing")));
	TestTrue(TEXT("Missing override restores tint"), CosmPlanetVisual::ResolveSurfaceMaterial(Planet, &bWeights) == Base && !bWeights);
	return true;
}

#include "HAL/IConsoleManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPlanetPbrMaterialTest, "CosmFoundry.Planetary.PbrMaterial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPlanetPbrMaterialTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Planet = NewObject<UPlanetDefinition>();
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Planet.PbrMaterial"));
	if (!TestNotNull(TEXT("cosm.Planet.PbrMaterial exists"), CVar))
	{
		return true;
	}
	const int32 Previous = CVar->GetInt();
	CVar->Set(1, ECVF_SetByCode);

	bool bWeights = true;
	bool bDetail = false;
	UMaterialInterface* Terrain = CosmPlanetVisual::ResolveSurfaceMaterial(Planet, &bWeights, &bDetail);
	if (TestNotNull(TEXT("Default terrain material resolves"), Terrain))
	{
		TestTrue(TEXT("Stock PBR terrain master is installed"),
			Terrain->GetPathName().Contains(TEXT("M_Cosm_Terrain_Blend")));
		TestFalse(TEXT("Default PBR terrain uses tint colours (not weight channels)"), bWeights);
		TestTrue(TEXT("Default PBR terrain requests UV1..UV3 detail channels"), bDetail);
	}
	bool bOceanWeights = true;
	UMaterialInterface* Ocean = CosmPlanetVisual::ResolveOceanMaterial(Planet, &bOceanWeights);
	if (TestNotNull(TEXT("Default ocean material resolves"), Ocean))
	{
		TestTrue(TEXT("Stock PBR ocean master is installed"),
			Ocean->GetPathName().Contains(TEXT("M_Cosm_Ocean")));
		TestFalse(TEXT("Default PBR ocean uses tint colours"), bOceanWeights);
	}

	// A missing custom override falls back to the default master, never to
	// weight channels the fallback material does not read.
	Planet->WeightMaterial = TSoftObjectPtr<UMaterialInterface>(
		FSoftObjectPath(TEXT("/Game/G3Missing.G3Missing")));
	bool bMissingWeights = true;
	bool bMissingDetail = false;
	UMaterialInterface* Fallback = CosmPlanetVisual::ResolveSurfaceMaterial(
		Planet, &bMissingWeights, &bMissingDetail);
	TestFalse(TEXT("Missing WeightMaterial never requests weight channels"), bMissingWeights);
	TestTrue(TEXT("Missing WeightMaterial falls back to the default terrain material"), Fallback == Terrain);

	// Explicit custom overrides keep their contract and do not request detail UVs.
	Planet->WeightMaterial = TSoftObjectPtr<UMaterialInterface>(Terrain);
	bool bOverrideWeights = false;
	bool bOverrideDetail = true;
	UMaterialInterface* Override = CosmPlanetVisual::ResolveSurfaceMaterial(
		Planet, &bOverrideWeights, &bOverrideDetail);
	TestTrue(TEXT("Loaded WeightMaterial uses weight channels"), Override == Terrain && bOverrideWeights);
	TestFalse(TEXT("Custom weight material does not request built-in detail UVs"), bOverrideDetail);
	Planet->WeightMaterial = nullptr;

	// cosm.Planet.PbrMaterial=0 restores the project unlit vertex-colour fallback.
	CVar->Set(0, ECVF_SetByCode);
	bool bOffWeights = true;
	bool bOffDetail = true;
	UMaterialInterface* Off = CosmPlanetVisual::ResolveSurfaceMaterial(Planet, &bOffWeights, &bOffDetail);
	if (TestNotNull(TEXT("Fallback material resolves with PBR disabled"), Off))
	{
		TestFalse(TEXT("PBR-disabled fallback uses vertex colours"), bOffWeights);
		TestFalse(TEXT("PBR-disabled fallback does not request detail UVs"), bOffDetail);
		TestTrue(TEXT("PBR-disabled fallback differs from the PBR master"), Off != Terrain);
		TestTrue(TEXT("PBR-disabled fallback is the single-sided vertex-colour master"),
			Off->GetPathName().Contains(TEXT("M_Cosm_Terrain_VertexColor")));
	}
	bool bOffOceanWeights = true;
	UMaterialInterface* OffOcean = CosmPlanetVisual::ResolveOceanMaterial(Planet, &bOffOceanWeights);
	TestTrue(TEXT("PBR-disabled ocean falls back to the vertex-colour material"),
		OffOcean != nullptr && OffOcean != Ocean && !bOffOceanWeights);

	CVar->Set(Previous, ECVF_SetByCode);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLunarMorphologyTest, "CosmFoundry.Planetary.LunarMorphology",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmLunarMorphologyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Simple craters are deeper bowls with a higher relative rim; above the
	// lunar transition diameter (~16 km) complex craters shallow out.
	const auto Simple = CosmNoise::LunarCraterMorphology(5000.0);
	const auto Complex = CosmNoise::LunarCraterMorphology(40000.0);
	const auto Huge = CosmNoise::LunarCraterMorphology(90000.0);
	TestFalse(TEXT("5 km crater is simple"), Simple.bComplex);
	TestTrue(TEXT("40 km crater is complex"), Complex.bComplex);
	TestTrue(TEXT("Large complex craters are shallower than simple craters"),
		Simple.DepthRatio > Complex.DepthRatio && Complex.DepthRatio > Huge.DepthRatio);
	TestTrue(TEXT("Complex depth ratio stays in the lunar range"),
		Complex.DepthRatio > 0.03 && Complex.DepthRatio < 0.16);
	TestTrue(TEXT("Rim ratio drops for complex craters"),
		Simple.RimRatio > Complex.RimRatio && Complex.RimRatio > 0.0);

	// Simple profile: deepest at the centre, smooth bowl, raised rim.
	const double SimpleCenter = CosmNoise::LunarCraterProfileMeters(0.0, 5000.0, 1.0, 7);
	const double SimpleMid = CosmNoise::LunarCraterProfileMeters(0.5, 5000.0, 1.0, 7);
	const double SimpleRim = CosmNoise::LunarCraterProfileMeters(1.035, 5000.0, 1.0, 7);
	TestTrue(TEXT("Simple bowl centre is depressed"), SimpleCenter < -1.0);
	TestTrue(TEXT("Simple bowl rises toward the rim"), SimpleCenter < SimpleMid && SimpleMid < 0.0);
	TestTrue(TEXT("Simple crater has a raised rim"), SimpleRim > 0.0);
	TestTrue(TEXT("Simple rim height is ~15-35% of depth"),
		SimpleRim / FMath::Abs(SimpleCenter) > 0.15
		&& SimpleRim / FMath::Abs(SimpleCenter) < 0.35);
	TestTrue(TEXT("Ejecta fades out beyond the blanket"), FMath::IsNearlyZero(
		CosmNoise::LunarCraterProfileMeters(1.75, 5000.0, 1.0, 7), 1.0e-6));
	const double DegradedRim = CosmNoise::LunarCraterProfileMeters(1.035, 5000.0, 0.4, 7);
	TestTrue(TEXT("Degraded craters are shallower and lower-rimmed"), DegradedRim < SimpleRim);

	// Complex profile: flat floor, terraced wall, central peak and rim.
	const double ComplexFloorA = CosmNoise::LunarCraterProfileMeters(0.46, 40000.0, 1.0, 3);
	const double ComplexFloorB = CosmNoise::LunarCraterProfileMeters(0.50, 40000.0, 1.0, 3);
	const double ComplexRim = CosmNoise::LunarCraterProfileMeters(1.03, 40000.0, 1.0, 3);
	TestTrue(TEXT("Complex crater floor is deep"), ComplexFloorA < -5.0);
	TestTrue(TEXT("Complex crater floor is flat between floor samples"),
		FMath::IsNearlyEqual(ComplexFloorA, ComplexFloorB, 0.5));
	TestTrue(TEXT("Complex crater has a raised rim"), ComplexRim > 0.0);
	TestTrue(TEXT("Complex rim is lower than its floor depth"),
		ComplexRim < FMath::Abs(ComplexFloorA));
	bool bFoundCentralPeak = false;
	for (int32 Seed = 1; Seed <= 32 && !bFoundCentralPeak; ++Seed)
	{
		const double Center = CosmNoise::LunarCraterProfileMeters(0.0, 40000.0, 1.0, Seed);
		const double Floor = CosmNoise::LunarCraterProfileMeters(0.4, 40000.0, 1.0, Seed);
		bFoundCentralPeak = Center > Floor + 1.0;
	}
	TestTrue(TEXT("Complex craters produce a central rebound peak"), bFoundCentralPeak);

	// Multi-scale field: finite, bounded, with both highlands and dark plains.
	UCosmNoiseStackDef* Stack = NewObject<UCosmNoiseStackDef>();
	Stack->BaseSeed = 411;
	FCosmNoiseLayer& Lunar = Stack->Layers.AddDefaulted_GetRef();
	Lunar.Type = ECosmNoiseType::LunarCrater;
	Lunar.Frequency = 32.0;
	Lunar.Amplitude = 2470.0;
	Lunar.Octaves = 3;
	Lunar.Lacunarity = 3.0;
	Lunar.Gain = 0.5;
	double MinH = TNumericLimits<double>::Max();
	double MaxH = TNumericLimits<double>::Lowest();
	int32 MareSamples = 0;
	int32 HighlandSamples = 0;
	const int32 Samples = 1024;
	for (int32 I = 0; I < Samples; ++I)
	{
		const double Z = 1.0 - 2.0 * (I + 0.5) / Samples;
		const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const double Phi = I * 2.399963229728653;
		const FVector Dir(R * FMath::Cos(Phi), R * FMath::Sin(Phi), Z);
		const double H = Stack->EvalHeightMeters(Dir, 600000.0);
		TestTrue(TEXT("Lunar height stays finite"), FMath::IsFinite(H));
		MinH = FMath::Min(MinH, H);
		MaxH = FMath::Max(MaxH, H);
		if (H < -350.0) { ++MareSamples; }
		if (H > 50.0) { ++HighlandSamples; }
	}
	AddInfo(FString::Printf(TEXT("Lunar field: range=[%.0f..%.0f] m low=%d high=%d of %d"),
		MinH, MaxH, MareSamples, HighlandSamples, Samples));
	TestTrue(TEXT("Lunar relief fits the Dustmoon 2.6 km budget"),
		MinH > -3000.0 && MaxH < 2500.0 && MinH < -400.0 && MaxH > 100.0);
	TestTrue(TEXT("Lunar field contains dark lowland/mare basins"),
		MareSamples > Samples / 20 && MareSamples < Samples * 3 / 5);
	TestTrue(TEXT("Lunar field contains elevated highland terrain"),
		HighlandSamples > Samples / 20);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmShellReliefOffsetTest, "CosmFoundry.Planetary.ShellReliefPreserved",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmShellReliefOffsetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double FoundryOffset = UCosmPlanetShellComponent::ComputeShellOffsetMeters(1200.0, true, 1500.0);
	TestTrue(TEXT("Foundry ocean stays just above the atmosphere datum"),
		FMath::IsNearlyEqual(FoundryOffset, -1150.0, 1.0e-9));
	const double FoundryOcean = 1200.0 + FoundryOffset;
	const double FoundryPeak = 8000.0 + FoundryOffset;
	TestTrue(TEXT("Ocean sits at datum + 50 m"), FMath::IsNearlyEqual(FoundryOcean, 50.0, 1.0e-9));
	TestTrue(TEXT("Uniform offset preserves the full mountain relief"),
		FMath::IsNearlyEqual(FoundryPeak - FoundryOcean, 6800.0, 1.0e-9));

	// Coarse atmosphere shell: sea-level world must not clamp lowlands flat.
	const double CoarseOffset = UCosmPlanetShellComponent::ComputeShellOffsetMeters(0.0, true, 30000.0);
	TestTrue(TEXT("Coarse atmosphere shell rises to the datum instead of flattening"),
		FMath::IsNearlyEqual(CoarseOffset, 50.0, 1.0e-9));
	TestTrue(TEXT("Coarse height spread survives the offset"),
		FMath::IsNearlyEqual((3000.0 + CoarseOffset) - (0.0 + CoarseOffset), 3000.0, 1.0e-9));

	// Airless bodies have no atmosphere datum to avoid; keep the uniform inset.
	const double AirlessOffset = UCosmPlanetShellComponent::ComputeShellOffsetMeters(-3000.0, false, 30000.0);
	TestTrue(TEXT("Airless coarse shell keeps its uniform inset"),
		FMath::IsNearlyEqual(AirlessOffset, -30000.0, 1.0e-9));
	return true;
}

#endif
