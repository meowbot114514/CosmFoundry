#include "CosmInterbodySubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmColonySubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmInterbodyLedgerTest, "CosmFoundry.Colony.InterbodyLedger",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmInterbodyLedgerTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Ledger world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Lines = World->GetSubsystem<UCosmInterbodySubsystem>();
	auto* Economy = World->GetSubsystem<UCosmColonySubsystem>();
	const FCosmTileId Site{ 10, 1 };
	const FName A(TEXT("Interbody-A")), B(TEXT("Interbody-B")), Ore(TEXT("RareMinerals"));
	auto MakeDistrict = [Site, Ore](FName Name, int32 Residents, FGuid Depot)
	{
		FCosmBodyColonyState Body;
		Body.BodyName = Name;
		Body.SettledUniverseTimeSec = 0.0;
		auto& C = Body.Colonies.AddDefaulted_GetRef();
		C.ColonyId = C.BodyName = Name;
		C.Tiles.Add(Site);
		C.bDelegateJobs = C.bIndustrialEconomy = C.bUsesWorkforce = true;
		C.Population.EmployablePop = C.Population.ResidentPop = Residents;
		auto& Tile = Body.Tiles.Add(Site);
		Tile.Id = Site;
		Tile.ColonyId = Name;
		Tile.Buildings.Add(Depot);
		for (const TCHAR* Resource : { TEXT("Water"), TEXT("Air"), TEXT("Food"), TEXT("Power"), TEXT("Parts"), TEXT("Propellant") })
		{
			Tile.Inventory.Add(FName(Resource), 100.);
		}
		Tile.Inventory.Add(Ore, 10.);
		return Body;
	};
	const FGuid DepotA(1, 1, 1, 1), DepotB(2, 2, 2, 2);
	Economy->RestoreBodyStates({ MakeDistrict(B, 3, DepotB), MakeDistrict(A, 9, DepotA) });
	auto* Def = NewObject<UBuildingDefinition>(World);
	Def->BuildingId = TEXT("TransportLauncher");
	Def->BaseJobSlots = 1;
	Def->HousingCapacity = 12;
	Economy->RegisterBuildingRecord(A, Site, DepotA, *Def);
	Economy->RegisterBuildingRecord(B, Site, DepotB, *Def);
	Economy->SimulateEconomy(2.0);
	FString Error;
	TestFalse(TEXT("Power cannot be shipped"), Lines->SetLoad(TEXT("Power"), 2., Error));
	TestFalse(TEXT("Unverified directions stay locked"), Lines->Dispatch(FGuid::NewGuid(), Error));
	FCosmInterbodyLoad Load;
	Load.FlightId = FGuid::NewGuid();
	Load.VesselId = FGuid::NewGuid();
	Load.Design = TEXT("A-1");
	Load.FromBody = A;
	Load.ToBody = B;
	Load.From = Site;
	Load.Seats = Load.Crew = 1;
	Load.FuelKg = 1000.;
	Load.Cargo.Add(Ore, 4.);
	Load.BuildCost.Add(TEXT("Parts"), 3.);
	Load.BuildCost.Add(TEXT("Propellant"), 1.);
	Load.Provisions = UCosmInterbodySubsystem::Supplies(Load.Crew, 100.);
	Load.PayloadKg = UCosmInterbodySubsystem::MassKg(Load);
	TestEqual(TEXT("Flight includes freight, crew and provisions"), Load.PayloadKg, 295.5);
	auto* Origin = Economy->FindBodyState(A);
	auto* Target = Economy->FindBodyState(B);
	auto& Receiving = Target->Tiles.FindChecked(Site);
	Receiving.Inventory.Add(Ore, 999.);
	Lines->RecordFlight(Load);
	Lines->RecordFlight(Load);
	TestEqual(TEXT("Record callback idempotent"), Lines->GetState().Flights.Num(), 1);
	if (!TestTrue(TEXT("Hand off from the real flight"), Lines->DeliverFlight(Load.VesselId, Site, 10.,
		300., false, false, Error))) { AddError(Error); return false; }
	TestFalse(TEXT("Repeated landing rejected"), Lines->DeliverFlight(Load.VesselId, Site, 10., 300., false, false, Error));
	TestEqual(TEXT("Crew admitted once"), Target->Colonies[0].Population.ResidentPop, 4);
	TestTrue(TEXT("Partial receipt does not prove capacity"), Lines->GetState().Routes.IsEmpty());
	if (!TestEqual(TEXT("One batch waiting"), Lines->GetState().Trips.Num(), 1)) { return false; }
	TestEqual(TEXT("Remainder carried once"), Lines->GetState().Trips[0].Remaining.FindRef(Ore), 3.);
	auto Saved = Lines->GetState();
	TArray<uint8> Data;
	FMemoryWriter Writer(Data);
	FCosmInterbodySnapshot::StaticStruct()->SerializeItem(Writer, &Saved, nullptr);
	FMemoryReader Reader(Data);
	FCosmInterbodySnapshot Reloaded;
	FCosmInterbodySnapshot::StaticStruct()->SerializeItem(Reader, &Reloaded, nullptr);
	TestTrue(TEXT("Round-trip active manifest"), Lines->Restore(Reloaded, Error));
	Saved.Trips[0].Remaining.Add(Ore, 5.);
	TestFalse(TEXT("Invalid remainder rejected atomically"), Lines->Restore(Saved, Error));
	Receiving.Inventory.Add(Ore, 0.);
	Lines->ProcessEvents(69.);
	TestEqual(TEXT("No early unloading"), Receiving.Inventory.FindRef(Ore), 0.);
	Lines->ProcessEvents(70.);
	if (!TestEqual(TEXT("Only the flown direction is verified"), Lines->GetState().Routes.Num(), 1)) { return false; }
	TestEqual(TEXT("Only remaining goods received"), Receiving.Inventory.FindRef(Ore), 3.);
	TestEqual(TEXT("Actual burn recorded"), Lines->GetState().Routes[0].UsedFuelKg, 700.);
	TestEqual(TEXT("Transit excludes warehouse delay"), Lines->GetState().Routes[0].DurationSec, 10.);
	TestTrue(TEXT("Select proof"), Lines->SetEnabled(Load.FlightId, true, Error));
	Lines->ProcessEvents(70.);
	TestTrue(TEXT("No departure without local delegation"), Lines->GetState().Trips.IsEmpty());
	Origin->Colonies[0].bDelegateMigration = Origin->Colonies[0].bDelegateFreight = true;
	Origin->Colonies[0].Population.Technicians = 2;
	Target->Colonies[0].Industry.Migration = 3;
	Target->Colonies[0].Industry.Trade.Add(Ore, ECosmTradePolicy::Import);
	auto& SourceStock = Origin->Tiles.FindChecked(Site).Inventory;
	SourceStock.Add(TEXT("Propellant"), 0.);
	Lines->ProcessEvents(130.);
	TestTrue(TEXT("No launch on missing propellant"), Lines->GetState().Trips.IsEmpty());
	TestEqual(TEXT("Failed launch keeps people at home"), Origin->Colonies[0].Population.ResidentPop, 9);
	TestEqual(TEXT("No phantom berth reservation"), Target->Colonies[0].Population.ReservedArrivalBerths, 0);
	TestEqual(TEXT("No material expense on rejection"), SourceStock.FindRef(TEXT("Parts")), 100.);
	SourceStock.Add(TEXT("Propellant"), 100.);
	Lines->ProcessEvents(190.);
	if (!TestEqual(TEXT("One scheduled departure"), Lines->GetState().Trips.Num(), 1))
	{
		AddError(Lines->GetState().Routes[0].Status);
		return false;
	}
	TestEqual(TEXT("Departure debits hull once"), Origin->Tiles.FindChecked(Site).Inventory.FindRef(TEXT("Parts")), 97.);
	TestEqual(TEXT("Departure debits fuel once"), Origin->Tiles.FindChecked(Site).Inventory.FindRef(TEXT("Propellant")), 99.);
	TestEqual(TEXT("Traveller leaves origin"), Origin->Colonies[0].Population.ResidentPop, 8);
	TestEqual(TEXT("Qualification follows the traveller"), Origin->Colonies[0].Population.Technicians, 1);
	TestEqual(TEXT("Traveller reserves housing"), Target->Colonies[0].Population.ReservedArrivalBerths, 1);
	TestEqual(TEXT("No remote employment before arrival"), Target->Colonies[0].Population.ResidentPop, 4);
	TestTrue(TEXT("Pause route"), Lines->SetEnabled(Load.FlightId, false, Error));
	Saved = Lines->GetState();
	TestTrue(TEXT("Restore in-transit passenger and cargo"), Lines->Restore(Saved, Error));
	TestEqual(TEXT("Only arrival remains scheduled"), Lines->NextEventSec(190.), 200.);
	Target->Colonies[0].bLifeSupportShortage = true;
	Lines->ProcessEvents(200.);
	TestEqual(TEXT("No hiring while life support is down"), Target->Colonies[0].Population.ResidentPop, 4);
	TestEqual(TEXT("Passenger stays in transit"), Target->Colonies[0].Population.ReservedArrivalBerths, 1);
	TestTrue(TEXT("Unloaded goods and waiting passenger saved independently"), UCosmInterbodySubsystem::Validate(Lines->GetState(), Error));
	Target->Colonies[0].bLifeSupportShortage = false;
	Lines->ProcessEvents(260.);
	Lines->ProcessEvents(260.);
	TestTrue(TEXT("In-flight work completes while paused"), Lines->GetState().Trips.IsEmpty());
	TestEqual(TEXT("Traveller starts on arrival once"), Target->Colonies[0].Population.ResidentPop, 5);
	TestEqual(TEXT("Technician enters the receiving roster"), Target->Colonies[0].Population.Technicians, 1);
	TestEqual(TEXT("Berth consumed once"), Target->Colonies[0].Population.ReservedArrivalBerths, 0);
	TestEqual(TEXT("Cargo mass conserved"), Receiving.Inventory.FindRef(Ore)
		+ Origin->Tiles.FindChecked(Site).Inventory.FindRef(Ore), 13.);
	TestEqual(TEXT("One hull available for proven return only"), Lines->GetState().Routes[0].RecoveredHulls, 1);
	TestTrue(TEXT("Completed receipts validate"), UCosmInterbodySubsystem::Validate(Lines->GetState(), Error));
	// A flight that exceeded its one-day stores can be rescued after landing
	// without proving that those provisions suffice for regular passenger service.
	Load.FlightId = FGuid::NewGuid();
	Load.VesselId = FGuid::NewGuid();
	Lines->RecordFlight(Load);
	Receiving.Inventory.Add(TEXT("Food"), 0.01);
	TestFalse(TEXT("Emergency intake waits for actual relief supplies"),
		Lines->DeliverFlight(Load.VesselId, Site, 90000., 100., false, false, Error));
	TestEqual(TEXT("No hiring or duplicate unloading on failed intake"), Target->Colonies[0].Population.ResidentPop, 5);
	Receiving.Inventory.Add(TEXT("Food"), 1.);
	TestTrue(TEXT("Relief supplies allow recovery"), Lines->DeliverFlight(Load.VesselId, Site, 90001., 100., false, false, Error));
	TestEqual(TEXT("Arrival consumed one day of emergency food"), Receiving.Inventory.FindRef(TEXT("Food")), 0.97, 1.e-6);
	TestTrue(TEXT("Expired voyage cannot prove passenger service"), Lines->GetState().Routes.Last().Status.Contains(TEXT("Freight only")));
	Load.FlightId = FGuid::NewGuid();
	Load.VesselId = FGuid::NewGuid();
	Load.Crew = 0;
	Load.Provisions.Reset();
	Load.PayloadKg = UCosmInterbodySubsystem::MassKg(Load);
	Load.FuelKg = 1000.;
	Lines->RecordFlight(Load);
	Lines->RecordTransfer(Load.VesselId, 700.);
	Lines->RecordTransfer(Load.VesselId, -50.);
	if (!TestTrue(TEXT("Assisted delivery accepted"), Lines->DeliverFlight(Load.VesselId, Site, 91000., 850., false, false, Error))) { return false; }
	const auto& Assisted = Lines->GetState().Routes.Last();
	TestEqual(TEXT("Imports do not mask consumption"), Assisted.UsedFuelKg, 800.);
	TestFalse(TEXT("No automated repeat"), Lines->SetEnabled(Load.FlightId, true, Error));
	TestFalse(TEXT("No manual dispatch bypass"), Lines->Dispatch(Load.FlightId, Error));
	TestTrue(TEXT("Assisted delivery saves"), UCosmInterbodySubsystem::Validate(Lines->GetState(), Error));
	return true;
}
#endif
