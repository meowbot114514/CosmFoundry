#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Engine/EngineTypes.h"
#include "CosmTypes.h"
#include "CosmColonyTypes.h"
#include "CosmBuildManager.generated.h"

class ACosmConstructionSite;
class UBuildingDefinition;

/**
 * Placement + registration hub for colony building.
 *
 * Flow: BeginPlaceMode(def) spawns a ghost; the player controller feeds aim
 * traces every tick (UpdateGhostPlacement); ConfirmPlacement commits it and
 * chains a fresh ghost so placing stays fluid; CancelPlaceMode exits.
 *
 * v1 network model: one global pool per resource (GetNetworkFlows sums all
 * Active buildings). P4 replaces this with proximity-graph networks without
 * changing the definition assets.
 */
UCLASS()
class COSMCOLONY_API UCosmBuildManager : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem

	//~ Begin FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	//~ End FTickableGameObject

	UFUNCTION(BlueprintCallable, Category = "Cosm|Colony")
	void BeginPlaceMode(UBuildingDefinition* Def);

	UFUNCTION(BlueprintCallable, Category = "Cosm|Colony")
	void CancelPlaceMode();

	UFUNCTION(BlueprintPure, Category = "Cosm|Colony")
	bool IsPlacing() const { return Ghost != nullptr; }

	UFUNCTION(BlueprintPure, Category = "Cosm|Colony")
	bool IsPlacementValid() const { return bGhostValid; }

	/** The game supplies the aim trace and its planetary reference frame. */
	void UpdateGhostPlacement(const FHitResult& Hit, const FCosmSurfaceSample& Surface);

	UFUNCTION(BlueprintCallable, Category = "Cosm|Colony")
	bool ConfirmPlacement();

	UFUNCTION(BlueprintCallable, Category = "Cosm|Colony")
	void RegisterBuilding(ACosmConstructionSite* Building);

	UFUNCTION(BlueprintPure, Category = "Cosm|Colony")
	int32 GetBuildingCount() const { return PlacedBuildings.Num(); }
	const TArray<TObjectPtr<ACosmConstructionSite>>& GetPlacedBuildings() const { return PlacedBuildings; }
	void ReplaceBuildings(TArray<TObjectPtr<ACosmConstructionSite>>&& Buildings);

	UFUNCTION(BlueprintPure, Category = "Cosm|Colony")
	void GetNetworkFlows(TMap<FName, double>& OutProduction, TMap<FName, double>& OutConsumption) const;

	/** Lazily created fallback definition so the demo runs content-free. */
	UFUNCTION(BlueprintCallable, Category = "Cosm|Colony")
	UBuildingDefinition* GetOrCreateDefaultDefinition();
	static UBuildingDefinition* CreateStockBuilding(
		UObject* Outer, FName BuildingId = TEXT("Habitat"));

private:
	void SpawnGhost();

	UPROPERTY(Transient)
	TObjectPtr<ACosmConstructionSite> Ghost;

	UPROPERTY(Transient)
	TObjectPtr<UBuildingDefinition> ActiveDef;

	UPROPERTY(Transient)
	TObjectPtr<UBuildingDefinition> CachedDefaultDef;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ACosmConstructionSite>> PlacedBuildings;

	bool bGhostValid = false;
};
