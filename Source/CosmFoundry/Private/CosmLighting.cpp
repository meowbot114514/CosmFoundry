#include "CosmLighting.h"

namespace
{
	// Twilight band: fully day above +0.02 elevation, fully night below -0.12.
	constexpr double DayElevationRad = 0.02;
	constexpr double TwilightWidthRad = 0.14;
}

FCosmLightingState CosmLighting::BuildState(const FCosmLightingInput& Input)
{
	FCosmLightingState State;

	FVector Up = (Input.ShipUniM - Input.BodyUniM).GetSafeNormal();
	if (Up.IsNearlyZero())
	{
		Up = FVector::UpVector;
	}

	const CosmSun::FCosmSunState Sun = CosmSun::Evaluate(
		Input.ShipUniM, Input.StarUniM, Input.BodyUniM, Input.BodyRadiusM);
	State.SunDirectionUni = Sun.DirectionUni;
	State.EclipseFraction = Input.Occluders.Num() > 0
		? CosmSun::MaxEclipseFraction(Input.ShipUniM, Input.StarUniM, Input.Occluders)
		: Sun.EclipseFraction;
	State.SunIntensityScale = 1.0 - State.EclipseFraction;

	const double Elevation = FMath::Asin(FMath::Clamp(
		FVector::DotProduct(Up, State.SunDirectionUni), -1.0, 1.0));
	State.SunElevationRad = Elevation;

	const double NightT = FMath::Clamp(
		(DayElevationRad - Elevation) / TwilightWidthRad, 0.0, 1.0);
	State.NightFactor = NightT * NightT * (3.0 - 2.0 * NightT);

	State.AltitudeM = FVector::Dist(Input.ShipUniM, Input.BodyUniM) - Input.BodyRadiusM;
	State.bInAtmosphere = Input.AtmosphereTopM > 0.0
		&& State.AltitudeM < Input.AtmosphereTopM;

	return State;
}
FVector CosmLighting::SurfaceLightDirection(const FVector& SunDirectionTile)
{
	const FVector TowardSun = SunDirectionTile.GetSafeNormal();
	return TowardSun.IsNearlyZero() ? FVector(0.0, 0.0, -1.0) : -TowardSun;
}