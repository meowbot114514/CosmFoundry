#pragma once

#include "Components/ActorComponent.h"
#include "CosmInputRouterComponent.generated.h"

class UInputComponent;
class UCosmCameraRigComponent;

/** Owns the existing player action bindings and their default key mappings. */
UCLASS()
class UCosmInputRouterComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	static void RegisterDefaultMappings();
	static bool IsSlateTextInputFocused();
	void BindActions(UInputComponent& Input) const;
	void ApplyCameraInputMode(const UCosmCameraRigComponent& CameraRig) const;
};
