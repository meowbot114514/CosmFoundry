#include "CosmInterbodySubsystem.h"
#include "CosmColonySubsystem.h"
#include "CosmTimeSubsystem.h"
#include "Engine/World.h"

namespace CosmInterbody
{
	constexpr double RetrySec = 60.0;
	constexpr double TurnaroundSec = 120.0;

	bool ValidQuantity(double Amount) { return FMath::IsFinite(Amount) && Amount >= 0.0; }

	bool ValidStock(const TMap<FName, double>& Stock)
	{
		for (const auto& Entry : Stock)
		{
			if (!ValidQuantity(Entry.Value) || UCosmColonySubsystem::ResourceMassKg(Entry.Key) <= 0.0) { return false; }
		}
		return true;
	}

	bool ValidLoad(const FCosmInterbodyLoad& Load)
	{
		return Load.FlightId.IsValid() && Load.VesselId.IsValid() && Load.From.IsValid()
			&& !Load.FromBody.IsNone() && !Load.ToBody.IsNone() && Load.FromBody != Load.ToBody
			&& !Load.Design.IsEmpty() && Load.Crew >= 0 && Load.Seats >= Load.Crew
			&& ValidQuantity(Load.ImportedKg) && ValidQuantity(Load.ExportedKg)
			&& ValidQuantity(Load.FuelKg + Load.ImportedKg) && Load.ExportedKg <= Load.FuelKg + Load.ImportedKg + 1.e-5
			&& ValidQuantity(Load.FuelKg) && ValidQuantity(Load.DepartSec)
			&& ValidQuantity(Load.PayloadKg) && Load.PayloadKg > 0.0
			&& ValidStock(Load.Cargo) && ValidStock(Load.Provisions) && ValidStock(Load.BuildCost)
			&& FMath::IsNearlyEqual(Load.PayloadKg, UCosmInterbodySubsystem::MassKg(Load), 1.e-5)
			&& Load.bReusable == Load.OutboundRouteId.IsValid();
	}

	FCosmColony* At(FCosmBodyColonyState* Body, const FCosmTileId& Site)
	{
		const auto* Tile = Body ? Body->Tiles.Find(Site) : nullptr;
		return Tile ? Body->Colonies.FindByPredicate([Tile](const FCosmColony& C)
			{ return C.ColonyId == Tile->ColonyId; }) : nullptr;
	}

	FCosmInterbodyRoute* FindRoute(FCosmInterbodySnapshot& State, FGuid Id)
	{
		return State.Routes.FindByPredicate([Id](const auto& R) { return R.RouteId == Id; });
	}

	bool Ready(const FCosmColony& Colony, const FCosmTileState& Tile)
	{
		return !Colony.bLifeSupportShortage && Colony.Population.SupplyScore >= 0.8 && Tile.Inventory.FindRef(TEXT("Food")) > 0.0
			&& Tile.Inventory.FindRef(TEXT("Water")) > 0.0
			&& (Tile.bBreathable || Tile.Inventory.FindRef(TEXT("Air")) > 0.0);
	}

	bool SameEndpoints(const FCosmInterbodyRoute& A, const FCosmInterbodyRoute& B)
	{
		return A.Proof.FromBody == B.Proof.FromBody && A.Proof.ToBody == B.Proof.ToBody
			&& A.Proof.From == B.Proof.From && A.To == B.To;
	}

	bool Supplied(const FCosmInterbodyLoad& Load, double DurationSec)
	{
		for (const auto& Need : UCosmInterbodySubsystem::Supplies(Load.Crew, DurationSec))
		{
			if (Load.Provisions.FindRef(Need.Key) + 1.e-8 < Need.Value) { return false; }
		}
		return true;
	}
}

double UCosmInterbodySubsystem::MassKg(const FCosmInterbodyLoad& Load)
{
	double Kg = 90.0 * Load.Crew;
	for (const auto* Stock : { &Load.Cargo, &Load.Provisions })
	{
		for (const auto& Part : *Stock) { Kg += Part.Value * UCosmColonySubsystem::ResourceMassKg(Part.Key); }
	}
	return Kg;
}

TMap<FName, double> UCosmInterbodySubsystem::Supplies(int32 Crew, double DurationSec)
{
	TMap<FName, double> Result;
	if (Crew > 0)
	{
		// Closed-loop voyage kit, with at least one day of usable life support.
		const double Days = Crew * FMath::Max(1.0, DurationSec / 86400.0);
		Result.Add(TEXT("Food"), 1.5 * Days / UCosmColonySubsystem::ResourceMassKg(TEXT("Food")));
		Result.Add(TEXT("Water"), 3.0 * Days / UCosmColonySubsystem::ResourceMassKg(TEXT("Water")));
		Result.Add(TEXT("Air"), Days / UCosmColonySubsystem::ResourceMassKg(TEXT("Air")));
	}
	return Result;
}

bool UCosmInterbodySubsystem::Validate(const FCosmInterbodySnapshot& Snapshot, FString& Error)
{
	using namespace CosmInterbody;
	Error = TEXT("Invalid interbody manifest, shipment balance or proof identity");
	if (!ValidQuantity(Snapshot.LoadUnits) || (Snapshot.LoadResource.IsNone() != (Snapshot.LoadUnits == 0.0))
		|| (Snapshot.LoadUnits > 0.0 && UCosmColonySubsystem::ResourceMassKg(Snapshot.LoadResource) <= 0.0)) { return false; }
	TSet<FGuid> Ids;
	TSet<FGuid> Ships;
	TMap<FGuid, const FCosmInterbodyRoute*> Proofs;
	for (const auto& Route : Snapshot.Routes)
	{
		if (Ids.Contains(Route.RouteId) || Route.RouteId != Route.Proof.FlightId || !ValidLoad(Route.Proof)
			|| !Route.To.IsValid() || !ValidQuantity(Route.DurationSec) || Route.DurationSec <= 0.0
			|| !ValidQuantity(Route.UsedFuelKg) || Route.UsedFuelKg > Route.Proof.FuelKg + Route.Proof.ImportedKg + 1.e-5
			|| !ValidQuantity(Route.NextDepartureSec) || !ValidQuantity(Route.NextWindowSec)
			|| !ValidQuantity(Route.DeliveredKg) || !ValidStock(Route.Delivered)
			|| Route.DeliveredCrew < 0 || Route.Departures < 0 || Route.RecoveredHulls < 0
			|| Route.RecoveredHulls > Route.Departures) { return false; }
		Ids.Add(Route.RouteId);
		Proofs.Add(Route.RouteId, &Route);
	}
	auto ValidReturn = [&Proofs](const FCosmInterbodyLoad& Load)
	{
		if (!Load.bReusable) { return true; }
		const auto* Outbound = Proofs.FindRef(Load.OutboundRouteId);
		return Outbound && Outbound->Proof.FromBody == Load.ToBody && Outbound->Proof.ToBody == Load.FromBody
			&& Outbound->To == Load.From && Outbound->Proof.VesselId == Load.VesselId;
	};
	for (const auto& Route : Snapshot.Routes) { if (!ValidReturn(Route.Proof)) { return false; } }
	for (const auto& Load : Snapshot.Flights)
	{
		if (Ids.Contains(Load.FlightId) || Ships.Contains(Load.VesselId) || !ValidLoad(Load)
			|| !ValidReturn(Load)) { return false; }
		Ids.Add(Load.FlightId);
		Ships.Add(Load.VesselId);
	}
	for (const auto* List : { &Snapshot.Trips, &Snapshot.Receipts })
	{
		for (const auto& Trip : *List)
		{
			const auto* Route = Proofs.FindRef(Trip.RouteId);
			if (Ids.Contains(Trip.TripId) || Trip.TripId != Trip.Load.FlightId || !ValidLoad(Trip.Load)
				|| !Trip.To.IsValid() || !ValidReturn(Trip.Load) || !ValidQuantity(Trip.RetrySec)
				|| !ValidQuantity(Trip.ArriveSec) || Trip.ArriveSec <= Trip.Load.DepartSec
				|| !ValidQuantity(Trip.FuelUsedKg) || Trip.FuelUsedKg > Trip.Load.FuelKg + Trip.Load.ImportedKg + 1.e-5
				|| Trip.Technicians < 0 || Trip.Passengers < Trip.Technicians || Trip.Passengers > Trip.Load.Crew
				|| !ValidStock(Trip.Remaining) || (Trip.RouteId.IsValid() &&
					(!Route || Route->To != Trip.To || Route->Proof.From != Trip.Load.From
					|| Route->Proof.FromBody != Trip.Load.FromBody || Route->Proof.ToBody != Trip.Load.ToBody
					|| Route->Proof.Design != Trip.Load.Design || Route->Proof.Crew < Trip.Load.Crew
					|| Route->Proof.PayloadKg + 1.e-5 < Trip.Load.PayloadKg))) { return false; }
			if (List == &Snapshot.Receipts && (!Route || Trip.Passengers || !Trip.Remaining.IsEmpty())) { return false; }
			for (const auto& Cargo : Trip.Remaining)
			{
				if (Cargo.Value > Trip.Load.Cargo.FindRef(Cargo.Key)) { return false; }
			}
			Ids.Add(Trip.TripId);
		}
	}
	Error.Reset();
	return true;
}

bool UCosmInterbodySubsystem::Restore(const FCosmInterbodySnapshot& Snapshot, FString& Error)
{
	if (!Validate(Snapshot, Error)) { return false; }
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	TMap<FCosmColony*, int32> Reserved;
	for (const auto& Trip : Snapshot.Trips)
	{
		auto* Target = CosmInterbody::At(Colony->FindBodyState(Trip.Load.ToBody), Trip.To);
		if (!Target || !CosmInterbody::At(Colony->FindBodyState(Trip.Load.FromBody), Trip.Load.From)
			|| (Reserved.FindOrAdd(Target) += Trip.Passengers) > Target->Population.ReservedArrivalBerths)
		{
			Error = TEXT("Missing receiving district or reserved arrival berths");
			return false;
		}
	}
	for (const auto& Proof : Snapshot.Routes)
	{
		if (!CosmInterbody::At(Colony->FindBodyState(Proof.Proof.FromBody), Proof.Proof.From)
			|| !CosmInterbody::At(Colony->FindBodyState(Proof.Proof.ToBody), Proof.To))
		{
			Error = TEXT("Verified route references a missing district");
			return false;
		}
	}
	State = Snapshot;
	return true;
}

bool UCosmInterbodySubsystem::SetLoad(FName ResourceId, double Units, FString& Error)
{
	Error.Reset();
	if (!CosmInterbody::ValidQuantity(Units) || (ResourceId.IsNone() != (Units == 0.0))
		|| (Units > 0.0 && UCosmColonySubsystem::ResourceMassKg(ResourceId) <= 0.0))
	{
		Error = TEXT("Choose a transportable commodity and positive units");
		return false;
	}
	State.LoadResource = ResourceId;
	State.LoadUnits = Units;
	return true;
}

const FCosmInterbodyLoad* UCosmInterbodySubsystem::FindFlight(const FGuid& VesselId) const
{
	return State.Flights.FindByPredicate([VesselId](const auto& F) { return F.VesselId == VesselId; });
}

void UCosmInterbodySubsystem::RecordFlight(const FCosmInterbodyLoad& Load)
{
	if (CosmInterbody::ValidLoad(Load) && !FindFlight(Load.VesselId)
		&& !CosmInterbody::FindRoute(State, Load.FlightId)
		&& !State.Trips.ContainsByPredicate([&](const auto& T) { return T.TripId == Load.FlightId; }))
	{
		State.Flights.Add(Load);
		State.LoadResource = NAME_None;
		State.LoadUnits = 0.0;
	}
}

void UCosmInterbodySubsystem::RecordTransfer(const FGuid& VesselId, double DeltaKg)
{
	for (auto& Load : State.Flights)
	{
		if (Load.VesselId != VesselId) { continue; }
		if (DeltaKg > 0.) { Load.ImportedKg += DeltaKg; }
		else { Load.ExportedKg -= DeltaKg; }
		return;
	}
}

void UCosmInterbodySubsystem::AbandonFlight(const FGuid& VesselId)
{
	State.Flights.RemoveAll([VesselId](const auto& F) { return F.VesselId == VesselId; });
}

bool UCosmInterbodySubsystem::DeliverFlight(const FGuid& VesselId, const FCosmTileId& To, double ArrivalSec,
	double RemainingFuelKg, bool bInterplanetary, bool bCrewAlreadyAdmitted, FString& Error)
{
	using namespace CosmInterbody;
	Error.Reset();
	const auto* Load = FindFlight(VesselId);
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	auto* Body = Load ? Colony->FindBodyState(Load->ToBody) : nullptr;
	auto* Target = At(Body, To);
	if (!Target || !ValidQuantity(ArrivalSec) || ArrivalSec <= Load->DepartSec || !ValidQuantity(RemainingFuelKg))
	{
		Error = TEXT("Land the manifested vessel in a settled destination district");
		return false;
	}
	auto& Tile = Body->Tiles.FindChecked(To);
	const bool bRelief = !Supplied(*Load, ArrivalSec - Load->DepartSec);
	const auto Intake = Supplies(bRelief ? Load->Crew : 0, 86400.);
	if (bCrewAlreadyAdmitted)
	{
		// DeployDistrict and EnableIndustrialEconomy also serve local careers.
		// Their starter grant is replaced by the sealed cargo on this lander.
		Tile.Inventory.Remove(TEXT("Food"));
		Tile.Inventory.Remove(TEXT("Air"));
		Tile.Inventory.Remove(TEXT("Water"));
	}
	else if (Load->Crew > 0)
	{
		if (!Ready(*Target, Tile))
		{
			Error = TEXT("Restore life support before admitting passengers");
			return false;
		}
		for (const auto& Supply : Intake)
		{
			if (Colony->GetTileAvailableStock(Load->ToBody, To, Supply.Key) < Supply.Value)
			{
				Error = TEXT("Voyage supplies exhausted. Restock the destination for one day of emergency intake");
				return false;
			}
		}
		if (!Colony->AdmitCrewBatch(Load->ToBody, Target->ColonyId, Load->Crew, Load->Crew, Error)) { return false; }
	}
	// FlightCrew remains owned by the career system until this handoff. The depot
	// queue holds only cargo. A full warehouse must never re-admit the flight crew.
	FCosmInterbodyTrip Trip;
	Trip.TripId = Load->FlightId;
	Trip.Load = *Load;
	Trip.To = To;
	Trip.Remaining = Load->Cargo;
	Trip.ArriveSec = ArrivalSec;
	Trip.RetrySec = ArrivalSec;
	Trip.FuelUsedKg = Load->FuelSpent(RemainingFuelKg);
	Trip.bInterplanetary = bInterplanetary;
	AbandonFlight(VesselId);
	if (!Unload(Trip, ArrivalSec)) { State.Trips.Add(MoveTemp(Trip)); }
	for (const auto& Supply : Intake)
	{
		double& Stock = Tile.Inventory.FindOrAdd(Supply.Key);
		const double Consumed = FMath::Min(Stock, Supply.Value);
		Stock -= Consumed;
		Tile.ConsumedUnits.FindOrAdd(Supply.Key) += Consumed;
	}
	return true;
}

bool UCosmInterbodySubsystem::Unload(FCosmInterbodyTrip& Trip, double NowSec)
{
	using namespace CosmInterbody;
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	const auto& Load = Trip.Load;
	auto* Body = Colony->FindBodyState(Load.ToBody);
	auto* Target = At(Body, Trip.To);
	Trip.RetrySec = NowSec + RetrySec;
	if (!Target)
	{
		Trip.Status = TEXT("Destination missing");
		return false;
	}
	auto& Tile = Body->Tiles.FindChecked(Trip.To);
	auto* Route = FindRoute(State, Trip.RouteId);
	const bool bStaffed = !Route || Colony->TryDepotShift(Load.ToBody, Trip.To);
	UCosmColonySubsystem::FCosmStorageCache Capacity;
	Colony->BuildStorageCache(*Body, Load.ToBody, Capacity);
	for (auto It = Trip.Remaining.CreateIterator(); bStaffed && It; ++It)
	{
		const double Room = Colony->GetStorageFromCache(Capacity, Trip.To, It.Key()) - Tile.Inventory.FindRef(It.Key());
		const double Received = FMath::Clamp(Room, 0.0, It.Value());
		if (Received <= 0.0) { continue; }
		if (It.Key() == TEXT("RareMinerals") && Load.FromBody == TEXT("Dustmoon") && Load.ToBody == TEXT("Foundry-1"))
		{
			Tile.LunarOre = FMath::Min(Tile.LunarOre, Tile.Inventory.FindRef(It.Key())) + Received;
		}
		Tile.Inventory.FindOrAdd(It.Key()) += Received;
		if (Route)
		{
			Route->Delivered.FindOrAdd(It.Key()) += Received;
			Route->DeliveredKg += Received * UCosmColonySubsystem::ResourceMassKg(It.Key());
		}
		It.Value() -= Received;
		++Colony->StateRevision;
		if (It.Value() <= 0.0) { It.RemoveCurrent(); }
	}
	if (Trip.Passengers > 0)
	{
		if (!bStaffed || !Ready(*Target, Tile) || !Colony->AdmitCrewBatch(Load.ToBody, Tile.ColonyId, Trip.Passengers,
			Trip.Passengers, true, Trip.Status))
		{
			Trip.Status = TEXT("Passengers waiting for depot operators, life support or housing");
			// Continue consuming at the destination without adding the crew to the workforce.
			for (const auto& Supply : Supplies(Trip.Passengers, RetrySec))
			{
				if (Tile.bBreathable && Supply.Key == TEXT("Air")) { continue; }
				const double Used = FMath::Min(Colony->GetTileAvailableStock(Load.ToBody, Trip.To, Supply.Key),
					Supply.Value * RetrySec / 86400.0);
				Tile.Inventory.FindOrAdd(Supply.Key) -= Used;
				Tile.ConsumedUnits.FindOrAdd(Supply.Key) += Used;
			}
			++Colony->StateRevision;
			return false;
		}
		Target->Population.Technicians += Trip.Technicians;
		if (Route) { Route->DeliveredCrew += Trip.Passengers; }
		Trip.Passengers = Trip.Technicians = 0;
	}
	if (!Trip.Remaining.IsEmpty())
	{
		Trip.Status = bStaffed ? TEXT("Destination full. Remainder held for unloading")
			: TEXT("Waiting for a staffed receiving depot");
		return false;
	}
	if (Route)
	{
		// The first recovered hull is not available to a reverse service until
		// inspection has finished. A later arrival never delays a ready hull.
		if (Route->RecoveredHulls == 0)
		{
			for (auto& Return : State.Routes)
			{
				if (Return.Proof.OutboundRouteId == Route->RouteId)
				{
					Return.NextDepartureSec = FMath::Max(Return.NextDepartureSec, NowSec + TurnaroundSec);
				}
			}
		}
		++Route->RecoveredHulls;
		if (Route->bEnabled) { Route->Status = TEXT("Delivered. Preparing next flight"); }
		Trip.RetrySec = NowSec;
		Trip.Status = TEXT("Delivered");
		State.Receipts.Add(Trip);
		if (State.Receipts.Num() > 64) { State.Receipts.RemoveAt(0); }
	}
	else
	{
		auto& Proof = State.Routes.AddDefaulted_GetRef();
		Proof.RouteId = Load.FlightId;
		Proof.Proof = Load;
		Proof.To = Trip.To;
		Proof.DurationSec = Trip.ArriveSec - Load.DepartSec;
		Proof.UsedFuelKg = Trip.FuelUsedKg;
		Proof.NextDepartureSec = NowSec;
		for (const auto& Other : State.Routes)
		{
			if (SameEndpoints(Proof, Other)) { Proof.NextDepartureSec = FMath::Max(Proof.NextDepartureSec, Other.NextDepartureSec); }
		}
		Proof.bInterplanetary = Trip.bInterplanetary;
		const bool bSupplied = Supplied(Load, Proof.DurationSec);
		if (Load.ImportedKg > 0.)
		{
			Proof.Status = TEXT("Delivery only. Re-fly without external refuelling");
			return true;
		}
		Proof.Status = bSupplied ? TEXT("Verified. Select this design to enable departures")
			: TEXT("Emergency intake. Freight only. Re-fly with enough voyage supplies to verify passengers");
		if (auto* Origin = At(Colony->FindBodyState(Load.FromBody), Load.From))
		{
			if (!Load.Cargo.IsEmpty()) { Colony->RecordDelegationVerification(Load.FromBody,
				ECosmDelegationDomain::Freight, Origin->ColonyId, Load.FlightId); }
			if (Load.Crew > 0 && bSupplied) { Colony->RecordDelegationVerification(Load.FromBody,
				ECosmDelegationDomain::Migration, Origin->ColonyId, Load.FlightId); }
		}
	}
	return true;
}

static bool CanRepeatFlight(const FCosmInterbodyLoad& Proof, FString& Error)
{
	if (Proof.ImportedKg <= 0.) { return true; }
	Error = TEXT("External refuelling required. Verify this route again without fuel imports.");
	return false;
}

bool UCosmInterbodySubsystem::SetEnabled(const FGuid& RouteId, bool bEnabled, FString& Error)
{
	Error.Reset();
	auto* Route = CosmInterbody::FindRoute(State, RouteId);
	if (!Route) { Error = TEXT("Complete a physical delivery first"); return false; }
	if (bEnabled)
	{
		if (!CanRepeatFlight(Route->Proof, Error)) { return false; }
		// Switching proof never alters en route manifests. A second proof cannot
		// bypass the cycle time of a previous departure on this same connection.
		for (auto& Other : State.Routes)
		{
			if (&Other != Route && CosmInterbody::SameEndpoints(Other, *Route))
			{
				Other.bEnabled = false;
			}
		}
	}
	Route->bEnabled = bEnabled;
	Route->Status = bEnabled ? TEXT("Queued for departure") : TEXT("Paused");
	return true;
}

bool UCosmInterbodySubsystem::Dispatch(const FGuid& RouteId, FString& Error)
{
	Error.Reset();
	auto* Route = CosmInterbody::FindRoute(State, RouteId);
	if (!Route) { Error = TEXT("Complete a physical delivery first"); return false; }
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	const double Epoch = Colony->SettledUniverseSec();
	if (Epoch + 1.0 < GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime())
	{
		Error = TEXT("Waiting for both inventories to settle");
		return false;
	}
	if (TryDispatch(*Route, Epoch, true, Error)) { return true; }
	Route->Status = Error;
	return false;
}

bool UCosmInterbodySubsystem::TryDispatch(FCosmInterbodyRoute& Route, double NowSec, bool bManual, FString& Error)
{
	using namespace CosmInterbody;
	const auto& Proof = Route.Proof;
	if (!CanRepeatFlight(Proof, Error)) { return false; }
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	auto* Source = Colony->FindBodyState(Proof.FromBody);
	auto* Destination = Colony->FindBodyState(Proof.ToBody);
	auto* Origin = At(Source, Proof.From);
	auto* Target = At(Destination, Route.To);
	if (!Origin || !Target) { Error = TEXT("Missing origin or destination"); return false; }
	if (NowSec < Route.NextDepartureSec) { Error = TEXT("Waiting for turnaround"); return false; }
	double TravelSec = Route.DurationSec;
	if (Route.bInterplanetary)
	{
		if (!Window.IsBound() || !Window.Execute(Route, NowSec, TravelSec, Route.NextWindowSec))
		{
			Error = TEXT("No feasible direct transfer at this epoch");
			return false;
		}
	}
	if (!ValidQuantity(TravelSec) || TravelSec <= 0.0) { Error = TEXT("Invalid transfer time"); return false; }
	const auto& To = Destination->Tiles.FindChecked(Route.To);
	const bool bCargo = !Proof.Cargo.IsEmpty() && (bManual || Origin->bDelegateFreight);
	const bool bPassengers = Proof.Crew > 0 && Supplied(Proof, Route.DurationSec)
		&& (bManual || Origin->bDelegateMigration);
	if (!bCargo && !bPassengers) { Error = TEXT("Enable freight or migration at origin"); return false; }
	if (Route.Departures == MAX_int32) { Error = TEXT("Flight sequence exhausted"); return false; }
	if (Origin->bLifeSupportShortage)
	{
		Error = TEXT("Restore life support at the origin");
		return false;
	}
	auto* Inbound = FindRoute(State, Proof.OutboundRouteId);
	if (Proof.bReusable && (!Inbound || Inbound->RecoveredHulls <= 0))
	{
		Error = TEXT("Waiting for the verified outbound hull");
		return false;
	}

	FCosmInterbodyTrip Trip;
	Trip.RouteId = Route.RouteId;
	Trip.To = Route.To;
	Trip.TripId = FGuid::NewDeterministicGuid(FString::Printf(TEXT("%s/Departure/%d"),
		*Route.RouteId.ToString(), Route.Departures + 1));
	Trip.ArriveSec = Trip.RetrySec = NowSec + TravelSec;
	Trip.FuelUsedKg = Route.UsedFuelKg;
	Trip.Status = TEXT("In transit");
	Trip.bInterplanetary = Route.bInterplanetary;
	Trip.Load = Proof;
	auto& Load = Trip.Load;
	Load.FlightId = Trip.TripId;
	Load.DepartSec = NowSec;
	Load.Cargo.Reset();
	Load.Provisions.Reset();
	Load.Crew = 0;

	const auto& Pop = Target->Population;
	const int32 AvailableBeds = Colony->GetColonyHousingCapacity(Proof.ToBody, Target->ColonyId)
		- Pop.ResidentPop - Pop.ReservedArrivalBerths;
	const int32 LeaveBehind = Origin->bHomeRecruitment ? 7 : 1;
	if (bPassengers && Target->Industry.Migration > 0 && Ready(*Target, To))
	{
		int32 CanLeave = FMath::Min(Origin->Population.EmployablePop - LeaveBehind, AvailableBeds);
		// The default policy fills existing vacancies. Recruitment and skills
		// priorities may pre-position workers for future expansion.
		if (!bManual && Target->Industry.Migration == 1)
		{
			int32 Jobs = 0;
			for (const auto& Site : Target->Tiles)
			{
				if (const auto* Tile = Destination->Tiles.Find(Site))
				{
					for (const auto& Id : Tile->Buildings)
					{
						const auto* Runtime = Colony->BuildingRuntimes.Find(Id);
						if (!Runtime || Runtime->State != EConstructionState::Active) { continue; }
						const int32 Cap = Destination->BuildingPolicies.FindRef(Id).MaxWorkersCap;
						Jobs += Cap < 0 ? Runtime->RequiredWorkers : FMath::Min(Cap, Runtime->RequiredWorkers);
					}
				}
			}
			CanLeave = FMath::Min(CanLeave, Jobs - Pop.EmployablePop - Pop.ReservedArrivalBerths);
		}
		Load.Crew = FMath::Clamp(CanLeave, 0, FMath::Min(Proof.Crew, Proof.Seats));
		if (Target->Industry.Migration == 1) { Load.Crew = FMath::Min(Load.Crew, 1); }
		Load.Provisions = Supplies(Load.Crew, TravelSec);
		while (Load.Crew > 0 && MassKg(Load) > Proof.PayloadKg)
		{
			Load.Provisions = Supplies(--Load.Crew, TravelSec);
		}
		const int32 Technicians = Origin->Population.Technicians;
		const int32 Workers = Origin->Population.EmployablePop - Technicians;
		Trip.Technicians = Target->Industry.Migration == 3 ? FMath::Min(Load.Crew, Technicians)
			: FMath::Max(0, Load.Crew - Workers);
		Trip.Passengers = Load.Crew;
	}

	// Keep construction and ship consumables separate from transported goods.
	// Recovered hulls retain the fuel from their paid outbound tanks.
	TMap<FName, double> Debit = Load.BuildCost;
	if (Inbound)
	{
		const double ResidualKg = FMath::Max(0., Inbound->Proof.FuelKg - Inbound->UsedFuelKg - Inbound->Proof.ExportedKg);
		const double TopUpKg = FMath::Max(0.0, Load.FuelKg - ResidualKg);
		if (TopUpKg > 0.0)
		{
			Debit.Add(TEXT("Propellant"), TopUpKg / UCosmColonySubsystem::ResourceMassKg(TEXT("Propellant")));
		}
	}
	else
	{
		const double FuelUnits = Load.FuelKg / UCosmColonySubsystem::ResourceMassKg(TEXT("Propellant"));
		double& Fuel = Debit.FindOrAdd(TEXT("Propellant"));
		Fuel = FMath::Max(Fuel, FuelUnits);
		if (Debit.FindRef(TEXT("Parts")) + Debit.FindRef(TEXT("PrecisionParts")) <= 0.0)
		{
			Error = TEXT("Missing manufacturing bill for expendable craft");
			return false;
		}
	}
	for (const auto& Supply : Load.Provisions) { Debit.FindOrAdd(Supply.Key) += Supply.Value; }
	Debit.FindOrAdd(TEXT("Power")) += 1.0;
	if (Colony->GetTileAvailableStock(Proof.ToBody, Route.To, TEXT("Power")) < 1.0)
	{
		Error = TEXT("Destination depot requires power");
		return false;
	}
	for (const auto& Cost : Debit)
	{
		if (Colony->GetTileAvailableStock(Proof.FromBody, Proof.From, Cost.Key) < Cost.Value)
		{
			Error = FString::Printf(TEXT("Missing departure supplies: %s"), *Cost.Key.ToString());
			return false;
		}
	}

	// A passenger proof cannot be used to expand the freight envelope. Only the
	// actually unloaded goods mass can be reassigned to another commodity.
	FCosmInterbodyLoad Capacity;
	Capacity.Cargo = Proof.Cargo;
	double FreeKg = FMath::Min(Proof.PayloadKg - MassKg(Load), MassKg(Capacity));
	struct FChoice
	{
		FName Id;
		int32 Priority;
		double Demand;
		double Kg;
	};
	TArray<FChoice> Choices;
	UCosmColonySubsystem::FCosmStorageCache Storage;
	Colony->BuildStorageCache(*Destination, Proof.ToBody, Storage);
	if (bCargo)
	{
		for (const auto& Good : UCosmColonySubsystem::Commodities())
		{
			if (!Good.CanTransport()) { continue; }
			const FName Id = Good.Id;
			const auto Export = Origin->Industry.Trade.FindRef(Id);
			const auto Import = Target->Industry.Trade.FindRef(Id);
			if (Export == ECosmTradePolicy::Forbidden || Export == ECosmTradePolicy::Retain
				|| Import == ECosmTradePolicy::Forbidden || Import == ECosmTradePolicy::Export) { continue; }
			double Incoming = 0.0;
			for (const auto& Other : State.Trips)
			{
				if (Other.Load.ToBody == Proof.ToBody && Other.To == Route.To && Other.ArriveSec <= Trip.ArriveSec)
				{
					Incoming += Other.Remaining.FindRef(Id);
				}
			}
			for (const auto& Batch : Destination->FreightBatches)
			{
				if (Batch.To == Route.To && Batch.ResourceId == Id
					&& Batch.ArriveEconomySec <= Destination->EconomyTimeSec + TravelSec) { Incoming += Batch.Amount; }
			}
			for (const auto& Batch : Destination->Shipments)
			{
				if (Batch.To == Route.To && Batch.ResourceId == Id && Batch.ArriveUniverseSec <= Trip.ArriveSec)
				{
					Incoming += Batch.Amount;
				}
			}
			const bool bPriority = (Import == ECosmTradePolicy::Import || Export == ECosmTradePolicy::Export);
			const double Room = Colony->GetStorageFromCache(Storage, Route.To, Id) - To.Inventory.FindRef(Id) - Incoming;
			const double Surplus = Colony->GetExportableStock(Proof.FromBody, Proof.From, Id) - Debit.FindRef(Id);
			const double Need = To.ProjectDemand.FindRef(Id);
			const double ResidentNeed = To.ResidentDemandPerSec.FindRef(Id) * (TravelSec + TurnaroundSec);
			const double Safety = FMath::Max(To.LocalReserveFloors.FindRef(Id), Good.ReserveUnits + ResidentNeed);
			const double Available = Colony->GetTileAvailableStock(Proof.ToBody, Route.To, Id) + Incoming;
			const double Baseline = FMath::Max3(Safety + Need, Proof.Cargo.FindRef(Id) + Safety,
				Colony->DistrictTarget(*Destination, To, Id));
			const double Shortfall = bPriority ? Room : Baseline - Available;
			const double Amount = FMath::Min3(Room, Surplus, Shortfall);
			if (Amount <= 1.e-8) { continue; }
			const int32 Priority = Good.Priority + (Available < Safety && Good.Priority == 100 ? 1000 : 0)
				+ (Need > Available ? 500 : 0) + (bPriority ? 200 : 0) + (Proof.Cargo.Contains(Id) ? 100 : 0);
			Choices.Add({ Id, Priority, Amount, Good.MassKg });
		}
	}
	Choices.Sort([](const FChoice& A, const FChoice& B)
	{
		return A.Priority != B.Priority ? A.Priority > B.Priority : A.Id.LexicalLess(B.Id);
	});
	for (const auto& Choice : Choices)
	{
		const double Units = FMath::Min(Choice.Demand, FreeKg / Choice.Kg);
		if (Units <= 1.e-8) { continue; }
		Load.Cargo.Add(Choice.Id, Units);
		Debit.FindOrAdd(Choice.Id) += Units;
		FreeKg -= Units * Choice.Kg;
	}
	if (!Trip.Passengers && Load.Cargo.IsEmpty())
	{
		Error = bPassengers ? TEXT("No available migrants, free housing or life support")
			: TEXT("No export surplus or unmet demand after incoming freight");
		return false;
	}
	Trip.Remaining = Load.Cargo;
	Load.PayloadKg = MassKg(Load);
	if (Load.PayloadKg > Proof.PayloadKg + 1.e-5 || !ValidLoad(Load)) { Error = TEXT("Payload limit exceeded"); return false; }
	// A small crew can rotate into the depot for a single shift. Wait until
	// there is a viable dispatch before interrupting their production.
	if (!Colony->TryDepotShift(Proof.FromBody, Proof.From) || !Colony->TryDepotShift(Proof.ToBody, Route.To))
	{
		Error = TEXT("Check depot operators and power at both ends");
		return false;
	}
	// Stock and roster changes commit together after reserving housing.
	if (Trip.Passengers && !Colony->ReserveArrivalBerths(Proof.ToBody, Target->ColonyId, Trip.Passengers, Error))
	{
		return false;
	}
	auto& Departing = Source->Tiles.FindChecked(Proof.From);
	for (const auto& Cost : Debit)
	{
		Departing.Inventory.FindOrAdd(Cost.Key) -= Cost.Value;
		Departing.ConsumedUnits.FindOrAdd(Cost.Key) += Cost.Value - Load.Cargo.FindRef(Cost.Key);
	}
	auto& Receiving = Destination->Tiles.FindChecked(Route.To);
	Receiving.Inventory.FindOrAdd(TEXT("Power")) -= 1.0;
	Receiving.ConsumedUnits.FindOrAdd(TEXT("Power")) += 1.0;
	Origin->Population.EmployablePop -= Trip.Passengers;
	Origin->Population.ResidentPop -= Trip.Passengers;
	Origin->Population.Technicians -= Trip.Technicians;
	if (Inbound) { --Inbound->RecoveredHulls; }
	++Route.Departures;
	Route.Status = TEXT("In transit");
	Route.NextWindowSec = 0.0;
	for (auto& Other : State.Routes)
	{
		if (SameEndpoints(Route, Other)) { Other.NextDepartureSec = Trip.ArriveSec + TurnaroundSec; }
	}
	State.Trips.Add(MoveTemp(Trip));
	++Colony->StateRevision;
	return true;
}

double UCosmInterbodySubsystem::NextEventSec(double NowSec) const
{
	double Event = MAX_dbl;
	for (const auto& Trip : State.Trips) { Event = FMath::Min(Event, FMath::Max(Trip.ArriveSec, Trip.RetrySec)); }
	for (const auto& Route : State.Routes)
	{
		if (Route.bEnabled) { Event = FMath::Min(Event, FMath::Max(Route.NextDepartureSec, Route.NextWindowSec)); }
	}
	return FMath::Max(Event, NowSec);
}

void UCosmInterbodySubsystem::ProcessEvents(double NowSec)
{
	// Arrival ordering is manifest order, which is saved and independent of the
	// body map iteration order. New proofs become visible only after unloading.
	for (int32 I = 0; I < State.Trips.Num();)
	{
		auto& Trip = State.Trips[I];
		if (Trip.ArriveSec <= NowSec && Trip.RetrySec <= NowSec && Unload(Trip, NowSec))
		{
			State.Trips.RemoveAt(I);
		}
		else { ++I; }
	}
	for (auto& Route : State.Routes)
	{
		if (!Route.bEnabled || Route.NextDepartureSec > NowSec || Route.NextWindowSec > NowSec) { continue; }
		FString Error;
		if (!TryDispatch(Route, NowSec, false, Error))
		{
			Route.Status = Error;
			Route.NextDepartureSec = FMath::Max(NowSec + CosmInterbody::RetrySec, Route.NextWindowSec);
		}
	}
}
