// Fairing jettison and rails staging (handoff backlog, 2026-12-15).
//
// Two gaps from S4:
//   * the payload fairing was only released by staging, so a payload could not
//     be uncovered without dropping a stage;
//   * staging was never exercised while the vessel was on rails, which is the
//     normal state after a transfer burn.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Components/StaticMeshComponent.h"
#include "CosmDebris.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"

namespace
{
	constexpr EAutomationTestFlags FairingFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	UPartDefinition* MakePart(UVesselDefinition* Owner, const TCHAR* Id, double MassKg)
	{
		UPartDefinition* Part = NewObject<UPartDefinition>(Owner);
		Part->PartId = Id;
		Part->DisplayName = FText::FromName(FName(Id));
		Part->Physics.DryMassKg = MassKg;
		Part->Physics.SizeM = FVector(1.25, 1.25, 2.0);
		Part->Visual.MeshScaleM = Part->Physics.SizeM;
		Part->bConfigMigrated = true;
		return Part;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVesselFairingTest,
	"CosmFoundry.Part.FairingJettison",
	FairingFlags)

bool FCosmVesselFairingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	AVessel* Vessel = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Vessel"), Vessel))
	{
		return false;
	}
	UVesselDefinition* Craft = NewObject<UVesselDefinition>(Vessel);
	UPartDefinition* Tank = MakePart(Craft, TEXT("tank"), 500.0);
	Tank->Tank.CapacityKg = 1000.0;
	UPartDefinition* Fairing = MakePart(Craft, TEXT("fairing_test"), 120.0);
	Fairing->bFairing = true;
	UPartDefinition* Payload = MakePart(Craft, TEXT("payload"), 300.0);
	auto Add = [Craft](UPartDefinition* Part, int32 Stage, const FVector& OffsetM)
	{
		FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(FQuat::Identity, OffsetM * 100.0, Part->GetVisualScaleM());
	};
	Add(Tank, 0, FVector::ZeroVector);
	Add(Fairing, 0, FVector(0.0, 0.0, 2.0));
	Add(Payload, 0, FVector(0.0, 0.0, 2.0));
	Vessel->ApplyCraftDefinition(Craft);

	TestTrue(TEXT("The vessel reports a fairing"), Vessel->HasFairing());
	const int32 PartsBefore = Vessel->Stats.PartCount;
	const double MassBefore = Vessel->GetWetMassKg();

	TestTrue(TEXT("The fairing can be jettisoned"), Vessel->JettisonFairings());
	TestFalse(TEXT("No fairing remains"), Vessel->HasFairing());
	TestEqual(TEXT("Only the fairing left the vessel"), Vessel->Stats.PartCount, PartsBefore - 1);
	TestTrue(TEXT("The fairing mass left with it"),
		FMath::IsNearlyEqual(MassBefore - Vessel->GetWetMassKg(), 120.0, 1.0));

	int32 DebrisCount = 0;
	for (TActorIterator<ACosmDebris> It(World); It; ++It)
	{
		++DebrisCount;
	}
	TestEqual(TEXT("One shroud piece became debris"), DebrisCount, 1);
	TestFalse(TEXT("A second jettison is a no-op"), Vessel->JettisonFairings());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVesselRailsStagingTest,
	"CosmFoundry.Part.RailsStaging",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCosmVesselRailsStagingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Rails need a planet with GM, so this runs in the game world (-Game) rather
	// than a bare automation world.
	UWorld* World = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType == EWorldType::Game && Context.World() && Context.World()->HasBegunPlay())
		{
			World = Context.World();
			break;
		}
	}
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	TArray<FCosmBodyInfo> Bodies;
	if (Orbit) { Orbit->GetAllBodies(Bodies); }
	const FCosmBodyInfo* Home = Bodies.FindByPredicate([](const FCosmBodyInfo& Body)
	{
		return Body.Name == FName(TEXT("Foundry-1")) && Body.GM > 0.0 && Body.SurfaceRadiusM > 0.0;
	});
	if (!TestNotNull(TEXT("A game world with the home body"), World)
		|| !TestTrue(TEXT("The home body is registered"), Home != nullptr))
	{
		return false;
	}

	AVessel* Parent = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Parent"), Parent))
	{
		return false;
	}
	UVesselDefinition* Craft = NewObject<UVesselDefinition>(Parent);
	UPartDefinition* Lower = MakePart(Craft, TEXT("lower"), 800.0);
	Lower->Tank.CapacityKg = 2000.0;
	UPartDefinition* Ring = MakePart(Craft, TEXT("ring"), 60.0);
	Ring->bDecoupler = true;
	UPartDefinition* Upper = MakePart(Craft, TEXT("upper"), 400.0);
	Upper->Tank.CapacityKg = 500.0;
	auto Add = [Craft](UPartDefinition* Part, int32 Stage, const FVector& OffsetM)
	{
		FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(FQuat::Identity, OffsetM * 100.0, Part->GetVisualScaleM());
	};
	Add(Lower, 0, FVector(0.0, 0.0, 0.0));
	Add(Ring, 0, FVector(0.0, 0.0, 1.5));
	Add(Upper, 1, FVector(0.0, 0.0, 3.0));
	Parent->ApplyCraftDefinition(Craft);
	Parent->RestoreStageFuelState(0, {1500.0, 400.0});

	// Put the vessel on rails before staging: this is the state after a burn.
	const double OrbitRadiusM = Home->SurfaceRadiusM + 300000.0;
	const FVector RailPosM = Home->UniPosM + FVector(OrbitRadiusM, 0.0, 0.0);
	const FVector RailVelMps(0.0, FMath::Sqrt(Home->GM / OrbitRadiusM), 0.0);
	const bool bRails = Parent->ForceRailsState(RailPosM, RailVelMps);
	if (!TestTrue(TEXT("The vessel enters a rails state"), bRails))
	{
		return false;
	}
	TestTrue(TEXT("The vessel reports rails"), Parent->IsOnRails());
	const double FuelBefore = Parent->GetWetMassKg();

	// The game world already hosts demo vessels, so identify the release by
	// taking the set before staging and finding the newcomer.
	TSet<AVessel*> Before;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		Before.Add(*It);
	}
	Parent->StageVessel();

	AVessel* Child = nullptr;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (!Before.Contains(*It))
		{
			Child = *It;
			break;
		}
	}
	if (!TestNotNull(TEXT("Staging on rails releases a child"), Child))
	{
		return false;
	}
	AddInfo(FString::Printf(TEXT("Rails staging: parent %.1f kg, child %.1f kg, total %.1f kg"),
		Parent->GetWetMassKg(), Child->GetWetMassKg(),
		Parent->GetWetMassKg() + Child->GetWetMassKg()));
	TestTrue(TEXT("Mass is conserved when staging on rails"),
		FMath::IsNearlyEqual(Parent->GetWetMassKg() + Child->GetWetMassKg(), FuelBefore, 1.0e-6));
	TestEqual(TEXT("The child carries the released stage"), Child->Stats.PartCount, 2);
	TestTrue(TEXT("The parent keeps a finite rails velocity"),
		!Parent->GetUniverseVelMps().ContainsNaN());
	TestTrue(TEXT("The child inherits a sane velocity"),
		!Child->GetUniverseVelMps().ContainsNaN());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS