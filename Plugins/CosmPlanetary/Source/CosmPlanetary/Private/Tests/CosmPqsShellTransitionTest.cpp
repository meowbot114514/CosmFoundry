#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmPlanetTypes.h"
#include "CosmPlanetVisual.h"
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

#endif
