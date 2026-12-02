#include "CosmMapOcclusion.h"

namespace CosmMapOcclusion
{
	bool IsPointOccludedBySphere(
		const FVector& Camera,
		const FVector& Point,
		const FVector& Center,
		double Radius)
	{
		const FVector ToPoint = Point - Camera;
		const double PointDist = ToPoint.Size();
		if (PointDist <= 1.0 || Radius <= 0.0)
		{
			return false;
		}
		const FVector Dir = ToPoint / PointDist;
		const FVector ToCenter = Center - Camera;
		const double Along = FVector::DotProduct(ToCenter, Dir);
		if (Along <= 0.0)
		{
			// The body is behind the camera; it cannot cover this point.
			return false;
		}
		const double PerpSq = ToCenter.SizeSquared() - Along * Along;
		const double RadiusSq = Radius * Radius;
		if (PerpSq >= RadiusSq)
		{
			return false;
		}
		const double Entry = Along - FMath::Sqrt(RadiusSq - PerpSq);
		return Entry > 1.0 && Entry < PointDist - 1.0;
	}

	bool IsSegmentOccludedBySphere(
		const FVector& Camera,
		const FVector& A,
		const FVector& B,
		const FVector& Center,
		double Radius)
	{
		// Five samples catch a chord whose endpoints sit outside the disc but
		// whose middle passes behind the body.
		constexpr int32 Samples = 4;
		for (int32 Index = 0; Index <= Samples; ++Index)
		{
			const double Alpha =
				static_cast<double>(Index) / static_cast<double>(Samples);
			const FVector Point = FMath::Lerp(A, B, Alpha);
			if (IsPointOccludedBySphere(Camera, Point, Center, Radius))
			{
				return true;
			}
		}
		return false;
	}
}
