#include "CosmAtmosphere.h"

FCosmAirSample CosmAtmosphere::Sample(double DatumAltitudeM, double TopM, double DatumDensityKgM3,
	double ScaleHeightM, double SeaLevelM, double SeaTemperatureK)
{
	if (!(TopM > 0.0 && DatumAltitudeM < TopM && DatumDensityKgM3 > 0.0 && ScaleHeightM > 0.0
		&& SeaTemperatureK > 0.0 && FMath::IsFinite(DatumAltitudeM))) { return {}; }

	// Compressible dry gas, with designer-supplied pressure scale height at sea level.
	// Integrate d ln(p) / dz = -Tsea / (H T(z)) analytically across each layer.
	constexpr double GasConstant = 287.05;
	const double T0 = FMath::Clamp(SeaTemperatureK, 80.0, 1500.0);
	const double H = FMath::Max(ScaleHeightM, 1.0);
	const double SeaM = FMath::Clamp(SeaLevelM, 0.0, FMath::Min(TopM, H * 10.0));
	const double Z = FMath::Max(0.0, DatumAltitudeM - SeaM);
	const double TropopauseM = FMath::Min(1.25 * H, T0 * 0.28 / 0.0065);
	const double ColdTopM = 2.2 * H;
	const double WarmTopM = 5.5 * H;
	const double T1 = T0 - 0.0065 * FMath::Min(Z, TropopauseM);
	const double T2 = T1 + 0.0015 * FMath::Clamp(Z - ColdTopM, 0.0, WarmTopM - ColdTopM);
	const double T3 = T2 - 0.002 * FMath::Clamp(Z - WarmTopM, 0.0, FMath::Min(3.0 * H, 0.125 * T0 / 0.002));
	const double ColdEndM = WarmTopM + FMath::Min(3.0 * H, 0.125 * T0 / 0.002);
	const double Column = FMath::Loge(T0 / T1) / 0.0065
		+ FMath::Clamp(Z - TropopauseM, 0.0, ColdTopM - TropopauseM) / T1
		+ FMath::Loge(T2 / T1) / 0.0015 + FMath::Loge(T2 / T3) / 0.002
		+ FMath::Max(0.0, Z - ColdEndM) / T3;
	// Preserve the old exponential below the ocean reference and taper the last
	// 5 percent to avoid a finite pressure impulse at the rails boundary.
	const double Fade = FMath::SmoothStep(0.0, TopM * 0.05, TopM - DatumAltitudeM);
	const double Pressure = DatumDensityKgM3 * GasConstant * T0 * Fade
		* FMath::Exp(-(FMath::Clamp(DatumAltitudeM, 0.0, SeaM) + T0 * Column) / H);
	return {T3, Pressure / (GasConstant * T3), FMath::Sqrt(1.4 * GasConstant * T3), Pressure};
}
