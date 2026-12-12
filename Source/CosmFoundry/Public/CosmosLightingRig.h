#pragma once

#include "CoreMinimal.h"
#include "CosmLighting.h"
#include "GameFramework/Actor.h"
#include "CosmosLightingRig.generated.h"

class UDirectionalLightComponent;
class USkyLightComponent;
class USkyAtmosphereComponent;
class UExponentialHeightFogComponent;

/**
 * Owns the scene's directional lighting. Scene builders spawn one rig; the
 * lighting subsystem pushes a pure FCosmLightingState into Apply() every tick
 * so the same math drives space and surface worlds.
 */
UCLASS()
class ACosmosLightingRig : public AActor
{
	GENERATED_BODY()

public:
	ACosmosLightingRig();

	/** Initial look; the subsystem refreshes direction/intensity from state. */
	void InitializeRig(const FVector& LightDirectionUni, const FLinearColor& InSunColor, float InSunIntensity);

	/** Home-world atmosphere shell; radii in km, centred on the rig origin. */
	void ConfigurePlanetAtmosphere(double BottomRadiusKm, double TopRadiusKm);

	/** Hide the shell for airless bodies. */
	void SetAtmosphereEnabled(bool bEnabled);

	/** Surface worlds want a brighter ambient than the orbit view. */
	void SetSkyIntensity(float InIntensity);

	void Apply(const FCosmLightingState& State);

	// Read-only accessors for diagnostics/tests.
	UDirectionalLightComponent* GetSunLight() const { return SunLight; }
	UDirectionalLightComponent* GetFillLight() const { return FillLight; }
	USkyLightComponent* GetSkyLight() const { return SkyLight; }
	bool IsAtmosphereVisible() const;

private:
	UPROPERTY(VisibleAnywhere, Category = "Lighting")
	TObjectPtr<UDirectionalLightComponent> SunLight;

	UPROPERTY(VisibleAnywhere, Category = "Lighting")
	TObjectPtr<UDirectionalLightComponent> FillLight;

	UPROPERTY(VisibleAnywhere, Category = "Lighting")
	TObjectPtr<USkyLightComponent> SkyLight;

	UPROPERTY(VisibleAnywhere, Category = "Lighting")
	TObjectPtr<USkyAtmosphereComponent> Atmosphere;

	UPROPERTY(VisibleAnywhere, Category = "Lighting")
	TObjectPtr<UExponentialHeightFogComponent> Fog;

	float BaseSunIntensity = 6.0f;
	float BaseFillIntensity = 0.35f;
	float BaseSkyIntensity = 0.5f;
};