#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "CosmRocketFx.h"
#include "CosmVesselTypes.h"
#include "CosmSurfaceRocket.generated.h"

class USceneComponent;
class UCameraComponent;
class UPointLightComponent;
class USpringArmComponent;
class UStaticMeshComponent;
class ACosmLocalMapActor;
class UVesselDefinition;
struct FCosmSurfaceRocketState;

/**
 * Surface-world launch vehicle.
 *
 * This is the ground-side half of the 100 km launch/entry handoff. It uses the
 * same UVesselDefinition / CosmVesselAssembler stats as the space AVessel,
 * but flies in the local map's (X,Y,Z) tangent frame instead of universe
 * space. At 100 km AGL it stores the state in UCosmSessionSubsystem and opens
 * the space world, which restores the rocket's body-relative flight state.
 */
UCLASS()
class COSMFOUNDRY_API ACosmSurfaceRocket : public APawn
{
	GENERATED_BODY()

public:
	ACosmSurfaceRocket();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

	/** Place the rocket upright on a launch pad in the local map. */
	void InitializeOnPad(ACosmLocalMapActor* InMap, const FVector2D& InPadLocal);

	/** Restore the entry state expressed in the surface tile frame. */
	void InitializeEntry(
		ACosmLocalMapActor* InMap,
		const FVector2D& InPadLocal,
		const FVector& LocalPositionM,
		const FVector& LocalVelocityMps,
		const FQuat& TileAttitude,
		bool bUseAltitudeAboveGround,
		int32 Stage,
		double InFuelKg,
		const TArray<double>& InStageFuelKg);

	/** Replace the design with a structured VAB recipe, preserving flight state. */
	void ApplyVabConfig(const FCosmVabConfig& Config);
	void ApplyCraftDefinition(UVesselDefinition* NewDesign);
	const UVesselDefinition* GetCraftDefinition() const { return Design; }
	void CaptureSaveState(FCosmSurfaceRocketState& OutState) const;
	void RestoreSaveState(ACosmLocalMapActor& Map, UVesselDefinition& Craft, const FCosmSurfaceRocketState& State);
	void RestoreStageFuelState(const TArray<double>& InStageFuelKg);
	void RefillAllStageFuel();
	double GetCurrentStageFuelKg() const;
	double GetCurrentStageFuelCapacityKg() const;
	double GetTotalActiveFuelKg() const;
	const TArray<double>& GetStageFuelKgArray() const { return StageFuelKg; }
	const FGuid& GetPersistentId() const { return PersistentId; }
	void RestorePersistentId(const FGuid& SavedId) { PersistentId = SavedId; }

	void NotifyPossessed();
	void SetTestAltitude(double AltitudeM);
	void SetThrottleFull();
	void SetThrottleZero();
	void CutThrottle();
	void SetVirtualThrottleAxis(float Value);
	void SetVirtualAttitude(float Roll, float Pitch);
	void AddCameraZoom(float Value);
	void StageRocket() { InputStage(); }

	bool IsEntrySpawn() const { return bEntrySpawn; }
	bool IsOnPad() const { return bOnPad; }
	double GetAGLM() const { return AGLM; }
	const FCosmVesselStats& GetStats() const { return Stats; }
	double GetFuelKg() const { return FuelKg; }
	int32 GetCurrentStage() const { return CurrentStage; }
	FVector GetTilePositionM() const { return FVector(FlightX, FlightY, FlightZ); }
	FVector GetTileVelocityMps() const { return FVector(VelocityX, VelocityY, VelocityZ); }

protected:
	FGuid PersistentId;

	void InputThrottleAxis(float Value);
	void InputCutThrottle();
	void InputStage();
	void InputCameraZoom(float Value);

	void BuildDesign();
	void ApplyStats();
	void RebuildParts();
	void UpdateRootHeightFromDesign();
	void TriggerLaunchHandoff();
	void UpdateFlightTransform();
	void UpdateHud();

	ACosmLocalMapActor* ResolveMap();
	double GetPadGroundM() const;
	double GetGroundAt(double LocalX, double LocalY) const;
	double GetGravityMps2() const;
	FVector GetThrustDirection() const;
	FQuat GetTileAttitude() const;

	UPROPERTY(VisibleAnywhere, Category = "Rocket")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, Category = "Rocket")
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(VisibleAnywhere, Category = "Rocket")
	TObjectPtr<USpringArmComponent> CameraBoom;

	/** Mouse-wheel zoom multiplier for the chase camera. */
	double CameraZoom = 1.0;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> PartMeshes;

	TArray<int32> PartStages;

	UPROPERTY(Transient)
	TObjectPtr<UVesselDefinition> Design;

	FCosmVesselStats Stats;
	TWeakObjectPtr<ACosmLocalMapActor> MapActor;

	FVector2D PadLocal = FVector2D::ZeroVector;
	double PadGroundM = 0.0;
	double FlightX = 0.0;
	double FlightY = 0.0;
	double FlightZ = 0.0;
	double VelocityX = 0.0;
	double VelocityY = 0.0;
	double VelocityZ = 0.0;
	double AGLM = 0.0;
	double GravityMps2 = 9.81;
	double RootHeightM = 13.0;
	FQuat EntryAttitudeInTile = FQuat::Identity;
	double ThrustYawDeg = 0.0;
	double ThrustPitchDeg = 0.0;
	float VirtualThrottleAxis = 0.0f;
	float VirtualRollInput = 0.0f;
	float VirtualPitchInput = 0.0f;

	double DryMassKg = 0.0;
	double FuelCapacityKg = 0.0;
	double FuelKg = 0.0;
	/** Per-stage-number remaining propellant (index = stage number). */
	TArray<double> StageFuelKg;
	double MaxThrustN = 0.0;
	double IspSec = 300.0;
	int32 CurrentStage = 0;

	double Throttle = 0.0;
	double ThrottleRate = 0.0;
	double HandoffAltitudeM = 100000.0;

	bool bOnPad = true;
	bool bEntrySpawn = false;
	bool bLaunchHandoffIssued = false;
	bool bDesignReady = false;
	double LastHudTime = -1000.0;

	CosmRocketFx::FEnginePlume EnginePlume;
	double CameraShakePhase = 0.0;
	double StageFlashUntil = -1000.0;
};
