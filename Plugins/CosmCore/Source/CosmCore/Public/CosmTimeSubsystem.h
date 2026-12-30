#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmTypes.h"
#include "CosmTimeSubsystem.generated.h"

/** One advancement of the shared clock, recorded at the applied warp rate. */
struct FCosmSimulationStep
{
	double StartUniverseTimeSec = 0.0;
	double EndUniverseTimeSec = 0.0;
	double RealDeltaTimeSec = 0.0;
	double EffectiveWarpRate = 1.0;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FCosmSimulationStepAdvanced, const FCosmSimulationStep&);

/**
 * Warpable universe time. Single source of truth for "when" anything is.
 *
 * All on-rails motion (planets, moons, vessels in rails mode) is an analytic
 * function of this value, so time acceleration is free and perfectly stable.
 * Off-rails physics always advances with real DeltaTime at effective rate 1.
 *
 * Warp may be locked (e.g. when the focus vessel is off-rails in an atmosphere);
 * a locked subsystem keeps its requested index and restores it when unlocked.
 */
UCLASS()
class COSMCORE_API UCosmTimeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem

	//~ Begin FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	//~ End FTickableGameObject

	/** Universe time in seconds since universe epoch. Double precision. */
	UFUNCTION(BlueprintPure, Category = "Cosm")
	double GetUniverseTime() const { return LastStep.EndUniverseTimeSec; }
	const FCosmSimulationStep& GetLastStep() const { return LastStep; }
	FCosmSimulationStepAdvanced& OnStepAdvanced() { return StepAdvanced; }

	/** Restore universe time (space world reload / save). Also traced: any
	 *  debug or legacy path that jumps time is visible in the architecture
	 *  window. */
	UFUNCTION(BlueprintCallable, Category = "Cosm")
	void SetUniverseTime(double NewTimeSec);

	/** Requested warp index (may differ from effective index while locked). */
	UFUNCTION(BlueprintPure, Category = "Cosm")
	int32 GetWarpRateIndex() const { return WarpIndex; }

	/** Effective multiplier actually applied this frame. */
	UFUNCTION(BlueprintPure, Category = "Cosm")
	double GetEffectiveWarpRate() const;

	/** Requested multiplier (preset or custom) before any manual-flight lock. */
	UFUNCTION(BlueprintPure, Category = "Cosm")
	double GetRequestedWarpRate() const;

	/** Safety cap applied on top of the requested rate (altitude/periapsis). */
	UFUNCTION(BlueprintCallable, Category = "Cosm")
	void SetWarpRateCap(double NewCap);
	/** Clamp the shared clock to an active flight task's next physical event. */
	void SetFlightWarpRateCap(double NewCap) { FlightWarpRateCap = FMath::Clamp(NewCap, 1.0, 100000.0); }

	UFUNCTION(BlueprintPure, Category = "Cosm")
	double GetWarpRateCap() const { return FMath::Min(WarpRateCap, FlightWarpRateCap); }

	/** Universe seconds requested but not yet stepped (carried to later frames). */
	UFUNCTION(BlueprintPure, Category = "Cosm")
	double GetPendingUniverseSec() const { return PendingUniverseSec; }

	/** Universe seconds dropped because the effective warp rate decreased. */
	UFUNCTION(BlueprintPure, Category = "Cosm")
	double GetCancelledUniverseSec() const { return CancelledUniverseSec; }

	/**
	 * Per-owner physical events (ignition, SOI crossing, contact). The clock
	 * truncates the step at the earliest pending event and never consumes past
	 * it; each owner updates or removes only its own handle.
	 */
	using FCosmEventHandle = uint64;
	FCosmEventHandle RegisterEvent(double UniverseTimeSec);
	void UpdateEvent(FCosmEventHandle Handle, double UniverseTimeSec);
	void UnregisterEvent(FCosmEventHandle Handle);
	void ClearAllEvents();
	/** Earliest registered event strictly after UniverseTimeSec, or -1. */
	double GetNextEventTime(double UniverseTimeSec) const;

	UFUNCTION(BlueprintCallable, Category = "Cosm")
	void WarpUp();

	UFUNCTION(BlueprintCallable, Category = "Cosm")
	void WarpDown();

	/** Select one of the fixed warp presets (0 = 1x). */
	UFUNCTION(BlueprintCallable, Category = "Cosm")
	void SetWarpIndex(int32 NewIndex);

	/** Set a free time-scale multiplier (0.1x .. 100000x). */
	UFUNCTION(BlueprintCallable, Category = "Cosm")
	void SetWarpRate(double NewRate);

	/** Jump universe time by Seconds (used by the transfer-window planner). */
	UFUNCTION(BlueprintCallable, Category = "Cosm")
	void AddUniverseTime(double Seconds);

	/** True while atmospheric/manual flight forces effective warp to 1x. */
	UFUNCTION(BlueprintPure, Category = "Cosm")
	bool IsWarpLocked() const { return bWarpLocked; }

	/** True when a free multiplier is active instead of a preset index. */
	UFUNCTION(BlueprintPure, Category = "Cosm")
	bool IsUsingCustomWarpRate() const { return bUseCustomRate; }

	/** Call with true whenever focus physics simulation makes warp meaningless. */
	UFUNCTION(BlueprintCallable, Category = "Cosm")
	void SetWarpLocked(bool bLocked);

	static const TArray<double>& GetWarpRates();

	/** Helper for other subsystems: effective delta in universe seconds. */
	double AdvanceAndGetDelta(double RealDeltaTime);

private:
	void ClampWarpIndex();

	FCosmSimulationStep LastStep;
	FCosmSimulationStepAdvanced StepAdvanced;
	int32 WarpIndex = 0;
	bool bWarpLocked = false;
	bool bUseCustomRate = false;
	double CustomWarpRate = 1.0;
	double WarpRateCap = 100000.0;
	double FlightWarpRateCap = 100000.0;

	/** Universe seconds requested by the warp but not yet stepped (carried
	 *  across frames so a slow frame does not lose simulated time). */
	double PendingUniverseSec = 0.0;
	/** Backlog cancelled because the effective rate dropped. */
	double CancelledUniverseSec = 0.0;
	double LastEffectiveRate = 1.0;
	TMap<FCosmEventHandle, double> ScheduledEvents;
	FCosmEventHandle NextEventHandle = 1;

	static TArray<double> WarpRates;
};
