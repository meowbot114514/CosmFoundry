#include "CosmColonySubsystem.h"

void UCosmColonySubsystem::SetExpeditionSite(FName BodyName, const FCosmTileId& Site)
{
	ExpeditionBody = Site.IsValid() ? BodyName : NAME_None;
	ExpeditionSite = Site;
}

bool UCosmColonySubsystem::CanSettleDistrict(
	FName BodyName, const FCosmTileId& Site, FString& OutError) const
{
	if (!ExpeditionBody.IsNone() && BodyName == ExpeditionBody && Site == ExpeditionSite)
	{
		OutError = TEXT("Reserved for a crewed expedition. Land here and select Deploy outpost.");
		return false;
	}
	return true;
}

bool UCosmColonySubsystem::RecordOrbitalSurvey(const ACosmPlanetActor* Planet, const FCosmTileId& Site)
{
	FCosmTileAttributes Land;
	if (!Planet || !GetTileAttributes(Planet, Site.CellIndex, Land) || Land.Id != Site) { return false; }
	auto& Tile = GetOrCreateBodyState(GetBodyName(Planet)).Tiles.FindOrAdd(Site);
	if (!Tile.bSurveyed)
	{
		Tile.Id = Site;
		Tile.bSurveyed = true;
		++StateRevision;
	}
	return true;
}

bool UCosmColonySubsystem::DeployDistrict(
	const ACosmPlanetActor* Planet, const FCosmTileId& Site,
	const TArray<const UBuildingDefinition*>& Kit, int32 Residents,
	FName& OutColonyId, FString& OutError)
{
	OutColonyId = NAME_None;
	OutError.Reset();
	// Only a prefab deployment may pass through the expedition hold. Restore it on
	// every failure, including errors discovered while validating the crew and kit.
	TGuardValue<FName> Deploying(ExpeditionBody, NAME_None);
	FCosmTileAttributes Land;
	if (Residents <= 0 || Kit.IsEmpty() || !Kit[0] || !Kit[0]->bFoundsColony
		|| !GetTileAttributes(Planet, Site.CellIndex, Land) || Land.Id != Site
		|| !ValidateBuildingPlacement(Planet, Site.CellIndex, *Kit[0], OutError))
	{
		if (OutError.IsEmpty()) { OutError = TEXT("Invalid landing site, crew or core building"); }
		return false;
	}

	// Check the entire manifest before creating anything. Prefabs were paid for at launch.
	double AreaM2 = 0;
	int64 Beds = 0;
	for (const UBuildingDefinition* Prefab : Kit)
	{
		if (!Prefab || Prefab->BuildingId.IsNone()
			|| (Prefab->bRequiresLand && Land.Terrain == ECosmTileTerrain::Ocean)
			|| (Prefab->bRequiresCoast && Land.Terrain != ECosmTileTerrain::Coast)
			|| (!Prefab->RequiredBiome.IsNone() && Prefab->RequiredBiome != Land.BiomeId))
		{
			OutError = TEXT("Landing kit incompatible with this district");
			return false;
		}
		if (Prefab->BuildingId == TEXT("RareMine") && !Land.Deposits.ContainsByPredicate(
			[](const FCosmResourceDeposit& Deposit)
			{
				return Deposit.ResourceId == TEXT("RareMinerals") && Deposit.ReserveUnits > 0.;
			}))
		{
			OutError = TEXT("The mining kit needs rare minerals. Keep the crew aboard and land on a surveyed ore deposit.");
			return false;
		}
		AreaM2 += Prefab->GetEffectiveAreaM2();
		Beds += Prefab->HousingCapacity;
	}
	if (Beds < Residents || !FMath::IsFinite(AreaM2) || AreaM2 > Land.AreaM2 * Land.BuildableFraction * 0.6)
	{
		OutError = TEXT("Not enough housing or building space for the expedition");
		return false;
	}
	const FGuid CoreId = FGuid::NewGuid();
	if (!FoundColony(Planet, Site.CellIndex, CoreId, OutColonyId, OutError))
	{
		return false;
	}
	const FName BodyName = GetBodyName(Planet);
	FCosmTileState& District = FindBodyState(BodyName)->Tiles.FindChecked(Site);
	for (int32 Index = 0; Index < Kit.Num(); ++Index)
	{
		const UBuildingDefinition& Prefab = *Kit[Index];
		const FGuid Building = Index == 0 ? CoreId : FGuid::NewGuid();
		District.Buildings.Add(Building);
		District.BuildingAreaM2.Add(Building, Prefab.GetEffectiveAreaM2());
		District.DelegatedBuildingDefinitions.Add(Building, Prefab.BuildingId);
		RegisterBuildingRecord(BodyName, Site, Building, Prefab);
		if (Prefab.BaseJobSlots > 0)
		{
			// A preassigned shift is not proof of a player-verified automation policy.
			auto& Policy = FindBodyState(BodyName)->BuildingPolicies.Add(Building);
			Policy.BuildingId = Building;
			Policy.LockedWorkers = FMath::Min(Residents, Prefab.BaseJobSlots);
			Policy.Priority = Prefab.BuildingId == TEXT("Mine") ? 1 : 0;
		}
	}
	// Starter reserves bridge the first unpowered economy step.
	District.Inventory.Add(TEXT("Power"), 20.0);
	District.Inventory.Add(TEXT("Water"), 100.0);
	return SetColonyPopulation(BodyName, OutColonyId, Residents, Residents, OutError);
}
