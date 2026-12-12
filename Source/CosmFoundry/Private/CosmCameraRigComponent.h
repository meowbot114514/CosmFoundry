#pragma once

#include "Components/ActorComponent.h"
#include "CosmCameraRigComponent.generated.h"

class AVessel;
struct FCosmBodyInfo;

enum class ECosmCameraViewMode : uint8
{
	Auto,
	Free,
	Orbital,
	Chase
};

/** Owns the space vessel's anchored view state. The controller decides when to run it. */
UCLASS()
class UCosmCameraRigComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	void InitializeSpaceView(bool bInLookDown);
	bool RefreshCameraMode(const AVessel& Vessel, const FCosmBodyInfo& Info, double AltitudeM);
	void CycleCameraViewMode();
	void AimAnchoredCameraAt(const AVessel& Vessel, const FVector& TargetWorldCm);
	void UpdateAnchoredCamera(AVessel& Vessel);
	void DrawSurfaceSiteMarker(const AVessel& Vessel) const;
	void AddLookDelta(double YawDeltaDeg, double PitchDeltaDeg);
	void ResetAnchor() { bCameraAnchorValid = false; }
	bool UsesAnchoredCamera() const { return EffectiveCameraMode != ECosmCameraViewMode::Auto; }
	ECosmCameraViewMode GetEffectiveMode() const { return EffectiveCameraMode; }
	FRotator GetAnchorAngles() const { return FRotator(CameraPitchDeg, CameraYawDeg, 0.0); }

private:
	ECosmCameraViewMode RequestedCameraMode = ECosmCameraViewMode::Auto;
	ECosmCameraViewMode EffectiveCameraMode = ECosmCameraViewMode::Auto;
	double CameraYawDeg = 0.0;
	double CameraPitchDeg = -15.0;
	bool bCameraAnchorValid = false;
	bool bLastClosedOrbit = false;
	bool bLastLowCamera = false;
	bool bLookDown = false;
};
