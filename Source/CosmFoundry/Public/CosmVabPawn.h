#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "CosmVabPawn.generated.h"

class UCameraComponent;

/** Orbit camera used inside the VAB. The mouse is polled directly so the
 *  normal flight look bindings do not fight the building cursor. */
UCLASS()
class COSMFOUNDRY_API ACosmVabPawn : public APawn
{
	GENERATED_BODY()

public:
	ACosmVabPawn();

	virtual void Tick(float DeltaSeconds) override;

	void FocusOn(const FVector& WorldCenter, float RadiusCm);
	void Orbit(float DeltaX, float DeltaY);
	void Pan(float DeltaX, float DeltaY);
	void Zoom(float Steps);
	void SetInteriorBounds(
		const FVector& InCenter, float InMaxFocusRadiusCm = 6000.0f,
		float InMaxDistanceCm = 8000.0f);
	void SetFreeCamera(bool bFree);
	bool IsFreeCamera() const { return bFreeCamera; }
	/** True while the right/middle mouse button is actively orbiting or panning the bay camera. */
	bool IsCameraOrbiting() const { return bOrbiting; }
	bool IsCameraPanning() const { return bPanning; }

	FVector GetFocus() const { return Focus; }
	float GetDistance() const { return Distance; }
	void SetBaseRotation(const FRotator& InRotation) { BaseRotation = InRotation; }
	void SetHangarYaw(float InYaw) { Yaw = InYaw; }

private:
	UPROPERTY()
	TObjectPtr<UCameraComponent> Camera;

	FVector Focus = FVector::ZeroVector;
	FVector InteriorCenter = FVector::ZeroVector;
	FRotator BaseRotation = FRotator::ZeroRotator;
	float MaxFocusRadiusCm = 6000.0f;
	float MaxDistanceCm = 8000.0f;
	bool bFreeCamera = false;
	float Yaw = -45.0f;
	float Pitch = -12.0f;
	float Distance = 2500.0f;

	FVector2D LastCursor = FVector2D::ZeroVector;
	bool bOrbiting = false;
	bool bPanning = false;

	void UpdateCamera();
	FRotator GetWorldRotation() const;
	void ClampFocus();
};
