#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "CosmColonyTypes.generated.h"

UENUM(BlueprintType)
enum class EConstructionState : uint8
{
	/** Placement preview: no collision, follows the aim point. */
	Ghost,
	/** Committed, building up (BuildTimeSec > 0). */
	Constructing,
	/** Fully operational, participates in resource networks. */
	Active
};

/**
 * Data-driven building definitions. A building = asset, not code.
 * The framework's placement system consumes these; new colony content is
 * authored as UBuildingDefinition instances (and later, blueprint children).
 */

UCLASS(BlueprintType)
class COSMCOLONY_API UBuildingDefinition : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Building")
	FName BuildingId = TEXT("habitat");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Building")
	FText DisplayName = NSLOCTEXT("Cosm", "BuildingDefault", "Habitat");

	/** Visual mesh (soft ref so content packs stay optional; falls back to a cube). */
	UPROPERTY(EditAnywhere, Category = "Building")
	TSoftObjectPtr<UStaticMesh> Mesh;

	/** Bounding size in meters (x, y, z). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Building")
	FVector FootprintM = FVector(8.0, 8.0, 6.0);

	/** Footprint area used by district occupancy. 0 = FootprintM.X * FootprintM.Y. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Building")
	double AreaM2 = 0.0;

	/** First building on an unclaimed district founds a colony. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Building")
	bool bFoundsColony = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	bool bRequiresLand = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	bool bRequiresCoast = false;

	/** Storage added to the district inventory when this building is active. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	TMap<FName, double> StorageCapacity;

	double GetEffectiveAreaM2() const
	{
		return AreaM2 > 0.0 ? AreaM2 : FMath::Max(0.0, FootprintM.X * FootprintM.Y);
	}

	/** Build costs by resource id. Enforced when the economy layer lands (P4). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	TMap<FName, double> BuildCost;

	/** Construction time; 0 = instant in v1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	double BuildTimeSec = 0.0;

	/** Resource production per second, e.g. { "Power": 5.0 }. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	TMap<FName, double> ProductionPerSec;

	/** Resource consumption per second, e.g. { "Power": 2.0 }. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	TMap<FName, double> ConsumptionPerSec;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	double MaxSlopeDeg = 35.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	double MinSpacingM = 10.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	bool bRequiresAtmosphere = false;

	/** BiomeId required; "None" = any biome. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	FName RequiredBiome = TEXT("None");
};
