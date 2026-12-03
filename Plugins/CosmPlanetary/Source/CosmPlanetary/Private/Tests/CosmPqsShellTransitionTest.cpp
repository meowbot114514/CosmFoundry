#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmPlanetTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPqsShellTransitionTest, "CosmFoundry.Planetary.PqsShellAltitudeHandoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPqsShellTransitionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FCosmLayerTransitionSettings Settings;
	TestEqual(TEXT("Default PQS preheat starts at 110 km"), Settings.GetPqsPreheatAltitudeM(), 110000.0);
	TestFalse(TEXT("Shell remains in the overlap on descent"), Settings.ShouldUsePqsOnly(98000.0, true, false));
	TestFalse(TEXT("Shell covers incomplete terrain below the band"), Settings.ShouldUsePqsOnly(22000.0, false, false));
	TestTrue(TEXT("Complete terrain takes over at 95 km"), Settings.ShouldUsePqsOnly(95000.0, true, false));
	TestTrue(TEXT("Ascent through the overlap keeps PQS-only visibility"), Settings.ShouldUsePqsOnly(98000.0, true, true));
	TestFalse(TEXT("Loss of visible coverage restores the shell"), Settings.ShouldUsePqsOnly(22000.0, false, true));
	TestFalse(TEXT("Shell returns at 100 km before PQS stops streaming"), Settings.ShouldUsePqsOnly(100000.0, true, true));
	return true;
}

#endif
