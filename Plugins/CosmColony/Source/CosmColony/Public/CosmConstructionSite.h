#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmColonyTypes.h"
#include "CosmTileTypes.h"
#include "CosmTypes.h"
#include "CosmConstructionSite.generated.h"

class UStaticMeshComponent;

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

	/** District this building belongs to (set on confirm / restore). */
	UPROPERTY(BlueprintReadOnly, Category = "Building")
	FCosmTileId TileId;

	UPROPERTY(BlueprintReadOnly, Category = "Building")
	FCosmTileAttributes TileAttributes;

	UPROPERTY(BlueprintReadOnly, Category = "Building")
	EConstructionState State = EConstructionState::Ghost;

	/** Set up visuals/state from a definition. */
	void InitFromDefinition(UBuildingDefinition* InDef, bool bAsGhost);

	/** Ghost -> Constructing/Active. Returns final state. */
	EConstructionState ConfirmPlacement(const FGuid& InPersistentId = FGuid());

	UFUNCTION(BlueprintPure, Category = "Building")
	double GetBuildProgress() const { return BuildProgressSec; }

	/** Construction advances by elapsed real simulation seconds. */
	void AdvanceConstruction(double RealDeltaSec);
	void SetSurfaceAnchor(FCosmBodyHandle Body, const FVector& PositionM);
	/** Place the actor from its body-fixed anchor using the body's current pose. */
	void SyncToAnchor();
	void RestoreProgress(const FGuid& Id, double ProgressSec);

	void SetTile(const FCosmTileId& InTileId, const FCosmTileAttributes& InAttributes);
	const FCosmTileId& GetTileId() const { return TileId; }
	const FCosmTileAttributes& GetTileAttributes() const { return TileAttributes; }

	const FGuid& GetPersistentId() const { return PersistentId; }
	FCosmBodyHandle GetAnchorBody() const { return AnchorBody; }
	const FVector& GetAnchorPositionM() const { return AnchorPositionM; }

	virtual void Tick(float DeltaSeconds) override;
	virtual void BeginPlay() override;

protected:
	double BuildProgressSec = 0.0;
	FGuid PersistentId;
	FCosmBodyHandle AnchorBody;
	FVector AnchorPositionM = FVector::ZeroVector;
};
