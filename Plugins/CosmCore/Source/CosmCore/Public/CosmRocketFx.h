#pragma once

#include "CoreMinimal.h"

class AActor;
class USceneComponent;
class UStaticMeshComponent;
class UPointLightComponent;
class UMaterialInstanceDynamic;

/**
 * Small, content-free rocket exhaust effect.
 *
 * Two nested cones plus a point light give a readable engine plume without a
 * Niagara asset. The effect is intentionally cheap (2 components + 1 light);
 * it is a placeholder until the real VFX asset pass.
 */
namespace CosmRocketFx
{
	struct FEnginePlume
	{
		UStaticMeshComponent* OuterMesh = nullptr;
		UStaticMeshComponent* InnerMesh = nullptr;
		UPointLightComponent* Light = nullptr;
		UMaterialInstanceDynamic* OuterMaterial = nullptr;
		UMaterialInstanceDynamic* InnerMaterial = nullptr;
		float Phase = 0.0f;
	};

	/** Create the plume under Attach. Safe to call more than once. */
	COSMCORE_API void CreatePlume(
		AActor* Owner,
		USceneComponent* Attach,
		FEnginePlume& OutPlume,
		const FVector& RelativeOffsetCm = FVector(0.0, 0.0, -1200.0));

	/**
	 * Animate the plume. Throttle 0 hides it; higher throttle increases length,
	 * flicker and light. TimeSeconds drives the deterministic flicker.
	 */
	COSMCORE_API void UpdatePlume(
		FEnginePlume& Plume,
		double Throttle,
		double TimeSeconds,
		double LengthScale = 1.0);

	/** Short bright flash used for staging. */
	COSMCORE_API void FlashPlume(FEnginePlume& Plume, double Intensity);
}
