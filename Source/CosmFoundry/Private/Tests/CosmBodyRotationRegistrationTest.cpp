// Rotation data reaching the orbit registry (handoff review, 2026-12-15).
//
// S8b added RotationPeriodSec/AxialTiltDeg to FCosmBodySpec/Info, but world
// setup never copied them out of UPlanetDefinition, so the equator-frame option
// and surface co-rotation always saw a static body. This pins the registration
// path and the two consumers.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmBodyFrame.h"
#include "CosmOrbitSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

namespace
{
	UWorld* FindRotationGameWorld()
	{
		if (!GEngine) { return nullptr; }
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::Game && Context.World() && Context.World()->HasBegunPlay())
			{
				return Context.World();
			}
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmBodyRotationRegistrationTest,
	"CosmFoundry.Orbital.RotationRegistration",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCosmBodyRotationRegistrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = FindRotationGameWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("A running game world"), World)
		|| !TestNotNull(TEXT("The orbit subsystem"), Orbit))
	{
		return false;
	}

	TArray<FCosmBodyInfo> Bodies;
	Orbit->GetAllBodies(Bodies);
	int32 Spinning = 0;
	int32 Tilted = 0;
	for (const FCosmBodyInfo& Body : Bodies)
	{
		if (Body.RotationPeriodSec > 0.0) { ++Spinning; }
		if (FMath::Abs(Body.AxialTiltDeg) > 0.0) { ++Tilted; }
	}
	AddInfo(FString::Printf(TEXT("Registered bodies: %d, spinning: %d, tilted: %d"),
		Bodies.Num(), Spinning, Tilted));

	// The home planet ships with a sidereal day and a tilt in the system files,
	// so a world that never copies them would report zero everywhere.
	TestTrue(TEXT("At least one body carries a rotation period"), Spinning > 0);
	TestTrue(TEXT("At least one body carries an axial tilt"), Tilted > 0);

	const FCosmBodyInfo* Home = Bodies.FindByPredicate([](const FCosmBodyInfo& Body)
	{
		return Body.Name == FName(TEXT("Foundry-1"));
	});
	if (TestNotNull(TEXT("The home body is registered"), Home))
	{
		TestTrue(TEXT("The home body has a positive period"), Home->RotationPeriodSec > 0.0);
		const FVector Omega = FCosmBodyFrame::AngularVelocityRadPerSec(
			Home->RotationPeriodSec, Home->AxialTiltDeg);
		AddInfo(FString::Printf(TEXT("Home spin: %.3e rad/s (period %.0f s)"), Omega.Size(), Home->RotationPeriodSec));
		TestTrue(TEXT("The home body produces a non-zero spin"), Omega.Size() > 0.0);
		// A 6 h rock and a 100 d gas giant both land in a plausible band.
		TestTrue(TEXT("The home spin is physically plausible"), Omega.Size() > 1.0e-7 && Omega.Size() < 1.0e-3);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS