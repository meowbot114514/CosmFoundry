#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "CosmTileTypes.h"
#include "CosmTileRuleset.generated.h"

class UCosmTileRule;

/**
 * One deterministic resource field rule.
 *
 * The rule is sampled at the tile center with a hash of
 * (planet seed, cell index, salt). A value above Threshold yields a deposit
 * whose reserve is scaled by the biome's ResourceAbundance.
 */
USTRUCT(BlueprintType)
struct FCosmResourceRule
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resource")
	FName ResourceId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resource",
		meta = (ClampMin = "0.0", ClampMax = "1.0"))
	double Threshold01 = 0.5;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resource")
	double MinReserve = 100000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resource")
	double MaxReserve = 500000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resource")
	int32 Salt = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resource")
	bool bRequiresLand = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resource")
	bool bRequiresCoast = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resource")
	bool bRenewable = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resource")
	double RenewalPerSec = 0.0;
};

/**
 * Data-driven rules for colony tile attributes.
 *
 * New worlds reuse this asset or subclass it; mods can add UCosmTileRule
 * evaluators without changing the colony code.
 */
UCLASS(BlueprintType)
class COSMCOLONY_API UCosmTileRuleset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ruleset")
	FName RulesetId = TEXT("default");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Buildable")
	double BuildableBase = 0.92;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Buildable")
	double BuildableSlopePenaltyPerDeg = 0.02;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Buildable")
	double BuildableWaterValue = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Buildable")
	double BuildableIcePenalty = 0.35;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Habitability")
	double IdealTempC = 18.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Habitability")
	double TempComfortRangeC = 45.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Habitability")
	double MoistureWeight = 0.25;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Resource")
	TArray<FCosmResourceRule> ResourceRules;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Renewable")
	double SolarMultiplier = 1.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Renewable")
	double WindMultiplier = 1.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Renewable")
	double WaterMultiplier = 1.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Renewable")
	double GeothermalBase = 0.0;

	/** Background colony survey: automatically reveal adjacent wilderness districts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Survey")
	bool bAutoSurveyAdjacent = true;

	/** Universe seconds per adjacent district survey. 0 disables background survey. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Survey",
		meta = (ClampMin = "0.0"))
	double SurveyIntervalSec = 90.0;

	// ---- logistics -------------------------------------------------------

	/** Base storage units per resource in every claimed district. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Logistics",
		meta = (ClampMin = "0.0"))
	double BaseStorageUnits = 2000.0;

	/** Fraction of local stock a district keeps before exporting. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Logistics",
		meta = (ClampMin = "0.0", ClampMax = "0.9"))
	double TransportReserveFraction = 0.10;

	/** Implicit capacity between adjacent claimed districts (units/s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Logistics",
		meta = (ClampMin = "0.0"))
	double AdjacentTransferPerSec = 10.0;

	/** Default capacity of a player-designed route (units/s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Logistics",
		meta = (ClampMin = "0.0"))
	double RouteCapacityPerSec = 20.0;

	/** Default travel time per hop on a player-designed route. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Logistics",
		meta = (ClampMin = "0.0"))
	double RouteLatencyPerHopSec = 2.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules")
	TArray<TObjectPtr<UCosmTileRule>> Rules;

	/** Baseline derivations; custom Rules run afterwards. */
	void Evaluate(const FCosmTileContext& Context, FCosmTileAttributes& InOut) const;

	/** Stock ruleset used when a planet has no content-pack ruleset. */
	static UCosmTileRuleset* CreateStock(UObject* Outer);

	/** Stock archetype variant: default/earthlike, airless, frozen, volcanic. */
	static UCosmTileRuleset* CreateStockVariant(UObject* Outer, FName RulesetId);
};

/** Extension seam for mods and new world archetypes. */
UCLASS(Abstract, EditInlineNew)
class COSMCOLONY_API UCosmTileRule : public UObject
{
	GENERATED_BODY()

public:
	virtual void Evaluate(const FCosmTileContext& Context, FCosmTileAttributes& InOut) const {}
};