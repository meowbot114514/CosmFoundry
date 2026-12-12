#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmosLightingSubsystem.generated.h"

class ACosmosLightingRig;

/**
 * Samples the scene every 100 ms and pushes a pure lighting state into the
 * rig. Disabled by default; the space scene builder enables it.
 */
UCLASS()
class UCosmosLightingSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	void SetEnabled(bool bInEnabled) { bEnabled = bInEnabled; }
	bool IsEnabled() const { return bEnabled; }

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	TWeakObjectPtr<ACosmosLightingRig> Rig;
	float AccumSec = 0.0f;
	int32 LastBodyHandle = -1;
	bool bEnabled = false;
};