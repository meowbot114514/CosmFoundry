#include "CosmTileRuleset.h"

#include "CosmNoise.h"
#include "CosmPlanetTypes.h"
#include "Misc/Crc.h"
#include "Math/RandomStream.h"

namespace
{
	const UBiomeDefinition* FindBiome(const UPlanetDefinition& Planet, FName BiomeId)
	{
		for (const TObjectPtr<UBiomeDefinition>& Biome : Planet.Biomes)
		{
			if (Biome && Biome->BiomeId == BiomeId)
			{
				return Biome.Get();
			}
		}
		return nullptr;
	}

	double ResourceAbundance(const UPlanetDefinition& Planet, FName BiomeId, FName ResourceId)
	{
		const UBiomeDefinition* Biome = FindBiome(Planet, BiomeId);
		if (!Biome)
		{
			return 1.0;
		}
		const double* Abundance = Biome->ResourceAbundance.Find(ResourceId);
		return Abundance ? FMath::Max(*Abundance, 0.0) : 1.0;
	}
}

UCosmTileRuleset* UCosmTileRuleset::CreateStock(UObject* Outer)
{
	return CreateStockVariant(Outer, TEXT("default"));
}

UCosmTileRuleset* UCosmTileRuleset::CreateStockVariant(UObject* Outer, FName RulesetId)
{
	UCosmTileRuleset* Ruleset = NewObject<UCosmTileRuleset>(Outer);
	Ruleset->RulesetId = RulesetId.IsNone() ? FName(TEXT("default")) : RulesetId;

	auto AddRule = [Ruleset](
		FName ResourceId, int32 Salt, double Threshold, double MinReserve, double MaxReserve,
		bool bRequiresLand, bool bRequiresCoast)
	{
		FCosmResourceRule& Rule = Ruleset->ResourceRules.AddDefaulted_GetRef();
		Rule.ResourceId = ResourceId;
		Rule.Salt = Salt;
		Rule.Threshold01 = Threshold;
		Rule.MinReserve = MinReserve;
		Rule.MaxReserve = MaxReserve;
		Rule.bRequiresLand = bRequiresLand;
		Rule.bRequiresCoast = bRequiresCoast;
	};

	AddRule(TEXT("Water"), 11, 0.30, 50000.0, 2000000.0, false, false);
	AddRule(TEXT("Metal"), 23, 0.55, 100000.0, 800000.0, true, false);
	AddRule(TEXT("RareMinerals"), 37, 0.30, 5000.0, 80000.0, true, false);
	AddRule(TEXT("Concrete"), 41, 0.20, 200000.0, 4000000.0, true, false);

	auto TuneRule = [Ruleset](FName ResourceId, double Threshold, double MinReserve, double MaxReserve)
	{
		for (FCosmResourceRule& Rule : Ruleset->ResourceRules)
		{
			if (Rule.ResourceId == ResourceId)
			{
				Rule.Threshold01 = Threshold;
				Rule.MinReserve = MinReserve;
				Rule.MaxReserve = MaxReserve;
				return;
			}
		}
	};

	if (Ruleset->RulesetId == TEXT("frozen"))
	{
		Ruleset->BuildableIcePenalty = 0.55;
		Ruleset->IdealTempC = -25.0;
		Ruleset->TempComfortRangeC = 50.0;
		Ruleset->SolarMultiplier = 0.60;
		Ruleset->WindMultiplier = 0.50;
		Ruleset->WaterMultiplier = 0.70;
		Ruleset->GeothermalBase = 0.20;
		Ruleset->SurveyIntervalSec = 120.0;
		TuneRule(TEXT("Water"), 0.20, 100000.0, 3000000.0);
		TuneRule(TEXT("Metal"), 0.60, 80000.0, 600000.0);
	}
	else if (Ruleset->RulesetId == TEXT("airless"))
	{
		Ruleset->BuildableIcePenalty = 0.15;
		Ruleset->IdealTempC = 0.0;
		Ruleset->TempComfortRangeC = 80.0;
		Ruleset->MoistureWeight = 0.05;
		Ruleset->SolarMultiplier = 1.30;
		Ruleset->WindMultiplier = 0.15;
		Ruleset->WaterMultiplier = 0.0;
		Ruleset->GeothermalBase = 0.10;
		Ruleset->SurveyIntervalSec = 150.0;
		TuneRule(TEXT("Water"), 0.80, 5000.0, 120000.0);
		TuneRule(TEXT("Metal"), 0.45, 150000.0, 1200000.0);
		TuneRule(TEXT("RareMinerals"), 0.85, 10000.0, 160000.0);
	}
	else if (Ruleset->RulesetId == TEXT("volcanic"))
	{
		Ruleset->BuildableBase = 0.55;
		Ruleset->BuildableSlopePenaltyPerDeg = 0.05;
		Ruleset->IdealTempC = 70.0;
		Ruleset->TempComfortRangeC = 60.0;
		Ruleset->SolarMultiplier = 0.90;
		Ruleset->WindMultiplier = 0.20;
		Ruleset->WaterMultiplier = 0.10;
		Ruleset->GeothermalBase = 1.0;
		Ruleset->SurveyIntervalSec = 75.0;
		TuneRule(TEXT("Metal"), 0.35, 120000.0, 1400000.0);
		TuneRule(TEXT("RareMinerals"), 0.55, 12000.0, 200000.0);
		TuneRule(TEXT("Concrete"), 0.15, 150000.0, 5000000.0);
	}

	return Ruleset;
}

void UCosmTileRuleset::Evaluate(const FCosmTileContext& Context, FCosmTileAttributes& Out) const
{
	const FCosmTileTerrainSample& Terrain = Context.Terrain;
	Out.ReliefM = FMath::Max(0.0, Terrain.MaxHeightM - Terrain.MinHeightM);

	if (Terrain.bWater)
	{
		Out.Terrain = Terrain.bIce ? ECosmTileTerrain::Ice : ECosmTileTerrain::Ocean;
	}
	else if (Terrain.bIce)
	{
		Out.Terrain = ECosmTileTerrain::Ice;
	}
	else if (Terrain.bCoast)
	{
		Out.Terrain = ECosmTileTerrain::Coast;
	}
	else
	{
		Out.Terrain = ECosmTileTerrain::Land;
	}

	double Buildable = BuildableBase - BuildableSlopePenaltyPerDeg * Terrain.MeanSlopeDeg;
	if (Terrain.bWater)
	{
		Buildable = BuildableWaterValue;
	}
	if (Terrain.bIce)
	{
		Buildable -= BuildableIcePenalty;
	}
	Out.BuildableFraction = FMath::Clamp(Buildable, 0.0, 1.0);

	const double TempScore = 1.0 - FMath::Clamp(
		FMath::Abs(Terrain.TempC - IdealTempC) / FMath::Max(TempComfortRangeC, 1.0), 0.0, 1.0);
	const double MoistureScore = 1.0 - FMath::Clamp(
		FMath::Abs(Terrain.Moisture - 0.55) / 0.55, 0.0, 1.0);
	Out.Habitability = FMath::Clamp(
		TempScore * (1.0 - MoistureWeight) + MoistureScore * MoistureWeight, 0.0, 1.0);
	if (Terrain.bWater || Terrain.bIce)
	{
		Out.Habitability *= 0.35;
	}

	Out.ColonyScore = FMath::Clamp(
		0.55 * Out.BuildableFraction
		+ 0.30 * Out.Habitability
		+ 0.15 * (Terrain.bCoast ? 1.0 : 0.0), 0.0, 1.0);

	const double SlopeFactor = FMath::Clamp(1.0 - Terrain.MeanSlopeDeg / 45.0, 0.05, 1.0);
	for (const FCosmResourceRule& Rule : ResourceRules)
	{
		if (!Rule.ResourceId.IsNone() && Rule.MaxReserve <= 0.0)
		{
			continue;
		}
		if (Rule.bRequiresLand && Terrain.bWater)
		{
			continue;
		}
		if (Rule.bRequiresCoast && !Terrain.bCoast)
		{
			continue;
		}

		FRandomStream Stream(static_cast<int32>(HashCombine(
			HashCombine(static_cast<uint32>(Context.PlanetSeed), static_cast<uint32>(Terrain.CellIndex)),
			static_cast<uint32>(Rule.Salt))));
		if (Stream.FRand() > Rule.Threshold01)
		{
			continue;
		}

		const double Abundance = Context.Planet
			? ResourceAbundance(*Context.Planet, Terrain.BiomeId, Rule.ResourceId)
			: 1.0;
		if (Abundance <= 0.0)
		{
			continue;
		}

		FCosmResourceDeposit& Deposit = Out.Deposits.AddDefaulted_GetRef();
		Deposit.ResourceId = Rule.ResourceId;
		Deposit.ReserveUnits = FMath::Lerp(
			Rule.MinReserve,
			FMath::Max(Rule.MinReserve, Rule.MaxReserve),
			static_cast<double>(Stream.FRand())) * Abundance;
		Deposit.Grade = 0.2 + 0.8 * static_cast<double>(Stream.FRand());
		Deposit.Accessibility = FMath::Clamp(
			SlopeFactor * (Terrain.bWater ? 0.55 : 1.0) * (Terrain.bIce ? 0.4 : 1.0), 0.02, 1.0);
		Deposit.bRenewable = Rule.bRenewable;
		Deposit.RenewalPerSec = Rule.RenewalPerSec;
	}

	const double CosLat = FMath::Sqrt(FMath::Max(0.0, 1.0 - Terrain.CenterDir.Z * Terrain.CenterDir.Z));
	Out.RenewablePotential.Add(TEXT("Solar"),
		FMath::Clamp(CosLat * SolarMultiplier, 0.0, 1.0));
	Out.RenewablePotential.Add(TEXT("Wind"), FMath::Clamp(
		(0.25 + 0.5 * Terrain.Moisture + 0.25 * (1.0 - CosLat)) * WindMultiplier,
		0.0, 1.0));
	Out.RenewablePotential.Add(TEXT("Water"), FMath::Clamp(
		(Terrain.bWater || Terrain.bCoast
			? 1.0
			: FMath::Clamp(Terrain.Moisture * 0.6, 0.0, 1.0)) * WaterMultiplier,
		0.0, 1.0));
	Out.RenewablePotential.Add(TEXT("Geothermal"), FMath::Clamp(
		GeothermalBase * FMath::Clamp(1.0 - Terrain.MeanSlopeDeg / 60.0, 0.2, 1.0),
		0.0, 1.0));

	for (const TObjectPtr<UCosmTileRule>& Rule : Rules)
	{
		if (Rule)
		{
			Rule->Evaluate(Context, Out);
		}
	}
}