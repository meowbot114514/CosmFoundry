#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmOrbitalTypes.h"
#include "CosmBodyVisualActor.generated.h"

class UProceduralMeshComponent;
class UMaterialInstanceDynamic;
class UTexture2D;

/**
 * Visual-only sphere for bodies that are normally too small/far to render as
 * their sim surface (the star). Follows its universe position every frame via
 * UCosmOrbitSubsystem, so it participates in the seamless frame/origin system.
 *
 * The mesh is built as a procedural sphere with per-vertex color and rendered
 * with an unlit vertex-color material: a self-luminous sun disk with no content
 * assets. Planet surfaces use the real terrain + far shell instead.
 */
UCLASS()
class COSMFOUNDRY_API ACosmBodyVisualActor : public AActor
{
	GENERATED_BODY()

public:
	ACosmBodyVisualActor();

	virtual void Tick(float DeltaSeconds) override;

	void InitVisual(
		const FCosmBodyHandle& InBodyHandle,
		double InRadiusM,
		const FColor& InColor,
		float InBrightness = 1.0f,
		bool bInIsStar = false);

protected:
	void UpdateLocation();
	UTexture2D* CreateStarSurfaceTexture(int32 Width, int32 Height) const;

	UPROPERTY(VisibleAnywhere, Category = "Visual")
	TObjectPtr<UProceduralMeshComponent> Sphere;

	UPROPERTY()
	TObjectPtr<UTexture2D> StarTexture;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> StarMaterial;

	FCosmBodyHandle BodyHandle;
	double VisualRadiusM = 0.0;
	FColor Color = FColor::White;
	float Brightness = 1.0f;
	bool bIsStar = false;
	/** Slow inertial spin so the granulation reads as a living surface. */
	float StarRotationDegPerSec = 0.35f;
};
