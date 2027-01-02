#pragma once

#include "CoreMinimal.h"

class USceneComponent;
class UInstancedStaticMeshComponent;
class UPointLightComponent;

namespace CosmRocketFx
{
	/** Nozzle exit in attachment-local centimetres and the actual thrust in local newtons. */
	struct FExhaust
	{
		FVector ExitCm;
		FVector ForceN;
		double RatedThrustN;
		double WidthM;
	};

	/** Two shared cone batches and a single spill light, independent of engine count. */
	struct COSMCORE_API FEnginePlumes
	{
		void Update(USceneComponent& Attach, TConstArrayView<FExhaust> Engines, double TimeSec, bool bRcs = false);
		void Reset();

	private:
		TWeakObjectPtr<UInstancedStaticMeshComponent> Outer;
		TWeakObjectPtr<UInstancedStaticMeshComponent> Inner;
		TWeakObjectPtr<UPointLightComponent> Light;
		TArray<FTransform> OuterTransforms;
		TArray<FTransform> InnerTransforms;
	};
}
