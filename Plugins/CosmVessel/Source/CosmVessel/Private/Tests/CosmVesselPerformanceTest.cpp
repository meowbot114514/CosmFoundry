#include "CosmVesselSwarmRenderer.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSwarmScreenTest, "CosmFoundry.Vessel.Perf.ProxyScreen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmSwarmScreenTest::RunTest(const FString&)
{
	using R = ACosmVesselSwarmRenderer;
	TestTrue(TEXT("Subpixel record uses a cheap proxy"),R::UseTinyProxy(100.,100000.,900.,false));
	TestFalse(TEXT("Visible spacecraft retains mesh"),R::UseTinyProxy(100.,20000.,900.,false));
	TestFalse(TEXT("No downgrade while near boundary"),R::UseTinyProxy(100.,60000.,900.,false));
	TestTrue(TEXT("No upgrade while near boundary"),R::UseTinyProxy(100.,60000.,900.,true));
	TestFalse(TEXT("Unknown projection retains geometry"),R::UseTinyProxy(100.,60000.,0.,true));
	return true;
}
#endif
