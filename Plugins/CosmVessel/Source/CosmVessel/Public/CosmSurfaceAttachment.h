#pragma once

#include "CoreMinimal.h"

#include "CosmTypes.h"

#include "CosmSurfaceAttachment.generated.h"

/**
 * A landed vessel is not a rigid body parked in world space: it is bolted to a
 * body that keeps rotating and moving. The attachment below is that bolt.
 *
 * Everything stored here is body-fixed, so the state is a pure function of the
 * universe time and never accumulates integration error: the Euler integration
 * is not run at all while a vessel is attached.
 */
USTRUCT(BlueprintType)
struct COSMVESSEL_API FCosmSurfaceAttachment
{
	GENERATED_BODY()

	/** Body the vessel is bolted to. */
	UPROPERTY(BlueprintReadOnly, Category = "Surface")
	FCosmBodyHandle Body;

	/** Vessel position relative to the body centre, body-fixed axes, metres. */
	UPROPERTY(BlueprintReadOnly, Category = "Surface")
	FVector BodyFixedPosM = FVector::ZeroVector;

	/** Vessel attitude relative to the body-fixed frame. */
	UPROPERTY(BlueprintReadOnly, Category = "Surface")
	FQuat BodyFixedAttitude = FQuat::Identity;

	/** Velocity relative to the surface, body-fixed axes. Zero when parked. */
	UPROPERTY(BlueprintReadOnly, Category = "Surface")
	FVector SurfaceRelativeVelMps = FVector::ZeroVector;

	/** Universe time the anchor was captured at. */
	UPROPERTY(BlueprintReadOnly, Category = "Surface")
	double CapturedUTSec = 0.0;
};

namespace CosmAttachment
{
	/** One vessel state relative to the body centre, expressed in universe axes. */
	struct FCosmInertialState
	{
		FVector RelPosM = FVector::ZeroVector;
		/** Velocity relative to the body centre. Includes the spin term. */
		FVector RelVelMps = FVector::ZeroVector;
		FQuat Attitude = FQuat::Identity;
	};

	/**
	 * Convert an inertial state into a body-fixed anchor.
	 *
	 * The caller passes the surface-relative velocity it wants the vessel to
	 * keep: a vessel that is merely parked passes zero, so the anchor means
	 * "fixed to the ground" rather than "coasting over it".
	 */
	COSMVESSEL_API FCosmSurfaceAttachment Capture(
		FCosmBodyHandle Body, const FCosmInertialState& Inertial,
		double RotationPeriodSec, double AxialTiltDeg, double UniverseTimeSec,
		const FVector& SurfaceRelativeVelMps = FVector::ZeroVector);

	/** Current inertial state of the anchor: position, velocity and attitude. */
	COSMVESSEL_API FCosmInertialState Evaluate(
		const FCosmSurfaceAttachment& Attachment,
		double RotationPeriodSec, double AxialTiltDeg, double UniverseTimeSec);

	/** Speed the anchor moves across the surface at, m/s. */
	COSMVESSEL_API double SurfaceSpeedMps(const FCosmSurfaceAttachment& Attachment);
}
