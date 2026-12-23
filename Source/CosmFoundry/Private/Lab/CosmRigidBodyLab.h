#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraTypes.h"
#include "GameFramework/Actor.h"
#include "CosmRigidBodyLab.generated.h"

class UDirectionalLightComponent;
class UCameraComponent;
class UStaticMeshComponent;
class UTextRenderComponent;
class APlayerController;
struct FCosmLaboratoryState;

/** Read-only status snapshot of the current Rigid Body Lab station. */
struct FCosmLaboratoryStatus
{
	FString StationName;
	FString Detail;
	FString ScreenshotPath;
	double StationTime = 0.0;
	double StepSec = 1.0 / 120.0;
	double Alpha = 0.0;
	double KE = 0.0;
	FVector P = FVector::ZeroVector;
	FVector L = FVector::ZeroVector;
	double Residual = 0.0;
	int32 Contacts = 0;
	int32 Islands = 0;
	double MaxDamage = 0.0;
	double Reaction = 0.0;
	int32 Rebases = 0;
	double MaxError = 0.0;
	double ValueA = 0.0;
	double ValueB = 0.0;
	int32 FixedSteps = 0;
	int32 Cycles = 0;
	bool bPassed = false;
};

/**
 * Development-only Rigid Body Lab scene actor (T3).
 *
 * Nine stations (FALL/THRUST/TOP/RCS/PAD/DOCK/CONTACT/DAMAGE/HANDOFF) run
 * deterministic pure-core / integration scenarios on a fixed 1/120 s clock
 * while presenting block visuals and a read-only HUD. It is never part of the
 * normal game flow; spawn with -CosmRigidBodyLab, the CosmRigidBodyLab console
 * command, or directly from the rendered test.
 */
UCLASS()
class ACosmRigidBodyLab : public AActor
{
	GENERATED_BODY()

public:
	ACosmRigidBodyLab();
	virtual ~ACosmRigidBodyLab();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaTime) override;
	virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;

	static constexpr int32 StationCount = 9;
	static const TCHAR* StationName(int32 Index);
	static int32 StationIndexFromName(const FString& Name);
	static ACosmRigidBodyLab* FindOrSpawn(UWorld* World, const FString& StationArg = FString());

	void SetStationByIndex(int32 Index, bool bReset = true);
	void SetStationByName(const FString& Name, bool bReset = true);
	void NextStation();
	void ResetStation();
	void TogglePaused() { bPaused = !bPaused; UpdateHud(); }
	void StepOnce();
	void ToggleLegacyCompare() { bLegacyCompare = !bLegacyCompare; UpdateHud(); }
	void RequestStationScreenshot(const FString& Suffix = FString());

	int32 GetStationIndex() const { return StationIndex; }
	bool IsPaused() const { return bPaused; }
	bool IsLegacyCompare() const { return bLegacyCompare; }
	int32 GetFixedStepCount() const { return TotalFixedSteps; }
	const FCosmLaboratoryStatus& GetStatus() const { return Status; }
	const FString& GetLastScreenshotPath() const { return LastScreenshotPath; }
	void SetAutoViewTarget(bool bEnabled) { bAutoViewTarget = bEnabled; }
	void AttachViewTarget(APlayerController* Controller) const;
	void AdvanceStationSeconds(double Seconds);

protected:
	void EnsureVisuals();
	void UpdateVisuals();
	void UpdateHud();
	void UpdateStatus();
	void SimulateFixedStep();
	void SimulateFallStep();
	void SimulateThrustStep();
	void SimulateTopStep();
	void SimulateRcsStep();
	void SimulatePadStep();
	void SimulateDockStep();
	void SimulateContactStep();
	void SimulateDamageStep();
	void SimulateHandoffStep();
	void ResetStationState();
	void HideBodies();
	void SetBody(int32 Index, const FVector& RelCm, const FRotator& Rotation, const FVector& ScaleCm, bool bVisible = true);

	UPROPERTY() TObjectPtr<USceneComponent> SceneRoot;
	UPROPERTY() TObjectPtr<UCameraComponent> LabCamera;
	UPROPERTY() TObjectPtr<UDirectionalLightComponent> LabLight;
	UPROPERTY() TObjectPtr<UTextRenderComponent> TitleText;
	UPROPERTY() TObjectPtr<UTextRenderComponent> HudText;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> BodyMeshes;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> FloorMesh;

	FCosmLaboratoryState* Sim = nullptr;
	FCosmLaboratoryStatus Status;
	FString LastScreenshotPath;
	int32 StationIndex = 0;
	int32 TotalFixedSteps = 0;
	bool bPaused = false;
	bool bLegacyCompare = false;
	bool bAutoViewTarget = true;
	int32 PreviousLabCvar = 0;
	int32 PreviousAntiAliasingMethod = 0;
};
