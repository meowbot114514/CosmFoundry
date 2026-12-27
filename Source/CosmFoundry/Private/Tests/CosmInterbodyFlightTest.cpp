#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmInterbodyFlight.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmInterbodyPayloadTest, "CosmFoundry.Career.InterbodyPayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmInterbodyPayloadTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AVessel* Ship = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Ship"), Ship)) { return false; }
	auto* Definition = NewObject<UVesselDefinition>(Ship);
	for (int32 I = 0; I < 2; ++I)
	{
		auto* Part = NewObject<UPartDefinition>(Definition);
		Part->bIsCommand = I == 1;
		Part->Tank.CapacityKg = 100.;
		Part->Physics.DryMassKg = 200.;
		auto& Item = Definition->Parts.AddDefaulted_GetRef();
		Item.Stage = I;
		Item.Part = Part;
		Item.RelTransform.SetLocation(FVector(0., 0., 100. * I));
	}
	Ship->ApplyCraftDefinition(Definition);
	Ship->RestorePersistentId(FGuid::NewGuid());
	Ship->RestoreStageFuelState(0, { 45., 60. });
	const double Before = Ship->GetWetMassKg();
	FCosmInterbodyLoad Load;
	Load.FlightId = FGuid::NewGuid();
	Load.From = { 10, 2 };
	Load.FromBody = TEXT("Foundry-1");
	Load.ToBody = TEXT("Dustmoon");
	Load.Design = TEXT("PayloadTest");
	Load.Cargo.Add(TEXT("Metal"), 2.);
	Load.PayloadKg = UCosmInterbodySubsystem::MassKg(Load);
	CosmInterbodyFlight::Record(*Ship, Load);
	TestEqual(TEXT("Freight changes wet mass"), Ship->GetWetMassKg(), Before + 200.);
	Ship->SetPayloadMassKg(0.);
	CosmInterbodyFlight::RestorePayload(*Ship);
	CosmInterbodyFlight::RestorePayload(*Ship);
	TestEqual(TEXT("Restore is idempotent"), Ship->GetWetMassKg(), Before + 200.);
	TestEqual(TEXT("No refuelling on restore"), Ship->GetFuelKg(), 105.);
	Ship->StageVessel();
	TestEqual(TEXT("Cargo follows command section"), Ship->GetWetMassKg(), 460.);
	FString Error;
	TestFalse(TEXT("No delivery without a landing"), CosmInterbodyFlight::CanDeliver(*Ship, Error));
	CosmInterbodyFlight::Abandon(*Ship);
	TestEqual(TEXT("Release removes payload mass only"), Ship->GetWetMassKg(), 260.);
	Load.FlightId = FGuid::NewGuid();
	Load.Crew = Load.Seats = 1;
	Load.PayloadKg = UCosmInterbodySubsystem::MassKg(Load);
	CosmInterbodyFlight::Record(*Ship, Load);
	TestEqual(TEXT("Crew counted once with cargo"), Ship->GetWetMassKg(), 550.);
	CosmInterbodyFlight::Abandon(*Ship, 1);
	TestEqual(TEXT("Crew remains on board"), Ship->GetWetMassKg(), 350.);
	CosmInterbodyFlight::RestorePayload(*Ship, 1);
	TestEqual(TEXT("Crew remains after restore"), Ship->GetWetMassKg(), 350.);
	TestFalse(TEXT("Release clears the manifest"), CosmInterbodyFlight::HasLoad(*Ship));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmInterbodyWindowTest, "CosmFoundry.Career.InterbodyWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmInterbodyWindowTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	TestTrue(TEXT("Window bound before any ship exists"), World->GetSubsystem<UCosmInterbodySubsystem>()->Window.IsBound());
	auto* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	FCosmBodySpec Star;
	Star.BodyName = TEXT("TestStar");
	Star.GM = 3.75e16;
	FCosmBodySpec Planet;
	Planet.Parent = Orbit->RegisterBody(Star);
	Planet.GM = 1.e12;
	Planet.bHasSurface = true;
	Planet.SurfaceRadiusM = 5.e5;
	Planet.BodyName = TEXT("Inner");
	Planet.Elements.Eccentricity = 0.;
	const double R1 = 6.e9, R2 = 1.e10;
	const double TransferAxis = 0.5 * (R1 + R2);
	const double Transit = UE_DOUBLE_PI * FMath::Sqrt(FMath::Cube(TransferAxis) / Star.GM);
	const double N1 = FMath::Sqrt(Star.GM / FMath::Cube(R1));
	const double N2 = FMath::Sqrt(Star.GM / FMath::Cube(R2));
	Planet.Elements.SemiMajorAxisM = R1;
	Orbit->RegisterBody(Planet);
	Planet.BodyName = TEXT("Outer");
	Planet.Elements.SemiMajorAxisM = R2;
	// Offset the Hohmann geometry slightly to avoid the singular, collinear case.
	Planet.Elements.MeanAnomalyAtEpoch = UE_DOUBLE_PI - N2 * Transit - 0.04;
	Orbit->RegisterBody(Planet);
	Orbit->UpdatePositionsNow();
	FCosmInterbodyRoute Route;
	Route.Proof.FromBody = TEXT("Inner");
	Route.Proof.ToBody = TEXT("Outer");
	Route.DurationSec = Transit;
	Route.bInterplanetary = true;
	double Duration = 0., Next = 0.;
	TestTrue(TEXT("Direct sibling transfer at the proven epoch"),
		CosmInterbodyFlight::ResolveWindow(*Orbit, Route, 0., Duration, Next));
	TestTrue(TEXT("Travel time is solved"), Duration > 0.);
	const double Missed = UE_DOUBLE_PI / (N1 - N2);
	TestFalse(TEXT("Opposite phase cannot reuse an old flight time"),
		CosmInterbodyFlight::ResolveWindow(*Orbit, Route, Missed, Duration, Next));
	TestTrue(TEXT("Queue for a later opportunity"), Next > Missed);
	return true;
}
#endif
