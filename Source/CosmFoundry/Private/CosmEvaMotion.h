#pragma once

#include "CoreMinimal.h"
#include "CosmOrbitalTypes.h"

namespace CosmEva
{
	// Metres and m/s in the current parent's non-rotating frame.
	struct FMotion
	{
		FVector PositionM = FVector::ZeroVector;
		FVector VelocityMps = FVector::ZeroVector;

		void Advance(double Seconds, double GM, const FVector& ThrustMps2);
		void ChangeParent(const FCosmBodyInfo& From, const FCosmBodyInfo& To);
	};

	struct FBarrier
	{
		FVector CentreM;
		FQuat Orientation;
		FVector HalfSizeM;
		FVector VelocityMps = FVector::ZeroVector;

		/** Conservative capsule support in the barrier's own axes, including the end caps. */
		FVector ExpandedExtent(const FVector& Up, double RadiusM, double HalfHeightM) const;
	};

	struct FContact
	{
		double Fraction = 1.0;
		FVector Normal = FVector::ZeroVector;
		FVector ObstacleMps = FVector::ZeroVector;
	};

	/** Sweep in the body's axes. Barriers are sampled at the end of this interval. */
	FContact Sweep(TConstArrayView<FBarrier> Obstacles, const FVector& StartM, const FVector& EndM,
		const FVector& Up, double RadiusM, double HalfHeightM, double Seconds = 0.0);
	bool IsClear(TConstArrayView<FBarrier> Obstacles, const FVector& AtM, const FVector& Up, double RadiusM, double HalfHeightM);

	inline FVector VelocityAtHatch(const FVector& ShipMps, const FVector& SpinRadSec, const FVector& LeverArmM)
	{
		return ShipMps + FVector::CrossProduct(SpinRadSec, LeverArmM);
	}

	inline bool CanBoard(double DistanceM, double RelativeSpeedMps)
	{
		return DistanceM <= 2.5 && RelativeSpeedMps <= 1.5;
	}
}
