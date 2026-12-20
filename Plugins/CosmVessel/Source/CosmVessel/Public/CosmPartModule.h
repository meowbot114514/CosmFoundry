#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "CosmVesselTypes.h"
#include "CosmPartModule.generated.h"

/** Immutable-ish per-part runtime state exposed to HUD, save and gameplay. */
USTRUCT(BlueprintType)
struct FCosmPartState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	FName PartId;

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	FGuid InstanceId;

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	int32 Stage = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	bool bActive = true;

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	double DryMassKg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	double FuelCapacityKg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	double MaxThrustN = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	double IspSec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	bool bEngine = false;

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	bool bTank = false;

	UPROPERTY(BlueprintReadOnly, Category = "Part")
	bool bDecoupler = false;
};

/**
 * Base PartModule.  AVessel aggregates modules, but does not need to know
 * their concrete behavior.  Engine/tank subclasses currently expose the
 * migrated state; resource consumption remains in the vessel integrator
 * until M6.
 */
UCLASS(BlueprintType)
class COSMVESSEL_API UCosmPartModule : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(UPartDefinition* InDefinition, int32 InStage, FGuid InstanceId = FGuid());

	const FCosmPartState& GetState() const { return State; }
	const UPartDefinition* GetDefinition() const { return Definition; }

	/** Called when the vessel changes stage. Modules below MinStage become
	 *  inactive; the vessel rebuilds its active module list. */
	virtual void OnStage(int32 NewStage);

protected:
	UPROPERTY(Transient)
	TObjectPtr<UPartDefinition> Definition = nullptr;

	UPROPERTY(Transient)
	FCosmPartState State;
};

UCLASS(BlueprintType)
class COSMVESSEL_API UCosmEngineModule : public UCosmPartModule
{
	GENERATED_BODY()
};

UCLASS(BlueprintType)
class COSMVESSEL_API UCosmTankModule : public UCosmPartModule
{
	GENERATED_BODY()
};

namespace CosmPartModules
{
	/** Build the active state list from a craft definition (MinStage = first
	 *  stage still attached).  This is the single aggregation path used by
	 *  AVessel and the M3 tests. */
	COSMVESSEL_API TArray<FCosmPartState> BuildStates(
		const UVesselDefinition& Definition,
		int32 MinStage);

	/** Create the matching module class for one part. */
	COSMVESSEL_API UCosmPartModule* CreateForPart(
		UObject* Outer,
		UPartDefinition* Definition,
		int32 Stage, FGuid InstanceId = FGuid());
}
