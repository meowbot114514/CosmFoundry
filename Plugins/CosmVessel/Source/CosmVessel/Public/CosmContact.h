#pragma once

#include "CoreMinimal.h"

/**
 * Contact geometry and manifolds (S25 pure core).
 *
 * No UObject, world, actor or camera dependency. All points are expressed in
 * the solver frame: the parent body's inertial axes with the reference origin
 * at the vessel root. Contact normals point from B toward A (from the terrain
 * or lower body toward the body being pushed out). For a static plane the free
 * space is dot(x, Normal) >= PlaneOffset.
 */
struct COSMVESSEL_API FCosmContactMaterial
{
	double FrictionStatic = 0.8;
	double FrictionDynamic = 0.8;
	double Restitution = 0.0;
	/** Soft contact spring stiffness in N/m; <= 0 selects a hard contact. */
	double StiffnessNPerM = 0.0;
	/** Soft contact damper in N*s/m; must be positive for a soft contact. */
	double DampingNsPerM = 0.0;

	bool IsSoft() const
	{
		return StiffnessNPerM > 0.0 && DampingNsPerM > 0.0;
	}
};

struct FCosmPlane
{
	FVector Normal = FVector::UpVector;
	/** Plane equation: dot(x, Normal) = Offset. Free space is >= Offset. */
	double Offset = 0.0;
};

struct FCosmContactPoint
{
	/** Stable id within the persistent cache; unique across all active manifolds. */
	int32 FeatureId = INDEX_NONE;
	/** Contact anchor on body A, body-local metres from the reference origin. */
	FVector PointLocalM = FVector::ZeroVector;
	/** Contact anchor on body B, body-local metres (unused for static planes). */
	FVector PointLocalBM = FVector::ZeroVector;
	/** Separation at manifold creation (negative = penetration). */
	double InitialSeparationM = 0.0;
};

struct FCosmContactManifold
{
	int32 BodyA = INDEX_NONE;
	/** INDEX_NONE for a static/terrain plane. */
	int32 BodyB = INDEX_NONE;
	FVector Normal = FVector::UpVector;
	/** Static plane offset along Normal (when BodyB == INDEX_NONE). */
	double PlaneOffset = 0.0;
	/**
	 * Angular velocity of a rotating static surface (planet spin), in the same
	 * inertial axes as the solver. The surface velocity at a world point is
	 * StaticSurfaceAngularVelocity x PointWorld. Zero for a stationary plane.
	 */
	FVector StaticSurfaceAngularVelocity = FVector::ZeroVector;
	FCosmContactMaterial Material;
	TArray<FCosmContactPoint> Points;

	/** Soft terrain only. Query at inertial tip (m), seconds since step start.
	 * Return floor position, unit normal and velocity (m/s). False means no support. */
	TFunction<bool(const FVector&, double, FVector&, FVector&, FVector&)> SampleFloor;

	bool IsSoft() const { return Material.IsSoft(); }
};

namespace CosmContact
{
	/** Maximum number of points kept in a manifold. */
	constexpr int32 MaxManifoldPoints = 4;
	/** Points up to this positive gap are returned by analytic generators. */
	constexpr double GenerationSlopM = 1.0e-4;

	/** Static/dynamic friction geometric mean, restitution minimum; softness is disabled unless both are soft. */
	COSMVESSEL_API FCosmContactMaterial CombineMaterials(
		const FCosmContactMaterial& A, const FCosmContactMaterial& B);

	/** Sphere (body-origin centered) against a static plane. Returns an empty manifold when separated. */
	COSMVESSEL_API FCosmContactManifold MakeSpherePlaneManifold(
		int32 BodyA, const FVector& CenterWorldM, const FQuat& Attitude,
		double RadiusM, const FCosmPlane& Plane, const FCosmContactMaterial& Material,
		int32 BaseFeatureId = 0);

	/** Oriented box (body-origin centered) against a static plane; up to 4 deepest vertices. */
	COSMVESSEL_API FCosmContactManifold MakeBoxPlaneManifold(
		int32 BodyA, const FVector& CenterWorldM, const FQuat& Attitude,
		const FVector& HalfExtentM, const FCosmPlane& Plane, const FCosmContactMaterial& Material,
		int32 BaseFeatureId = 0);

	/** Two spheres; normal points from B to A. */
	COSMVESSEL_API FCosmContactManifold MakeSphereSphereManifold(
		int32 BodyA, const FVector& CenterAWorldM, const FQuat& AttitudeA, double RadiusA,
		int32 BodyB, const FVector& CenterBWorldM, const FQuat& AttitudeB, double RadiusB,
		const FCosmContactMaterial& Material, int32 BaseFeatureId = 0);

	/** Sphere (body A) against an oriented box (body B); normal points from box to sphere. */
	COSMVESSEL_API FCosmContactManifold MakeSphereBoxManifold(
		int32 BodyA, const FVector& SphereCenterWorldM, const FQuat& SphereAttitude, double RadiusM,
		int32 BodyB, const FVector& BoxCenterWorldM, const FQuat& BoxAttitude, const FVector& BoxHalfExtentM,
		const FCosmContactMaterial& Material, int32 BaseFeatureId = 0);
}
