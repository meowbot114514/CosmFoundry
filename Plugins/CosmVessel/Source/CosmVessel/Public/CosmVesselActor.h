#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "CosmRocketFx.h"
#include "CosmTypes.h"
#include "CosmOrbitalTypes.h"
#include "CosmVesselAero.h"
#include "CosmRcs.h"
#include "CosmDocking.h"
#include "CosmVesselTypes.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselRecord.h"
#include "CosmVesselThermal.h"
#include "CosmAtmosphere.h"
#include "CosmInertia.h"
#include "CosmRigidBody.h"
#include "CosmConstraintSolver.h"
#include "CosmDamage.h"
#include "CosmActuators.h"
#include "CosmResources.h"
#include "CosmPartModule.h"
#include "CosmRecovery.h"
#include "CosmSurfaceAttachment.h"
#include "CosmStructure.h"
#include "CosmChaosVesselBody.h"
#include "CosmVesselActor.generated.h"

struct FCosmVesselAutomationCommand
{
	/** Desired world-space thrust direction in node SAS mode. Zero releases guidance. */
	FVector GuidanceDirection = FVector::ZeroVector;
	float ThrottleAxis = 0.0f;
	/** Closed-loop controllers may command an absolute main-engine throttle fraction. */
	TOptional<double> ThrottleTarget;
	/** A local port normal to align to GuidanceDirection. Zero uses the usual nose attitude and roll reference. */
	FVector AlignmentAxis = FVector::ZeroVector;
};

/** How a docked stack chooses which hull engine groups produce thrust. */
enum class ECosmEngineControlMode : uint8
{
	/** Pick effective engine groups and apply each hull's own thrust vector. */
	Auto,
	/** Follow the per-hull engine enable switches and the master throttle. */
	Manual
};

/** Read-only snapshot of one docked hull's active-stage engine group. */
struct FCosmEngineGroupSummary
{
	TWeakObjectPtr<class AVessel> Hull;
	bool bHost = false;
	bool bOperational = false;
	bool bManualEnabled = true;
	bool bFueled = false;
	double AvailableFuelKg = 0.0;
	double FuelCapacityKg = 0.0;
	double MaxThrustN = 0.0;
	double IspSec = 300.0;
	/** Full-throttle share selected by Auto or by the manual enable switch. */
	double Weight = 0.0;
	/** Effective host-local thrust at the current weight (zero without fuel). */
	FVector ForceLocalN = FVector::ZeroVector;
};

/** Mass of an attached part, derived from the current stage fuel. */
struct FCosmPartMassState
{
	int32 DefinitionIndex = INDEX_NONE;
	FVector CenterLocalM = FVector::ZeroVector;
	double FuelKg = 0.0;
	double MassKg = 0.0;
};

/** Rigid assembly moments about its own centre, in craft-local metres. */
struct FCosmMassDistribution
{
	double MassKg = 0.0;
	FVector CenterM = FVector::ZeroVector;
	FCosmInertiaTensor InertiaKgM2;

	void Add(double AddedMassKg, const FVector& AddedCenterM, const FCosmInertiaTensor& AddedInertiaKgM2);
};

/** One cadence of attitude guidance: where SAS wants the stack, and how fast it may rotate. */
struct FCosmVesselAttitudeDemand
{
	FRotator DesiredRot = FRotator::ZeroRotator;
	FQuat DesiredQuat = FQuat::Identity;
	double MaxRateRadPerSec = 0.0;
	/** Node/port alignment: Desired was built from the attitude at this step. */
	bool bRelativeAlignment = false;
};

class UStaticMeshComponent;
class UCameraComponent;
class USpringArmComponent;
class UVesselDefinition;

UENUM(BlueprintType)
enum class ECosmVesselSasMode : uint8
{
	Off,
	Stability,
	Prograde,
	Retrograde,
	RadialOut,
	RadialIn,
	Normal,
	AntiNormal,
	/** Point the nose along the active maneuver node's burn vector. */
	Node,
	AntiNode,
	/** Point toward / away from the selected navigation target body. */
	Target,
	AntiTarget
};

/**
 * A vessel with two motion modes, mirroring the KSP contract:
 *
 * - OFF-RAILS (manual): custom double-precision flight physics with gravity
 *   from CosmOrbital, thrust and attitude input.
 *
 * - ON-RAILS (analytic): above the atmosphere, the state is converted into
 *   Keplerian elements and the vessel becomes an exact function of universe
 *   time. Collision off, warp up to 10000x, perfectly stable.
 *
 * Transitions are automatic with hysteresis margins. The universe position
 * (double, meters) is always authoritative on this actor; the UE world
 * transform is derived via the origin subsystem.
 */
UCLASS()
class COSMVESSEL_API AVessel : public APawn
{
	GENERATED_BODY()

public:
	AVessel();

	/** Unscaled actor root: BodyMesh carries the rocket mesh scale, the camera must not inherit it. */
	UPROPERTY(VisibleAnywhere, Category = "Vessel")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, Category = "Vessel")
	TObjectPtr<UStaticMeshComponent> BodyMesh;

	UPROPERTY(VisibleAnywhere, Category = "Vessel")
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(VisibleAnywhere, Category = "Vessel")
	TObjectPtr<USpringArmComponent> CameraBoom;

	/** Optional modular design; null = build the stock demo rocket at BeginPlay. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vessel|Design")
	TObjectPtr<UVesselDefinition> VesselDefinition;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> PartMeshes;

	/** Visual-only demo antenna; not part of the flight definition/stats. */
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> SignalTestAntennaMesh;

	bool bHasSignalTestAntenna = false;

	TArray<int32> PartStages;
	FCosmVesselStats Stats;

	/** Active per-part modules. AVessel owns/ticks the aggregate; concrete
	 *  modules expose engine/tank state without the vessel knowing each type. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UCosmPartModule>> PartModules;

	const TArray<TObjectPtr<UCosmPartModule>>& GetPartModules() const
	{
		return PartModules;
	}
	TArray<FCosmPartState> GetPartStates() const;

	/** Stage-boundary decoupler links derived from the current definition. */
	TArray<FCosmDecouplerLink> GetDecouplerLinks() const;

	/** Per-part drag cubes/joint strengths, rebuilt with the active stack. */
	TArray<FCosmAeroPart> AeroParts;
	FCosmAeroResult LastAero;
	/**
	 * Per-part aerodynamic force and application point from the last in-atmosphere
	 * ApplyAeroLoads call, in AeroParts order (vessel-local metres/newtons). Empty
	 * or reset after a vacuum solve; flight diagnostics read these for part loads.
	 */
	const TArray<FVector>& GetLastAeroForcesLocalN() const { return AeroForcesLocalN; }
	const TArray<FVector>& GetLastAeroPointsLocalM() const { return AeroPointsLocalM; }
	/** Modeled airframe component loads from the latest SolveParts (empty for non-aircraft / vacuum). */
	const TArray<FCosmAeroComponentLoad>& GetLastAircraftComponentLoads() const { return LastAero.AircraftLoads; }

	/** Weld-spring visual flex, one entry per active part mesh. */
	TArray<FVector> PartBaseRelCm;
	TArray<FVector> PartFlexOffsetCm;
	TArray<FVector> PartFlexVelCm;
	/** Definition part index and authored relative transform per visual component. */
	TArray<int32> PartMeshPartIndices;
	TArray<FTransform> PartBaseRelTransforms;
	FVector CenterOfMassLocalM = FVector::ZeroVector;
	double GroundContactClearanceM = 40.0;

	/** Reentry heating state. */
	double HeatFluxWm2 = 0.0;
	double HeatTempK = 300.0;

	/** Reinforced weld joints (VAB struts). */
	bool bStrutsEnabled = false;
	bool bStructuralFailure = false;
	double LastStructuralWarningTime = -1000.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vessel|Design")
	int32 CurrentStage = 0;

	double FuelKg = 0.0;
	double FuelCapacityKg = 0.0;
	/** Per-stage-number remaining propellant (index = stage number). */
	TArray<double> StageFuelKg;
	double MaxThrustN = 0.0;
	double IspSec = 300.0;
	double LastMassUpdateKg = -1.0;

	void SetVesselDefinition(UVesselDefinition* InDefinition) { VesselDefinition = InDefinition; }
	const UVesselDefinition* GetVesselDefinition() const { return VesselDefinition; }
	void ApplyVabConfig(const FCosmVabConfig& Config);
	/** Apply an arbitrary VAB-authored definition as a fresh, fully fuelled stack. */
	void ApplyCraftDefinition(UVesselDefinition* InDefinition);
	const FCosmVesselStats& GetStats() const { return Stats; }
	double GetFuelKg() const { return FuelKg; }
	double GetFuelCapacityKg() const { return FuelCapacityKg; }
	const TArray<FCosmPartMassState>& GetPartMassStates() const;
	/** Last manual-step thrust torque about the wet centre of mass, in craft-local N m. */
	const FVector& GetThrustTorqueLocalNm() const { return ThrustTorqueLocalNm; }
	/** Integral of actual engine acceleration in inertial axes, m/s. Differences exclude gravity and drag. */
	const FVector& GetEngineDeltaVMps() const { return EngineDeltaVMps; }
	bool HasRcs() const { return !RcsJets.IsEmpty(); }
	bool IsRcsEnabled() const { return bRcsEnabled; }
	/** Master RCS switch (flight HUD button / R key). Off cancels pulses and manual translation. */
	void SetRcsEnabled(bool bEnabled);
	void ToggleRcs() { SetRcsEnabled(!bRcsEnabled); }
	double GetRcsRemainingSec() const { return RcsRemainingSec; }
	const FCosmRcsSolution& GetLastRcsOutput() const { return LastRcsOutput; }
	/** Timed pulse or held pilot input is currently producing RCS thrust this step. */
	bool IsRcsTranslating() const { return LastRcsStepFraction > 0.0; }
	/** Fraction of the last simulation step that RCS actually fired (0..1). */
	double GetLastRcsStepFraction() const { return LastRcsStepFraction; }
	/** Total accelerated mass, including all passive docked craft. */
	double GetWetMassKg() const;
	/** Stowed in the surviving command section. The manifest owner restores this after loading. */
	void SetPayloadMassKg(double MassKg);
	/** Signed kg crossing between ships, excluding internal tank transfers. */
	DECLARE_DELEGATE_OneParam(FManifestFuelTransfer, double);
	FManifestFuelTransfer OnManifestFuelTransfer;
	double GetPayloadMassKg() const { return PayloadMassKg; }
	bool HasElectricalPower() const { return ElectricalBus.IsPowered(); }
	/** Impact is history. Live authority depends on the surviving command and power paths. */
	bool CanOperateAfterDamage() const
	{
		return !bBurnedOut && (!(bImpactDamage || bStructuralFailure) || (bHasCommandPart && HasElectricalPower()));
	}
	double GetChargeEC() const { return ElectricalBus.ChargeEC; }
	double GetChargeCapacityEC() const { return ElectricalBus.CapacityEC; }
	const FCosmElectricalBus& GetElectricalBus() const { return ElectricalBus; }
	/** Snapshot of the active fuel stages plus the electrical bus as containers. */
	void GetResourceContainers(TArray<FCosmResourceContainer>& Out) const;
	FCosmVesselSystemsState CaptureSystemsState() const;
	void RestoreSystemsState(const FCosmVesselSystemsState& State);
	/** Move between attached stages of one hull or members of one docked assembly. */
	double TransferFuelTo(AVessel& Destination, int32 SourceStage, int32 DestinationStage, double RequestedKg);
	double TransferChargeTo(AVessel& Destination, double RequestedEC);
	/** Incoming velocity relative to the terrain body's centre, in inertial m/s. */
	const TOptional<FVector>& GetLastTerrainContactMps() const { return LastTerrainContactMps; }
	/**
	 * The same contact measured against the ground rather than the body: a hull
	 * parked on a spinning planet carries omega x r in the body frame, and judging
	 * that as an impact made every landing on such a body read as a crash.
	 */
	const TOptional<FVector>& GetLastSurfaceContactMps() const { return LastSurfaceContactMps; }
	double GetCrashToleranceMps() const { return CrashToleranceMps; }
	/** The first destructive surface-relative velocity, consumed once for player feedback. */
	bool TakeImpactFeedback(FVector& OutVelocityMps)
	{
		if (!PendingImpactFeedback.IsSet()) { return false; }
		OutVelocityMps = PendingImpactFeedback.GetValue();
		PendingImpactFeedback.Reset();
		return true;
	}
	const TOptional<double>& GetLastSplitError() const { return LastSplitError; }
	/** Number of joints that failed in the most recent fracture (1 for a thermal part loss). */
	int32 GetLastFractureJointCount() const { return LastFractureJointCount; }
	/** Number of multi-part detached components spawned as independent vessels by the last fracture. */
	int32 GetLastDetachedVesselCount() const { return LastDetachedVesselCount; }
	bool CanSteerAfterDamage() const
	{
		return !(bImpactDamage || bStructuralFailure) || (CanOperateAfterDamage()
			&& (CachedWheelTorqueNm > 0.0 || (HasRcs() && GetFuelKg() > 0.0)
				|| (CachedGimbalRangeRad > 0.0 && LastAppliedThrustN > 0.0)));
	}
	bool HasImpactDamage() const { return bImpactDamage; }
	double GetImpactSpeedMps() const { return ImpactSpeedMps; }

	/** Enumerate only unattached ports. */
	void GetDockingPorts(TArray<FCosmDockingPort>& Out) const;
	bool IsDocked() const { return DockHost.IsValid() || !DockedHulls.IsEmpty(); }
	bool IsPortOccupied(int32 PartIndex) const;
	/** Docked stack controls: engine group selection, summaries and resource transfer modes. */
	void SetEngineControlMode(ECosmEngineControlMode Mode) { EngineControlMode = Mode; }
	ECosmEngineControlMode GetEngineControlMode() const { return EngineControlMode; }
	void SetHullEngineEnabled(bool bEnabled) { bHullEngineEnabled = bEnabled; }
	bool IsHullEngineEnabled() const { return bHullEngineEnabled; }
	TArray<FCosmEngineGroupSummary> GetEngineGroupSummaries() const;
	FVector GetStackThrustLocalN() const;
	double GetStackThrustN() const { return GetStackThrustLocalN().Size(); }
	FVector GetStackThrustAxisLocal() const;
	double GetStackDeltaVMps() const;
	int32 GetDockedHullCount() const { return DockedHulls.Num(); }
	/** Fuel and power transfer between docked hulls. Default is manual. */
	void SetDockedFuelAutoTransfer(bool bAuto) { bAutoTransferFuel = bAuto; }
	bool IsDockedFuelAutoTransfer() const { return bAutoTransferFuel; }
	void SetDockedPowerAutoTransfer(bool bAuto) { bAutoTransferPower = bAuto; }
	bool IsDockedPowerAutoTransfer() const { return bAutoTransferPower; }
	AVessel* GetDockGuest(int32 HostPort) const;
	TArray<FCosmDockingJoint> GetDockingJoints() const;
	AVessel* GetDockHost() const { return DockHost.Get(); }
	/** Vessel that accepts player control for this hull. */
	AVessel* GetDockControlVessel()
	{
		AVessel* Host = GetDockHost();
		return Host ? Host : this;
	}
	TOptional<FCosmDockingJoint> GetDockingJoint() const;
	bool TryDock(AVessel& Guest, int32 HostPort, int32 GuestPort, FString& Error);
	bool RestoreDockingJoint(AVessel& Guest, const FCosmDockingJoint& Joint);
	bool Undock(bool bPushApart = true);
	bool UndockPort(int32 HostPort, bool bPushApart = true);
	void UndockAll();
	/** Available translation acceleration in inertial axes from fueled jets at the current attitude, m/s². */
	double GetRcsAuthority(const FVector& Direction) const;
	const FCosmActuatorAuthority& GetActuatorAuthority() const { return LastActuatorAuthority; }
	/** Structural topology of the current assembly, rebuilt on every assembly change. */
	const CosmStructure::FCosmGraph& GetStructureGraph() const { return StructureGraph; }
	/** Dry + fuelled mass of every part, indexed like the vessel definition. */
	void GetPartMassKg(TArray<double>& OutMassKg) const;
	FVector GetLastAttitudeTorqueLocalNm() const { return LastAttitudeTorqueLocalNm; }
	FVector GetWheelMomentumNms() const { return WheelMomentumNms; }
	FVector GetAngularVelocityLocalRad() const { return ManualBodyState.AngularVelocityLocalRadPerSec; }
	/** Jettison the payload fairing as one event, independent of staging. */
	bool JettisonFairings();
	bool HasFairing() const;

	/** Recovery: open the canopies when the vessel still has them. */
	bool DeployParachutes();
	/** Run the canopy state machine: drogue first, main once the hull settles. */
	void AdvanceChuteDeployment(
		double AltitudeAglM, double VerticalSpeedMps, double DynamicPressurePa, double DeltaSeconds);
	CosmRecovery::ECosmChutePhase GetChutePhase() const { return ChutePhase; }
	/** Burn shield material at this stagnation flux for a step. */
	void ApplyAblation(double FluxWm2, double DeltaSeconds);
	double GetAblatedMassKg() const { return AblatedMassKg; }
	const FCosmVesselThermal& GetThermal() const { return Thermal; }
	/** Canopy area after inflation, including the drogue under the main. */
	double GetEffectiveParachuteAreaM2() const;
	bool AreParachutesDeployed() const { return ChutePhase != CosmRecovery::ECosmChutePhase::Stowed; }
	double GetParachuteAreaM2() const { return ParachuteAreaM2; }
	int32 GetActiveLegCount() const { return ActiveLegCount; }
	/** Leg tip positions in vessel space; empty when the hull has no gear. */
	const TArray<FVector>& GetLegTipsLocalM() const { return LegTipLocalM; }
	/** True when the active assembly contains a single-piece Aircraft part. */
	bool IsAircraftCraft() const { return bAircraftCraft; }
	/** True when the active assembly has wheeled aircraft landing gear. */
	bool HasAircraftGear() const { return bAircraftGear; }
	/** True when the single-piece aircraft has FBW-driven movable surfaces (F/A-18D). */
	bool HasFlightControlSurfaces() const { return bAircraftFCS; }
	bool HasAircraftArticulation() const { return bArticulatedAircraft; }
	int32 GetAircraftArticulationComponentCount() const { return AircraftArticulationComps.Num(); }
	/** Union of the articulated body/component mesh bounds in the aircraft root frame (metres). */
	FBox GetAircraftArticulationLocalBounds() const;
	/**
	 * Last value applied to one articulated visual component (degrees for rotating
	 * surfaces, translation units for translation channels).  ComponentId is the
	 * articulation descriptor id, e.g. "aileron_l", "stabilator_r", "rudder_r",
	 * "flap_l", "le_outer_l", "brake_dorsal", "wing_outer_l".  Used by automation
	 * to prove the visible meshes actually follow the flight-control state.
	 */
	double GetAircraftVisualSurfaceValue(const TCHAR* ComponentId) const;
	bool ToggleAircraftLandingGear();
	void CycleAircraftFlaps();
	void SetAircraftFlapMode(int32 Mode);
	int32 GetAircraftFlapMode() const;
	bool ToggleAircraftSpeedBrake();
	bool ToggleAircraftArrestingHook();
	bool ToggleAircraftCanopy();
	bool ToggleAircraftBoardingLadder();
	bool ToggleAircraftWingFold();
	double GetAircraftGearPosition() const;
	bool IsAircraftGearCommandDown() const;
	bool IsAircraftSpeedBrakeDeployed() const;
	bool IsAircraftHookDown() const;
	bool IsAircraftCanopyOpen() const;
	bool IsAircraftLadderDown() const;
	bool IsAircraftWingsFolded() const;
	/** Compact status line for HUD/tests (gear, flaps, brake, hook, canopy, ladder, fold). */
	FString GetAircraftSystemSummary() const;
	const FCosmAirframeControlState& GetAircraftControlState() const { return AircraftControl; }
	const FCosmAirframeSystemState& GetAircraftSystemState() const { return AircraftSys; }
	/** True while the aircraft gear carries ground load in the manual integrator. */
	bool IsAircraftGearOnGround() const { return bAircraftGearOnGround; }
	/** Gear stance pitch on flat ground (rad, positive nose-up). */
	double GetAircraftGearStancePitchRad() const { return AircraftGearStancePitchRad; }
	/** Attitude for a horizontal runway rollout with the gear stance pitch applied. */
	FQuat MakeAircraftRunwayAttitude(const FVector& SurfaceUp, const FVector& Heading) const;
	/** Vertical root-to-lowest-gear distance at the given attitude (m). */
	double GetAircraftGearSeatLiftM(const FQuat& Attitude, const FVector& SurfaceUp) const;
	/** Stand the vessel on its gear along a runway heading (local +Z = heading, +X = up). */
	void AlignToRunway(const FVector& SurfaceUp, const FVector& Heading);
	/** Lower-hull support points derived from the active parts' collision proxies. */
	const TArray<FVector>& GetHullContactPointsLocalM() const { return HullContactPointsLocalM; }
	FCosmContactMaterial GetHullContactMaterial() const { return HullContactMaterial; }
	FCosmContactMaterial GetLegContactMaterial() const { return LegContactMaterial; }
	/** Active contact points in the last S25 contact step (1 for legacy plane). */
	int32 GetLastContactPointCount() const { return LastContactPointCount; }
	/** True while the near-surface Chaos rigid-body compound is driving the vessel. */
	bool IsChaosSurfaceActive() const { return bChaosSurfaceActive; }
	/** Number of welded part collision shapes in the active Chaos compound. */
	int32 GetChaosSurfaceShapeCount() const;
	/** Diagnostics: pending/submitted Chaos body requests and ground hits. */
	int32 GetChaosSurfaceHitCount() const { return ChaosHitCount; }
	/** Leave the Chaos compound immediately (tests, staging, save restore). */
	void ExitChaosSurface();
	/** Forces the launch clamp to release on the next step. */
	void ReleaseLaunchClamp() { bLaunchClampReleased = true; }
	bool IsLaunchClamped() const { return bHasLaunchPadSupport && !bLaunchClampReleased; }
	/** Forces the last integration step applied, per part and source. */
	const CosmStructure::FCosmAppliedStepLoads& GetAppliedStepLoads() const { return LastAppliedStepLoads; }
	/** The step's authoritative force ledger, in vessel-local metres and newtons. */
	const CosmStructure::FCosmForceLedger& GetForceLedger() const { return ForceLedger; }
	const TArray<CosmStructure::FCosmPartForceRecord>& GetStepForceRecords() const { return ForceLedger.Rows; }

	/**
	 * Authoritative joint loads for the current step, built from the force
	 * ledger plus per-part gravity and rotational inertia demand.
	 */
	bool ComputeLedgerSectionLoads(TArray<CosmStructure::FCosmSectionLoad>& OutLoads) const;
	/** Joint loads for the crush deceleration field of a surface impact. */
	void ComputeImpactSectionLoads(const FVector& ImpactAccelLocalMps2,
		TArray<CosmStructure::FCosmSectionLoad>& OutLoads) const;
	/**
	 * Build one capacity per part index (the rating of the joint above it).
	 * Inactive parts keep zero capacity and are ignored by the fracture check.
	 */
	void BuildJointCapacityByChild(TArray<CosmStructure::FCosmJointCapacity>& OutCapacityByChild) const;
	/**
	 * Evaluate ledger (or impact) section loads for every joint, including brace
	 * edges when the assembly has redundant supports. Returns false when the hull
	 * has no structure to judge; otherwise fills every edge above Limit into
	 * OutFailedEdgeIndices (indexes into StructureGraph.Joints) and the worst
	 * utilization overall.
	 */
	bool FindOverloadedJoints(bool bImpact, const FVector& ImpactAccelLocalMps2, double Limit,
		TArray<CosmStructure::FCosmSectionLoad>& OutLoads,
		TArray<CosmStructure::FCosmEdgeLoad>& OutEdgeLoads,
		TArray<int32>& OutFailedEdgeIndices, double& OutMaxUtilization) const;

	/** S27: per-edge capacity using StrengthN plus optional shear/bending/torsion overrides. */
	void BuildJointCapacityByEdge(TArray<CosmStructure::FCosmJointCapacity>& OutCapacities) const;
	/** S27: accumulated damage of one structural edge (0..1); 0 when out of range or disabled. */
	double GetJointDamage(int32 EdgeIndex) const;
	double GetJointDamageEnvelope(int32 EdgeIndex) const;
	bool IsJointDamageFailed(int32 EdgeIndex) const;
	int32 GetDamagedJointCount() const;
	const CosmDamage::FCosmDamageStepResult& GetLastJointDamageStep() const { return LastJointDamageStep; }
	/** Snapshot / restore of the S27 damage tracker (optional save data). */
	TArray<CosmDamage::FCosmJointDamageState> CaptureJointDamageState() const;
	bool RestoreJointDamageState(const TArray<CosmDamage::FCosmJointDamageState>& States);
	TArray<double> CaptureJointDamageArray() const;
	TArray<double> CaptureJointDamageEnvelopeArray() const;
	bool RestoreJointDamageArrays(const TArray<double>& Damage, const TArray<double>& Envelope);

	/**
	 * Compare the authoritative section loads against the legacy estimate and
	 * log both tables. Read-only diagnostics; fracture no longer depends on the
	 * legacy path.
	 */
	void DumpShadowSectionLoads(const TCHAR* Context) const;

	/**
	 * What the surviving body actually is after a fracture: mass, parts, joints, aero
	 * surface, thrust, control source and motion state. This is the record the damaged
	 * hull behaviour has been missing.
	 */
	void DumpSurvivorState(const TCHAR* Context) const;
	/** Per-actor milestone trackers; shared statics would interleave between vessels. */
	struct FCosmTraceState
	{
		int32 Stage = -999;
		int32 Rails = -1;
		int32 Body = -999999;
		int32 ThrottleOn = -1;
		int32 Fault = -1;
		double LastProfileSec = -1.0e9;
	};
	FCosmTraceState TraceState;
	/** Log the surviving hull once a second for a while after a fracture. */
	double SurvivorTraceUntilSec = -1.0;
	double SurvivorTraceNextSec = 0.0;
	double GetHeatShieldCoverage() const { return HeatShieldCoverage; }
	const FCosmInertiaTensor& GetInertiaTensorLocalKgM2() const { return InertiaTensorLocalKgM2; }
	const FCosmInertiaTensor& GetInverseInertiaTensorLocalKgM2() const { return InverseInertiaTensorLocalKgM2; }
	/** Gameplay supplies terrain and deck geometry at a body-relative inertial tip (m, universe s). */
	using FFootSampler = bool (*)(UWorld*, FCosmBodyHandle, double, const FVector&, FCosmSurfaceSample&, FVector&);
	FFootSampler FootSampler = nullptr;
	using FCollisionReady = bool (*)(UWorld*, FCosmBodyHandle, const FVector&, double);
	FCollisionReady CollisionReady = nullptr;

	/** Planet spin pushed by the world layer; zero for a static body. */
	void SetBodyAngularVelocityRadPerSec(const FVector& OmegaRadPerSec) { BodyAngularVelocity = OmegaRadPerSec; }
	FVector GetBodyAngularVelocityRadPerSec() const { return BodyAngularVelocity; }
	FVector GetCenterOfMassLocalM() const { return CenterOfMassLocalM; }

	/** Authoritative manual-flight attitude; the actor transform is a rendered view. */
	FQuat GetPhysicsAttitude() const;
	/** Nose (+Z body-local) direction from GetPhysicsAttitude(). */
	FVector GetPhysicsUpVector() const;
	/** Read-only fixed-step render interpolation state (for analytics/tests). */
	double GetManualRenderAlpha() const { return ManualRenderAlpha; }
	FVector GetManualPreviousRelPosM() const { return PrevManualRelPosM; }
	FQuat GetManualPreviousAttitude() const { return PrevManualAttitude; }
	FVector GetManualRelPosM() const { return ManualBodyState.PositionM; }
	FQuat GetManualAttitude() const { return ManualBodyState.Attitude; }
	FVector GetManualLinearVelocityMps() const { return ManualBodyState.LinearVelocityMps; }
	FVector GetManualAngularVelocityWorld() const
	{
		return ManualBodyState.Attitude.RotateVector(ManualBodyState.AngularVelocityLocalRadPerSec);
	}
	/** Capsule proxy around the active stack, vessel-local axes. */
	bool BuildCollisionCapsuleLocal(FVector& OutA, FVector& OutB, double& OutRadiusM) const;
	/** Impulse at a point given relative to the vessel reference origin, in inertial axes. */
	void ApplyCollisionImpulseAtRelativePointWorld(const FVector& ImpulseWorldNs, const FVector& PointRelWorldM);
	/** Collision separation correction on the manual reference origin (body-relative axes). */
	void TranslateManualRelative(const FVector& DeltaRelWorldM);
	/** A physical impact wakes a parked hull so it can respond and later lift off. */
	void WakeForRigidBodyCollision();

	/**
	 * Skip hull/hull or hull/debris contact against a just-separated partner
	 * until the separation impulse has cleared their initial capsule overlap.
	 */
	void SetSeparationCollisionGrace(const AActor* Partner, double GraceSec);
	bool IsSeparatingFrom(const AActor* Partner, double NowSec) const;

	/** Engine gimbal command: X/Y lateral tilt tangent (toward +X/+Y), Z roll
	 *  tangent applied tangentially on offset engines; magnitudes approximate radians. */
	const FVector& GetEngineGimbalDeflectionRad() const { return EngineGimbalDeflectionRad; }
	/** Vessel-local thrust direction of one engine after gimbal deflection. */
	FVector GetEngineNozzleDirectionLocal(int32 PartIndex) const;
	/** Vessel-local thrust application / nozzle pivot point of one engine mount. */
	FVector GetEnginePivotLocalM(int32 PartIndex) const;
	/** Commanded body rate from the last attitude control step (rad/s, local). */
	const FVector& GetLastRateCommandLocalRad() const { return LastRateCommandLocalRad; }

	/**
	 * Shift the vessel reference origin to its current wet centre of mass.
	 * Local part/visual transforms move by -C, while actor/reference position
	 * and velocity move by +R*C and +R*(omega x C) so world geometry and the
	 * centre-of-mass motion are unchanged. Returns the old local centre.
	 */
	FVector RecenterReferenceOriginToCenterOfMass();

	/** Body-relative velocity used by saves, handoff and separation recoil. */
	void AddBodyRelativeVelocity(const FVector& DeltaRelMps);
	/** Request a timed pulse in vessel-local axes (+Z along the stack), magnitude 0..1. */
	bool RequestRcsPulse(const FVector& LocalTranslation, double DurationSec, bool bBalance);
	/**
	 * Held pilot translation in vessel-local axes (+X forward, +Y right, +Z up),
	 * magnitude clamped to 1. Zero releases the command; a timed pulse is unaffected.
	 * Returns true while a non-zero command is held. Requires the RCS master switch.
	 */
	bool SetRcsTranslationInput(const FVector& LocalTranslation, bool bBalance = true);
	bool HasRcsTranslationInput() const { return !RcsTranslationInput.IsNearlyZero(); }
	/** Current held pilot translation command in vessel-local axes (zero when released). */
	const FVector& GetRcsTranslationInput() const { return RcsTranslationInput; }
	void StopRcs()
	{
		RcsRemainingSec = 0.0;
		RcsTranslation = FVector::ZeroVector;
		RcsTranslationInput = FVector::ZeroVector;
		LastRcsStepFraction = 0.0;
	}
	double GetTotalActiveFuelKg() const
	{
		double Total = 0.0;
		for (int32 Index = CurrentStage; Index < StageFuelKg.Num(); ++Index)
		{
			Total += StageFuelKg[Index];
		}
		return Total;
	}
	double GetCurrentStageFuelKg() const;
	double GetCurrentStageFuelCapacityKg() const;
	const TArray<double>& GetStageFuelKgArray() const { return StageFuelKg; }
	int32 GetCurrentStage() const { return CurrentStage; }
	void StageVessel() { InputStage(); }
	void CutThrottle();
	void SetPilotThrottle(double Value) { Throttle = CanOperateAfterDamage() ? FMath::Clamp(Value, 0.0, 1.0) : 0.0; }
	void ToggleManual();
	void SetVirtualThrottleAxis(float Value);
	void SetVirtualAttitude(float Roll, float Pitch, float Yaw);
	void RestoreFlightState(int32 Stage, double InFuelKg);
	void RestoreStageFuelState(int32 Stage, const TArray<double>& InStageFuelKg);
	FCosmVesselSteeringState CaptureSteeringState() const;
	void RestoreSteeringState(const FCosmVesselSteeringState& State);
	FCosmVesselRuntimeState CaptureRuntimeState() const;
	void ApplyRuntimeState(const FCosmVesselRuntimeState& State);
	void RefillAllStageFuel();

	UPROPERTY(EditAnywhere, Category = "Vessel|Performance")
	double DryMassKg = 2500.0;

	/** Visual override. Content phase: vessel/part definitions drive this; engine cube is the placeholder. */
	UPROPERTY(EditAnywhere, Category = "Vessel|Style")
	TSoftObjectPtr<UStaticMesh> MeshOverride;

	UPROPERTY(EditAnywhere, Category = "Vessel|Style")
	FVector MeshScaleM = FVector(2.0, 2.0, 6.0);

	/** Full-throttle acceleration in m/s^2 (legacy single-mesh vessels only). */
	UPROPERTY(EditAnywhere, Category = "Vessel|Performance")
	double MaxThrustAccelMps2 = 45.0;

	UFUNCTION(BlueprintPure, Category = "Vessel")
	bool IsOnRails() const { return bOnRails; }

	/** Deep-space analytic coast: hide the mesh and remove collision/physics. */
	void SetDeepSpacePointMass(bool bEnabled);
	bool IsDeepSpacePointMass() const { return bDeepSpacePointMass; }

	UFUNCTION(BlueprintPure, Category = "Vessel")
	double GetThrottle() const { return Throttle; }

	UFUNCTION(BlueprintPure, Category = "Vessel")
	FVector GetUniversePosMeters() const { return UniPosM; }

	UFUNCTION(BlueprintPure, Category = "Vessel")
	FVector GetUniverseVelMps() const { return UniVelMps; }

	/** Demo/QA: add a visible, non-structural X-band antenna to the stock ship. */
	void AttachSignalTestAntenna();
	bool HasSignalTestAntenna() const { return bHasSignalTestAntenna; }
	FCosmAntennaSpec GetSignalTestAntennaSpec() const;
	FCosmBodyHandle GetVelocityReferenceBody() const { return bOnRails ? RailsParent : ManualBody; }
	const FGuid& GetPersistentId() const { return PersistentId; }
	void RestorePersistentId(const FGuid& SavedId) { PersistentId = SavedId; }

	/** Current osculating orbit: rails elements, or determined from state. False = escape/unbound. */
	UFUNCTION(BlueprintPure, Category = "Vessel")
	bool GetOrbitElements(FOrbitalElements& OutElements, FCosmBodyHandle& OutParent) const;

	/** True when the craft is sitting on its ground contact plane with
	 *  near-zero body-relative speed and no thrust. */
	bool IsRestingOnGround(const FCosmBodyInfo& Info) const;
	bool IsManualControlOverride() const { return bManualControlOverride; }

	/**
	 * Separated stage / hull section kept on the manual rigid-body integrator
	 * (gravity, inertia, thrust torque, capsule collisions and the near-surface
	 * Chaos compound) while it stays inside the player's physics range and the
	 * warp rate is at most 4x. Cleared automatically when the piece is handed
	 * back to its analytic rails conic or settles asleep on the ground.
	 */
	bool IsDetachedRigidBody() const { return bDetachedRigidBody; }
	void ActivateDetachedRigidBody() { bDetachedRigidBody = true; DetachedRestTimeSec = 0.0; }
	void DeactivateDetachedRigidBody() { bDetachedRigidBody = false; DetachedRestTimeSec = 0.0; }

	/** KSP-style SAS: hold attitude or track prograde/radial/normal/node. */
	void ToggleSas();
	void CycleSasMode();
	bool IsSasEnabled() const { return SasMode != ECosmVesselSasMode::Off; }
	ECosmVesselSasMode GetSasMode() const { return SasMode; }
	FString GetSasModeName() const;
	/** Latest applied automation command (guidance direction + absolute throttle target). */
	const FCosmVesselAutomationCommand& GetAutomationCommand() const { return AutomationCommand; }
	/** Actual thrust applied on the last physics step (N). */
	double GetLastAppliedThrustN() const { return LastAppliedThrustN; }
	/**
	 * Thrust ratio of an air-breathing engine rated at static sea level:
	 * ambient density ratio (rho / rho0) times a turbofan Mach table (fixed-inlet
	 * ram rise up to M~1.5, then supersonic decay). Engines with
	 * Engine.bAirBreathing apply this factor in both flight integrators.
	 */
	static double AirBreathingThrustFactor(double Mach, double DensityRatio);
	/** Hull temperature limit (K) for the thermal gauge. */
	double GetHullMaxTemperatureK() const { return HullMaxTemperatureK; }
	/** Latest ledger-backed structural utilization (0..1; 1 = joint limit). */
	double GetLastJointUtilization() const { return LastJointUtilization; }
	/** Dev/console hook: 0 off, 1 stability, 2 prograde, 3 retrograde,
	 *  4 radial out, 5 radial in, 6 normal, 7 anti-normal, 8 node,
	 *  9 anti-node, 10 target, 11 anti-target. */
	void SetSasMode(int32 Mode);

	/** P1 attitude pipeline: rotate through torque + rate integration instead of
	 *  writing the actor rotation. The authority is synthetic until gimbal/CMG/RCS
	 *  limits land, so handling stays identical to the kinematic slew. */
	void SetTorqueAttitudeEnabled(bool bEnabled) { bTorqueAttitude = bEnabled; }
	bool IsTorqueAttitudeEnabled() const { return bTorqueAttitude; }

	/** Active maneuver-node burn direction, in the same parent-relative
	 *  inertial frame as UniVelMps. Cleared when the node is deleted. */
	void SetSasNodeTarget(const FVector& Direction, bool bHasTarget);

	/** Direction to the selected navigation target body, in the same
	 *  parent-relative inertial frame as UniVelMps. */
	void SetSasTargetDirection(const FVector& Direction, bool bHasTarget);

	/** Spawn helper: place into universe space with an initial state.
	 *  InStateTimeSec is the universe time the state belongs to (optional). */
	void InitializeInUniverse(
		const FVector& InUniPosM, const FVector& InUniVelMps,
		double InStateTimeSec = -1.0);

	/** Universe time stamp for the current UniPosM/UniVelMps state. */
	double GetStateUniverseTimeSec() const { return LastStateUniverseTimeSec; }

	/** Design tool: burn to a circular orbit at the current radius. */
	bool CircularizeOrbit(FString& OutMessage);

	/** Design tool: place into a circular orbit at the given surface altitude. */
	bool SetCircularOrbit(double AltitudeM, FString& OutMessage);

	/** Seamless descent: place the body on the surface patch and zero velocity. */
	void SnapToWorldPosition(const FVector& WorldCm);

	/** Authoritative universe-space teleport (double-precision state + actor). */
	void SetUniverseState(const FVector& NewUniPosM, const FVector& NewVelMps);

	/** Set the manual physics state in the body-relative frame. This is the
	 *  landing/contact path: it avoids absolute-space body-motion drift. */
	void SetBodyRelativeState(
		const FCosmBodyHandle& Body,
		const FVector& RelPosM,
		const FVector& RelVelMps);

	/** Authoritative state in a body's frame. In manual flight this returns
	 *  the integrator's own body-relative state, not a stale absolute position
	 *  differenced against a body center that has since moved on rails. */
	bool GetBodyRelativeState(
		const FCosmBodyHandle& Body,
		FVector& OutRelPosM,
		FVector& OutRelVelMps) const;
	/** Body-relative inertial speed (the HUD's orbital speed). */
	double GetOrbitalSpeedMps() const;
	/** Speed over the co-rotating ground (orbital velocity minus body spin). */
	double GetSurfaceSpeedMps() const;
	/** Parent-centred state at a common epoch. Manual flight permits interpolation/extrapolation over one short physics interval. */
	bool SampleFlightState(FCosmBodyHandle Parent, double EpochSec, FVector& PositionM, FVector& VelocityMps) const;

	/** Force a stable analytic orbit (used by the launch insertion handoff). */
	/** Explicit-parent rails write used by the system transfer planner. The
	 *  position may be just outside a child SOI; the caller has already chosen
	 *  the patched-conic center. */
	bool ForceRailsStateAround(
		const FCosmBodyHandle& BodyHandle,
		const FVector& InUniPosM,
		const FVector& InRelVelMps);
	bool ForceRailsState(const FVector& InUniPosM, const FVector& InUniVelMps);

	/** Dev: drop the vessel toward the current sub-point with zero velocity. */
	bool DropAtAltitude(double AltitudeM, FString& OutMessage);

	/** Player controller supplies the true local-tile/PQS height above ground. */
	void SetCameraGroundClearanceM(double InClearanceM) { CameraGroundClearanceM = InClearanceM; }
	/** Mouse-wheel zoom entry point (the controller owns the wheel axis). */
	void AddCameraZoom(float Steps);
	/** Centre of the active stack in UE world centimetres. */
	FVector GetStructureCenterWorldCm() const;

	/** Keep the rendered camera above the planet surface (world-space clamp). */
	void SetCameraWorldClamp(const FVector& CenterWorldCm, double MinRadiusCm)
	{
		CameraClampCenterWorldCm = CenterWorldCm;
		CameraClampMinRadiusCm = MinRadiusCm;
		bCameraClampValid = true;
	}
	void ClearCameraWorldClamp() { bCameraClampValid = false; }

	/** Force the spring-arm camera to an absolute view rotation (anchored
	 *  space camera). Does not rotate the rocket itself. */
	void SetAnchoredCameraRotation(const FRotator& ViewRot);

	/** Distance from the actor root to the lowest visible part of the active
	 *  stack. The controller uses this as the terrain contact offset so the
	 *  model stands on the surface instead of floating 40 m above it. */
	double GetGroundContactClearanceM() const { return GroundContactClearanceM; }
	/** Exact root-to-lowest-collider distance used to seat a fresh rollout on the pad with no overlap (no safety margin). */
	double GetGroundContactSeatReachM() const
	{
		double Reach = FMath::Max(0.0, GroundContactClearanceM - 0.5);
		for (const FVector& Tip : LegTipLocalM)
		{
			Reach = FMath::Max(Reach, -Tip.Z);
		}
		return Reach;
	}
	/** Root-to-ground distance where the active contact geometry touches flat terrain (foot reach wins when legs are fitted). */
	double GetGroundContactReachM() const
	{
		double Reach = GroundContactClearanceM;
		for (const FVector& Tip : LegTipLocalM)
		{
			Reach = FMath::Max(Reach, -Tip.Z);
		}
		return Reach;
	}
	/** Snapshot of attached-stack aerodynamics at its current attitude, using the same forces as manual flight. */
	FVector SampleAeroAcceleration(const FCosmBodyInfo& Body, double DatumAltitudeM, const FVector& AirVelocityMps,
		double MassKg, double ThrustN = 0.0, FCosmAeroResult* Result = nullptr) const;
	bool HasGroundContact() const { return bGroundContactValid; }
	double GetGroundContactRadiusM() const { return GroundContactRadiusM; }
	/** First physical contact of the hull with terrain. Site (m) and incoming velocity (m/s)
	 *  are relative to Body at the contact substep, before friction or impact correction. */
	DECLARE_MULTICAST_DELEGATE_FourParams(FOnTerrainContact, AVessel&, FCosmBodyHandle, const FVector&, const FVector&);
	FOnTerrainContact OnTerrainContact;

	/** Terrain contact spring for the manual double-precision flight. */
	void SetGroundContact(FCosmBodyHandle Body, double GroundRadiusM, double ContactOffsetM)
	{
		if (bGroundContactValid && GroundContactBody != Body) { ClearGroundContact(); }
		if (bHasLaunchPadSupport)
		{
			// Keep the authored pad plane until the hull clears both supports.
			const double ReleaseRadiusM = FMath::Max(GroundContactRadiusM + 0.25, GroundRadiusM + ContactOffsetM);
			if (ManualBodyState.PositionM.SizeSquared() < FMath::Square(ReleaseRadiusM)) { return; }
			bHasLaunchPadSupport = false;
		}
		// A supplied plane (including one restored from a save) is already fresh.
		LastContactRadiusSampleSec = LastStateUniverseTimeSec;
		GroundContactBody = Body;
		GroundContactRadiusM = GroundRadiusM;
		GroundContactOffsetM = ContactOffsetM;
		bGroundContactValid = true;
	}
	void SetLaunchPadContact(FCosmBodyHandle Body, double PadRootRadiusM)
	{
		ClearGroundContact();
		SetGroundContact(Body, PadRootRadiusM, 0.0);
		bHasLaunchPadSupport = true;
		bLaunchClampReleased = false;
	}
	void ClearGroundContact()
	{
		if (bChaosSurfaceActive) { ExitChaosSurface(); }
		bGroundContactValid = false;
		bHasLaunchPadSupport = false;
		bTouchingTerrain = false;
		LastTerrainContactMps.Reset();
		LastSurfaceContactMps.Reset();
		ManualContactCache.Reset();
	}

	/** Freeze the manual integrator while resting on the ground (wake on throttle). */
	void SetLandedSleep(bool bSleep) { bLandedSleep = bSleep; }
	/** Body-fixed anchor while parked; null when the vessel is not attached. */
	const FCosmSurfaceAttachment* GetSurfaceAttachment() const
	{
		return SurfaceAttachment.IsSet() ? &SurfaceAttachment.GetValue() : nullptr;
	}
	bool IsSurfaceAttached() const { return SurfaceAttachment.IsSet(); }
	/** Re-seat a saved anchor so a restored park keeps its ground point. */
	void RestoreSurfaceAttachment(const FCosmSurfaceAttachment& Anchor) { SurfaceAttachment = Anchor; }
	bool IsLandedSleeping() const { return bLandedSleep; }

	/** Map view remote control: possession changes must not cancel manual
	 *  flight or cut an engine burn. */
	void SetRemoteControlActive(bool bActive);
	void SetAutomationCommand(const FCosmVesselAutomationCommand& Command) { AutomationCommand = Command; }

	/** Touchdown: stand the stack on the local radial up so throttle produces
	 *  vertical thrust instead of sliding along the ground. */
	void AlignToLaunchPad(const FVector& SurfaceUp, const FVector& ForwardRef);

	virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaTime) override;
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;
	virtual void PossessedBy(AController* NewController) override;
	virtual void UnPossessed() override;

protected:
	// Input handlers (legacy axis/action bindings; Enhanced Input swap is a content task).
	void InputThrottleAxis(float Val);
	void InputYaw(float Val);
	void InputPitch(float Val);
	void InputRoll(float Val);
	void InputCutThrottle();
	void InputStage();
	void InputToggleManual();
	void InputToggleSas();
	void InputCycleSas();
	void InputCameraZoom(float Val);

	void UpdateModes(double AltM, double AtmTopM);
	void UpdateCameraForAltitude(double AltM);
	void SetFirstPersonCamera(bool bEnabled);
	void UpdateCameraStructureCenter();
	void ApplySas(double DeltaSeconds);
	/** Build this step's target attitude. False = no SAS demand (off, landed, pilot). */
	bool BuildAttitudeDemand(double DeltaSeconds, FCosmVesselAttitudeDemand& OutDemand);
	/** Drive engine nozzles from directional input and slew back to centre. */
	void UpdateEngineGimbal(double DeltaSeconds);
	/** Pilot stick rates mapped to physical body axes (aircraft: X yaw, Y pitch, Z roll). */
	FVector PilotRateCommandLocal(double Roll, double Pitch, double Yaw,
		double RollRateRadPerSec, double PitchRateRadPerSec, double YawRateRadPerSec) const;
	/** Vessel-local thrust direction for one gimballing engine mount. */
	FVector ComputeEngineThrustDirectionLocal(double EngineRangeRad, const FVector& MountLocalM) const;
	/** Deflection tangent that aligns the active engine thrust line through the wet centre of mass. */
	FVector ComputeEngineTrimDeflectionLocal() const;
	/** Deflection tangent that makes the active engine thrust produce DesiredThrustTorqueNm about the wet centre. */
	FVector SolveEngineThrustTorqueDeflectionLocal(const FVector& DesiredThrustTorqueNm) const;
	/** Apply gimbal tilt and update shared exhaust batches for the firing stage. */
	void UpdateEngineVisuals(double TimeSec);
	/** P1 torque path: turn SAS/pilot demand into actuator torque for this substep. */
	void StepAttitudeControl(double DeltaSeconds, FVector& InOutTorqueNm, FVector* OutRcsNm = nullptr);
	void LeaveRailsNow();
	void AdvanceRails();
	friend class FCosmThermalEntryFlightTest;
	friend class FCosmAeroIntegrationTest;
	friend class FCosmVesselLayoutTest;
	friend class FCosmDockedAblationTest;
	void IntegrateManualFlight(double DeltaSeconds);
	bool ShouldUseChaosSurface() const;
	bool IsWithinDetachedPhysicsRange() const;
	void RefreshBackgroundGroundContact(const FCosmBodyInfo& Info, double EpochSec, double AltAboveDatumM);
	void EnterChaosSurface();
	void TickChaosSurface(double DeltaSeconds);
	void SyncManualStateFromChaos();
	/** Frame-rotation terms for the near-surface Chaos bridge, relative to this
	 *  vessel's ManualBody inertial frame (valid even when the origin anchor is
	 *  another body): origin velocity (FrameVel), fictitious acceleration of the
	 *  co-rotating origin, anchor body spin, co-rotating offset A = R*C_rot and
	 *  anchor-vs-vessel body-centre velocity difference. */
	void ComputeChaosFrameTerms(const FCosmBodyInfo& Info, double EpochSec,
		FVector& OutFrameVelMps, FVector& OutFictitiousAccelMps2,
		FVector& OutFrameOmegaRadS, FVector& OutFrameCoRotOffsetM,
		FVector& OutFrameBodyVelDiffMps) const;
	void ReleaseLaunchClampInternal();
	void SyncManualFrameFromUniverse();
	void AdoptExternalActorAttitude();
	/** Register/cancel a universe-clock event at the next atmosphere-boundary
	 *  crossing of the current rail conic, so high warp stops exactly there. */
	void UpdateWarpBoundaryEvent();
	void ClearWarpBoundaryEvent();
	void ResetManualClockAndInterpolation();
	void PublishManualRenderTransform(double Alpha);
	void BuildModularAssembly(bool bStageReleased = false);
	void RebuildPartModules();
	void ApplyStats();
	void BuildMassDistributions();
	double GetStageFillFraction(int32 Stage) const;
	void UpdatePhysicsMass();
	void IncludeDockedMass(FCosmMassDistribution& Wet) const;
	void FollowDockHost();
	struct FDockedHull
	{
		FCosmDockingJoint Joint;
		TWeakObjectPtr<AVessel> Guest;
	};
	TWeakObjectPtr<AVessel> DockHost;
	TArray<FDockedHull> DockedHulls;
	const FDockedHull* FindGuestJoint() const;
	FCosmElectricalBus ElectricalBus;
	double LastElectricalEpochSec = -1.0;
	FVector LastElectricalPosM = FVector::ZeroVector;
	bool bHasElectricalPos = false;
	double PoweredRcsSec = 0.0;
	void AdvanceElectricalBus(double UniverseTimeSec);
	void ResetHullSystems();
	void ApplyContactDamage(const FVector& IncomingMps);
	void ResolveStructuralFailure(bool bOverheated, const FVector& ImpactAccelLocalMps2 = FVector::ZeroVector,
		const TArray<int32>* PrecomputedFailedEdges = nullptr);
	/** S27 damage tracker: sync size/topology, reset on graph change, run sustained or impulse update. */
	void EnsureJointDamageTopology();
	bool UseDamageWindow() const;
	bool UpdateJointDamage(bool bImpulse, double DtSec, const TArray<CosmStructure::FCosmEdgeLoad>& EdgeLoads,
		TArray<int32>& OutFailedEdges);
	CosmDamage::FCosmDamageTracker JointDamageTracker;
	CosmDamage::FCosmDamageStepResult LastJointDamageStep;
	TArray<CosmStructure::FCosmJointCapacity> JointDamageCapacities;
	uint32 JointDamageTopologyHash = 0;
	TOptional<FVector> LastTerrainContactMps;
	TOptional<FVector> LastSurfaceContactMps;
	double CrashToleranceMps = 8.0;
	TOptional<FVector> PendingImpactFeedback;
	bool bImpactDamage = false;
	bool bHasCommandPart = false;
	TOptional<double> LastSplitError;
	/** Failed primary joints in the last fracture, for diagnostics and regression tests. */
	int32 LastFractureJointCount = 0;
	/** Detached multi-part components converted to independent vessels in the last fracture. */
	int32 LastDetachedVesselCount = 0;
	double ImpactSpeedMps = 0.0;
	/** Universe time of the last impact-damage trigger; debounces terrain chatter. */
	double LastImpactDamageTimeSec = -1.0e9;
	void UpdateDebugHud(double AltM, const FCosmBodyInfo& Info);

	bool bOnRails = false;
	/** Previous frame's rails state, used only for perf transition events. */
	bool bLastPerfOnRails = false;
	/** Fixed-step clock, interpolation state and universe clock of the last manual frame. */
	FCosmVesselFixedStepClock ManualStepClock;
	double ManualRenderAlpha = 0.0;
	double LastTickUniverseTimeSec = -1.0;
	FVector PrevManualRelPosM = FVector::ZeroVector;
	FQuat PrevManualAttitude = FQuat::Identity;
	FQuat LastPublishedAttitude = FQuat::Identity;
	bool bManualAttitudeValid = false;
	/** True while the deep-space point-mass LOD is active (no mesh/collision). */
	bool bDeepSpacePointMass = false;
	bool bManualControlOverride = false;
	/** True while a separated stage is simulated as a physical rigid body near the player. */
	bool bDetachedRigidBody = false;
	/** Accumulated time a detached rigid body has been resting on the ground. */
	double DetachedRestTimeSec = 0.0;
	/** True when high warp hands this manual craft to analytic rails. */
	bool bAutoWarpRails = false;
	/** Clock event at the next rail-exit/atmosphere boundary crossing. */
	uint64 WarpBoundaryEventHandle = 0;
	bool bRemoteControlActive = false;
	ECosmVesselSasMode SasMode = ECosmVesselSasMode::Off;
	/** Route attitude through the torque pipeline (see StepAttitudeControl). */
	bool bTorqueAttitude = true;
	FRotator SasHoldRotation = FRotator::ZeroRotator;
	FVector SasNodeDirection = FVector::ZeroVector;
	/** Last non-zero velocity direction used by prograde/retrograde SAS near zero speed. */
	FVector SasLastProgradeDirection = FVector::ZeroVector;
	bool bSasNodeTargetValid = false;
	FVector SasTargetDirection = FVector::ZeroVector;
	bool bSasTargetValid = false;
	double Throttle = 0.0;
	double ThrottleRate = 0.0;
	float YawInput = 0.0f;
	float PitchInput = 0.0f;
	float RollInput = 0.0f;
	float VirtualThrottleAxis = 0.0f;
	float VirtualYawInput = 0.0f;
	float VirtualPitchInput = 0.0f;
	float VirtualRollInput = 0.0f;

	FCosmBodyHandle SoiBody;
	FCosmBodyHandle RailsParent;
	FOrbitalElements RailsElements;

	CosmRocketFx::FEnginePlumes EnginePlumes;
	CosmRocketFx::FEnginePlumes RcsPlumes;
	TArray<float, TInlineAllocator<16>> RcsGlow;
	void UpdateRcsVisuals(double TimeSec);
	TMap<int32, CosmVesselAssembler::FEngineVisual> EngineMeshByPart;
	TArray<CosmRocketFx::FExhaust> EngineExhausts;
	UPROPERTY(Transient)
	TObjectPtr<class UProceduralMeshComponent> FlightVapor;
	double VaporNextUpdate = 0.;
	void UpdateFlightVapor(bool bActive);
	void DrawPartLoads(int32 Mode) const;
	double CameraShakePhase = 0.0;
	double LastVesselLogTime = -100.0;
	/**
	 * Universe time that UniPosM/UniVelMps correspond to. Rails elements are
	 * always built against this stamp, never against "now", otherwise a mode
	 * change (or a newly spawned child) starts its conic one frame stale and
	 * visibly snaps relative to the other vessel.
	 */
	double LastStateUniverseTimeSec = -1.0;
	double StageFlashUntil = -1000.0;
	double CameraGroundClearanceM = 1.0e9;
	/** Mouse-wheel zoom multiplier applied on top of the altitude boom length. */
	double CameraZoom = 1.0;
	bool bFirstPersonCamera = false;
	bool bCameraClampValid = false;
	FVector CameraClampCenterWorldCm = FVector::ZeroVector;
	double CameraClampMinRadiusCm = 0.0;
	bool bGroundContactValid = false;
	bool bHasLaunchPadSupport = false;
	bool bTouchingTerrain = false;
	FCosmVesselAutomationCommand AutomationCommand;
	FCosmBodyHandle GroundContactBody;
	double GroundContactRadiusM = 0.0;
	double GroundContactOffsetM = 0.0;
	bool bLandedSleep = false;
	/**
	 * Body-fixed anchor while a parked vessel rides a spinning body. Set when the
	 * vessel falls asleep, cleared on wake; the anchor, not the actor, is the
	 * authoritative state in that mode.
	 */
	TOptional<FCosmSurfaceAttachment> SurfaceAttachment;
	/** Last epoch the ground contact radius was re-sampled on a spinning body. */
	double LastContactRadiusSampleSec = -1.0;
	bool bNearClipAdjusted = false;
	/** Local-space centre of the current active (not jettisoned) parts. */
	FVector CameraStructureCenterCm = FVector::ZeroVector;

	/** Manual flight is integrated in this body-relative frame (double). */
	FCosmBodyHandle ManualBody;
	/** Scratch buffer follows AeroParts, never shared with trajectory predictions. */
	TArray<FVector> AeroForcesLocalN;
	TArray<FVector> AeroPointsLocalM;
	FCosmAeroFlow MakeAeroFlow(const FCosmAirSample& Air, const FVector& AirVelocityMps,
		const FQuat& Attitude, const FVector& CenterM, double MassKg, double ThrustN) const;
	void ApplyAeroLoads(const FCosmAeroFlow& Flow, const FQuat& Attitude, bool bChaos);
	FCosmMassDistribution DryMassDistribution;
	double PayloadMassKg = 0.0;
	int32 PayloadMount = INDEX_NONE;
	TArray<FCosmMassDistribution> StageFuelDistributions;
	mutable TArray<FCosmPartMassState> PartMassStates;
	mutable bool bPartMassStatesDirty = true;
	/** Full tensor and its filtered inverse; the diagonal below is a view. */
	FCosmInertiaTensor InertiaTensorLocalKgM2;
	FCosmInertiaTensor InverseInertiaTensorLocalKgM2;
	FVector InertiaDiagonalLocalKgM2 = FVector(1.0);
	/** Actuator cache rebuilt on every assembly/stage change. */
	FCosmActuatorAuthority LastActuatorAuthority;
	/** Contact topology rebuilt with the assembly; the authority for subtree cuts. */
	CosmStructure::FCosmGraph StructureGraph;
	FVector WheelMomentumNms = FVector::ZeroVector;
	FVector LastAttitudeTorqueLocalNm = FVector::ZeroVector;
	FVector LastRateCommandLocalRad = FVector::ZeroVector;
	/** Engine nozzle command: X/Y lateral tilt, Z tangential roll (radians). */
	FVector EngineGimbalDeflectionRad = FVector::ZeroVector;
	/** SAS-off release damping window: armed while the pilot holds attitude input. */
	double SasOffReleaseDampTimeSec = 0.0;
	// Stage/assembly layout only. Mount transforms, fuel, inertia and applied forces remain live.
	TArray<int32> StageEngineIndices;
	TArray<int32> GimbalMeshIndices;
	bool bAirBreathingStage = false;
	double InstalledWheelTorqueNm = 0.0;
	double InstalledWheelMomentumNms = 0.0;
	double CachedGimbalRangeRad = 0.0;
	double CachedGimbalRateRadPerSec = 0.0;
	double CachedWheelTorqueNm = 0.0;
	double CachedWheelMomentumNms = 0.0;
	/** Just-separated hull we must not collide with until the gap opens. */
	TWeakObjectPtr<AActor> SeparationIgnoreActor;
	double SeparationIgnoreUntilUniverseSec = -1.0;
	double LastAppliedThrustN = 0.0;
	/** Hull-local engine thrust from the last step (gimbal authority input). */
	double LastHostEngineThrustN = 0.0;
	ECosmEngineControlMode EngineControlMode = ECosmEngineControlMode::Auto;
	bool bHullEngineEnabled = true;
	bool bAutoTransferFuel = false;
	bool bAutoTransferPower = false;
	/** Effective throttle for a docked guest's engine plume visuals. */
	double DockedVisualThrottle = 0.0;
	struct FStackEngineGroup
	{
		AVessel* HullOwner = nullptr;
		bool bHost = false;
		FVector OffsetLocalM = FVector::ZeroVector;
		FQuat RotationLocal = FQuat::Identity;
		double MaxThrustN = 0.0;
		double IspSec = 300.0;
		double FuelKg = 0.0;
		double FuelCapacityKg = 0.0;
		bool bOperational = false;
		FVector ForceFullLocalN = FVector::ZeroVector;
	};
	struct FStackEngineStepResult
	{
		FVector ForceLocalN = FVector::ZeroVector;
		FVector TorqueLocalNm = FVector::ZeroVector;
		double NetThrustN = 0.0;
		double HostThrustN = 0.0;
		bool bAnyCapability = false;
	};
	void GatherStackEngineGroups(TArray<FStackEngineGroup>& Out) const;
	static void ComputeStackEngineWeights(const TArray<FStackEngineGroup>& Groups,
		ECosmEngineControlMode Mode, TArray<double>& OutWeights);
	void ComputeStackEngineThrust(double SimDt, double InThrottle, const FCosmBodyInfo& Info, double AltM,
		const FCosmAirSample& Air, const FVector& AirRelativeVelMps, const FVector& CenterLocalM,
		FStackEngineStepResult& Out, TArray<FVector>* OutChaosMountPointsLocalM = nullptr,
		TArray<FVector>* OutChaosForcesLocalN = nullptr);
	void SettleDockedResourceTransfer();
	/** Loads applied in the last integration step, before any failure handling. */
	CosmStructure::FCosmAppliedStepLoads LastAppliedStepLoads;
	/**
	 * Every force this step applied, in the vessel-local solver frame (metres,
	 * newtons, N*m). Rebuilt each step; linear and angular integration and the
	 * structural pass read the same ledger instead of re-deriving loads.
	 */
	CosmStructure::FCosmForceLedger ForceLedger;
	void RecordStepForce(int32 Index, CosmStructure::ECosmLoadSource Source, FVector PointM, FVector ForceN,
		double MassFlowKgPerSec = 0.0);
	void RecordVesselForce(CosmStructure::ECosmLoadSource Source, FVector PointM, FVector ForceN,
		FVector TorqueNm = FVector::ZeroVector);
	void ComputeSectionLoadsInternal(bool bImpact, const FVector& ImpactAccelLocalMps2,
		TArray<CosmStructure::FCosmSectionLoad>& OutLoads,
		TArray<CosmStructure::FCosmEdgeLoad>* OutEdgeLoads = nullptr) const;
	/** Record the structural utilization gauge (implemented beside the perf handles). */
	void SetMaxJointUtilizationGauge(double Value) const;
	/** Mirrors the perf gauge so the visualization snapshot can read it cheaply. */
	mutable double LastJointUtilization = 0.0;
	FVector StepGravityLocal = FVector::ZeroVector;
	FVector StepAccelerationLocal = FVector::ZeroVector;
	FVector StepAlphaLocal = FVector::ZeroVector;
	FVector StepOmegaLocal = FVector::ZeroVector;
	FVector StepOriginLocal = FVector::ZeroVector;
	/** Part index that owns each leg tip, parallel to LegTipLocalM. */
	TArray<int32> LegTipPartIndex;
	/** Accumulates simulated time between cosm.ActuatorTrace lines. */
	double ActuatorTraceAccumSec = 0.0;
	double ParachuteAreaM2 = 0.0;
	int32 ActiveLegCount = 0;
	/** Tip of every installed leg in vessel space, for multi-point contact. */
	TArray<FVector> LegTipLocalM;
	/** Aircraft wheel gear state (part-local points transformed to vessel space). */
	bool bAircraftCraft = false;
	bool bAircraftGear = false;
	bool bAircraftGearOnGround = false;
	double AircraftGearStancePitchRad = 0.0;
	double AircraftGearRollingFriction = 0.04;
	double AircraftGearBrakeFriction = 0.35;
	double AircraftGearWheelRadiusM = 0.28;
	/** Vessel-local aircraft gear tips plus part axes for the procedural visuals. */
	TArray<FVector> AircraftGearPointsLocalM;
	TArray<FVector> AircraftGearUpLocalM;
	TArray<FVector> AircraftGearAxleLocalM;
	TArray<double> AircraftGearStrutLengthM;
	/** Procedural strut/wheel visuals attached under BodyMesh while the gear is down. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> AircraftGearVisuals;
	bool bAircraftGearVisualsShown = false;
	void RebuildAircraftGearVisuals();
	void UpdateAircraftGearVisuals();
	/** F/A-18D flight-control surfaces, gear/door sequencing and secondary systems. */
	void ResetAircraftSystemsState();
	void UpdateAircraftSystems(double DeltaSeconds);
	bool AreAircraftWheelsUsable() const;
	void CommandAircraftPrimaryControls(const FVector& DesiredTorqueNm, double DeltaSeconds, double PitchGate);
	/** Articulated visual meshes attached under the single-piece aircraft base component. */
	void DestroyAircraftArticulationVisuals();
	void RebuildAircraftArticulationVisuals();
	void UpdateAircraftArticulationVisuals();
	bool bAircraftFCS = false;
	bool bAircraftSystemsNeedReset = true;
	FCosmAirframeControlState AircraftControl;
	FCosmAirframeSystemState AircraftSys;
	bool bArticulatedAircraft = false;
	TWeakObjectPtr<UStaticMeshComponent> AircraftArticulationPartMesh;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> AircraftArticulationRoot = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> AircraftArticulationComps;
	TArray<uint8> AircraftArticulationChannels;
	TArray<int32> AircraftArticulationDesc;
	TArray<double> AircraftArticulationApplied;
	double BellyClearanceM = 0.0;
	/** Lower-hull support points (part proxy corners) for multipoint terrain contact. */
	TArray<FVector> HullContactCornersLocalM;
	TArray<FVector> HullContactPointsLocalM;
	double HullContactMarginM = 0.0;
	FCosmContactMaterial HullContactMaterial;
	FCosmContactMaterial LegContactMaterial;
	int32 LastContactPointCount = 0;
	struct FImpactSample
	{
		double Time;
		FString Text;
	};
	TArray<FImpactSample> ImpactHistory;
	double ImpactTraceEndSec = -1.0;
	double LastImpactSampleSec = -1.0;
	double HeatShieldCoverage = 0.0;
	FCosmVesselThermal Thermal;
	bool bBurnedOut = false;
	double ThermalFailureDelaySec = 0.0;
	void RefreshThermalGauges();
	void RebuildThermalMass();
	void RestoreThermal(const TArray<FCosmPartHeat>& Parts, double LegacyK = 300.0, double LegacyLossKg = 0.0);
	void AdvanceThermal(const FCosmAirSample& Air, const FVector& AirRelativeLocalMps, double ElapsedSec);
	void AdvanceThermalFlow(const FCosmAirSample& Air, const FCosmAeroFlow& Flow, const FQuat& Attitude, double ElapsedSec);
	void AdvanceOrbitalThermal(const UCosmOrbitSubsystem& Orbit, const FCosmBodyHandle& Parent,
		const FOrbitalElements& Elements, double StartSec, double ElapsedSec);
	double LastSunSampleSec = -1.0;
	FVector LastSunSamplePosM = FVector::ZeroVector;
	FCosmThermalEnvironment SunSampleWorld;
	bool TryThermalFailure();
	/** Mass burned off the shield so far, subtracted from the wet mass. */
	double AblatedMassKg = 0.0;
	double HullMaxTemperatureK = 1500.0;
	/** Canopy stage; Stowed until a drogue opens, Main once the main is out. */
	CosmRecovery::ECosmChutePhase ChutePhase = CosmRecovery::ECosmChutePhase::Stowed;
	/** Seconds spent in the current canopy phase; drives inflation. */
	double ChutePhaseSec = 0.0;
	FVector StageThrustCenterLocalM = FVector::ZeroVector;
	FVector ThrustTorqueLocalNm = FVector::ZeroVector;
	FVector EngineDeltaVMps = FVector::ZeroVector;
	TArray<FCosmRcsJet> RcsJets;
	FVector RcsTranslation = FVector::ZeroVector;
	double RcsRemainingSec = 0.0;
	bool bBalanceRcs = true;
	FVector RcsTranslationInput = FVector::ZeroVector;
	bool bBalanceRcsInput = true;
	bool bRcsEnabled = true;
	double LastRcsStepFraction = 0.0;
	FCosmRcsSolution LastRcsOutput;
	void IntegrateRcs(double SimSec, const FVector& WetCenterM, const FVector& TorqueNm);
	/** Rebuild the cached gimbal/wheel capability after an assembly or stage change. */
	void RebuildActuatorCache();
	void RefreshActuatorLimits();
	double StageThrustScale(const FCosmBodyInfo& Body, double AltM, const FCosmAirSample& Air,
		const FVector& AirRelativeVelMps) const;
	/** Rebuild the recovery cache (chute area, legs, shield coverage) after assembly changes. */
	void RebuildRecoveryCache();
	double RecoveryAltitudeM(const FCosmBodyInfo& Body, double DatumAltitudeM) const;
	/** Authority the installed actuators can produce right now (power/fuel gated). */
	FCosmActuatorAuthority BuildActuatorAuthority() const;
	/** Angular velocity of the reference body (universe axes), pushed by the world. */
	FVector BodyAngularVelocity = FVector::ZeroVector;

	/**
	 * Authoritative manual-flight rigid body: body-relative origin position,
	 * linear velocity, attitude, local angular velocity and mass properties.
	 * Actor transforms are interpolated from Prev/current for rendering.
	 */
	FCosmVesselRigidBodyState ManualBodyState;
	/** Persistent warm-start cache for terrain contact impulses (S25 solver). */
	FCosmConstraintSolverCache ManualContactCache;

	/** Near-surface Chaos rigid-body compound and its lifecycle flags. */
	UPROPERTY(Transient)
	TObjectPtr<ACosmChaosVesselBody> ChaosSurfaceBody;
	bool bChaosSurfaceActive = false;
	/** One-tick arm delay so kinematic PQS collision velocity is ready before entry. */
	bool bChaosEntryArmed = false;
	bool bChaosAssemblyDirty = false;
	bool bLaunchClampReleased = false;
	double ChaosLastHitTimeSec = -1.0e9;
	double ChaosLastSupportTimeSec = -1.0e9;
	int32 ChaosHitCount = 0;
	FVector ChaosLastUniverseOriginM = FVector::ZeroVector;
	FVector ChaosLastInfoUniPosM = FVector::ZeroVector;
	/** Co-rotating origin offset R*C_rot and frame rotation basis at the
	 *  previous Chaos tick (zero/identity when the origin anchor is not this
	 *  vessel's body). Spinning the offset by the quat step gives the frame's
	 *  normal every-frame motion, so the remainder is a real mapping shift. */
	FVector ChaosLastFrameCoRotOffsetM = FVector::ZeroVector;
	FQuat ChaosLastFrameDragQuat = FQuat::Identity;
	FIntVector ChaosLastWorldOriginLocation = FIntVector::ZeroValue;
	bool bChaosMappingValid = false;

	FVector UniPosM = FVector::ZeroVector;
	FGuid PersistentId;
	FVector UniVelMps = FVector::ZeroVector;

	/** Altitude margins (m): enter rails 10 km above atmosphere top, leave 5 km below it.
	 *  The 160 km parking orbit sits 20 km above the 140 km atmosphere, leaving a
	 *  10 km hysteresis band; using >= avoids the exactly-at-threshold flip. */
	static constexpr double EnterRailsMarginM = 10000.0;
	static constexpr double LeaveRailsMarginM = 5000.0;
};
