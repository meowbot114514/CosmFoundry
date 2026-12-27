#include "CosmInterbodyFlight.h"
#include "CosmCareerSubsystem.h"
#include "CosmColonySubsystem.h"
#include "CosmFlightSurface.h"
#include "CosmLambert.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"

namespace CosmInterbodyFlight
{
	static bool Endpoints(const UCosmOrbitSubsystem& Orbit, FName From, FName To,
		FCosmBodyInfo& Origin, FCosmBodyInfo& Destination)
	{
		TArray<FCosmBodyInfo> Bodies;
		Orbit.GetAllBodies(Bodies);
		for (const auto& Entry : Bodies)
		{
			if (Entry.Name == From) { Origin = Entry; }
			if (Entry.Name == To) { Destination = Entry; }
		}
		return From != To && Origin.Handle.IsValid() && Destination.Handle.IsValid()
			&& Origin.bHasSurface && Destination.bHasSurface;
	}

	static bool Neighbours(const FCosmBodyInfo& A, const FCosmBodyInfo& B)
	{
		return A.ParentHandle == B.Handle || B.ParentHandle == A.Handle;
	}

	static int32 Seats(const UVesselDefinition& Definition, int32 Stage)
	{
		int32 Count = 0;
		for (const auto& Item : Definition.Parts)
		{
			if (Item.Part && Item.Stage >= Stage) { Count += FMath::Clamp(Item.Part->CrewCapacity, 0, 16); }
		}
		return Count;
	}

	// Excess speeds at both SOI boundaries, relative to the departure and
	// arrival planets. Compare with the flown trajectory at its actual epochs.
	static double TransferCost(const UCosmOrbitSubsystem& Orbit, const FCosmBodyInfo& A, const FCosmBodyInfo& B,
		double EpochSec, double DurationSec)
	{
		FCosmBodyInfo Origin, Destination, ParentAtDeparture, ParentAtArrival;
		if (!Orbit.GetBodyInfoAtTime(A.Handle, EpochSec, Origin)
			|| !Orbit.GetBodyInfoAtTime(B.Handle, EpochSec + DurationSec, Destination)
			|| !Orbit.GetBodyInfoAtTime(A.ParentHandle, EpochSec, ParentAtDeparture)
			|| !Orbit.GetBodyInfoAtTime(B.ParentHandle, EpochSec + DurationSec, ParentAtArrival)) { return MAX_dbl; }
		const FVector Start = Origin.UniPosM - ParentAtDeparture.UniPosM;
		const FVector End = Destination.UniPosM - ParentAtArrival.UniPosM;
		const FVector DepartureVel = Origin.UniVelMps - ParentAtDeparture.UniVelMps;
		const FVector ArrivalVel = Destination.UniVelMps - ParentAtArrival.UniVelMps;
		double Angle = FMath::Acos(FVector::DotProduct(Start.GetSafeNormal(), End.GetSafeNormal()));
		if (FVector::DotProduct(FVector::CrossProduct(Start, End), FVector::CrossProduct(Start, DepartureVel)) < 0.0)
		{
			Angle = 2.0 * UE_DOUBLE_PI - Angle;
		}
		FVector V1, V2;
		if (!CosmLambert::LambertVelocities(Start, End, DurationSec, ParentAtDeparture.GM, Angle, V1, V2))
		{
			return MAX_dbl;
		}
		return (V1 - DepartureVel).Size() + (V2 - ArrivalVel).Size();
	}

	bool ResolveWindow(const UCosmOrbitSubsystem& Orbit, const FCosmInterbodyRoute& Route, double EpochSec,
		double& TravelSec, double& NextWindowSec)
	{
		NextWindowSec = EpochSec + 3600.0;
		FCosmBodyInfo A, B, Parent;
		FOrbitalElements From, To;
		if (!Endpoints(Orbit, Route.Proof.FromBody, Route.Proof.ToBody, A, B)
			|| A.ParentHandle != B.ParentHandle || !Orbit.GetBodyInfo(A.ParentHandle, Parent)
			|| !Orbit.GetBodyElements(A.Handle, From) || !Orbit.GetBodyElements(B.Handle, To)
			|| From.SemiMajorAxisM <= 0.0 || To.SemiMajorAxisM <= 0.0 || Parent.GM <= 0.0) { return false; }
		const double Rate = FMath::Abs(FMath::Sqrt(Parent.GM / FMath::Cube(From.SemiMajorAxisM))
			- FMath::Sqrt(Parent.GM / FMath::Cube(To.SemiMajorAxisM)));
		if (Rate < 1.e-15) { return false; }
		const double PeriodSec = 2.0 * UE_DOUBLE_PI / Rate;
		const double ReferenceCost = TransferCost(Orbit, A, B, Route.Proof.DepartSec, Route.DurationSec);
		if (!FMath::IsFinite(ReferenceCost) || ReferenceCost == MAX_dbl) { return false; }
		// Coarse search for the next opportunity, then re-evaluate at actual
		// dispatch. A missed window never replays an outdated flight time.
		for (int32 I = 0; I <= 96; ++I)
		{
			const double Departure = EpochSec + I * PeriodSec / 96.0;
			double Best = MAX_dbl;
			double Duration = 0.0;
			for (const double Scale : { 0.8, 0.9, 1.0, 1.1, 1.2 })
			{
				const double Trial = Route.DurationSec * Scale;
				const double Cost = TransferCost(Orbit, A, B, Departure, Trial);
				if (Cost < Best) { Best = Cost; Duration = Trial; }
			}
			if (Best <= ReferenceCost * 1.001)
			{
				NextWindowSec = Departure;
				if (I > 0) { return false; }
				TravelSec = Duration;
				return true;
			}
		}
		NextWindowSec = EpochSec + PeriodSec;
		return false;
	}

	void BindWindow(UWorld& World)
	{
		auto* Lines = World.GetSubsystem<UCosmInterbodySubsystem>();
		auto* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		Lines->Window.BindWeakLambda(Orbit, [Orbit](const FCosmInterbodyRoute& Route, double Now,
			double& Duration, double& Next) { return ResolveWindow(*Orbit, Route, Now, Duration, Next); });
	}

	static bool LoadCargo(UWorld& World, FCosmInterbodyLoad& Load, FName DefaultId, FString& Error)
	{
		auto* Colony = World.GetSubsystem<UCosmColonySubsystem>();
		const auto& State = World.GetSubsystem<UCosmInterbodySubsystem>()->GetState();
		const FName Id = State.LoadResource.IsNone() ? DefaultId : State.LoadResource;
		const double Units = State.LoadResource.IsNone() ? 2.0 : State.LoadUnits;
		if (Colony->SettledUniverseSec() + 1.0 < World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime())
		{
			Error = TEXT("Waiting for inventories to settle");
			return false;
		}
		Load.Cargo.FindOrAdd(Id) += Units;
		auto Required = Load.Cargo;
		for (const auto& Item : Load.Provisions) { Required.FindOrAdd(Item.Key) += Item.Value; }
		for (const auto& Item : Required)
		{
			if (Colony->GetExportableStock(Load.FromBody, Load.From, Item.Key) < Item.Value)
			{
				Error = FString::Printf(TEXT("Need %.3f exportable %s for cargo, settlement and voyage"),
					Item.Value, *Item.Key.ToString());
				return false;
			}
		}
		if (Colony->GetTileAvailableStock(Load.FromBody, Load.From, TEXT("Power")) < 1.0
			|| !Colony->TryDepotShift(Load.FromBody, Load.From))
		{
			Error = TEXT("A staffed, powered cargo depot is required");
			return false;
		}
		Load.PayloadKg = UCosmInterbodySubsystem::MassKg(Load);
		return true;
	}

	bool Prepare(UWorld* World, const UVesselDefinition& Definition, FName FromBody, const FCosmTileId& From,
		FName ToBody, int32 Crew, const TMap<FName, double>& BuildCost, TMap<FName, double>& InOutSupplies,
		FCosmInterbodyLoad& OutLoad, FString& Error)
	{
		OutLoad = {};
		Error.Reset();
		auto* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		FCosmBodyInfo A, B;
		if (!Orbit || !From.IsValid() || !Endpoints(*Orbit, FromBody, ToBody, A, B)
			|| (!Neighbours(A, B) && A.ParentHandle != B.ParentHandle))
		{
			Error = TEXT("Select a direct planetary or moon destination");
			return false;
		}
		FCosmInterbodyLoad Load;
		Load.FromBody = FromBody;
		Load.From = From;
		Load.ToBody = ToBody;
		Load.Crew = Crew;
		Load.Seats = Seats(Definition, 0);
		if (Crew < 0 || Crew > Load.Seats) { Error = TEXT("Insufficient seats"); return false; }
		Load.Design = UCosmCareerSubsystem::DesignKey(Definition);
		Load.BuildCost = BuildCost;
		Load.FlightId = FGuid::NewGuid();
		// Reserve 30% over the nominal half-ellipse, with one day minimum
		// for parking, landing and small departures from the planned transfer.
		double TransferAxisM = 0.;
		double Mu = 0.;
		if (Neighbours(A, B))
		{
			const auto& Primary = A.Handle == B.ParentHandle ? A : B;
			TransferAxisM = (Primary.SurfaceRadiusM + Primary.AtmosphereTopM + (A.UniPosM - B.UniPosM).Size()) * 0.5;
			Mu = Primary.GM;
		}
		else
		{
			FCosmBodyInfo Parent;
			if (!Orbit->GetBodyInfo(A.ParentHandle, Parent) || Parent.GM <= 0.0)
			{
				Error = TEXT("No common central body");
				return false;
			}
			TransferAxisM = ((A.UniPosM - Parent.UniPosM).Size() + (B.UniPosM - Parent.UniPosM).Size()) * 0.5;
			Mu = Parent.GM;
		}
		if (Mu <= 0. || TransferAxisM <= 0.) { Error = TEXT("No transfer orbit for provisioning"); return false; }
		const double EnduranceSec = 1.3 * UE_DOUBLE_PI * FMath::Sqrt(FMath::Cube(TransferAxisM) / Mu);
		Load.Provisions = UCosmInterbodySubsystem::Supplies(Crew, EnduranceSec);
		const auto* Body = World->GetSubsystem<UCosmColonySubsystem>()->FindBodyState(ToBody);
		if (Crew > 0 && (!Body || Body->Colonies.IsEmpty()))
		{
			// Sealed starter stores are real freight. A subsequent flight to an
			// established colony needs only voyage supplies and the selected cargo.
			Load.Cargo.Add(TEXT("Water"), 1.);
			Load.Cargo.Add(TEXT("Food"), 4.);
			Load.Cargo.Add(TEXT("Air"), 2.);
		}
		if (!LoadCargo(*World, Load, TEXT("Food"), Error)) { return false; }
		for (const auto& Stock : Load.Cargo) { InOutSupplies.FindOrAdd(Stock.Key) += Stock.Value; }
		for (const auto& Stock : Load.Provisions) { InOutSupplies.FindOrAdd(Stock.Key) += Stock.Value; }
		InOutSupplies.FindOrAdd(TEXT("Power")) += 1.0;
		OutLoad = MoveTemp(Load);
		return true;
	}

	void Record(AVessel& Ship, const FCosmInterbodyLoad& Load)
	{
		if (!Load.FlightId.IsValid()) { return; }
		UWorld& World = *Ship.GetWorld();
		auto* Lines = World.GetSubsystem<UCosmInterbodySubsystem>();
		auto Flight = Load;
		Flight.VesselId = Ship.GetPersistentId();
		Flight.DepartSec = World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		Flight.FuelKg = Ship.GetFuelKg();
		Lines->RecordFlight(Flight);
		RestorePayload(Ship);
	}

	bool HasLoad(const AVessel& Ship)
	{
		return !Destination(Ship).IsNone();
	}

	FName Destination(const AVessel& Ship)
	{
		const auto* Lines = Ship.GetWorld()->GetSubsystem<UCosmInterbodySubsystem>();
		const auto* Load = Lines->FindFlight(Ship.GetPersistentId());
		return Load ? Load->ToBody : NAME_None;
	}

	bool LandingSite(AVessel& Ship, FName& OutBody, FCosmTileId& OutSite, FString& Error)
	{
		Error.Reset();
		auto* Colony = Ship.GetWorld()->GetSubsystem<UCosmColonySubsystem>();
		const auto Handle = Ship.GetVelocityReferenceBody();
		auto* Planet = Colony->FindPlanet(Handle);
		FVector RelM, RelMps;
		FCosmSurfaceSample Sample;
		if (!Planet || !CosmFlightSurface::CanRecover(Ship) || !Ship.GetBodyRelativeState(Handle, RelM, RelMps)
			|| !Planet->SampleSurface(Handle, Ship.GetStateUniverseTimeSec(), RelM, Sample)
			|| !Colony->GetTileIdAtDir(Planet, Sample.BodyFixedDir, OutSite))
		{
			Error = TEXT("Make a safe surface landing before cargo operations");
			return false;
		}
		OutBody = Colony->GetBodyName(Planet);
		return true;
	}

	bool CanDeliver(AVessel& Ship, FString& Error)
	{
		FName Body;
		FCosmTileId Site;
		if (!LandingSite(Ship, Body, Site, Error)) { return false; }
		auto& World = *Ship.GetWorld();
		const auto* Lines = World.GetSubsystem<UCosmInterbodySubsystem>();
		const auto* Load = Lines->FindFlight(Ship.GetPersistentId());
		const auto* Definition = Ship.GetVesselDefinition();
		const double Epoch = World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		if (!Load || !Definition || Load->ToBody != Body || Epoch <= Load->DepartSec
			|| Seats(*Definition, Ship.GetCurrentStage()) < Load->Crew || Ship.HasImpactDamage()
			|| !FMath::IsNearlyEqual(Ship.GetPayloadMassKg(), Load->PayloadKg, 1.e-5))
		{
			Error = TEXT("Check destination, surviving crew seats and flight manifest");
			return false;
		}
		if (World.GetSubsystem<UCosmColonySubsystem>()->SettledUniverseSec() + 1.0 < Epoch)
		{
			Error = TEXT("Waiting for destination accounts to settle");
			return false;
		}
		return true;
	}

	bool Deliver(AVessel& Ship, bool bCrewAlreadyAdmitted, FString& Error)
	{
		FName Body;
		FCosmTileId Site;
		if (!CanDeliver(Ship, Error) || !LandingSite(Ship, Body, Site, Error)) { return false; }
		auto& World = *Ship.GetWorld();
		auto* Lines = World.GetSubsystem<UCosmInterbodySubsystem>();
		const auto* Load = Lines->FindFlight(Ship.GetPersistentId());
		FCosmBodyInfo A, B;
		if (!Endpoints(*World.GetSubsystem<UCosmOrbitSubsystem>(), Load->FromBody, Body, A, B))
		{
			Error = TEXT("Missing departure or arrival body");
			return false;
		}
		if (!Lines->DeliverFlight(Ship.GetPersistentId(), Site, World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime(),
			Ship.GetFuelKg(), !Neighbours(A, B), bCrewAlreadyAdmitted, Error)) { return false; }
		Ship.OnManifestFuelTransfer.Unbind();
		Ship.SetPayloadMassKg(0.0);
		return true;
	}

	bool Reload(AVessel& Ship, FName ToBody, FString& Error)
	{
		auto& World = *Ship.GetWorld();
		auto* Colony = World.GetSubsystem<UCosmColonySubsystem>();
		auto* Lines = World.GetSubsystem<UCosmInterbodySubsystem>();
		FCosmInterbodyLoad Load;
		if (!LandingSite(Ship, Load.FromBody, Load.From, Error)) { return false; }
		const auto* Definition = Ship.GetVesselDefinition();
		if (HasLoad(Ship) || !Definition || !Ship.HasElectricalPower() || !Ship.CanOperateAfterDamage()
			|| Ship.GetFuelKg() <= 0.0 || !Definition->Parts.ContainsByPredicate([&](const auto& Part)
				{ return Part.Part && Part.Stage >= Ship.GetCurrentStage() && Part.Part->HasAntenna(); }))
		{
			Error = TEXT("Return requires an unloaded ship, antenna, power and remaining fuel");
			return false;
		}
		const auto& Routes = Lines->GetState().Routes;
		for (int32 I = Routes.Num() - 1; I >= 0; --I)
		{
			const auto& Route = Routes[I];
			if (Route.Proof.VesselId == Ship.GetPersistentId() && Route.Proof.ToBody == Load.FromBody
				&& Route.Proof.FromBody == ToBody && Route.To == Load.From)
			{
				Load.OutboundRouteId = Route.RouteId;
				break;
			}
		}
		if (!Load.OutboundRouteId.IsValid()) { Error = TEXT("Complete the original unloading here first"); return false; }
		Load.FlightId = FGuid::NewGuid();
		Load.bReusable = true;
		Load.ToBody = ToBody;
		Load.Design = UCosmCareerSubsystem::DesignKey(*Definition) + FString::Printf(TEXT("-S%d"), Ship.GetCurrentStage());
		Load.Seats = Seats(*Definition, Ship.GetCurrentStage());
		if (!LoadCargo(World, Load, TEXT("RareMinerals"), Error)) { return false; }
		// A pod with empty engines is still recoverable. Only allow it to
		// take export stock if the surviving assembly can lift that stock.
		const auto& Stats = Ship.GetStats();
		const int32 Stage = Ship.GetCurrentStage();
		FCosmBodyInfo Body;
		FVector RelM, RelMps;
		const auto Frame = Ship.GetVelocityReferenceBody();
		if (!Stats.StageThrustN.IsValidIndex(Stage) || Ship.GetCurrentStageFuelKg() <= 0.0
			|| !World.GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Frame, Body)
			|| !Ship.GetBodyRelativeState(Frame, RelM, RelMps) || RelM.SizeSquared() <= 0.0
			|| Stats.StageThrustN[Stage] <= (Ship.GetWetMassKg() + Load.PayloadKg) * Body.GM / RelM.SizeSquared())
		{
			Error = TEXT("The active stage cannot lift this cargo. Check fuel, thrust and requested mass");
			return false;
		}
		auto* Planet = Colony->FindPlanetByName(Load.FromBody);
		auto Debit = Load.Cargo;
		Debit.Add(TEXT("Power"), 1.0);
		if (!Colony->ReserveStock(Planet, Load.From.CellIndex, Load.FlightId, TEXT("ReturnCargo"), Debit, Error))
		{
			return false;
		}
		if (!Colony->CommitReservation(Load.FromBody, Load.FlightId, Error))
		{
			Colony->ReleaseReservation(Load.FromBody, Load.FlightId);
			return false;
		}
		Record(Ship, Load);
		return true;
	}

	void Abandon(AVessel& Ship, int32 RetainedCrew)
	{
		Ship.GetWorld()->GetSubsystem<UCosmInterbodySubsystem>()->AbandonFlight(Ship.GetPersistentId());
		RestorePayload(Ship, RetainedCrew);
	}

	void RestorePayload(AVessel& Ship, int32 RetainedCrew, const FCosmInterbodySnapshot* Snapshot)
	{
		auto* Lines = Ship.GetWorld()->GetSubsystem<UCosmInterbodySubsystem>();
		const FGuid Id = Ship.GetPersistentId();
		Ship.OnManifestFuelTransfer.Unbind();
		const auto* Load = Snapshot ? Snapshot->Flights.FindByPredicate(
			[Id](const auto& Entry) { return Entry.VesselId == Id; }) : Lines->FindFlight(Id);
		if (Load)
		{
			Ship.OnManifestFuelTransfer.BindWeakLambda(Lines, [Lines, Id](double Kg) { Lines->RecordTransfer(Id, Kg); });
			Ship.SetPayloadMassKg(Load->PayloadKg);
			return;
		}
		FCosmInterbodyLoad CrewOnly;
		CrewOnly.Crew = RetainedCrew;
		Ship.SetPayloadMassKg(UCosmInterbodySubsystem::MassKg(CrewOnly));
	}
}
