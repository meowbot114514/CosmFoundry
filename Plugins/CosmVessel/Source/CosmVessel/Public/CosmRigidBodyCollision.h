#pragma once

#include "CoreMinimal.h"

/** World/body-relative capsule segment used by detached-part collision. */
struct FCosmCollisionCapsule
{
	FVector A = FVector::ZeroVector;
	FVector B = FVector::ZeroVector;
	double RadiusM = 0.5;
};

struct FCosmCollisionContact
{
	bool bHit = false;
	/** Unit normal from capsule B toward capsule A. */
	FVector Normal = FVector::UpVector;
	/** Closest point on A's core segment and B's core segment. */
	FVector PointA = FVector::ZeroVector;
	FVector PointB = FVector::ZeroVector;
	double DistanceM = 0.0;
	double PenetrationM = 0.0;
};

/** Closest points between two 3D segments (Ericson). Handles degenerate segments. */
COSMVESSEL_API void CosmLSSegmentSegmentClosest(
	const FVector& P1, const FVector& Q1, const FVector& P2, const FVector& Q2,
	FVector& OutC1, FVector& OutC2);

/** Capsule/capsule narrow phase in double precision. */
COSMVESSEL_API FCosmCollisionContact CosmCollideCapsules(
	const FCosmCollisionCapsule& A, const FCosmCollisionCapsule& B);
