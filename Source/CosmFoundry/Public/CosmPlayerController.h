#pragma once

#include "CoreMinimal.h"
#include "CosmMapPick.h"
#include "GameFramework/PlayerController.h"
#include "CosmCommandAuthority.h"
#include "CosmManeuverNode.h"
#include "CosmPorkchop.h"
#include "CosmTransferPlan.h"
#include "CosmTransferCandidates.h"
#include "CosmTelemetry.h"
#include "CosmVesselTypes.h"
#include "CosmPlayerController.generated.h"

class ACosm3DMapPawn;
struct FCosmMapVesselMarker;
class ACosmSurveyPawn;
class ACosmPlanetActor;
class ACosmLocalMapActor;
struct FCosmSurveyFlight;
class AVessel;
class ACosmVabPawn;
class UCosmVabSubsystem;
class UCosmTimeSubsystem;
class UCosmColonySubsystem;
class UCosmCameraRigComponent;
class UCosmDevCommands;
class UCosmInputRouterComponent;
class ACosmColonyViewPawn;
class SCosmArchWindow;
class SCosmColonyScreen;
class SCosmTransferPlanner;
class SCosmVizWindow;
class SCosmVisualizationHub;
class SCosmVisualizationHost;
class SEditableTextBox;
class STextBlock;
class SWidget;
struct FCosmLandingSite;
struct FCosmVesselFlightState;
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
UCLASS()
class COSMFOUNDRY_API ACosmPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ACosmPlayerController();
	friend class FCosmRenderedMapOrbitControlsTest;
	friend class FCosmSuborbitalAutoWarpTest;

	virtual bool InputKey(const FInputKeyEventArgs& Params) override;
	const FCosmMapPick* GetMapPick() const { return MapPicks.IsValidIndex(MapPickIndex) ? &MapPicks[MapPickIndex] : nullptr; }
	int32 MapPickCount() const { return MapPicks.Num(); }
	virtual void InitInputSystem() override;
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	ACosm3DMapPawn* GetMapPawn() const { return MapPawn.Get(); }
	bool IsMapMode() const { return bMapMode; }
	/** Take control of the selected vessel and return from the system map to flight. */
	void SwitchToVesselFromMap(AVessel* Vessel);
	bool IsSurfaceWorld() const { return false; } // Older callers can still query the retired mode.
	bool IsSurveying() const;
	bool BeginSurvey(AVessel& Ship, const FCosmLandingSite& Site, const FCosmSurveyFlight* Saved);
	AVessel* GetSurveyShip() const { return SurveyShip.Get(); }
	bool IsColonyScreenOpen() const { return bColonyScreenOpen; }
	/** Vessel the current EVA departed from, if it is still in the world. */
	AVessel* GetEvaVessel() const;
	/** True while the dedicated VAB editor owns the camera and input. */
	bool IsVabMode() const { return bVabMode; }
	void SetVabMode(bool bEnable);
	void PrepareForWorldRestore();
	/** Selected drag button for both flight look and the system map. */
	bool IsLeftMouseLook() const { return bUseLeftMouseLook; }
	/** Exponentially smoothed frame rate for the on-screen / map readout. */
	double GetSmoothedFps() const { return SmoothedFps; }
	double GetOnePercentLowFps() const { return OnePercentLowFps; }
	double GetPointOnePercentLowFps() const { return PointOnePercentLowFps; }

	/** Current navigation target selected in the orbit map. */
	void SetNavigationTarget(const FCosmBodyHandle& Handle);
	FCosmBodyHandle GetNavigationTarget() const { return NavigationTarget; }

	/** Target another vessel (docking approach / SAS target). */
	void SetNavigationVesselTarget(AVessel* Vessel);
	AVessel* GetNavigationVesselTarget() const;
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

	/** Developer aid / flight info: open/close the in-game Aero Info window (hotkey O). */
	UFUNCTION(Exec)
	void CosmAeroInfo();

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
	FGuid GetBaseVesselId() const;
	void RestoreBaseView(AVessel* ParkedVessel, int32 Stage);
	bool IsDemoBaseMode() const { return bDemoBaseMode; }
	bool IsStartingCareer() const { return bStartingCareer; }
	bool IsCareerFlight() const;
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

	/** Return to the vessel after a survey. */
	UFUNCTION(Exec)
	void CosmRocket();

	/** Dev: full throttle on the possessed surface rocket. */
	UFUNCTION(Exec)
	void CosmLaunch();

	/** Dev: place the possessed surface rocket at N km AGL. */
	UFUNCTION(Exec)
	void CosmRocketAlt(float AltitudeKm);

	/** Sandbox flight test at a specified airspeed and height above terrain. */
	UFUNCTION(Exec)
	void CosmMachPass(float Mach, float HeightKm);
	bool StartMachTest();

	/** Enter manual PQS flight without level travel. */
	UFUNCTION(Exec)
	void CosmEntry();

	/** Start a survey above the controlled vessel. */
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

	/** Colony: inspect the district under the cursor. */
	UFUNCTION(Exec)
	void CosmColonyInfo();

	/** Colony: claim the aimed district for an adjacent colony. */
	UFUNCTION(Exec)
	void CosmColonyClaim();

	/** Dev: found (or extend) a colony around the aimed district for map/QA. */
	UFUNCTION(Exec)
	void CosmColonyDemo(int32 Radius = 1);

	/** Dev: build an 8-district showcase with one of each functional building. */
	UFUNCTION(Exec)
	void CosmColonyShowcase();

	/** Dev: set population in the selected colony or the first colony on this body. */
	UFUNCTION(Exec)
	void CosmColonyPop(int32 Residents, int32 Employable);

	/** Dev: dispatch one manual Metal freight batch on the current body. */
	UFUNCTION(Exec)
	void CosmColonyFreight();

	/** Dev: set whether VAB launches require colony Parts. */
	UFUNCTION(Exec)
	void CosmVabLaunchParts(int32 Enabled);

	/** Colony: dedicated 3D district view. */
	UFUNCTION(Exec)
	void CosmColonyScreen();

	void ToggleColonyScreen();
	void OpenColonyScreen();
	/** R: toggle between district close-up and the planet tile overview. */
	void OnToggleColonyOverview();
	/** Open the colony view for an already-resolved planet/body (map shortcut). */
	void OpenColonyScreenForPlanet(
		ACosmPlanetActor* Planet, FCosmBodyHandle Body, const FVector& FocusDir);
	/** Switch the open colony view to another colonizable body. */
	bool SwitchColonyPlanet(FCosmBodyHandle Body);
	void CloseColonyScreen();
	void OnToggleColonyScreen();
	void TickColonyView();

	ACosmPlanetActor* GetColonyScreenPlanet() const;
	ACosmColonyViewPawn* GetColonyViewPawn() const { return ColonyViewPawn; }
	/** Read-only context for Q. Control stays with the colony camera until CloseColonyScreen. */
	APawn* GetPreColonyPawn() const { return PreColonyPawn.Get(); }
	UCosmColonySubsystem* GetColonySubsystem() const;

	/** Dev: kick the possessed vessel onto a clearly hyperbolic trajectory. */
	UFUNCTION(Exec)
	void CosmEscape();

	/** Dev: positive N starts a 90% circular speed probe at N km; zero starts a retrograde entry at atmosphere top. */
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
	void BeginTargetWarp(UCosmTimeSubsystem& Time, const AVessel& Vessel, double TargetSec,
		bool bTransferWindow = false);
	void CancelTargetWarp(bool bRestoreWarp);
	/** Keep the shared-clock event at the active target-warp epoch in sync. */
	void SyncWarpTargetEvent(UCosmTimeSubsystem& Time);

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

	UFUNCTION(Exec)
	void CosmNodeManualBurn();

	/** Shared AUTO WARP switch state (same flag the node panel button toggles). */
	void SetNodeAutoWarp(bool bEnabled);
	bool GetNodeAutoWarp() const { return bNodeAutoWarp; }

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
	void CosmSignalInfo();

	UFUNCTION(Exec)
	void CosmSignalRadarDemo();

	UFUNCTION(Exec)
	void CosmSignalLines();
	/** QA/demo: start district building placement by stock building id. */
	UFUNCTION(Exec)
	void CosmColonyBuild(FString BuildingId);
	/** Spawn a system-wide ring of signal satellites as real AVessels. */
	UFUNCTION(Exec)
	void CosmSignalSatelliteStress(int32 Count = 240);
	UFUNCTION(Exec)
	void CosmSignalSatelliteClear();
	/** One-shot end-to-end demo: radar colony, district build, map, satellite net. */
	UFUNCTION(Exec)
	void CosmDemoExperience();
	UFUNCTION(Exec)
	void CosmDevConsole();
	UFUNCTION(Exec)
	void CosmPerfStats();
	UFUNCTION(Exec)
	void CosmSwarmNear();
	UFUNCTION(Exec)
	void CosmSwarmOrbits(int32 bEnable = 1);
	UFUNCTION(Exec)
	void CosmSwarmDebug();
	UFUNCTION(Exec)
	void CosmSwarmSwitchTest();
	UFUNCTION(Exec)
	void CosmSwarmFocus(FName Id);
	void FocusSwarmVessel(FName Id);
	UFUNCTION(Exec)
	void CosmSwarmWarpTest();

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

	double GetLookSensitivity() const { return LookSensitivity; }
	bool IsLookYInverted() const { return bInvertLookY; }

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

	/** Dev/QA: open the transfer planner for a named body (e.g. CosmPlanner Dustmoon). */
	UFUNCTION(Exec)
	void CosmPlanner(const FString& BodyName);

	/** Dev/QA/export: write current plan/options/candidates/porkchop/execution/uncertainty JSON to Saved/Telemetry/Plans. */
	UFUNCTION(Exec)
	void CosmExportPlan();
	bool ExportPlanningReport(FString& OutPath) const;

	void StartAutoTransferTo(const FCosmBodyHandle& Target);
	void DisableAutoTransfer();
	bool IsAutoTransferActive() const;
	FString GetAutoTransferStatus() const;

	/** In-game UI helpers: 0 opens the control panel, 4 circularizes. */
	void OnToggleControlPanel();
	void MissionCircularize();
	/** In-game full-throttle helper for surface rockets and vessels (key 5). */
	void MissionFullThrottle();

	/** Per-tick mission guidance: SOI monitoring and transfer coast warp. */
	void UpdateMissionFlow(float DeltaSeconds);

	/** Generic target-driven multi-leg auto transfer state machine. */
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

	/**
	 * Lambert departure from the current parking orbit to a moon/sibling in
	 * the same SOI. Replaces the phase-window Hohmann guess when the target
	 * SOI is small (Vesper) or the origin parking phase is unfavourable.
	 */

	/** Build the Foundry-1 periapsis capture node from the current conic. */
	bool MissionCreateEarthCaptureNode();

	/** Plan a patched-conic route from the current SOI to an arbitrary body. */
	void PlanTransferToBody(const FCosmBodyHandle& Target);
	FString GetRouteSummary() const;

	/** Body the active route/navigation selection wants us to reach. */
	FCosmBodyHandle GetActiveNavigationTarget() const;

	/** Flight HUD: "SOI: Foundry-1   TARGET: Dustmoon". */
	FString GetSoiTargetSummary() const;

	bool GetActiveTransferPlan(FCosmTransferPlan& OutPlan) const;

	bool GetActiveManeuverNode(FCosmManeuverNode& OutNode) const;

	/** Previous NODE+ steps followed by the active node (multi-stage chain). */
	void GetManeuverNodeChain(TArray<FCosmManeuverNode>& OutNodes) const;

	int32 GetManeuverStageCount() const;
	int32 GetSelectedManeuverStage() const;
	void CycleManeuverStage(int32 Direction);
	bool GetSelectedManeuverNode(FCosmManeuverNode& OutNode) const;
	/** Stage 0 is the next burn in the chain. */
	bool GetNextManeuverNode(FCosmManeuverNode& OutNode) const;

	FString GetVabSummary() const;
	FString GetTransferSummary() const;
	FString GetManeuverSummary() const;

	// ---- transfer planner window (F3 / map body PLAN TRANSFER) ----
	void OpenTransferPlanner(const FCosmBodyHandle& Target);
	void CloseTransferPlanner();
	void ToggleTransferPlanner();
	void OnToggleTransferPlanner();
	bool IsTransferPlannerOpen() const;
	bool IsTransferPlannerPointerOver() const;
	/** Test/automation hooks for the draggable planner window. */
	TSharedPtr<SWidget> GetTransferPlannerPanelWidget() const;
	FVector2D GetTransferPlannerWindowPosition() const;
	/** True while the window is open and candidate arcs should be drawn on the map. */
	bool HasTransferPlannerPreview() const;
	void ReplanTransfer();
	void SetTransferPlannerTarget(const FCosmBodyHandle& Target);
	const TArray<FCosmTransferCandidate>& GetTransferCandidates() const { return TransferCandidates; }
	const FCosmTransferSearchOptions& GetTransferSearchOptions() const { return TransferSearchOptions; }
	void SetTransferSearchOptions(const FCosmTransferSearchOptions& Options);
	const FCosmBodyHandle& GetTransferPlannerTarget() const { return TransferPlannerTarget; }
	FString GetTransferPlannerSelectedKey() const { return TransferPlannerSelectedKey; }
	FString GetTransferPlannerHoveredKey() const { return TransferPlannerHoveredKey; }
	const TArray<FString>& GetTransferPinnedKeys() const { return TransferPinnedKeys; }
	FString GetTransferPlannerError() const { return TransferPlannerError; }
	double GetTransferPlannerLastPlanMs() const { return TransferPlannerLastPlanMs; }
	double GetTransferPlannerLastRefreshSec() const { return TransferPlannerLastRefreshSec; }
	uint64 GetTransferPlannerRevision() const { return TransferPlannerRevision; }
	bool IsTransferPlannerRefreshing() const { return bTransferPlannerRefreshing; }
	/** True when at least one candidate is bound to an old state version or the last solve failed. */
	bool HasStaleTransferCandidates() const;
	/** Plan version of the latest successful solve (0 = none yet). */
	uint32 GetTransferPlannerPlanVersion() const { return TransferPlannerPlanVersion; }
	const FCosmTransferCandidate* GetSelectedTransferCandidate() const;
	const FCosmTransferCandidate* FindTransferCandidate(const FString& Key) const;
	bool SelectTransferCandidate(const FString& Key);
	void SetHoveredTransferCandidate(const FString& Key);
	bool TogglePinTransferCandidate(const FString& Key);
	bool IsTransferCandidatePinned(const FString& Key) const;
	/** -1 when not pinned, 0 for pin A, 1 for pin B. */
	int32 GetTransferCandidatePinIndex(const FString& Key) const;
	bool StartSelectedTransferCandidate();
	void WarpToSelectedTransferWindow();
	/** Header summary: vessel, SOI, parking orbit, available delta-v. */
	FString GetTransferPlannerVesselSummary() const;
	FString GetTransferPlannerTargetName() const;
	FString GetTransferPlannerRouteSummary() const;
	/** TRACK page details for the active automatic transfer. */
	FString GetTransferPlannerTrackDetail() const;
	/** 0..1 progress between departure and arrival of the active transfer. */
	float GetTransferPlannerTrackProgress() const;

	// ---- porkchop plot (Phase 7) ----
	const CosmPorkchop::FGrid& GetPorkchopGrid() const { return PorkchopGrid; }
	const CosmPorkchop::FOptions& GetPorkchopOptions() const { return PorkchopOptions; }
	void SetPorkchopOptions(const CosmPorkchop::FOptions& Options);
	/** Compute (synchronously, with timeout/cancel support in the grid module) the departure x TOF grid. */
	void ComputePorkchop();
	bool IsPorkchopComputed() const { return bPorkchopComputed; }

	// ---- information visualization: F2 hub + six independent panels ----
	/** The vessel the windows visualize (flight pawn, or the map's return vessel). */
	AVessel* GetVizVessel() const { return GetFlightVessel(); }
	const FCosmMapOverlayFlags& GetMapOverlayFlags() const { return MapOverlayFlags; }
	bool GetMapOverlayFlag(ECosmMapOverlay Overlay) const { return CosmMapOverlayGet(MapOverlayFlags, Overlay); }
	void SetMapOverlayFlag(ECosmMapOverlay Overlay, bool bEnabled);
	void ToggleMapOverlay(ECosmMapOverlay Overlay);

	/** Display unit preference (internal data never changes units). */
	ECosmDisplayUnitSystem GetDisplayUnitSystem() const { return DisplayUnitSystem; }
	void SetDisplayUnitSystem(ECosmDisplayUnitSystem Units);
	void ToggleDisplayUnitSystem();
	/** Time cursor offset from now in seconds; clamped to [-300, +300]. */
	void SetVizCursorRelSec(double RelSec);
	double GetVizCursorRelSec() const { return VizCursorRelSec; }

	// Configurable info windows: named visualization presets (window layout, overlays, units).
	UFUNCTION(Exec)
	void CosmVizPresetSave(const FString& Name);
	UFUNCTION(Exec)
	void CosmVizPresetLoad(const FString& Name);
	bool SaveVisualizationPreset(const FString& Name, FString* OutError = nullptr);
	bool LoadVisualizationPreset(const FString& Name, FString* OutError = nullptr);
	bool DeleteVisualizationPreset(const FString& Name);
	TArray<FString> ListVisualizationPresets() const;

	void OpenVisualizationPanel(ECosmVizPanel Panel);
	void CloseVisualizationPanel(ECosmVizPanel Panel);
	void ToggleVisualizationPanel(ECosmVizPanel Panel);
	void CloseAllVisualizationPanels();
	bool IsVisualizationPanelOpen(ECosmVizPanel Panel) const;
	int32 GetOpenVisualizationPanelCount() const;
	bool IsVisualizationOpen() const { return GetOpenVisualizationPanelCount() > 0; }
	/** True while the cursor is over any visualization window (blocks map/camera clicks). */
	bool IsVisualizationPointerOver() const;
	/** Clicks on the window body raise it above the other visualization windows. */
	void RaiseVisualizationPanel(ECosmVizPanel Panel);
	/** True while the cursor is over the F4 flight-monitor panel (blocks map/camera clicks). */
	bool IsMonitorPointerOver() const;
	void ToggleVisualizationHub();
	void OnToggleVisualizationHub();
	bool IsVisualizationHubOpen() const;
	/** In-game flight aero info window (O key / CosmAeroInfo). */
	bool IsAeroInfoOpen() const { return AeroInfoWidget.IsValid(); }
	/** The F2 hub widget (used by hit-testing regression tests). */
	TSharedPtr<SWidget> GetVisualizationHubWidget() const;
	/** Flight HUD panels (used by rendered layout regression tests). */
	TSharedPtr<SWidget> GetSasPanelWidget() const { return SasPanelBox; }
	TSharedPtr<SWidget> GetRcsPanelWidget() const { return RcsPanelBox; }
	TSharedPtr<SWidget> GetAircraftPanelWidget() const { return AircraftPanelBox; }
	/** A visualization window's hit-testable panel content (used by hit-testing regression tests). */
	TSharedPtr<SWidget> GetVisualizationPanelContentWidget(ECosmVizPanel Panel) const;

	FVector2D GetVisualizationPanelPosition(ECosmVizPanel Panel) const;
	void SetVisualizationPanelPosition(ECosmVizPanel Panel, const FVector2D& Position);
	bool IsVisualizationPanelCollapsed(ECosmVizPanel Panel) const;
	void SetVisualizationPanelCollapsed(ECosmVizPanel Panel, bool bCollapsed);
	void NotifyVisualizationPanelClosed(ECosmVizPanel Panel);

	// ---- maneuver node fine tuning + KSP-style map handle drag ----
	/** Extra modifier scale for node edits: Shift x0.1, Ctrl x0.01, both x0.001. */
	double GetManeuverFineModifierScale() const;
	int32 GetManeuverStepIndex() const { return ManeuverStepIndex; }
	double GetManeuverStepMps() const;
	void CycleManeuverStep();
	void SetManeuverStepIndex(int32 Index);
	void AdjustManeuverNodeByStep(int32 Axis, double Direction);
	void MoveManeuverNodeByStep(double Direction);
	bool BeginManeuverHandleDrag(int32 HandleIndex, const FVector2D& HandleScreen,
		const FVector2D& AxisScreenDir, double MpsPerPixel);
	void UpdateManeuverHandleDrag(const FVector2D& MouseScreenPos);
	void EndManeuverHandleDrag(bool bCancel);
	bool IsManeuverHandleDragging() const { return bManeuverHandleDragging; }
	/** Axis (0=prograde, 1=normal, 2=radial) and sign of the active handle drag. */
	int32 GetManeuverHandleAxis() const;
	double GetMapDragDelta() const { return ManeuverHandleIndex % 2 == 0 ? MapDragMps : -MapDragMps; }
	/** Drag the node center hub along its base orbit to scrub the selected stage's T+/T-. */
	bool BeginManeuverTimeDrag(int32 StageIndex);
	void UpdateManeuverTimeDrag(double TargetTimeSec);
	void EndManeuverTimeDrag(bool bCancel);
	bool IsManeuverTimeDragging() const { return bManeuverTimeDragging; }
	double GetManeuverTimeDragStartSec() const { return ManeuverTimeDragStartSec; }
	double GetManeuverTimeDragMinSec() const { return ManeuverTimeDragMinSec; }
	double GetManeuverTimeDragMaxSec() const { return ManeuverTimeDragMaxSec; }

	// ---- safe autopilot actions exposed to the AUTOPILOT window ----
	void VizTakeOverGuidance();
	void VizCancelAutopilot();
	void VizStopNodeBurn();
	void VizToggleMap();

protected:
	AVessel* GetFlightVessel() const;
	static APawn* ResolveVesselControlPawn(APawn* Pawn);
	void ReleaseFlightWarpForSwitch();
	FCosmVesselFlightState& GetFlightState();
	const FCosmVesselFlightState& GetFlightState() const;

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
	/** Open the canopies on the controlled or map vessel. */
	void OnDeployChutes();
	/** Drop the payload fairing without staging. */
	void OnJettisonFairing();
	void OnMapVesselToggleManual();
	void OnMapVesselToggleSas();
	void OnMapVesselCycleSas();
	/** R key / HUD RCS button: toggle the controlled vessel's RCS master switch in normal flight. */
	void OnToggleRcs();
	/** F/A-18D aircraft systems: G gear, F flaps, J speed brake, H hook, U canopy, N ladder, Y wing fold. */
	void OnAircraftLandingGear();
	void OnAircraftFlaps();
	void OnAircraftSpeedBrake();
	void OnAircraftHook();
	void OnAircraftCanopy();
	void OnAircraftLadder();
	void OnAircraftWingFold();
	AVessel* GetAircraftSystemVessel() const;

	void UpdateWarpSafety(float DeltaSeconds);
	double ComputeSafetyWarpCap(const AVessel& Vessel) const;

	/** Only the nearest planet may stream detailed PQS; all others use the
	 *  baked whole-planet shell. Hysteresis prevents moon/planet flip-flop. */
	void UpdatePlanetLODArbiter();
	TWeakObjectPtr<ACosmPlanetActor> ArbiterDetailedPlanet;
	double PlanetArbiterNextTime = -1000.0;
	/** AUTO BURN may warp to the node; off by default (explicit WARP only). */
	bool bNodeAutoWarp = false;
	double CurrentSafetyWarpCap = 100000.0;
	/** Shared-clock event that stops a target warp exactly on its target time. */
	uint64 WarpTargetEventHandle = 0;
	/** Temporarily switched off for high-warp near-body testing. */
	bool bWarpNearBodySafety = true;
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
	bool MapPointerBlocked() const;
	void UpdateMapPick();
	void OpenOrbitMenu(FVector2D Mouse, bool bNode);
	void ApplyOrbitPick(const FCosmMapPick& Pick);
	void WarpToMapEvent(const FCosmMapPick& Pick);
	bool CanEditMapPlan();
	void DeleteMapStage();
	void UndoMapEdit();
	struct FMapPlan
	{
		TArray<FCosmManeuverNode> Nodes;
		int32 Selected = 0;
		bool bBaseOverride = false;
		FOrbitalElements Base;
		FCosmBodyHandle Parent;
		TWeakObjectPtr<AVessel> Owner;
	};
	FMapPlan CaptureMapPlan() const;
	static bool SameMapPlan(const FMapPlan& A, const FMapPlan& B);
	bool MatchesMapPlan(const FMapPlan& Plan) const { return SameMapPlan(Plan, CaptureMapPlan()); }
	void RestoreMapPlan(const FMapPlan& Plan);
	void RecordMapEdit(FMapPlan Before);
	TArray<FMapPlan> MapUndo;
	FMapPlan MapLastEdit;
	FMapPlan MapDragBefore;
	TArray<FCosmMapPick> MapPicks;
	int32 MapPickIndex = 0;
	FVector2D MapPickAnchor = FVector2D::ZeroVector;
	bool bMapPan = false;
	bool bMapBlockLook = false;
	bool bMapNodeMenuPending = false;
	FVector2D MapNodeMenuStart = FVector2D::ZeroVector;
	double MapDragMps = 0.0;
	double MapTimeCursorSec = 0.0;
	double MapLastClickSec = -1.0;
	FVector2D MapLastClick = FVector2D::ZeroVector;
	int32 MapLastHandle = INDEX_NONE;
	void OnDebugHyperbola();
	void OnDebugTransfer();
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
	/** In-game flight aerodynamics info window (hotkey O, console CosmAeroInfo). */
	void ToggleAeroInfo();
	void OnToggleAeroInfo();
	void ApplyArchInputMode();
	bool IsArchWindowPointerOver() const;
	TSharedPtr<SCosmArchWindow> ArchWindow;
	TSharedPtr<SWidget> AeroInfoWidget;
	double LastArchInputModeSec = -1.0;
	bool bArchInputModeActive = false;

	// ---- transfer planner window state ----
	void CreateTransferPlannerWindow();
	void RemoveTransferPlannerWindow();
	void RefreshTransferCandidates();
	/** Re-evaluate candidate staleness against the current flight-state version without re-solving. */
	bool UpdateTransferCandidateValidity();
	void TickTransferPlanner(float DeltaSeconds);
	void ReconcileTransferSelection(
		const TArray<FCosmTransferCandidate>& OldCandidates,
		const TArray<FCosmTransferCandidate>& NewCandidates);
	FString MatchTransferCandidateKey(
		const TArray<FCosmTransferCandidate>& OldCandidates,
		const TArray<FCosmTransferCandidate>& NewCandidates,
		const FString& OldKey) const;
	void SyncTransferPlannerSelection();
	TSharedPtr<SCosmTransferPlanner> TransferPlannerWindow;
	TArray<FCosmTransferCandidate> TransferCandidates;
	FCosmTransferSearchOptions TransferSearchOptions;
	FCosmBodyHandle TransferPlannerTarget;
	FString TransferPlannerSelectedKey;
	FString TransferPlannerHoveredKey;
	TArray<FString> TransferPinnedKeys;
	FString TransferPlannerError;
	double TransferPlannerLastRefreshSec = -1000.0;
	double TransferPlannerLastPlanMs = 0.0;
	uint64 TransferPlannerRevision = 0;
	uint32 TransferPlannerPlanVersion = 0;
	bool bTransferPlannerRefreshing = false;
	CosmPorkchop::FGrid PorkchopGrid;
	CosmPorkchop::FOptions PorkchopOptions;
	bool bPorkchopComputed = false;
	bool bPorkchopCancelRequested = false;

	// ---- information visualization windows (six independent panels + F2 hub) ----
	void CreateVisualizationHub();
	void RemoveVisualizationHub();
	void CreateVisualizationWindow(ECosmVizPanel Panel);
	void RemoveVisualizationWindow(ECosmVizPanel Panel);
	void RemoveVisualizationWindows();
	void LoadVisualizationSettings();
	void SaveVisualizationSettings() const;
	void ApplyVisualizationWindowZOrders();
	void UpdateManeuverHandleHover();
	TSharedPtr<SCosmVisualizationHub> VizHub;
	TSharedPtr<SWidget> VizHubRoot;
	TSharedPtr<SCosmVisualizationHost> VizHost;
	TSharedPtr<SCosmVizWindow> VizWindows[static_cast<int32>(ECosmVizPanel::Count)];
	/** Back-to-front order of the six windows; the last entry owns Z 246 (hub is 247). */
	TArray<int32> VizZOrder;
	FVector2D VizPanelPositions[static_cast<int32>(ECosmVizPanel::Count)];
	bool bVizPanelCollapsed[static_cast<int32>(ECosmVizPanel::Count)] = {};
	FCosmMapOverlayFlags MapOverlayFlags;
	ECosmDisplayUnitSystem DisplayUnitSystem = ECosmDisplayUnitSystem::MetricKm;
	double VizCursorRelSec = 0.0;

	// ---- maneuver node fine tuning + map handle drag ----
	int32 ManeuverStepIndex = 0;
	bool bManeuverHandleDragging = false;
	int32 ManeuverHandleIndex = -1;
	FVector2D ManeuverHandleStartMouse = FVector2D::ZeroVector;
	FVector2D ManeuverHandleAxisDir = FVector2D::ZeroVector;
	double ManeuverHandleMpsPerPixel = 0.0;
	double ManeuverHandleStartValue = 0.0;
	double ManeuverHandleLastPixels = 0.0;
	bool bManeuverTimeDragging = false;
	int32 ManeuverTimeDragStage = 0;
	double ManeuverTimeDragStartSec = 0.0;
	double ManeuverTimeDragLastSec = 0.0;
	double ManeuverTimeDragMinSec = 0.0;
	double ManeuverTimeDragMaxSec = 0.0;

	// ---- transfer planner ----
	void PlanNextTransfer(int32 Direction);
	bool BuildTransferPlan(FCosmBodyHandle TargetHandle, FCosmTransferPlan& OutPlan) const;
	bool BuildTransferRoute(
		FCosmBodyHandle TargetHandle,
		TArray<FCosmTransferRouteStep>& OutRoute) const;
	bool BuildRouteLegPlan(
		const FCosmTransferRouteStep& Step,
		FCosmTransferPlan& OutPlan) const;
	bool CaptureRouteTarget(const FCosmBodyHandle& TargetHandle, FString& OutMessage);
	bool CaptureRouteParent(const FCosmTransferPlan& Plan, FString& OutMessage);
	void UpdateTransferRoute(float DeltaSeconds);
	void WarpToTransferWindow();
	void ExecuteTransfer();
	FCosmBodyHandle FindTransferTarget(int32 Cursor) const;

	// ---- maneuver node ----
	bool RebuildManeuverNode(double NodeTimeSec);
	bool BuildManeuverNodeFromBase(
		FCosmManeuverNode& Node,
		const FOrbitalElements& BaseElements,
		FCosmBodyHandle ParentBody,
		double NodeTimeSec, bool bScheduled = false);
	bool RebuildManeuverChain(int32 FromStage, bool bScheduled = false);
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
	void StartNodeBurn(bool bAutoThrottle, ECosmFlightCommandSource Source = ECosmFlightCommandSource::Pilot);
	/** Shared finite-burn path for manual and automatic nodes. Never writes
	 *  the vessel state or jumps the universe time to the node; only the
	 *  normal warp + throttle executor is used. */
	void StartNodeBurnNode(
		const FCosmManeuverNode& Node,
		bool bAutoThrottle,
		bool bForceAutoWarp,
		const TArray<FCosmManeuverNode>& FollowUpStages,
		ECosmFlightCommandSource Source = ECosmFlightCommandSource::Pilot);
	void StopNodeBurn(bool bCutThrottle);
	void UpdateNodeBurn();
	bool GetNodeBurnTiming(double& OutBurnSec, double& OutLeadSec) const;
	bool GetNodeBurnTimingFor(
		const FCosmManeuverNode& Node,
		double& OutBurnSec, double& OutLeadSec) const;

	/** Assisted landing and EVA in the current world. */
	void OnLandOnSurface();
	void OnEnterSurfaceEva();
	void OnRequestEva();
	bool SpawnEvaAtHatch(AVessel& Ship, const struct FCosmBodyInfo& Body, ACosmPlanetActor* Planet);

	/** Shared-world EVA: spawn/possess the on-foot character in the current
	 *  space world instead of loading the legacy surface level. */
	bool EnterEvaAtSite(
		const FCosmLandingSite& Site,
		ACosmPlanetActor& Planet,
		const struct FCosmBodyInfo& Info,
		AVessel& Vessel);
	bool BeginEva(AVessel& Vessel, APawn& InteriorPawn, APawn& ExteriorPawn);
	void ExitEvaInWorld();
	/** Transfer control before retiring the exterior pawn. A null destination
	 *  releases EVA for a world restore or controller teardown. */
	bool CompleteEva(APawn* Destination);
	void UpdateEva();
	void UpdateEvaControlRotation();

	/** Return control to the survey source vessel. */
	void OnReturnToSpace();
	void ReturnToSpace();

	void OnToggleOrbitMap();
	void OnMapCycleFocus();
	void OnMapRefit();
	void OnMapZoom(float Value);

	/** Second-click confirmation menu for a body picked in the map. */
	void OpenMapBodyMenu(const FCosmBodyHandle& Body, const FVector2D& ScreenPos);
	void CloseMapBodyMenu();

	/** Spawn/replace the 3D colony view for a resolved planet. */
	bool CreateColonyView(
		ACosmPlanetActor* Planet, FCosmBodyHandle Body, const FVector& FocusDir);
	ACosmPlanetActor* GetColonyCommandPlanet() const;

	/** Context menu for a vessel marker (switch control / set target / cancel). */
	void OpenMapVesselMenu(AVessel* Vessel, const FVector2D& ScreenPos, FName TemporaryRecord = NAME_None);
	void OpenMapVesselPicker(TConstArrayView<FCosmMapVesselMarker> Candidates, const FVector2D& ScreenPos);
	void ChooseMapVesselMarker(const FCosmMapVesselMarker& Marker, const FVector2D& ScreenPos);
	void CloseMapVesselMenu();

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

	/** Update shared-world terrain and ground contact for the controlled vessel. */
	void UpdatePqsContact(float DeltaSeconds);
	void UpdateSurfaceContact(AVessel& Ship, ACosmPlanetActor& Planet, const FVector& RadialUp);
	void ApplyCameraInputMode();


	/** Return from the survey aircraft to the original shared vessel. */
	void OnBoardRocket();

	/** Survey aircraft: hold LMB to capture the mouse and rotate the spring-arm camera. */
	void OnSurfaceLookPressed();
	void OnSurfaceLookReleased();
	bool bSurfaceLookActive = false;

	/** Mouse look: free in space; on the surface only while RMB-look is held. */
	void OnTurnInput(float Value);
	void OnLookUpInput(float Value);

	void BeginPqsEntry();
	TWeakObjectPtr<AVessel> SurveyShip;

	/** Two-step L guard: do not silently land on a body that is not the
	 *  active route/navigation target. */
	bool bLandConfirmPending = false;
	double LandConfirmDeadline = 0.0;
	FString LandConfirmBodyName;
	FString LandConfirmTargetName;

	FCosmVabConfig VabConfig;
	FCosmVesselStats VabPreviewStats;
	bool bVabConfigDirty = true;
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
	/** Held RCS translation from the flight-HUD buttons (local vessel axes). */
	FVector VirtualRcsTranslation = FVector::ZeroVector;

	double SeamlessMapLogTime = -1000.0;
	bool bSeamlessLanded = false;
	bool bPendingDropLanding = false;
	double PendingDropLandingTime = 0.0;
	/** QA: hold the vessel at this altitude above terrain (km); 0 = off. */
	float CosmHoldAltitudeKm = 0.0f;
	TWeakObjectPtr<AVessel> ContactFeedbackShip;

	/** Landing/origin probe: log the body-relative state and the origin
	 *  mapping for a few seconds around touchdown. Enabled by -CosmLandingLog. */
	bool bLandingProbeEnabled = false;
	double LandingProbeEndTime = 0.0;
	double LandingProbeLogTime = -1000.0;
	FVector LandingProbePrevRelPosM = FVector::ZeroVector;
	FVector LandingProbePrevCamWorldCm = FVector::ZeroVector;
	double LandingProbeMaxStepCm = 0.0;
	double LandingProbeMaxCamStepCm = 0.0;

	/** Control handoff between a vessel and its temporary exterior pawn. */
	bool bEvaMode = false;
	TWeakObjectPtr<AVessel> EvaVessel;
	TWeakObjectPtr<APawn> EvaPawn;
	double EvaViewYawDeg = 0.0;
	double EvaViewPitchDeg = -15.0;

	void UpdateBuildAim();

	UPROPERTY(Transient)
	TObjectPtr<ACosm3DMapPawn> MapPawn;
	TSharedPtr<SWidget> MapBodyMenu;
	FCosmBodyHandle MapBodyMenuSelection;
	TSharedPtr<SWidget> MapVesselMenu;
	TWeakObjectPtr<AVessel> MapVesselMenuSelection;
	TArray<TSharedPtr<FCosmMapVesselMarker>> MapVesselCandidates;
	FName MapMenuTemporaryRecord;

	TSharedPtr<SWidget> FlightHudRoot;
	TSharedPtr<SWidget> NavBallBox;
	TSharedPtr<SWidget> SasPanelBox;
	TSharedPtr<SWidget> RcsPanelBox;
	TSharedPtr<SWidget> AircraftPanelBox;
	TSharedPtr<SWidget> NodePanelBox;

	TSharedPtr<SCosmColonyScreen> ColonyScreen;
	TObjectPtr<ACosmColonyViewPawn> ColonyViewPawn;
	TWeakObjectPtr<APawn> PreColonyPawn;
	FVector2D ColonyMouseStart = FVector2D::ZeroVector;
	FVector2D ColonyMouseLast = FVector2D::ZeroVector;
	bool bColonyMouseDown = false;
	bool bColonyDragging = false;
	bool bColonyPressLeft = true;
	bool bColonyScreenOpen = false;

	TWeakObjectPtr<APawn> SurveyPawnRef;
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
	/** Dedicated VAB editor owns the camera, input and Slate screen. */
	bool bVabMode = false;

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
	FTimerHandle StartupOrbitTimer;
	FTimerHandle StartupLoadTimer;
	bool bStartingCareer = false;
	TSharedPtr<SWidget> CareerPanel;
	void AttachCareerPanel();
	bool CanIssueFlightCommand() const;
	bool AllowSandboxTools() const;
	bool SetupDemoBase();

	/** Temporary on-screen console opener. */
	void CreateDevConsoleOverlay();
	void ToggleDevConsole();
	void ExecuteDevConsoleCommand();
	TSharedPtr<SWidget> DevConsoleRoot;
	TSharedPtr<SWidget> DevConsolePanel;
	TSharedPtr<SEditableTextBox> DevConsoleInput;
	TSharedPtr<STextBlock> DevConsoleOutput;
	bool bDevConsoleOpen = false;
	double PerfWindowSec = 0.0;
	int32 PerfWindowFrames = 0;
	double PerfWindowMaxMs = 0.0;
	void TrySetupDemoBase();
	void UpdateDemoFlow();
	void OnDemoReturnToBase();
	void ShowDemoObjective(bool bForce);

	FTimerHandle PlanetTourTimer;
	int32 PlanetTourStage = 0;

	/** PQS/shell atmosphere and exposure are tuned by altitude. */
	void UpdateAtmosphereForAltitude(double AltitudeM, ACosmPlanetActor* Planet);
	TWeakObjectPtr<ACosmPlanetActor> LastAtmospherePlanet;
	double LastAtmosphereUpdateTime = -1000.0;
	double LastAtmosphereAltitudeM = -1.0e9;
	/** Normalized altitude the currently applied sky/atmosphere blend was built for. */
	double LastAtmosphereH = -1.0;
	bool bLastAtmosphereAir = false;
	/** Exposure bias of the last applied look; tracks day/night twilight changes. */
	float LastAtmosphereExposureBias = 1.0e9f;
	double LastSkyRecaptureHeight = -1.0;


	/** Temporary view control: left-drag look by default; -CosmRmbLook
	 *  restores right-drag. */
	bool bUseLeftMouseLook = true;

private:
	friend class UCosmDevCommands;
	friend class UCosmInputRouterComponent;

	UPROPERTY()
	TObjectPtr<UCosmCameraRigComponent> CameraRig;
	UPROPERTY()
	TObjectPtr<UCosmDevCommands> DevCommands;
	UPROPERTY()
	TObjectPtr<UCosmInputRouterComponent> InputRouter;
};
