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

/** One guidance mode change / planning update of an ascent task (Phase 3). */
USTRUCT()
struct FCosmAscentModeChange
{
	GENERATED_BODY()

	UPROPERTY() double EpochSec = 0.0;
	UPROPERTY() uint8 Mode = 0;
	UPROPERTY() FString Reason;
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

	// ---- Phase 3 performance / constraint analysis (2026-12-23) ----
	/** Universe time of each constraint/load peak. */
	UPROPERTY() double MaxDynamicPressureTimeSec = 0.0;
	UPROPERTY() double MaxAccelerationTimeSec = 0.0;
	UPROPERTY() double MaxAngleOfAttackDeg = 0.0;
	UPROPERTY() double MaxAngleOfAttackTimeSec = 0.0;
	UPROPERTY() double MaxQAlphaPaDeg = 0.0;
	UPROPERTY() double MaxQAlphaTimeSec = 0.0;

	/**
	 * Scalar loss decomposition, integrated over time while the ascent task runs.
	 * Definitions (documented in Docs/Verification/S21_ASCENT_PERFORMANCE_2026-12-23.md):
	 *  IdealDeltaVMps    = integral(ThrustAccel * Throttle) dt   (ideal thrust acceleration)
	 *  GravityLossMps    = integral(g * sin(gamma)) dt           (opposes the velocity direction)
	 *  DragLossMps       = integral(DragN / mass) dt
	 *  SteeringLossMps   = integral(ThrustAccel * (1 - cos(alpha))) dt
	 * where sin(gamma) = vertical speed / speed and alpha is the angle between
	 * the commanded thrust direction and the velocity (Up is used below 10 m/s).
	 */
	UPROPERTY() double IdealDeltaVMps = 0.0;
	UPROPERTY() double GravityLossMps = 0.0;
	UPROPERTY() double DragLossMps = 0.0;
	UPROPERTY() double SteeringLossMps = 0.0;
	UPROPERTY() double LastLossTimeSec = 0.0;

	/** Flown ascent profile: X = elapsed seconds since StartTimeSec, Y = altitude m / speed m/s. */
	UPROPERTY() TArray<FVector2D> AltitudeProfile;
	UPROPERTY() TArray<FVector2D> SpeedProfile;
	UPROPERTY() double LastProfileSampleSec = -1.0;

	/** Planning/execution mode updates in chronological order (liftoff, turns, cutoff, finish). */
	UPROPERTY() TArray<FCosmAscentModeChange> ModeEvents;

	/** Final orbit at completion (Phase == Orbit), for target-vs-actual error readouts. */
	UPROPERTY() bool bHasFinalOrbit = false;
	UPROPERTY() double FinalPeriapsisAltM = 0.0;
	UPROPERTY() double FinalApoapsisAltM = 0.0;
	UPROPERTY() double FinalEccentricity = 0.0;
	/** Final periapsis altitude minus TargetAltitudeM (signed metres). */
	UPROPERTY() double OrbitAltitudeErrorM = 0.0;

	bool IsRunning() const { return Phase == ECosmAscentPhase::Climb || Phase == ECosmAscentPhase::Insertion; }
};
