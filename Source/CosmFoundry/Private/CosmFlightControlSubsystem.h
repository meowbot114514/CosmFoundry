#pragma once

#include "CosmManeuverNode.h"
#include "CosmTransferPlan.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmFlightControlSubsystem.generated.h"

class AVessel;
struct FCosmSimulationStep;
struct FCosmBodyInfo;

struct FCosmNodeBurnOutcome
{
	TArray<FCosmManeuverNode> FollowUpStages;
	double ProgressMps = 0.0;
	double TargetMps = 0.0;
	double TotalMps = 0.0;
};

/** Plans and execution state belong to a specific vessel, independent of its view pawn. */
struct FCosmVesselFlightState
{
	bool bWarpToTargetActive = false;
	bool bWarpToTransferWindow = false;
	double WarpTargetSec = 0.0;
	int32 WarpIndexBeforeTarget = 0;

	/** True while the vessel is coasting as an analytic point mass in deep space. */
	bool bWarpPointMass = false;
	/** True once the outbound lunar transfer has been injected. */
	bool bMissionMoonEnroute = false;
	/** True once the lunar SOI approach has been aimed at a safe periapsis. */
	bool bMissionMoonApproachReady = false;
	/** True once the return transfer to Foundry-1 has been injected. */
	bool bMissionReturnEnroute = false;
	/** One-shot: engage the mission coast warp after the departure burn. */
	bool bMissionMoonWarpEngaged = false;
	/** One-shot: announce the lunar approach targeting. */
	bool bMissionMoonApproachAnnounced = false;
	/**
	 * Node-only lunar mission state machine:
	 * 0 = idle, 1 = departure node/burn, 2 = transfer coast,
	 * 3 = capture node/burn, 4 = low lunar orbit, 5 = complete.
	 */
	uint8 MoonMissionPhase = 0;
	double MoonMissionPhaseStartSec = 0.0;
	double MoonMissionTargetPeM = 0.0;
	bool bMoonCaptureNodeCreated = false;
	double MoonSoiEntrySec = -1.0;

	// ---- generic target auto transfer ----
	bool bAutoTransferActive = false;
	FCosmBodyHandle AutoTransferTarget;
	/** 0 idle, 1 departure/escape burn, 2 coast/capture, 3 capture burn, 4 next leg. */
	uint8 AutoTransferPhase = 0;
	double AutoTransferPhaseStartSec = 0.0;
	double AutoSoiEntrySec = -1.0;
	double AutoManualRetrySec = -1.0;
	int32 AutoDiagLastSoi = 0;
	bool bAutoCenterNodeDone = false;
	bool bAutoCaptureNodeCreated = false;
	int32 AutoCaptureRaiseCount = 0;
	bool bAutoLegIsEscape = false;
	FString AutoTransferStatus;
	int32 AutoEccFixAttempts = 0;
	/** True when the next circularization is the arrival insertion, not a pre-leg fix. */
	bool bAutoCircularizeForArrival = false;

	TArray<FCosmTransferRouteStep> ActiveRoute;
	int32 ActiveRouteStep = 0;
	bool bRouteLegEnroute = false;
	double RouteLegArrivalTimeSec = 0.0;
	/** After an escape injection, hold at moderate warp until clear of the origin SOI. */
	bool bRouteEscapeHold = false;
	FCosmBodyHandle RouteEscapeBody;
	double RouteEscapeClearM = 0.0;

	int32 TransferTargetCursor = 0;
	FCosmTransferPlan ActiveTransferPlan;
	FCosmManeuverNode ActiveManeuverNode;
	/** Previous NODE+ nodes; the map draws them as dim stage markers. */
	TArray<FCosmManeuverNode> ManeuverNodeChain;
	/** Index into chain+active selected for editing; stage 0 is the next burn. */
	int32 SelectedManeuverStage = 0;

	/** Planning-only base for a chained node: the previous node's result orbit. */
	bool bNodeBaseOverride = false;
	FOrbitalElements NodeBaseOverrideElements;
	FCosmBodyHandle NodeBaseOverrideParent;

	bool bNodeBurnActive = false;
	bool bAutoTransferBurn = false;
	bool bNodeBurnAuto = false;
	bool bNodeBurnForceWarp = false;
	bool bNodeBurnWaiting = false;
	bool bNodeBurnAligning = false;
	bool bNodeBurnIgnitionSet = false;
	bool bNodeBurnManualNotified = false;
	double NodeBurnTargetDv = 0.0;
	double NodeBurnIgnitionTime = 0.0;
	FVector NodeBurnDirection = FVector::ZeroVector;
	FVector NodeBurnStartVel = FVector::ZeroVector;
	/** Stages after the next burn; restored when the finite burn completes. */
	TArray<FCosmManeuverNode> NodeBurnFollowUpStages;
	TOptional<FCosmNodeBurnOutcome> CompletedBurn;
	bool bManualThrottleHintPending = false;
};

UCLASS()
class UCosmFlightControlSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	FCosmVesselFlightState& EditState(AVessel* Vessel);
	const FCosmVesselFlightState& ReadState(AVessel* Vessel) const;
	static const FCosmVesselFlightState& EmptyState();
	static constexpr int32 MaxNodeWarpIndex = 6;
	static bool GetNodeBurnTiming(const AVessel& Vessel, const FCosmManeuverNode& Node, double& OutBurnSec, double& OutLeadSec);
	bool BeginNodeBurn(AVessel& Vessel, const FCosmManeuverNode& Node, bool bAutoThrottle, bool bAutoWarp,
		const TArray<FCosmManeuverNode>& FollowUpStages, double& OutBurnSec, FString& OutError);
	void CancelNodeBurn(AVessel* Vessel, bool bCutThrottle);

	void SetWarpVessel(AVessel* Vessel) { WarpVessel = Vessel; }
	void StartAutoTransfer(AVessel& Vessel, FCosmBodyHandle Target);
	void CancelAutoTransfer(AVessel& Vessel);
	bool DesignLunarDepartureNode(AVessel& Vessel, const FCosmTransferPlan& Plan,
		const FCosmBodyInfo& Moon, double TargetPeM, double& OutPeM);
	bool CreateLunarCaptureNode(AVessel& Vessel, const FCosmBodyInfo& Moon, FString& OutMessage);

private:
	void AdvanceFlight(const FCosmSimulationStep& Step);
	void AdvanceBurn(AVessel& Vessel, FCosmVesselFlightState& State, double NowSec);
	void AdvanceTransfers();
	void ResetBurn(AVessel& Vessel, FCosmVesselFlightState& State, bool bCutThrottle);

	TMap<TWeakObjectPtr<AVessel>, FCosmVesselFlightState> States;
	FCosmVesselFlightState UnboundState;
	TWeakObjectPtr<AVessel> WarpVessel;
};
