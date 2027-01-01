#include "CosmCareerSubsystem.h"
#include "Performance/CosmLive.h"

#include "CosmColonySubsystem.h"
#include "CosmContentCatalog.h"
#include "CosmFlightSurface.h"
#include "CosmHexGrid.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "CosmSignal.h"
#include "CosmSignalSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"

namespace CosmCareerMission
{
	FVector Fixed(const ACosmPlanetActor* Planet, const FVector& PositionM, double EpochSec)
	{
		const auto* Def = Planet ? Planet->GetPlanetDefinition() : nullptr;
		return Def ? ACosmPlanetActor::RotationAt(*Def, EpochSec).UnrotateVector(PositionM) : PositionM;
	}

	const FName Foundry(TEXT("Foundry-1"));
	constexpr double BatchUnits = 20.0;
	constexpr double OrbitCost = 20.0;
	constexpr double LandingCost = 40.0;
	constexpr double RebuildCost = 30.0;

	const FCosmFreightLane* GetLane(const FCosmBodyColonyState* Body, FGuid Id)
	{
		return Body ? Body->FreightLanes.FindByPredicate(
			[Id](const auto& Lane) { return Lane.LaneId == Id; }) : nullptr;
	}

	bool IsBoundAboveAir(const AVessel& Ship, const FCosmBodyInfo& Body)
	{
		FOrbitalElements Orbit;
		FCosmBodyHandle Parent;
		return Ship.GetOrbitElements(Orbit, Parent) && Parent == Body.Handle
			&& Orbit.Eccentricity >= 0.0 && Orbit.Eccentricity < 1.0
			&& Orbit.SemiMajorAxisM * (1.0 - Orbit.Eccentricity) > Body.SurfaceRadiusM + Body.AtmosphereTopM
			&& Orbit.SemiMajorAxisM * (1.0 + Orbit.Eccentricity) < Body.SOIRadiusM;
	}

	bool ScanOre(UCosmColonySubsystem& Colony, const ACosmPlanetActor& Planet, const FVector& PositionM,
		const FCosmTileId& Home, FCosmTileAttributes& Land)
	{
		FCosmTileId Id;
		if (!Colony.GetTileIdAtDir(&Planet, PositionM, Id) || Id == Home) { return false; }
		const auto* Existing = Colony.GetTileState(&Planet, Id.CellIndex);
		if (Existing && !Existing->ColonyId.IsNone()) { return false; }
		// Direct neighbours share free low-volume transport. A remote base needs a freight route.
		const auto* Grid = Colony.GetGrid(&Planet);
		for (int32 N = 0; N < Grid->GetNeighborCount(Id.CellIndex); ++N)
		{
			if (Grid->GetNeighbor(Id.CellIndex, N) == Home.CellIndex) { return false; }
		}
		if (!Colony.GetTileAttributes(&Planet, Id.CellIndex, Land)
			|| Land.Terrain == ECosmTileTerrain::Ocean || Land.AreaM2 * Land.BuildableFraction * 0.6 < 600.0)
		{
			return false;
		}
		const auto* Definition = Planet.GetPlanetDefinition();
		if (!Definition || (Definition->bHasOcean && Planet.GetHeightAtDirMeters(Land.CenterDir)
			< Definition->SeaLevelMeters + 5.0)) { return false; }
		return Land.Deposits.ContainsByPredicate([](const FCosmResourceDeposit& Deposit)
		{
			return Deposit.ResourceId == TEXT("Metal") && Deposit.ReserveUnits >= 500.0;
		});
	}
}

void UCosmCareerSubsystem::Tick(float DeltaTime)
{
	COSM_LIVE(Career);
	using Stage = ECosmCareerStage;
	UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay() || !State.bEnabled) { return; }
	auto* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	auto* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	if (!Colony || !Orbit || !Colony->FindBodyState(CosmCareerMission::Foundry)) { return; }
	FCosmBodyInfo Body;
	if (StationWorld != World || !Orbit->GetBodyInfo(HomeBody, Body))
	{
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		for (const FCosmBodyInfo& Entry : Bodies)
		{
			if (Entry.Name == CosmCareerMission::Foundry)
			{
				BindCareerWorld(Entry);
				PreviousEpochSec = Entry.UniverseTimeSec;
				break;
			}
		}
		return;
	}

	const double NowSec = Body.UniverseTimeSec;
	const double BeginSec = PreviousEpochSec >= 0.0 ? PreviousEpochSec : NowSec;
	PreviousEpochSec = NowSec;
	if (IsIndustrial()) { TickIndustry(NowSec); }
	if (State.Stage >= Stage::ManualFreight && State.Stage <= Stage::Manufacturing)
	{
		UpdateFreight(*Colony);
		return;
	}
	if (!State.FlightId.IsValid() || State.Stage == Stage::Complete) { return; }
	// Once the last bit leaves the transmitter its arrival is independent of the ship.
	if (State.Stage == Stage::Atmosphere || State.Stage == Stage::Survey)
	{
		auto& Data = State.Stage == Stage::Survey ? State.Survey : State.Atmosphere;
		if (Data.Received()) { Receive(Data); return; }
		if (Data.Transfer.IsInFlight())
		{
			if (Data.Transfer.Advance({}, BeginSec, NowSec)) { Receive(Data); }
			return;
		}
	}
	AVessel* Ship = FindFlight();
	if (!Ship || Ship->HasImpactDamage())
	{
		Status = TEXT("Flight lost. Release assignment and try again.");
		bReadyToDeploy = false;
		if (Ship && State.FlightCrew.Remove(State.FlightId)) { Ship->SetPayloadMassKg(0.); }
		return;
	}
	FVector PositionM, VelocityMps;
	if (Ship->GetVelocityReferenceBody() != Body.Handle
		|| !Ship->GetBodyRelativeState(Body.Handle, PositionM, VelocityMps))
	{
		Status = TEXT("Return to Foundry-1 to continue.");
		bReadyToDeploy = false;
		return;
	}

	if (!State.bLiftedOff && PositionM.Size() > State.HomeRelativeM.Size() + 100.0)
	{
		State.bLiftedOff = true;
	}
	if (!State.bLiftedOff) { return; }
	if (State.Stage == Stage::Relaunch && State.RolloutParts > 0.0)
	{
		State.Stage = Stage::Complete;
		Status = FString::Printf(TEXT("Launched using %.0f locally supplied Parts."), State.RolloutParts);
	}
	else if (State.Stage == Stage::Expedition)
	{
		const auto* Planet = Colony->FindPlanet(Body.Handle);
		bReadyToDeploy = Planet && CosmFlightSurface::CanRecover(*Ship)
			&& Colony->FindTileAtDir(Planet, IsIndustrial() ? CosmCareerMission::Fixed(Planet, PositionM, NowSec) : PositionM) == State.Survey.District.CellIndex;
		if (bReadyToDeploy) { Status = TEXT("Landed. Crew and prefabs ready."); }
		else if (CosmFlightSurface::CanRecover(*Ship)) { Status = TEXT("Outside the surveyed district. Hop or recover."); }
		else { Status.Reset(); }
	}
	else if (State.Stage == Stage::Atmosphere || State.Stage == Stage::Survey)
	{
		Observe(*Ship, Body, PositionM, BeginSec, NowSec);
	}
}

void UCosmCareerSubsystem::Observe(AVessel& Ship, const FCosmBodyInfo& Body,
	const FVector& PositionM, double BeginSec, double EndSec)
{
	const bool bOrbital = State.Stage == ECosmCareerStage::Survey;
	auto& Data = bOrbital ? State.Survey : State.Atmosphere;
	if (!Data.Transfer.IsStarted())
	{
		const UVesselDefinition* Craft = Ship.GetVesselDefinition();
		if (!Craft || !Craft->Parts.ContainsByPredicate([&Ship](const FCosmVesselPartInstance& Item)
			{
				return Item.Part && Item.Stage >= Ship.GetCurrentStage() && Item.Part->Category == EPartCategory::Science;
			}))
		{
			Status = TEXT("Instrument missing. Release and rebuild the upper stage.");
			return;
		}
		if (!Ship.HasElectricalPower()) { Status = TEXT("Instrument unpowered."); return; }
		const double AltitudeM = PositionM.Size() - Body.SurfaceRadiusM;
		if (bOrbital)
		{
			if (!CosmCareerMission::IsBoundAboveAir(Ship, Body))
			{
				Status = TEXT("Establish a bound orbit with periapsis above the atmosphere.");
				return;
			}
			auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
			auto* Planet = Colony->FindPlanet(Body.Handle);
			FCosmTileAttributes Site;
			if (!Planet || !CosmCareerMission::ScanOre(*Colony, *Planet, IsIndustrial() ? CosmCareerMission::Fixed(Planet, PositionM, EndSec) : PositionM, State.Home, Site))
			{
				Status = TEXT("Scanning ground track for a dry metal deposit...");
				return;
			}
			Data.District = Site.Id;
			Data.SiteDir = Site.CenterDir;
			Colony->SetExpeditionSite(Body.Name, Site.Id);
		}
		else
		{
			if (AltitudeM < 10000.0 || AltitudeM >= Body.AtmosphereTopM)
			{
				Status = TEXT("Climb through the 10 km sounding band inside the atmosphere.");
				return;
			}
			Data.SiteDir = PositionM.GetSafeNormal();
		}
		Data.EpochSec = EndSec;
		Data.AltitudeM = AltitudeM;
		Data.VesselId = Ship.GetPersistentId();
		Data.Transfer.Start(bOrbital ? 262144.0 : 65536.0);
	}
	FCosmSignalStatus Link;
	UCosmSignalSubsystem* SignalSubsystem = GetWorld()->GetSubsystem<UCosmSignalSubsystem>();
	if (Ship.HasElectricalPower() && SignalSubsystem)
	{
		Link = SignalSubsystem->GetVesselStatus(Ship.GetFName());
	}
	// Route the single career downlink through the shared scheduler and publish
	// it as the active traffic flow so the map HUD shows the allocation/bottleneck.
	TArray<FCosmSignalFlow> Flows;
	if (Link.bConnected && Link.Route.bConnected)
	{
		FCosmSignalFlow& Flow = Flows.AddDefaulted_GetRef();
		Flow.Id = TEXT("CareerDownlink");
		Flow.Route = Link.Route;
		Flow.Priority = 0;
		Flow.Weight = 1.0;
		Flow.DemandBps = 0.0;
	}
	if (SignalSubsystem)
	{
		SignalSubsystem->ReportTrafficFlows(Flows);
	}
	double GrantedBps = 0.0;
	if (SignalSubsystem && SignalSubsystem->GetTrafficAllocations().IsValidIndex(0))
	{
		GrantedBps = SignalSubsystem->GetTrafficAllocations()[0].GrantedBps;
	}
	if (Data.Transfer.AdvanceAllocated(Link, GrantedBps, FMath::Max(BeginSec, Data.EpochSec), EndSec)) { Receive(Data); }
	else if (Data.Transfer.IsInFlight()) { Status = TEXT("Waiting for downlink arrival."); }
	else if (!Link.bConnected) { Status = TEXT("Stored on board. Restore signal or recover."); }
	else { Status = FString::Printf(TEXT("Downlink: %.1f kbit remaining"), Data.Transfer.GetRemainingBits() / 1000.0); }
}

void UCosmCareerSubsystem::Receive(FCosmCareerObservation& Data)
{
	if (!Data.Received() || Data.VesselId != State.FlightId) { return; }
	if (Data.District.IsValid())
	{
		auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
		if (!Colony->RecordOrbitalSurvey(Colony->FindPlanet(HomeBody), Data.District))
		{
			Status = TEXT("Waiting for district map.");
			return;
		}
	}
	State.Stage = Data.District.IsValid() ? ECosmCareerStage::ExpeditionResearch : ECosmCareerStage::OrbitalResearch;
	State.FlightId.Invalidate();
	Status = Data.bRecovered ? TEXT("Observation recovered.") : TEXT("Downlink received.");
}

bool UCosmCareerSubsystem::DeployOutpost(AVessel& Ship, FString& Error)
{
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	auto* Planet = Colony->FindPlanet(HomeBody);
	const auto* Catalog = UCosmContentCatalog::Get(Ship);
	const auto* Base = Planet ? Colony->GetTileState(Planet, State.Home.CellIndex) : nullptr;
	if (!Base) { Error = TEXT("Base unavailable"); return false; }
	const double InitialProduction = Base->ProducedUnits.FindRef(TEXT("Parts"));
	FVector P, V;
	const int32 Crew = State.FlightCrew.FindRef(Ship.GetPersistentId());
	if (!bReadyToDeploy || !State.bLiftedOff || !Planet || !Catalog || !HasCrew(Ship) || Crew < 1
		|| Ship.GetVelocityReferenceBody() != HomeBody || !Ship.GetBodyRelativeState(HomeBody, P, V)
		|| Colony->FindTileAtDir(Planet, IsIndustrial() ? CosmCareerMission::Fixed(Planet, P, Ship.GetStateUniverseTimeSec()) : P) != State.Survey.District.CellIndex || !CosmFlightSurface::CanRecover(Ship))
	{
		Error = TEXT("Land the crewed expedition safely in the selected district first");
		return false;
	}

	TArray<const UBuildingDefinition*> Kit;
	for (const TCHAR* Id : { TEXT("Habitat"), TEXT("Solar"), TEXT("Mine"), TEXT("TransportLauncher") })
	{
		Kit.Add(Catalog->ResolveBuilding(FName(Id)));
	}
	// A staffed water extractor takes two priority jobs. Smaller parties start with tanked supplies.
	if (Crew >= 3) { Kit.Add(Catalog->ResolveBuilding(TEXT("WaterExtractor"))); }
	if (!Colony->DeployDistrict(Planet, State.Survey.District, Kit, Crew, State.Outpost, Error)) { return false; }
	Colony->SetExpeditionSite(NAME_None, {});
	if (IsIndustrial()) { Colony->EnableIndustrialEconomy(CosmCareerMission::Foundry, State.Outpost, false); }
	Colony->SetColonyDesignation(CosmCareerMission::Foundry, State.Outpost, ECosmColonyDesignation::MiningOutpost, Error);
	State.FlightCrew.Remove(State.FlightId);
	Ship.SetPayloadMassKg(0.);
	State.FlightId.Invalidate();
	bReadyToDeploy = false;
	State.InitialProduction = InitialProduction;
	State.Stage = ECosmCareerStage::ManualFreight;
	Status = FString::Printf(TEXT("%d residents admitted. Mining started."), Crew);
	return true;
}

bool UCosmCareerSubsystem::DispatchFirstBatch(UCosmColonySubsystem& Colony, FString& Error)
{
	using namespace CosmCareerMission;
	const auto* Planet = Colony.FindPlanet(HomeBody);
	if (!Planet || !Colony.GetTileState(Planet, State.Home.CellIndex)) { Error = TEXT("Base unavailable"); return false; }
	if (!State.Lane.IsValid() && !Colony.CreateFreightLane(Planet, State.Survey.District, State.Home,
		TEXT("Metal"), BatchUnits, 10.0, 20.0, 0.0, State.Lane, Error)) { return false; }
	ECosmBlockReason Block;
	if (!Colony.DispatchFreightBatch(Foundry, State.Lane, true, State.ManualBatch, Block, Error)) { return false; }
	State.Stage = ECosmCareerStage::AutomaticFreight;
	Status = TEXT("Manual flight dispatched. Wait for unloading.");
	return true;
}

void UCosmCareerSubsystem::UpdateFreight(UCosmColonySubsystem& Colony)
{
	using namespace CosmCareerMission;
	const auto* Body = Colony.FindBodyState(Foundry);
	if (!Body) { return; }
	if (State.Stage == ECosmCareerStage::ManualFreight && !State.Lane.IsValid())
	{
		// Q can create the same route as the mission button. Follow its real identity.
		const auto* Existing = Body->FreightLanes.FindByPredicate([this](const auto& Entry)
		{
			return Entry.From == State.Survey.District && Entry.To == State.Home
				&& Entry.ResourceId == TEXT("Metal") && Entry.BatchSize >= BatchUnits;
		});
		if (!Existing) { return; }
		State.Lane = Existing->LaneId;
	}
	const auto* Lane = GetLane(Body, State.Lane);
	if (!Lane) { return; }
	if (State.Stage == ECosmCareerStage::ManualFreight)
	{
		if (const auto* Manual = Body->FreightBatches.FindByPredicate([this](const auto& Cargo)
			{ return Cargo.LaneId == State.Lane && Cargo.bManual; }))
		{
			State.ManualBatch = Manual->BatchId;
		}
		else if (Lane->bVerifiedManualDelivery)
		{
			// Time warp can finish unloading between two game ticks.
			const FName Scope(*State.Lane.ToString(EGuidFormats::Digits));
			if (const auto* Receipt = Body->VerificationReceipts.FindByPredicate([Scope](const auto& Entry)
				{ return Entry.Domain == ECosmDelegationDomain::Freight && Entry.ScopeKey == Scope; }))
			{
				State.ManualBatch = Receipt->EvidenceId;
			}
		}
		if (!State.ManualBatch.IsValid()) { return; }
		State.Stage = ECosmCareerStage::AutomaticFreight;
	}
	if (!Lane->bVerifiedManualDelivery) { Status = TEXT("Manual cargo in transit."); return; }
	const auto* Outpost = Colony.FindColony(Colony.FindPlanet(HomeBody), State.Outpost);
	if (!Lane->bAutoEnabled || !Outpost || !Outpost->bDelegateFreight)
	{
		Status = TEXT("First shipment delivered. Enable auto freight.");
		State.Stage = ECosmCareerStage::AutomaticFreight;
		return;
	}
	State.Stage = ECosmCareerStage::Manufacturing;
	const auto* Base = Body->Tiles.Find(State.Home);
	if (!Base) { return; }
	const double Made = Base->ProducedUnits.FindRef(TEXT("Parts")) - State.InitialProduction;
	Status = FString::Printf(TEXT("Auto cargo %.0f / %.0f Metal   Made %.0f / %.0f Parts"),
		Lane->AutomaticDeliveryUnits, BatchUnits, Made, 2.0 * BatchUnits);
	if (Lane->AutomaticDeliveryUnits >= BatchUnits && Made >= BatchUnits * 2.0)
	{
		State.Stage = ECosmCareerStage::Relaunch;
		GetWorld()->GetSubsystem<UCosmVabSubsystem>()->SetEnforceColonyLaunchParts(true);
		Status = TEXT("Factory qualified. 10 Parts per connected part.");
	}
}

bool UCosmCareerSubsystem::SpendResearch(double Cost, FString& Error)
{
	const double Credit = FMath::Min(State.MissionCredit, Cost);
	Cost -= Credit;
	if (Cost == 0) { State.MissionCredit -= Credit; return true; }
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	const FGuid Id = FGuid::NewGuid();
	if (!Colony->ReserveStock(Colony->FindPlanet(HomeBody), State.Home.CellIndex, Id,
		TEXT("Research"), { { TEXT("Research"), Cost } }, Error)) { return false; }
	if (Colony->CommitReservation(CosmCareerMission::Foundry, Id, Error)) { State.MissionCredit -= Credit; return true; }
	Colony->ReleaseReservation(CosmCareerMission::Foundry, Id);
	return false;
}

void UCosmCareerSubsystem::TakeAction()
{
	using namespace CosmCareerMission;
	using Stage = ECosmCareerStage;
	if (!IsEnabled() || !GetWorld() || GetActionLabel().IsEmpty()) { return; }
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	if (!Colony || !Colony->FindPlanet(HomeBody)) { return; }

	FString Error;
	if (HasIndustrialLaunch())
	{
		ActOnTransport(Error);
	}
	else if (State.Stage == Stage::OrbitalResearch || State.Stage == Stage::ExpeditionResearch)
	{
		const bool bOrbit = State.Stage == Stage::OrbitalResearch;
		if (SpendResearch(bOrbit ? OrbitCost : LandingCost, Error))
		{
			State.Stage = bOrbit ? Stage::Survey : Stage::Expedition;
			Status = bOrbit ? TEXT("Orbital scanner unlocked.") : TEXT("Crewed expedition kit unlocked.");
		}
	}
	else if (State.Stage == Stage::ManualFreight)
	{
		DispatchFirstBatch(*Colony, Error);
	}
	else if (State.Stage == Stage::AutomaticFreight)
	{
		if (Colony->SetFreightLaneAuto(Foundry, State.Lane, true, Error))
		{
			State.Stage = Stage::Manufacturing;
		}
	}
	else if (State.Stage == Stage::Expedition && bReadyToDeploy)
	{
		if (AVessel* Ship = FindFlight()) { DeployOutpost(*Ship, Error); }
	}
	else if (State.FlightId.IsValid())
	{
		// Reassignment is explicit. No free recovery, no return of crew or production credits.
		if (State.Stage == Stage::Atmosphere) { State.Atmosphere = {}; }
		if (State.Stage == Stage::Survey)
		{
			Colony->SetExpeditionSite(NAME_None, {});
			State.Survey = {};
		}
		State.FlightId.Invalidate();
		State.bLiftedOff = false;
		Status = TEXT("Assignment released. Recover surviving crews independently.");
	}
	else if (State.Kits == 0 && SpendResearch(RebuildCost, Error))
	{
		++State.Kits;
		Status = TEXT("Replacement flight hardware ready.");
	}
	if (!Error.IsEmpty()) { Status = Error; }
}
