#include "CosmRecovery.h"

namespace
{
	/** Canopy drag coefficient, folded into the rated area. */
	constexpr double ChuteCd = 1.2;
	/** Lowest descent rate that still counts as a deployment request. */
	constexpr double MinDescentMps = 5.0;
	/** Chutes open below this altitude above ground level. */
	constexpr double MaxDeployAltitudeM = 2500.0;
	/** Above this dynamic pressure the canopy would be torn away. */
	constexpr double MaxDeployDynamicPressurePa = 40000.0;
	/** A shield covering the whole cross-section removes part of the heat. */
	constexpr double MaxShieldHeatReduction = 0.65;
}

bool CosmRecovery::ShouldDeployParachutes(
	double AltitudeAglM, double VerticalSpeedMps, double DynamicPressurePa)
{
	return VerticalSpeedMps < -MinDescentMps
		&& AltitudeAglM > 0.0
		&& AltitudeAglM < MaxDeployAltitudeM
		&& DynamicPressurePa < MaxDeployDynamicPressurePa;
}

double CosmRecovery::ChuteDragN(double DensityKgM3, double SpeedMps, double AreaM2)
{
	if (!FMath::IsFinite(DensityKgM3) || !FMath::IsFinite(SpeedMps) || !FMath::IsFinite(AreaM2)
		|| DensityKgM3 <= 0.0 || SpeedMps <= 0.0 || AreaM2 <= 0.0)
	{
		return 0.0;
	}
	return 0.5 * DensityKgM3 * SpeedMps * SpeedMps * AreaM2 * ChuteCd;
}

double CosmRecovery::HeatFluxScale(double ShieldCoverage01)
{
	const double Coverage = FMath::Clamp(ShieldCoverage01, 0.0, 1.0);
	return 1.0 - MaxShieldHeatReduction * Coverage;
}

double CosmRecovery::LegSpringScale(bool bHasLegs)
{
	// Gear spreads the impact over a longer stroke, so the spring is softer.
	return bHasLegs ? 0.45 : 1.0;
}

double CosmRecovery::LegDampingScale(bool bHasLegs)
{
	// ... and the damper has to remove more energy to avoid a bounce.
	return bHasLegs ? 1.35 : 1.0;
}