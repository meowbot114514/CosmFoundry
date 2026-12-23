#pragma once

#include "CoreMinimal.h"
#include "CosmContact.h"
#include "CosmRigidBody.h"

/**
 * Sequential-impulse contact and constraint solver (S25 pure core).
 *
 * The solver advances one or more rigid bodies over a fixed step with an
 * internal number of substeps. It supports:
 *  - hard unilateral contacts with restitution and Coulomb friction,
 *  - implicit soft contacts (spring/damper) with the same friction path,
 *  - persistent warm-start impulses keyed by contact FeatureId,
 *  - NGS/split-style position correction for hard contacts without changing
 *    physical velocities.
 *
 * It has no UObject, world, actor, camera or engine dependency.
 */
struct FCosmConstraintSolverOptions
{
	int32 SubstepsPerStep = 2;
	int32 VelocityIterations = 6;
	int32 PositionIterations = 2;
	/** Positive gap still treated as an active hard contact, metres. */
	double HardContactMarginM = 0.002;
	double PenetrationSlopM = 0.005;
	double PositionCorrectionBeta = 0.2;
	double MaxPositionCorrectionM = 0.2;
	double RestitutionVelocityThresholdMps = 0.5;
	double StaticFrictionVelocityThresholdMps = 0.05;
	bool bWarmStart = true;
};

struct FCosmCachedContactImpulse
{
	int32 FeatureId = INDEX_NONE;
	double NormalImpulseNs = 0.0;
	FVector TangentImpulseWorldNs = FVector::ZeroVector;
};

struct FCosmConstraintSolverCache
{
	TArray<FCosmCachedContactImpulse> Contacts;

	void Reset() { Contacts.Reset(); }
	const FCosmCachedContactImpulse* Find(int32 FeatureId) const;
	void Set(int32 FeatureId, double NormalImpulseNs, const FVector& TangentImpulseWorldNs);
};

/**
 * Generic scalar constraint row for future joints / closed loops (S25 row
 * foundation, reused by S26 multibody). A row acts along AxisWorld:
 *  - linear: at AnchorLocalAM/AnchorLocalBM,
 *  - angular (bAngular): as a pure couple through the centres of mass.
 * Hard rows solve J v = TargetVelocityMps.
 * Soft rows use the same implicit spring-damper form as soft contacts:
 *   gamma = 1/(h*d), bias = (k/d) * PositionErrorM;
 * PositionErrorM is supplied by the caller for the current step (contact-like
 * sign: negative means violated toward -AxisWorld). Warm-start impulse is kept
 * in AccumulatedImpulseNs.
 */
struct FCosmConstraintRow
{
	int32 BodyA = INDEX_NONE;
	int32 BodyB = INDEX_NONE;
	FVector AnchorLocalAM = FVector::ZeroVector;
	FVector AnchorLocalBM = FVector::ZeroVector;
	FVector AxisWorld = FVector::UpVector;
	bool bAngular = false;
	bool bBilateral = true;
	double TargetVelocityMps = 0.0;
	double PositionErrorM = 0.0;
	double StiffnessNPerM = 0.0;
	double DampingNsPerM = 0.0;
	double AccumulatedImpulseNs = 0.0;
	/**
	 * Rows with the same non-negative BlockGroup are hard bilateral rows solved
	 * together as one effective-mass block (6x6 for a fixed joint). Use distinct
	 * group ids for separate joints; INDEX_NONE solves the row individually.
	 */
	int32 BlockGroup = INDEX_NONE;
	/**
	 * S26 live constraint error for soft rows:
	 * linear: PositionErrorM = dot((xA + RA*AnchorA) - (xB + RB*AnchorB), Axis) - PositionErrorOffsetM;
	 * angular: world axis-angle vector of (RA * RestRelativeRotation) * RB^-1 projected on Axis.
	 * The solver recomputes the error on every substep before forming the soft bias.
	 */
	bool bUseAnchorPositionError = false;
	bool bUseRelativeRotationError = false;
	FQuat RestRelativeRotation = FQuat::Identity;
	double PositionErrorOffsetM = 0.0;

	bool IsSoft() const { return StiffnessNPerM > 0.0 && DampingNsPerM > 0.0; }
};

/** Append six hard rows (3 linear + 3 angular) locking two bodies at coincident local anchors. */
COSMVESSEL_API void CosmAddFixedJointRows(
	TArray<FCosmConstraintRow>& Rows, int32 BodyA, int32 BodyB,
	const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	int32 BlockGroup = 0);

struct FCosmContactEvent
{
	int32 ManifoldIndex = INDEX_NONE;
	int32 PointIndex = INDEX_NONE;
	int32 FeatureId = INDEX_NONE;
	int32 BodyA = INDEX_NONE;
	int32 BodyB = INDEX_NONE;
	int32 Substep = 0;
	FVector Normal = FVector::UpVector;
	FVector PointWorldM = FVector::ZeroVector;
	FVector PointVelocityWorldMps = FVector::ZeroVector;
	FVector SurfaceVelocityWorldMps = FVector::ZeroVector;
	FVector RelativeVelocityWorldMps = FVector::ZeroVector;
	FVector BodyReferenceVelocityWorldMps = FVector::ZeroVector;
	double SeparationM = 0.0;
};

struct FCosmContactPointResult
{
	int32 ManifoldIndex = INDEX_NONE;
	int32 PointIndex = INDEX_NONE;
	int32 FeatureId = INDEX_NONE;
	bool bHadContact = false;
	double TotalNormalImpulseNs = 0.0;
	FVector TotalNormalImpulseWorldNs = FVector::ZeroVector;
	FVector TotalTangentImpulseWorldNs = FVector::ZeroVector;
	FVector PointLocalM = FVector::ZeroVector;
	FVector PointLocalBM = FVector::ZeroVector;
};

struct FCosmContactStepResult
{
	int32 Substeps = 0;
	int32 VelocityIterations = 0;
	double MaxPenetrationM = 0.0;
	double MaxResidualMps = 0.0;
	double TotalNormalImpulseNs = 0.0;
	int32 ActiveContactPoints = 0;
	int32 MaxActiveContactPoints = 0;
	TArray<FCosmContactPointResult> PointResults;
	/** First active substep for each point that contacted during this step. */
	TArray<FCosmContactEvent> Events;
};

class COSMVESSEL_API FCosmConstraintSolver
{
public:
	void Reset();
	void SetOptions(const FCosmConstraintSolverOptions& InOptions) { Options = InOptions; }
	const FCosmConstraintSolverOptions& GetOptions() const { return Options; }

	/**
	 * Advance Bodies over StepSec using the given contact manifolds and external
	 * body loads. BodyA/BodyB in each manifold are indices into Bodies;
	 * INDEX_NONE for BodyB is a static plane.
	 *
	 * ExternalAccelWorldMps2 and ExternalTorqueLocalNm are per-body arrays;
	 * missing entries default to zero. bApplyAeroDamping is per-body too.
	 * Cache is updated in place with the last substep's active impulses.
	 */
	FCosmContactStepResult Step(
		double StepSec,
		TArray<FCosmVesselRigidBodyState*>& Bodies,
		TArray<FCosmContactManifold>& Manifolds,
		const TArray<FVector>& ExternalAccelWorldMps2,
		const TArray<FVector>& ExternalTorqueLocalNm,
		const TArray<bool>& bApplyAeroDamping,
		FCosmConstraintSolverCache* Cache = nullptr,
		TArray<FCosmConstraintRow>* Rows = nullptr);

private:
	FCosmConstraintSolverOptions Options;
};
