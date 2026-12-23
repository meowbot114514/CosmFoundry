#pragma once

#include "CoreMinimal.h"

#include "CosmVesselTypes.h"

/**
 * Structural topology of an assembled vessel: which part hangs off which, the
 * joints between them, and the loads those joints carry.
 *
 * Explicit links take precedence. Geometry is used only to migrate legacy assemblies.
 * ParentOf describes the primary forest. Joints also includes redundant braces.
 */
namespace CosmStructure
{
	/** Reject mixed/duplicate identities, cycles and dangling endpoints. */
	COSMVESSEL_API bool ValidateLinks(const UVesselDefinition& Definition);
	COSMVESSEL_API bool HasLinks(const UVesselDefinition& Definition);
	COSMVESSEL_API void MaterializeLegacy(UVesselDefinition& Definition);
	COSMVESSEL_API void PruneLinks(UVesselDefinition& Definition);
	/** Cut a primary link. Promote an alternate brace if the branch stays connected. */
	COSMVESSEL_API bool RerouteAfterCut(UVesselDefinition& Definition, int32 Child, int32 MinStage);

	/** Kind of connection carried by a structural joint (S26). */
	enum class ECosmJointType : uint8
	{
		Weld,
		FlexibleWeld,
		Revolute,
		Prismatic,
		Spherical,
		Docking,
		Brace,
		DecouplerLocked
	};

	/** One rigid joint between a parent part and the child hanging off it. */
	struct FCosmJoint
	{
		int32 ParentIndex = INDEX_NONE;
		int32 ChildIndex = INDEX_NONE;
		/** Joint position in the vessel's local frame (cm). */
		FVector LocalPointCm = FVector::ZeroVector;
		/** True when the child is a strut: it braces the stack instead of hanging. */
		bool bStrut = false;
		bool bBrace = false;
		/** Hinge/slide lock (locked behaves as rigid) and decoupler lock state. */
		bool bLocked = true;
		/** S26 joint kind; existing welds and braces keep their previous meaning. */
		ECosmJointType Type = ECosmJointType::Weld;
		/** Free hinge/slide axis in the part's local frame (unit length). */
		FVector LocalAxis = FVector::UpVector;
		/** Rated equivalent force of this edge (child part's strength; braces included). */
		double StrengthN = 0.0;
		/** Flexible joint estimate: linear stiffness/damping (0 = rigid/unset). */
		double StiffnessNPerM = 0.0;
		double DampingNsPerM = 0.0;
		double AngularStiffnessNmPerRad = 0.0;
		double AngularDampingNmsPerRad = 0.0;
		/** S27 optional per-mode capacity overrides; <= 0 derives from StrengthN. */
		double ShearStrengthN = 0.0;
		double BendingStrengthNm = 0.0;
		double TorsionStrengthNm = 0.0;
	};

	/** Everything the joint load needs to know about the current motion. */
	struct FCosmLoadState
	{
		/** Linear acceleration in the vessel's local frame, m/s^2. */
		FVector LinearAccelLocalMps2 = FVector::ZeroVector;
		/** Angular acceleration in the vessel's local frame, rad/s^2. */
		FVector AngularAccelLocalRadPerSec2 = FVector::ZeroVector;
		/** Body rate in the vessel's local frame, rad/s. */
		FVector AngularVelocityLocalRad = FVector::ZeroVector;
	};

	/**
	 * The thrust and torque a step actually applied, captured before any failure
	 * handling runs. Failure processing cuts the throttle, so anything that reads
	 * `Throttle * MaxThrustN` afterwards reports a load the craft never produced.
	 */
	struct FCosmAppliedStepLoads
	{
		double ThrustN = 0.0;
		FVector TorqueLocalNm = FVector::ZeroVector;
		double MassKg = 1.0;
		double EpochSec = -1.0;
		bool bValid = false;

		/** Local-frame linear acceleration this thrust produced. */
		FVector AccelLocalMps2() const
		{
			return FVector(0.0, 0.0, ThrustN / FMath::Max(MassKg, 1.0));
		}
	};

	/** Where a force came from, so a joint load can be explained, not just printed. */
	enum class ECosmLoadSource : uint8
	{
		Engine,
		Rcs,
		Aero,
		Gear,
		Contact,
		/** Uniform body gravity, booked at the centre of mass. */
		Gravity,
		/** Attitude-control torque from wheels, gimbals or RCS. */
		Control
	};

	/**
	 * One force acting on one part during one integration step. Metres and newtons,
	 * in the solver frame: the render boundary is the only place that converts.
	 */
	struct FCosmPartForceRecord
	{
		int32 PartIndex = INDEX_NONE;
		FGuid InstanceId;
		ECosmLoadSource Source = ECosmLoadSource::Engine;
		/** Where the force acts, metres from the solver origin. */
		FVector PointLocalM = FVector::ZeroVector;
		FVector ForceLocalN = FVector::ZeroVector;
		/** Pure couple with no lever arm (reaction wheel, gimbal offset). */
		FVector TorqueLocalNm = FVector::ZeroVector;
		/** This part share of the wet mass, so a load can be compared with its own inertia. */
		double MassKg = 0.0;
		FVector CenterOfMassLocalM = FVector::ZeroVector;
		/** Propellant mass flow leaving this part, kg/s (positive out). Zero for non-flow rows. */
		double MassFlowKgPerSec = 0.0;
	};

	struct FCosmGraph;

	/** Load carried across one joint, split the way a bracket fails. */
	struct FCosmSectionLoad
	{
		/** Part on the child side of this joint. */
		int32 ChildPartIndex = INDEX_NONE;
		/** Positive is tension along the joint axis. */
		double AxialN = 0.0;
		double ShearN = 0.0;
		double BendingNm = 0.0;
		double TorsionNm = 0.0;
		/** Magnitudes of the full joint force and moment, for a first comparison. */
		double ForceMagnitudeN = 0.0;
		double MomentMagnitudeNm = 0.0;
	};

	/** Rated strength of one joint, one value per failure mode. */
	struct FCosmJointCapacity
	{
		double AxialN = 0.0;
		double ShearN = 0.0;
		double BendingNm = 0.0;
		double TorsionNm = 0.0;
	};

	/** Per-mode utilization of one joint; Max is what the fracture test compares. */
	struct FCosmJointUtilization
	{
		FCosmSectionLoad Load;
		FCosmJointCapacity Capacity;
		double Axial = 0.0;
		double Shear = 0.0;
		double Bending = 0.0;
		double Torsion = 0.0;
		double Max = 0.0;

		bool IsOverloaded(double Limit = 1.0) const { return Max >= Limit; }
	};

	/**
	 * Weld rating derived from the child part, shared by the aero cache and the
	 * fracture check. Engine mounts carry 20 percent more.
	 */
	COSMVESSEL_API double PartJointStrengthN(const FCosmVesselPartInstance& Instance);

	/** Build a joint capacity from one equivalent force and a bending arm (metres). */
	COSMVESSEL_API FCosmJointCapacity JointCapacityN(double StrengthN, double MomentArmM = 1.0);

	/**
	 * Capacity of one structural edge: StrengthN (or FallbackStrengthN) gives the
	 * base four-mode limits; positive Shear/Bending/Torsion overrides replace
	 * those modes individually.
	 */
	COSMVESSEL_API FCosmJointCapacity JointCapacityForEdge(
		const FCosmJoint& Joint, double MomentArmM = 1.0, double FallbackStrengthN = 0.0);

	/**
	 * Per-mode utilization = |mode load| / capacity; the largest mode wins. A
	 * non-positive capacity means unrated and contributes zero utilization.
	 */
	COSMVESSEL_API FCosmJointUtilization EvaluateJointUtilization(
		const FCosmSectionLoad& Load, const FCosmJointCapacity& Capacity);

	/**
	 * Find every primary joint whose utilization reaches Limit. One entry per
	 * failed child part, ascending, so simultaneous failures can be cut together.
	 */
	COSMVESSEL_API void FindFailedPrimaryJoints(
		TConstArrayView<FCosmSectionLoad> Loads, const FCosmGraph& Graph,
		TConstArrayView<FCosmJointCapacity> CapacityByChild, double Limit,
		TArray<int32>& OutFailedChildParts);

	/**
	 * Bottom-up load aggregation over a tree.
	 *
	 * For the subtree below a joint, the joint must supply everything that subtree
	 * needs beyond the forces already acting on it: sum(m * a - F_ext). A tree is
	 * required - a closed loop cannot be solved this way and must be reported as
	 * unsolved rather than charged to every brace.
	 *
	 * All inputs are in the solver frame: metres, newtons, m/s^2.
	 */
	struct FCosmSectionLoadInput
	{
		TConstArrayView<double> MassKg;
		TConstArrayView<FVector> CenterLocalM;
		TConstArrayView<FVector> ExternalForceN;
		TConstArrayView<FVector> ExternalTorqueNm;
		/** INDEX_NONE marks a root. */
		TConstArrayView<int32> ParentIndex;
		/** Joint point where this part meets its parent, per part. */
		TConstArrayView<FVector> JointPointLocalM;
		/** Joint axis per part, unit length; axial and torsion act along it. */
		TConstArrayView<FVector> JointAxisLocal;
		/** Solver-frame acceleration each part experiences (gravity included). */
		TConstArrayView<FVector> AccelerationMps2;
	};

	/** Fills one load per joint (one per non-root part). Pure, for tests. */
	/** One edge's share of the structural load, including redundant braces. */
	struct FCosmEdgeLoad
	{
		/** Index into FCosmGraph::Joints. */
		int32 JointIndex = INDEX_NONE;
		int32 ParentPartIndex = INDEX_NONE;
		int32 ChildPartIndex = INDEX_NONE;
		bool bBrace = false;
		FCosmSectionLoad Load;
	};

	/**
	 * Compatibility tree aggregation that ignores redundant edges. Prefer
	 * ComputeSectionLoadsWithBraces when the graph contains braces or loops.
	 */
	COSMVESSEL_API void ComputeSectionLoads(
		const FCosmSectionLoadInput& Input, TArray<FCosmSectionLoad>& OutLoads);

	/**
	 * Statically indeterminate joint loads for trees plus redundant braces.
	 *
	 * Every graph edge (primary and brace) is a 6-DOF spring with translational
	 * stiffness StrengthN / length and rotational stiffness StrengthN * arm.
	 * Roots are fixed gauges; the assembled stiffness system is solved for the
	 * nodal displacements that balance each part's inertia demand. Loads on
	 * every edge are then read from the springs, so parallel paths share load in
	 * proportion to their rated stiffness instead of being assigned to the tree
	 * alone. Intended for small/medium braced assemblies; callers may fall back
	 * to the tree pass above very large part counts.
	 */
	COSMVESSEL_API void ComputeSectionLoadsWithBraces(
		const FCosmSectionLoadInput& Input, const FCosmGraph& Graph,
		TArray<FCosmEdgeLoad>& OutEdgeLoads);

	/** Net force and moment of a set of part records about a point, newtons and N*m. */
	struct FCosmPartLoadSum
	{
		FVector ForceN = FVector::ZeroVector;
		FVector TorqueNm = FVector::ZeroVector;
		double MassKg = 0.0;
	};

	/** Sum part forces about a point. Pure: the structural pass and the tests share it. */
	COSMVESSEL_API FCosmPartLoadSum SumPartForces(
		TConstArrayView<FCosmPartForceRecord> Records, const FVector& AboutLocalM);

	/**
	 * One integration step's authoritative force ledger.
	 *
	 * Every force generator appends its rows here in the vessel-local solver
	 * frame (metres, newtons, N*m). Linear and angular acceleration are derived
	 * from SumAbout(center of mass), so the applied motion and the structural /
	 * thermal consumers read the same numbers. Rows may describe a single part
	 * (PartIndex >= 0) or the whole hull (PartIndex = INDEX_NONE, e.g. gravity or
	 * attitude control); pure couples carry a zero force and a non-zero torque.
	 */
	struct FCosmForceLedger
	{
		TArray<FCosmPartForceRecord> Rows;

		void Reset() { Rows.Reset(); }

		COSMVESSEL_API FCosmPartForceRecord& Add(
			int32 PartIndex, const FGuid& InstanceId, ECosmLoadSource Source,
			const FVector& PointLocalM, const FVector& ForceLocalN,
			const FVector& TorqueLocalNm = FVector::ZeroVector,
			double MassKg = 0.0,
			const FVector& CenterOfMassLocalM = FVector::ZeroVector,
			double MassFlowKgPerSec = 0.0);

		COSMVESSEL_API FCosmPartLoadSum SumAbout(const FVector& AboutLocalM) const;
	};

	/** Mass and linear momentum of a set of pieces, for a conservation check. */
	struct FCosmMomentumSum
	{
		double MassKg = 0.0;
		FVector MomentumKgmps = FVector::ZeroVector;

		void AddPiece(double InMassKg, const FVector& VelocityMps)
		{
			MassKg += InMassKg;
			MomentumKgmps += InMassKg * VelocityMps;
		}
	};

	/** Relative errors between two sums, as fractions of the reference. */
	struct FCosmConservationError
	{
		double MassFraction = 0.0;
		double MomentumFraction = 0.0;
		bool bMassOk = true;
		bool bMomentumOk = true;
	};

	/**
	 * Compare two momentum sums. The tolerance is a fraction of the reference magnitude,
	 * so a light hull and a heavy one are judged the same way.
	 */
	COSMVESSEL_API FCosmConservationError CompareConservation(
		const FCosmMomentumSum& Before, const FCosmMomentumSum& After,
		double MassTolerance = 1.e-3, double MomentumTolerance = 1.e-2);

	/** What a surviving hull can still do, part by part. */
	struct FCosmSurvivorCapabilities
	{
		int32 CommandParts = 0;
		int32 EngineParts = 0;
		int32 TankParts = 0;
		int32 RcsParts = 0;
		int32 BatteryParts = 0;
		bool bHasCommand = false;
		bool bHasThrust = false;
		bool bHasFuel = false;
		bool bHasPower = false;
		bool bHasRcs = false;
		/** A hull can be flown when something still commands it. */
		bool CanFly() const { return bHasCommand; }
		/** Attitude control needs either RCS or a gimballing engine. */
		bool CanSteer() const { return bHasCommand && (bHasRcs || bHasThrust); }
	};

	/**
	 * Walk the surviving parts and decide what the hull can still do. Only parts at or
	 * above the current stage count: a stage that has been released is gone.
	 */
	COSMVESSEL_API FCosmSurvivorCapabilities EvaluateSurvivorCapabilities(
		TConstArrayView<FCosmVesselPartInstance> Parts, int32 CurrentStage);

	/** Capture the applied loads of one integration step (pure, for tests). */
	COSMVESSEL_API FCosmAppliedStepLoads CaptureAppliedStepLoads(
		double ThrustN, const FVector& TorqueLocalNm, double MassKg, double EpochSec);

	/** Load carried by one joint, split the way a bracket actually fails. */
	struct FCosmJointLoad
	{
		/** Along the line between the two part centres. */
		double AxialN = 0.0;
		/** Across that line. */
		double ShearN = 0.0;
		/** Bending about the joint. */
		double MomentNm = 0.0;
		/** Axial + shear + moment converted to an equivalent force. */
		double EquivalentN = 0.0;
	};

	struct COSMVESSEL_API FCosmGraph
	{
		/** One entry per non-root part. */
		TArray<FCosmJoint> Joints;
		/** Parent index per part; INDEX_NONE for roots. */
		TArray<int32> ParentOf;
		/** Child indices per part, ordered by index. */
		TArray<TArray<int32>> ChildrenOf;
		/** Parts with no parent: the command stack, plus any detached debris. */
		TArray<int32> Roots;

		bool IsValid() const { return ParentOf.Num() > 0; }
		bool HasPart(int32 Index) const { return ParentOf.IsValidIndex(Index); }
		int32 NumParts() const { return ParentOf.Num(); }

		/**
		 * Every part hanging off PartIndex, including PartIndex itself, in
		 * depth-first order. Returns the count written to OutIndices.
		 */
		int32 Subtree(int32 PartIndex, TArray<int32>& OutIndices) const;

		/** True when every part reaches a root without revisiting one. */
		bool IsForest() const;
	};

	/**
	 * Do two parts share a joint? Axial nodes first, then side-by-side radial
	 * contact, then overlapping stack sections. The tolerance is the gap that
	 * still counts as welded.
	 */
	COSMVESSEL_API bool PartsTouch(
		const FCosmVesselPartInstance& A, const FCosmVesselPartInstance& B,
		double ToleranceCm = 5.0);

	/** Infer the graph from geometry. Indices match the input array exactly. */
	COSMVESSEL_API FCosmGraph BuildGraph(
		TConstArrayView<FCosmVesselPartInstance> Parts, double ToleranceCm = 5.0);

	COSMVESSEL_API FCosmGraph BuildGraph(
		const UVesselDefinition& Definition, double ToleranceCm = 5.0, int32 MinStage = 0);

	/** Sum of PartMassKg over the subtree rooted at PartIndex. */
	COSMVESSEL_API double SubtreeMassKg(
		const FCosmGraph& Graph, TConstArrayView<double> PartMassKg, int32 PartIndex);

	/**
	 * Static load carried by the joint above PartIndex: the subtree mass times
	 * the acceleration pushing it. Zero for roots, which carry no joint.
	 */
	COSMVESSEL_API double JointLoadN(
		const FCosmGraph& Graph, TConstArrayView<double> PartMassKg,
		int32 PartIndex, double AccelMps2);

	/**
	 * Dynamic load at the joint above PartIndex: the branch's inertial force
	 * split into axial and shear components plus the bending moment its centre
	 * of mass offset and angular acceleration produce.
	 *
	 * CharacteristicArmCm converts the moment into an equivalent force so one
	 * number can be compared against a bracket rating.
	 */
	COSMVESSEL_API FCosmJointLoad ComputeJointLoad(
		const FCosmGraph& Graph, TConstArrayView<FCosmVesselPartInstance> Parts,
		TConstArrayView<double> PartMassKg, int32 PartIndex,
		const FCosmLoadState& State, double CharacteristicArmCm = 100.0);

	/** Axis from the child centre towards the parent centre, unit length. */
	COSMVESSEL_API FVector JointAxis(
		const FCosmGraph& Graph, TConstArrayView<FCosmVesselPartInstance> Parts,
		int32 PartIndex);

	/**
	 * The parts a stage decoupler actually jettisons: the decoupler plus
	 * everything hanging below it at its own stage. A stage-N part mounted on
	 * the surviving stack is therefore left behind, and a stage-N part bolted
	 * under the decoupler leaves with it even if its stage number differs.
	 *
	 * Falls back to the caller's stage list when the graph is unusable.
	 */
	COSMVESSEL_API int32 DecouplerReleaseSet(
		const FCosmGraph& Graph, TConstArrayView<FCosmVesselPartInstance> Parts,
		int32 DecouplerIndex, int32 Stage, TArray<int32>& OutIndices);

	/** Half-length along the part's local Z, in centimetres. */
	COSMVESSEL_API double PartHalfLengthCm(const FCosmVesselPartInstance& Instance);

	/** Largest horizontal half-extent of the part, in centimetres. */
	COSMVESSEL_API double PartRadiusCm(const FCosmVesselPartInstance& Instance);
}
