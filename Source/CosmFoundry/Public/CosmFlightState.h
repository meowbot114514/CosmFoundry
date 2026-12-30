#pragma once

#include "CosmAscentTask.h"
#include "CosmFlightContracts.h"
#include "CosmManeuverNode.h"
#include "CosmMissionScript.h"
#include "CosmLandingTask.h"
#include "CosmRendezvousTask.h"
#include "CosmTransferPlan.h"
#include "CosmFlightState.generated.h"

USTRUCT()
struct FCosmNodeBurnOutcome
{
	GENERATED_BODY()

	UPROPERTY() TArray<FCosmManeuverNode> FollowUpStages;
	UPROPERTY() double ProgressMps = 0.0;
	UPROPERTY() double TargetMps = 0.0;
	UPROPERTY() double TotalMps = 0.0;
	UPROPERTY() FString Error;
};

/** Plans and execution state belong to a specific vessel, independent of its view pawn. */
USTRUCT()
struct FCosmVesselFlightState
{
	GENERATED_BODY()

	UPROPERTY() bool bWarpToTargetActive = false;
	/** Monotonic version of the planned/guided flight state (>= 1); planners bind candidates and reports to it. */
	uint64 StateVersion = 1;
	void BumpStateVersion() { ++StateVersion; if (StateVersion == 0) { StateVersion = 1; } }
	/** Unified task state machine for the active planning/execution task (goal specification section 8). */
	FCosmTaskStateMachine TaskMachine;
	UPROPERTY() TOptional<FCosmMissionScript> Mission;
	bool HasRunningScript() const { return Mission && Mission->IsRunning(); }
	UPROPERTY() TOptional<FCosmLandingTask> Landing;
	UPROPERTY() TOptional<FCosmAscentTask> Ascent;
	UPROPERTY() TOptional<FCosmRendezvousTask> Rendezvous;
	bool HasGuidanceTask() const
	{
		return (Landing && Landing->IsRunning()) || (Rendezvous && Rendezvous->IsRunning()) || (Ascent && Ascent->IsRunning());
	}
	bool OwnsFlightControls() const
	{
		return HasGuidanceTask() || HasRunningScript() || bNodeBurnActive || bAutoTransferActive || bMissionMoonEnroute || bMissionReturnEnroute;
	}
	UPROPERTY() bool bWarpToTransferWindow = false;
	UPROPERTY(Transient) bool bWarpToMapEvent = false;
	UPROPERTY(Transient) FCosmBodyHandle WarpEventParent;
	UPROPERTY() double WarpTargetSec = 0.0;
	/** Handle of this vessel's registered ignition event (0 = none). */
	uint64 NextEventHandle = 0;
	UPROPERTY() int32 WarpIndexBeforeTarget = 0;

	/** True while the vessel is coasting as an analytic point mass in deep space. */
	UPROPERTY() bool bWarpPointMass = false;
	/** True once the outbound lunar transfer has been injected. */
	UPROPERTY() bool bMissionMoonEnroute = false;
	/** True once the lunar SOI approach has been aimed at a safe periapsis. */
	UPROPERTY() bool bMissionMoonApproachReady = false;
	/** True once the return transfer to Foundry-1 has been injected. */
	UPROPERTY() bool bMissionReturnEnroute = false;
	/** One-shot: engage the mission coast warp after the departure burn. */
	UPROPERTY() bool bMissionMoonWarpEngaged = false;
	/** One-shot: announce the lunar approach targeting. */
	UPROPERTY() bool bMissionMoonApproachAnnounced = false;
	/**
	 * Node-only lunar mission state machine:
	 * 0 = idle, 1 = departure node/burn, 2 = transfer coast,
	 * 3 = capture node/burn, 4 = low lunar orbit, 5 = complete.
	 */
	UPROPERTY() uint8 MoonMissionPhase = 0;
	UPROPERTY() double MoonMissionPhaseStartSec = 0.0;
	UPROPERTY() double MoonMissionTargetPeM = 0.0;
	UPROPERTY() bool bMoonCaptureNodeCreated = false;
	UPROPERTY() double MoonSoiEntrySec = -1.0;

	// ---- generic target auto transfer ----
	UPROPERTY() bool bAutoTransferActive = false;
	UPROPERTY() FCosmBodyHandle AutoTransferTarget;
	/** 0 idle, 1 departure/escape burn, 2 coast/capture, 3 capture burn, 4 next leg. */
	UPROPERTY() uint8 AutoTransferPhase = 0;
	UPROPERTY() double AutoTransferPhaseStartSec = 0.0;
	UPROPERTY() double AutoSoiEntrySec = -1.0;
	UPROPERTY() double AutoManualRetrySec = -1.0;
	int32 AutoDiagLastSoi = 0;
	UPROPERTY() bool bAutoCenterNodeDone = false;
	UPROPERTY() bool bAutoCaptureNodeCreated = false;
	UPROPERTY() int32 AutoCaptureRaiseCount = 0;
	/** Centre-burn re-designs taken because the coast missed the target SOI. */
	UPROPERTY() int32 AutoMccAttempts = 0;
	UPROPERTY() bool bAutoLegIsEscape = false;
	UPROPERTY() FString AutoTransferStatus;
	UPROPERTY() int32 AutoEccFixAttempts = 0;
	/** True when the next circularization is the arrival insertion, not a pre-leg fix. */
	UPROPERTY() bool bAutoCircularizeForArrival = false;
	/**
	 * Planner-selected first leg. When set, the automatic executor flies the
	 * selected departure/arrival window on leg 0 instead of running its own
	 * free scan. Later legs are still re-planned when the leg is reached.
	 */
	UPROPERTY() bool bAutoUseSelectedCandidate = false;
	UPROPERTY() FString AutoSelectedCandidateKey;
	UPROPERTY() FCosmTransferPlan AutoSelectedFirstLegPlan;
	UPROPERTY() bool bAutoSelectedLongWay = false;
	/** Planner capture profile of the final route leg: 0 ellipse capture + circularize, 1 direct circular, 2 ellipse only. */
	UPROPERTY() uint8 AutoSelectedCaptureMode = 0;
	/** Planned arrival orbit of the selected planner candidate (runtime only, for plan-vs-actual deviations). */
	double AutoSelectedPlannedArrivalPeM = 0.0;
	double AutoSelectedPlannedArrivalApM = 0.0;
	double AutoSelectedPlannedArrivalE = 0.0;

	/** Latest plan-vs-actual execution report (runtime only; Phase 6). */
	FCosmExecutionReport ExecutionReport;
	bool bHasExecutionReport = false;

	UPROPERTY() TArray<FCosmTransferRouteStep> ActiveRoute;
	UPROPERTY() int32 ActiveRouteStep = 0;
	UPROPERTY() bool bRouteLegEnroute = false;
	UPROPERTY() double RouteLegArrivalTimeSec = 0.0;
	/** After an escape injection, hold at moderate warp until clear of the origin SOI. */
	UPROPERTY() bool bRouteEscapeHold = false;
	UPROPERTY() FCosmBodyHandle RouteEscapeBody;
	UPROPERTY() double RouteEscapeClearM = 0.0;

	UPROPERTY() int32 TransferTargetCursor = 0;
	UPROPERTY() FCosmTransferPlan ActiveTransferPlan;
	UPROPERTY() FCosmManeuverNode ActiveManeuverNode;
	/** Previous NODE+ nodes; the map draws them as dim stage markers. */
	UPROPERTY() TArray<FCosmManeuverNode> ManeuverNodeChain;
	/** Index into chain+active selected for editing; stage 0 is the next burn. */
	UPROPERTY() int32 SelectedManeuverStage = 0;

	/** Planning-only base for a chained node: the previous node's result orbit. */
	UPROPERTY() bool bNodeBaseOverride = false;
	UPROPERTY() FOrbitalElements NodeBaseOverrideElements;
	UPROPERTY() FCosmBodyHandle NodeBaseOverrideParent;

	UPROPERTY() bool bNodeBurnActive = false;
	UPROPERTY() bool bAutoTransferBurn = false;
	UPROPERTY() bool bNodeBurnAuto = false;
	UPROPERTY() bool bNodeBurnForceWarp = false;
	UPROPERTY() bool bNodeBurnWaiting = false;
	UPROPERTY() bool bNodeBurnAligning = false;
	UPROPERTY() bool bNodeBurnIgnitionSet = false;
	UPROPERTY() bool bNodeBurnManualNotified = false;
	UPROPERTY() double NodeBurnTargetDv = 0.0;
	UPROPERTY() double NodeBurnIgnitionTime = 0.0;
	UPROPERTY() FVector NodeBurnDirection = FVector::ZeroVector;
	UPROPERTY() FVector NodeBurnStartVel = FVector::ZeroVector;
	/** Auto-burn final-frame throttle feathering: progress seen last frame and its epoch. */
	UPROPERTY() double NodeBurnFeatherProgressMps = 0.0;
	UPROPERTY() double NodeBurnFeatherLastSec = 0.0;
	UPROPERTY() bool bNodeBurnFeatherReady = false;
	/** Player maneuvers measure thrust-delivered delta-v. Legacy patched-conic transfers use inertial velocity change. */
	UPROPERTY() TOptional<FVector> NodeBurnEngineBaselineMps;
	/** Stages after the next burn; restored when the finite burn completes. */
	UPROPERTY() TArray<FCosmManeuverNode> NodeBurnFollowUpStages;
	UPROPERTY() TOptional<FCosmNodeBurnOutcome> CompletedBurn;
	UPROPERTY() bool bManualThrottleHintPending = false;
};
