#pragma once

#include "CoreMinimal.h"
#include "CosmConstraintSolver.h"
#include "CosmContact.h"
#include "CosmRigidBody.h"
#include "CosmStructure.h"

/**
 * Multi-body, flexible joint and closed-loop core (S26 pure core).
 *
 * A system owns a set of rigid bodies (the S24 state), runtime joints and
 * optional contact manifolds. Rigid joints (Weld / Docking / locked
 * DecouplerLocked) are merged into composite bodies for the duration of a
 * step and unpacked afterwards, so ordinary welded vessels keep a single-body
 * fast path while flexible / hinged / braced assemblies are solved by the S25
 * sequential-impulse solver.
 *
 * No UObject, world, actor, camera or engine dependency is allowed here.
 */

/** Runtime multibody joint between two bodies of an FCosmMultibodySystem. */
struct COSMVESSEL_API FCosmMultibodyJoint
{
	int32 Id = INDEX_NONE;
	int32 BodyA = INDEX_NONE;
	int32 BodyB = INDEX_NONE;
	CosmStructure::ECosmJointType Type = CosmStructure::ECosmJointType::Weld;
	/** Anchors in each body's local frame, metres from the body reference origin. */
	FVector AnchorLocalAM = FVector::ZeroVector;
	FVector AnchorLocalBM = FVector::ZeroVector;
	/** Free rotation (revolute) or slide (prismatic) axis in each body's local frame. */
	FVector AxisLocalA = FVector::UpVector;
	FVector AxisLocalB = FVector::UpVector;
	/** Flexible joint linear and angular stiffness / damping. Angular values <= 0 fall back to the linear values. */
	double StiffnessNPerM = 0.0;
	double DampingNsPerM = 0.0;
	double AngularStiffnessNmPerRad = 0.0;
	double AngularDampingNmsPerRad = 0.0;
	/** Hinge/slide lock (locked reads as rigid) and decoupler lock state. */
	bool bLocked = true;
	/** True for redundant brace / closed-loop edges. */
	bool bClosedLoop = false;
	/** B's rest attitude expressed in A's local frame: R_B = R_A * RestRelativeRotation. */
	FQuat RestRelativeRotation = FQuat::Identity;
	/** Brace rest anchor separation (metres); negative means derive on AddJoint. */
	double RestLengthM = -1.0;

	/** True when the joint rigidly merges its two bodies into one cluster. */
	bool IsRigidClusterEdge() const
	{
		switch (Type)
		{
		case CosmStructure::ECosmJointType::Weld:
		case CosmStructure::ECosmJointType::Docking:
			return true;
		case CosmStructure::ECosmJointType::DecouplerLocked:
			return bLocked;
		default:
			return false;
		}
	}

	static FCosmMultibodyJoint MakeWeld(
		int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM = FVector::ZeroVector,
		const FVector& AnchorLocalBM = FVector::ZeroVector);

	static FCosmMultibodyJoint MakeFlexibleWeld(
		int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		double LinearStiffnessNPerM, double LinearDampingNsPerM,
		double AngularStiffnessNmPerRad = 0.0, double AngularDampingNmsPerRad = 0.0);

	static FCosmMultibodyJoint MakeRevolute(
		int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		const FVector& InAxisLocalA = FVector::UpVector,
		const FVector& InAxisLocalB = FVector::UpVector,
		bool bInLocked = false);

	static FCosmMultibodyJoint MakePrismatic(
		int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		const FVector& InAxisLocalA = FVector::UpVector,
		const FVector& InAxisLocalB = FVector::UpVector,
		bool bInLocked = false);

	static FCosmMultibodyJoint MakeSpherical(
		int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM);

	static FCosmMultibodyJoint MakeDocking(
		int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		const FQuat& InRestRelativeRotation = FQuat::Identity);

	static FCosmMultibodyJoint MakeBrace(
		int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		double InStiffnessNPerM = 0.0, double InDampingNsPerM = 0.0,
		double InRestLengthM = -1.0);
};

namespace CosmMultibody
{
	/**
	 * Apply equal and opposite impulses at a joint anchor (world impulse is
	 * ImpulseLocalANs expressed in A's local axes and applied to A; B receives
	 * the negation at its anchor). Keeps linear and (for coincident anchors)
	 * angular momentum about any fixed point.
	 */
	COSMVESSEL_API void ApplyJointReleaseImpulse(
		FCosmVesselRigidBodyState& BodyA, FCosmVesselRigidBodyState& BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		const FVector& ImpulseLocalANs);

	/** Convert a structural graph joint into a runtime multibody joint (anchors in metres). */
	COSMVESSEL_API FCosmMultibodyJoint MakeJointFromStructure(
		const CosmStructure::FCosmJoint& Joint, int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM);

	/** Total angular momentum about the solver frame origin, kg*m^2/s. */
	COSMVESSEL_API FVector BodyAngularMomentumAboutOrigin(const FCosmVesselRigidBodyState& Body);

	/** Rigid body kinetic energy (translation + rotation), joules. */
	COSMVESSEL_API double BodyKineticEnergyJ(const FCosmVesselRigidBodyState& Body);
}

/** Solver and island/sleep configuration for a multibody system. */
struct COSMVESSEL_API FCosmMultibodyOptions
{
	FCosmConstraintSolverOptions Solver;
	/** Merge Weld / Docking / locked DecouplerLocked bodies before solving. */
	bool bMergeRigidClusters = true;
	bool bEnableSleeping = true;
	double SleepLinearSpeedMps = 0.02;
	double SleepAngularSpeedRadPerSec = 0.05;
	/** Continuous low-motion time before an island sleeps, seconds. */
	double SleepDelaySec = 0.5;
	/** Passed to the solver for every working body. */
	bool bApplyAeroDamping = false;
};

struct COSMVESSEL_API FCosmMultibodyIsland
{
	/** Body indices ascending. */
	TArray<int32> Bodies;
	/** Joint indices whose endpoints both live in this island. */
	TArray<int32> Joints;
	/** Contact manifold indices touching this island. */
	TArray<int32> Contacts;
	bool bSleeping = false;
	double LowMotionSec = 0.0;
	double MaxLinearSpeedMps = 0.0;
	double MaxAngularSpeedRadPerSec = 0.0;
};

/** Per-joint constraint reaction estimated from the final substep impulses. */
struct COSMVESSEL_API FCosmJointReaction
{
	int32 JointIndex = INDEX_NONE;
	int32 JointId = INDEX_NONE;
	int32 BodyA = INDEX_NONE;
	int32 BodyB = INDEX_NONE;
	/** Force / pure couple applied to body A by this joint, world axes. */
	FVector ForceOnAWorldN = FVector::ZeroVector;
	FVector TorqueOnAWorldNm = FVector::ZeroVector;
	/** Same vectors in body A's local frame. */
	FVector ForceOnALocalN = FVector::ZeroVector;
	FVector TorqueOnALocalNm = FVector::ZeroVector;
	/** Components along the joint reference axis (brace: anchor B -> anchor A). */
	double AxialN = 0.0;
	double ShearN = 0.0;
	double BendingNm = 0.0;
	double TorsionNm = 0.0;
	/** Joint anchor on body A after the step, world metres. */
	FVector PointWorldM = FVector::ZeroVector;
	bool bActive = false;
};

/** One connected component produced by BreakJointsAndSplit. */
struct COSMVESSEL_API FCosmMultibodyComponent
{
	/** Original body indices ascending. */
	TArray<int32> Bodies;
	/** Composite rigid state in a COM-referenced cluster frame. */
	FCosmVesselRigidBodyState State;
};

struct COSMVESSEL_API FCosmMultibodySplitResult
{
	TArray<FCosmMultibodyComponent> Components;
	/** Joint indices removed (ascending). */
	TArray<int32> RemovedJoints;
	double MassError = 0.0;
	double LinearMomentumError = 0.0;
	double AngularMomentumError = 0.0;
	/** True when all three normalized errors are <= 1e-8. */
	bool bConserved = false;
};

struct COSMVESSEL_API FCosmMultibodyHandoffReport
{
	bool bStable = false;
	double MaxRelativeSpeedMps = 0.0;
	double MaxRelativeAngularSpeedRadPerSec = 0.0;
	/** Largest body position jump applied by ResumeRailsHandoff, metres. */
	double PositionCorrectionM = 0.0;
	int32 Bodies = 0;
	int32 Cycles = 0;
};

/** Per-original-body force ledger for one step (world axes). */
struct COSMVESSEL_API FCosmBodyForces
{
	FVector ExternalForceWorldN = FVector::ZeroVector;
	FVector ExternalTorqueWorldNm = FVector::ZeroVector;
	FVector JointForceWorldN = FVector::ZeroVector;
	FVector JointTorqueWorldNm = FVector::ZeroVector;
	/** Contact reaction from the step's solved manifolds (world axes, about body COM). */
	FVector ContactForceWorldN = FVector::ZeroVector;
	FVector ContactTorqueWorldNm = FVector::ZeroVector;
	FVector TotalForceWorldN = FVector::ZeroVector;
	FVector TotalTorqueWorldNm = FVector::ZeroVector;
};

struct COSMVESSEL_API FCosmMultibodyStepResult
{
	int32 Substeps = 0;
	double MaxResidualMps = 0.0;
	int32 RigidClusterCount = 0;
	int32 IslandCount = 0;
	int32 SleepingBodyCount = 0;
	int32 ActiveJointRows = 0;
	int32 ActiveContactPoints = 0;
	double TotalKineticEnergyJ = 0.0;
	/** Linear momentum of all bodies, kg*m/s. */
	FVector TotalLinearMomentumKgmps = FVector::ZeroVector;
	/** Angular momentum about the solver frame origin, kg*m^2/s. */
	FVector TotalAngularMomentumKgm2ps = FVector::ZeroVector;
	TArray<FCosmJointReaction> JointReactions;
	TArray<FCosmBodyForces> BodyForces;
	TArray<FCosmMultibodyIsland> Islands;
};

/**
 * Multi-body system: bodies, runtime joints, islands and sleep state.
 *
 * External acceleration inputs are interpreted as centre-of-mass accelerations
 * of the original bodies (force = m * a). A uniform acceleration on every body
 * therefore produces no internal joint force.
 */
class COSMVESSEL_API FCosmMultibodySystem
{
public:
	TArray<FCosmVesselRigidBodyState> Bodies;
	TArray<FCosmMultibodyJoint> Joints;
	TArray<FCosmMultibodyIsland> Islands;
	FCosmMultibodyOptions Options;

	/** Per-body sleep bookkeeping (size matches Bodies). */
	TArray<double> SleepTimerSec;
	TArray<bool> BodySleeping;
	TArray<FVector> SleepAccelSnapshot;
	TArray<FVector> SleepTorqueSnapshot;

	/** Wake a body and every body sharing its current island. */
	void WakeBody(int32 BodyIndex);
	void WakeAll();
	void ResetSleepState();

	int32 AddBody(const FCosmVesselRigidBodyState& Body);
	/** Append a joint; fills Id when unset and the rest relative rotation from current poses. */
	int32 AddJoint(const FCosmMultibodyJoint& Joint);

	int32 AddWeldJoint(int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM);
	int32 AddFlexibleWeldJoint(int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		double LinearStiffnessNPerM, double LinearDampingNsPerM,
		double AngularStiffnessNmPerRad = 0.0, double AngularDampingNmsPerRad = 0.0);
	int32 AddRevoluteJoint(int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		const FVector& AxisLocalA = FVector::UpVector,
		const FVector& AxisLocalB = FVector::UpVector, bool bLocked = false);
	int32 AddPrismaticJoint(int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		const FVector& AxisLocalA = FVector::UpVector,
		const FVector& AxisLocalB = FVector::UpVector, bool bLocked = false);
	int32 AddSphericalJoint(int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM);
	int32 AddDockingJoint(int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		const FQuat& RestRelativeRotation = FQuat::Identity);
	int32 AddBraceJoint(int32 BodyA, int32 BodyB,
		const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
		double StiffnessNPerM = 0.0, double DampingNsPerM = 0.0,
		double RestLengthM = -1.0);

	/**
	 * Group bodies into connected islands using joints and contact manifolds.
	 * Deterministic: bodies in each island are ascending and islands are sorted
	 * by their smallest body index.
	 */
	int32 BuildIslands(const TArray<FCosmContactManifold>& Manifolds);
	int32 BuildIslands() { return BuildIslands(TArray<FCosmContactManifold>()); }

	/**
	 * Merge a subset of bodies into one rigid state in the frame of the first
	 * listed body (mass, COM, rotated inertia + parallel axis, linear and
	 * angular momentum preserved).
	 */
	FCosmVesselRigidBodyState MergeBodies(const TArray<int32>& BodyIndices) const;

	/**
	 * Apply an equal/opposite release impulse at the joint anchors and (by
	 * default) remove the joint. Returns false for an invalid joint or body.
	 */
	bool ReleaseJointWithImpulse(int32 JointIndex, const FVector& ImpulseLocalANs, bool bRemoveJoint = true);

	/**
	 * Step-boundary fracture split (S27): treat JointIndices as failed edges,
	 * remove them (when bRemoveJoints), split the body graph into connected
	 * components and merge each component into a COM-referenced rigid state.
	 * Measures mass / linear momentum / angular momentum about the solver
	 * origin before and after and reports normalized errors (<= 1e-8 target).
	 * The original Bodies keep their current individual states; islands and
	 * sleep state are reset so the next Step starts from the new topology.
	 */
	FCosmMultibodySplitResult BreakJointsAndSplit(const TArray<int32>& JointIndices, bool bRemoveJoints = true);

	/**
	 * Prepare the system for analytic rails hosting: measure internal relative
	 * motion against the merged rigid state, snapshot the relative layout, and
	 * snap every body to the common COM velocity / angular velocity while
	 * keeping positions and attitudes. Returns the stability report.
	 */
	FCosmMultibodyHandoffReport PrepareRailsHandoff(
		double MaxRelativeSpeedMps = 0.05, double MaxRelativeAngularSpeedRadPerSec = 0.05);

	/**
	 * Rebuild every body from the rails snapshot around a new common COM orbit
	 * state (zero internal relative motion). Reports the largest position jump
	 * relative to the layout at PrepareRailsHandoff; never records damage.
	 */
	FCosmMultibodyHandoffReport ResumeRailsHandoff(
		const FVector& CommonComPositionM, const FVector& CommonComVelocityMps,
		const FQuat& CommonAttitude, const FVector& CommonAngularVelocityLocalRadPerSec);
	bool HasRailsHandoffSnapshot() const { return bHasRailsHandoffSnapshot; }

	/**
	 * Advance the system by one fixed step.
	 * ExternalAccelWorldMps2 / ExternalTorqueLocalNm are per original body
	 * (missing entries default to zero). Manifolds reference original body
	 * indices and are remapped across rigid clusters; the array is not modified.
	 */
	FCosmMultibodyStepResult Step(
		double StepSec,
		const TArray<FVector>& ExternalAccelWorldMps2,
		const TArray<FVector>& ExternalTorqueLocalNm,
		TArray<FCosmContactManifold>& Manifolds);
	FCosmMultibodyStepResult Step(
		double StepSec,
		const TArray<FVector>& ExternalAccelWorldMps2,
		const TArray<FVector>& ExternalTorqueLocalNm);
	/** Zero external loads, no contacts. */
	FCosmMultibodyStepResult Step(double StepSec);

private:
	int32 NextJointId = 0;
	TArray<int32> BodyIslandIndex;

	bool bHasRailsHandoffSnapshot = false;
	TArray<FVector> RailsSnapshotLocalPositions;
	TArray<FQuat> RailsSnapshotRelativeAttitudes;
	TArray<FVector> RailsLastHandoffPositions;
	int32 RailsHandoffCycles = 0;

	void ExecuteStep(
		double StepSec,
		const TArray<FVector>& ExternalAccelWorldMps2,
		const TArray<FVector>& ExternalTorqueLocalNm,
		TArray<FCosmContactManifold>& Manifolds,
		FCosmMultibodyStepResult& Result);
};
