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
	State.NightFactor = NightFactorFromSunElevationSin(
		FVector::DotProduct(Up, State.SunDirectionUni));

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

double CosmLighting::NightFactorFromSunElevationSin(double SunElevationSin)
{
	const double NightT = FMath::Clamp(
		(DayElevationRad - SunElevationSin) / TwilightWidthRad, 0.0, 1.0);
	return NightT * NightT * (3.0 - 2.0 * NightT);
}

double CosmLighting::AtmosphereSpaceVisibility(double AltitudeM, double AtmosphereTopM)
{
	const double Start = AtmosphereTopM * 0.90;
	const double End = AtmosphereTopM * 1.90;
	return FMath::Clamp((AltitudeM - Start) / FMath::Max(End - Start, 1.0), 0.0, 1.0);
}

bool FCosmAtmosphereLook::AtmosphereEquals(const FCosmAtmosphereLook& Other, float Tolerance) const
{
	auto Near = [Tolerance](float A, float B) { return FMath::IsNearlyEqual(A, B, Tolerance); };
	auto ColorNear = [Tolerance](const FLinearColor& A, const FLinearColor& B)
	{
		return FMath::IsNearlyEqual(A.R, B.R, Tolerance)
			&& FMath::IsNearlyEqual(A.G, B.G, Tolerance)
			&& FMath::IsNearlyEqual(A.B, B.B, Tolerance)
			&& FMath::IsNearlyEqual(A.A, B.A, Tolerance);
	};
	return bHasAtmosphere == Other.bHasAtmosphere
		&& FMath::IsNearlyEqual(H, Other.H, static_cast<double>(Tolerance))
		&& ColorNear(Rayleigh, Other.Rayleigh)
		&& ColorNear(Mie, Other.Mie)
		&& ColorNear(GroundAlbedo, Other.GroundAlbedo)
		&& ColorNear(SkyLuminanceFactor, Other.SkyLuminanceFactor)
		&& Near(RayleighScatteringScale, Other.RayleighScatteringScale)
		&& Near(RayleighExponentialDistribution, Other.RayleighExponentialDistribution)
		&& Near(MieScatteringScale, Other.MieScatteringScale)
		&& Near(MieAbsorptionScale, Other.MieAbsorptionScale)
		&& Near(MieAnisotropy, Other.MieAnisotropy)
		&& Near(MieExponentialDistribution, Other.MieExponentialDistribution)
		&& Near(MultiScatteringFactor, Other.MultiScatteringFactor)
		&& Near(OtherAbsorptionScale, Other.OtherAbsorptionScale);
}

bool FCosmAtmosphereLook::Equals(const FCosmAtmosphereLook& Other, float Tolerance) const
{
	auto Near = [Tolerance](float A, float B) { return FMath::IsNearlyEqual(A, B, Tolerance); };
	auto ColorNear = [Tolerance](const FLinearColor& A, const FLinearColor& B)
	{
		return FMath::IsNearlyEqual(A.R, B.R, Tolerance)
			&& FMath::IsNearlyEqual(A.G, B.G, Tolerance)
			&& FMath::IsNearlyEqual(A.B, B.B, Tolerance)
			&& FMath::IsNearlyEqual(A.A, B.A, Tolerance);
	};
	return bHasAtmosphere == Other.bHasAtmosphere
		&& FMath::IsNearlyEqual(H, Other.H, static_cast<double>(Tolerance))
		&& ColorNear(Rayleigh, Other.Rayleigh)
		&& ColorNear(Mie, Other.Mie)
		&& ColorNear(GroundAlbedo, Other.GroundAlbedo)
		&& ColorNear(SkyLuminanceFactor, Other.SkyLuminanceFactor)
		&& Near(RayleighScatteringScale, Other.RayleighScatteringScale)
		&& Near(RayleighExponentialDistribution, Other.RayleighExponentialDistribution)
		&& Near(MieScatteringScale, Other.MieScatteringScale)
		&& Near(MieAbsorptionScale, Other.MieAbsorptionScale)
		&& Near(MieAnisotropy, Other.MieAnisotropy)
		&& Near(MieExponentialDistribution, Other.MieExponentialDistribution)
		&& Near(MultiScatteringFactor, Other.MultiScatteringFactor)
		&& Near(OtherAbsorptionScale, Other.OtherAbsorptionScale)
		&& Near(SkyLightBaseIntensity, Other.SkyLightBaseIntensity)
		&& Near(ExposureBias, Other.ExposureBias)
		&& Near(BloomIntensity, Other.BloomIntensity)
		&& Near(ColorSaturation, Other.ColorSaturation);
}

FCosmAtmosphereLook CosmLighting::BuildAtmosphereLook(const FCosmAtmosphereLookInput& Input)
{
	FCosmAtmosphereLook Look;
	Look.bHasAtmosphere = Input.bHasAtmosphere;
	const double AtmoTopM = FMath::Max(Input.AtmosphereTopM, 1000.0);
	const double H = Input.bHasAtmosphere
		? FMath::Clamp(Input.AltitudeM / AtmoTopM, 0.0, 1.0) : 1.0;
	Look.H = H;
	auto Smooth = [](double A, double B, double X)
	{
		const double T = FMath::Clamp((X - A) / FMath::Max(B - A, 1.0e-6), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	};
	// Three artistic regimes: blue sky near the ground, thinner upper air and
	// a bright, very thin limb at near-orbit altitude.
	const double GroundW = 1.0 - Smooth(0.25, 0.55, H);
	const double OrbitW = Smooth(0.55, 0.92, H);
	const double UpperW = FMath::Clamp(1.0 - GroundW - OrbitW, 0.0, 1.0);
	auto Blend = [GroundW, UpperW, OrbitW](double G, double U, double O)
	{
		return G * GroundW + U * UpperW + O * OrbitW;
	};

	Look.ExposureBias = static_cast<float>(Blend(-2.1, -1.8, -0.95));
	Look.BloomIntensity = static_cast<float>(Blend(0.16, 0.09, 0.035));
	Look.ColorSaturation = static_cast<float>(Blend(1.035, 1.01, 1.0));
	if (!Input.bHasAtmosphere)
	{
		Look.SkyLightBaseIntensity = 0.01f;
		return Look;
	}

	// Scattering coefficients are per-km. Keep the surface column close to
	// Earth's optical depth so direct sunlight stays neutral for lit PBR
	// terrain. Above the air column (upper/orbit regimes) the column must get
	// *thinner*, not denser: an inflated orbital scale (previously 0.36) put a
	// blue veil over the whole shell seen from orbit and hid the surface.
	// 0.060 at orbit gives a ~0.25 vertical blue optical depth while the long
	// grazing limb path still produces a visible atmospheric rim.
	Look.RayleighScatteringScale = static_cast<float>(Blend(0.085, 0.095, 0.060));
	Look.MieScatteringScale = static_cast<float>(Blend(0.02, 0.01, 0.005));
	Look.MieAbsorptionScale = static_cast<float>(Blend(0.005, 0.004, 0.002));
	Look.MultiScatteringFactor = static_cast<float>(Blend(0.90, 1.15, 1.30));
	Look.OtherAbsorptionScale = static_cast<float>(Blend(0.002, 0.001, 0.0005));
	Look.RayleighExponentialDistribution = static_cast<float>(Blend(8.0, 8.0, 9.0));
	Look.MieAnisotropy = static_cast<float>(Blend(0.80, 0.68, 0.55));
	Look.MieExponentialDistribution = static_cast<float>(Blend(1.2, 1.2, 1.6));

	const FLinearColor Blue(0.055f, 0.16f, 0.42f, 1.0f);
	// WarmMix stays 0: replacing the blue Rayleigh with the warm tint made
	// ground-to-space view rays mix orange + blue into a mauve band.
	const float WarmMix = 0.0f;
	Look.Rayleigh = FMath::Lerp(Blue, Input.AtmosphereTint, WarmMix);
	// Mie haze is neutral grey; a blue-tinted aerosol turned the horizon teal.
	Look.Mie = FMath::Lerp(FLinearColor(0.30f, 0.29f, 0.27f), Input.AtmosphereTint * 0.55f, WarmMix);

	// Brighter ground sky compensates for the thinner Rayleigh column so the
	// daytime sky stays bright blue above lit terrain.
	const float GroundSkyGain = 3.2f;
	Look.SkyLuminanceFactor = FLinearColor(
		static_cast<float>(Blend(0.92 * GroundSkyGain, 0.62, 0.36)),
		static_cast<float>(Blend(0.92 * GroundSkyGain, 0.66, 0.42)),
		static_cast<float>(Blend(0.92 * GroundSkyGain, 0.78, 0.62)),
		1.0f);
	Look.SkyLightBaseIntensity = static_cast<float>(Blend(0.35, 0.16, 0.01));

	FLinearColor Albedo = Input.bHasOcean ? Input.OceanColor : Input.RockColor;
	if (Input.bHasBiomeTint)
	{
		Albedo = FMath::Lerp(Albedo, Input.BiomeTint, 0.45f);
	}
	Albedo *= 0.72f;
	Albedo.A = 1.0f;
	Look.GroundAlbedo = Albedo;

	// Grazing illumination warms the aerosol layer only. Leave daytime Rayleigh neutral.
	const double Twilight = 1.0 - Smooth(0.0, 0.21, FMath::Abs(Input.SunElevationSin));
	Look.Mie = FMath::Lerp(Look.Mie, FLinearColor(.42f,.28f,.18f), float(Twilight*.65));
	Look.ExposureBias -= float(.12*Twilight*UpperW);

	// Extra night-side exposure: only inside the lower atmosphere. The HUD
	// starfield draws after tone mapping, so dimming the 3D scene only makes
	// night terrain read as night instead of a dim daytime scene.
	double NightBias = 0.0;
	if (Input.AltitudeM < AtmoTopM * 2.0)
	{
		const double NightT = FMath::Clamp(
			(0.05 - Input.SunElevationSin) / 0.20, 0.0, 1.0);
		NightBias = -2.0 * NightT * (1.0 - Smooth(1.5, 2.0, Input.AltitudeM / AtmoTopM));
	}
	Look.ExposureBias += static_cast<float>(NightBias);
	return Look;
}