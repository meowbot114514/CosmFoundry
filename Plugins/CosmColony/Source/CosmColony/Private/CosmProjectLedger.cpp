#include "CosmProjectLedger.h"
#include "CosmColonySubsystem.h"

namespace CosmProject
{
	static bool Valid(const TMap<FName, double>& Items)
	{
		for (const auto& It : Items)
		{
			if (It.Key.IsNone() || !FMath::IsFinite(It.Value) || It.Value < 0.0) { return false; }
		}
		return true;
	}

	static FCosmTileState* Find(UCosmColonySubsystem& Colony, FName Body, const FCosmTileId& Pad)
	{
		auto* State = Colony.FindBodyState(Body);
		return State ? State->Tiles.Find(Pad) : nullptr;
	}

	static void ReturnStock(FCosmTileState& Tile)
	{
		for (const auto& It : Tile.ProjectStock)
		{
			// Temporary overflow is allowed. Production and inbound transfers wait for room.
			Tile.Inventory.FindOrAdd(It.Key) += It.Value;
		}
		Tile.LunarPrecision += Tile.ProjectLunarPrecision;
		Tile.ProjectLunarPrecision = 0.;
		Tile.ProjectStock.Reset();
		Tile.ProjectDemand.Reset();
		Tile.ProjectId.Invalidate();
	}
}

void UCosmColonySubsystem::GatherProject(FCosmBodyColonyState& Body)
{
	for (auto& Pair : Body.Tiles)
	{
		auto& Tile = Pair.Value;
		Tile.LunarOre = FMath::Min(Tile.LunarOre, FMath::Max(0., Tile.Inventory.FindRef(TEXT("RareMinerals"))));
		Tile.LunarPrecision = FMath::Min(Tile.LunarPrecision, FMath::Max(0., Tile.Inventory.FindRef(TEXT("PrecisionParts"))));
		if (!Tile.ProjectId.IsValid()) { continue; }
		for (auto& Item : Tile.ProjectDemand)
		{
			if (Item.Value <= 0.0) { continue; }
			const double Free = GetTileAvailableStock(Body.BodyName, Tile.Id, Item.Key);
			const double Move = FMath::Min(Item.Value,
				FMath::Max(0.0, Free - Tile.LocalReserveFloors.FindRef(Item.Key)));
			if (Move > 0.0)
			{
				if (Item.Key == TEXT("PrecisionParts"))
				{
					const double Local = FMath::Min(Tile.LunarPrecision, Move);
					Tile.ProjectLunarPrecision += Local;
					Tile.LunarPrecision -= Local;
				}
				Tile.Inventory.FindChecked(Item.Key) -= Move;
				Tile.ProjectStock.FindOrAdd(Item.Key) += Move;
				Item.Value -= Move;
				++StateRevision;
			}
		}
	}
}

bool FCosmProjectLedger::Plan(UCosmColonySubsystem& Colony, FName Body, const FCosmTileId& Pad, FGuid Id,
	const TMap<FName, double>& Required, FString& Error)
{
	auto* Tile = CosmProject::Find(Colony, Body, Pad);
	if (!Tile || Tile->ColonyId.IsNone() || !Id.IsValid() || Required.IsEmpty() || !CosmProject::Valid(Required)
		|| (Tile->ProjectId.IsValid() && Tile->ProjectId != Id))
	{
		Error = TEXT("Invalid project or occupied launch district");
		return false;
	}
	// Keep the smaller of old stock and the new target for each product.
	Tile->ProjectId = Id;
	Tile->ProjectDemand = Required;
	for (auto It = Tile->ProjectStock.CreateIterator(); It; ++It)
	{
		const double Retain = FMath::Min(It.Value(), Required.FindRef(It.Key()));
		Tile->Inventory.FindOrAdd(It.Key()) += It.Value() - Retain;
		if (Retain > 0.0)
		{
			It.Value() = Retain;
			Tile->ProjectDemand.FindChecked(It.Key()) -= Retain;
		}
		else { It.RemoveCurrent(); }
	}
	const double Released = FMath::Max(0., Tile->ProjectLunarPrecision - Tile->ProjectStock.FindRef(TEXT("PrecisionParts")));
	Tile->ProjectLunarPrecision -= Released;
	Tile->LunarPrecision += Released;
	Colony.GatherProject(*Colony.FindBodyState(Body));
	++Colony.StateRevision;
	return true;
}

bool FCosmProjectLedger::Cancel(UCosmColonySubsystem& Colony, FName Body, const FCosmTileId& Pad, FGuid Id, FString& Error)
{
	auto* Tile = CosmProject::Find(Colony, Body, Pad);
	if (!Id.IsValid() || !Tile || Tile->ProjectId != Id)
	{
		Error = TEXT("Project bin is not available");
		return false;
	}
	CosmProject::ReturnStock(*Tile);
	++Colony.StateRevision;
	return true;
}

double FCosmProjectLedger::Missing(const FCosmTileState& Tile)
{
	double Total = 0.0;
	for (const auto& Item : Tile.ProjectDemand) { Total += Item.Value; }
	return Total;
}

bool FCosmProjectLedger::Validate(const TArray<FCosmBodyColonyState>& Bodies, FGuid Id, const FCosmTileId& Pad,
	const TMap<FName, double>& Required, FString& Error)
{
	auto Fail = [&Error]() { Error = TEXT("Project manifest and district stock disagree"); return false; };
	if (!CosmProject::Valid(Required) || (Id.IsValid() == Required.IsEmpty())) { return Fail(); }
	bool bFound = false;
	for (const auto& Body : Bodies)
	{
		for (const auto& Pair : Body.Tiles)
		{
			const auto& Tile = Pair.Value;
			if (!FMath::IsFinite(Tile.ProjectLunarPrecision) || Tile.ProjectLunarPrecision < 0.
				|| Tile.ProjectLunarPrecision > Tile.ProjectStock.FindRef(TEXT("PrecisionParts")) + 1.e-7
				|| !FMath::IsFinite(Tile.LunarOre) || Tile.LunarOre < 0.
				|| !FMath::IsFinite(Tile.LunarPrecision) || Tile.LunarPrecision < 0.) { return Fail(); }
			if (!Tile.ProjectId.IsValid() && Tile.ProjectStock.IsEmpty() && Tile.ProjectDemand.IsEmpty()) { continue; }
			if (bFound || !Id.IsValid() || Body.BodyName != TEXT("Foundry-1") || Pair.Key != Pad || Tile.Id != Pad
				|| Tile.ProjectId != Id || !CosmProject::Valid(Tile.ProjectStock) || !CosmProject::Valid(Tile.ProjectDemand)
				|| Tile.ProjectDemand.Num() != Required.Num()) { return Fail(); }
			for (const auto& Held : Tile.ProjectStock) { if (!Required.Contains(Held.Key)) { return Fail(); } }
			for (const auto& Item : Required)
			{
				if (!Tile.ProjectDemand.Contains(Item.Key) || !FMath::IsNearlyEqual(Item.Value,
					Tile.ProjectDemand.FindRef(Item.Key) + Tile.ProjectStock.FindRef(Item.Key), 1.e-6)) { return Fail(); }
			}
			bFound = true;
		}
	}
	return bFound == Id.IsValid() || Fail();
}

bool FCosmProjectLedger::Rollout(UCosmColonySubsystem& Colony, FName Body, const FCosmTileId& Pad,
	FGuid ProjectId, FGuid Request, const TMap<FName, double>& Supplies, FString& Error)
{
	auto* Tile = CosmProject::Find(Colony, Body, Pad);
	if (!Tile || !ProjectId.IsValid() || ProjectId != Tile->ProjectId || Missing(*Tile) > 1.e-7)
	{
		Error = TEXT("Project is still collecting materials. Check Q for shortages.");
		return false;
	}
	for (const auto& Item : Tile->ProjectStock)
	{
		if (Supplies.FindRef(Item.Key) + 1.e-7 < Item.Value)
		{
			Error = TEXT("Design changed. Update the project in B.");
			return false;
		}
	}
	// No tick or callback can run between the transfer and the reservation.
	for (const auto& Item : Tile->ProjectStock) { Tile->Inventory.FindOrAdd(Item.Key) += Item.Value; }
	if (Colony.ReserveStock(Colony.FindPlanetByName(Body), Pad.CellIndex, Request, TEXT("VabLaunch"), Supplies, Error))
	{
		for (const auto& Item : Tile->ProjectStock) { Tile->ProjectDemand.FindChecked(Item.Key) += Item.Value; }
		Tile->ProjectStock.Reset();
		return true;
	}
	for (const auto& Item : Tile->ProjectStock) { Tile->Inventory.FindChecked(Item.Key) -= Item.Value; }
	return false;
}

void FCosmProjectLedger::Finish(UCosmColonySubsystem& Colony, FName Body, const FCosmTileId& Pad,
	FGuid ProjectId, FGuid Request, bool bCommitted)
{
	if (!bCommitted) { Colony.ReleaseReservation(Body, Request); }
	auto* Tile = CosmProject::Find(Colony, Body, Pad);
	if (!Tile || !ProjectId.IsValid() || ProjectId != Tile->ProjectId) { return; }
	if (bCommitted)
	{
		Tile->ProjectLunarPrecision = 0.;
		CosmProject::ReturnStock(*Tile);
		++Colony.StateRevision;
	}
	else
	{
		Tile->LunarPrecision += Tile->ProjectLunarPrecision;
		Tile->ProjectLunarPrecision = 0.;
		Colony.GatherProject(*Colony.FindBodyState(Body));
	}
}
