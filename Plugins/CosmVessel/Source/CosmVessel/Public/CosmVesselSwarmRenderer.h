#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmVesselSwarmRenderer.generated.h"

class UInstancedStaticMeshComponent;
class UStaticMesh;

/**
 * Near-field proxy for data-only vessels.  One HISM component handles every
 * record that is visible in flight but has not been promoted to a full AVessel.
 */
UCLASS()
class COSMVESSEL_API ACosmVesselSwarmRenderer : public AActor
{
	GENERATED_BODY()

public:
	ACosmVesselSwarmRenderer();

	void SetProxyMesh(UStaticMesh* Mesh);
	void UpdateInstances(const TArray<FTransform>& Transforms);
	void ClearInstances();

private:
	UPROPERTY(VisibleAnywhere, Category = "Swarm")
	TObjectPtr<UInstancedStaticMeshComponent> Instances;
};