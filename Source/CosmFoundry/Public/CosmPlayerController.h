#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "CosmManeuverNode.h"
#include "CosmTransferPlan.h"
#include "CosmVesselTypes.h"
#include "CosmPlayerController.generated.h"

class ACosm3DMapPawn;
class ACosmSurveyPawn;
class ACosmPlanetActor;
class ACosmLocalMapActor;
class ACosmSurfaceCharacter;
class ACosmSurfaceRocket;
class AVessel;
class ACosmVabPawn;
class UCosmVabSubsystem;
class SCosmArchWindow;
class ADirectionalLight;
struct FCosmLandingSite;
class SWidget;
class FReply;

/**
 * Thin input orchestrator. All key mappings are registered programmatically
 * at BeginPlay (content-free framework); swap to Enhanced Input assets in
 * the content phase.
 *
 * Also owns the map-mode transition: on M it stores the current pawn, spawns
 * / possesses ACosm3DMapPawn, shows the OS cursor, and routes mouse drag /
 * wheel / click to the map. Closing restores the previous pawn and view.
 */
/** KSP-style camera modes for the possessed vessel. */
enum class ECosmCameraViewMode : uint8
{
	Auto,
	Free,
	Orbital,
	Chase
};

UCLASS()
class COSMFOUNDRY_API ACosmPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ACosmPlayerController();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	ACosm3DMapPawn* GetMapPawn() const { return MapPawn.Get(); }
	bool IsMapMode() const { return bMapMode; }
	bool IsSurfaceWorld() const { return bSurfaceWorld; }
	/** True while the dedicated VAB editor owns the camera and input. */
	bool IsVabMode() const { return bVabMode; }
	void SetVabMode(bool bEnable);
	/** Selected drag button for both flight look and the system map. */
	bool IsLeftMouseLook() const { return bUseLeftMouseLook; }
	/** Exponentially smoothed frame rate for the on-screen / map readout. */
	double GetSmoothedFps() const { return SmoothedFps; }
	double GetOnePercentLowFps() const { return OnePercentLowFps; }
	double GetPointOnePercentLowFps() const { return PointOnePercentLowFps; }

	/** Current navigation target selected in the orbit map. */
	void SetNavigationTarget(const FCosmBodyHandle& Handle)
	{
		if (bAutoTransferActive && Handle != AutoTransferTarget)
		{
			DisableAutoTransfer();
		}
		NavigationVesselTarget.Reset();
		NavigationTarget = Handle;
	}
	FCosmBodyHandle GetNavigationTarget() const { return NavigationTarget; }

	/** Target another vessel (docking approach / SAS target). */
	void SetNavigationVesselTarget(AVessel* Vessel)
	{
		NavigationTarget = FCosmBodyHandle();
		NavigationVesselTarget = Vessel;
	}
	AVessel* GetNavigationVesselTarget() const
	{
		return NavigationVesselTarget.Get();
	}
	void ClearNavigationTarget()
	{
		NavigationTarget = FCosmBodyHandle();
		NavigationVesselTarget.Reset();
	}

	/** True while the console or another Slate text box owns keyboard focus. */
	bool IsSlateTextInputFocused() const;

	/** Developer aid: aim the view at the procedural galaxy core. */
	UFUNCTION(Exec)
	void CosmAimGalaxy();

	/** Developer aid: set the fixed EV100 exposure for all Cosm worlds. */
	UFUNCTION(Exec)
	void CosmExposureLock(float EV);

	/** Developer aid: dump the complete part catalog to the log. */
	UFUNCTION(Exec)
	void CosmParts();

	/** Developer aid: dump jettisoned debris transforms and visibility. */
	UFUNCTION(Exec)
	void CosmDebrisInfo();

	/** Developer aid: open/close the dedicated VAB editor. */
	UFUNCTION(Exec)
	void CosmVabEditor();

	/** Developer aid: toggle the VAB free camera (exterior diagnostics). */
	UFUNCTION(Exec)
	void CosmVabFreeCam();

	/** Developer aid: dump VAB hangar/pad/vessel/camera transforms. */
	UFUNCTION(Exec)
	void CosmVabInfo();

	/** Demo flow: return the view to the parked base craft (craft keeps flying). */
	UFUNCTION(Exec)
	void CosmReturnToBase();

	/** Dev/QA: toggle a fixed wide shot of Equator Base and the hangar. */
	UFUNCTION(Exec)
	void CosmDemoOverview();

	/** Aim the anchored surface/orbital camera at a world-space point. */
	void AimAnchoredCameraAt(const FVector& TargetWorld);
	FString GetDemoObjective() const;
	int32 GetDemoStage() const { return DemoStage; }
	bool IsDemoBaseMode() const { return bDemoBaseMode; }
	/** Called by the VAB subsystem after LAUNCH spawns the new vessel. */
	void OnDemoVabLaunched(AVessel* NewVessel);

	/** Developer aid: select a time-warp preset (0 = 1x ... 8 = 100000x). */
	UFUNCTION(Exec)
	void CosmWarp(int32 Index);

	/** Developer aid: log the current vessel's warp band and cap. */
	UFUNCTION(Exec)
	void CosmWarpInfo();

	/** Dev console helpers (also used by the headless transition smoke test). */
	UFUNCTION(Exec)
	void CosmLand();

	UFUNCTION(Exec)
	void CosmOrbit();

	/** Dev: possess the nearest vessel (same as V). */
	UFUNCTION(Exec)
	void CosmVessel();

	/** Dev: circularize the possessed vessel at its current radius. */
	UFUNCTION(Exec)
	void CosmCircularize();

	/** Dev: place the possessed vessel in a circular orbit at N km. */
	UFUNCTION(Exec)
	void CosmSetOrbit(float AltitudeKm);

	/** Recovery: put the possessed vessel back in a low circular orbit around Foundry-1. */
	UFUNCTION(Exec)
	void CosmHomeOrbit();

	/** Dev/QA: place the possessed vessel in a circular orbit around a named body.
	 *  This is a rendering/streaming probe, not an auto-transfer path. */
	UFUNCTION(Exec)
	void CosmOrbitBody(const FString& BodyName, float AltitudeKm);

	/** Save/load the current universe state. */
	UFUNCTION(Exec)
	void CosmSaveSlot(const FString& SlotName);

	UFUNCTION(Exec)
	void CosmLoadSlot(const FString& SlotName);

	UFUNCTION(Exec)
	void CosmQuickSave();

	UFUNCTION(Exec)
	void CosmQuickLoad();

	UFUNCTION(Exec)
	void CosmSaveList();

	/** QA: possess the next independent vessel (sorted by name). */
	UFUNCTION(Exec)
	void CosmNextVessel();

	/** Dev/QA: force the focused planet's PQS to one LOD level (Level < 0
	 *  restores dynamic LOD). */
	UFUNCTION(Exec)
	void CosmFixedLOD(int32 Level);

	/** Dev/QA: -CosmPlanetTour cycles bodies and performs orbit + 2 km drop
	 *  probes for multi-planet PQS/shell rendering. */
	void RunPlanetTourStep();

	/** Dev: release the current stage of the possessed vessel. */
	UFUNCTION(Exec)
	void CosmStage();

	/** Dev: zero-velocity drop at N km above the current sub-point. */
	UFUNCTION(Exec)
	void CosmDrop(float AltitudeKm);

	/** Dev: board/exits the nearest surface rocket. */
	UFUNCTION(Exec)
	void CosmRocket();

	/** Dev: full throttle on the possessed surface rocket. */
	UFUNCTION(Exec)
	void CosmLaunch();

	/** Dev: place the possessed surface rocket at N km AGL. */
	UFUNCTION(Exec)
	void CosmRocketAlt(float AltitudeKm);

	/** Dev: force the atmosphere-entry handoff from the possessed space vessel. */
	UFUNCTION(Exec)
	void CosmEntry();

	/** Surface-only: toggle EVA <-> atmospheric survey aircraft (LOD test). */
	UFUNCTION(Exec)
	void CosmFlyer();

	/** Dev streaming probes: teleport horizontally to force chunk turnover. */
	UFUNCTION(Exec)
	void CosmTravel1km();

	UFUNCTION(Exec)
	void CosmTravel10km();

	/** Raise the current surface pawn by 500 m (high-altitude LOD view). */
	UFUNCTION(Exec)
	void CosmFlyerHigh();

	/** Set the surface aircraft to N km above ground (dev LOD test). */
	UFUNCTION(Exec)
	void CosmFlyerAlt(float AltitudeKm);
	UFUNCTION(Exec)
	void CosmInfiniteFuel();

	/** Custom time-scale multiplier (0.1 .. 10000). */
	UFUNCTION(Exec)
	void CosmTimeScale(float Rate);

	/** Quick VAB presets for console testing: stages, boosters, tank scale. */
	UFUNCTION(Exec)
	void CosmVab(int32 Stages, int32 Boosters, int32 TankScale);

	UFUNCTION(Exec)
	void CosmLoadModCraft(const FString& DefinitionId);

	UFUNCTION(Exec)
	void CosmPlaceBuilding(const FString& DefinitionId);

	/** Dev: kick the possessed vessel onto a clearly hyperbolic trajectory. */
	UFUNCTION(Exec)
	void CosmEscape();

	/** Dev: place the vessel at N km with 90% circular horizontal velocity. */
	UFUNCTION(Exec)
	void CosmReentryTest(float AltitudeKm);

	/** Cycle the next Hohmann transfer target and rebuild the plan. */
	UFUNCTION(Exec)
	void CosmTransfer();

	/** Jump universe time to the computed transfer window. */
	UFUNCTION(Exec)
	void CosmTransferWarp();

	/** Warp to the active maneuver node, slowing down by node time and safety
	 *  altitude; stops at the node. */
	UFUNCTION(Exec)
	void CosmWarpNode();

	void WarpToManeuverNode();
	void CancelWarpToNode(bool bRestoreWarp);

	/** Execute the planned local moon transfer (instantaneous assisted burn). */
	UFUNCTION(Exec)
	void CosmTransferExecute();

	UFUNCTION(Exec)
	void CosmTransferClear();

	/** Create/recompute a KSP-style maneuver node on the current orbit. */
	UFUNCTION(Exec)
	void CosmNode();

	UFUNCTION(Exec)
	void CosmNodeClear();

	/** Exec: adjust node (prograde/normal/radial) by N m/s. */
	UFUNCTION(Exec)
	void CosmNodeAdjust(int32 Axis, float DeltaMps);

	UFUNCTION(Exec)
	void CosmNodeExecute();

	/** Exec: auto-burn the selected stage (per-node AUTO BURN). */
	UFUNCTION(Exec)
	void CosmNodeAutoBurn();

	/** Exec: possess the nearest vessel (test harness aid). */
	UFUNCTION(Exec)
	void CosmPossessVessel();

	/** Runtime architecture debugger (F10). */
	UFUNCTION(Exec)
	void CosmArch();

	UFUNCTION(Exec)
	void CosmArchOn();

	UFUNCTION(Exec)
	void CosmArchOff();

	UFUNCTION(Exec)
	void CosmArchClear();

	UFUNCTION(Exec)
	void CosmArchFreeze();

	UFUNCTION(Exec)
	void CosmArchDump();

	UFUNCTION(Exec)
	void CosmArchTab(int32 Index);

	UFUNCTION(Exec)
	void CosmArchFocus();

	/** Headless smoke: possess the demo vessel, start the node-only auto
	 *  transfer to a nearby moon, verify the state machine started, then abort. */
	UFUNCTION(Exec)
	void CosmAutoTransferSmoke();

	/** Live-tune mouse look (degrees per pixel, default 0.65). */
	UFUNCTION(Exec)
	void CosmLookSensitivity(float Value);

	/** 1 = inverted Y (default), 0 = standard mouse Y. */
	UFUNCTION(Exec)
	void CosmLookInvert(int32 bInvert);

	/** Dev: force SAS mode (0 off .. 11 anti-target). */
	UFUNCTION(Exec)
	void CosmSas(int32 Mode);

	/** Dev: toggle the near-body time-warp altitude safety (0 off, 1 on). */
	UFUNCTION(Exec)
	void CosmWarpSafety(int32 bEnable);

	/** Dev/UI: choose left-button (1) or right-button (0) drag look. */
	UFUNCTION(Exec)
	void CosmLookButton(int32 bLeft);

	void OnToggleLookButton();
	FString GetLookButtonSummary() const;

	/** In-game mission flow helpers (also exposed as F5-F7). */
	void MissionMoonTransfer();
	void MissionCaptureCurrent();
	void MissionReturnHome();

	/** Toggle the node-only automatic transfer to the current navigation target. */
	UFUNCTION(Exec)
	void CosmAutoTransfer();

	/** Add a follow-on maneuver node on the predicted result orbit of the active node. */
	UFUNCTION(Exec)
	void CosmAddNextNode();

	void StartAutoTransferTo(const FCosmBodyHandle& Target);
	void DisableAutoTransfer();
	bool IsAutoTransferActive() const { return bAutoTransferActive; }
	FString GetAutoTransferStatus() const;

	/** In-game UI helpers: 0 opens the control panel, 4 circularizes. */
	void OnToggleControlPanel();
	void MissionCircularize();
	/** In-game full-throttle helper for surface rockets and vessels (key 5). */
	void MissionFullThrottle();

	/** Per-tick mission guidance: SOI monitoring and transfer coast warp. */
	void UpdateMissionFlow(float DeltaSeconds);

	/** Generic target-driven multi-leg auto transfer state machine. */
	void UpdateAutoTransfer(float DeltaSeconds);
	bool StartAutoLeg();
	bool CreateEscapeNode(
		const FCosmTransferPlan& Plan,
		FString& OutMessage);
	void AdvanceAutoLeg();
	bool StartAutoCircularize();
	bool BuildAndStartAutoRoute();
	bool StartAutoMidCourse();
	void ExecuteAutoNode();
	bool AdoptNodeResultAsBase();

	/**
	 * Node-only lunar mission: tune the departure node so the transfer arrives
	 * at a target lunar periapsis, then let the normal node burn + rails warp
	 * carry the vessel into the moon SOI. No direct state writes.
	 */
	bool DesignLunarDepartureNode(
		const FCosmTransferPlan& Plan,
		const FCosmBodyInfo& Moon,
		double TargetPeM,
		double& OutPeM);

	/** Build a retrograde periapsis node that circularizes inside the moon SOI. */
	bool CreateLunarCaptureNode(
		const FCosmBodyInfo& Moon,
		FString& OutMessage);

	/**
	 * If the actual arrival conic impacts the target, add a tangential burn at
	 * the current position that raises its periapsis to the parking radius.
	 * Returns true when such a node was created and executed.
	 */
	bool TryRaiseCapturePeriapsis(const FCosmBodyInfo& Moon);

	/**
	 * Lambert departure from the current parking orbit to a moon/sibling in
	 * the same SOI. Replaces the phase-window Hohmann guess when the target
	 * SOI is small (Vesper) or the origin parking phase is unfavourable.
	 */
	bool DesignLocalLambertNode(
		const FCosmBodyInfo& Center,
		const FCosmBodyInfo& Target,
		double& OutDepSec,
		double& OutArrSec,
		double& OutPeM,
		FString& OutMessage);

	/** Build the Foundry-1 periapsis capture node from the current conic. */
	bool MissionCreateEarthCaptureNode();

	/** Plan a patched-conic route from the current SOI to an arbitrary body. */
	void PlanTransferToBody(const FCosmBodyHandle& Target);
	FString GetRouteSummary() const;

	/** Body the active route/navigation selection wants us to reach. */
	FCosmBodyHandle GetActiveNavigationTarget() const;

	/** Flight HUD: "SOI: Foundry-1   TARGET: Dustmoon". */
	FString GetSoiTargetSummary() const;

	bool GetActiveTransferPlan(FCosmTransferPlan& OutPlan) const
	{
		OutPlan = ActiveTransferPlan;
		return ActiveTransferPlan.bValid;
	}

	bool GetActiveManeuverNode(FCosmManeuverNode& OutNode) const
	{
		OutNode = ActiveManeuverNode;
		return ActiveManeuverNode.bValid;
	}

	/** Previous NODE+ steps followed by the active node (multi-stage chain). */
	void GetManeuverNodeChain(TArray<FCosmManeuverNode>& OutNodes) const
	{
		OutNodes = ManeuverNodeChain;
		if (ActiveManeuverNode.bValid)
		{
			OutNodes.Add(ActiveManeuverNode);
		}
	}

	int32 GetManeuverStageCount() const
	{
		return ManeuverNodeChain.Num()
			+ (ActiveManeuverNode.bValid ? 1 : 0);
	}
	int32 GetSelectedManeuverStage() const
	{
		return SelectedManeuverStage;
	}
	void CycleManeuverStage(int32 Direction);
	bool GetSelectedManeuverNode(FCosmManeuverNode& OutNode) const;
	/** Stage 0 is the next burn in the chain. */
	bool GetNextManeuverNode(FCosmManeuverNode& OutNode) const;

	FString GetVabSummary() const;
	FString GetTransferSummary() const;
	FString GetManeuverSummary() const;

protected:
	void RegisterDefaultMappings();

	void OnTimeWarpUp();
	void OnTimeWarpDown();

	AVessel* GetMapVessel() const;
	void ApplyMapVesselInputs();
	void OnMapVesselThrottleAxis(float Value);
	void OnMapVesselPitchAxis(float Value);
	void OnMapVesselYawAxis(float Value);
	void OnMapVesselRollAxis(float Value);
	void OnMapVesselCutThrottle();
	void OnMapVesselStage();
	void OnMapVesselToggleManual();
	void OnMapVesselToggleSas();
	void OnMapVesselCycleSas();

	void UpdateWarpSafety(float DeltaSeconds);
	double ComputeSafetyWarpCap(const AVessel& Vessel) const;

	/** Only the nearest planet may stream detailed PQS; all others use the
	 *  baked whole-planet shell. Hysteresis prevents moon/planet flip-flop. */
	void UpdatePlanetLODArbiter();
	TWeakObjectPtr<ACosmPlanetActor> ArbiterDetailedPlanet;
	double PlanetArbiterNextTime = -1000.0;
	bool bWarpToNodeActive = false;
	double WarpToNodeTargetSec = 0.0;
	int32 WarpIndexBeforeNode = 0;
	/** AUTO BURN may warp to the node; off by default (explicit WARP only). */
	bool bNodeAutoWarp = false;
	double CurrentSafetyWarpCap = 100000.0;
	/** Temporarily switched off for high-warp near-body testing. */
	bool bWarpNearBodySafety = true;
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
	float MapVesselThrottleAxis = 0.0f;
	float MapVesselPitchAxis = 0.0f;
	float MapVesselYawAxis = 0.0f;
	float MapVesselRollAxis = 0.0f;
	void OnFlySpeedUp();
	void OnFlySpeedDown();
	void OnToggleBuildMode();
	void OnConfirmPlacement();
	void OnCancelPlacement();
	void EnterVab();
	void ExitVab(bool bApply);
	void OnPossessNearestVessel();
	void OnReturnToSurveyPawn();
	/** Resolve a map LMB click after a drag has been ruled out. */
	void HandleMapClickAtCursor();
	void OnDebugHyperbola();
	void OnDebugTransfer();
	void OnDebugTimeScale();
	void OnDebugTransferWarp();
	void OnDebugTransferExecute();
	void OnDebugReentry();
	void OnDebugNode();
	void OnDebugNodeNext();
	void OnDebugNodeStagePrev();
	void OnDebugNodeStageNext();
	void OnDebugNodeExecute();
	void OnDebugNodeProgradePlus();
	void OnDebugNodeProgradeMinus();
	void OnDebugNodeNormalPlus();
	void OnDebugNodeNormalMinus();
	void OnDebugNodeTimePlus();
	void OnDebugNodeTimeMinus();
	void OnDebugPqsTest();
	void OnDebugDropLanding();

	// ---- VAB ----
	void ApplyVabToControlledCraft();
	void RebuildVabPreview();
	void ResetVabConfig();

	// ---- runtime architecture debugger ----
	void CreateArchWindow();
	void RemoveArchWindow();
	void SetArchWindowVisible(bool bVisible);
	void ToggleArchWindow();
	void OnToggleArchWindow();
	void ApplyArchInputMode();
	bool IsArchWindowPointerOver() const;
	void WriteArchitectureDump() const;
	TSharedPtr<SCosmArchWindow> ArchWindow;
	double LastArchInputModeSec = -1.0;
	bool bArchInputModeActive = false;

	// ---- transfer planner ----
	void PlanNextTransfer(int32 Direction);
	bool BuildTransferPlan(FCosmBodyHandle TargetHandle, FCosmTransferPlan& OutPlan) const;
	bool BuildTransferRoute(
		FCosmBodyHandle TargetHandle,
		TArray<FCosmTransferRouteStep>& OutRoute) const;
	bool BuildEscapeTransferPlan(
		const FCosmTransferRouteStep& Step,
		FCosmTransferPlan& OutPlan) const;
	bool BuildRouteLegPlan(
		const FCosmTransferRouteStep& Step,
		FCosmTransferPlan& OutPlan) const;
	bool CaptureRouteTarget(const FCosmBodyHandle& TargetHandle, FString& OutMessage);
	bool CaptureRouteParent(const FCosmTransferPlan& Plan, FString& OutMessage);
	void UpdateTransferRoute(float DeltaSeconds);
	void WarpToTransferWindow();
	void ExecuteTransfer();
	FCosmBodyHandle FindTransferTarget(int32 Cursor) const;

	TArray<FCosmTransferRouteStep> ActiveRoute;
	int32 ActiveRouteStep = 0;
	bool bRouteLegEnroute = false;
	double RouteLegArrivalTimeSec = 0.0;
	/** After an escape injection, hold at moderate warp until clear of the origin SOI. */
	bool bRouteEscapeHold = false;
	FCosmBodyHandle RouteEscapeBody;
	double RouteEscapeClearM = 0.0;

	// ---- maneuver node ----
	bool RebuildManeuverNode(double NodeTimeSec);
	bool BuildManeuverNodeFromBase(
		FCosmManeuverNode& Node,
		const FOrbitalElements& BaseElements,
		FCosmBodyHandle ParentBody,
		double NodeTimeSec);
	bool RebuildManeuverChain(int32 FromStage);
	void SetManeuverStages(const TArray<FCosmManeuverNode>& Stages);
	FCosmManeuverNode* GetManeuverStagePtr(int32 Index);
	const FCosmManeuverNode* GetManeuverStagePtr(int32 Index) const;
	void ClampSelectedManeuverStage();
	void CreateManeuverNode();
	void MoveManeuverNode(double FractionOfPeriod);
	void AdjustManeuverNode(int32 Axis, double DeltaMps);
	void ExecuteManeuverNode();
	void ClearManeuverNode();

	/** Guided continuous burn: warp/align to the node, then auto or manual
	 *  throttle until the planned dV is consumed. */
	void StartNodeBurn(bool bAutoThrottle);
	/** Shared finite-burn path for manual and automatic nodes. Never writes
	 *  the vessel state or jumps the universe time to the node; only the
	 *  normal warp + throttle executor is used. */
	void StartNodeBurnNode(
		const FCosmManeuverNode& Node,
		bool bAutoThrottle,
		bool bForceAutoWarp,
		const TArray<FCosmManeuverNode>& FollowUpStages);
	void StopNodeBurn(bool bCutThrottle);
	void UpdateNodeBurn(float DeltaSeconds);
	bool GetNodeBurnTiming(double& OutBurnSec, double& OutLeadSec) const;
	bool GetNodeBurnTimingFor(
		const FCosmManeuverNode& Node,
		double& OutBurnSec, double& OutLeadSec) const;

	/** Space layer: enter the separate surface world if in near orbit. */
	void OnLandOnSurface();
	void OnEnterSurfaceEva();

	/** Shared-world EVA: spawn/possess the on-foot character in the current
	 *  space world instead of loading the legacy surface level. */
	bool EnterEvaAtSite(
		const FCosmLandingSite& Site,
		ACosmPlanetActor* Planet,
		const struct FCosmBodyInfo& Info,
		AVessel* Vessel);
	void ExitEvaInWorld();
	void UpdateEvaInSpaceWorld(float DeltaSeconds);
	void UpdateEvaControlRotation();
	bool EnsureEvaSurfaceMap(
		const FCosmLandingSite& Site,
		ACosmPlanetActor* Planet,
		const struct FCosmBodyInfo& Info);

	/** Surface layer: discard the local map world and restore near orbit. */
	void OnReturnToSpace();
	void ReturnToSpace();

	void OnToggleOrbitMap();
	void OnMapCycleFocus();
	void OnMapRefit();
	void OnMapZoom(float Value);

	/** Second-click confirmation menu for a body picked in the map. */
	void OpenMapBodyMenu(const FCosmBodyHandle& Body, const FVector2D& ScreenPos);
	void CloseMapBodyMenu();

	/** Context menu for a vessel marker (switch control / set target / cancel). */
	void OpenMapVesselMenu(AVessel* Vessel, const FVector2D& ScreenPos);
	void CloseMapVesselMenu();
	void SwitchToVesselFromMap(AVessel* Vessel);

	/** KSP-style bottom flight HUD: navball, SAS buttons, maneuver controls. */
	void CreateFlightHud();
	void RemoveFlightHud();
	void RefreshFlightHudVisibility();
	FString GetActiveNodeDeltaSummary() const;
	void RotateMap(float YawDeltaDeg, float PitchDeltaDeg);

	void OpenMapMode();
	void CloseMapMode();
	void UpdateMapDrag();

	/** Build a landing record for any planet-local direction (used by L and by
	 *  the seamless vessel descent map spawner). */
	bool MakeLandingSiteForDirection(
		ACosmPlanetActor* PlanetActor,
		const FVector& LandingDir,
		FCosmLandingSite& OutSite) const;

	/** Spawn/stream the high-detail local patch while a vessel is in the lower
	 *  atmosphere, and clamp it to the patch's ground. This is the seamless
	 *  launch/landing path; L still opens the separate EVA tile world. */
	void UpdateSeamlessSurfaceMap(float DeltaSeconds);
	void RefreshCameraMode(const class AVessel& Vessel, const struct FCosmBodyInfo& Info, double AltitudeM);
	void ApplyCameraInputMode();
	void CycleCameraViewMode();
	void UpdateAnchoredCamera(float DeltaSeconds);

	bool bEnableSeamlessSurfacePatch = true;

	/** Board the nearest surface rocket or exit the current one. */
	void OnBoardRocket();

	/** Surface world: hold LMB to capture the mouse and rotate the spring-arm camera. */
	void OnSurfaceLookPressed();
	void OnSurfaceLookReleased();
	bool bSurfaceLookActive = false;

	/** Mouse look: free in space; on the surface only while RMB-look is held. */
	void OnTurnInput(float Value);
	void OnLookUpInput(float Value);

	/** 100 km space->surface handoff (armed after climbing above 120 km). */
	void UpdateAtmosphericEntry(float DeltaSeconds);
	void IssueEntryHandoff();

	/** Draw the known ground site + its global cube-sphere tile from orbit. */
	void DrawSurfaceSiteMarker();

	bool bEntryHandoffArmed = false;
	bool bEntryHandoffIssued = false;
	bool bPendingBoardRocket = false;

	/** Two-step L guard: do not silently land on a body that is not the
	 *  active route/navigation target. */
	bool bLandConfirmPending = false;
	double LandConfirmDeadline = 0.0;
	FString LandConfirmBodyName;
	FString LandConfirmTargetName;

	FCosmVabConfig VabConfig;
	FCosmVesselStats VabPreviewStats;
	bool bVabConfigDirty = true;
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
	bool bNodeBurnAuto = false;
	bool bNodeBurnForceWarp = false;
	bool bNodeBurnWaiting = false;
	bool bNodeBurnAligning = false;
	bool bNodeBurnBurning = false;
	bool bNodeBurnIgnitionSet = false;
	bool bNodeBurnManualNotified = false;
	double NodeBurnTargetDv = 0.0;
	double NodeBurnProgressDv = 0.0;
	double NodeBurnDurationSec = 0.0;
	double NodeBurnLeadSec = 0.0;
	double NodeBurnIgnitionTime = 0.0;
	FVector NodeBurnDirection = FVector::ZeroVector;
	FVector NodeBurnStartVel = FVector::ZeroVector;
	TWeakObjectPtr<AVessel> NodeBurnVessel;
	/** Stages after the next burn; restored when the finite burn completes. */
	TArray<FCosmManeuverNode> NodeBurnFollowUpStages;

	/** Selected map target for Target/AntiTarget SAS. */
	FCosmBodyHandle NavigationTarget;
	TWeakObjectPtr<AVessel> NavigationVesselTarget;

	// TEMP: one context-sensitive on-screen launch/stage/retro button. Remove
	// this block + the Slate setup in BeginPlay/cpp when the control experiment
	// is no longer needed.
	void CreateVirtualLaunchButton();
	void RemoveVirtualLaunchButton();
	FReply OnVirtualLaunchClicked();
	FText GetVirtualLaunchLabel() const;
	bool ShouldShowVirtualLaunchButton() const;

	// TEMP: full clickable control panel (all operations, mouse/touch).
	void CreateVirtualControlPanel();
	void RemoveVirtualControlPanel();
	void SetVirtualControlPanelOpen(bool bOpen);
	void ClearVirtualInputs();
	void ApplyVirtualInputs();

	bool bVirtualLaunchCreated = false;
	bool bPendingVirtualLaunch = false;
	TSharedPtr<SWidget> VirtualLaunchWidget;

	bool bVirtualControlPanelCreated = false;
	bool bVirtualControlPanelOpen = false;
	TSharedPtr<SWidget> VirtualControlPanel;
	TSharedPtr<SWidget> VirtualControlPanelToggle;

	FVector2D VirtualMoveInput = FVector2D::ZeroVector;
	FVector2D VirtualLookInput = FVector2D::ZeroVector;
	FVector2D VirtualAttitudeInput = FVector2D::ZeroVector;
	float VirtualYawInput = 0.0f;
	float VirtualThrottleAxis = 0.0f;
	float VirtualVerticalInput = 0.0f;

	TWeakObjectPtr<ACosmLocalMapActor> SeamlessSurfaceMap;
	TWeakObjectPtr<ACosmPlanetActor> SeamlessSurfacePlanet;
	double SeamlessMapLogTime = -1000.0;
	bool bSeamlessLanded = false;
	/** The prewarmed local tile has replaced PQS visuals. False while the tile
	 *  streams hidden above the handoff altitude. */
	bool bLocalTileActive = false;
	bool bPqsEntryActive = false;
	bool bPendingDropLanding = false;
	double PendingDropLandingTime = 0.0;
	/** QA: hold the vessel at this altitude above terrain (km); 0 = off. */
	float CosmHoldAltitudeKm = 0.0f;
	/** QA: start the anchored camera looking almost straight down. */
	bool bCosmLookDown = false;
	double LastTouchdownLogTime = -1000.0;
	FVector SeamlessTouchdownDir = FVector(0.0, 0.0, 1.0);
	double SeamlessTouchdownRadiusM = 0.0;

	/** Landing/origin probe: log the body-relative state and the origin
	 *  mapping for a few seconds around touchdown. Enabled by -CosmLandingLog. */
	bool bLandingProbeEnabled = false;
	double LandingProbeEndTime = 0.0;
	double LandingProbeLogTime = -1000.0;
	FVector LandingProbePrevRelPosM = FVector::ZeroVector;
	FVector LandingProbePrevCamWorldCm = FVector::ZeroVector;
	double LandingProbeMaxStepCm = 0.0;
	double LandingProbeMaxCamStepCm = 0.0;

	/** Shared-world EVA state. When true the pawn is ACosmSurfaceCharacter in
	 *  the space world; the landed vessel and its local surface tile remain
	 *  live instead of being replaced by a separate level. */
	bool bEvaMode = false;
	TWeakObjectPtr<AVessel> EvaVessel;
	TWeakObjectPtr<ACosmLocalMapActor> EvaMap;
	TWeakObjectPtr<ACosmPlanetActor> EvaPlanet;
	TWeakObjectPtr<ACosmSurfaceCharacter> EvaCharacter;
	FCosmBodyHandle EvaSoi;
	double EvaViewYawDeg = 0.0;
	double EvaViewPitchDeg = -15.0;
	/** Temporary local fill light while EVA is active in the space world. */
	TWeakObjectPtr<ADirectionalLight> EvaFillLight;

	void UpdateBuildAim();

	UPROPERTY(Transient)
	TObjectPtr<ACosm3DMapPawn> MapPawn;
	TSharedPtr<SWidget> MapBodyMenu;
	FCosmBodyHandle MapBodyMenuSelection;
	TSharedPtr<SWidget> MapVesselMenu;
	TWeakObjectPtr<AVessel> MapVesselMenuSelection;

	TSharedPtr<SWidget> FlightHudRoot;
	TSharedPtr<SWidget> NavBallBox;
	TSharedPtr<SWidget> SasPanelBox;
	TSharedPtr<SWidget> NodePanelBox;

	TWeakObjectPtr<APawn> SurveyPawnRef;
	TWeakObjectPtr<APawn> SurfaceEvaRef;
	TWeakObjectPtr<APawn> PreMapPawn;
	FRotator PreMapControlRotation = FRotator::ZeroRotator;
	FVector2D LastMapMousePos = FVector2D::ZeroVector;
	FVector2D MapClickStartPos = FVector2D::ZeroVector;
	bool bMapClickPending = false;
	bool bMapClickMoved = false;
	double SmoothedFps = 0.0;
	double OnePercentLowFps = 0.0;
	double PointOnePercentLowFps = 0.0;
	TArray<float> FrameTimeMsHistory;
	FVector2D LastLookMousePos = FVector2D::ZeroVector;
	bool bLookMouseValid = false;
	/** LMB look captures the mouse so raw deltas work with GameAndUI UI. */
	bool bLookMouseCaptured = false;
	bool bLookFirstFrame = false;
	double LookSensitivity = 0.65;
	bool bInvertLookY = true;

	bool bMapMode = false;
	int32 MapWarpIndexBeforeOpen = 0;
	bool bMapMouseDragging = false;
	bool bSurfaceWorld = false;
	/** Dedicated VAB editor owns the camera, input and Slate screen. */
	bool bVabMode = false;
	bool bVabSavedExposure = false;
	float VabSavedExposureBias = 0.0f;

	// ---- initial demo flow (Equator Base -> VAB -> launch -> return) ----
	bool bDemoBaseMode = false;
	int32 DemoStage = 0;
	bool bDemoBaseValid = false;
	FVector DemoBaseUniM = FVector::ZeroVector;
	/** Base anchor in the SOI body frame; the body keeps moving on rails. */
	FVector DemoBaseRelPosM = FVector::ZeroVector;
	FVector DemoBaseUp = FVector::UpVector;
	/** Parked craft at Equator Base used for the return-to-base view. */
	TWeakObjectPtr<AVessel> DemoBaseVessel;
	/** QA wide shot spawned by CosmDemoOverview. */
	TWeakObjectPtr<AActor> DemoOverviewCamera;
	double DemoLastObjectiveTime = -100.0;
	FTimerHandle DemoSetupTimer;
	bool SetupDemoBase();
	void TrySetupDemoBase();
	void UpdateDemoFlow();
	void OnDemoReturnToBase();
	void ShowDemoObjective(bool bForce);

	/** Near-ground surface uses the high-detail local tile by default;
	 *  -CosmPqsOnly forces the pure PQS path. */
	bool bUseLocalTileSurface = true;

	FTimerHandle PlanetTourTimer;
	int32 PlanetTourStage = 0;

	/** PQS/shell/tile atmosphere and exposure are tuned by altitude. */
	void UpdateAtmosphereForAltitude(double AltitudeM, ACosmPlanetActor* Planet);
	double LastAtmosphereUpdateTime = -1000.0;
	double LastAtmosphereAltitudeM = -1.0e9;


	/** Temporary view control: left-drag look by default; -CosmRmbLook
	 *  restores right-drag. */
	bool bUseLeftMouseLook = true;

	/** Camera state machine: Auto / surface-free / north-up orbital / chase. */
	ECosmCameraViewMode RequestedCameraMode = ECosmCameraViewMode::Auto;
	ECosmCameraViewMode EffectiveCameraMode = ECosmCameraViewMode::Auto;
	double CameraYawDeg = 0.0;
	double CameraPitchDeg = -15.0;
	bool bCameraAnchorValid = false;
	bool bEvaCameraMode = false;   // captured free/orbital input (no cursor/panel)
	bool bLastClosedOrbit = false;
	bool bLastLowCamera = false;


private:
	static bool bDefaultMappingsRegistered;
};
