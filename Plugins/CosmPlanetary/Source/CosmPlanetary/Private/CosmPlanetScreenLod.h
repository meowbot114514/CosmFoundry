#pragma once

#include "CoreMinimal.h"

namespace CosmPlanetScreenLod
{
	// Hysteresis is expressed in physical pixels. Resolve large teleports in one call.
	inline int32 Choose(double DiameterPx, int32 Current)
	{
		if (!FMath::IsFinite(DiameterPx) || DiameterPx < 0) { return 0; }
		constexpr double Threshold[] = {800.0, 320.0, 84.0, 24.0};
		int32 Tier = FMath::Clamp(Current, 0, 4);
		while (Tier > 0 && DiameterPx > Threshold[Tier-1] * 1.12) { --Tier; }
		while (Tier < 4 && DiameterPx < Threshold[Tier] * .88) { ++Tier; }
		return Tier;
	}

	// Every tier must fit in the procedural mesh's half-float UV stream.
	// Translate by full material periods to retain the body's texture phase.
	inline FVector WrapDetailMeters(const FVector& P)
	{
		const auto Wrap = [](double V) { return V - 4096.0 * FMath::RoundToDouble(V / 4096.0); };
		return FVector(Wrap(P.X), Wrap(P.Y), Wrap(P.Z));
	}

	// Horizontal FOV; radius and camera distance are in the same world units.
	inline double DiameterPx(double Radius, double Distance, double FovDeg, double Width)
	{
		if (!(Radius > 0 && Distance > Radius && FovDeg > 0 && FovDeg < 179 && Width > 0))
		{
			return TNumericLimits<double>::Max();
		}
		return Width * Radius / (FMath::Tan(FMath::DegreesToRadians(.5 * FovDeg))
			* FMath::Sqrt((Distance - Radius) * (Distance + Radius)));
	}

	constexpr int32 Resolution[] = {0,128,64,16,8};
}
