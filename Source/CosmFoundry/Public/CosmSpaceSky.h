#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmSpaceSky.generated.h"

class UProceduralMeshComponent;
class USkyLightComponent;
class UMaterialInstanceDynamic;
class UTexture2D;
class UTextureCube;

/**
 * Deep-space backdrop: a huge unlit dome around the current view that renders
 * a procedurally generated Milky Way / starfield, plus the faint ambient and
 * directional starlight that goes with it.
 *
 * The dome follows the camera position but keeps world rotation, so the sky is
 * fixed in inertial space. Inside a planet's atmosphere the dome is hidden and
 * SkyAtmosphere owns the sky again.
 */
UCLASS()
class ACosmSpaceSky : public AActor
{
	GENERATED_BODY()

public:
	ACosmSpaceSky();

	virtual void Tick(float DeltaSeconds) override;

	/** Build the galaxy texture and dome material. Safe to call once. */
	void InitializeSky(const FLinearColor& InStarTint);

	/** Direction of the galactic core, shared with gameplay lighting. */
	static FVector GetGalacticCoreDirection();

	/** Normal of the procedural Milky Way great circle. */
	static FVector GetGalacticPlaneNormal();

	/** Sky brightness multiplier while the system map is open. */
	void SetMapDimmed(bool bDimmed);

	USkyLightComponent* GetGalaxyAmbient() const { return GalaxyAmbient; }

private:
	void BuildDome();
	FLinearColor EvaluateGalaxyColor(const FVector& Direction) const;
	UTexture2D* GenerateGalaxyTexture(int32 Width, int32 Height) const;
	UTextureCube* GenerateGalaxyCubemap(int32 FaceSize) const;
	void ApplyDomeMaterial(const FLinearColor& StarTint);
	void UpdateAtmosphereVisibility();

	UPROPERTY()
	TObjectPtr<UProceduralMeshComponent> Dome;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> DomeMID;

	UPROPERTY()
	TObjectPtr<UTexture2D> GalaxyTexture;

	/** Prefiltered-looking galaxy cubemap for the ambient SkyLight. */
	UPROPERTY()
	TObjectPtr<UTextureCube> GalaxyCube;

	UPROPERTY()
	TObjectPtr<USkyLightComponent> GalaxyAmbient;

	float BaseBrightness = 1.0f;
	float BrightnessScale = 1.0f;
	bool bSkyInitialized = false;
	bool bMapDimmed = false;
	float LastGalaxyAmbientIntensity = -1.0f;
	float LastDomeBrightness = -1.0f;
	bool bDomeVisible = false;
	bool bHasBrightnessParam = false;

	/** Last atmosphere test result, kept for diagnostics. */
	float AtmosphereOpacity = 1.0f;
};
