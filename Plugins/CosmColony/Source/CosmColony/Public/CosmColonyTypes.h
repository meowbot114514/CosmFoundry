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

UENUM(BlueprintType)
enum class ECosmColonyDesignation : uint8
{
	None,
	MiningOutpost,
	IndustrialColony
};

UENUM(BlueprintType)
enum class ECosmDistrictSpecialization : uint8
{
	None,
	Extraction,
	Industry
};

UENUM(BlueprintType)
enum class ECosmDelegationDomain : uint8
{
	Construction,
	Jobs,
	Freight,
	Migration
};

UENUM(BlueprintType)
enum class ECosmBlockReason : uint8
{
	None,
	InsufficientWorkers,
	InsufficientPower,
	InsufficientInputs,
	OutputFull,
	DepositDepleted,
	DestinationFull,
	LaneCapacityFull,
	DelegationLocked,
	InsufficientHousing,
	InsufficientBuildStock
};

USTRUCT(BlueprintType)
struct FCosmProductionMethod
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	FName MethodId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	FText DisplayName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	int32 RequiredJobs = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	TMap<FName, double> ProductionPerSec;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	TMap<FName, double> ConsumptionPerSec;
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

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	int32 HousingCapacity = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	int32 BaseJobSlots = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	bool bLifeSupportPriority = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	FName DefaultMethodId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Economy")
	TArray<FCosmProductionMethod> ProductionMethods;

	const FCosmProductionMethod* FindProductionMethod(FName MethodId) const
	{
		return MethodId.IsNone() ? nullptr : ProductionMethods.FindByPredicate(
			[MethodId](const FCosmProductionMethod& Method) { return Method.MethodId == MethodId; });
	}

	int32 GetEffectiveRequiredJobs(FName MethodId) const
	{
		const FCosmProductionMethod* Method = FindProductionMethod(MethodId);
		return Method ? Method->RequiredJobs : BaseJobSlots;
	}

	const TMap<FName, double>& GetEffectiveProduction(FName MethodId) const
	{
		const FCosmProductionMethod* Method = FindProductionMethod(MethodId);
		return Method ? Method->ProductionPerSec : ProductionPerSec;
	}

	const TMap<FName, double>& GetEffectiveConsumption(FName MethodId) const
	{
		const FCosmProductionMethod* Method = FindProductionMethod(MethodId);
		return Method ? Method->ConsumptionPerSec : ConsumptionPerSec;
	}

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
