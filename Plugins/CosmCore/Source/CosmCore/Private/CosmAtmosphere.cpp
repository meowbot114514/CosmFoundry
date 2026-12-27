#include "CosmAtmosphere.h"

FCosmAirSample CosmAtmosphere::Sample(double DatumAltitudeM, double TopM, double DatumDensityKgM3,
	double ScaleHeightM, double SeaLevelM, double SeaTemperatureK)
{
	if (!(TopM > 0.0 && DatumAltitudeM < TopM && DatumDensityKgM3 > 0.0 && ScaleHeightM > 0.0
		&& SeaTemperatureK > 0.0 && FMath::IsFinite(DatumAltitudeM))) { return {}; }

	// Compressible dry gas with a dimensionless temperature profile T/T0 = f(Z/H).
	// Lapse rates scale with T0/H and are calibrated on Earth-like values
	// (T0=288.15 K, H=R*T0/g0=8434.425 m -> 6.5, 1.5 and 2.0 K/km), so every T0/H
	// column stays physical (d ln rho / dz < 0 in the troposphere) and shares the
	// same vertical structure. Integrate d ln(p) / dz = -T0 / (H T(z)) analytically.
	constexpr double GasConstant = 287.05;
	const double T0 = FMath::Clamp(SeaTemperatureK, 80.0, 1500.0);
	const double H = FMath::Max(ScaleHeightM, 1.0);
	const double SeaM = FMath::Clamp(SeaLevelM, 0.0, FMath::Min(TopM, H * 10.0));
	const double Z = FMath::Max(0.0, DatumAltitudeM - SeaM);
	constexpr double ReferenceTemperatureK = 288.15;
	constexpr double ReferenceScaleHeightM = 287.05 * 288.15 / 9.80665;
	const double LapseScale = (T0 / H) * (ReferenceScaleHeightM / ReferenceTemperatureK);
	const double TropLapse = 0.0065 * LapseScale;
	const double WarmLapse = 0.0015 * LapseScale;
	const double CoolLapse = 0.0020 * LapseScale;
	const double TropopauseM = FMath::Min(1.25 * H, T0 * 0.28 / TropLapse);
	const double ColdTopM = 2.2 * H;
	const double WarmTopM = 5.5 * H;
	const double T1 = T0 - TropLapse * FMath::Min(Z, TropopauseM);
	const double T2 = T1 + WarmLapse * FMath::Clamp(Z - ColdTopM, 0.0, WarmTopM - ColdTopM);
	const double ColdDropM = FMath::Min(3.0 * H, 0.125 * T0 / CoolLapse);
	const double T3 = T2 - CoolLapse * FMath::Clamp(Z - WarmTopM, 0.0, ColdDropM);
	const double ColdEndM = WarmTopM + ColdDropM;
	const double Column = FMath::Loge(T0 / T1) / TropLapse
		+ FMath::Clamp(Z - TropopauseM, 0.0, ColdTopM - TropopauseM) / T1
		+ FMath::Loge(T2 / T1) / WarmLapse + FMath::Loge(T2 / T3) / CoolLapse
		+ FMath::Max(0.0, Z - ColdEndM) / T3;
	// Preserve the old exponential below the ocean reference and taper the last
	// 5 percent to avoid a finite pressure impulse at the rails boundary.
	const double Fade = FMath::SmoothStep(0.0, TopM * 0.05, TopM - DatumAltitudeM);
	const double Pressure = DatumDensityKgM3 * GasConstant * T0 * Fade
		* FMath::Exp(-(FMath::Clamp(DatumAltitudeM, 0.0, SeaM) + T0 * Column) / H);
	return {T3, Pressure / (GasConstant * T3), FMath::Sqrt(1.4 * GasConstant * T3), Pressure};
}
