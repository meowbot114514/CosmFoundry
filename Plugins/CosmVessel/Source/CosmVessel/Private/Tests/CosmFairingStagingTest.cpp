// Fairing kit jettison, petal counts, legacy shroud compatibility and rails
// staging. The legacy fairing catalog IDs are interface rings; Barrel/Nose
// sections stacked above them release as N petals each while the ring stays.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Components/StaticMeshComponent.h"
#include "CosmDebris.h"
#include "CosmFairing.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "CosmVesselVisuals.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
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

	FCosmVesselPartInstance& AddInstance(
		UVesselDefinition* Craft, UPartDefinition* Part, int32 Stage, const FVector& OffsetM,
		const FVector& ScaleM, const FCosmFairingConfig& Fairing = FCosmFairingConfig())
	{
		FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(FQuat::Identity, OffsetM * 100.0, ScaleM);
		Instance.Fairing = Fairing;
		return Instance;
	}

	FCosmFairingConfig ConfiguredPetals(int32 Petals)
	{
		FCosmFairingConfig Config;
		Config.Version = 1;
		Config.Petals = Petals;
		Config.bLegacyShroud = false;
		return Config;
	}

	/** Tank + 2.5 m interface ring + one barrel + one nose cone + payload. */
	UVesselDefinition* MakeStackedFairingCraft(
		AVessel* Owner, int32 Petals, double& OutSectionMassKg, UPartDefinition*& OutRing)
	{
		UVesselDefinition* Craft = NewObject<UVesselDefinition>(Owner);
		UPartDefinition* Tank = MakePart(Craft, TEXT("tank"), 500.0);
		Tank->Tank.CapacityKg = 1000.0;
		UPartDefinition* Payload = MakePart(Craft, TEXT("payload"), 300.0);
		OutRing = CosmPartCatalog::CreatePart(Craft, TEXT("fairing_m"));
		UPartDefinition* Barrel = CosmPartCatalog::CreatePart(Craft, TEXT("cfp-000043"));
		UPartDefinition* Nose = CosmPartCatalog::CreatePart(Craft, TEXT("cfp-000046"));
		if (!OutRing || !Barrel || !Nose)
		{
			return nullptr;
		}
		const FCosmFairingConfig Config = ConfiguredPetals(Petals);
		AddInstance(Craft, Tank, 0, FVector(0.0, 0.0, 0.0), Tank->GetVisualScaleM());
		AddInstance(Craft, Payload, 0, FVector(0.0, 0.0, 2.0), Payload->GetVisualScaleM());
		AddInstance(Craft, OutRing, 0, FVector(0.0, 0.0, 3.1), OutRing->GetVisualScaleM(), Config);
		AddInstance(Craft, Barrel, 0, FVector(0.0, 0.0, 3.775), Barrel->GetVisualScaleM(), Config);
		AddInstance(Craft, Nose, 0, FVector(0.0, 0.0, 5.375), Nose->GetVisualScaleM(), Config);
		OutSectionMassKg = Barrel->Physics.DryMassKg + Nose->Physics.DryMassKg;
		return Craft;
	}

	int32 CountDebris(UWorld* World)
	{
		int32 Count = 0;
		for (TActorIterator<ACosmDebris> It(World); It; ++It) { ++Count; }
		return Count;
	}

	double SumDebrisMass(UWorld* World)
	{
		double Mass = 0.0;
		for (TActorIterator<ACosmDebris> It(World); It; ++It) { Mass += It->GetMassKg(); }
		return Mass;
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
	double SectionMassKg = 0.0;
	UPartDefinition* Ring = nullptr;
	UVesselDefinition* Craft = MakeStackedFairingCraft(Vessel, 3, SectionMassKg, Ring);
	if (!TestNotNull(TEXT("Fairing kit stack"), Craft))
	{
		return false;
	}
	Vessel->ApplyCraftDefinition(Craft);

	TestTrue(TEXT("The stacked fairing reports a shroud"), Vessel->HasFairing());
	const int32 PartsBefore = Vessel->Stats.PartCount;
	const double MassBefore = Vessel->GetWetMassKg();
	const int32 DebrisBefore = CountDebris(World);

	TestTrue(TEXT("The fairing can be jettisoned"), Vessel->JettisonFairings());
	TestFalse(TEXT("No shroud section remains"), Vessel->HasFairing());
	TestEqual(TEXT("Only the barrel and nose sections left the vessel"),
		Vessel->Stats.PartCount, PartsBefore - 2);
	TestTrue(TEXT("Section mass left with the petals"),
		FMath::IsNearlyEqual(MassBefore - Vessel->GetWetMassKg(), SectionMassKg, 0.01));
	TestEqual(TEXT("Two sections x three petals became six pieces"),
		CountDebris(World) - DebrisBefore, 6);
	TestTrue(TEXT("Petal debris masses add up to the two sections"),
		FMath::IsNearlyEqual(SumDebrisMass(World), SectionMassKg, 0.05));

	// The legacy ID is the interface ring and stays on the craft.
	const UVesselDefinition* Survivor = Vessel->GetVesselDefinition();
	int32 RingsLeft = 0;
	for (const FCosmVesselPartInstance& Instance : Survivor->Parts)
	{
		if (Instance.Part && Instance.Part->PartId == FName(TEXT("fairing_m"))) { ++RingsLeft; }
		TestFalse(TEXT("Removed sections are gone from the definition"),
			Instance.Part && (Instance.Part->PartId == FName(TEXT("cfp-000043"))
				|| Instance.Part->PartId == FName(TEXT("cfp-000046"))));
	}
	TestEqual(TEXT("The interface ring stays after jettison"), RingsLeft, 1);
	TestFalse(TEXT("A second jettison is a no-op"), Vessel->JettisonFairings());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVesselFairingPetalCountsTest,
	"CosmFoundry.Part.FairingPetalCounts",
	FairingFlags)

bool FCosmVesselFairingPetalCountsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	for (const int32 Petals : CosmFairing::SupportedPetalCounts())
	{
		AVessel* Vessel = World->SpawnActor<AVessel>();
		if (!TestNotNull(*FString::Printf(TEXT("Vessel %d petals"), Petals), Vessel))
		{
			return false;
		}
		double SectionMassKg = 0.0;
		UPartDefinition* Ring = nullptr;
		UVesselDefinition* Craft = MakeStackedFairingCraft(Vessel, Petals, SectionMassKg, Ring);
		if (!TestNotNull(*FString::Printf(TEXT("Craft %d petals"), Petals), Craft))
		{
			return false;
		}
		Vessel->ApplyCraftDefinition(Craft);
		const int32 PartsBefore = Vessel->Stats.PartCount;
		const double MassBefore = Vessel->GetWetMassKg();
		const int32 DebrisBefore = CountDebris(World);
		if (!TestTrue(*FString::Printf(TEXT("Jettison with %d petals"), Petals),
			Vessel->JettisonFairings()))
		{
			return false;
		}
		TestEqual(*FString::Printf(TEXT("%d petals: debris count"), Petals),
			CountDebris(World) - DebrisBefore, 2 * Petals);
		TestEqual(*FString::Printf(TEXT("%d petals: ring stays"), Petals),
			Vessel->Stats.PartCount, PartsBefore - 2);
		TestFalse(*FString::Printf(TEXT("%d petals: fairing consumed"), Petals),
			Vessel->HasFairing());
		TestTrue(*FString::Printf(TEXT("%d petals: section mass conserved"), Petals),
			FMath::IsNearlyEqual(MassBefore - Vessel->GetWetMassKg(), SectionMassKg, 0.01));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVesselLegacyFairingTest,
	"CosmFoundry.Part.LegacyFairingDefault",
	FairingFlags)

bool FCosmVesselLegacyFairingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// A ring without stored fairing config (old craft/save) still behaves as the
	// old 2.5 x 3.4 m fairing until its default shroud is jettisoned.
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
	UPartDefinition* Ring = CosmPartCatalog::CreatePart(Craft, TEXT("fairing_m"));
	if (!TestNotNull(TEXT("Legacy fairing ring"), Ring))
	{
		return false;
	}
	AddInstance(Craft, Tank, 0, FVector(0.0, 0.0, 0.0), Tank->GetVisualScaleM());
	// Old records scaled the fairing part to the whole 3.4 m shroud.
	AddInstance(Craft, Ring, 0, FVector(0.0, 0.0, 3.0), FVector(2.5, 2.5, 3.4));
	Vessel->ApplyCraftDefinition(Craft);

	TestTrue(TEXT("A legacy ring hides the default shroud"), Vessel->HasFairing());
	const int32 PartsBefore = Vessel->Stats.PartCount;
	const int32 DebrisBefore = CountDebris(World);
	const double ExpectedShroudMass =
		CosmFairing::LegacyShroudMassKg(*Ring) - Ring->Physics.DryMassKg;

	TestTrue(TEXT("Legacy default shroud can be jettisoned"), Vessel->JettisonFairings());
	TestFalse(TEXT("Legacy shroud is consumed"), Vessel->HasFairing());
	TestEqual(TEXT("The interface ring remains after the legacy shroud"),
		Vessel->Stats.PartCount, PartsBefore);
	TestEqual(TEXT("Legacy 2 petals x (barrel + nose) = 4 pieces"),
		CountDebris(World) - DebrisBefore, 4);
	TestTrue(TEXT("Legacy shroud debris mass matches the old fairing mass minus the ring"),
		FMath::IsNearlyEqual(SumDebrisMass(World), ExpectedShroudMass, 0.05));
	TestFalse(TEXT("A second legacy jettison is a no-op"), Vessel->JettisonFairings());

	// Old transform migration: old full-height scale shrinks to the ring while
	// keeping the original bottom plane.
	FTransform LegacyTransform(FQuat::Identity, FVector(0.0, 0.0, 300.0), FVector(2.5, 2.5, 3.4));
	FCosmFairingConfig Migrated;
	CosmFairing::MigrateLegacyRing(Migrated, *Ring, LegacyTransform);
	TestTrue(TEXT("Migration marks the legacy shroud"), Migrated.Version == 1 && Migrated.bLegacyShroud);
	TestEqual(TEXT("Migration normalises petals"), Migrated.Petals, 2);
	TestTrue(TEXT("Migration shrinks the anchor to the ring height"),
		LegacyTransform.GetScale3D().Equals(FVector(2.5, 2.5, 0.20), 0.001));
	TestTrue(TEXT("Migration keeps the old bottom plane at z = 1.30 m"),
		FMath::IsNearlyEqual(LegacyTransform.GetLocation().Z, 140.0, 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVesselFairingMeshTest,
	"CosmFoundry.Part.FairingMeshGeneration",
	FairingFlags)

bool FCosmVesselFairingMeshTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UStaticMesh* RingMesh = CosmVesselVisuals::GetFairingRingMesh();
	if (!TestNotNull(TEXT("Interface ring mesh builds at runtime"), RingMesh))
	{
		return false;
	}
	const FBoxSphereBounds RingBounds = RingMesh->GetBounds();
	TestTrue(TEXT("Ring mesh has the 1 m unit envelope"),
		FMath::IsNearlyEqual(RingBounds.BoxExtent.Z, 50.0, 0.5)
		&& RingBounds.BoxExtent.X > 48.0 && RingBounds.BoxExtent.Y > 48.0);

	UStaticMesh* Barrel2 = CosmVesselVisuals::GetFairingSectionMesh(ECosmFairingPartRole::Barrel, 2);
	UStaticMesh* Barrel3 = CosmVesselVisuals::GetFairingSectionMesh(ECosmFairingPartRole::Barrel, 3);
	UStaticMesh* Nose6 = CosmVesselVisuals::GetFairingSectionMesh(ECosmFairingPartRole::Nose, 6);
	UStaticMesh* Barrel4Petal = CosmVesselVisuals::GetFairingPetalMesh(ECosmFairingPartRole::Barrel, 4);
	if (!TestNotNull(TEXT("2-petal barrel mesh"), Barrel2)
		|| !TestNotNull(TEXT("3-petal barrel mesh"), Barrel3)
		|| !TestNotNull(TEXT("6-petal nose mesh"), Nose6)
		|| !TestNotNull(TEXT("4-petal single petal mesh"), Barrel4Petal))
	{
		return false;
	}
	TestTrue(TEXT("Different petal counts use distinct meshes"), Barrel2 != Barrel3);
	TestTrue(TEXT("Same petal count reuses the cached mesh"),
		Barrel2 == CosmVesselVisuals::GetFairingSectionMesh(ECosmFairingPartRole::Barrel, 2));
	const FBoxSphereBounds BarrelBounds = Barrel2->GetBounds();
	TestTrue(TEXT("Barrel section covers the unit diameter and height"),
		BarrelBounds.BoxExtent.X > 48.0 && BarrelBounds.BoxExtent.Y > 45.0
		&& FMath::IsNearlyEqual(BarrelBounds.BoxExtent.Z, 50.0, 0.5));
	const FBoxSphereBounds NoseBounds = Nose6->GetBounds();
	TestTrue(TEXT("Nose section keeps the unit height with a tapered top"),
		FMath::IsNearlyEqual(NoseBounds.BoxExtent.Z, 50.0, 0.5)
		&& NoseBounds.BoxExtent.X > 45.0);
	const FBoxSphereBounds PetalBounds = Barrel4Petal->GetBounds();
	TestTrue(TEXT("Single petal is a quarter-height wedge, narrower than the full section"),
		FMath::IsNearlyEqual(PetalBounds.BoxExtent.Z, 50.0, 0.5)
		&& PetalBounds.BoxExtent.Y < BarrelBounds.BoxExtent.Y - 5.0);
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
