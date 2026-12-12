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

#include <limits>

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

	int32 FindNonAdjacentRouteEnd(const UCosmHexGrid& Grid, int32 Start, int32 Middle)
	{
		for (int32 Slot = 0; Slot < Grid.GetNeighborCount(Middle); ++Slot)
		{
			const int32 Candidate = Grid.GetNeighbor(Middle, Slot);
			bool bAdjacentToStart = false;
			for (int32 Inner = 0; Inner < Grid.GetNeighborCount(Start); ++Inner)
			{
				bAdjacentToStart |= Grid.GetNeighbor(Start, Inner) == Candidate;
			}
			if (Candidate != Start && !bAdjacentToStart)
			{
				return Candidate;
			}
		}
		return INDEX_NONE;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmExpeditionSettlement,
	"CosmFoundry.Career.SettlementAndFreight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmExpeditionSettlement::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UPlanetDefinition* Definition = nullptr;
	auto* Planet = SpawnTestPlanet(*World, Definition);
	auto* Colonies = World->GetSubsystem<UCosmColonySubsystem>();
	if (!TestNotNull(TEXT("Colony planet"), Planet) || !TestNotNull(TEXT("Subsystem"), Colonies))
	{
		return false;
	}
	const FName BodyName = Colonies->GetBodyName(Planet);
	const auto* Grid = Colonies->GetGrid(Planet);
	if (!TestNotNull(TEXT("District grid"), Grid)) { return false; }
	const FCosmTileId Home{ Grid->GetFrequency(), 0 };
	const FCosmTileId Mine{ Grid->GetFrequency(), FindNonAdjacentRouteEnd(*Grid, 0, Grid->GetNeighbor(0, 0)) };
	auto Prefab = [World](FName Id) { return UCosmBuildManager::CreateStockBuilding(World, Id); };
	const TArray<const UBuildingDefinition*> BaseKit{ Prefab(TEXT("Habitat")), Prefab(TEXT("Solar")),
		Prefab(TEXT("WaterExtractor")), Prefab(TEXT("ProductionZone")), Prefab(TEXT("ResearchLab")) };
	const TArray<const UBuildingDefinition*> OutpostKit{ Prefab(TEXT("Habitat")), Prefab(TEXT("Solar")),
		Prefab(TEXT("Mine")), Prefab(TEXT("TransportLauncher")) };
	FName Base, Outpost;
	FString Error;
	TestFalse(TEXT("Reject an oversized crew before founding"), Colonies->DeployDistrict(
		Planet, Home, BaseKit, 17, Base, Error));
	TestEqual(TEXT("No partial settlement remains"), Colonies->GetBodySummary(BodyName).ColonyCount, 0);
	TestTrue(TEXT("Publishing orbital data reveals without claiming"),
		Colonies->RecordOrbitalSurvey(Planet, Mine) && Colonies->RecordOrbitalSurvey(Planet, Mine)
		&& Colonies->GetBodySummary(BodyName).SurveyedCount == 1
		&& Colonies->GetTileState(Planet, Mine.CellIndex)->ColonyId.IsNone());
	const FGuid Rollout = FGuid::NewGuid();
	if (!TestTrue(TEXT("Build the home base"), Colonies->DeployDistrict(Planet, Home, BaseKit, 16, Base, Error))
		|| !TestTrue(TEXT("Reserve rollout stock"), Colonies->ReserveStock(Planet, Home.CellIndex, Rollout,
			TEXT("VabLaunch"), { { TEXT("Water"), 47.0 } }, Error))
		|| !TestFalse(TEXT("Prevent overbooking"), Colonies->CommitReservation(BodyName, Rollout, Error, 17))
		|| !TestEqual(TEXT("Failed boarding keeps propellant"), Colonies->GetTileState(Planet, Home.CellIndex)
			->Inventory.FindRef(TEXT("Water")), 100.0)
		|| !TestTrue(TEXT("Board one worker"), Colonies->CommitReservation(BodyName, Rollout, Error, 1))
		|| !TestTrue(TEXT("Retry same rollout"), Colonies->CommitReservation(BodyName, Rollout, Error, 1)))
	{
		AddError(Error);
		return false;
	}
	auto* CommandCenter = Prefab(TEXT("CommandCenter"));
	if (!TestNotNull(TEXT("Command center prefab"), CommandCenter)) { return false; }
	const FCosmTileId Adjacent{ Grid->GetFrequency(), Grid->GetNeighbor(0, 0) };
	Colonies->SetExpeditionSite(BodyName, Adjacent);
	TestFalse(TEXT("Cannot expand into an adjacent reserved site"),
		Colonies->ClaimTile(Planet, Adjacent.CellIndex, Base, Error));
	Colonies->SetExpeditionSite(BodyName, Mine);
	TestTrue(TEXT("Changing the reservation frees the previous district"),
		Colonies->ValidateBuildingPlacement(Planet, Adjacent.CellIndex, *CommandCenter, Error));
	FName Other;
	TestFalse(TEXT("A failed mission deployment does not release its site"),
		Colonies->DeployDistrict(Planet, Mine, OutpostKit, 17, Other, Error));
	TestFalse(TEXT("Free command centers cannot occupy the survey target"),
		Colonies->SubmitBuildingPlacement(Planet, Mine.CellIndex, FGuid::NewGuid(), *CommandCenter, Other, Error));
	TestFalse(TEXT("Direct colony founding also respects the reservation"),
		Colonies->FoundColony(Planet, Mine.CellIndex, FGuid::NewGuid(), Other, Error));
	if (!TestTrue(TEXT("A crewed expedition can settle its reserved site"),
		Colonies->DeployDistrict(Planet, Mine, OutpostKit, 1, Outpost, Error)))
	{
		AddError(Error);
		return false;
	}
	Colonies->SetExpeditionSite(NAME_None, {});
	TestEqual(TEXT("Single propellant debit"), Colonies->GetTileState(Planet, Home.CellIndex)
		->Inventory.FindRef(TEXT("Water")), 53.0);
	FName Duplicate;
	TestFalse(TEXT("The same district cannot be deployed twice"), Colonies->DeployDistrict(
		Planet, Mine, OutpostKit, 1, Duplicate, Error));
	TestEqual(TEXT("Population is conserved"), Colonies->FindColony(Planet, Base)->Population.ResidentPop
		+ Colonies->FindColony(Planet, Outpost)->Population.ResidentPop, 16);
	Colonies->GetTileState(Planet, Mine.CellIndex)->DepositRemaining.Add(TEXT("Metal"), 500.0);
	Colonies->SimulateEconomy(100.0);
	TestTrue(TEXT("Staffed lab can unlock both projects"), Colonies->GetTileAvailableStock(BodyName, Home, TEXT("Research")) >= 60.0);
	TestEqual(TEXT("No local metal means no parts"), Colonies->GetTileAvailableStock(BodyName, Home, TEXT("Parts")), 0.0);
	FGuid Lane, Batch;
	ECosmBlockReason Reason;
	if (!TestTrue(TEXT("One miner can fund freight"), Colonies->CreateFreightLane(Planet,
			Mine, Home, TEXT("Metal"), 20.0, 10.0, 20.0, 0.0, Lane, Error)
		&& Colonies->DispatchFreightBatch(BodyName, Lane, true, Batch, Reason, Error)))
	{
		AddError(Error);
		return false;
	}
	Colonies->SimulateEconomy(10.0);
	TestEqual(TEXT("Manual cargo is excluded from automatic delivery"), Colonies->FindBodyState(BodyName)->FreightLanes[0].AutomaticDeliveryUnits, 0.0);
	TestTrue(TEXT("Completed manual delivery unlocks auto"), Colonies->SetFreightLaneAuto(BodyName, Lane, true, Error));
	const FCosmColonySnapshot Snapshot = Colonies->CaptureSnapshot();
	Colonies->RestoreSnapshot(Snapshot);
	Colonies->SimulateEconomy(50.0);
	TestTrue(TEXT("Automatic deliveries resume after reload"), Colonies->FindBodyState(BodyName)->FreightLanes[0].AutomaticDeliveryUnits >= 20.0);
	TestTrue(TEXT("Factory output survives the save boundary"),
		Colonies->GetTileState(Planet, Home.CellIndex)->ProducedUnits.FindRef(TEXT("Parts")) >= 40.0);
	return true;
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
	const int32 Far = FindNonAdjacentRouteEnd(*Grid, 0, Middle);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyReverseDelayedShipmentTest,
	"CosmFoundry.Colony.Logistics.ReverseDelayedShipment",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyReverseDelayedShipmentTest::RunTest(const FString& Parameters)
{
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
	if (!TestNotNull(TEXT("Grid"), Grid))
	{
		return false;
	}

	const FCosmTileId A{ Grid->GetFrequency(), 0 };
	const FCosmTileId Middle{ Grid->GetFrequency(), Grid->GetNeighbor(A.CellIndex, 0) };
	const FCosmTileId B{ Grid->GetFrequency(),
		FindNonAdjacentRouteEnd(*Grid, A.CellIndex, Middle.CellIndex) };
	FName ColonyId;
	FString Error;
	FGuid RouteId;
	if (!TestTrue(TEXT("Found district A"),
			Colony->FoundColony(Planet, A.CellIndex, FGuid::NewGuid(), ColonyId, Error))
		|| !TestTrue(TEXT("Found nonadjacent district B"),
			Colony->FoundColony(Planet, B.CellIndex, FGuid::NewGuid(), ColonyId, Error))
		|| !TestTrue(TEXT("Created route A to B"),
			Colony->CreateRoute(Planet, { A, Middle, B }, RouteId, Error)))
	{
		return false;
	}

	const FName BodyName = Colony->GetBodyName(Planet);
	FCosmBodyColonyState* Body = Colony->FindBodyState(BodyName);
	Body->Routes[0].CapacityPerSec = 5.0;
	Body->Routes[0].LatencySec = 2.0;
	FCosmTileState& TileA = Body->Tiles.FindChecked(A);
	FCosmTileState& TileB = Body->Tiles.FindChecked(B);
	const FName Metal = TEXT("Metal");
	TileB.Inventory.Add(Metal, 100.0);

	Colony->SimulateEconomy(1.0);
	TestEqual(TEXT("Source B is debited"), TileB.Inventory.FindRef(Metal), 95.0);
	TestEqual(TEXT("A has no metal before arrival"), TileA.Inventory.FindRef(Metal), 0.0);
	if (!TestEqual(TEXT("One delayed shipment"), Body->Shipments.Num(), 1))
	{
		return false;
	}
	const FCosmShipment& Shipment = Body->Shipments[0];
	TestTrue(TEXT("Shipment travels B to A"), Shipment.From == B && Shipment.To == A);
	TestEqual(TEXT("Mass conserved during transit"),
		TileA.Inventory.FindRef(Metal) + TileB.Inventory.FindRef(Metal) + Shipment.Amount, 100.0);

	Body->Routes[0].CapacityPerSec = 0.0;
	Colony->SimulateEconomy(1.0);
	TestEqual(TEXT("Cargo is still in transit one second later"), Body->Shipments.Num(), 1);
	Colony->SimulateEconomy(1.0);
	TestEqual(TEXT("Cargo arrives at A"), TileA.Inventory.FindRef(Metal), 5.0);
	TestEqual(TEXT("No cargo left in transit"), Body->Shipments.Num(), 0);
	TestEqual(TEXT("Mass conserved after arrival"),
		TileA.Inventory.FindRef(Metal) + TileB.Inventory.FindRef(Metal), 100.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyFullStorageTest,
	"CosmFoundry.Colony.Economy.FullStorageNoWaste",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyFullStorageTest::RunTest(const FString& Parameters)
{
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
	if (!TestNotNull(TEXT("Grid"), Grid))
	{
		return false;
	}

	const FName Water = TEXT("Water");
	const FName Power = TEXT("Power");
	const FName Air = TEXT("Air");
	const FGuid BuildingId = FGuid::NewGuid();
	UBuildingDefinition* Producer = MakeTestBuilding(Planet, true, 10.0);
	Producer->ConsumptionPerSec.Add(Water, 4.0);
	Producer->ProductionPerSec.Add(Power, 2.0);
	FName ColonyId;
	FString Error;
	if (!TestTrue(TEXT("Producer is placed"),
		Colony->PlaceBuilding(Planet, 0, BuildingId, *Producer, ColonyId, Error)))
	{
		return false;
	}

	const FName BodyName = Colony->GetBodyName(Planet);
	FCosmTileState* Tile = Colony->GetTileState(Planet, 0);
	Colony->RegisterBuildingRecord(BodyName, Tile->Id, BuildingId, *Producer);
	const double PowerCapacity = Colony->GetTileStorageCapacity(Planet, 0, Power);
	Tile->Inventory.Add(Power, PowerCapacity);
	Tile->Inventory.Add(Water, 10.0);
	Tile->DepositRemaining.Add(Power, 10.0);

	Colony->SimulateEconomy(1.0);
	TestEqual(TEXT("Full storage consumes no water"), Tile->Inventory.FindRef(Water), 10.0);
	TestEqual(TEXT("Full storage consumes no power deposit"), Tile->DepositRemaining.FindRef(Power), 10.0);
	TestEqual(TEXT("Full storage is not input starvation"), Colony->GetStarvedBuildingCount(BodyName), 0);

	Producer->ProductionPerSec.Add(Air, 2.0);
	Tile->DepositRemaining.Add(Air, 2.5);
	Colony->SimulateEconomy(1.0);
	TestEqual(TEXT("Air is produced while power storage is full"), Tile->Inventory.FindRef(Air), 2.0);
	TestEqual(TEXT("Full air output consumes a full quantum of input"), Tile->Inventory.FindRef(Water), 6.0);
	TestEqual(TEXT("Blocked power leaves its deposit unchanged"), Tile->DepositRemaining.FindRef(Power), 10.0);

	Colony->SimulateEconomy(1.0);
	TestEqual(TEXT("Air output is capped by remaining deposit"), Tile->Inventory.FindRef(Air), 2.5);
	TestEqual(TEXT("Partial output scales input consumption"), Tile->Inventory.FindRef(Water), 5.0);
	TestEqual(TEXT("Air deposit is debited by the credited amount"), Tile->DepositRemaining.FindRef(Air), 0.0);

	Tile->Inventory.Remove(Water);
	Colony->SimulateEconomy(1.0);
	TestEqual(TEXT("Full and depleted outputs do not cause input starvation"),
		Colony->GetStarvedBuildingCount(BodyName), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyFixedStepTest,
	"CosmFoundry.Colony.Economy.FixedStepDeterminism",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyFixedStepTest::RunTest(const FString& Parameters)
{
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
	if (!TestNotNull(TEXT("Grid"), Grid))
	{
		return false;
	}

	const FCosmTileId A{ Grid->GetFrequency(), 0 };
	const FCosmTileId Middle{ Grid->GetFrequency(), Grid->GetNeighbor(A.CellIndex, 0) };
	const FCosmTileId B{ Grid->GetFrequency(),
		FindNonAdjacentRouteEnd(*Grid, A.CellIndex, Middle.CellIndex) };
	const FGuid ConsumerId = FGuid::NewGuid();
	const FGuid ProducerId = FGuid::NewGuid();
	UBuildingDefinition* Consumer = MakeTestBuilding(Planet, true, 10.0);
	Consumer->BuildingId = TEXT("test_consumer");
	Consumer->ConsumptionPerSec.Add(TEXT("Water"), 1.0);
	// Leave enough shared route capacity for water while air also moves.
	Consumer->ProductionPerSec.Add(TEXT("Air"), 0.125);
	UBuildingDefinition* Producer = MakeTestBuilding(Planet, true, 10.0);
	Producer->BuildingId = TEXT("test_producer");
	Producer->ProductionPerSec.Add(TEXT("Water"), 4.0);
	FName ColonyId;
	FString Error;
	FGuid RouteId;
	if (!TestTrue(TEXT("Consumer is placed"),
			Colony->PlaceBuilding(Planet, A.CellIndex, ConsumerId, *Consumer, ColonyId, Error))
		|| !TestTrue(TEXT("Producer is placed"),
			Colony->PlaceBuilding(Planet, B.CellIndex, ProducerId, *Producer, ColonyId, Error))
		|| !TestTrue(TEXT("Delayed route is created"),
			Colony->CreateRoute(Planet, { B, Middle, A }, RouteId, Error)))
	{
		return false;
	}

	const FName BodyName = Colony->GetBodyName(Planet);
	FCosmBodyColonyState* Body = Colony->FindBodyState(BodyName);
	Body->Routes[0].CapacityPerSec = 2.0;
	Body->Routes[0].LatencySec = 2.0;
	const FCosmColonySnapshot Initial = Colony->CaptureSnapshot();
	auto ResetScenario = [&]()
	{
		Colony->RestoreSnapshot(Initial);
		Colony->RegisterBuildingRecord(BodyName, A, ConsumerId, *Consumer);
		Colony->RegisterBuildingRecord(BodyName, B, ProducerId, *Producer);
	};

	ResetScenario();
	Colony->SimulateEconomy(0.4);
	const FCosmColonySnapshot Partial = Colony->CaptureSnapshot();
	Colony->RestoreSnapshot(Partial);
	Colony->RegisterBuildingRecord(BodyName, A, ConsumerId, *Consumer);
	Colony->RegisterBuildingRecord(BodyName, B, ProducerId, *Producer);
	Body = Colony->FindBodyState(BodyName);
	TestEqual(TEXT("Snapshot restores the fractional quantum"), Body->EconomyRemainderSec, 0.4);
	TestEqual(TEXT("Fractional time has not settled"), Body->EconomyTimeSec, 0.0);
	Colony->SimulateEconomy(0.6);
	TestEqual(TEXT("Restored fraction contributes to the following step"), Body->EconomyTimeSec, 1.0);
	TestEqual(TEXT("Consumer starves before the first shipment arrives"),
		Colony->GetStarvedBuildingCount(BodyName), 1);

	ResetScenario();
	Colony->SimulateEconomy(10.0);
	const FCosmBodyColonyState Expected = *Colony->FindBodyState(BodyName);
	TestEqual(TEXT("Ten seconds settle as ten quanta"), Expected.EconomyTimeSec, 10.0);
	TestTrue(TEXT("Consumer recovered and produced air"),
		Colony->GetStarvedBuildingCount(BodyName) == 0
			&& Colony->GetBodySummary(BodyName).Inventory.FindRef(TEXT("Air")) > 0.0);
	TestTrue(TEXT("Scenario still has delayed cargo at the end"), !Expected.Shipments.IsEmpty());

	ResetScenario();
	Colony->SimulateEconomy(10.0, 3);
	Body = Colony->FindBodyState(BodyName);
	TestEqual(TEXT("A large tick is limited to its economy budget"), Body->EconomyTimeSec, 3.0);
	TestEqual(TEXT("The unprocessed time remains queued"), Body->EconomyRemainderSec, 7.0);
	for (int32 Tick = 0; Tick < 3; ++Tick)
	{
		Colony->SimulateEconomy(0.0, 3);
	}
	TestEqual(TEXT("Later ticks drain the backlog"), Body->EconomyTimeSec, Expected.EconomyTimeSec);
	TestEqual(TEXT("Every queued quantum was processed"), Body->EconomyRemainderSec, 0.0);
	TestTrue(TEXT("Budgeted processing preserves the result"),
		Body->Tiles.FindChecked(A).Inventory.OrderIndependentCompareEqual(Expected.Tiles.FindChecked(A).Inventory));

	for (const double DeltaSec : { 0.1, 1.0 })
	{
		ResetScenario();
		const int32 Steps = FMath::RoundToInt(10.0 / DeltaSec);
		for (int32 Index = 0; Index < Steps; ++Index)
		{
			Colony->SimulateEconomy(DeltaSec);
		}
		const FCosmBodyColonyState& Actual = *Colony->FindBodyState(BodyName);
		TestEqual(TEXT("Identical economy time"), Actual.EconomyTimeSec, Expected.EconomyTimeSec);
		TestEqual(TEXT("Identical economy remainder"), Actual.EconomyRemainderSec, Expected.EconomyRemainderSec);
		TestEqual(TEXT("Consumer stays recovered"), Colony->GetStarvedBuildingCount(BodyName), 0);
		for (const FCosmTileId& TileId : { A, B })
		{
			const TMap<FName, double>& Inventory = Actual.Tiles.FindChecked(TileId).Inventory;
			const TMap<FName, double>& ExpectedInventory = Expected.Tiles.FindChecked(TileId).Inventory;
			TestTrue(TEXT("Identical inventory"), Inventory.OrderIndependentCompareEqual(ExpectedInventory));
		}
		if (TestEqual(TEXT("Identical shipment counts"), Actual.Shipments.Num(), Expected.Shipments.Num()))
		{
			for (int32 Index = 0; Index < Actual.Shipments.Num(); ++Index)
			{
				const FCosmShipment& X = Actual.Shipments[Index];
				const FCosmShipment& Y = Expected.Shipments[Index];
				TestTrue(TEXT("Identical shipment"),
					X.ShipmentId == Y.ShipmentId && X.RouteId == Y.RouteId
						&& X.From == Y.From && X.To == Y.To && X.ResourceId == Y.ResourceId
						&& X.Amount == Y.Amount && X.DepartUniverseSec == Y.DepartUniverseSec
						&& X.ArriveUniverseSec == Y.ArriveUniverseSec);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyReservationTest,
	"CosmFoundry.Colony.Ledger.ReservationsAndAtomicBuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyReservationTest::RunTest(const FString& Parameters)
{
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
	if (!TestNotNull(TEXT("Grid"), Grid))
	{
		return false;
	}

	const FCosmTileId A{ Grid->GetFrequency(), 0 };
	const FCosmTileId B{ Grid->GetFrequency(), Grid->GetNeighbor(A.CellIndex, 0) };
	const FName BodyName = Colony->GetBodyName(Planet);
	const FName Metal = TEXT("Metal");
	const FName Water = TEXT("Water");
	const FName Air = TEXT("Air");
	const FName Purpose = TEXT("Test");
	UBuildingDefinition* Core = MakeTestBuilding(Planet, true, 10.0);
	Core->BuildCost.Add(Metal, 10.0);
	const FGuid FoundingId = FGuid::NewGuid();
	FName ColonyA;
	FName ColonyB;
	FString Error;
	if (!TestTrue(TEXT("Isolated founding is free"),
			Colony->SubmitBuildingPlacement(Planet, A.CellIndex, FoundingId, *Core, ColonyA, Error))
		|| !TestTrue(TEXT("Create a distinct bordering colony"),
			Colony->FoundColony(Planet, B.CellIndex, FGuid::NewGuid(), ColonyB, Error)))
	{
		return false;
	}
	FCosmBodyColonyState* Body = Colony->FindBodyState(BodyName);
	FCosmTileState* TileA = Body->Tiles.Find(A);
	FCosmTileState* TileB = Body->Tiles.Find(B);
	TileB->Inventory.Add(Metal, 20.0);

	UBuildingDefinition* Consumer = MakeTestBuilding(Planet, false, 10.0);
	Consumer->BuildCost.Add(Metal, 10.0);
	Consumer->ConsumptionPerSec.Add(Water, 3.0);
	Consumer->ProductionPerSec.Add(Air, 1.0);
	FName AssignedColony;
	const uint64 BeforeReject = Colony->GetStateRevision();
	TestFalse(TEXT("Affordability excludes stock in a bordering colony"),
		Colony->CanAffordBuilding(Planet, A.CellIndex, *Consumer, Error));
	TestFalse(TEXT("Legacy cost debit also refuses stock in a bordering colony"),
		Colony->ConsumeBuildingCost(Planet, A.CellIndex, *Consumer, Error));
	TestFalse(TEXT("Atomic submission refuses stock in a bordering colony"),
		Colony->SubmitBuildingPlacement(
			Planet, A.CellIndex, FGuid::NewGuid(), *Consumer, AssignedColony, Error));
	TestFalse(TEXT("The player receives a cost error"), Error.IsEmpty());
	TestEqual(TEXT("Bordering colony keeps its stock"), TileB->Inventory.FindRef(Metal), 20.0);
	TestEqual(TEXT("Rejected placements do not change revision"), Colony->GetStateRevision(), BeforeReject);
	TestEqual(TEXT("Rejected placement adds no building"), TileA->Buildings.Num(), 1);

	int32 Frontier = INDEX_NONE;
	int32 PayerCell = INDEX_NONE;
	for (int32 Slot = 0; Slot < Grid->GetNeighborCount(A.CellIndex) && Frontier == INDEX_NONE; ++Slot)
	{
		const int32 Candidate = Grid->GetNeighbor(A.CellIndex, Slot);
		if (Candidate == B.CellIndex)
		{
			continue;
		}
		int32 FirstClaimed = INDEX_NONE;
		bool bBordersA = false;
		bool bBordersB = false;
		for (int32 NeighborSlot = 0; NeighborSlot < Grid->GetNeighborCount(Candidate); ++NeighborSlot)
		{
			const int32 Neighbor = Grid->GetNeighbor(Candidate, NeighborSlot);
			bBordersA |= Neighbor == A.CellIndex;
			bBordersB |= Neighbor == B.CellIndex;
			if (FirstClaimed == INDEX_NONE && (bBordersA || bBordersB))
			{
				FirstClaimed = Neighbor;
			}
		}
		if (bBordersA && bBordersB)
		{
			Frontier = Candidate;
			PayerCell = FirstClaimed;
		}
	}
	if (!TestTrue(TEXT("There is an unclaimed district bordering both colonies"), Frontier != INDEX_NONE))
	{
		return false;
	}
	FCosmTileState* Payer = PayerCell == A.CellIndex ? TileA : TileB;
	FCosmTileState* Other = PayerCell == A.CellIndex ? TileB : TileA;
	Payer->Inventory.Remove(Metal);
	Other->Inventory.Add(Metal, 20.0);
	const FGuid ExpansionId = FGuid::NewGuid();
	TestFalse(TEXT("Expansion cannot use the other colony's stock"),
		Colony->SubmitBuildingPlacement(Planet, Frontier, ExpansionId, *Core, AssignedColony, Error));
	TestEqual(TEXT("Failed expansion creates no colony"), Body->Colonies.Num(), 2);
	TestNull(TEXT("Failed expansion leaves the target unclaimed"), Colony->GetTileState(Planet, Frontier));
	TestEqual(TEXT("Failed submissions create no ledger records"), Body->Reservations.Num(), 0);
	TestEqual(TEXT("Failed expansion preserves the other colony's stock"), Other->Inventory.FindRef(Metal), 20.0);
	Other->Inventory.Remove(Metal);

	const TMap<FName, double> WaterCost{ { Water, 8.0 } };
	const TMap<FName, double> ChangedCost{ { Water, 7.0 } };
	const FGuid WaterRequest = FGuid::NewGuid();
	TestFalse(TEXT("Cannot reserve stock on unclaimed land"),
		Colony->ReserveStock(Planet, Frontier, WaterRequest, Purpose, WaterCost, Error));
	TileA->Inventory.Add(Water, 10.0);
	TileB->Inventory.Reset();
	TestFalse(TEXT("Cannot reserve stock with an invalid id"),
		Colony->ReserveStock(Planet, A.CellIndex, FGuid(), Purpose, WaterCost, Error));
	TestFalse(TEXT("Cannot reserve negative amounts"),
		Colony->ReserveStock(Planet, A.CellIndex, WaterRequest, Purpose, { { Water, -1.0 } }, Error));
	TestFalse(TEXT("Cannot reserve nonfinite amounts"),
		Colony->ReserveStock(Planet, A.CellIndex, WaterRequest, Purpose,
			{ { Water, std::numeric_limits<double>::infinity() } }, Error));
	TestTrue(TEXT("Reserve eight out of ten units"),
		Colony->ReserveStock(Planet, A.CellIndex, WaterRequest, Purpose, WaterCost, Error));
	const uint64 ReservedRevision = Colony->GetStateRevision();
	TestTrue(TEXT("Identical reservation can be retried"),
		Colony->ReserveStock(Planet, A.CellIndex, WaterRequest, Purpose, WaterCost, Error));
	TestFalse(TEXT("Request cannot change tiles"),
		Colony->ReserveStock(Planet, B.CellIndex, WaterRequest, Purpose, WaterCost, Error));
	TestFalse(TEXT("Request cannot change amounts"),
		Colony->ReserveStock(Planet, A.CellIndex, WaterRequest, Purpose, ChangedCost, Error));
	TestFalse(TEXT("Another request cannot overbook held stock"),
		Colony->ReserveStock(Planet, A.CellIndex, FGuid::NewGuid(), Purpose, ChangedCost, Error));
	TestEqual(TEXT("Retries leave revision unchanged"), Colony->GetStateRevision(), ReservedRevision);
	TestEqual(TEXT("Held balance was recorded once"), Colony->GetTileHeldStock(BodyName, A, Water), 8.0);
	TestEqual(TEXT("Only two units are available"), Colony->GetTileAvailableStock(BodyName, A, Water), 2.0);

	const FGuid ConsumerId = FGuid::NewGuid();
	Colony->RegisterBuildingRecord(BodyName, A, ConsumerId, *Consumer);
	Colony->GetRulesetForPlanet(Planet)->AdjacentTransferPerSec = 10.0;
	Colony->SimulateEconomy(1.0);
	TestEqual(TEXT("Consumer starves when the required stock is held"), Colony->GetStarvedBuildingCount(BodyName), 1);
	TestEqual(TEXT("The starved consumer produces no air"), TileA->Inventory.FindRef(Air), 0.0);
	TestEqual(TEXT("Transport moves only unreserved water"), TileB->Inventory.FindRef(Water), 2.0);
	TestEqual(TEXT("Held water remains on hand"), TileA->Inventory.FindRef(Water), 8.0);

	const FCosmColonySnapshot HeldSnapshot = Colony->CaptureSnapshot();
	Colony->RestoreSnapshot(HeldSnapshot);
	TestEqual(TEXT("Held stock survives snapshot restore"), Colony->GetTileHeldStock(BodyName, A, Water), 8.0);
	Body = Colony->FindBodyState(BodyName);
	TileA = Body->Tiles.Find(A);
	TileB = Body->Tiles.Find(B);

	const FGuid ReleaseId = FGuid::NewGuid();
	const TMap<FName, double> TolerantCost{ { Water, 2.0 + 0.5e-6 } };
	TestTrue(TEXT("Accept a shortfall within the affordability tolerance"),
		Colony->ReserveStock(Planet, B.CellIndex, ReleaseId, Purpose, TolerantCost, Error));
	TestEqual(TEXT("A tolerated shortfall holds only stock on hand"),
		Colony->GetTileHeldStock(BodyName, B, Water), 2.0);
	TestTrue(TEXT("Release restores availability"), Colony->ReleaseReservation(BodyName, ReleaseId));
	TestTrue(TEXT("Release can be retried"), Colony->ReleaseReservation(BodyName, ReleaseId));
	TestFalse(TEXT("Released reservation cannot commit"), Colony->CommitReservation(BodyName, ReleaseId, Error));
	TestFalse(TEXT("Released reservation cannot be reopened"),
		Colony->ReserveStock(Planet, B.CellIndex, ReleaseId, Purpose, TolerantCost, Error));
	TestEqual(TEXT("Release leaves stock on hand"), Colony->GetTileAvailableStock(BodyName, B, Water), 2.0);

	TestFalse(TEXT("Unknown reservation cannot commit"),
		Colony->CommitReservation(BodyName, FGuid::NewGuid(), Error));
	TestTrue(TEXT("Commit debits the held amount"), Colony->CommitReservation(BodyName, WaterRequest, Error));
	TestTrue(TEXT("Commit can be retried"), Colony->CommitReservation(BodyName, WaterRequest, Error));
	TestFalse(TEXT("Committed reservation cannot release"), Colony->ReleaseReservation(BodyName, WaterRequest));
	TestFalse(TEXT("Committed reservation cannot be reopened"),
		Colony->ReserveStock(Planet, A.CellIndex, WaterRequest, Purpose, WaterCost, Error));
	TestEqual(TEXT("No stock remains held after commit"), Colony->GetTileHeldStock(BodyName, A, Water), 0.0);
	TestFalse(TEXT("Commit removes depleted inventory"), TileA->Inventory.Contains(Water));

	Payer = PayerCell == A.CellIndex ? TileA : TileB;
	Other = PayerCell == A.CellIndex ? TileB : TileA;
	Payer->Inventory.Add(Metal, 12.0);
	Other->Inventory.Add(Metal, 25.0);
	TestTrue(TEXT("Expansion succeeds with a payer in its own colony"),
		Colony->SubmitBuildingPlacement(Planet, Frontier, ExpansionId, *Core, AssignedColony, Error));
	Payer = Colony->GetTileState(Planet, PayerCell);
	Other = Colony->GetTileState(Planet, PayerCell == A.CellIndex ? B.CellIndex : A.CellIndex);
	TestEqual(TEXT("The payer and new district belong to the same colony"), AssignedColony, Payer->ColonyId);
	TestEqual(TEXT("Successful submission debits its payer exactly once"), Payer->Inventory.FindRef(Metal), 2.0);
	TestEqual(TEXT("Successful submission leaves the other colony's inventory intact"), Other->Inventory.FindRef(Metal), 25.0);
	TestEqual(TEXT("Successful submission leaves no held build stock"),
		Colony->GetTileHeldStock(BodyName, Payer->Id, Metal), 0.0);
	return true;
}


namespace
{
	struct FColonyGovernanceFixture
	{
		UWorld* World = nullptr;
		ACosmPlanetActor* Planet = nullptr;
		UCosmColonySubsystem* Subsystem = nullptr;
		FName BodyName;
		FName ColonyId;
		FCosmTileId Home;
		FCosmTileId Neighbor;
		FCosmTileId Remote;
		FString Error;

		~FColonyGovernanceFixture()
		{
			if (World)
			{
				World->DestroyWorld(false);
			}
		}

		bool Initialize(bool bSeparateRemoteColony = true)
		{
			World = UWorld::CreateWorld(EWorldType::Game, false);
			if (!World)
			{
				return false;
			}
			UPlanetDefinition* Definition = nullptr;
			Planet = SpawnTestPlanet(*World, Definition);
			Subsystem = World->GetSubsystem<UCosmColonySubsystem>();
			const UCosmHexGrid* Grid = Subsystem ? Subsystem->GetGrid(Planet) : nullptr;
			if (!Grid)
			{
				return false;
			}
			Subsystem->GetRulesetForPlanet(Planet)->AdjacentTransferPerSec = 0.0;
			BodyName = Subsystem->GetBodyName(Planet);
			Home = FCosmTileId{ Grid->GetFrequency(), 0 };
			Neighbor = FCosmTileId{ Home.Frequency, Grid->GetNeighbor(Home.CellIndex, 0) };
			Remote = FCosmTileId{ Home.Frequency, FindNonAdjacentRouteEnd(*Grid, Home.CellIndex, Neighbor.CellIndex) };
			FName RemoteColonyId;
			return Remote.IsValid()
				&& Subsystem->FoundColony(Planet, Home.CellIndex, FGuid(1, 0, 0, 1), ColonyId, Error)
				&& (!bSeparateRemoteColony || Subsystem->FoundColony(
					Planet, Remote.CellIndex, FGuid(1, 0, 0, 2), RemoteColonyId, Error));
		}

		FCosmTileState& Tile(const FCosmTileId& Id) const
		{
			return Subsystem->FindBodyState(BodyName)->Tiles.FindChecked(Id);
		}

		bool AddBuilding(const FCosmTileId& Id, const FGuid& BuildingId, UBuildingDefinition& Definition)
		{
			FName PlacedColony;
			if (!Subsystem->PlaceBuilding(Planet, Id.CellIndex, BuildingId, Definition, PlacedColony, Error))
			{
				return false;
			}
			Subsystem->RegisterBuildingRecord(BodyName, Id, BuildingId, Definition);
			return true;
		}

		bool AddHousing()
		{
			UBuildingDefinition* Definition = MakeTestBuilding(Planet, true, 10.0);
			Definition->HousingCapacity = 12;
			return AddBuilding(Home, FGuid(1, 0, 0, 1), *Definition);
		}
	};

	const FCosmBuildingStatusView* FindBuildingStatus(const FCosmColonyDashboardView& View, const FGuid& BuildingId)
	{
		return View.DistrictBuildings.FindByPredicate(
			[&BuildingId](const FCosmBuildingStatusView& Status) { return Status.BuildingId == BuildingId; });
	}

	const FCosmResourceFlowView* FindResourceFlow(const FCosmColonyDashboardView& View, FName ResourceId)
	{
		return View.ResourceFlows.FindByPredicate(
			[ResourceId](const FCosmResourceFlowView& Flow) { return Flow.ResourceId == ResourceId; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyDesignationAndSpecializationTest,
	"CosmFoundry.Colony.Governance.DesignationAndSpecialization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyDesignationAndSpecializationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FColonyGovernanceFixture Fixture;
	if (!TestTrue(TEXT("Create districts and housing"), Fixture.Initialize() && Fixture.AddHousing()))
	{
		return false;
	}

	UCosmColonySubsystem& Colony = *Fixture.Subsystem;
	const FName BodyName = Fixture.BodyName;
	const FName ColonyId = Fixture.ColonyId;
	FString& Error = Fixture.Error;
	const FName Metal = TEXT("Metal");
	const FName Power = TEXT("Power");
	const FGuid MineId(2, 0, 0, 2);
	const FGuid IndustryId(2, 0, 0, 1);
	if (!TestTrue(TEXT("Claim and develop both districts"),
		Colony.ClaimTile(Fixture.Planet, Fixture.Neighbor.CellIndex, ColonyId, Error)
		&& Fixture.AddBuilding(Fixture.Home, MineId,
			*UCosmBuildManager::CreateStockBuilding(Fixture.Planet, TEXT("MetalMine")))
		&& Fixture.AddBuilding(Fixture.Neighbor, IndustryId,
			*UCosmBuildManager::CreateStockBuilding(Fixture.Planet, TEXT("ProductionZone")))))
	{
		return false;
	}
	Fixture.Tile(Fixture.Home).Inventory.Add(Metal, 90.0);
	Fixture.Tile(Fixture.Home).Inventory.Add(Power, 100.0);
	Fixture.Tile(Fixture.Home).DepositRemaining.Add(Metal, 100.0);
	Fixture.Tile(Fixture.Neighbor).Inventory.Add(Metal, 90.0);
	Fixture.Tile(Fixture.Neighbor).Inventory.Add(Power, 100.0);

	TestTrue(TEXT("Set workforce and verify job delegation"),
		Colony.SetColonyPopulation(BodyName, ColonyId, 4, 4, Error)
		&& Colony.RecordDelegationVerification(BodyName, ECosmDelegationDomain::Jobs, ColonyId, MineId)
		&& Colony.SetColonyDelegation(BodyName, ColonyId, ECosmDelegationDomain::Jobs, true, Error));

	FCosmTileId Target;
	FName BuildId;
	ECosmBlockReason Reason;
	auto CheckPlanAndJobs = [&](FName ExpectedBuilding, const FCosmTileId& ExpectedTile, int32 MineWorkers)
	{
		TestTrue(TEXT("The proposed build is valid and funded"), Colony.EvaluateNextDelegatedBuild(
			Fixture.Planet, ColonyId, Target, BuildId, Reason));
		TestEqual(TEXT("Next building definition"), BuildId, ExpectedBuilding);
		TestTrue(TEXT("Next build uses the expected district"), Target == ExpectedTile);

		Colony.SimulateEconomy(1.0);
		FCosmColonyDashboardView View;
		Colony.GetColonyDashboardView(Fixture.Planet, Fixture.Home.CellIndex, View);
		const FCosmBuildingStatusView* Mine = FindBuildingStatus(View, MineId);
		if (TestNotNull(TEXT("Mine status"), Mine))
		{
			TestEqual(TEXT("Mine workers"), Mine->AssignedWorkers, MineWorkers);
		}
		Colony.GetColonyDashboardView(Fixture.Planet, Fixture.Neighbor.CellIndex, View);
		const FCosmBuildingStatusView* Industry = FindBuildingStatus(View, IndustryId);
		if (TestNotNull(TEXT("Industry status"), Industry))
		{
			TestEqual(TEXT("Industry workers"), Industry->AssignedWorkers, 4 - MineWorkers);
		}
		TestEqual(TEXT("Job totals cover both districts"), View.TotalJobSlots, 8);
		TestEqual(TEXT("The colony has no idle workers"), View.FreeWorkers, 0);
	};

	TestTrue(TEXT("Set mining designation"), Colony.SetColonyDesignation(
		BodyName, ColonyId, ECosmColonyDesignation::MiningOutpost, Error));
	CheckPlanAndJobs(TEXT("MetalMine"), Fixture.Home, 4);

	FGuid LaneId;
	FGuid BatchId;
	Fixture.Tile(Fixture.Home).Inventory.Add(Metal, 80.0);
	if (!TestTrue(TEXT("Dispatch remote metal above the mining reserve"), Colony.CreateFreightLane(
			Fixture.Planet, Fixture.Home, Fixture.Remote, Metal, 20.0, 2.0, 2.0, 45.0, LaneId, Error)
		&& Colony.DispatchFreightBatch(BodyName, LaneId, true, BatchId, Reason, Error)))
	{
		return false;
	}
	TestEqual(TEXT("Mining stock after freight"), Fixture.Tile(Fixture.Home).Inventory.FindRef(Metal), 60.0);

	TestTrue(TEXT("Set industrial designation"), Colony.SetColonyDesignation(
		BodyName, ColonyId, ECosmColonyDesignation::IndustrialColony, Error));
	CheckPlanAndJobs(TEXT("ProductionZone"), Fixture.Home, 0);
	TestFalse(TEXT("Designation cannot bypass a freight reserve"), Colony.DispatchFreightBatch(
		BodyName, LaneId, true, BatchId, Reason, Error));
	TestTrue(TEXT("Freight reports insufficient available inputs"), Reason == ECosmBlockReason::InsufficientInputs);

	TestTrue(TEXT("Set extraction as a district specialization"),
		Colony.SetColonyDesignation(BodyName, ColonyId, ECosmColonyDesignation::None, Error)
		&& Colony.SetDistrictSpecialization(Fixture.Planet, Fixture.Home.CellIndex,
			ECosmDistrictSpecialization::Extraction, Error));
	CheckPlanAndJobs(TEXT("MetalMine"), Fixture.Home, 4);
	TestTrue(TEXT("Move the specialization to the industrial district"),
		Colony.SetDistrictSpecialization(Fixture.Planet, Fixture.Home.CellIndex, ECosmDistrictSpecialization::None, Error)
		&& Colony.SetDistrictSpecialization(Fixture.Planet, Fixture.Neighbor.CellIndex,
			ECosmDistrictSpecialization::Industry, Error));
	CheckPlanAndJobs(TEXT("ProductionZone"), Fixture.Neighbor, 0);
	TestEqual(TEXT("The earlier freight still arrives"), Fixture.Tile(Fixture.Remote).Inventory.FindRef(Metal), 20.0);

	TestTrue(TEXT("Pause automatic worker assignment"), Colony.SetColonyDelegation(
		BodyName, ColonyId, ECosmDelegationDomain::Jobs, false, Error));
	Colony.SimulateEconomy(1.0);
	FCosmColonyDashboardView ManualView;
	Colony.GetColonyDashboardView(Fixture.Planet, Fixture.Neighbor.CellIndex, ManualView);
	TestEqual(TEXT("Pausing jobs leaves unlocked workers idle"), ManualView.FreeWorkers, 4);

	Fixture.Tile(Fixture.Home).Inventory.Remove(Metal);
	Fixture.Tile(Fixture.Neighbor).Inventory.Remove(Metal);
	TestFalse(TEXT("The industrial plan cannot commit without build stock"), Colony.EvaluateNextDelegatedBuild(
		Fixture.Planet, ColonyId, Target, BuildId, Reason));
	TestTrue(TEXT("The plan explains the build stock shortage"), Reason == ECosmBlockReason::InsufficientBuildStock);

	// Give water the shared edge budget by clearing stock from the earlier checks.
	Fixture.Tile(Fixture.Home).Inventory.Reset();
	Fixture.Tile(Fixture.Neighbor).Inventory.Reset();
	Fixture.Tile(Fixture.Remote).Inventory.Reset();
	const FName Water = TEXT("Water");
	Fixture.Tile(Fixture.Home).Inventory.Add(Water, 10.0);
	TestTrue(TEXT("Set local reserve"), Colony.SetDistrictReserveFloor(
		Fixture.Planet, Fixture.Home.CellIndex, Water, 9.0, Error));
	Colony.GetRulesetForPlanet(Fixture.Planet)->AdjacentTransferPerSec = 10.0;
	Colony.SimulateEconomy(1.0);
	TestEqual(TEXT("Local transport leaves the district floor"),
		Fixture.Tile(Fixture.Home).Inventory.FindRef(Water), 9.0);
	TestEqual(TEXT("Only surplus water leaves the source"),
		Fixture.Tile(Fixture.Neighbor).Inventory.FindRef(Water) + Fixture.Tile(Fixture.Remote).Inventory.FindRef(Water),
		1.0);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmLegacyWorkforceTest,
	"CosmFoundry.Colony.Economy.LegacyWorkforce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmLegacyWorkforceTest::RunTest(const FString& Parameters)
{
	FColonyGovernanceFixture Fixture;
	if (!TestTrue(TEXT("Create the colony"), Fixture.Initialize())) { return false; }

	auto& Colony = *Fixture.Subsystem;
	UBuildingDefinition* Factory = MakeTestBuilding(Fixture.Planet, false, 10.0);
	Factory->BaseJobSlots = 2;
	Factory->ProductionPerSec.Add(TEXT("Parts"), 1.0);
	const FGuid FactoryId(4, 0, 0, 1);
	if (!TestTrue(TEXT("Place the factory"), Fixture.AddBuilding(Fixture.Home, FactoryId, *Factory))) { return false; }

	FCosmColonySnapshot Snapshot = Colony.CaptureSnapshot();
	// An older save has neither the workforce flag nor population.
	Snapshot.BodyStates[0].Colonies[0].bUsesWorkforce = false;
	Colony.RestoreSnapshot(Snapshot);
	Colony.RegisterBuildingRecord(Fixture.BodyName, Fixture.Home, FactoryId, *Factory);
	Colony.SimulateEconomy(1.0);
	TestEqual(TEXT("Restoring an old colony preserves production"),
		Fixture.Tile(Fixture.Home).Inventory.FindRef(TEXT("Parts")), 1.0);

	TestTrue(TEXT("An explicitly managed empty colony uses the workforce rules"),
		Colony.SetColonyPopulation(Fixture.BodyName, Fixture.ColonyId, 0, 0, Fixture.Error));
	Colony.SimulateEconomy(1.0);
	TestEqual(TEXT("An empty managed colony stops producing"),
		Fixture.Tile(Fixture.Home).Inventory.FindRef(TEXT("Parts")), 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmDelegateBuildStockTest,
	"CosmFoundry.Colony.Governance.DelegateBuildStock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmDelegateBuildStockTest::RunTest(const FString& Parameters)
{
	FColonyGovernanceFixture Fixture;
	if (!TestTrue(TEXT("Create a colony with a distant district"), Fixture.Initialize(false)
		&& Fixture.Subsystem->ClaimTile(Fixture.Planet, Fixture.Neighbor.CellIndex, Fixture.ColonyId, Fixture.Error)
		&& Fixture.Subsystem->ClaimTile(Fixture.Planet, Fixture.Remote.CellIndex, Fixture.ColonyId, Fixture.Error)))
	{
		return false;
	}
	auto& Colony = *Fixture.Subsystem;
	TestTrue(TEXT("Prefer the extraction district"),
		Colony.SetDistrictSpecialization(Fixture.Planet, Fixture.Home.CellIndex, ECosmDistrictSpecialization::Extraction, Fixture.Error));
	FCosmTileId Target;
	FName Building;
	ECosmBlockReason Reason;
	TestFalse(TEXT("No district can initially pay"), Colony.EvaluateNextDelegatedBuild(
		Fixture.Planet, Fixture.ColonyId, Target, Building, Reason));
	TestTrue(TEXT("The initial plan reports the preferred district and its stock shortage"),
		Target == Fixture.Home && Reason == ECosmBlockReason::InsufficientBuildStock);
	Fixture.Tile(Fixture.Remote).Inventory.Add(TEXT("Metal"), 100.0);
	TestTrue(TEXT("An affordable district can be chosen when the preferred district cannot pay"),
		Colony.EvaluateNextDelegatedBuild(Fixture.Planet, Fixture.ColonyId, Target, Building, Reason));
	TestTrue(TEXT("The eligible plan clears the stock shortage"), Target != Fixture.Home && Reason == ECosmBlockReason::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyVerifiedDelegationUnlockTest,
	"CosmFoundry.Colony.Governance.VerifiedDelegationUnlock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyVerifiedDelegationUnlockTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FColonyGovernanceFixture Fixture;
	if (!TestTrue(TEXT("Create districts and housing"), Fixture.Initialize() && Fixture.AddHousing()))
	{
		return false;
	}

	UCosmColonySubsystem& Colony = *Fixture.Subsystem;
	const FName BodyName = Fixture.BodyName;
	const FName ColonyId = Fixture.ColonyId;
	FString& Error = Fixture.Error;
	const FName Metal = TEXT("Metal");
	const FGuid FirstEvidence(3, 0, 0, 1);
	const FGuid LaterEvidence(3, 0, 0, 2);
	for (ECosmDelegationDomain Domain : { ECosmDelegationDomain::Construction, ECosmDelegationDomain::Jobs,
		ECosmDelegationDomain::Freight, ECosmDelegationDomain::Migration })
	{
		TestFalse(TEXT("Delegation is locked before manual verification"),
			Colony.SetColonyDelegation(BodyName, ColonyId, Domain, true, Error));
		TestTrue(TEXT("An unverified domain can be disabled"),
			Colony.SetColonyDelegation(BodyName, ColonyId, Domain, false, Error));
	}

	TestTrue(TEXT("Record manual construction"), Colony.RecordDelegationVerification(
		BodyName, ECosmDelegationDomain::Construction, ColonyId, FirstEvidence));
	const uint64 VerifiedRevision = Colony.GetStateRevision();
	TestTrue(TEXT("Repeated verification succeeds"), Colony.RecordDelegationVerification(
		BodyName, ECosmDelegationDomain::Construction, ColonyId, LaterEvidence));
	TestEqual(TEXT("Repeated verification leaves revision unchanged"), Colony.GetStateRevision(), VerifiedRevision);
	TestTrue(TEXT("Delegate construction and jobs after manual verification"),
		Colony.RecordDelegationVerification(BodyName, ECosmDelegationDomain::Jobs, ColonyId, LaterEvidence)
		&& Colony.SetColonyDelegation(BodyName, ColonyId, ECosmDelegationDomain::Jobs, true, Error)
		&& Colony.SetColonyDelegation(BodyName, ColonyId, ECosmDelegationDomain::Construction, true, Error));
	TestTrue(TEXT("Set full housing and an industrial designation"),
		Colony.SetColonyPopulation(BodyName, ColonyId, 12, 4, Error)
		&& Colony.SetColonyDesignation(BodyName, ColonyId, ECosmColonyDesignation::IndustrialColony, Error));

	Fixture.Tile(Fixture.Home).Inventory.Add(Metal, 200.0);
	FGuid LaneId;
	FGuid BatchId;
	ECosmBlockReason Reason;
	if (!TestTrue(TEXT("Dispatch manual freight"), Colony.CreateFreightLane(Fixture.Planet,
			Fixture.Home, Fixture.Remote, Metal, 20.0, 2.0, 2.0, 0.0, LaneId, Error)
		&& Colony.DispatchFreightBatch(BodyName, LaneId, true, BatchId, Reason, Error)))
	{
		return false;
	}

	Colony.SimulateEconomy(1.0);
	TestFalse(TEXT("Departed freight has yet to verify delegation"), Colony.IsDelegationVerified(
		BodyName, ECosmDelegationDomain::Freight, ColonyId));
	TestEqual(TEXT("Housing is built first"), Colony.GetColonyHousingCapacity(BodyName, ColonyId), 28);
	TestEqual(TEXT("One construction commits"), Fixture.Tile(Fixture.Home).Buildings.Num(), 2);
	FCosmColonyDashboardView View;
	Colony.GetColonyDashboardView(Fixture.Planet, Fixture.Home.CellIndex, View);
	const FCosmBuildingStatusView* Habitat = View.DistrictBuildings.FindByPredicate(
		[](const FCosmBuildingStatusView& Status) { return Status.DefinitionId == TEXT("Habitat"); });
	const FGuid HabitatId = Habitat ? Habitat->BuildingId : FGuid();
	TestTrue(TEXT("Delegated housing appears in the dashboard"), HabitatId.IsValid());

	Colony.SimulateEconomy(1.0);
	TestTrue(TEXT("Manual arrival unlocks freight"), Colony.IsDelegationVerified(
		BodyName, ECosmDelegationDomain::Freight, ColonyId));
	TestTrue(TEXT("Enable verified freight"), Colony.SetFreightLaneAuto(BodyName, LaneId, true, Error));
	Colony.SimulateEconomy(2.0);
	TestEqual(TEXT("Automatic freight is in transit"), Colony.GetBodySummary(BodyName).InTransitUnits, 20.0);
	TestEqual(TEXT("Construction observes its cooldown"), Fixture.Tile(Fixture.Home).Buildings.Num(), 2);

	const FCosmColonySnapshot Snapshot = Colony.CaptureSnapshot();
	Colony.RestoreSnapshot(Snapshot);
	Colony.GetColonyDashboardView(Fixture.Planet, Fixture.Home.CellIndex, View);
	TestTrue(TEXT("Construction verification and delegation survive restore"),
		View.bConstructionVerified && View.bConstructionDelegated);
	TestTrue(TEXT("Job verification and delegation survive restore"), View.bJobsVerified && View.bJobsDelegated);
	TestTrue(TEXT("Freight verification and delegation survive restore"), View.bFreightVerified && View.bFreightDelegated);
	TestNotNull(TEXT("The committed habitat is restored"), FindBuildingStatus(View, HabitatId));
	const FCosmBodyColonyState* Body = Colony.FindBodyState(BodyName);
	const FCosmDelegationReceipt* Receipt = Body->VerificationReceipts.FindByPredicate(
		[](const FCosmDelegationReceipt& Entry) { return Entry.Domain == ECosmDelegationDomain::Construction; });
	if (TestNotNull(TEXT("Restored construction receipt"), Receipt))
	{
		TestEqual(TEXT("Repeated verification preserves the first evidence"), Receipt->EvidenceId, FirstEvidence);
	}
	TestEqual(TEXT("Exactly one receipt per domain and scope"), Body->VerificationReceipts.Num(), 4);
	TestEqual(TEXT("Restored cargo remains in transit"), View.TotalInTransitUnits, 20.0);

	for (ECosmDelegationDomain Domain : { ECosmDelegationDomain::Construction,
		ECosmDelegationDomain::Jobs, ECosmDelegationDomain::Freight })
	{
		TestTrue(TEXT("Pause a verified domain"), Colony.SetColonyDelegation(BodyName, ColonyId, Domain, false, Error));
	}
	TestEqual(TEXT("Pausing freight preserves committed cargo"), Colony.GetBodySummary(BodyName).InTransitUnits, 20.0);
	Colony.SimulateEconomy(12.0);
	TestEqual(TEXT("Committed freight still arrives"), Fixture.Tile(Fixture.Remote).Inventory.FindRef(Metal), 40.0);
	TestEqual(TEXT("Paused freight sends nothing new"), Colony.GetBodySummary(BodyName).InTransitUnits, 0.0);
	TestEqual(TEXT("Paused construction adds nothing"), Fixture.Tile(Fixture.Home).Buildings.Num(), 2);
	TestTrue(TEXT("Resume verified construction"), Colony.SetColonyDelegation(
		BodyName, ColonyId, ECosmDelegationDomain::Construction, true, Error));
	Colony.SimulateEconomy(1.0);
	TestEqual(TEXT("Resumed construction commits the funded follow-up"), Fixture.Tile(Fixture.Home).Buildings.Num(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyWorkforceAndProductionMethodsTest,
	"CosmFoundry.Colony.Economy.WorkforceAndProductionMethods",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyWorkforceAndProductionMethodsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FColonyGovernanceFixture Fixture;
	if (!TestTrue(TEXT("Create districts and housing"), Fixture.Initialize() && Fixture.AddHousing()))
	{
		return false;
	}
	UCosmColonySubsystem& Colony = *Fixture.Subsystem;
	const FName BodyName = Fixture.BodyName;
	const FName ColonyId = Fixture.ColonyId;
	FString& Error = Fixture.Error;
	const FName Power = TEXT("Power");
	const FName Water = TEXT("Water");
	const FName Metal = TEXT("Metal");
	const FGuid WaterId(2, 0, 0, 1);
	const FGuid MineId(2, 0, 0, 2);
	if (!TestTrue(TEXT("Place extractor and mine"),
		Fixture.AddBuilding(Fixture.Home, WaterId,
			*UCosmBuildManager::CreateStockBuilding(Fixture.Planet, TEXT("WaterExtractor")))
		&& Fixture.AddBuilding(Fixture.Home, MineId,
			*UCosmBuildManager::CreateStockBuilding(Fixture.Planet, TEXT("MetalMine")))))
	{
		return false;
	}
	FCosmTileState& Tile = Fixture.Tile(Fixture.Home);
	Tile.DepositRemaining.Add(Metal, 100.0);
	Tile.DepositRemaining.Add(Water, 100.0);
	TestEqual(TEXT("Active structures provide housing"), Colony.GetColonyHousingCapacity(BodyName, ColonyId), 12);
	TestFalse(TEXT("Employable population cannot exceed residents"),
		Colony.SetColonyPopulation(BodyName, ColonyId, 3, 4, Error));
	TestTrue(TEXT("Set the working population"), Colony.SetColonyPopulation(BodyName, ColonyId, 9, 4, Error));
	TestFalse(TEXT("Berths cannot exceed vacant housing"), Colony.ReserveArrivalBerths(BodyName, ColonyId, 4, Error));
	TestTrue(TEXT("Reserve the last three berths"), Colony.ReserveArrivalBerths(BodyName, ColonyId, 3, Error));
	TestFalse(TEXT("Unreserved arrivals cannot displace a reservation"),
		Colony.AdmitCrewBatch(BodyName, ColonyId, 1, 0, false, Error));
	TestTrue(TEXT("Admit two using reserved berths"), Colony.AdmitCrewBatch(BodyName, ColonyId, 2, 0, true, Error));
	FCosmColonyDashboardView View;
	Colony.GetColonyDashboardView(Fixture.Planet, Fixture.Home.CellIndex, View);
	TestEqual(TEXT("Admission adds two residents"), View.Population.ResidentPop, 11);
	TestEqual(TEXT("Admission consumes only the berths used"), View.Population.ReservedArrivalBerths, 1);
	TestTrue(TEXT("Release the last berth"), Colony.ReleaseArrivalBerths(BodyName, ColonyId, 1));
	TestFalse(TEXT("Admission cannot overfill housing"), Colony.AdmitCrewBatch(BodyName, ColonyId, 2, 0, false, Error));

	auto Step = [&](double PowerStock, int32 Workers, int32 Required, ECosmBlockReason Reason,
		double ExpectedDemand, double ExpectedMetalOutput)
	{
		Tile.Inventory.Add(Power, PowerStock);
		Colony.SimulateEconomy(1.0);
		Colony.GetColonyDashboardView(Fixture.Planet, Fixture.Home.CellIndex, View);
		const FCosmBuildingStatusView* Extractor = FindBuildingStatus(View, WaterId);
		const FCosmBuildingStatusView* Mine = FindBuildingStatus(View, MineId);
		const FCosmResourceFlowView* PowerFlow = FindResourceFlow(View, Power);
		const FCosmResourceFlowView* MetalFlow = FindResourceFlow(View, Metal);
		if (TestNotNull(TEXT("Extractor status"), Extractor) && TestNotNull(TEXT("Mine status"), Mine)
			&& TestNotNull(TEXT("Power flow"), PowerFlow) && TestNotNull(TEXT("Metal flow"), MetalFlow))
		{
			TestEqual(TEXT("Life support receives first access to workers"), Extractor->AssignedWorkers, 2);
			TestEqual(TEXT("Assigned mine workers"), Mine->AssignedWorkers, Workers);
			TestEqual(TEXT("Required mine workers"), Mine->RequiredWorkers, Required);
			TestTrue(TEXT("Mine block reason"), Mine->BlockReason == Reason);
			TestEqual(TEXT("District power demand"), PowerFlow->DemandPerSec, ExpectedDemand);
			TestEqual(TEXT("Actual mine output"), MetalFlow->ActualOutputPerSec, ExpectedMetalOutput);
		}
	};

	Step(10.0, 0, 4, ECosmBlockReason::InsufficientWorkers, 1.0, 0.0);
	TestEqual(TEXT("Manual mode leaves unlocked labor idle"), View.FreeWorkers, 2);
	TestFalse(TEXT("Reject invalid worker cap"), Colony.SetBuildingJobPolicy(BodyName, MineId, 50, 4, -2, Error));
	TestTrue(TEXT("Lock four workers and cap the mine at one"),
		Colony.SetBuildingJobPolicy(BodyName, MineId, 50, 4, 1, Error));
	Step(0.0, 1, 4, ECosmBlockReason::InsufficientPower, 1.25, 0.0);
	TestEqual(TEXT("Power shortages put Solar first"), View.NextDelegatedBuildId, FName(TEXT("Solar")));
	TestTrue(TEXT("Remove the mine cap"), Colony.SetBuildingJobPolicy(BodyName, MineId, 50, 4, -1, Error));
	Step(10.0, 2, 4, ECosmBlockReason::None, 1.5, 0.5);

	TestFalse(TEXT("Reject an unknown production method"), Colony.SetBuildingProductionMethod(
		BodyName, MineId, TEXT("missing_method"), Error));
	TestTrue(TEXT("Select automated mining"), Colony.SetBuildingProductionMethod(
		BodyName, MineId, TEXT("high_power_mining"), Error));
	Step(3.0, 2, 2, ECosmBlockReason::InsufficientPower, 4.0, 0.0);
	Step(4.0, 2, 2, ECosmBlockReason::None, 4.0, 1.0);
	TestEqual(TEXT("The automated recipe draws three power after life support"), Tile.Inventory.FindRef(Power), 0.0);
	TestTrue(TEXT("Return to standard mining"), Colony.SetBuildingProductionMethod(
		BodyName, MineId, TEXT("standard"), Error));
	Step(2.0, 2, 4, ECosmBlockReason::None, 1.5, 0.5);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmColonyRemoteFreightDelegationTest,
	"CosmFoundry.Colony.Logistics.RemoteFreightDelegation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyRemoteFreightDelegationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FColonyGovernanceFixture Fixture;
	if (!TestTrue(TEXT("Create remote districts without buildings or routes"), Fixture.Initialize()))
	{
		return false;
	}
	UCosmColonySubsystem& Colony = *Fixture.Subsystem;
	const FName BodyName = Fixture.BodyName;
	const FName Metal = TEXT("Metal");
	FString& Error = Fixture.Error;
	FCosmTileState& Source = Fixture.Tile(Fixture.Home);
	FCosmTileState& Destination = Fixture.Tile(Fixture.Remote);
	const double Capacity = Colony.GetTileStorageCapacity(Fixture.Planet, Fixture.Remote.CellIndex, Metal);
	Source.Inventory.Add(Metal, 100.0);
	Destination.Inventory.Add(Metal, Capacity - 5.0);

	FGuid LaneId;
	const FGuid HoldId(4, 0, 0, 1);
	if (!TestTrue(TEXT("Register lane and hold stock for other work"),
		Colony.CreateFreightLane(Fixture.Planet, Fixture.Home, Fixture.Remote,
			Metal, 20.0, 2.0, 3.0, 30.0, LaneId, Error)
		&& Colony.ReserveStock(Fixture.Planet, Fixture.Home.CellIndex, HoldId,
			TEXT("Test"), { { Metal, 25.0 } }, Error)))
	{
		return false;
	}
	const FName LaneScope(*LaneId.ToString(EGuidFormats::Digits));
	FGuid BatchId;
	ECosmBlockReason Reason;
	TestFalse(TEXT("Automatic freight is locked"), Colony.SetFreightLaneAuto(BodyName, LaneId, true, Error));
	TestFalse(TEXT("Direct automatic dispatch also checks verification"), Colony.DispatchFreightBatch(
		BodyName, LaneId, false, BatchId, Reason, Error));
	TestTrue(TEXT("Direct dispatch reports the delegation lock"), Reason == ECosmBlockReason::DelegationLocked);

	if (!TestTrue(TEXT("Dispatch the manual batch"), Colony.DispatchFreightBatch(
		BodyName, LaneId, true, BatchId, Reason, Error)))
	{
		return false;
	}
	TestEqual(TEXT("Departure debits source stock"), Source.Inventory.FindRef(Metal), 80.0);
	TestEqual(TEXT("Cargo is tracked before arrival"), Colony.GetBodySummary(BodyName).InTransitUnits, 20.0);
	Colony.SimulateEconomy(2.0);
	TestEqual(TEXT("The first batch fills the available room"), Destination.Inventory.FindRef(Metal), Capacity);
	TestEqual(TEXT("Unloaded remainder stays in transit"), Colony.GetBodySummary(BodyName).InTransitUnits, 15.0);
	TestFalse(TEXT("Partial unloading does not verify the lane"), Colony.IsDelegationVerified(
		BodyName, ECosmDelegationDomain::Freight, LaneScope));
	TestFalse(TEXT("A partially delivered lane cannot be delegated"), Colony.SetFreightLaneAuto(
		BodyName, LaneId, true, Error));

	Destination.Inventory.Remove(Metal);
	Colony.SimulateEconomy(1.0);
	TestEqual(TEXT("The manual remainder delivers when room opens"), Destination.Inventory.FindRef(Metal), 15.0);
	TestTrue(TEXT("Completed manual arrival verifies lane and colony"),
		Colony.IsDelegationVerified(BodyName, ECosmDelegationDomain::Freight, LaneScope)
		&& Colony.IsDelegationVerified(BodyName, ECosmDelegationDomain::Freight, Fixture.ColonyId));
	TestTrue(TEXT("Enable automatic dispatch after delivery"), Colony.SetFreightLaneAuto(
		BodyName, LaneId, true, Error));

	Colony.SimulateEconomy(1.0);
	TestEqual(TEXT("Delegation dispatches automatically"), Source.Inventory.FindRef(Metal), 60.0);
	TestFalse(TEXT("Another automatic batch waits for cooldown"), Colony.DispatchFreightBatch(
		BodyName, LaneId, false, BatchId, Reason, Error));
	TestTrue(TEXT("Cooldown reports lane capacity"), Reason == ECosmBlockReason::LaneCapacityFull);
	Colony.SimulateEconomy(3.0);
	TestEqual(TEXT("The automatic batch arrives"), Destination.Inventory.FindRef(Metal), 35.0);
	TestEqual(TEXT("The next attempted departure preserves holds and reserve"), Source.Inventory.FindRef(Metal), 60.0);

	FCosmColonyDashboardView View;
	Colony.GetColonyDashboardView(Fixture.Planet, Fixture.Home.CellIndex, View);
	if (TestEqual(TEXT("The source has one freight lane"), View.FreightLanes.Num(), 1))
	{
		TestTrue(TEXT("Cooldown elapsed but available stock is insufficient"),
			View.FreightLanes[0].LastBlockReason == ECosmBlockReason::InsufficientInputs);
	}
	const FCosmResourceFlowView* Flow = FindResourceFlow(View, Metal);
	if (TestNotNull(TEXT("Metal flow at source"), Flow))
	{
		TestEqual(TEXT("The dashboard reports the original hold"), Flow->Held, 25.0);
		TestEqual(TEXT("Available stock excludes the hold"), Flow->Available, 35.0);
	}

	Source.Inventory.Add(Metal, 75.0);
	Destination.Inventory.Add(Metal, Capacity);
	Colony.SimulateEconomy(3.0);
	TestEqual(TEXT("Departure leaves the hold plus the reserve"), Source.Inventory.FindRef(Metal), 55.0);
	TestEqual(TEXT("A full destination retains the entire batch"), Colony.GetBodySummary(BodyName).InTransitUnits, 20.0);
	Colony.GetColonyDashboardView(Fixture.Planet, Fixture.Remote.CellIndex, View);
	if (TestEqual(TEXT("The destination sees its incoming lane"), View.FreightLanes.Num(), 1))
	{
		TestTrue(TEXT("The lane reports destination saturation"),
			View.FreightLanes[0].LastBlockReason == ECosmBlockReason::DestinationFull);
		TestEqual(TEXT("Lane transit amount matches body totals"), View.FreightLanes[0].InTransitAmount, 20.0);
	}

	TestTrue(TEXT("Pause automatic departures"), Colony.SetFreightLaneAuto(BodyName, LaneId, false, Error));
	Destination.Inventory.Add(Metal, Capacity - 7.0);
	Colony.SimulateEconomy(1.0);
	TestEqual(TEXT("Seven units deliver while the lane is paused"), Destination.Inventory.FindRef(Metal), Capacity);
	TestEqual(TEXT("Thirteen units remain queued"), Colony.GetBodySummary(BodyName).InTransitUnits, 13.0);
	Destination.Inventory.Remove(Metal);
	Colony.SimulateEconomy(1.0);
	TestEqual(TEXT("The remainder arrives without loss"), Destination.Inventory.FindRef(Metal), 13.0);
	TestEqual(TEXT("The final transit balance is zero"), Colony.GetBodySummary(BodyName).InTransitUnits, 0.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
