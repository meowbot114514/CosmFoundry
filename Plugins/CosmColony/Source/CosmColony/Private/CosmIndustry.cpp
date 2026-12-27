#include "CosmColonySubsystem.h"

#include "CosmInterbodySubsystem.h"
#include "Engine/World.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"

namespace CosmIndustry
{
	constexpr double Epsilon = 1.e-8;
	constexpr double ReserveSeconds[] = { 60., 300., 1800., 7200. };

	template<class T>
	auto* ColonyById(T* Body, FName Id)
	{
		return Body ? Body->Colonies.FindByPredicate([Id](const FCosmColony& C) { return C.ColonyId == Id; }) : nullptr;
	}

	bool IsEssential(FName Id)
	{
		return Id == TEXT("Water") || Id == TEXT("Air") || Id == TEXT("Food") || Id == TEXT("Power");
	}

	bool MatchesDesignation(ECosmColonyDesignation Designation, FName Id)
	{
		switch (Designation)
		{
		case ECosmColonyDesignation::MiningOutpost:
			return Id == TEXT("Mine") || Id == TEXT("MetalMine") || Id == TEXT("RareMine");
		case ECosmColonyDesignation::IndustrialColony:
			return Id == TEXT("ProductionZone") || Id == TEXT("ConcretePlant") || Id == TEXT("ConsumerFactory");
		case ECosmColonyDesignation::AgriculturalColony: return Id == TEXT("Farm");
		case ECosmColonyDesignation::TechnologyCenter: return Id == TEXT("PrecisionFactory");
		case ECosmColonyDesignation::ResearchCenter: return Id == TEXT("ResearchLab");
		case ECosmColonyDesignation::SupplyBase: return Id == TEXT("TransportLauncher") || Id == TEXT("WaterExtractor");
		case ECosmColonyDesignation::SpaceIndustry:
			return Id == TEXT("PropellantPlant") || Id == TEXT("PrecisionFactory") || Id == TEXT("ProductionZone");
		default: return false;
		}
	}

	FName MethodFor(const UBuildingDefinition& Def, const FCosmBuildingPolicy& Policy)
	{
		return Def.FindProductionMethod(Policy.ProductionMethodId) ? Policy.ProductionMethodId : Def.DefaultMethodId;
	}

	bool NeedsDeposit(FName Id, const FCosmTileState& Tile)
	{
		return Id == TEXT("Metal") || Id == TEXT("Concrete") || Id == TEXT("RareMinerals")
			|| (Id == TEXT("Water") && !Tile.bBreathable);
	}
}

const TArray<FCosmCommodity>& UCosmColonySubsystem::Commodities()
{
	static const TArray<FCosmCommodity> Goods = {
		{ TEXT("Power"), TEXT("Energy"), TEXT("kWh"), 0., 20., 100 },
		{ TEXT("Water"), TEXT("Life"), TEXT("m3"), 1000., 5., 100 },
		{ TEXT("Air"), TEXT("Life"), TEXT("tank"), 10., 2., 100 },
		{ TEXT("Food"), TEXT("Life"), TEXT("crate"), 50., 5., 100 },
		{ TEXT("Concrete"), TEXT("Material"), TEXT("block"), 500., 0., 20 },
		{ TEXT("Metal"), TEXT("Material"), TEXT("ingot"), 100., 0., 60 },
		{ TEXT("RareMinerals"), TEXT("Material"), TEXT("crate"), 50., 0., 60 },
		{ TEXT("Parts"), TEXT("Industrial"), TEXT("kit"), 100., 0., 50 },
		{ TEXT("PrecisionParts"), TEXT("Industrial"), TEXT("kit"), 25., 0., 50 },
		{ TEXT("Propellant"), TEXT("Industrial"), TEXT("t"), 1000., 0., 50 },
		{ TEXT("ConsumerGoods"), TEXT("Life"), TEXT("crate"), 50., 0., 30 },
		{ TEXT("Research"), TEXT("Knowledge"), TEXT("point"), 0., 0., 0 }
	};
	return Goods;
}

double UCosmColonySubsystem::ResourceMassKg(FName ResourceId)
{
	const FCosmCommodity* Found = Commodities().FindByPredicate(
		[ResourceId](const FCosmCommodity& G) { return G.Id == ResourceId; });
	return Found ? Found->MassKg : 0.;
}

bool UCosmColonySubsystem::EnableIndustrialEconomy(FName BodyName, FName ColonyId, bool bHome)
{
	FCosmBodyColonyState* Body = FindBodyState(BodyName);
	FCosmColony* Colony = CosmIndustry::ColonyById(Body, ColonyId);
	if (!Colony || Colony->Tiles.IsEmpty()) { return false; }
	if (Colony->bIndustrialEconomy) { return true; }
	FCosmTileState* Tile = Body->Tiles.Find(Colony->Tiles[0]);
	if (!Tile) { return false; }
	if (Body->SettledUniverseTimeSec < 0.)
	{
		Body->SettledUniverseTimeSec = FMath::Max(0., GetCurrentUniverseTimeSec() - Body->EconomyRemainderSec);
	}
	Colony->bIndustrialEconomy = true;
	Colony->bUsesWorkforce = true;
	Colony->bHomeRecruitment = bHome;
	Colony->Population.Technicians = bHome ? FMath::Min(2, Colony->Population.EmployablePop) : 0;
	Tile->Inventory.FindOrAdd(TEXT("Food")) += bHome ? 400. : 80.;
	Tile->Inventory.FindOrAdd(TEXT("Air")) += 40.;
	if (bHome)
	{
		Tile->Inventory.FindOrAdd(TEXT("Propellant")) += 150.;
		Tile->Inventory.FindOrAdd(TEXT("PrecisionParts")) += 30.;
	}
	const bool bExternalAir = !bHome && Tile->Buildings.ContainsByPredicate([this](const FGuid& Id)
	{
		const auto* Building = BuildingRuntimes.Find(Id);
		return Building && Building->DefinitionId == TEXT("AirRecycler");
	});
	for (const FGuid& Id : Tile->Buildings)
	{
		FCosmBuildingPolicy& Policy = Body->BuildingPolicies.FindOrAdd(Id);
		Policy.BuildingId = Id;
		const FCosmBuildingRuntime* Runtime = BuildingRuntimes.Find(Id);
		// A three-person prefab team keeps one extractor operator, leaving a miner and a dispatcher.
		if (!bHome && Runtime && Runtime->DefinitionId == TEXT("WaterExtractor"))
		{
			Policy.MaxWorkersCap = 1;
			Policy.LockedWorkers = 1;
		}
		if (!bHome && Runtime && Runtime->DefinitionId == TEXT("RareMine")) { Policy.Priority = 2; }
		if (bExternalAir && Runtime && Runtime->DefinitionId == TEXT("Habitat"))
		{
			Policy.ProductionMethodId = TEXT("conservation");
		}
	}
	AssignIndustrialJobs(*Body, *Colony);
	++StateRevision;
	return true;
}

bool UCosmColonySubsystem::SetIndustrialPolicy(
	FName BodyName, FName ColonyId, const FCosmIndustrialPolicy& Policy, FString& OutError)
{
	OutError.Reset();
	FCosmColony* Colony = CosmIndustry::ColonyById(FindBodyState(BodyName), ColonyId);
	if (!Colony || !Colony->bIndustrialEconomy || Policy.Growth > 3 || Policy.Migration > 3
		|| Policy.Reserve > 3 || Policy.Education > 2)
	{
		OutError = TEXT("Select an industrial colony and valid policy levels");
		return false;
	}
	for (const auto& Rule : Policy.Trade)
	{
		if (ResourceMassKg(Rule.Key) <= 0. || Rule.Value > ECosmTradePolicy::Forbidden)
		{
			OutError = TEXT("Only physical cargo accepts trade policies");
			return false;
		}
	}
	Colony->Industry = Policy;
	++StateRevision;
	return true;
}

bool UCosmColonySubsystem::PreviewProductionMethod(
	FName BodyName, const FGuid& BuildingId, FName MethodId, FCosmMethodPreview& Out) const
{
	Out = {};
	const auto* Body = FindBodyState(BodyName);
	const auto* Runtime = BuildingRuntimes.Find(BuildingId);
	const auto* Def = Runtime && Runtime->BodyName == BodyName ? FindBuildingDefinition(Runtime->DefinitionId) : nullptr;
	const auto* Next = Def ? Def->FindProductionMethod(MethodId) : nullptr;
	if (!Body || !Next) { return false; }
	const auto* Tile = Body->Tiles.Find(Runtime->TileId);
	const auto* Colony = Tile ? CosmIndustry::ColonyById(Body, Tile->ColonyId) : nullptr;
	if (!Colony) { return false; }
	const auto Policy = Body->BuildingPolicies.FindRef(BuildingId);
	const FName OldId = CosmIndustry::MethodFor(*Def, Policy);
	const auto* Old = Def->FindProductionMethod(OldId);
	Out.WorkerDelta = Policy.Scale * (Next->RequiredJobs - Def->GetEffectiveRequiredJobs(OldId));
	Out.TechnicianDelta = Colony->bIndustrialEconomy
		? Policy.Scale * (Next->TechnicianJobs - (Old ? Old->TechnicianJobs : 0)) : 0;
	Out.PowerDelta = Policy.Scale * (Next->ConsumptionPerSec.FindRef(TEXT("Power"))
		- Def->GetEffectiveConsumption(OldId).FindRef(TEXT("Power")));
	int32 Spare = Colony->Population.EmployablePop;
	int32 Trained = Colony->Population.Technicians;
	for (const auto& Pair : BuildingRuntimes)
	{
		const auto& Other = Pair.Value;
		if (Pair.Key != BuildingId && Other.BodyName == BodyName && Colony->Tiles.Contains(Other.TileId)
			&& Other.State == EConstructionState::Active)
		{
			Spare -= Other.AssignedWorkers;
			Trained -= Other.AssignedTechnicians;
		}
	}
	if (Colony->bIndustrialEconomy && (MethodId == TEXT("automated") || MethodId == TEXT("high_power_mining")))
	{
		// ProducedUnits is a saved cumulative counter. Spending research on mission
		// evidence never locks a previously available industrial method.
		Out.ResearchRequired = 60.;
		for (const auto& Ledger : Bodies)
		{
			for (const auto& District : Ledger.Value.Tiles)
			{
				const auto* Owner = CosmIndustry::ColonyById(&Ledger.Value, District.Value.ColonyId);
				if (Owner && Owner->bIndustrialEconomy)
				{
					Out.ResearchAvailable += District.Value.ProducedUnits.FindRef(TEXT("Research"));
				}
			}
		}
	}
	if (Out.ResearchAvailable + CosmIndustry::Epsilon < Out.ResearchRequired)
	{
		Out.BlockReason = ECosmBlockReason::InsufficientResearch;
	}
	else if (Next->bOpenAir && !Tile->bBreathable) { Out.BlockReason = ECosmBlockReason::InvalidTerrain; }
	else if (Colony->bIndustrialEconomy && Next->TechnicianJobs * Policy.Scale > Trained)
	{
		Out.BlockReason = ECosmBlockReason::InsufficientTechnicians;
	}
	else if (Next->RequiredJobs * Policy.Scale > (Policy.MaxWorkersCap < 0 ? Spare : FMath::Min(Spare, Policy.MaxWorkersCap)))
	{
		Out.BlockReason = ECosmBlockReason::InsufficientWorkers;
	}
	else
	{
		for (const auto& Input : Next->ConsumptionPerSec)
		{
			if (GetTileAvailableStock(BodyName, Tile->Id, Input.Key) < Input.Value * Policy.Scale)
			{
				Out.BlockReason = Input.Key == TEXT("Power")
					? ECosmBlockReason::InsufficientPower : ECosmBlockReason::InsufficientInputs;
				if (Input.Key == TEXT("Power")) { break; }
			}
		}
	}
	return true;
}

TMap<FName,double> UCosmColonySubsystem::IndustryCost(
	const UBuildingDefinition& Definition, int32 CurrentScale, double& OutDurationSec)
{
	OutDurationSec = CurrentScale <= 0 ? FMath::Max(15., Definition.BuildTimeSec) : 30. * CurrentScale;
	TMap<FName, double> Cost = Definition.BuildCost;
	if (Cost.IsEmpty()) { Cost.Add(TEXT("Metal"), 15.); }
	if (CurrentScale >= 2) { Cost.FindOrAdd(TEXT("Concrete")) += CurrentScale * 5.; }
	if (CurrentScale >= 3) { Cost.FindOrAdd(TEXT("Parts")) += CurrentScale * 2.; }
	return Cost;
}

bool UCosmColonySubsystem::StartIndustry(
	const ACosmPlanetActor* Planet, int32 CellIndex, FName DefinitionId, FString& OutError)
{
	OutError.Reset();
	const FName BodyName = GetBodyName(Planet);
	auto* Body = FindBodyState(BodyName);
	auto* Tile = GetTileState(Planet, CellIndex);
	auto* Colony = Tile ? CosmIndustry::ColonyById(Body, Tile->ColonyId) : nullptr;
	static const TSet<FName> Types = {
		TEXT("Habitat"), TEXT("Farm"), TEXT("Solar"), TEXT("ResearchLab"), TEXT("Mine"), TEXT("MetalMine"),
		TEXT("WaterExtractor"), TEXT("ConcretePlant"), TEXT("ProductionZone"), TEXT("TransportLauncher"),
		TEXT("PrecisionFactory"), TEXT("RareMine"), TEXT("ConsumerFactory"), TEXT("PropellantPlant"),
		TEXT("AirRecycler"), TEXT("LaunchPad"), TEXT("Hangar")
	};
	if (!Colony || !Colony->bIndustrialEconomy || !Types.Contains(DefinitionId))
	{
		OutError = TEXT("Select a settled industrial district and a known facility");
		return false;
	}
	const auto* Def = FindOrCreateDelegatedBuildingDefinition(DefinitionId);
	if (!Def || !ValidateBuildingPlacement(Planet, CellIndex, *Def, OutError)) { return false; }
	for (const auto& Product : Def->ProductionPerSec)
	{
		if (CosmIndustry::NeedsDeposit(Product.Key, *Tile) && Tile->DepositRemaining.FindRef(Product.Key) <= 0.)
		{
			OutError = FString::Printf(TEXT("No usable deposit: %s"), *Product.Key.ToString());
			return false;
		}
	}
	if (Colony->Population.EmployablePop <= 0)
	{
		OutError = TEXT("No construction workforce");
		return false;
	}
	const FGuid Id = FGuid::NewGuid();
	double Duration = 0.;
	const auto Cost = IndustryCost(*Def, 0, Duration);
	if (!ReserveStock(Planet, CellIndex, Id, TEXT("Industry"), Cost, OutError)) { return false; }
	FName Placed;
	if (!PlaceBuilding(Planet, CellIndex, Id, *Def, Placed, OutError))
	{
		ReleaseReservation(BodyName, Id);
		return false;
	}
	if (!CommitReservation(BodyName, Id, OutError))
	{
		UnregisterBuilding(Planet, CellIndex, Id);
		ReleaseReservation(BodyName, Id);
		return false;
	}
	Tile->DelegatedBuildingDefinitions.Add(Id, DefinitionId);
	auto& Policy = Body->BuildingPolicies.Add(Id);
	Policy.BuildingId = Id;
	Policy.LockedWorkers = Def->BaseJobSlots;
	Policy.Scale = 0;
	Policy.ExpansionRemainingSec = Duration;
	RegisterBuildingRecord(BodyName, Tile->Id, Id, *Def, EConstructionState::Constructing);
	RecordDelegationVerification(BodyName, ECosmDelegationDomain::Construction, Placed, Id);
	return true;
}

bool UCosmColonySubsystem::CanExpandBuilding(FName BodyName, const FGuid& BuildingId, FString& OutError)
{
	OutError.Reset();
	auto* Body = FindBodyState(BodyName);
	auto* Runtime = BuildingRuntimes.Find(BuildingId);
	auto* Planet = FindPlanetByName(BodyName);
	auto* Tile = Body && Runtime && Runtime->BodyName == BodyName ? Body->Tiles.Find(Runtime->TileId) : nullptr;
	auto* Colony = Tile ? CosmIndustry::ColonyById(Body, Tile->ColonyId) : nullptr;
	const auto* Def = Colony ? FindBuildingDefinition(Runtime->DefinitionId) : nullptr;
	if (!Def || !Planet || !Colony->bIndustrialEconomy || Colony->Population.EmployablePop < 1
		|| Runtime->State != EConstructionState::Active)
	{
		OutError = TEXT("Select an active facility with a construction workforce");
		return false;
	}
	const auto Existing = Body->BuildingPolicies.FindRef(BuildingId);
	if (Existing.ExpansionRemainingSec > 0. || Existing.Scale >= 64)
	{
		OutError = TEXT("Construction in progress or scale limit reached");
		return false;
	}
	if (!ValidateBuildingPlacement(Planet, Tile->Id.CellIndex, *Def, OutError)) { return false; }
	for (const auto& Product : Def->ProductionPerSec)
	{
		if (CosmIndustry::NeedsDeposit(Product.Key, *Tile) && Tile->DepositRemaining.FindRef(Product.Key) <= 0.)
		{
			OutError = TEXT("Deposit missing or exhausted");
			return false;
		}
	}
	double Duration = 0.;
	const auto Cost = IndustryCost(*Def, Existing.Scale, Duration);
	return HasAvailableStock(BodyName, Tile->Id, Cost, OutError);
}

bool UCosmColonySubsystem::ExpandBuilding(FName BodyName, const FGuid& BuildingId, FString& OutError)
{
	if (!CanExpandBuilding(BodyName, BuildingId, OutError)) { return false; }
	auto* Body = FindBodyState(BodyName);
	const auto& Runtime = BuildingRuntimes.FindChecked(BuildingId);
	const auto* Planet = FindPlanetByName(BodyName);
	auto* Tile = &Body->Tiles.FindChecked(Runtime.TileId);
	const auto Existing = Body->BuildingPolicies.FindRef(BuildingId);
	double Duration = 0.;
	const auto* Def = FindBuildingDefinition(Runtime.DefinitionId);
	const auto Cost = IndustryCost(*Def, Existing.Scale, Duration);
	const FGuid Request = FGuid::NewDeterministicGuid(
		FString::Printf(TEXT("%s/Scale/%d"), *BuildingId.ToString(), Existing.Scale));
	if (!ReserveStock(Planet, Tile->Id.CellIndex, Request, TEXT("Expansion"), Cost, OutError)
		|| !CommitReservation(BodyName, Request, OutError)) { return false; }
	Tile->BuildingAreaM2.FindOrAdd(BuildingId) += Def->GetEffectiveAreaM2();
	auto& Policy = Body->BuildingPolicies.FindOrAdd(BuildingId);
	Policy.BuildingId = BuildingId;
	Policy.ExpansionRemainingSec = Duration;
	Policy.DemandSec = 0.;
	RecordDelegationVerification(BodyName, ECosmDelegationDomain::Construction, Tile->ColonyId, Request);
	++StateRevision;
	return true;
}

void UCosmColonySubsystem::AssignIndustrialJobs(const FCosmBodyColonyState& Body, const FCosmColony& Colony)
{
	struct FPosition
	{
		FCosmBuildingRuntime* Runtime;
		int32 Target;
		int32 Priority;
		bool bEssential;
		bool bPreferred;
		bool bLocked;
	};
	TArray<FPosition> Positions;
	for (const auto& Site : Colony.Tiles)
	{
		const auto* Tile = Body.Tiles.Find(Site);
		if (!Tile) { continue; }
		for (const auto& Id : Tile->Buildings)
		{
			auto* Runtime = BuildingRuntimes.Find(Id);
			const auto* Def = Runtime ? FindBuildingDefinition(Runtime->DefinitionId) : nullptr;
			if (!Def || Runtime->State != EConstructionState::Active) { continue; }
			const auto Policy = Body.BuildingPolicies.FindRef(Id);
			const FName Method = CosmIndustry::MethodFor(*Def, Policy);
			const auto* Recipe = Def->FindProductionMethod(Method);
			Runtime->RequiredWorkers = Policy.Scale * Def->GetEffectiveRequiredJobs(Method);
			Runtime->RequiredTechnicians = Policy.Scale * (Recipe ? Recipe->TechnicianJobs : 0);
			Runtime->AssignedWorkers = Runtime->AssignedTechnicians = 0;
			Runtime->StaffingRatio = Runtime->RequiredWorkers ? 0. : 1.;
			if (!Runtime->RequiredWorkers) { continue; }
			const bool bDepot = Runtime->DefinitionId == TEXT("TransportLauncher");
			const bool bShift = bDepot && Tile->DepotShiftUntilSec > Body.EconomyTimeSec + CosmIndustry::Epsilon;
			const int32 Max = Policy.MaxWorkersCap < 0 ? Runtime->RequiredWorkers
				: FMath::Min(Policy.MaxWorkersCap, Runtime->RequiredWorkers);
			const int32 Locked = bShift ? 1 : FMath::Min(Max, Policy.LockedWorkers);
			const bool bVital = Def->bLifeSupportPriority || bShift;
			const bool bFavored = CosmIndustry::MatchesDesignation(Colony.Designation, Runtime->DefinitionId)
				|| (Tile->Specialization == ECosmDistrictSpecialization::Industry && Def->BuildingId == TEXT("ProductionZone"))
				|| (Tile->Specialization == ECosmDistrictSpecialization::Extraction && Def->BuildingId == TEXT("Mine"));
			Positions.Add({ Runtime, Max, bShift ? MAX_int32 : Policy.Priority, bVital, bFavored, Locked > 0 });
			// A one-person team's operator changes shift only for a real dispatch.
			if (bDepot && !bShift && Colony.Population.EmployablePop == 1) { Positions.Last().Target = 0; }
			if (!bVital && !Colony.bDelegateJobs) { Positions.Last().Target = FMath::Min(Positions.Last().Target, Locked); }
		}
	}
	Positions.Sort([](const FPosition& A, const FPosition& B)
	{
		if (A.bEssential != B.bEssential) { return A.bEssential; }
		if (A.bLocked != B.bLocked) { return A.bLocked; }
		if (A.Priority != B.Priority) { return A.Priority > B.Priority; }
		if (A.bPreferred != B.bPreferred) { return A.bPreferred; }
		return A.Runtime->InstanceId < B.Runtime->InstanceId;
	});
	int32 Free = Colony.Population.EmployablePop;
	int32 Qualified = Colony.Population.Technicians;
	// Fill life support, then explicit locks and finally vacancies. Each technician
	// occupies one of the total slots. Ordinary positions can draw on surplus specialists.
	for (int32 Phase = 0; Phase < 3; ++Phase)
	{
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			for (const auto& Position : Positions)
			{
				auto& Runtime = *Position.Runtime;
				if ((Phase == 0) != Position.bEssential || (Phase == 2 && !Colony.bDelegateJobs)) { continue; }
				const int32 Target = Phase == 1 ? FMath::Min(Position.Target,
					Body.BuildingPolicies.FindRef(Runtime.InstanceId).LockedWorkers) : Position.Target;
				const int32 Slots = FMath::Min(Free, Target - Runtime.AssignedWorkers);
				if (Slots <= 0) { continue; }
				if (Pass == 0)
				{
					const int32 Take = FMath::Min3(Slots, Qualified, Runtime.RequiredTechnicians - Runtime.AssignedTechnicians);
					Runtime.AssignedTechnicians += Take;
					Runtime.AssignedWorkers += Take;
					Qualified -= Take;
					Free -= Take;
				}
				else if (Runtime.AssignedTechnicians || !Runtime.RequiredTechnicians)
				{
					const int32 Vacant = Runtime.RequiredWorkers - Runtime.RequiredTechnicians
						- (Runtime.AssignedWorkers - Runtime.AssignedTechnicians);
					const int32 Take = FMath::Min(Vacant, Slots);
					Free -= Take;
					Qualified = FMath::Min(Free, Qualified);
					Runtime.AssignedWorkers += Take;
				}
			}
		}
	}
	for (const auto& Position : Positions)
	{
		auto& R = *Position.Runtime;
		const int32 Ordinary = R.RequiredWorkers - R.RequiredTechnicians;
		R.StaffingRatio = FMath::Min(Ordinary ? double(R.AssignedWorkers - R.AssignedTechnicians) / Ordinary : 1.,
			R.RequiredTechnicians ? double(R.AssignedTechnicians) / R.RequiredTechnicians : 1.);
	}
}

void UCosmColonySubsystem::ConsumeResidentSupplies(FCosmBodyColonyState& Body, double DeltaSec)
{
	for (auto& Colony : Body.Colonies)
	{
		if (!Colony.bIndustrialEconomy || Colony.Tiles.IsEmpty()) { continue; }
		auto* Tile = Body.Tiles.Find(Colony.Tiles[0]);
		if (!Tile) { continue; }
		Tile->ResidentDemandPerSec.Reset();
		Tile->ResidentConsumptionPerSec.Reset();
		Colony.bLifeSupportShortage = false;
		const int32 Residents = Colony.Population.ResidentPop;
		if (Residents <= 0) { continue; }
		auto Consume = [&](FName Id, double UnitsPerDay)
		{
			const double Rate = UnitsPerDay * Residents / 86400.;
			const double Units = FMath::Min(Rate * DeltaSec, GetTileAvailableStock(Body.BodyName, Tile->Id, Id));
			Tile->ResidentDemandPerSec.Add(Id, Rate);
			Tile->ResidentConsumptionPerSec.Add(Id, Units / DeltaSec);
			if (Units > 0.)
			{
				Tile->Inventory.FindChecked(Id) -= Units;
				Tile->ConsumedUnits.FindOrAdd(Id) += Units;
			}
			return Units + 1.e-12 >= Rate * DeltaSec;
		};
		// A resident's daily supplies are 1.5 kg food, 3 kg water and 1 kg breathable air.
		Colony.bLifeSupportShortage |= !Consume(TEXT("Water"), 0.003);
		Colony.bLifeSupportShortage |= !Consume(TEXT("Food"), 0.03);
		if (!Tile->bBreathable) { Colony.bLifeSupportShortage |= !Consume(TEXT("Air"), 0.1); }
		Consume(TEXT("ConsumerGoods"), 0.01);
	}
}

void UCosmColonySubsystem::AdvanceDemographics(FCosmBodyColonyState& Body, double ElapsedSec)
{
	for (auto& Colony : Body.Colonies)
	{
		if (!Colony.bIndustrialEconomy || Colony.Tiles.IsEmpty()) { continue; }
		const auto* Core = Body.Tiles.Find(Colony.Tiles[0]);
		if (!Core) { continue; }
		auto& P = Colony.Population;
		const int32 Graduated = P.MaturityEconomySec.RemoveAll([&Body](double When)
		{
			return When <= Body.EconomyTimeSec + CosmIndustry::Epsilon;
		});
		P.EmployablePop = FMath::Min(P.ResidentPop, P.EmployablePop + Graduated);
		int32 Jobs = 0, Employed = 0;
		bool bAcademy = false;
		for (const auto& Site : Colony.Tiles)
		{
			const auto* Tile = Body.Tiles.Find(Site);
			if (!Tile) { continue; }
			for (const auto& Id : Tile->Buildings)
			{
				const auto* R = BuildingRuntimes.Find(Id);
				if (!R || R->State != EConstructionState::Active) { continue; }
				Jobs += R->RequiredWorkers;
				Employed += R->AssignedWorkers;
				bAcademy |= R->DefinitionId == TEXT("CommandCenter")
					|| (R->DefinitionId == TEXT("ResearchLab") && R->StaffingRatio > 0. && !R->bStarved);
			}
		}
		const int32 Housing = GetColonyHousingCapacity(Body.BodyName, Colony.ColonyId);
		const bool bSupplied = !Colony.bLifeSupportShortage && Housing >= P.ResidentPop;
		const bool bComfort = Core->ResidentConsumptionPerSec.FindRef(TEXT("ConsumerGoods")) > 0.;
		const double Weight = 1. - FMath::Exp(-ElapsedSec / 600.);
		P.SupplyScore += ((bSupplied ? 1. : 0.) - P.SupplyScore) * Weight;
		P.ComfortScore += ((bComfort ? 1. : 0.) - P.ComfortScore) * Weight;
		P.LivingStandard = !bSupplied || P.SupplyScore < 0.5 ? 0 : P.SupplyScore < 0.85 ? 1 :
			P.ComfortScore < 0.5 ? 2 : Employed * 5 < P.EmployablePop * 4 || P.ComfortScore < 0.9 ? 3 : 4;
		if (P.LivingStandard < 2 || P.ResidentPop <= 0) { continue; }
		const int32 TrainingTarget = FMath::Max(1, P.EmployablePop * (Colony.Industry.Education + 1) / 4);
		if (P.Technicians < TrainingTarget && P.Technicians < P.EmployablePop)
		{
			const double Speed = (1. + Colony.Industry.Education) * (bAcademy ? 2. : 1.)
				* (P.LivingStandard >= 3 ? 1.5 : 1.);
			P.TrainingProgress += ElapsedSec * Speed / 14400.;
			if (P.TrainingProgress >= 1. - CosmIndustry::Epsilon)
			{
				P.TrainingProgress = FMath::Max(0., P.TrainingProgress - 1.);
				++P.Technicians;
			}
		}
		if (Housing <= P.ResidentPop + P.ReservedArrivalBerths || Colony.Industry.Migration == 0) { continue; }
		if (Colony.bHomeRecruitment && P.Recruited < 64 && Jobs > P.EmployablePop && Colony.Industry.Migration >= 2)
		{
			P.RecruitmentProgress += ElapsedSec / (Colony.Industry.Migration == 3 ? 3600. : 1800.);
			if (P.RecruitmentProgress >= 1. - CosmIndustry::Epsilon)
			{
				P.RecruitmentProgress = 0.;
				++P.Recruited;
				++P.ResidentPop;
				++P.EmployablePop;
				if (Colony.Industry.Migration == 3) { ++P.Technicians; }
			}
		}
		if (P.ResidentPop >= 24 && P.LivingStandard >= 3 && Housing > P.ResidentPop + P.ReservedArrivalBerths)
		{
			P.BirthProgress += ElapsedSec / 86400.;
			if (P.BirthProgress >= 1. - CosmIndustry::Epsilon)
			{
				P.BirthProgress = 0.;
				++P.ResidentPop;
				P.MaturityEconomySec.Add(Body.EconomyTimeSec + 30. * 86400.);
			}
		}
	}
}

double UCosmColonySubsystem::IncomingUnits(
	const FCosmBodyColonyState& Body, const FCosmTileId& Site, FName Resource) const
{
	double Total = 0.;
	for (const auto& Shipment : Body.Shipments)
	{
		if (Shipment.To == Site && Shipment.ResourceId == Resource) { Total += Shipment.Amount; }
	}
	for (const auto& Batch : Body.FreightBatches)
	{
		if (Batch.To == Site && Batch.ResourceId == Resource) { Total += Batch.Amount; }
	}
	if (const auto* Lines = GetWorld() ? GetWorld()->GetSubsystem<UCosmInterbodySubsystem>() : nullptr)
	{
		for (const auto& Trip : Lines->GetState().Trips)
		{
			if (Trip.Load.ToBody == Body.BodyName && Trip.To == Site) { Total += Trip.Remaining.FindRef(Resource); }
		}
	}
	return Total;
}

double UCosmColonySubsystem::DistrictTarget(
	const FCosmBodyColonyState& Body, const FCosmTileState& Tile, FName Resource) const
{
	const auto* Colony = CosmIndustry::ColonyById(&Body, Tile.ColonyId);
	if (!Colony || !Colony->bIndustrialEconomy) { return Tile.LocalReserveFloors.FindRef(Resource); }
	double Rate = Tile.ResidentDemandPerSec.FindRef(Resource);
	for (const FGuid& Id : Tile.Buildings)
	{
		const auto* Runtime = BuildingRuntimes.Find(Id);
		if (Runtime && Runtime->State == EConstructionState::Active) { Rate += Runtime->LastDemandPerSec.FindRef(Resource); }
	}
	const double Horizon = CosmIndustry::ReserveSeconds[FMath::Min<int32>(3, Colony->Industry.Reserve)];
	const auto* Good = Commodities().FindByPredicate([Resource](const auto& G) { return G.Id == Resource; });
	const double Basic = Good && Rate > 0. ? Good->ReserveUnits : 0.;
	const double Import = Colony->Industry.Trade.FindRef(Resource) == ECosmTradePolicy::Import ? 100. : 0.;
	return Tile.ProjectDemand.FindRef(Resource) + FMath::Max3(Tile.LocalReserveFloors.FindRef(Resource),
		FMath::Max(Basic, Rate * Horizon), Import);
}

double UCosmColonySubsystem::GetExportableStock(
	FName BodyName, const FCosmTileId& Site, FName ResourceId) const
{
	const auto* Body = FindBodyState(BodyName);
	const auto* Tile = Body ? Body->Tiles.Find(Site) : nullptr;
	const auto* Colony = Tile ? CosmIndustry::ColonyById(Body, Tile->ColonyId) : nullptr;
	if (!Colony || Colony->bLifeSupportShortage || ResourceMassKg(ResourceId) <= 0.) { return 0.; }
	const auto Mode = Colony->Industry.Trade.FindRef(ResourceId);
	if (Mode == ECosmTradePolicy::Forbidden || Mode == ECosmTradePolicy::Retain) { return 0.; }
	const double Floor = Mode == ECosmTradePolicy::Export && !CosmIndustry::IsEssential(ResourceId)
		? Tile->LocalReserveFloors.FindRef(ResourceId) + Tile->ProjectDemand.FindRef(ResourceId)
		: DistrictTarget(*Body, *Tile, ResourceId);
	return FMath::Max(0., GetTileAvailableStock(BodyName, Site, ResourceId) - Floor);
}

bool UCosmColonySubsystem::HasStaffedDepot(FName BodyName, const FCosmTileId& Site) const
{
	const auto* Body = FindBodyState(BodyName);
	const auto* Tile = Body ? Body->Tiles.Find(Site) : nullptr;
	if (!Tile) { return false; }
	for (const FGuid& Id : Tile->Buildings)
	{
		const auto* R = BuildingRuntimes.Find(Id);
		if (R && R->DefinitionId == TEXT("TransportLauncher") && R->State == EConstructionState::Active
			&& R->AssignedWorkers > 0 && !R->bStarved && Body->BuildingPolicies.FindRef(Id).MaxWorkersCap != 0)
		{
			return true;
		}
	}
	return false;
}

bool UCosmColonySubsystem::DispatchIndustrialCargo(
	FCosmBodyColonyState& Body, FCosmFreightLane& Lane, bool bManual,
	FGuid& OutBatchId, ECosmBlockReason& Reason, FString& Error)
{
	auto& From = Body.Tiles.FindChecked(Lane.From);
	const auto& To = Body.Tiles.FindChecked(Lane.To);
	const auto* Source = CosmIndustry::ColonyById(&Body, From.ColonyId);
	const auto* Target = CosmIndustry::ColonyById(&Body, To.ColonyId);
	auto Reject = [&](ECosmBlockReason Why, const TCHAR* Detail)
	{
		Reason = Why;
		if (Lane.LastBlockReason != ECosmBlockReason::DestinationFull) { Lane.LastBlockReason = Why; }
		Error = Detail;
		return false;
	};
	if (!Source || !Target || Source->bLifeSupportShortage)
	{
		return Reject(ECosmBlockReason::LifeSupport, TEXT("Restore basic supplies before export"));
	}
	const double Now = Body.EconomyTimeSec;
	for (const auto& Other : Body.FreightLanes)
	{
		if (Other.From == Lane.From && Now - Other.LastDispatchEconomySec + CosmIndustry::Epsilon < FMath::Max(1., Other.CooldownSec))
		{
			return Reject(ECosmBlockReason::LaneCapacityFull, TEXT("Source depot is turning around"));
		}
	}
	const bool bRotate = !HasStaffedDepot(Body.BodyName, Lane.From)
		&& From.DepotShiftUntilSec <= Now && From.Buildings.ContainsByPredicate([&](const FGuid& Id)
		{
			const auto* Depot = BuildingRuntimes.Find(Id);
			const auto Policy = Body.BuildingPolicies.FindRef(Id);
			return Source->Population.EmployablePop > 0 && Depot && Depot->DefinitionId == TEXT("TransportLauncher")
				&& Depot->State == EConstructionState::Active && Policy.MaxWorkersCap != 0 && Policy.LockedWorkers > 0;
		});
	if ((!bRotate && !HasStaffedDepot(Body.BodyName, Lane.From)) || !HasStaffedDepot(Body.BodyName, Lane.To))
	{
		return Reject(ECosmBlockReason::InsufficientWorkers, TEXT("Both endpoints need an active depot and operator"));
	}
	if (GetTileAvailableStock(Body.BodyName, Lane.From, TEXT("Power")) < 1.
		|| GetTileAvailableStock(Body.BodyName, Lane.To, TEXT("Power")) < 1.)
	{
		return Reject(ECosmBlockReason::InsufficientPower, TEXT("Both depots need power"));
	}
	FCosmStorageCache Cache;
	BuildStorageCache(Body, Body.BodyName, Cache);
	struct FOffer { FName Id; double Amount; int32 Priority; };
	TArray<FOffer> Offers;
	double PayloadKg = Lane.BatchSize * ResourceMassKg(Lane.ResourceId);
	for (const auto& Good : Commodities())
	{
		if (!Good.CanTransport() || (bManual && Lane.ResourceId != Good.Id)
			|| Target->Industry.Trade.FindRef(Good.Id) == ECosmTradePolicy::Forbidden) { continue; }
		double Stock = GetExportableStock(Body.BodyName, Lane.From, Good.Id);
		if (Lane.ResourceId == Good.Id)
		{
			Stock = FMath::Min(Stock, GetTileAvailableStock(Body.BodyName, Lane.From, Good.Id) - Lane.SourceReserveFloor);
		}
		if (Stock <= CosmIndustry::Epsilon || (bManual && Stock + CosmIndustry::Epsilon < Lane.BatchSize)) { continue; }
		const double Pipeline = IncomingUnits(Body, Lane.To, Good.Id);
		const bool bExport = Source->Industry.Trade.FindRef(Good.Id) == ECosmTradePolicy::Export;
		const bool bImport = Target->Industry.Trade.FindRef(Good.Id) == ECosmTradePolicy::Import;
		const double Wanted = FMath::Max(DistrictTarget(Body, To, Good.Id),
			(bExport || Lane.ResourceId == Good.Id) ? 2. * Lane.BatchSize : 0.);
		const double Missing = Wanted - GetTileAvailableStock(Body.BodyName, Lane.To, Good.Id) - Pipeline;
		const double Room = GetStorageFromCache(Cache, Lane.To, Good.Id) - To.Inventory.FindRef(Good.Id) - Pipeline;
		const double Amount = bManual ? Lane.BatchSize : FMath::Min3(Stock, Room, Missing);
		if (Amount <= CosmIndustry::Epsilon) { continue; }
		const int32 Rank = Good.Priority + (bExport || bImport ? 20 : 0)
			+ (To.ProjectDemand.FindRef(Good.Id) > 0. ? 25 : 0);
		Offers.Add({ Good.Id, Amount, Rank });
	}
	Offers.Sort([](const FOffer& A, const FOffer& B)
	{
		return A.Priority != B.Priority ? A.Priority > B.Priority : A.Id.LexicalLess(B.Id);
	});
	if (Offers.IsEmpty())
	{
		return Reject(ECosmBlockReason::InsufficientInputs, TEXT("No available cargo above reserves or unmet demand"));
	}
	for (const auto& Offer : Offers)
	{
		const double UnitKg = ResourceMassKg(Offer.Id);
		const double Load = FMath::Min(Offer.Amount, PayloadKg / UnitKg);
		if (Load <= CosmIndustry::Epsilon) { continue; }
		auto& Batch = Body.FreightBatches.AddDefaulted_GetRef();
		Batch.BatchId = FGuid::NewDeterministicGuid(FString::Printf(TEXT("%s/%s/%.9f"),
			*Lane.LaneId.ToString(), *Offer.Id.ToString(), Now));
		Batch.LaneId = Lane.LaneId;
		Batch.From = Lane.From;
		Batch.To = Lane.To;
		Batch.ResourceId = Offer.Id;
		Batch.Amount = Load;
		Batch.bManual = bManual;
		Batch.DepartEconomySec = Now;
		Batch.ArriveEconomySec = Now + Lane.LatencySec;
		From.Inventory.FindChecked(Offer.Id) -= Load;
		PayloadKg -= Load * UnitKg;
		if (!OutBatchId.IsValid()) { OutBatchId = Batch.BatchId; }
	}
	if (!OutBatchId.IsValid()) { return Reject(ECosmBlockReason::LaneCapacityFull, TEXT("No residual payload")); }
	if (bRotate)
	{
		From.DepotShiftUntilSec = Now + 1.;
		AssignIndustrialJobs(Body, *Source);
	}
	From.Inventory.FindChecked(TEXT("Power")) -= 1.;
	From.ConsumedUnits.FindOrAdd(TEXT("Power")) += 1.;
	Lane.LastDispatchEconomySec = Now;
	Lane.LastBlockReason = Reason = ECosmBlockReason::None;
	++StateRevision;
	return true;
}

bool UCosmColonySubsystem::EvaluateIndustrialBuild(
	const FCosmBodyColonyState& Body, const FCosmColony& Colony,
	FCosmTileId& Site, FName& DefinitionId, ECosmBlockReason& Reason) const
{
	Reason = ECosmBlockReason::NoDemand;
	if (Colony.bLifeSupportShortage) { Reason = ECosmBlockReason::LifeSupport; return false; }
	if (Colony.Industry.Growth == 0) { return false; }
	int32 Free = Colony.Population.EmployablePop, Trained = Colony.Population.Technicians;
	for (const auto& Id : Colony.Tiles)
	{
		const auto* Tile = Body.Tiles.Find(Id);
		if (!Tile) { continue; }
		for (const auto& Building : Tile->Buildings)
		{
			if (Body.BuildingPolicies.FindRef(Building).ExpansionRemainingSec > 0.)
			{
				Reason = ECosmBlockReason::ConstructionPending;
				return false;
			}
			if (const auto* R = BuildingRuntimes.Find(Building))
			{
				Free -= R->AssignedWorkers;
				Trained -= R->AssignedTechnicians;
			}
		}
	}
	int32 Best = -1;
	for (const auto& Id : Colony.Tiles)
	{
		const auto* Tile = Body.Tiles.Find(Id);
		if (!Tile) { continue; }
		for (const auto& Building : Tile->Buildings)
		{
			const auto Policy = Body.BuildingPolicies.FindRef(Building);
			const auto* R = BuildingRuntimes.Find(Building);
			const auto* Def = R ? FindBuildingDefinition(R->DefinitionId) : nullptr;
			if (!Def || R->State != EConstructionState::Active || Policy.Scale >= 64) { continue; }
			const bool bHousing = Def->HousingCapacity > 0 && Colony.Industry.Migration >= 2
				&& GetColonyHousingCapacity(Body.BodyName, Colony.ColonyId)
					<= Colony.Population.ResidentPop + Colony.Population.ReservedArrivalBerths;
			if (!bHousing && Policy.DemandSec < 60.) { continue; }
			const int32 Rank = bHousing ? 3 : CosmIndustry::MatchesDesignation(Colony.Designation, Def->BuildingId) ? 2 : 1;
			if (Rank <= Best) { continue; }
			DefinitionId = Def->BuildingId;
			Site = Id;
			Best = Rank;
			const FName Method = CosmIndustry::MethodFor(*Def, Policy);
			const auto* Recipe = Def->FindProductionMethod(Method);
			Reason = ECosmBlockReason::None;
			if (!bHousing && R->BlockReason != ECosmBlockReason::None) { Reason = R->BlockReason; continue; }
			if (R->StaffingRatio < 1. || Free < Def->GetEffectiveRequiredJobs(Method)
				|| (Policy.MaxWorkersCap >= 0 && Policy.MaxWorkersCap < (Policy.Scale + 1) * Def->GetEffectiveRequiredJobs(Method)))
			{
				Reason = ECosmBlockReason::InsufficientWorkers;
				continue;
			}
			if (Recipe && Trained < Recipe->TechnicianJobs) { Reason = ECosmBlockReason::InsufficientTechnicians; continue; }
			for (const auto& Input : Def->GetEffectiveConsumption(Method))
			{
				if (GetTileAvailableStock(Body.BodyName, Id, Input.Key) < Input.Value * 30.)
				{
					Reason = Input.Key == TEXT("Power") ? ECosmBlockReason::InsufficientPower : ECosmBlockReason::InsufficientInputs;
					break;
				}
			}
			if (Reason != ECosmBlockReason::None) { continue; }
			double Duration = 0.;
			const double Fraction = FMath::Min(3., double(Colony.Industry.Growth)) * 0.25;
			for (const auto& Cost : IndustryCost(*Def, Policy.Scale, Duration))
			{
				const double Surplus = GetTileAvailableStock(Body.BodyName, Id, Cost.Key)
					- Tile->LocalReserveFloors.FindRef(Cost.Key) - Tile->ProjectDemand.FindRef(Cost.Key);
				if (Surplus * Fraction < Cost.Value) { Reason = ECosmBlockReason::InsufficientBuildStock; break; }
			}
			if (Reason != ECosmBlockReason::None) { continue; }
			FString Error;
			auto* Self = const_cast<UCosmColonySubsystem*>(this);
			if (!Self->ValidateBuildingPlacement(FindPlanetByName(Body.BodyName), Id.CellIndex, *Def, Error))
			{
				Reason = ECosmBlockReason::InvalidTerrain;
			}
		}
	}
	return Best >= 0 && Reason == ECosmBlockReason::None;
}

bool UCosmColonySubsystem::TryDepotShift(FName BodyName, const FCosmTileId& Site)
{
	auto* Body = FindBodyState(BodyName);
	auto* Tile = Body ? Body->Tiles.Find(Site) : nullptr;
	const auto* Colony = Tile ? CosmIndustry::ColonyById(Body, Tile->ColonyId) : nullptr;
	if (!Colony || !Colony->bIndustrialEconomy || Colony->Population.EmployablePop < 1) { return false; }
	AssignIndustrialJobs(*Body, *Colony);
	if (HasStaffedDepot(BodyName, Site)) { return true; }
	for (const auto& Id : Tile->Buildings)
	{
		auto* R = BuildingRuntimes.Find(Id);
		const auto Policy = Body->BuildingPolicies.FindRef(Id);
		if (R && R->State == EConstructionState::Active && R->DefinitionId == TEXT("TransportLauncher")
			&& Policy.MaxWorkersCap != 0 && Policy.LockedWorkers > 0
			&& GetTileAvailableStock(BodyName, Site, TEXT("Power")) >= 1.)
		{
			Tile->DepotShiftUntilSec = Body->EconomyTimeSec + 1.;
			R->bStarved = false;
			AssignIndustrialJobs(*Body, *Colony);
			++StateRevision;
			return HasStaffedDepot(BodyName, Site);
		}
	}
	return false;
}

void UCosmColonySubsystem::UpdateIndustrialConstruction(
	FCosmBodyColonyState& Body, double DeltaSec, TArray<FGuid>& Active, FCosmStorageCache& Cache)
{
	bool bChanged = false;
	for (auto& Pair : Body.BuildingPolicies)
	{
		auto& Policy = Pair.Value;
		auto* Runtime = BuildingRuntimes.Find(Pair.Key);
		if (!Runtime) { continue; }
		if (Policy.ExpansionRemainingSec > 0.)
		{
			Policy.ExpansionRemainingSec = FMath::Max(0., Policy.ExpansionRemainingSec - DeltaSec);
			if (Policy.ExpansionRemainingSec <= CosmIndustry::Epsilon)
			{
				Policy.ExpansionRemainingSec = 0.;
				++Policy.Scale;
				Runtime->State = EConstructionState::Active;
				Active.AddUnique(Pair.Key);
				bChanged = true;
			}
			continue;
		}
		const auto* Tile = Body.Tiles.Find(Runtime->TileId);
		const auto* Colony = Tile ? CosmIndustry::ColonyById(&Body, Tile->ColonyId) : nullptr;
		if (!Colony || !Colony->bDelegateConstruction || Runtime->State != EConstructionState::Active) { continue; }
		bool bDemand = false;
		for (const auto& Output : Runtime->LastOutputPerSec)
		{
			if (Output.Value <= 0.) { continue; }
			const double Stock = GetTileAvailableStock(Body.BodyName, Tile->Id, Output.Key);
			const double Target = DistrictTarget(Body, *Tile, Output.Key);
			bDemand |= Stock + IncomingUnits(Body, Tile->Id, Output.Key) < Target
				|| (Colony->Industry.Trade.FindRef(Output.Key) == ECosmTradePolicy::Export && Stock < Output.Value * 10.);
		}
		Policy.DemandSec = bDemand ? Policy.DemandSec + DeltaSec : 0.;
	}
	if (bChanged)
	{
		BuildStorageCache(Body, Body.BodyName, Cache);
	}
}

// Advance repeated steady production without rerunning the allocator for every
// second. Stop before any stock can hit a different input or output constraint.
// Arrival, construction and operating shifts are independent event boundaries.
double UCosmColonySubsystem::IntegrateStableRates(
	FCosmBodyColonyState& Body, const FCosmStorageCache& Cache, double LimitSec)
{
	double Seconds = LimitSec;
	for (const auto& Shipment : Body.Shipments)
	{
		Seconds = FMath::Min(Seconds, Shipment.ArriveUniverseSec - Body.EconomyTimeSec - 1.);
	}
	for (const auto& Batch : Body.FreightBatches)
	{
		Seconds = FMath::Min(Seconds, Batch.ArriveEconomySec - Body.EconomyTimeSec - 1.);
	}
	for (const auto& Pair : Body.BuildingPolicies)
	{
		if (Pair.Value.ExpansionRemainingSec > 0.) { Seconds = FMath::Min(Seconds, Pair.Value.ExpansionRemainingSec - 1.); }
	}
	if (Seconds < 1.) { return 0.; }
	struct FRate
	{
		double Made = 0.;
		double Used = 0.;
		double Demand = 0.;
	};
	struct FSlice
	{
		FCosmTileState* Tile;
		TMap<FName, FRate> Rates;
	};
	TArray<FSlice> Slices;
	for (auto& Pair : Body.Tiles)
	{
		auto& Tile = Pair.Value;
		if (Tile.ColonyId.IsNone()) { continue; }
		if (Tile.DepotShiftUntilSec > Body.EconomyTimeSec) { return 0.; }
		const auto* Owner = CosmIndustry::ColonyById(&Body, Tile.ColonyId);
		if (Owner && Owner->bDelegateConstruction)
		{
			Seconds = FMath::Min(Seconds, 9. - FMath::Fmod(Body.EconomyTimeSec, 10.));
		}
		FSlice& Slice = Slices.AddDefaulted_GetRef();
		Slice.Tile = &Tile;
		for (const auto& Input : Tile.ResidentDemandPerSec)
		{
			auto& Rate = Slice.Rates.FindOrAdd(Input.Key);
			Rate.Used = Tile.ResidentConsumptionPerSec.FindRef(Input.Key);
			Rate.Demand = Input.Value;
		}
		for (const auto& Id : Tile.Buildings)
		{
			const auto* R = BuildingRuntimes.Find(Id);
			if (!R || R->State != EConstructionState::Active) { continue; }
			for (const auto& Output : R->LastOutputPerSec) { Slice.Rates.FindOrAdd(Output.Key).Made += Output.Value; }
			for (const auto& Use : R->LastConsumedPerSec) { Slice.Rates.FindOrAdd(Use.Key).Used += Use.Value; }
			for (const auto& Input : R->LastDemandPerSec) { Slice.Rates.FindOrAdd(Input.Key).Demand += Input.Value; }
		}
		for (const auto& Entry : Slice.Rates)
		{
			const auto& Rate = Entry.Value;
			const FName Resource = Entry.Key;
			const double Net = Rate.Made - Rate.Used;
			const double Free = GetTileAvailableStock(Body.BodyName, Tile.Id, Resource);
			if (Rate.Made > 0.)
			{
				if (Tile.ProjectDemand.FindRef(Resource) > 0.) { return 0.; }
				if (const double* Remaining = Tile.DepositRemaining.Find(Resource))
				{
					Seconds = FMath::Min(Seconds, *Remaining / Rate.Made - 1.);
				}
			}
			if (FMath::Abs(Net) <= 1.e-12) { continue; }
			if (Net > 0.)
			{
				if (Rate.Demand > Rate.Used + 1.e-10) { return 0.; }
				const double Room = GetStorageFromCache(Cache, Tile.Id, Resource) - Tile.Inventory.FindRef(Resource);
				Seconds = FMath::Min(Seconds, (Room - Rate.Made) / Net);
			}
			else
			{
				const double Margin = Rate.Demand + Tile.ResidentDemandPerSec.FindRef(Resource) * 60.;
				Seconds = FMath::Min(Seconds, (Free - Margin) / -Net);
				// A withdrawal from a full warehouse can reopen a blocked producer next second.
				if (Tile.Inventory.FindRef(Resource) + Rate.Used + 1.e-9 >= GetStorageFromCache(Cache, Tile.Id, Resource))
				{
					return 0.;
				}
			}
			if (Seconds < 1.) { return 0.; }
		}
	}
	Seconds = FMath::FloorToDouble(Seconds);
	if (Seconds < 1.) { return 0.; }
	for (auto& Slice : Slices)
	{
		auto& Tile = *Slice.Tile;
		if (Tile.LunarOre > 0.)
		{
			Tile.ProcessReturnedOre(Slice.Rates.FindRef(TEXT("RareMinerals")).Used * Seconds,
				Slice.Rates.FindRef(TEXT("PrecisionParts")).Made * Seconds);
		}
		for (const auto& Entry : Slice.Rates)
		{
			const auto& Rate = Entry.Value;
			if (Rate.Made <= 0. && Rate.Used <= 0.) { continue; }
			Tile.Inventory.FindOrAdd(Entry.Key) += (Rate.Made - Rate.Used) * Seconds;
			Tile.ProducedUnits.FindOrAdd(Entry.Key) += Rate.Made * Seconds;
			Tile.ConsumedUnits.FindOrAdd(Entry.Key) += Rate.Used * Seconds;
			if (double* Remaining = Tile.DepositRemaining.Find(Entry.Key)) { *Remaining -= Rate.Made * Seconds; }
		}
	}
	return Seconds;
}
