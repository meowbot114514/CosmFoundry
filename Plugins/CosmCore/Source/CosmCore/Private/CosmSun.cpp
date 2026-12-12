#include "CosmSun.h"

namespace
{
	/** Width of the smooth eclipse edge, as a fraction of the body radius. */
	constexpr double PenumbraFraction = 0.15;
}

double CosmSun::EclipseFraction(const FVector& ShipUniM, const FVector& StarUniM,
	const FVector& BodyUniM, double BodyRadiusM)
{
	if (BodyRadiusM <= 0.0 || !FMath::IsFinite(BodyRadiusM))
	{
		return 0.0;
	}

	// The star cannot occlude itself: when the centre body is the star, there
	// is nothing between the observer and the light.
	if (FVector::DistSquared(BodyUniM, StarUniM) < 1.0)
	{
		return 0.0;
	}

	const FVector ToStar = StarUniM - ShipUniM;
	const double SegmentLengthM = ToStar.Size();
	if (SegmentLengthM <= 1.0)
	{
		return 0.0;
	}

	// Distance from the body centre to the ship -> star segment. The star is
	// effectively at infinity, so the shadow is a cylinder along ToStar.
	const FVector Offset = BodyUniM - ShipUniM;
	const double AlongM = FVector::DotProduct(Offset, ToStar / SegmentLengthM);
	if (AlongM <= 0.0 || AlongM >= SegmentLengthM)
	{
		return 0.0;
	}

	const FVector Closest = ShipUniM + ToStar * (AlongM / SegmentLengthM);
	const double MissDistanceM = FVector::Dist(Closest, BodyUniM);
	if (MissDistanceM >= BodyRadiusM)
	{
		return 0.0;
	}

	const double PenumbraM = FMath::Max(BodyRadiusM * PenumbraFraction, 1.0);
	return FMath::Clamp((BodyRadiusM - MissDistanceM) / PenumbraM, 0.0, 1.0);
}

CosmSun::FCosmSunState CosmSun::Evaluate(const FVector& ShipUniM, const FVector& StarUniM,
	const FVector& BodyUniM, double BodyRadiusM)
{
	FCosmSunState State;
	// Direction is always star minus observer. Deriving it from the centre
	// body degenerates to zero inside the star's own SOI (body == star).
	const FVector Direction = (StarUniM - ShipUniM).GetSafeNormal();
	if (!Direction.IsNearlyZero())
	{
		State.DirectionUni = Direction;
	}
	State.EclipseFraction = EclipseFraction(ShipUniM, StarUniM, BodyUniM, BodyRadiusM);
	return State;
}
double CosmSun::MaxEclipseFraction(const FVector& ShipUniM, const FVector& StarUniM,
	const TArray<FCosmSunOccluder>& Occluders)
{
	double MaxEclipse = 0.0;
	for (const FCosmSunOccluder& Occluder : Occluders)
	{
		MaxEclipse = FMath::Max(MaxEclipse,
			EclipseFraction(ShipUniM, StarUniM, Occluder.CentreUniM, Occluder.RadiusM));
		if (MaxEclipse >= 1.0)
		{
			break;
		}
	}
	return MaxEclipse;
}

double CosmSun::SunVisibility(const FVector& ShipUniM, const FVector& StarUniM,
	const TArray<FCosmSunOccluder>& Occluders)
{
	return 1.0 - MaxEclipseFraction(ShipUniM, StarUniM, Occluders);
}