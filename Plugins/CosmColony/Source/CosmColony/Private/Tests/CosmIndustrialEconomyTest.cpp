#include "CosmColonySubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmBuildManager.h"
#include "CosmHexGrid.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmIndustrialLedgerTest,
	"CosmFoundry.Colony.Industry.GovernanceAndFreight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmIndustrialLedgerTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Industrial test world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Planet = World->SpawnActor<ACosmPlanetActor>();
	auto* Econ = World->GetSubsystem<UCosmColonySubsystem>();
	if (!Planet || !Econ) { return false; }
	auto* Definition = NewObject<UPlanetDefinition>(World);
	Definition->DisplayName = FText::FromString(TEXT("IndustryTest"));
	Definition->RadiusMeters = 2000000.;
	Definition->ColonyTileSpanM = 38000.;
	Definition->bHasOcean = false;
	Planet->FarShell = nullptr;
	Planet->InitWithDefinition(Definition);
	Econ->RegisterPlanet(*Planet);
	const auto* Grid = Econ->GetGrid(Planet);
	if (!Grid) { return false; }
	const FCosmTileId Home{ Grid->GetFrequency(), 0 }, Pit{ Grid->GetFrequency(), 1 };
	const auto Body = Econ->GetBodyName(Planet);
	auto Make = [World](FName Id) { return UCosmBuildManager::CreateStockBuilding(World, Id); };
	const TArray<const UBuildingDefinition*> HomeKit{ Make(TEXT("Habitat")), Make(TEXT("Solar")),
		Make(TEXT("WaterExtractor")), Make(TEXT("TransportLauncher")), Make(TEXT("ProductionZone")), Make(TEXT("ResearchLab")) };
	const TArray<const UBuildingDefinition*> PitKit{ Make(TEXT("Habitat")), Make(TEXT("Solar")),
		Make(TEXT("Mine")), Make(TEXT("TransportLauncher")) };
	FName Base, Camp;
	FString Error;
	if (!Econ->DeployDistrict(Planet, Home, HomeKit, 16, Base, Error) || !Econ->EnableIndustrialEconomy(Body, Base, true)
		|| !Econ->DeployDistrict(Planet, Pit, PitKit, 1, Camp, Error) || !Econ->EnableIndustrialEconomy(Body, Camp, false))
	{
		AddError(Error);
		return false;
	}
	auto* Source = Econ->GetTileState(Planet, Pit.CellIndex);
	auto* Depot = Econ->GetTileState(Planet, Home.CellIndex);
	const FGuid Rig = Source->Buildings[2], Dispatch = Source->Buildings[3], Habitat = Depot->Buildings[0];
	Source->DepositRemaining.Add(TEXT("Metal"), 2000.);
	Econ->EnableIndustrialEconomy(Body, Base, true);
	TestEqual(TEXT("Exactly twelve commodities"), Econ->Commodities().Num(), 12);
	TestEqual(TEXT("No duplicate starter grant"), Depot->Inventory.FindRef(TEXT("Propellant")), 150.);
	TestEqual(TEXT("No free metal"), Depot->Inventory.FindRef(TEXT("Metal")), 0.);
	TestEqual(TEXT("Training uses existing residents"), Econ->FindColony(Planet, Base)->Population.Technicians, 2);
	FCosmMethodPreview Preview;
	TestTrue(TEXT("Preview automated mining"), Econ->PreviewProductionMethod(Body, Rig, TEXT("high_power_mining"), Preview));
	TestEqual(TEXT("Fewer total positions"), Preview.WorkerDelta, -2);
	TestEqual(TEXT("One specialist"), Preview.TechnicianDelta, 1);
	TestEqual(TEXT("Two extra power units"), Preview.PowerDelta, 2.);
	TestTrue(TEXT("Advanced method requires research"), Preview.BlockReason == ECosmBlockReason::InsufficientResearch);
	TestFalse(TEXT("Cannot bypass technology gate"), Econ->SetBuildingProductionMethod(Body, Rig, TEXT("high_power_mining"), Error));
	Econ->SimulateEconomy(100.);
	const double Points = Depot->Inventory.FindRef(TEXT("Research"));
	TestTrue(TEXT("Home research unlocks the remote method but does not train the crew"),
		Econ->PreviewProductionMethod(Body, Rig, TEXT("high_power_mining"), Preview)
		&& Preview.BlockReason == ECosmBlockReason::InsufficientTechnicians
		&& Preview.ResearchAvailable >= 60.);
	TestTrue(TEXT("Switching after unlock is a player decision"),
		Econ->SetBuildingProductionMethod(Body, Rig, TEXT("high_power_mining"), Error)
		&& Econ->SetBuildingProductionMethod(Body, Rig, TEXT("standard"), Error));
	TestEqual(TEXT("Mission research protected"), Depot->Inventory.FindRef(TEXT("Research")), Points);
	TestEqual(TEXT("One worker at quarter capacity"), Source->Inventory.FindRef(TEXT("Metal")), 50.);
	FGuid Lane, Again, Batch;
	ECosmBlockReason Block;
	TestTrue(TEXT("Found freight lane"), Econ->CreateFreightLane(Planet, Pit, Home, TEXT("Metal"), 20., 10., 20., 0., Lane, Error));
	TestTrue(TEXT("Same endpoints resolve to one lane"), Econ->CreateFreightLane(Planet, Pit, Home,
		TEXT("Metal"), 20., 10., 20., 0., Again, Error) && Again == Lane);
	Econ->SetBuildingJobPolicy(Body, Dispatch, 0, 0, 0, Error);
	TestFalse(TEXT("Closed depot blocks dispatch"), Econ->DispatchFreightBatch(Body, Lane, true, Batch, Block, Error));
	TestTrue(TEXT("Policy knowledge shared"), Econ->IsDelegationVerified(Body, ECosmDelegationDomain::Jobs, Base));
	Econ->SetBuildingJobPolicy(Body, Dispatch, 0, 1, -1, Error);
	if (!TestTrue(TEXT("Miner changes shift"), Econ->DispatchFreightBatch(Body, Lane, true, Batch, Block, Error)))
	{
		AddError(Error);
		return false;
	}
	TestFalse(TEXT("No manual cooldown bypass"), Econ->DispatchFreightBatch(Body, Lane, true, Batch, Block, Error));
	TestFalse(TEXT("No verification before unloading"), Econ->SetFreightLaneAuto(Body, Lane, true, Error));
	Econ->SimulateEconomy(10.);
	TestEqual(TEXT("One shift lost to shipping"), Source->Inventory.FindRef(TEXT("Metal")), 34.5);
	TestEqual(TEXT("Incoming material cannot be consumed retroactively"), Depot->Inventory.FindRef(TEXT("Parts")), 0.);
	TestEqual(TEXT("Entire manual cargo delivered"), Depot->Inventory.FindRef(TEXT("Metal")), 20.);
	TestTrue(TEXT("Physical receipt allows delegation"), Econ->SetFreightLaneAuto(Body, Lane, true, Error));
	TestTrue(TEXT("Preflight does not debit stock"), Econ->CanExpandBuilding(Body, Habitat, Error)
		&& Depot->Inventory.FindRef(TEXT("Metal")) == 20.);
	TestTrue(TEXT("Manual expansion"), Econ->ExpandBuilding(Body, Habitat, Error));
	TestFalse(TEXT("Pending expansion cannot double charge"), Econ->ExpandBuilding(Body, Habitat, Error));
	TestEqual(TEXT("One expansion paid for"), Depot->Inventory.FindRef(TEXT("Metal")), 5.);
	Econ->SimulateEconomy(15.);
	TestEqual(TEXT("Beds unavailable until completion"), Econ->GetColonyHousingCapacity(Body, Base), 16);
	auto Saved = Econ->CaptureSnapshot();
	TArray<uint8> Bytes;
	FMemoryWriter Write(Bytes);
	FCosmColonySnapshot::StaticStruct()->SerializeItem(Write, &Saved, nullptr);
	FMemoryReader Read(Bytes);
	FCosmColonySnapshot Restored;
	FCosmColonySnapshot::StaticStruct()->SerializeItem(Read, &Restored, nullptr);
	Econ->RestoreSnapshot(Restored);
	Econ->SimulateEconomy(15.);
	TestEqual(TEXT("Construction resumes after archive restore"), Econ->GetColonyHousingCapacity(Body, Base), 32);
	TestTrue(TEXT("Auto metal delivered"), Econ->FindBodyState(Body)->FreightLanes[0].AutomaticDeliveryUnits >= 20.);
	TestTrue(TEXT("Industrial processing uses actual delivery"),
		Econ->GetTileState(Planet, Home.CellIndex)->ProducedUnits.FindRef(TEXT("Parts")) >= 15.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmIndustrialTimeTest,
	"CosmFoundry.Colony.Industry.WarpAndDemography",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmIndustrialTimeTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Industrial test world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Econ = World->GetSubsystem<UCosmColonySubsystem>();
	if (!Econ) { return false; }
	const FName Body(TEXT("TimeTest"));
	const FCosmTileId Site{ 1, 0 };
	FCosmBodyColonyState Initial;
	Initial.BodyName = Body;
	Initial.SettledUniverseTimeSec = 123.;
	auto& Colony = Initial.Colonies.AddDefaulted_GetRef();
	Colony.BodyName = Colony.ColonyId = Body;
	Colony.bIndustrialEconomy = Colony.bUsesWorkforce = true;
	Colony.Population.EmployablePop = 3;
	Colony.Population.ResidentPop = 4;
	Colony.Population.MaturityEconomySec.Add(180.);
	Colony.Industry.Education = 2;
	Colony.Tiles.Add(Site);
	auto& Tile = Initial.Tiles.Add(Site);
	Tile.Id = Site;
	Tile.ColonyId = Body;
	Tile.bBreathable = true;
	Tile.Inventory.Add(TEXT("Water"), 500.);
	Tile.Inventory.Add(TEXT("Food"), 40.);
	const FGuid House(1, 1, 1, 1);
	Tile.Buildings.Add(House);
	Tile.DelegatedBuildingDefinitions.Add(House, TEXT("Habitat"));
	Econ->RestoreBodyStates({ Initial });
	Econ->SimulateEconomy(600., 16);
	TestEqual(TEXT("Steady production settles beyond the per-second budget"), Econ->SettledUniverseSec(), 723.);
	Econ->SimulateEconomy(4200.);
	const auto Fast = *Econ->FindBodyState(Body);
	TestEqual(TEXT("Child matures once"), Fast.Colonies[0].Population.EmployablePop, 4);
	TestEqual(TEXT("No new residents from training"), Fast.Colonies[0].Population.ResidentPop, 4);
	TestEqual(TEXT("Basic education works without existing specialists"), Fast.Colonies[0].Population.Technicians, 1);
	Econ->RestoreBodyStates({ Initial });
	for (int32 Index = 0; Index < 4800; ++Index)
	{
		Econ->SimulateEconomy(1.);
		if (Index == 2501) { Econ->RestoreSnapshot(Econ->CaptureSnapshot()); }
	}
	auto& Slow = *Econ->FindBodyState(Body);
	TestEqual(TEXT("No lost time"), Slow.SettledUniverseTimeSec, Fast.SettledUniverseTimeSec);
	for (const auto& Item : Fast.Tiles.FindChecked(Site).Inventory)
	{
		TestTrue(*FString::Printf(TEXT("Equivalent %s after warp and reload"), *Item.Key.ToString()),
			FMath::IsNearlyEqual(Item.Value, Slow.Tiles.FindChecked(Site).Inventory.FindRef(Item.Key), 1.e-7));
	}
	Slow.Tiles.FindChecked(Site).Inventory.Remove(TEXT("Food"));
	Econ->SimulateEconomy(60.);
	TestTrue(TEXT("Supply shortfall suspends exports"), Slow.Colonies[0].bLifeSupportShortage
		&& Econ->GetExportableStock(Body, Site, TEXT("Water")) == 0.);
	TestEqual(TEXT("No unexplained deaths"), Slow.Colonies[0].Population.ResidentPop, 4);
	Slow.Tiles.FindChecked(Site).Inventory.Add(TEXT("Food"), 20.);
	Econ->SimulateEconomy(60.);
	TestFalse(TEXT("Supplies restore work"), Slow.Colonies[0].bLifeSupportShortage);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmIndustrialOutpostTest,
	"CosmFoundry.Colony.Industry.LunarMining",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmIndustrialOutpostTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Outpost test world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Planet = World->SpawnActor<ACosmPlanetActor>();
	auto* Econ = World->GetSubsystem<UCosmColonySubsystem>();
	if (!Planet || !Econ) { return false; }
	auto* Definition = NewObject<UPlanetDefinition>(World);
	Definition->DisplayName = FText::FromString(TEXT("OutpostTest"));
	Definition->RadiusMeters = 2000000.;
	Definition->ColonyTileSpanM = 38000.;
	Definition->bHasOcean = false;
	Definition->ColonyRulesetId = TEXT("airless");
	Definition->Atmosphere.bHasAtmosphere = false;
	Planet->FarShell = nullptr;
	Planet->InitWithDefinition(Definition);
	Econ->RegisterPlanet(*Planet);
	const auto* Grid = Econ->GetGrid(Planet);
	if (!Grid) { return false; }
	const auto Body = Econ->GetBodyName(Planet);
	const FName Ore(TEXT("RareMinerals"));
	auto Make = [World](FName Id) { return UCosmBuildManager::CreateStockBuilding(World, Id); };
	const TArray<const UBuildingDefinition*> Kit{ Make(TEXT("Habitat")), Make(TEXT("Solar")),
		Make(TEXT("AirRecycler")), Make(TEXT("TransportLauncher")), Make(TEXT("Mine")), Make(TEXT("RareMine")) };
	FCosmTileId Rich, Barren;
	for (int32 I = 0; I < FMath::Min(Grid->GetCellCount(), 200) && (!Rich.IsValid() || !Barren.IsValid()); ++I)
	{
		FCosmTileAttributes Attr;
		if (!Econ->GetTileAttributes(Planet, I, Attr) || Attr.BuildableFraction <= 0.) { continue; }
		const bool bHasOre = Attr.Deposits.ContainsByPredicate([Ore](const auto& D) { return D.ResourceId == Ore; });
		if (bHasOre) { Rich = Attr.Id; }
		else { Barren = Attr.Id; }
	}
	if (!TestTrue(TEXT("Airless survey distinguishes deposits"), Rich.IsValid() && Barren.IsValid())) { return false; }
	FName Id;
	FString Error;
	TestFalse(TEXT("No deployment on missing ore"), Econ->DeployDistrict(Planet, Barren, Kit, 1, Id, Error));
	TestEqual(TEXT("Invalid site leaves no colony"), Econ->GetBodySummary(Body).ColonyCount, 0);
	for (int32 Crew = 1; Crew <= 3; ++Crew)
	{
		Econ->ClearColonyState();
		if (!Econ->DeployDistrict(Planet, Rich, Kit, Crew, Id, Error) || !Econ->EnableIndustrialEconomy(Body, Id, false))
		{
			AddError(Error);
			return false;
		}
		auto* District = Econ->GetTileState(Planet, Rich.CellIndex);
		// A lunar expedition brings the actual small landed manifest.
		District->Inventory.Add(TEXT("Water"), 1.);
		District->Inventory.Add(TEXT("Food"), 4.);
		District->Inventory.Add(TEXT("Air"), 2.);
		const double Reserve = District->DepositRemaining.FindRef(Ore);
		Econ->SimulateEconomy(300.);
		TestTrue(TEXT("Small expedition can fill the return manifest"), Econ->GetExportableStock(Body, Rich, Ore) >= 2.);
		TestTrue(TEXT("Rotate a miner to the depot"), Econ->TryDepotShift(Body, Rich) && Econ->HasStaffedDepot(Body, Rich));
		FCosmColonyDashboardView View;
		Econ->GetColonyDashboardView(Planet, Rich.CellIndex, View);
		TestTrue(TEXT("No duplicate operator"), View.AssignedWorkers <= Crew);
		Econ->SimulateEconomy(200000.);
		const double Capacity = Econ->GetTileStorageCapacity(Planet, Rich.CellIndex, Ore);
		const double Output = District->ProducedUnits.FindRef(Ore);
		TestTrue(TEXT("Output capped by warehouse"), Output <= Capacity + 1.e-6);
		TestTrue(TEXT("No material loss during warp"), FMath::IsNearlyEqual(
			District->DepositRemaining.FindRef(Ore) + District->Inventory.FindRef(Ore), Reserve, 1.e-5));
		TestFalse(TEXT("Life support survives the trip"), Econ->FindColony(Planet, Id)->bLifeSupportShortage);
		if (Crew == 3)
		{
			TestTrue(TEXT("Mine reaches capacity"), FMath::IsNearlyEqual(Output, Capacity, 1.e-5));
			const double Remaining = District->DepositRemaining.FindRef(Ore);
			Econ->SimulateEconomy(500.);
			TestEqual(TEXT("Full mine does not consume reserve"), District->DepositRemaining.FindRef(Ore), Remaining);
		}
	}
	return true;
}
#endif
