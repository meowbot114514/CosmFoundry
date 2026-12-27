#include "CosmCareerSubsystem.h"

#include "CosmColonySubsystem.h"
#include "CosmContentCatalog.h"
#include "CosmInterbodyFlight.h"
#include "CosmFlightSurface.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmSignalSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"

namespace CosmCareer
{
	const FName HomeBody(TEXT("Foundry-1"));

	int32 Seats(const UVesselDefinition* Craft, int32 Stage)
	{
		int32 Total = 0;
		if (Craft)
		{
			for (const auto& Item : Craft->Parts)
			{
				if (Item.Part && Item.Stage >= Stage)
				{
					Total += FMath::Clamp(Item.Part->CrewCapacity, 0, 16);
				}
			}
		}
		return Total;
	}

	bool FindHome(UWorld* World, FCosmBodyInfo& Home)
	{
		auto* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		if (!Orbit) { return false; }
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		for (const auto& Body : Bodies)
		{
			if (Body.Name == HomeBody)
			{
				Home = Body;
				return true;
			}
		}
		return false;
	}

	bool ValidSample(const FCosmCareerObservation& Sample)
	{
		if (!Sample.Transfer.IsValid() || !FMath::IsFinite(Sample.EpochSec)
			|| !FMath::IsFinite(Sample.AltitudeM) || Sample.SiteDir.ContainsNaN())
		{
			return false;
		}
		if (!Sample.Transfer.IsStarted()) { return !Sample.bRecovered && !Sample.VesselId.IsValid(); }
		return Sample.VesselId.IsValid() && Sample.SiteDir.IsNormalized() && Sample.AltitudeM > 0.0;
	}
}

TStatId UCosmCareerSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmCareerSubsystem, STATGROUP_Tickables);
}

bool UCosmCareerSubsystem::AwardMission(const FString& Id, int32 Credit)
{
	if (!State.bEnabled || Credit <= 0 || Credit > 1000 || Id.IsEmpty() || Id.Len() > 96
		|| State.PaidMissions.Contains(Id) || State.PaidMissions.Num() >= 4096) { return false; }
	State.PaidMissions.Add(Id);
	State.MissionCredit += Credit;
	return true;
}

bool UCosmCareerSubsystem::Validate(const FCosmCareerState& Candidate, FString& OutError)
{
	using EStage = ECosmCareerStage;
	if (!FMath::IsFinite(Candidate.MissionCredit) || Candidate.MissionCredit < 0
		|| Candidate.PaidMissions.Num() > 4096 || Candidate.MissionCredit > 1000.0 * Candidate.PaidMissions.Num())
	{
		OutError = TEXT("Invalid mission credit ledger");
		return false;
	}
	for (const FString& Id : Candidate.PaidMissions)
	{
		if (Id.IsEmpty() || Id.Len() > 96) { OutError = TEXT("Invalid paid mission id"); return false; }
	}
	if (Candidate.Project.Id.IsValid() && (Candidate.Stage != EStage::Complete || !Candidate.bIndustrial || !Candidate.bEnabled
		|| Candidate.Project.CraftJson.IsEmpty()
		|| Candidate.Project.Design.IsEmpty() || Candidate.Project.Pad != Candidate.Home
		|| Candidate.Project.Required.IsEmpty()))
	{
		OutError = TEXT("Invalid industrial project");
		return false;
	}
	if (!Candidate.bEnabled) { return true; }
	const EStage Stage = Candidate.Stage;
	if (Stage > EStage::Complete || !Candidate.Home.IsValid() || Candidate.HomeColony.IsNone()
		|| Candidate.HomeRelativeM.ContainsNaN() || Candidate.HomeRelativeM.IsNearlyZero()
		|| !Candidate.BaseShip.IsValid() || !Candidate.HangarDir.IsNormalized() || Candidate.Kits < 0 || Candidate.Kits > 4
		|| !FMath::IsFinite(Candidate.InitialProduction) || Candidate.InitialProduction < 0.0
		|| !FMath::IsFinite(Candidate.RolloutParts) || Candidate.RolloutParts < 0.0
		|| !CosmCareer::ValidSample(Candidate.Atmosphere) || !CosmCareer::ValidSample(Candidate.Survey)
		|| (Stage >= EStage::OrbitalResearch && !Candidate.Atmosphere.Received())
		|| (Stage >= EStage::ExpeditionResearch && (!Candidate.Survey.Received()
			|| !Candidate.Survey.District.IsValid() || Candidate.Survey.District == Candidate.Home))
		|| (Stage >= EStage::ManualFreight && Candidate.Outpost.IsNone())
		|| (Stage >= EStage::AutomaticFreight && (!Candidate.Lane.IsValid() || !Candidate.ManualBatch.IsValid()))
		|| (Stage == EStage::Complete && Candidate.RolloutParts <= 0.0))
	{
		OutError = TEXT("Invalid flight program, landing site or observation data");
		return false;
	}
	int32 Total = 0;
	for (const auto& Entry : Candidate.FlightCrew)
	{
		if (!Entry.Key.IsValid() || Entry.Value < 1 || Entry.Value > 3 || (Total += Entry.Value) > (Candidate.bIndustrial ? 1000000 : 16))
		{
			OutError = TEXT("Invalid expedition crew manifest");
			return false;
		}
	}
	return true;
}

void UCosmCareerSubsystem::Restore(const FCosmCareerState& Saved)
{
	StopIndustrialWait();
	const bool bLeavingCareer = State.bEnabled && !Saved.bEnabled;
	State = Saved;
	TrackedShip.Reset();
	StationWorld.Reset();
	LastScannedBody = NAME_None;
	NextScanSec = 0.0;
	HomeBody = {};
	PreviousEpochSec = -1;
	bReadyToDeploy = false;
	Status.Reset();
	UWorld* World = GetWorld();
	if (auto* Colony = World ? World->GetSubsystem<UCosmColonySubsystem>() : nullptr)
	{
		Colony->SetExpeditionSite(NAME_None, {});
	}
	if (auto* Vab = World ? World->GetSubsystem<UCosmVabSubsystem>() : nullptr)
	{
		if (State.bEnabled || bLeavingCareer) { Vab->SetEnforceColonyLaunchParts(State.bEnabled && RequiresParts()); }
	}
	if (auto* Signal = World ? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr)
	{
		Signal->SetCareerMode(State.bEnabled);
		if (State.bEnabled)
		{
			FCosmBodyInfo Body;
			if (CosmCareer::FindHome(World, Body)) { BindCareerWorld(Body); }
		}
	}
}

void UCosmCareerSubsystem::BindCareerWorld(const FCosmBodyInfo& Body)
{
	if (State.Stage <= ECosmCareerStage::Expedition && State.Survey.District.IsValid())
	{
		GetWorld()->GetSubsystem<UCosmColonySubsystem>()->SetExpeditionSite(Body.Name, State.Survey.District);
	}
	auto* Signal = GetWorld()->GetSubsystem<UCosmSignalSubsystem>();
	if (!Signal) { return; }
	Signal->SetCareerMode(true);
	Signal->ClearGroundStations();
	const double RadiusM = FMath::Max3(State.HomeRelativeM.Size(), Body.SurfaceRadiusM, Body.VisualRadiusM);
	Signal->RegisterGroundStationOnBody(TEXT("Home_Base"), Body.Handle,
		State.HomeRelativeM.GetSafeNormal() * (RadiusM + 10.0), UCosmSignalSubsystem::MakeDefaultGroundAntennas(true));
	StationWorld = GetWorld();
	HomeBody = Body.Handle;
}

bool UCosmCareerSubsystem::BeginCareer(AVessel& BaseVessel)
{
	auto Fail = [this](const FString& Error)
	{
		Status = Error;
		UE_LOG(LogTemp, Error, TEXT("CosmCareer: %s"), *Error);
		if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 20.f, FColor::Red, Error); }
		return false;
	};
	UWorld* World = BaseVessel.GetWorld();
	auto* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	auto* Vab = World->GetSubsystem<UCosmVabSubsystem>();
	auto* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	const auto* Catalog = UCosmContentCatalog::Get(BaseVessel);
	FCosmBodyInfo Body;
	FCosmCareerState Fresh;
	FVector Pad, Up, Forward;
	if (!Colony || !Origin || !Vab || !Catalog || !CosmCareer::FindHome(World, Body)
		|| !Vab->GetBasePadWorld(Pad, Up, Forward) || !Vab->GetSelectedSiteLocalDir(Fresh.HangarDir))
	{
		return Fail(TEXT("Career requires Foundry-1 and an operational launch pad"));
	}
	const auto* Planet = Colony->FindPlanet(Body.Handle);
	Fresh.HomeRelativeM = Origin->ToUniverseM(Pad) - Body.UniPosM;
	if (!Planet || !Planet->GetPlanetDefinition() || !Colony->GetTileIdAtDir(Planet,
		ACosmPlanetActor::RotationAt(*Planet->GetPlanetDefinition(), Body.UniverseTimeSec)
			.UnrotateVector(Fresh.HomeRelativeM), Fresh.Home))
	{
		return Fail(TEXT("Could not locate the base district"));
	}
	TArray<const UBuildingDefinition*> Kit;
	for (const TCHAR* Id : { TEXT("Habitat"), TEXT("Solar"), TEXT("WaterExtractor"), TEXT("ResearchLab"),
		TEXT("ProductionZone"), TEXT("TransportLauncher"), TEXT("LaunchPad") })
	{
		Kit.Add(Catalog->ResolveBuilding(FName(Id)));
	}
	FString Error;
	if (!Colony->DeployDistrict(Planet, Fresh.Home, Kit, 16, Fresh.HomeColony, Error)) { return Fail(Error); }
	Colony->SetColonyDesignation(Body.Name, Fresh.HomeColony, ECosmColonyDesignation::IndustrialColony, Error);
	Fresh.bIndustrial = Colony->EnableIndustrialEconomy(Body.Name, Fresh.HomeColony, true);
	if (!Fresh.bIndustrial) { return Fail(TEXT("Could not initialize starting industry")); }
	Fresh.BaseShip = BaseVessel.GetPersistentId();
	Fresh.bEnabled = true;
	Restore(Fresh);
	return true;
}

bool UCosmCareerSubsystem::HasCrew(const AVessel& Ship) const
{
	if (!State.bEnabled) { return CosmCareer::Seats(Ship.GetVesselDefinition(), Ship.GetCurrentStage()) > 0; }
	return Ship.GetPersistentId() == State.BaseShip || (State.FlightCrew.Contains(Ship.GetPersistentId())
		&& CosmCareer::Seats(Ship.GetVesselDefinition(), Ship.GetCurrentStage()) > 0);
}

bool UCosmCareerSubsystem::IsSurveyed(FName Body, const FCosmTileId& District) const
{
	if (HasIndustrialLaunch())
	{
		auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
		const auto* Ledger = Colony ? Colony->FindBodyState(Body) : nullptr;
		const auto* Site = Ledger ? Ledger->Tiles.Find(District) : nullptr;
		if (Site && (Site->bSurveyed || !Site->ColonyId.IsNone())) { return true; }
	}
	return !State.bEnabled || (Body == CosmCareer::HomeBody && (District == State.Home
		|| (State.Survey.Received() && District == State.Survey.District)));
}

AVessel* UCosmCareerSubsystem::FindFlight()
{
	if (!State.FlightId.IsValid()) { return nullptr; }
	if (TrackedShip.IsValid() && TrackedShip->GetWorld() == GetWorld()
		&& TrackedShip->GetPersistentId() == State.FlightId) { return TrackedShip.Get(); }
	for (TActorIterator<AVessel> It(GetWorld()); It; ++It)
	{
		if (It->GetPersistentId() == State.FlightId) { TrackedShip = *It; return *It; }
	}
	return nullptr;
}

bool UCosmCareerSubsystem::PrepareLaunch(const UVesselDefinition& Craft, const FCosmTileId& Pad,
	double PartsCost, FCosmCareerLaunch& OutLaunch, FString& Error) const
{
	using EStage = ECosmCareerStage;
	OutLaunch = {};
	const bool bScience = State.Stage == EStage::Atmosphere || State.Stage == EStage::Survey;
	if (Pad != State.Home)
	{
		Error = TEXT("Return to the program launch site");
		return false;
	}
	if (!RequiresParts() && !bScience && State.Stage != EStage::Expedition)
	{
		Error = TEXT("Complete the pending program objective first");
		return false;
	}
	if (State.FlightId.IsValid() && State.Stage != EStage::Complete)
	{
		Error = TEXT("Recover or release the current flight first");
		return false;
	}
	if (!RequiresParts() && State.Kits == 0)
	{
		Error = TEXT("Order a replacement kit with 30 Research");
		return false;
	}
	bool bInstrument = false;
	bool bRadio = false;
	double FuelKg = 0;
	for (const auto& Item : Craft.Parts)
	{
		if (!Item.Part) { continue; }
		bInstrument |= Item.Part->Category == EPartCategory::Science;
		bRadio |= Item.Part->HasAntenna();
		FuelKg += Item.Part->Tank.CapacityKg;
	}
	const int32 Seats = CosmCareer::Seats(&Craft, 0);
	if (bScience && !bInstrument)
	{
		Error = TEXT("Attach a Science instrument to the flight stack");
		return false;
	}
	if (State.Stage == EStage::Expedition && Seats == 0)
	{
		Error = TEXT("The landing party needs a crew pod");
		return false;
	}
	if (Seats == 0 && !bRadio)
	{
		Error = TEXT("An uncrewed craft needs an antenna");
		return false;
	}
	const bool bTransport = HasIndustrialLaunch() && !State.Destination.IsNone();
	if (bTransport && !State.Settlements.Contains(State.Destination) && Seats == 0)
	{
		Error = TEXT("First landing requires a crew pod");
		return false;
	}
	OutLaunch.Crew = FMath::Min(Seats, State.Stage == EStage::Expedition || bTransport ? 3 : 1);
	const auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	const auto* Base = Colony->FindColony(Colony->FindPlanetByName(CosmCareer::HomeBody), State.HomeColony);
	if (!Base || Base->Population.EmployablePop - OutLaunch.Crew < 7)
	{
		Error = TEXT("Recover previous crews to keep seven workers at home");
		return false;
	}
	if (HasIndustrialLaunch())
	{
		OutLaunch.Supplies = ManufacturingCost(Craft);
		OutLaunch.Parts = OutLaunch.Supplies.FindRef(TEXT("Parts"));
		if (State.Project.Id.IsValid() && State.Project.Design == DesignKey(Craft))
		{
			OutLaunch.ProjectId = State.Project.Id;
			const auto* Site = Colony->FindBodyState(CosmCareer::HomeBody)->Tiles.Find(Pad);
			OutLaunch.LunarPrecision = Site ? Site->ProjectLunarPrecision : 0.;
		}
		if (bTransport)
		{
			const auto Costs = OutLaunch.Supplies;
			if (!CosmInterbodyFlight::Prepare(GetWorld(), Craft, CosmCareer::HomeBody, Pad, State.Destination,
				OutLaunch.Crew, Costs, OutLaunch.Supplies, OutLaunch.Freight, Error)) { return false; }
		}
		return true;
	}
	// Real-scale tanks carry ~2.6x the old propellant mass, so the water
	// charge is 1 unit per 2 t of propellant: the stock three-stage rocket
	// (124 t) charges 62 Water, which fits the 100-unit base stock on the
	// first career launch.
	if (FuelKg > 0.0) { OutLaunch.Supplies.Add(TEXT("Water"), FuelKg / 2000.0); }
	if (RequiresParts())
	{
		OutLaunch.Parts = PartsCost;
		OutLaunch.Supplies.Add(TEXT("Parts"), PartsCost);
	}
	return true;
}

void UCosmCareerSubsystem::RecordLaunch(AVessel& Ship, const FCosmCareerLaunch& Launch)
{
	if (Launch.Crew > 0)
	{
		State.FlightCrew.Add(Ship.GetPersistentId(), Launch.Crew);
		if (Launch.Freight.ToBody.IsNone()) { CosmInterbodyFlight::RestorePayload(Ship, Launch.Crew); }
	}
	if (!RequiresParts()) { --State.Kits; }
	if (Launch.ProjectId.IsValid() && Launch.ProjectId == State.Project.Id)
	{
		if (Launch.LunarPrecision > 1.e-7 && State.Project.Required.FindRef(TEXT("PrecisionParts")) >= Launch.LunarPrecision - 1.e-7)
		{
			State.LaunchedLunarPrecision = Launch.LunarPrecision;
			State.PendingDeepSpaceFlight = Ship.GetPersistentId();
		}
		State.Project = {};
		StopIndustrialWait();
	}
	if (!Launch.Freight.ToBody.IsNone())
	{
		CosmInterbodyFlight::Record(Ship, Launch.Freight);
		State.Destination = NAME_None;
	}
	State.RolloutParts = Launch.Parts;
	State.FlightId = Ship.GetPersistentId();
	State.bLiftedOff = false;
	TrackedShip = &Ship;
	bReadyToDeploy = false;
	Status.Reset();
}

bool UCosmCareerSubsystem::RecoverFlight(AVessel& Ship)
{
	if (!State.bEnabled || !CosmFlightSurface::CanRecover(Ship)) { return false; }
	FCosmBodyInfo Body;
	if (!CosmCareer::FindHome(GetWorld(), Body) || Ship.GetVelocityReferenceBody() != Body.Handle) { return false; }
	const FGuid Id = Ship.GetPersistentId();
	if (CosmInterbodyFlight::HasLoad(Ship))
	{
		Status = TEXT("Unload or release the freight assignment first.");
		return false;
	}
	const int32 Crew = State.FlightCrew.FindRef(Id);
	if (Crew > 0)
	{
		FString Error;
		if (!GetWorld()->GetSubsystem<UCosmColonySubsystem>()->AdmitCrewBatch(
			Body.Name, State.HomeColony, Crew, Crew, Error)) { Status = Error; return false; }
		State.FlightCrew.Remove(Id);
		Ship.SetPayloadMassKg(0.);
	}
	bool bRecovered = Crew > 0;
	for (auto* Sample : { &State.Atmosphere, &State.Survey })
	{
		if (Sample->VesselId == Id && Sample->Transfer.IsStarted() && !Sample->Received())
		{
			Sample->bRecovered = true;
			Receive(*Sample);
			bRecovered = true;
		}
	}
	if (Id == State.FlightId && bRecovered && !(State.Stage == ECosmCareerStage::Survey && State.Survey.Received()))
	{
		State.FlightId.Invalidate();
	}
	return bRecovered;
}
