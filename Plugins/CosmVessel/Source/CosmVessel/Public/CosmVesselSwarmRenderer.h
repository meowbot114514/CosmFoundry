#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmVesselSwarmRenderer.generated.h"

class UInstancedStaticMeshComponent;
class UStaticMesh;

/**
 * Near-field instanced proxies for unpromoted records. Sub-pixel proxies
 * use a 12-triangle box, never replacing the controlled vessel.
 */
UCLASS()
class COSMVESSEL_API ACosmVesselSwarmRenderer : public AActor
{
	GENERATED_BODY()

public:
	ACosmVesselSwarmRenderer();

	void SetProxyMesh(UStaticMesh* Mesh);
	void UpdateInstances(const TArray<FTransform>& Detailed, const TArray<FTransform>& Tiny);
	void ClearInstances();

	static bool UseTinyProxy(double DiameterCm, double DepthCm, double FocalPx, bool bWasTiny)
	{
		// Hysteresis keeps a camera near the threshold from constantly moving
		// instances between buffers. Invalid views keep the ordinary mesh.
		return FocalPx > 0 && DepthCm > DiameterCm && DiameterCm > 0
			&& DiameterCm * FocalPx < DepthCm * (bWasTiny ? 2.0 : 1.25);
	}

private:
	UPROPERTY(VisibleAnywhere, Category = "Swarm")
	TObjectPtr<UInstancedStaticMeshComponent> Instances;
	UPROPERTY(VisibleAnywhere, Category = "Swarm")
	TObjectPtr<UInstancedStaticMeshComponent> TinyInstances;
	UPROPERTY()
	TObjectPtr<UStaticMesh> DefaultProxy;
};