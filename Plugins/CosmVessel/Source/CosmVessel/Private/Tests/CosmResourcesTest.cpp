// Generic resource containers (handoff 2026-12-13, S7a).
//
// Fuel and electrical charge still live in their existing fields, but every
// transfer now goes through the shared container math. These tests pin the
// registry, the clamp/conservation rules, equivalence with the historical
// transfer formula, and the vessel snapshot the HUD and diagnostics will read.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmResources.h"
#include "CosmVesselActor.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselSystems.h"
#include "CosmVesselTypes.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

namespace
{
	constexpr EAutomationTestFlags ResourceTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** The pre-container transfer formula, kept as the reference. */
	double ReferenceTransfer(double From, double To, double Capacity, double Requested, double& OutFrom, double& OutTo)
	{
		OutFrom = From;
		OutTo = To;
		if (!FMath::IsFinite(From) || !FMath::IsFinite(To) || !FMath::IsFinite(Capacity)
			|| !FMath::IsFinite(Requested) || Requested <= 0.0 || From <= 0.0 || To < 0.0 || To >= Capacity)
		{
			return 0.0;
		}
		const double Moved = FMath::Min3(From, Capacity - To, Requested);
		OutFrom = From - Moved;
		OutTo = To + Moved;
		return Moved;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmResourceContainerTest,
	"CosmFoundry.Vessel.ResourceContainer",
	ResourceTestFlags)

bool FCosmResourceContainerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Registry defaults.
	TestTrue(TEXT("LFO is a built-in mass resource"),
		CosmResources::FindType(CosmResources::LFO()) != nullptr
		&& CosmResources::FindType(CosmResources::LFO())->Unit == ECosmResourceUnit::Kilogram);
	TestTrue(TEXT("EC is a built-in charge resource"),
		CosmResources::FindType(CosmResources::EC()) != nullptr
		&& CosmResources::FindType(CosmResources::EC())->Unit == ECosmResourceUnit::ElectricCharge);
	TestTrue(TEXT("Unknown resources resolve to null"),
		CosmResources::FindType(TEXT("NOPE")) == nullptr);
	FCosmResourceType Custom;
	Custom.Id = TEXT("ORE");
	Custom.DisplayName = FText::FromString(TEXT("Ore"));
	TestTrue(TEXT("A new resource can be registered"), CosmResources::RegisterType(Custom));
	TestFalse(TEXT("Duplicate registration is rejected"), CosmResources::RegisterType(Custom));

	// Container clamping.
	FCosmResourceContainer Tank = CosmResources::MakeContainer(CosmResources::LFO(), 100.0, 25.0);
	AddInfo(FString::Printf(TEXT("Tank starts at %.1f / %.1f"), Tank.Amount, Tank.Capacity));
	TestTrue(TEXT("Add respects the free space"), FMath::IsNearlyEqual(Tank.Add(30.0), 30.0));
	TestTrue(TEXT("Add clamps at capacity"), FMath::IsNearlyEqual(Tank.Add(100.0), 45.0)
		&& Tank.IsFull());
	TestTrue(TEXT("Remove respects the stored amount"), FMath::IsNearlyEqual(Tank.Remove(60.0), 60.0));
	TestTrue(TEXT("Remove clamps at empty"), FMath::IsNearlyEqual(Tank.Remove(1000.0), 40.0)
		&& Tank.IsEmpty());
	TestTrue(TEXT("Negative amounts are ignored"),
		FMath::IsNearlyZero(Tank.Add(-5.0)) && FMath::IsNearlyZero(Tank.Remove(-5.0)));

	// Container-to-container transfer conserves the total.
	FCosmResourceContainer Donor = CosmResources::MakeContainer(CosmResources::LFO(), 500.0, 420.0);
	FCosmResourceContainer Receiver = CosmResources::MakeContainer(CosmResources::LFO(), 300.0, 250.0);
	const double Before = Donor.Amount + Receiver.Amount;
	const double Moved = Donor.TransferTo(Receiver, 200.0);
	AddInfo(FString::Printf(TEXT("Transfer moved %.1f, donor %.1f, receiver %.1f"), Moved, Donor.Amount, Receiver.Amount));
	TestTrue(TEXT("The receiver capacity limits the transfer"), FMath::IsNearlyEqual(Moved, 50.0));
	TestTrue(TEXT("Container transfer conserves the total"),
		FMath::IsNearlyEqual(Donor.Amount + Receiver.Amount, Before));
	FCosmResourceContainer Other = CosmResources::MakeContainer(CosmResources::EC(), 100.0, 0.0);
	TestTrue(TEXT("A typed transfer refuses a mismatched receiver"),
		FMath::IsNearlyZero(Donor.TransferTo(Other, 10.0)));
	TestTrue(TEXT("A self transfer moves nothing"), FMath::IsNearlyZero(Donor.TransferTo(Donor, 10.0)));

	// Equivalence with the historical formula over a table of cases.
	struct FCase { double From; double To; double Capacity; double Requested; };
	const FCase Cases[] = {
		{100.0, 0.0, 100.0, 40.0},
		{100.0, 80.0, 100.0, 40.0},
		{10.0, 0.0, 100.0, 40.0},
		{100.0, 100.0, 100.0, 5.0},
		{0.0, 10.0, 100.0, 5.0},
		{100.0, 0.0, 100.0, 0.0},
		{100.0, 0.0, 100.0, -3.0},
		{100.0, -1.0, 100.0, 5.0},
		{250000.0, 1234.5, 900000.0, 60000.0}
	};
	for (const FCase& Case : Cases)
	{
		double RefFrom = 0.0;
		double RefTo = 0.0;
		const double RefMoved = ReferenceTransfer(Case.From, Case.To, Case.Capacity, Case.Requested, RefFrom, RefTo);
		double NewFrom = 0.0;
		double NewTo = 0.0;
		const double NewMoved = CosmResources::TransferAmount(
			Case.From, Case.To, Case.Capacity, Case.Requested, NewFrom, NewTo);
		const bool bSame = FMath::IsNearlyEqual(RefMoved, NewMoved)
			&& FMath::IsNearlyEqual(RefFrom, NewFrom) && FMath::IsNearlyEqual(RefTo, NewTo);
		TestTrue(*FString::Printf(TEXT("Transfer case %.0f -> %.0f @ %.0f (%.0f) matches"),
			Case.From, Case.To, Case.Capacity, Case.Requested), bSame);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmResourceSnapshotTest,
	"CosmFoundry.Vessel.ResourceSnapshot",
	ResourceTestFlags)

bool FCosmResourceSnapshotTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	AVessel* Vessel = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Resource vessel"), Vessel))
	{
		return false;
	}
	UVesselDefinition* Craft = NewObject<UVesselDefinition>(Vessel);
	auto Add = [Craft](const TCHAR* Id, int32 Stage)
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Craft, FName(Id));
		if (!Part)
		{
			return false;
		}
		FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(FQuat::Identity, FVector::ZeroVector, Part->GetVisualScaleM());
		return true;
	};
	bool bBuilt = Add(TEXT("tank_m_short"), 0);
	bBuilt &= Add(TEXT("engine_terrier"), 0);
	bBuilt &= Add(TEXT("decoupler_m"), 0);
	bBuilt &= Add(TEXT("tank_s_short"), 1);
	bBuilt &= Add(TEXT("battery_s"), 1);
	bBuilt &= Add(TEXT("solar_s"), 1);
	bBuilt &= Add(TEXT("pod_mk1"), 1);
	if (!TestTrue(TEXT("The resource fixture builds"), bBuilt))
	{
		return false;
	}
	Vessel->ApplyCraftDefinition(Craft);
	Vessel->RestoreStageFuelState(0, {4000.0, 1200.0});

	TArray<FCosmResourceContainer> Containers;
	Vessel->GetResourceContainers(Containers);
	AddInfo(FString::Printf(TEXT("Snapshot: %d containers, EC %.1f / %.1f"),
		Containers.Num(), Vessel->GetChargeEC(), Vessel->GetChargeCapacityEC()));
	TestEqual(TEXT("Two active stages plus the bus appear in the snapshot"), Containers.Num(), 3);

	if (Containers.Num() == 3)
	{
		TestTrue(TEXT("The first LFO container holds the stage-0 fuel"),
			Containers[0].TypeId == CosmResources::LFO()
			&& FMath::IsNearlyEqual(Containers[0].Amount, 4000.0)
			&& FMath::IsNearlyEqual(Containers[0].Capacity, 13695.0));
		TestTrue(TEXT("The second LFO container holds the stage-1 fuel"),
			Containers[1].TypeId == CosmResources::LFO()
			&& FMath::IsNearlyEqual(Containers[1].Amount, 1200.0)
			&& FMath::IsNearlyEqual(Containers[1].Capacity, 2054.0));
		TestTrue(TEXT("The EC container mirrors the electrical bus"),
			Containers[2].TypeId == CosmResources::EC()
			&& FMath::IsNearlyEqual(Containers[2].Amount, Vessel->GetChargeEC())
			&& FMath::IsNearlyEqual(Containers[2].Capacity, Vessel->GetChargeCapacityEC()));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS