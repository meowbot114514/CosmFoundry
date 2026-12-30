#pragma once

#include "CoreMinimal.h"

namespace CosmPlantGrid
{
	constexpr double PitchM = 9.;
	constexpr int32 HalfExtent = 10;
	constexpr double RangeM = 110.;
	inline FIntVector CenterCell(const FVector& P)
	{
		return FIntVector(FMath::RoundToInt(P.X/PitchM),FMath::RoundToInt(P.Y/PitchM),FMath::RoundToInt(P.Z/PitchM));
	}

	/**
	 * Select spherical lattice cells for an arbitrary pitch and footprint by
	 * intersecting columns with a one-pitch shell. Center is a body-fixed
	 * datum position in metres. HalfExtentOverride preserves the original
	 * near-field 21x21 column cap when > 0.
	 */
	template<class F>
	void VisitLattice(const FVector& Center, double R, double Pitch, double RangeM,
		F&& Accept, int32 HalfExtentOverride = 0)
	{
		const double P = FMath::Max(Pitch, 0.5);
		const int32 Half = HalfExtentOverride > 0 ? HalfExtentOverride
			: FMath::Max(1, FMath::CeilToInt(RangeM / P) + 1);
		const FIntVector Mid(
			FMath::RoundToInt(Center.X / P),
			FMath::RoundToInt(Center.Y / P),
			FMath::RoundToInt(Center.Z / P));
		const FVector Abs = Center.GetAbs();
		const int32 W = Abs.X >= Abs.Y && Abs.X >= Abs.Z ? 0 : (Abs.Y >= Abs.Z ? 1 : 2);
		const int32 U=(W+1)%3, V=(W+2)%3;
		const double Outer = FMath::Square(R+P*.5);
		const double Inner = FMath::Square(FMath::Max(0.,R-P*.5));
		const double RangeSq = RangeM*RangeM;
		for (int32 X=-Half; X<=Half; ++X)
		for (int32 Y=-Half; Y<=Half; ++Y)
		{
			FIntVector Id=Mid;
			Id[U]+=X;
			Id[V]+=Y;
			const double D=FMath::Square(Id[U]*P)+FMath::Square(Id[V]*P);
			if (D>Outer) { continue; }
			const int32 A=FMath::FloorToInt(FMath::Sqrt(FMath::Max(Inner-D,0.))/P);
			const int32 B=FMath::CeilToInt(FMath::Sqrt(Outer-D)/P);
			for (int32 Sign : {-1,1})
			{
				const int32 Min=FMath::Max(Sign<0 ? -B : A, Mid[W]-Half);
				const int32 Max=FMath::Min(Sign<0 ? -FMath::Max(1,A) : B, Mid[W]+Half);
				for (int32 I=Min; I<=Max; ++I)
				{
					Id[W]=I;
					const FVector Anchor=FVector(Id)*P;
					if (FMath::Abs(Anchor.Size()-R)<=P*.5 && (Anchor-Center).SizeSquared()<=RangeSq)
					{
						Accept(Id,Anchor);
					}
				}
			}
		}
	}

	/** Select the original near-field 9 m / 21x21 spherical lattice cells. */
	template<class F>
	void Visit(const FVector& Center, double R, F&& Accept)
	{
		VisitLattice(Center, R, PitchM, RangeM, [&](const FIntVector& Id, const FVector& Anchor)
		{
			Accept(Id, Anchor);
		}, HalfExtent);
	}
}
