#pragma once

#include "CoreMinimal.h"
#include "CosmLighting.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmosLightingSubsystem.generated.h"

class ACosmosLightingRig;
class APostProcessVolume;

/**
 * Single authority for scene lighting. Samples ephemeris every 100 ms, merges
 * the controller's atmosphere/exposure look and optional studio overrides, and
 * pushes one environment state into the rig and post process volume.
 */
UCLASS()
class UCosmosLightingSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	void SetEnabled(bool bInEnabled) { bEnabled = bInEnabled; }
	bool IsEnabled() const { return bEnabled; }

	/** Submit the altitude-driven atmosphere/exposure look (computed by controller). */
	void SetAtmosphereLook(const FCosmAtmosphereLook& InLook);
	bool HasAtmosphereLook() const { return bHasLook; }
	const FCosmAtmosphereLook& GetAtmosphereLook() const { return CurrentLook; }

	/** Studio/VAB override: fixed exposure bias and optional sky-light dimming. */
	void SetVabOverride(bool bActive, float InExposureBias, float InSkyIntensityScale);
	bool IsVabOverrideActive() const { return bVabOverrideActive; }

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void ApplyPostProcess(const FCosmAtmosphereLook& Look);

	TWeakObjectPtr<ACosmosLightingRig> Rig;
	TWeakObjectPtr<APostProcessVolume> PostProcess;
	float AccumSec = 0.0f;
	int32 LastBodyHandle = -1;
	bool bEnabled = false;
	bool bHasLook = false;
	FCosmAtmosphereLook CurrentLook;
	bool bVabOverrideActive = false;
	float VabExposureBias = 0.0f;
	float VabSkyIntensityScale = 1.0f;
};