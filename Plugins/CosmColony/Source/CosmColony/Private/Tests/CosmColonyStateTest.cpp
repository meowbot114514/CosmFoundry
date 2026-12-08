#include "CosmColonySubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmColonyTypes.h"
#include "CosmBuildManager.h"
#include "CosmColonyState.h"
#include "CosmHexGrid.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "CosmTileRuleset.h"
#include "CosmTileRulesetRegistry.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
	ACosmPlanetActor* SpawnTestPlanet(
		UWorld& World, UPlanetDefinition*& OutDefinition, FName RulesetId = NAME_None)
	{
		UPlanetDefinition* Definition = NewObject<UPlanetDefinition>(&World);
		Definition->DisplayName = FText::FromString(TEXT("ColonyTest"));
		Definition->RadiusMeters = 2000000.0;
		Definition->SeaLevelMeters = 0.0;
		Definition->bHasOcean = false;
		Definition->BaseTemperatureC = 18.0;
		Definition->ColonyTileSpanM = 38000.0;
		if (!RulesetId.IsNone())
		{
			Definition->ColonyRulesetId = RulesetId;
		}

		UBiomeDefinition* Biome = NewObject<UBiomeDefinition>(Definition);
		Biome->BiomeId = TEXT("test_biome");
		Biome->ClimateWindow.TempMinC = -1000.0;
		Biome->ClimateWindow.TempMaxC = 1000.0;
		Biome->ClimateWindow.MoistureMin = 0.0;
		Biome->ClimateWindow.MoistureMax = 1.0;
		Biome->ClimateWindow.AltitudeMinM = -1.0e7;
		Biome->ClimateWindow.AltitudeMaxM = 1.0e7;
		Definition->Biomes.Add(Biome);

		ACosmPlanetActor* Planet = World.SpawnActor<ACosmPlanetActor>();
		if (Planet)
		{
			Planet->FarShell = nullptr;
			Planet->InitWithDefinition(Definition);
			if (UCosmColonySubsystem* Colony = World.GetSubsystem<UCosmColonySubsystem>())
			{
				Colony->RegisterPlanet(*Planet);
			}
		}
		OutDefinition = Definition;
		return Planet;
	}

	UBuildingDefinition* MakeTestBuilding(
		UObject* Outer, bool bFoundsColony, double AreaM2)
	{
		UBuildingDefinition* Definition = NewObject<UBuildingDefinition>(Outer);
		Definition->BuildingId = bFoundsColony ? TEXT("test_core") : TEXT("test_building");
		Definition->FootprintM = FVector(10.0, 10.0, 6.0);
		Definition->AreaM2 = AreaM2;
		Definition->bFoundsColony = bFoundsColony;
		Definition->bRequiresLand = false;
		Definition->MaxSlopeDeg = 90.0;
		Definition->MinSpacingM = 0.0;
		return Definition;
	}

	int32 FindNeighborNot(
		const UCosmHexGrid& Grid, int32 CellIndex, int32 Excluded)
	{
		for (int32 Slot = 0; Slot < Grid.GetNeighborCount(CellIndex); ++Slot)
		{
			const int32 Neighbor = Grid.GetNeighbor(CellIndex, Slot);
			if (Neighbor != Excluded)
			{
				return Neighbor;
			}
		}
		return INDEX_NONE;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyFoundAndClaimTest,
	"CosmFoundry.Colony.FoundAndClaim",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyFoundAndClaimTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTestPlanet(*World, Definition);
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	UCosmHexGrid* Grid = Colony ? Colony->GetGrid(Planet) : nullptr;
	if (!TestNotNull(TEXT("Planet"), Planet) || !TestNotNull(TEXT("Colony subsystem"), Colony)
		|| !TestNotNull(TEXT("Grid"), Grid))
	{
		return false;
	}

	FName ColonyId;
	FString Error;
	TestTrue(TEXT("Found a colony"),
		Colony->FoundColony(Planet, 0, FGuid::NewGuid(), ColonyId, Error));
	FName DuplicateColonyId;
	TestFalse(TEXT("Second founding on the same district fails"),
		Colony->FoundColony(Planet, 0, FGuid::NewGuid(), DuplicateColonyId, Error));

	const int32 Neighbor = Grid->GetNeighbor(0, 0);
	TestTrue(TEXT("Claim an adjacent district"),
		Colony->ClaimTile(Planet, Neighbor, ColonyId, Error));
	TestFalse(TEXT("Claiming the same district twice fails"),
		Colony->ClaimTile(Planet, Neighbor, ColonyId, Error));

	const int32 FarCell = 10000;
	bool bFarIsNeighbor = false;
	for (int32 Slot = 0; Slot < Grid->GetNeighborCount(0); ++Slot)
	{
		bFarIsNeighbor |= Grid->GetNeighbor(0, Slot) == FarCell;
	}
	if (!bFarIsNeighbor)
	{
		TestFalse(TEXT("Claim requires adjacency"),
			Colony->ClaimTile(Planet, FarCell, ColonyId, Error));
	}

	const FCosmTileState* Tile = Colony->GetTileState(Planet, Neighbor);
	TestNotNull(TEXT("Neighbor has tile state"), Tile);
	TestTrue(TEXT("Neighbor belongs to the colony"),
		Tile && Tile->ColonyId == ColonyId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyRouteTest,
	"CosmFoundry.Colony.Route.Connectivity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyRouteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTestPlanet(*World, Definition);
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	UCosmHexGrid* Grid = Colony ? Colony->GetGrid(Planet) : nullptr;
	if (!TestNotNull(TEXT("Planet"), Planet) || !TestNotNull(TEXT("Colony subsystem"), Colony)
		|| !TestNotNull(TEXT("Grid"), Grid))
	{
		return false;
	}

	FName ColonyA;
	FName ColonyB;
	FString Error;
	TestTrue(TEXT("Found colony A"),
		Colony->FoundColony(Planet, 0, FGuid::NewGuid(), ColonyA, Error));
	const int32 Middle = Grid->GetNeighbor(0, 0);
	const int32 End = FindNeighborNot(*Grid, Middle, 0);
	if (!TestTrue(TEXT("Middle and end districts exist"), End != INDEX_NONE))
	{
		return false;
	}
	TestTrue(TEXT("Found colony B"),
		Colony->FoundColony(Planet, End, FGuid::NewGuid(), ColonyB, Error));

	const FCosmTileId A{ Grid->GetFrequency(), 0 };
	const FCosmTileId M{ Grid->GetFrequency(), Middle };
	const FCosmTileId B{ Grid->GetFrequency(), End };

	FGuid RouteId;
	TArray<FCosmTileId> NonAdjacent;
	NonAdjacent.Add(A);
	NonAdjacent.Add(B);
	TestFalse(TEXT("A non-adjacent route is rejected"),
		Colony->CreateRoute(Planet, NonAdjacent, RouteId, Error));
	TArray<FCosmTileId> RoutePath;
	RoutePath.Add(A);
	RoutePath.Add(M);
	RoutePath.Add(B);
	TestTrue(TEXT("Adjacent path route is created"),
		Colony->CreateRoute(Planet, RoutePath, RouteId, Error));
	TestTrue(TEXT("Route ID is valid"), RouteId.IsValid());
	const FGuid CreatedRouteId = RouteId;
	TestFalse(TEXT("Duplicate route is rejected"),
		Colony->CreateRoute(Planet, RoutePath, RouteId, Error));

	TestTrue(TEXT("Endpoints are connected"), Colony->AreConnected(Planet, A, B));
	TestEqual(TEXT("Hop count follows the route"), Colony->GetHopCount(Planet, A, B), 2);
	const TArray<FCosmTileId> Network = Colony->GetNetworkTiles(Planet, A);
	TestTrue(TEXT("Network includes the middle wilderness district"),
		Network.Contains(M));

	TestTrue(TEXT("Route can be removed"), Colony->RemoveRoute(Planet, CreatedRouteId));
	TestFalse(TEXT("Removing the route disconnects endpoint colonies"),
		Colony->AreConnected(Planet, A, B));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyPlacementTest,
	"CosmFoundry.Colony.Placement.Validation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyPlacementTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTestPlanet(*World, Definition);
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	if (!TestNotNull(TEXT("Planet"), Planet) || !TestNotNull(TEXT("Colony subsystem"), Colony))
	{
		return false;
	}

	UBuildingDefinition* Core = MakeTestBuilding(Planet, true, 100.0);
	UBuildingDefinition* Normal = MakeTestBuilding(Planet, false, 100.0);
	UBuildingDefinition* Huge = MakeTestBuilding(Planet, false, 1.0e9);
	UBuildingDefinition* WrongBiome = MakeTestBuilding(Planet, false, 100.0);
	WrongBiome->RequiredBiome = TEXT("missing_biome");

	FName ColonyId;
	FString Error;
	TestTrue(TEXT("Founding building creates a colony"),
		Colony->PlaceBuilding(Planet, 0, FGuid::NewGuid(), *Core, ColonyId, Error));
	TestFalse(TEXT("Non-founding building cannot start a colony"),
		Colony->ValidateBuildingPlacement(Planet, 1, *Normal, Error));
	TestTrue(TEXT("Non-founding building can use a claimed district"),
		Colony->ValidateBuildingPlacement(Planet, 0, *Normal, Error));
	TestFalse(TEXT("Occupancy limit is enforced"),
		Colony->ValidateBuildingPlacement(Planet, 0, *Huge, Error));
	TestFalse(TEXT("Biome requirement is enforced"),
		Colony->ValidateBuildingPlacement(Planet, 0, *WrongBiome, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyRulesetVariantsTest,
	"CosmFoundry.Colony.PlanetVariants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyRulesetVariantsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* FrozenDefinition = nullptr;
	UPlanetDefinition* VolcanicDefinition = nullptr;
	ACosmPlanetActor* FrozenPlanet = SpawnTestPlanet(*World, FrozenDefinition, TEXT("frozen"));
	ACosmPlanetActor* VolcanicPlanet = SpawnTestPlanet(*World, VolcanicDefinition, TEXT("volcanic"));
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	if (!TestNotNull(TEXT("Frozen planet"), FrozenPlanet)
		|| !TestNotNull(TEXT("Volcanic planet"), VolcanicPlanet)
		|| !TestNotNull(TEXT("Colony subsystem"), Colony))
	{
		return false;
	}

	UCosmTileRuleset* FrozenRules = Colony->GetRulesetForPlanet(FrozenPlanet);
	UCosmTileRuleset* VolcanicRules = Colony->GetRulesetForPlanet(VolcanicPlanet);
	if (!TestNotNull(TEXT("Frozen ruleset"), FrozenRules)
		|| !TestNotNull(TEXT("Volcanic ruleset"), VolcanicRules))
	{
		return false;
	}
	TestTrue(TEXT("Frozen ruleset is selected"), FrozenRules->RulesetId == FName(TEXT("frozen")));
	TestTrue(TEXT("Volcanic ruleset is selected"), VolcanicRules->RulesetId == FName(TEXT("volcanic")));
	TestTrue(TEXT("The two planets do not share a ruleset"), FrozenRules != VolcanicRules);

	FCosmTileAttributes Frozen;
	FCosmTileAttributes Volcanic;
	TestTrue(TEXT("Frozen attributes evaluate"),
		Colony->GetTileAttributes(FrozenPlanet, 0, Frozen));
	TestTrue(TEXT("Volcanic attributes evaluate"),
		Colony->GetTileAttributes(VolcanicPlanet, 0, Volcanic));

	const double FrozenGeothermal = Frozen.RenewablePotential.FindRef(TEXT("Geothermal"));
	const double VolcanicGeothermal = Volcanic.RenewablePotential.FindRef(TEXT("Geothermal"));
	TestTrue(TEXT("Volcanic geothermal is higher than frozen"),
		VolcanicGeothermal > FrozenGeothermal);
	TestTrue(TEXT("Volcanic buildable is lower than frozen"),
		Volcanic.BuildableFraction < Frozen.BuildableFraction);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyRulesetRegistryTest,
	"CosmFoundry.Colony.RulesetRegistry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyRulesetRegistryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTestPlanet(*World, Definition, TEXT("mod_ruleset"));
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	if (!TestNotNull(TEXT("Planet"), Planet) || !TestNotNull(TEXT("Colony subsystem"), Colony))
	{
		return false;
	}
	UCosmTileRulesetRegistry* Registry = Colony->GetRulesetRegistry();
	if (!TestNotNull(TEXT("Ruleset registry"), Registry))
	{
		return false;
	}

	UCosmTileRuleset* Custom = NewObject<UCosmTileRuleset>(World);
	Custom->RulesetId = TEXT("mod_ruleset");
	Custom->BuildableBase = 0.11;
	Custom->GeothermalBase = 1.0;
	Custom->SurveyIntervalSec = 7.0;

	TestTrue(TEXT("Mod ruleset registers"), Colony->RegisterRuleset(Custom, false));
	TestTrue(TEXT("Mod ruleset is found by id"),
		Registry->FindRuleset(TEXT("mod_ruleset")) == Custom);
	TestTrue(TEXT("Planet resolves the registered ruleset"),
		Colony->GetRulesetForPlanet(Planet) == Custom);
	TestTrue(TEXT("Registry lists the custom id"),
		Registry->GetRulesetIds().Contains(FName(TEXT("mod_ruleset"))));

	FCosmTileAttributes Attributes;
	TestTrue(TEXT("Attributes evaluate with the mod ruleset"),
		Colony->GetTileAttributes(Planet, 0, Attributes));
	TestTrue(TEXT("Mod buildable base is applied"),
		Attributes.BuildableFraction <= Custom->BuildableBase + 0.0001);

	UCosmTileRuleset* Duplicate = NewObject<UCosmTileRuleset>(World);
	Duplicate->RulesetId = TEXT("mod_ruleset");
	Duplicate->BuildableBase = 0.80;
	TestFalse(TEXT("Duplicate id is rejected by default"),
		Colony->RegisterRuleset(Duplicate, false));
	TestTrue(TEXT("Duplicate id can replace an existing ruleset"),
		Colony->RegisterRuleset(Duplicate, true));
	TestTrue(TEXT("Replacement is resolved for the planet"),
		Colony->GetRulesetForPlanet(Planet) == Duplicate);

	// Unknown content ids must not break a save or a planet.
	Definition->ColonyRulesetId = TEXT("missing_ruleset");
	UCosmTileRuleset* Fallback = Colony->GetRulesetForPlanet(Planet);
	if (!TestNotNull(TEXT("Unknown ruleset falls back"), Fallback))
	{
		return false;
	}
	TestTrue(TEXT("Fallback is the default ruleset"),
		Fallback->RulesetId == FName(TEXT("default")));

	Definition->bColonizable = false;
	TestNull(TEXT("Non-colonizable bodies have no district grid"),
		Colony->GetGrid(Planet));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyBackgroundSurveyTest,
	"CosmFoundry.Colony.BackgroundSurvey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyBackgroundSurveyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTestPlanet(*World, Definition);
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	UCosmHexGrid* Grid = Colony ? Colony->GetGrid(Planet) : nullptr;
	if (!TestNotNull(TEXT("Planet"), Planet) || !TestNotNull(TEXT("Colony subsystem"), Colony)
		|| !TestNotNull(TEXT("Grid"), Grid))
	{
		return false;
	}

	UCosmTileRuleset* Ruleset = Colony->GetRulesetForPlanet(Planet);
	if (!TestNotNull(TEXT("Ruleset"), Ruleset))
	{
		return false;
	}
	Ruleset->bAutoSurveyAdjacent = true;
	Ruleset->SurveyIntervalSec = 10.0;

	UBuildingDefinition* Core = MakeTestBuilding(Planet, true, 100.0);
	FName ColonyId;
	FString Error;
	TestTrue(TEXT("Core founds a colony"),
		Colony->PlaceBuilding(Planet, 0, FGuid::NewGuid(), *Core, ColonyId, Error));

	const int32 Neighbor = Grid->GetNeighbor(0, 0);
	TestTrue(TEXT("Neighbor can be claimed"),
		Colony->ClaimTile(Planet, Neighbor, ColonyId, Error));

	FCosmColonySummary Summary = Colony->GetBodySummary(Colony->GetBodyName(Planet));
	TestEqual(TEXT("Two claimed districts"), Summary.DistrictCount, 2);
	TestEqual(TEXT("One building"), Summary.BuildingCount, 1);
	TestEqual(TEXT("Claimed districts are surveyed"), Summary.SurveyedCount, 2);

	Colony->AdvanceBackgroundSimulation(25.0);
	Summary = Colony->GetBodySummary(Colony->GetBodyName(Planet));
	TestEqual(TEXT("Survey does not claim wilderness"), Summary.DistrictCount, 2);
	TestTrue(TEXT("Background survey reveals adjacent wilderness"),
		Summary.SurveyedCount >= 4);

	Colony->AdvanceBackgroundSimulation(1000.0);
	const FCosmColonySummary Surveyed = Colony->GetBodySummary(Colony->GetBodyName(Planet));
	TestTrue(TEXT("Long simulation surveys the district ring"),
		Surveyed.SurveyedCount >= 6);
	TestTrue(TEXT("Survey time accumulates on the body"),
		Surveyed.SimulatedUniverseSec > 1000.0);

	const FCosmColonySnapshot Snapshot = Colony->CaptureSnapshot();
	Colony->ClearColonyState();
	TestNull(TEXT("Snapshot capture leaves state clear before restore"),
		Colony->FindBodyState(Colony->GetBodyName(Planet)));
	Colony->RestoreSnapshot(Snapshot);

	const FCosmColonySummary Restored =
		Colony->GetBodySummary(Colony->GetBodyName(Planet));
	TestEqual(TEXT("Snapshot restores districts"),
		Restored.DistrictCount, Surveyed.DistrictCount);
	TestEqual(TEXT("Snapshot restores surveyed wilderness"),
		Restored.SurveyedCount, Surveyed.SurveyedCount);
	TestEqual(TEXT("Snapshot restores colonies"),
		Restored.ColonyCount, Surveyed.ColonyCount);
	TestEqual(TEXT("Snapshot restores routes"),
		Restored.RouteCount, Surveyed.RouteCount);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyEconomyTest,
	"CosmFoundry.Colony.Economy.Production",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyEconomyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTestPlanet(*World, Definition);
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	UCosmHexGrid* Grid = Colony ? Colony->GetGrid(Planet) : nullptr;
	if (!TestNotNull(TEXT("Planet"), Planet) || !TestNotNull(TEXT("Colony subsystem"), Colony)
		|| !TestNotNull(TEXT("Grid"), Grid))
	{
		return false;
	}

	UBuildingDefinition* Core = MakeTestBuilding(Planet, true, 100.0);
	FName ColonyId;
	FString Error;
	TestTrue(TEXT("Core founds a colony"),
		Colony->PlaceBuilding(Planet, 0, FGuid::NewGuid(), *Core, ColonyId, Error));

	UBuildingDefinition* Producer = NewObject<UBuildingDefinition>(Planet);
	Producer->BuildingId = TEXT("test_producer");
	Producer->FootprintM = FVector(8.0, 8.0, 6.0);
	Producer->AreaM2 = 10.0;
	Producer->bFoundsColony = false;
	Producer->bRequiresLand = false;
	Producer->MaxSlopeDeg = 90.0;
	Producer->MinSpacingM = 0.0;
	Producer->ProductionPerSec.Add(TEXT("Power"), 2.0);
	Producer->ProductionPerSec.Add(TEXT("Air"), 1.0);
	Producer->ConsumptionPerSec.Add(TEXT("Water"), 0.5);

	const FGuid ProducerId = FGuid::NewGuid();
	TestTrue(TEXT("Producer is placed"),
		Colony->PlaceBuilding(Planet, 0, ProducerId, *Producer, ColonyId, Error));

	const FName BodyName = Colony->GetBodyName(Planet);
	const FCosmTileId TileId{ Grid->GetFrequency(), 0 };
	Colony->RegisterBuildingRecord(
		BodyName, TileId, ProducerId, *Producer, EConstructionState::Active);

	FCosmTileState* Tile = Colony->GetTileState(Planet, 0);
	if (!TestNotNull(TEXT("District state"), Tile))
	{
		return false;
	}
	Tile->Inventory.Add(TEXT("Water"), 100.0);

	Colony->SimulateEconomy(10.0);
	TestTrue(TEXT("Consumption removes water"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Water")), 95.0, 1.0e-6));
	TestTrue(TEXT("Production adds power"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Power")), 20.0, 1.0e-6));
	TestTrue(TEXT("Production adds air"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Air")), 10.0, 1.0e-6));
	TestEqual(TEXT("No starved building"), Colony->GetStarvedBuildingCount(BodyName), 0);

	// P2 construction cost: founding is free, normal buildings pay from local stock.
	UBuildingDefinition* Costly = MakeTestBuilding(Planet, false, 10.0);
	Costly->BuildingId = TEXT("test_costly");
	Costly->BuildCost.Add(TEXT("Metal"), 100.0);
	Tile->Inventory.Add(TEXT("Metal"), 50.0);
	TestFalse(TEXT("Unaffordable building is rejected"),
		Colony->CanAffordBuilding(Planet, 0, *Costly, Error));
	Tile->Inventory.FindOrAdd(TEXT("Metal")) += 100.0;
	TestTrue(TEXT("Affordable building passes"),
		Colony->CanAffordBuilding(Planet, 0, *Costly, Error));
	TestTrue(TEXT("Build cost is consumed"),
		Colony->ConsumeBuildingCost(Planet, 0, *Costly, Error));
	TestTrue(TEXT("Build cost is deducted from the district"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Metal")), 50.0, 1.0e-6));

	// Snapshot/save handoff must preserve produced inventory.
	const FCosmColonySnapshot Snapshot = Colony->CaptureSnapshot();
	Colony->ClearColonyState();
	Colony->RestoreSnapshot(Snapshot);
	Tile = Colony->GetTileState(Planet, 0);
	if (!TestNotNull(TEXT("Restored district state"), Tile))
	{
		return false;
	}
	TestTrue(TEXT("Snapshot preserves inventory"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Water")), 95.0, 1.0e-6));

	// Determinism: the same inputs in reverse registration order produce the
	// same inventory (buildings are processed by stable GUID).
	Tile->Inventory.Reset();
	Tile->Inventory.Add(TEXT("Water"), 100.0);
	FCosmBodyColonyState* Body = Colony->FindBodyState(BodyName);
	if (Body)
	{
		Body->EconomyTimeSec = 0.0;
		Body->Shipments.Reset();
	}
	Colony->ClearBuildingRuntimes();
	Colony->RegisterBuildingRecord(
		BodyName, TileId, ProducerId, *Producer, EConstructionState::Active);
	Colony->SimulateEconomy(10.0);
	TestTrue(TEXT("Reverse registration still consumes water"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Water")), 95.0, 1.0e-6));
	TestTrue(TEXT("Reverse registration still produces power"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Power")), 20.0, 1.0e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyStarvationTest,
	"CosmFoundry.Colony.Economy.Starvation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyStarvationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTestPlanet(*World, Definition);
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	UCosmHexGrid* Grid = Colony ? Colony->GetGrid(Planet) : nullptr;
	if (!TestNotNull(TEXT("Planet"), Planet) || !TestNotNull(TEXT("Colony subsystem"), Colony)
		|| !TestNotNull(TEXT("Grid"), Grid))
	{
		return false;
	}

	UBuildingDefinition* Core = MakeTestBuilding(Planet, true, 100.0);
	FName ColonyId;
	FString Error;
	TestTrue(TEXT("Core founds a colony"),
		Colony->PlaceBuilding(Planet, 0, FGuid::NewGuid(), *Core, ColonyId, Error));

	UBuildingDefinition* Habitat = NewObject<UBuildingDefinition>(Planet);
	Habitat->BuildingId = TEXT("test_habitat");
	Habitat->FootprintM = FVector(8.0, 8.0, 6.0);
	Habitat->AreaM2 = 10.0;
	Habitat->bRequiresLand = false;
	Habitat->MaxSlopeDeg = 90.0;
	Habitat->MinSpacingM = 0.0;
	Habitat->ConsumptionPerSec.Add(TEXT("Water"), 1.0);
	Habitat->ProductionPerSec.Add(TEXT("Air"), 1.0);

	const FGuid BuildingId = FGuid::NewGuid();
	TestTrue(TEXT("Habitat is placed"),
		Colony->PlaceBuilding(Planet, 0, BuildingId, *Habitat, ColonyId, Error));
	const FName BodyName = Colony->GetBodyName(Planet);
	Colony->RegisterBuildingRecord(
		BodyName, FCosmTileId{ Grid->GetFrequency(), 0 }, BuildingId, *Habitat,
		EConstructionState::Active);

	FCosmTileState* Tile = Colony->GetTileState(Planet, 0);
	if (!TestNotNull(TEXT("District state"), Tile))
	{
		return false;
	}

	Colony->SimulateEconomy(5.0);
	TestEqual(TEXT("Missing water starves the building"),
		Colony->GetStarvedBuildingCount(BodyName), 1);
	TestTrue(TEXT("Starved building does not produce"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Air")), 0.0, 1.0e-6));
	TestTrue(TEXT("Starved building does not fabricate water"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Water")), 0.0, 1.0e-6));

	Tile->Inventory.Add(TEXT("Water"), 10.0);
	Colony->SimulateEconomy(5.0);
	TestEqual(TEXT("Restocked building recovers"),
		Colony->GetStarvedBuildingCount(BodyName), 0);
	TestTrue(TEXT("Recovered building consumes water"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Water")), 5.0, 1.0e-6));
	TestTrue(TEXT("Recovered building produces air"),
		FMath::IsNearlyEqual(Tile->Inventory.FindRef(TEXT("Air")), 5.0, 1.0e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyLogisticsTest,
	"CosmFoundry.Colony.Logistics.CapacityLatency",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyLogisticsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTestPlanet(*World, Definition);
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	UCosmHexGrid* Grid = Colony ? Colony->GetGrid(Planet) : nullptr;
	if (!TestNotNull(TEXT("Planet"), Planet) || !TestNotNull(TEXT("Colony subsystem"), Colony)
		|| !TestNotNull(TEXT("Grid"), Grid))
	{
		return false;
	}

	FName ColonyA;
	FString Error;
	TestTrue(TEXT("Found colony A"),
		Colony->FoundColony(Planet, 0, FGuid::NewGuid(), ColonyA, Error));
	const int32 Middle = Grid->GetNeighbor(0, 0);
	// Middle stays wilderness: only the designed route may carry cargo.

	// Move B away from A so only the designed route can carry cargo.
	int32 Far = INDEX_NONE;
	for (int32 Slot = 0; Slot < Grid->GetNeighborCount(Middle); ++Slot)
	{
		const int32 Candidate = Grid->GetNeighbor(Middle, Slot);
		bool bAdjacentToA = false;
		for (int32 Inner = 0; Inner < Grid->GetNeighborCount(0); ++Inner)
		{
			bAdjacentToA |= Grid->GetNeighbor(0, Inner) == Candidate;
		}
		if (Candidate != 0 && !bAdjacentToA)
		{
			Far = Candidate;
			break;
		}
	}
	if (!TestTrue(TEXT("A non-adjacent destination exists"), Far != INDEX_NONE))
	{
		return false;
	}
	FName FarColony;
	TestTrue(TEXT("Found far colony"),
		Colony->FoundColony(Planet, Far, FGuid::NewGuid(), FarColony, Error));

	const FCosmTileId A{ Grid->GetFrequency(), 0 };
	const FCosmTileId M{ Grid->GetFrequency(), Middle };
	const FCosmTileId B{ Grid->GetFrequency(), Far };
	TArray<FCosmTileId> Path;
	Path.Add(A);
	Path.Add(M);
	Path.Add(B);

	FGuid RouteId;
	TestTrue(TEXT("Route is created"), Colony->CreateRoute(Planet, Path, RouteId, Error));
	const FName BodyName = Colony->GetBodyName(Planet);
	FCosmBodyColonyState* Body = Colony->FindBodyState(BodyName);
	if (!TestNotNull(TEXT("Body state"), Body) || Body->Routes.IsEmpty())
	{
		return false;
	}
	Body->Routes[0].CapacityPerSec = 5.0;
	Body->Routes[0].LatencySec = 2.0;

	FCosmTileState* TileA = Colony->GetTileState(Planet, A.CellIndex);
	FCosmTileState* TileB = Colony->GetTileState(Planet, B.CellIndex);
	if (!TestNotNull(TEXT("Source district"), TileA)
		|| !TestNotNull(TEXT("Destination district"), TileB))
	{
		return false;
	}
	TileA->Inventory.Add(TEXT("Metal"), 100.0);

	Colony->SimulateEconomy(1.0);
	TestTrue(TEXT("Route capacity limits one-second transfer"),
		FMath::IsNearlyEqual(TileA->Inventory.FindRef(TEXT("Metal")), 95.0, 1.0e-6));
	TestTrue(TEXT("Cargo is in transit before the latency expires"),
		FMath::IsNearlyEqual(TileB->Inventory.FindRef(TEXT("Metal")), 0.0, 1.0e-6));
	const FCosmColonySummary InTransit = Colony->GetBodySummary(BodyName);
	TestTrue(TEXT("Summary reports cargo in transit"),
		FMath::IsNearlyEqual(InTransit.InTransitUnits, 5.0, 1.0e-6));

	// Stop new departures so the second step isolates latency/arrival.
	Body->Routes[0].CapacityPerSec = 0.0;
	Colony->SimulateEconomy(2.0);
	TestTrue(TEXT("Cargo arrives after the route latency"),
		FMath::IsNearlyEqual(TileB->Inventory.FindRef(TEXT("Metal")), 5.0, 1.0e-6));
	TestTrue(TEXT("Source keeps the rest"),
		FMath::IsNearlyEqual(TileA->Inventory.FindRef(TEXT("Metal")), 95.0, 1.0e-6));
	TestTrue(TEXT("Conservation across source, destination and transit"),
		FMath::IsNearlyEqual(
			TileA->Inventory.FindRef(TEXT("Metal"))
				+ TileB->Inventory.FindRef(TEXT("Metal")),
			100.0, 1.0e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmShowcaseStockTest,
	"CosmFoundry.Colony.ShowcaseStock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmShowcaseStockTest::RunTest(const FString& Parameters)
{
	const TArray<FName> Ids = {
		TEXT("CommandCenter"), TEXT("Mine"), TEXT("ResearchLab"),
		TEXT("ProductionZone"), TEXT("TransportLauncher"),
		TEXT("LaunchPad"), TEXT("Hangar"), TEXT("RadarStation")
	};
	for (FName Id : Ids)
	{
		UBuildingDefinition* Definition =
			UCosmBuildManager::CreateStockBuilding(GetTransientPackage(), Id);
		if (!TestNotNull(*FString::Printf(TEXT("%s definition"), *Id.ToString()),
			Definition))
		{
			continue;
		}
		TestEqual(TEXT("Stock id round-trips"), Definition->BuildingId, Id);
		TestTrue(TEXT("Stock building carries a function"),
			Definition->ProductionPerSec.Num() > 0
			|| Definition->ConsumptionPerSec.Num() > 0
			|| Definition->StorageCapacity.Num() > 0);
		TestTrue(TEXT("Stock building has a footprint"),
			Definition->FootprintM.X > 0.0 && Definition->FootprintM.Z > 0.0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS