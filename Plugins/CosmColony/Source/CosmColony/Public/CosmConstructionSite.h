#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmColonyTypes.h"
#include "CosmConstructionSite.generated.h"

class UStaticMeshComponent;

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
 * One building instance. State machine: Ghost -> Constructing -> Active.
 * All gameplay data comes from the UBuildingDefinition asset; this actor is
 * deliberately dumb so content can go wild on top.
 */
UCLASS()
class COSMCOLONY_API ACosmConstructionSite : public AActor
{
	GENERATED_BODY()

public:
	ACosmConstructionSite();

	UPROPERTY(VisibleAnywhere, Category = "Building")
	TObjectPtr<UStaticMeshComponent> MeshComp;

	UPROPERTY(EditAnywhere, Category = "Building")
	TObjectPtr<UBuildingDefinition> BuildingDef;

	UPROPERTY(BlueprintReadOnly, Category = "Building")
	EConstructionState State = EConstructionState::Ghost;

	/** Set up visuals/state from a definition. */
	void InitFromDefinition(UBuildingDefinition* InDef, bool bAsGhost);

	/** Ghost -> Constructing/Active. Returns final state. */
	EConstructionState ConfirmPlacement();

	UFUNCTION(BlueprintPure, Category = "Building")
	double GetBuildProgress() const { return BuildProgressSec; }

	virtual void Tick(float DeltaTime) override;

protected:
	double BuildProgressSec = 0.0;
};
