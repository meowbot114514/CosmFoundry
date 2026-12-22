#pragma once

#include "CosmTypes.h"
#include "CosmAscentTask.generated.h"

UENUM()
enum class ECosmAscentPhase : uint8 { Climb, Insertion, Orbit, Failed, Cancelled };

/**
 * Internal ascent-planning sub-step. The public Phase stays Climb/Insertion/
 * Orbit for UI and mission scripts; this finer state is what the planner uses
 * to decide the next throttle, attitude and staging command.
 */
UENUM()
enum class ECosmAscentGuidanceMode : uint8
{
	/** Vertical rise: hold radial until the pad and thick air are cleared. */
	Vertical,
	/** MechJeb-style pitch program: gravity turn to horizontal as the air thins. */
	GravityTurn,
	/** Apoapsis target reached: coast to apoapsis with the nose horizontal. */
	Coast,
	/** Burn at apoapsis until periapsis reaches the target parking orbit. */
	Circularize
};

/** Flight-only state. Distance is measured from the launch body, time is universe seconds. */
USTRUCT()
struct FCosmAscentTask
{
	GENERATED_BODY()

	UPROPERTY() FCosmBodyHandle Body;
	UPROPERTY() double PadRadiusM = 0.0;
	UPROPERTY() double StartTimeSec = 0.0;
	UPROPERTY() FVector PlaneNormal = FVector::UpVector;
	UPROPERTY() ECosmAscentPhase Phase = ECosmAscentPhase::Climb;
	UPROPERTY() FString Reason;

	// Internal planner sub-state (persisted with the task and its checkpoints).
	UPROPERTY() ECosmAscentGuidanceMode Mode = ECosmAscentGuidanceMode::Vertical;
	UPROPERTY() double ModeStartTimeSec = 0.0;
	/** Target parking-orbit altitude above the launch body's surface. */
	UPROPERTY() double TargetAltitudeM = 0.0;
	UPROPERTY() double MaxDynamicPressurePa = 0.0;
	UPROPERTY() double MaxAccelerationG = 0.0;
	UPROPERTY() double LastThrottle = 0.0;
	UPROPERTY() double LastTelemetryTimeSec = -1.0e9;

	bool IsRunning() const { return Phase == ECosmAscentPhase::Climb || Phase == ECosmAscentPhase::Insertion; }
};
