#include "CosmCareerSubsystem.h"

#include "CosmColonySubsystem.h"
#include "CosmContentCatalog.h"
#include "CosmFlightSurface.h"
#include "CosmInterbodyFlight.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "CosmPlayerController.h"
#include "CosmProjectLedger.h"
#include "CosmSignalSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

namespace CareerIndustry
{
	const FName Home(TEXT("Foundry-1"));
	const FName Moon(TEXT("Dustmoon"));

	AVessel* ActiveShip(UWorld* World)
	{
		auto* PC = World ? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
		return PC && !PC->IsVabMode() && !PC->IsColonyScreenOpen() && !PC->IsMapMode()
			? Cast<AVessel>(PC->GetPawn()) : nullptr;
	}

	bool CanAdvance(UWorld* World)
	{
		const auto* PC = World ? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
		auto* Vessel = PC ? Cast<AVessel>(PC->IsColonyScreenOpen() ? PC->GetPreColonyPawn() : static_cast<APawn*>(PC->GetPawn())) : nullptr;
		return !Vessel || Vessel->IsOnRails() || Vessel->IsLandedSleeping() || CosmFlightSurface::CanRecover(*Vessel);
	}

	const FCosmTileState* Site(const UCosmColonySubsystem& Colony, const FCosmTileId& Pad)
	{
		const auto* Body = Colony.FindBodyState(Home);
		return Body ? Body->Tiles.Find(Pad) : nullptr;
	}

	FString Bill(const TMap<FName, double>& Costs)
	{
		return FString::Printf(TEXT("%.0f parts / %.0f precision / %.2f t propellant"),
			Costs.FindRef(TEXT("Parts")), Costs.FindRef(TEXT("PrecisionParts")), Costs.FindRef(TEXT("Propellant")));
	}
}

FString UCosmCareerSubsystem::DesignKey(const UVesselDefinition& Craft)
{
	// Independent of transient object names, session GUIDs and the editable craft label.
	FString Layout;
	for (const auto& Item : Craft.Parts)
	{
		if (!Item.Part) { continue; }
		const auto& Part = *Item.Part;
		Layout += FString::Printf(TEXT("%s:%d:%d:%d:%d:%.6f:%.6f:%s|"), *Part.PartId.ToString(), Item.Stage,
			Item.Fairing.Petals, Item.Fairing.Version, Item.Fairing.bLegacyShroud ? 1 : 0,
			Part.Physics.DryMassKg, Part.Tank.CapacityKg, *Item.RelTransform.ToString());
	}
	return FGuid::NewDeterministicGuid(Layout).ToString(EGuidFormats::Digits);
}

TMap<FName, double> UCosmCareerSubsystem::ManufacturingCost(const UVesselDefinition& Craft)
{
	double Parts = 0.0;
	double Precision = 0.0;
	double FuelKg = 0.0;
	for (const auto& Item : Craft.Parts)
	{
		if (!Item.Part) { continue; }
		const auto& Part = *Item.Part;
		const double Tonnes = FMath::Max(0.0, Part.Physics.DryMassKg) / 1000.0;
		Parts += FMath::CeilToDouble(2.0 + 2.0 * Tonnes);
		FuelKg += FMath::Max(0.0, Part.Tank.CapacityKg);
		switch (Part.Category)
		{
		case EPartCategory::Engine:
			Parts += 5.0;
			Precision += Tonnes > 2.0 ? 3.0 : 2.0;
			break;
		case EPartCategory::Command: Precision += 2.0; break;
		case EPartCategory::Science: Precision += 3.0; break;
		case EPartCategory::Utility: if (Part.HasAntenna()) { Precision += 1.0; } break;
		default: break;
		}
	}
	TMap<FName, double> Cost;
	if (Parts > 0.0) { Cost.Add(TEXT("Parts"), Parts); }
	if (Precision > 0.0) { Cost.Add(TEXT("PrecisionParts"), Precision); }
	if (FuelKg > 0.0) { Cost.Add(TEXT("Propellant"), FuelKg / UCosmColonySubsystem::ResourceMassKg(TEXT("Propellant"))); }
	return Cost;
}

bool UCosmCareerSubsystem::SetProject(const UVesselDefinition& Craft, const FString& Name, const FString& CraftJson, FString& Error)
{
	if (!HasIndustrialLaunch()) { Error = TEXT("Complete the local rollout first"); return false; }
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	FCosmCareerProject Project;
	Project.Id = State.Project.Id.IsValid() ? State.Project.Id : FGuid::NewGuid();
	Project.Pad = State.Home;
	Project.Design = DesignKey(Craft);
	Project.CraftJson = CraftJson;
	Project.Name = Name.Left(80);
	Project.Required = ManufacturingCost(Craft);
	if (!Colony || !FCosmProjectLedger::Plan(*Colony, CareerIndustry::Home, Project.Pad, Project.Id, Project.Required, Error))
	{
		return false;
	}
	StopIndustrialWait();
	State.Project = MoveTemp(Project);
	Status = TEXT("Priority assembly assigned to the launch district.");
	return true;
}

bool UCosmCareerSubsystem::CancelProject(FString& Error)
{
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	if (!Colony || !FCosmProjectLedger::Cancel(*Colony, CareerIndustry::Home, State.Project.Pad, State.Project.Id, Error))
	{
		return false;
	}
	State.Project = {};
	StopIndustrialWait();
	Status = TEXT("Project cancelled. Materials returned to the launch district.");
	return true;
}

FString UCosmCareerSubsystem::GetIndustrialSummary() const
{
	if (!IsIndustrial()) { return {}; }
	const auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	const auto* Pad = Colony ? CareerIndustry::Site(*Colony, State.Home) : nullptr;
	FString Summary = State.Project.Id.IsValid() && Pad
		? FString::Printf(TEXT("%s  |  %s\nMissing: %s"), *State.Project.Name,
			FCosmProjectLedger::Missing(*Pad) <= 1.e-7 ? TEXT("READY") : TEXT("COLLECTING"),
			*CareerIndustry::Bill(Pad->ProjectDemand))
		: HasIndustrialLaunch() ? TEXT("B  /  Choose a priority assembly") : GetObjective();
	if (State.Project.Id.IsValid() && Pad)
	{
		Summary += TEXT("\nReserved: ") + CareerIndustry::Bill(Pad->ProjectStock);
	}
	if (WaitHandle) { Summary += TEXT("\nWaiting: ") + WaitLabel; }
	return Summary;
}

void UCosmVabSubsystem::FundIndustrialProject()
{
	auto* Career = GetWorld()->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
	FString Error;
	FString Json;
	if (!Career || !PreviewDefinition || !ValidationErrors.IsEmpty() || !EncodeCraft(Json)
		|| !Career->SetProject(*PreviewDefinition, GetCraftName(), Json, Error))
	{
		Notify(Error.IsEmpty() ? TEXT("Complete a valid connected craft first.") : Error, true);
		return;
	}
	Notify(TEXT("Project updated. Q shows protected stock and shortages."));
}

FString UCosmVabSubsystem::IndustrialBill() const
{
	if (!PreviewDefinition) { return TEXT("Empty assembly"); }
	FString Text = CareerIndustry::Bill(PreviewCost);
	const auto& Project = GetWorld()->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->GetState().Project;
	if (Project.Id.IsValid() && Project.Design != PreviewDesign)
	{
		auto Delta = [&](FName Id) { return PreviewCost.FindRef(Id) - Project.Required.FindRef(Id); };
		Text += FString::Printf(TEXT("\nUpdate would change cost by %+.0f parts / %+.0f precision / %+.2f t"),
			Delta(TEXT("Parts")), Delta(TEXT("PrecisionParts")), Delta(TEXT("Propellant")));
	}
	return Text;
}

bool UCosmVabSubsystem::RestoreIndustrialProject()
{
	const auto& Project = GetWorld()->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->GetState().Project;
	if (Project.CraftJson.IsEmpty()) { Notify(TEXT("Choose a priority assembly first."), true); return false; }
	return DecodeCraft(Project.CraftJson, Project.Name, true);
}

void UCosmCareerSubsystem::CycleDestination()
{
	if (!HasIndustrialLaunch()) { return; }
	TArray<FCosmBodyInfo> Bodies;
	GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetAllBodies(Bodies);
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	TArray<FName> Options { NAME_None };
	for (const auto& Body : Bodies)
	{
		const auto* Planet = Colony->FindPlanet(Body.Handle);
		const auto* Def = Planet ? Planet->GetPlanetDefinition() : nullptr;
		if (Def && Def->bColonizable && Body.Name != CareerIndustry::Home) { Options.AddUnique(Body.Name); }
	}
	if (Options.Remove(CareerIndustry::Moon)) { Options.Insert(CareerIndustry::Moon, 1); }
	State.Destination = Options[(Options.IndexOfByKey(State.Destination) + 1) % Options.Num()];
}

FString UCosmCareerSubsystem::TransportAction() const
{
	auto* Ship = CareerIndustry::ActiveShip(GetWorld());
	if (!Ship) { return {}; }
	const bool bLoaded = CosmInterbodyFlight::HasLoad(*Ship);
	if (Ship->HasImpactDamage()) { return bLoaded ? TEXT("Record cargo loss") : FString(); }
	if (!CosmFlightSurface::CanRecover(*Ship)) { return {}; }
	FCosmBodyInfo Frame;
	if (!GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Ship->GetVelocityReferenceBody(), Frame)) { return {}; }
	if (bLoaded)
	{
		if (CosmInterbodyFlight::Destination(*Ship) != Frame.Name) { return TEXT("Abandon freight assignment"); }
		return Frame.Name == CareerIndustry::Home || State.Settlements.Contains(Frame.Name)
			? TEXT("Unload at district") : TEXT("Deploy industrial outpost");
	}
	return Frame.Name != CareerIndustry::Home && State.Settlements.Contains(Frame.Name)
		? TEXT("Load return cargo to Foundry-1") : FString();
}

void UCosmCareerSubsystem::ActOnTransport(FString& Error)
{
	auto* Ship = CareerIndustry::ActiveShip(GetWorld());
	if (!Ship) { return; }
	if (!CosmInterbodyFlight::HasLoad(*Ship))
	{
		if (CosmInterbodyFlight::Reload(*Ship, CareerIndustry::Home, Error))
		{
			Status = TEXT("Payload aboard. Return to the launch district.");
		}
		return;
	}
	if (Ship->HasImpactDamage())
	{
		CosmInterbodyFlight::Abandon(*Ship);
		State.FlightCrew.Remove(Ship->GetPersistentId());
		Status = TEXT("Loss recorded.");
		return;
	}
	FName Body;
	FCosmTileId Site;
	if (!CosmInterbodyFlight::LandingSite(*Ship, Body, Site, Error)) { return; }
	if (Body != CosmInterbodyFlight::Destination(*Ship))
	{
		CosmInterbodyFlight::Abandon(*Ship, State.FlightCrew.FindRef(Ship->GetPersistentId()));
		Status = TEXT("Assignment released. Recover crew separately.");
		return;
	}
	if (Body == CareerIndustry::Home && Site != State.Home)
	{
		Error = FString::Printf(TEXT("Land at home district H%d before unloading"), State.Home.CellIndex);
		return;
	}
	if (!CosmInterbodyFlight::CanDeliver(*Ship, Error)) { return; }

	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	const auto* Planet = Colony->FindPlanetByName(Body);
	const auto* Tile = Planet ? Colony->GetTileState(Planet, Site.CellIndex) : nullptr;
	const bool bDeploy = !Tile || Tile->ColonyId.IsNone();
	if (bDeploy)
	{
		const int32 Crew = State.FlightCrew.FindRef(Ship->GetPersistentId());
		const auto* Catalog = UCosmContentCatalog::Get(*Ship);
		if (!Crew || !HasCrew(*Ship) || !Catalog || !Planet || State.Settlements.Contains(Body))
		{
			Error = TEXT("A crewed kit must reach the correct district.");
			return;
		}
		TArray<const UBuildingDefinition*> Kit;
		for (const TCHAR* Id : {TEXT("Habitat"), TEXT("Solar"), TEXT("AirRecycler"), TEXT("TransportLauncher"),
			TEXT("Mine"), TEXT("RareMine")})
		{
			Kit.Add(Catalog->ResolveBuilding(FName(Id)));
		}
		FName ColonyId;
		if (!Colony->DeployDistrict(Planet, Site, Kit, Crew, ColonyId, Error)) { return; }
		Colony->EnableIndustrialEconomy(Body, ColonyId, false);
		Colony->SetColonyDesignation(Body, ColonyId, ECosmColonyDesignation::MiningOutpost, Error);
		State.Settlements.Add(Body, Site);
	}
	if (!CosmInterbodyFlight::Deliver(*Ship, bDeploy, Error)) { return; }
	State.FlightCrew.Remove(Ship->GetPersistentId());
	if (Ship->GetPersistentId() == State.FlightId) { State.FlightId.Invalidate(); }
	Status = TEXT("Delivery recorded. Q > Transport shows unloaded routes.");
}


bool UCosmCareerSubsystem::WaitUntil(double EpochSec, const FString& Label, FString& Error)
{
	auto* Time = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!IsIndustrial() || !Time || !FMath::IsFinite(EpochSec) || EpochSec <= Time->GetUniverseTime()
		|| Time->IsWarpLocked() || Time->GetWarpRateCap() <= 1. || !CareerIndustry::CanAdvance(GetWorld()))
	{
		Error = TEXT("Time advance unavailable. Check flight safety and target time.");
		return false;
	}
	StopIndustrialWait();
	const double Now = Time->GetUniverseTime();
	WaitSafetyEpoch = Time->GetNextEventTime(Now);
	WaitEpoch = EpochSec;
	WaitLabel = Label;
	LastProgressSec = Now;
	WaitHandle = Time->RegisterEvent(EpochSec);
	Time->SetWarpRate(FMath::Clamp((EpochSec - Now) * 0.5, 2., 100000.));
	return true;
}

void UCosmCareerSubsystem::StopIndustrialWait()
{
	if (!WaitHandle) { return; }
	if (auto* Time = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr)
	{
		Time->UnregisterEvent(WaitHandle);
		Time->SetWarpRate(1.0);
	}
	WaitHandle = 0;
	bWaitProject = false;
	WaitResearch = 0.0;
	WaitLabel.Reset();
}

bool UCosmCareerSubsystem::WaitForIndustry(FString& Error)
{
	auto* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>();
	const auto* Body = Colony->FindBodyState(CareerIndustry::Home);
	const auto* Pad = CareerIndustry::Site(*Colony, State.Home);
	if (!Body || !Pad) { Error = TEXT("Home district unavailable"); return false; }
	const double Now = GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
	const bool bProject = State.Project.Id.IsValid();
	const double Goal = State.Stage == ECosmCareerStage::OrbitalResearch ? 20. :
		State.Stage == ECosmCareerStage::ExpeditionResearch ? 40. : 0.;
	if (bProject || Goal > 0.)
	{
		const double Short = bProject ? FCosmProjectLedger::Missing(*Pad)
			: Goal - State.MissionCredit - Colony->GetTileAvailableStock(CareerIndustry::Home, State.Home, TEXT("Research"));
		if (Short <= 1.e-7) { Error = TEXT("Materials already available."); return false; }
		// Bound each check so an interrupted delivery cannot spin time indefinitely.
		if (!WaitUntil(Now + 300.0, bProject ? TEXT("Project materials") : TEXT("Research"), Error)) { return false; }
		bWaitProject = bProject;
		WaitResearch = Goal;
		LastMissing = Short;
		return true;
	}
	double Target = TNumericLimits<double>::Max();
	FString Label;
	auto Consider = [&](double Epoch, const TCHAR* Name)
	{
		if (Epoch > Now && Epoch < Target) { Target = Epoch; Label = Name; }
	};
	for (const auto& Pair : Colony->GetBodyStates())
	{
		const auto& B = Pair.Value;
		for (const auto& Batch : B.FreightBatches)
		{
			Consider(Now + Batch.ArriveEconomySec - B.EconomyTimeSec, TEXT("Freight arrival"));
		}
		for (const auto& Job : B.BuildingPolicies)
		{
			Consider(Now + Job.Value.ExpansionRemainingSec, TEXT("Expansion"));
		}
	}
	if (auto* Routes = GetWorld()->GetSubsystem<UCosmInterbodySubsystem>())
	{
		for (const auto& Trip : Routes->GetState().Trips) { Consider(Trip.ArriveSec, TEXT("Transport arrival")); }
		for (const auto& Line : Routes->GetState().Routes)
		{
			if (Line.bEnabled) { Consider(Line.NextWindowSec, TEXT("Transfer window")); }
		}
	}
	if (Label.IsEmpty()) { Error = TEXT("No scheduled completion. Check Q for shortages."); return false; }
	return WaitUntil(Target, Label, Error);
}

void UCosmCareerSubsystem::TickIndustry(double NowSec)
{
	auto* World = GetWorld();
	auto* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	const auto* Pad = CareerIndustry::Site(*Colony, State.Home);
	if (!Pad) { return; }
	if (WaitHandle)
	{
		auto* Time = World->GetSubsystem<UCosmTimeSubsystem>();
		const auto* Home = Colony->FindColony(Colony->FindPlanet(HomeBody), State.HomeColony);
		const double Next = Time->GetNextEventTime(NowSec);
		if (Next > 0.0 && Next < WaitEpoch) { WaitSafetyEpoch = Next; }
		if (Time->IsWarpLocked() || Time->GetRequestedWarpRate() <= 1. || Time->GetWarpRateCap() <= 1.
			|| !CareerIndustry::CanAdvance(World)
			|| (WaitSafetyEpoch > 0. && NowSec >= WaitSafetyEpoch) || (Home && Home->bLifeSupportShortage))
		{
			StopIndustrialWait();
			Status = TEXT("Advance stopped. Check flight events and life support.");
		}
		else if (bWaitProject || WaitResearch > 0.)
		{
			const double Short = bWaitProject ? FCosmProjectLedger::Missing(*Pad) :
				WaitResearch - State.MissionCredit - Colony->GetTileAvailableStock(CareerIndustry::Home, State.Home, TEXT("Research"));
			if (Short < LastMissing - 1.e-7) { LastMissing = Short; LastProgressSec = NowSec; }
			if (Short <= 1.e-7 || NowSec - LastProgressSec >= 300.)
			{
				Status = Short <= 1.e-7 ? TEXT("Materials ready.") : TEXT("Advance stopped: supply stalled. Check Q.");
				StopIndustrialWait();
			}
			else if (NowSec >= WaitEpoch)
			{
				WaitEpoch = LastProgressSec + 300.;
				Time->UpdateEvent(WaitHandle, WaitEpoch);
			}
		}
		else if (NowSec >= WaitEpoch)
		{
			Status = WaitLabel + TEXT(" reached");
			StopIndustrialWait();
		}
	}
	if (!HasIndustrialLaunch()) { return; }
	if (!State.FirstLunarSupply.IsValid())
	{
		const auto* Routes = World->GetSubsystem<UCosmInterbodySubsystem>();
		for (const auto& Line : Routes->GetState().Routes)
		{
			if (Line.Proof.FromBody == CareerIndustry::Moon && Line.Proof.ToBody == CareerIndustry::Home && Line.To == State.Home
				&& (Line.Proof.Cargo.FindRef(TEXT("RareMinerals")) > 0. || Line.Delivered.FindRef(TEXT("RareMinerals")) > 0.))
			{
				State.FirstLunarSupply = Line.RouteId;
				break;
			}
		}
	}
	auto* Ship = CareerIndustry::ActiveShip(World);
	if (!Ship || Ship->HasImpactDamage()) { return; }
	const auto Frame = Ship->GetVelocityReferenceBody();
	FVector P, V;
	if (!Ship->GetBodyRelativeState(Frame, P, V)) { return; }
	if (Frame == HomeBody && Ship->GetPersistentId() == State.PendingDeepSpaceFlight
		&& P.Size() > State.HomeRelativeM.Size() + 100.)
	{
		State.bLocalDeepSpaceLaunch = true;
		State.PendingDeepSpaceFlight.Invalidate();
		Status = TEXT("Priority launch complete.");
	}
	if (Frame == HomeBody || NowSec < NextScanSec || !Ship->HasElectricalPower()) { return; }
	const auto* Planet = Colony->FindPlanet(Frame);
	if (!Planet || !Planet->GetPlanetDefinition()) { return; }
	const FName Body = Colony->GetBodyName(Planet);
	NextScanSec = NowSec + 1.0;
	const auto* Craft = Ship->GetVesselDefinition();
	const bool bInstrument = Craft && Craft->Parts.ContainsByPredicate([Ship](const FCosmVesselPartInstance& Item)
	{
		return Item.Part && Item.Stage >= Ship->GetCurrentStage() && Item.Part->Category == EPartCategory::Science;
	});
	if (!CosmFlightSurface::CanRecover(*Ship))
	{
		const auto* Signal = World->GetSubsystem<UCosmSignalSubsystem>();
		if (!bInstrument || (!HasCrew(*Ship) && (!Signal || !Signal->GetVesselStatus(Ship->GetFName()).bConnected))) { return; }
	}
	const FVector Local = ACosmPlanetActor::RotationAt(*Planet->GetPlanetDefinition(), Ship->GetStateUniverseTimeSec()).UnrotateVector(P);
	FCosmTileId Tile;
	if (Colony->GetTileIdAtDir(Planet, Local, Tile))
	{
		Colony->RecordOrbitalSurvey(Planet, Tile);
		LastScannedBody = Body;
	}
}
