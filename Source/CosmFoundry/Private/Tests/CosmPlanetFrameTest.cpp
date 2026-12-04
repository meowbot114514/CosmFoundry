#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPlanetFrameTest, "CosmFoundry.Core.PlanetFrameAlignment",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPlanetFrameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UCosmOriginSubsystem& Origin = *World->GetSubsystem<UCosmOriginSubsystem>();
	UCosmOrbitSubsystem& Orbit = *World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmTimeSubsystem& Time = *World->GetSubsystem<UCosmTimeSubsystem>();
	ACosmPlanetActor* Planet = World->SpawnActor<ACosmPlanetActor>();
	ACosmPlanetActor* Focus = World->SpawnActor<ACosmPlanetActor>();
	if (!TestNotNull(TEXT("Planet actor"), Planet) || !TestNotNull(TEXT("Focus actor"), Focus))
	{
		return false;
	}

	FCosmBodySpec Star;
	Star.BodyName = TEXT("FrameTestStar");
	Star.GM = 1.0e14;
	FCosmBodySpec PlanetSpec;
	PlanetSpec.BodyName = TEXT("FrameTestPlanet");
	PlanetSpec.Parent = Orbit.RegisterBody(Star);
	PlanetSpec.Elements.SemiMajorAxisM = 1.0e8;
	PlanetSpec.Elements.Eccentricity = 0.0;
	PlanetSpec.SOIRadiusOverrideM = 1.0e6;
	PlanetSpec.bHasSurface = true;
	const FCosmBodyHandle PlanetHandle = Orbit.RegisterBody(PlanetSpec);
	World->GetSubsystem<UCosmPlanetSceneSubsystem>()->BindPlanet(PlanetHandle, *Planet);
	FVector InitialPlanetUniM;
	if (!TestTrue(TEXT("Initial body position resolved"), Orbit.GetBodyPosition(PlanetHandle, InitialPlanetUniM)))
	{
		return false;
	}
	Origin.InitializeOriginAt(InitialPlanetUniM);
	Origin.SetFocusActor(Focus);
	Origin.SetRebaseEnabled(false);
	constexpr float DeltaSec = 0.5f;
	Time.AdvanceAndGetDelta(0.0f);
	const FVector InitialPlanetWorldCm = Planet->GetActorLocation();
	Time.AdvanceAndGetDelta(DeltaSec);
	TestTrue(TEXT("Orbit advances and frame drag follows the current SOI"), Origin.GetLastFrameDragM() > 100.0);
	TestTrue(TEXT("Anchored surface actor stays in place"), Planet->GetActorLocation().Equals(InitialPlanetWorldCm, 0.01));
	TestTrue(TEXT("Surface actor uses the final frame mapping"), Planet->GetActorLocation().Equals(
		Origin.ToWorldCm(Planet->GetUniversePosMeters()), 0.01));

	Focus->SetActorLocation(Origin.ToWorldCm(FVector::ZeroVector));
	const FVector OriginBeforeHandoffUniM = Origin.GetUniverseOriginM();
	Time.AdvanceAndGetDelta(DeltaSec);
	TestTrue(TEXT("SOI switch does not drag the world by the bodies' separation"),
		Origin.GetUniverseOriginM().Equals(OriginBeforeHandoffUniM, 0.01));
	TestEqual(TEXT("Handoff frame drag in meters"), Origin.GetLastFrameDragM(), 0.0);

	Origin.SetFrameDragEnabled(false);
	Origin.SetRebaseEnabled(true);
	const FVector FirstFocusWorldCm(6500000.0, 2000000.0, 0.0);
	const FVector SecondFocusWorldCm(8500000.0, -1000000.0, 0.0);
	for (const FVector& FocusWorldCm : { FirstFocusWorldCm, SecondFocusWorldCm })
	{
		Focus->SetActorLocation(FocusWorldCm);
		const FVector FocusBeforeRebaseUniM = Origin.ToUniverseM(Focus->GetActorLocation());
		Origin.TickAfterOrbit(DeltaSec);
		TestTrue(TEXT("Rebase recenters focus"), Focus->GetActorLocation().IsNearlyZero(0.01));
		TestTrue(TEXT("Rebase preserves focus universe position"),
			Origin.ToUniverseM(Focus->GetActorLocation()).Equals(FocusBeforeRebaseUniM, 0.01));
	}
	TestEqual(TEXT("Both rebases applied"), Origin.GetRebaseCount(), 2);
	return true;
}

#endif
