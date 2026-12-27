#if WITH_DEV_AUTOMATION_TESTS

#include "CosmOrbitalTypes.h"
#include "Misc/AutomationTest.h"

// Reference-driven checks for the shared atmosphere profile. The tolerance bands,
// parameter matrix and proposed model revisions live in Docs/Design/AERO_VALIDATION.md.
namespace
{
	constexpr double AirGasConstant = 287.05;
	constexpr double AirGamma = 1.4;

	struct FReferenceAirRow
	{
		double AltitudeM;
		double TemperatureK;
		double PressurePa;
		double DensityKgM3;
		double SoundSpeedMps;
	};

	// U.S. Standard Atmosphere, 1976 (NOAA-S/T 76-1562 / NASA TM X-74335),
	// tabulated at geometric altitudes. Values rounded only to the table precision.
	const FReferenceAirRow USSA76Rows[] = {
		{0.0, 288.15, 101325.0, 1.224999, 340.29},
		{2000.0, 275.15, 79495.215, 1.006490, 332.53},
		{5000.0, 255.65, 54019.911, 0.736115, 320.53},
		{8000.0, 236.15, 35599.811, 0.525167, 308.06},
		{10000.0, 223.15, 26435.999, 0.412702, 299.46},
		{11000.0, 216.65, 22632.001, 0.363917, 295.07},
		{15000.0, 216.65, 12044.537, 0.193673, 295.07},
		{20000.0, 216.65, 5474.800, 0.088033, 295.07},
		{25000.0, 221.65, 2510.983, 0.039465, 298.46},
		{30000.0, 226.65, 1171.800, 0.018011, 301.80},
		{35000.0, 237.05, 558.918, 0.008214, 308.65},
		{40000.0, 251.05, 277.520, 0.003851, 317.63},
		{45000.0, 265.05, 143.134, 0.001881, 326.37},
		{50000.0, 270.65, 75.944, 0.000978, 329.80},
		{55000.0, 259.45, 39.969, 0.000537, 322.90},
		{60000.0, 245.45, 20.314, 0.000288, 314.07},
		{70000.0, 217.45, 4.634, 0.000074, 295.61},
		{80000.0, 196.65, 0.886, 0.0000157, 281.12},
	};

	struct FAtmosphereCase
	{
		const TCHAR* Name;
		double DensityKgM3;
		double ScaleHeightM;
		double SeaTemperatureK;
		double TopM;
		double SeaLevelM;
	};

	// Earth-like calibration uses H = R * T0 / g0 (287.05 * 288.15 / 9.80665).
	constexpr double EarthLikeScaleHeightM = 8434.425364;

	const FAtmosphereCase AtmosphereCases[] = {
		{TEXT("EarthLike"), 1.225, EarthLikeScaleHeightM, 288.15, 100000.0, 0.0},
		{TEXT("Foundry1Config"), 1.41229, 8434.43, 288.15, 100000.0, 1200.0},
		{TEXT("Ceria"), 1.225, 8500.0, 243.15, 60000.0, 0.0},
		{TEXT("MarsLike"), 0.020, 11100.0, 210.0, 80000.0, 0.0},
		{TEXT("VenusLike"), 65.0, 15900.0, 737.0, 200000.0, 0.0},
		{TEXT("EarthSea1500"), 1.225, EarthLikeScaleHeightM, 288.15, 100000.0, 1500.0},
		{TEXT("HotThin"), 0.05, 6000.0, 500.0, 50000.0, 0.0},
		{TEXT("ColdDense"), 2.5, 7600.0, 200.0, 90000.0, 0.0},
		{TEXT("TitanLike"), 5.3, 20000.0, 94.0, 600000.0, 0.0},
	};

	FCosmBodyInfo MakeAirBody(double DensityKgM3, double ScaleHeightM, double SeaTemperatureK,
		double TopM, double SeaLevelM)
	{
		FCosmBodyInfo Body;
		Body.AtmosphereDensityKgM3 = DensityKgM3;
		Body.AtmosphereScaleHeightM = ScaleHeightM;
		Body.SeaTemperatureK = SeaTemperatureK;
		Body.AtmosphereTopM = TopM;
		Body.SeaLevelM = SeaLevelM;
		return Body;
	}

	FCosmBodyInfo MakeAirBody(const FAtmosphereCase& Case)
	{
		return MakeAirBody(Case.DensityKgM3, Case.ScaleHeightM, Case.SeaTemperatureK, Case.TopM, Case.SeaLevelM);
	}

	bool CheckAirThermodynamics(FAutomationTestBase& Test, const FCosmAirSample& Air, const FString& Context)
	{
		if (!Test.TestTrue(*FString::Printf(TEXT("%s: air is finite and positive"), *Context),
			FMath::IsFinite(Air.TemperatureK) && FMath::IsFinite(Air.DensityKgM3) && FMath::IsFinite(Air.PressurePa)
			&& FMath::IsFinite(Air.SoundSpeedMps) && Air.TemperatureK > 0.0 && Air.DensityKgM3 > 0.0
			&& Air.PressurePa > 0.0 && Air.SoundSpeedMps > 0.0))
		{
			return false;
		}
		const double IdealPressure = AirGasConstant * Air.DensityKgM3 * Air.TemperatureK;
		if (!Test.TestTrue(*FString::Printf(TEXT("%s: p = rho R T"), *Context),
			FMath::IsNearlyEqual(Air.PressurePa, IdealPressure, 1.0e-9 * FMath::Max(1.0, IdealPressure))))
		{
			return false;
		}
		const double IdealSound = FMath::Sqrt(AirGamma * AirGasConstant * Air.TemperatureK);
		if (!Test.TestTrue(*FString::Printf(TEXT("%s: a = sqrt(gamma R T)"), *Context),
			FMath::IsNearlyEqual(Air.SoundSpeedMps, IdealSound, 1.0e-9 * IdealSound)))
		{
			return false;
		}
		return true;
	}
}

// Earth-like parameters (USSA76 calibration set) against the published table.
// The tolerance bands are the accepted accuracy floor of the current analytic
// three-ramp profile; tightening them requires the real USSA76 layer scheme.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAirUSSA76Test, "CosmFoundry.Orbital.AtmosphereUSSA76",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAirUSSA76Test::RunTest(const FString&)
{
	const FCosmBodyInfo Earth = MakeAirBody(1.225, EarthLikeScaleHeightM, 288.15, 100000.0, 0.0);
	for (const FReferenceAirRow& Row : USSA76Rows)
	{
		const FCosmAirSample Air = Earth.SampleAir(Row.AltitudeM);
		const FString Context = FString::Printf(TEXT("USSA76 %.0f m"), Row.AltitudeM);
		if (!CheckAirThermodynamics(*this, Air, Context))
		{
			return false;
		}
		double TempTol = 0.25, PressTol = 0.25, DensityTol = 0.25, SoundTol = 0.25;
		if (Row.AltitudeM > 10000.0 && Row.AltitudeM <= 20000.0) { TempTol = 2.6; PressTol = 3.0; DensityTol = 2.0; SoundTol = 1.4; }
		else if (Row.AltitudeM > 20000.0 && Row.AltitudeM <= 30000.0) { TempTol = 5.0; PressTol = 8.0; DensityTol = 3.5; SoundTol = 2.6; }
		else if (Row.AltitudeM > 30000.0 && Row.AltitudeM <= 50000.0) { TempTol = 6.8; PressTol = 13.0; DensityTol = 16.5; SoundTol = 3.6; }
		else if (Row.AltitudeM > 50000.0 && Row.AltitudeM <= 70000.0) { TempTol = 6.5; PressTol = 4.5; DensityTol = 11.0; SoundTol = 3.5; }
		else if (Row.AltitudeM > 70000.0) { TempTol = 16.0; PressTol = 13.0; DensityTol = 4.0; SoundTol = 8.0; }
		auto ErrorPct = [](double Value, double Reference)
		{
			return FMath::Abs(Value - Reference) / FMath::Max(Reference, 1.0e-30) * 100.0;
		};
		TestTrue(*FString::Printf(TEXT("%s: T %.2f K vs %.2f K (%.2f%% <= %.2f%%)"),
			*Context, Air.TemperatureK, Row.TemperatureK, ErrorPct(Air.TemperatureK, Row.TemperatureK), TempTol),
			ErrorPct(Air.TemperatureK, Row.TemperatureK) <= TempTol);
		TestTrue(*FString::Printf(TEXT("%s: p %.3f Pa vs %.3f Pa (%.2f%% <= %.2f%%)"),
			*Context, Air.PressurePa, Row.PressurePa, ErrorPct(Air.PressurePa, Row.PressurePa), PressTol),
			ErrorPct(Air.PressurePa, Row.PressurePa) <= PressTol);
		TestTrue(*FString::Printf(TEXT("%s: rho %.8g vs %.8g kg/m3 (%.2f%% <= %.2f%%)"),
			*Context, Air.DensityKgM3, Row.DensityKgM3, ErrorPct(Air.DensityKgM3, Row.DensityKgM3), DensityTol),
			ErrorPct(Air.DensityKgM3, Row.DensityKgM3) <= DensityTol);
		TestTrue(*FString::Printf(TEXT("%s: a %.2f m/s vs %.2f m/s (%.2f%% <= %.2f%%)"),
			*Context, Air.SoundSpeedMps, Row.SoundSpeedMps, ErrorPct(Air.SoundSpeedMps, Row.SoundSpeedMps), SoundTol),
			ErrorPct(Air.SoundSpeedMps, Row.SoundSpeedMps) <= SoundTol);
	}
	return true;
}

// Cross-atmosphere realism invariants: thermodynamic identities, monotonic decay,
// layer continuity, sea-level anchoring and parameter scaling for several
// planetary atmosphere values (Earth-like, game configs, Mars/Venus-likes and offsets).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAirAtmosphereSweepTest, "CosmFoundry.Orbital.AtmosphereSweep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAirAtmosphereSweepTest::RunTest(const FString&)
{
	for (const FAtmosphereCase& Case : AtmosphereCases)
	{
		const FCosmBodyInfo Body = MakeAirBody(Case);
		const double T0 = FMath::Clamp(Case.SeaTemperatureK, 80.0, 1500.0);
		const double H = FMath::Max(Case.ScaleHeightM, 1.0);
		const double SeaM = FMath::Clamp(Case.SeaLevelM, 0.0, FMath::Min(Case.TopM, H * 10.0));

		// Datum density is anchored at altitude 0; sea-level temperature at SeaLevelM.
		const FCosmAirSample Datum = Body.SampleAir(0.0);
		TestTrue(*FString::Printf(TEXT("%s: datum density preserved"), Case.Name),
			FMath::IsNearlyEqual(Datum.DensityKgM3, Case.DensityKgM3, 1.0e-9 * Case.DensityKgM3));
		const FCosmAirSample Sea = Body.SampleAir(SeaM);
		TestTrue(*FString::Printf(TEXT("%s: sea-level temperature equals configured T0"), Case.Name),
			FMath::IsNearlyEqual(Sea.TemperatureK, T0, 1.0e-9 * T0));
		const double SeaSound = FMath::Sqrt(AirGamma * AirGasConstant * T0);
		TestTrue(*FString::Printf(TEXT("%s: sea-level sound speed equals sqrt(gamma R T0)"), Case.Name),
			FMath::IsNearlyEqual(Sea.SoundSpeedMps, SeaSound, 1.0e-9 * SeaSound));

		// Monotonic, continuous and thermodynamically consistent through the column.
		FCosmAirSample Previous;
		bool bHasPrevious = false;
		const int32 Steps = 400;
		for (int32 Step = 1; Step < Steps; ++Step)
		{
			const double Altitude = Case.TopM * static_cast<double>(Step) / static_cast<double>(Steps);
			const FCosmAirSample Air = Body.SampleAir(Altitude);
			const FString Context = FString::Printf(TEXT("%s %.0f m"), Case.Name, Altitude);
			if (!CheckAirThermodynamics(*this, Air, Context))
			{
				return false;
			}
			if (bHasPrevious && !TestTrue(*FString::Printf(TEXT("%s: pressure and density decrease with altitude"), *Context),
				Air.PressurePa < Previous.PressurePa && Air.DensityKgM3 < Previous.DensityKgM3))
			{
				return false;
			}
			Previous = Air;
			bHasPrevious = true;
		}

		// Above and at the top: vacuum; background temperature 3 K.
		for (const double Altitude : {Case.TopM, Case.TopM + 1.0, Case.TopM * 2.0})
		{
			const FCosmAirSample Vacuum = Body.SampleAir(Altitude);
			TestTrue(*FString::Printf(TEXT("%s: vacuum at/above top %.0f m"), Case.Name, Altitude),
				Vacuum.DensityKgM3 == 0.0 && Vacuum.PressurePa == 0.0 && Vacuum.SoundSpeedMps == 0.0
				&& Vacuum.TemperatureK == 3.0);
		}

		// Continuity at analytic layer edges (tropopause, cold top, warm top, cold end).
		const double TropM = FMath::Min(1.25 * H, T0 * 0.28 / 0.0065);
		const double ColdM = 2.2 * H;
		const double WarmM = 5.5 * H;
		const double ColdEndM = WarmM + FMath::Min(3.0 * H, 0.125 * T0 / 0.002);
		for (const double OffsetM : {TropM, ColdM, WarmM, ColdEndM})
		{
			const double Edge = SeaM + OffsetM;
			if (Edge <= 0.0 || Edge >= Case.TopM * 0.95)
			{
				continue;
			}
			const FCosmAirSample Low = Body.SampleAir(Edge - 0.001);
			const FCosmAirSample High = Body.SampleAir(Edge + 0.001);
			TestTrue(*FString::Printf(TEXT("%s: continuous at layer edge %.0f m"), Case.Name, Edge),
				FMath::Abs(Low.PressurePa - High.PressurePa) <= 1.0e-5 * FMath::Max(Low.PressurePa, 1.0e-30)
				&& FMath::Abs(Low.DensityKgM3 - High.DensityKgM3) <= 1.0e-5 * Low.DensityKgM3
				&& FMath::Abs(Low.TemperatureK - High.TemperatureK) <= 1.0e-4 * Low.TemperatureK);
		}

		// Hydrostatic consistency of the constructed profile: d ln p / dz = -(T0 / H) / T(z).
		for (const double Frac : {0.15, 0.35, 0.55, 0.75})
		{
			const double Altitude = SeaM + Frac * (Case.TopM - SeaM);
			if (Altitude <= 1.0 || Altitude >= Case.TopM * 0.93)
			{
				continue;
			}
			const double Delta = 0.5;
			const double Low = FMath::Loge(Body.SampleAir(Altitude - Delta).PressurePa);
			const double High = FMath::Loge(Body.SampleAir(Altitude + Delta).PressurePa);
			const double Slope = -(High - Low) / (2.0 * Delta);
			const double Expected = (T0 / H) / Body.SampleAir(Altitude).TemperatureK;
			TestTrue(*FString::Printf(TEXT("%s: local pressure scale height matches T(z) at %.0f m (%.8g vs %.8g)"),
				Case.Name, Altitude, Slope, Expected),
				FMath::IsNearlyEqual(Slope, Expected, 1.0e-4 * Expected));
		}
	}

	// Parameter scaling laws (real-gas identities must remain: T and a independent of density).
	for (const int32 CaseIndex : {0, 7})
	{
		const FAtmosphereCase& Case = AtmosphereCases[CaseIndex];
		const FCosmBodyInfo Body = MakeAirBody(Case);
		const FCosmBodyInfo DoubleDensity = MakeAirBody(Case.DensityKgM3 * 2.0, Case.ScaleHeightM,
			Case.SeaTemperatureK, Case.TopM, Case.SeaLevelM);
		const FCosmBodyInfo Warmer = MakeAirBody(Case.DensityKgM3, Case.ScaleHeightM,
			Case.SeaTemperatureK * 1.1, Case.TopM, Case.SeaLevelM);
		const FCosmBodyInfo Thicker = MakeAirBody(Case.DensityKgM3, Case.ScaleHeightM * 1.25,
			Case.SeaTemperatureK, Case.TopM, Case.SeaLevelM);
		for (const double Frac : {0.3, 0.6})
		{
			const double Altitude = Case.TopM * Frac;
			const FCosmAirSample Base = Body.SampleAir(Altitude);
			const FCosmAirSample Dense = DoubleDensity.SampleAir(Altitude);
			const FCosmAirSample Hot = Warmer.SampleAir(Altitude);
			const FCosmAirSample Thick = Thicker.SampleAir(Altitude);
			const FString Context = FString::Printf(TEXT("%s %.0f m"), Case.Name, Altitude);
			TestTrue(*FString::Printf(TEXT("%s: density scaling doubles p and rho only"), *Context),
				FMath::IsNearlyEqual(Dense.PressurePa, 2.0 * Base.PressurePa, 1.0e-9 * Dense.PressurePa)
				&& FMath::IsNearlyEqual(Dense.DensityKgM3, 2.0 * Base.DensityKgM3, 1.0e-9 * Dense.DensityKgM3)
				&& FMath::IsNearlyEqual(Dense.TemperatureK, Base.TemperatureK, 1.0e-12 * Base.TemperatureK)
				&& FMath::IsNearlyEqual(Dense.SoundSpeedMps, Base.SoundSpeedMps, 1.0e-12 * Base.SoundSpeedMps));
			TestTrue(*FString::Printf(TEXT("%s: warmer sea level warms the column and raises sound speed"), *Context),
				Hot.TemperatureK > Base.TemperatureK && Hot.SoundSpeedMps > Base.SoundSpeedMps);
			TestTrue(*FString::Printf(TEXT("%s: larger scale height holds more air at altitude"), *Context),
				Thick.DensityKgM3 > Base.DensityKgM3 && Thick.PressurePa > Base.PressurePa);
		}
	}

	// Raising SeaLevelM shifts the temperature profile upward while the datum density stays at 0 m:
	// at the same height above sea level, rho scales by exp(-SeaLevelM / H).
	{
		const FAtmosphereCase& Offset = AtmosphereCases[5];
		const FCosmBodyInfo OffsetBody = MakeAirBody(Offset);
		const FCosmBodyInfo ZeroBody = MakeAirBody(Offset.DensityKgM3, Offset.ScaleHeightM,
			Offset.SeaTemperatureK, Offset.TopM, 0.0);
		const FCosmAirSample Shifted = OffsetBody.SampleAir(Offset.SeaLevelM + 3000.0);
		const FCosmAirSample Plain = ZeroBody.SampleAir(3000.0);
		const double Scale = FMath::Exp(-Offset.SeaLevelM / Offset.ScaleHeightM);
		TestTrue(TEXT("Sea-level offset shifts temperature profile"),
			FMath::IsNearlyEqual(Shifted.TemperatureK, Plain.TemperatureK, 1.0e-9 * Plain.TemperatureK));
		TestTrue(TEXT("Sea-level offset keeps datum anchor"),
			FMath::IsNearlyEqual(Shifted.DensityKgM3, Plain.DensityKgM3 * Scale, 1.0e-9 * Shifted.DensityKgM3)
			&& FMath::IsNearlyEqual(Shifted.PressurePa, Plain.PressurePa * Scale, 1.0e-9 * Shifted.PressurePa));
	}

	// Warm sea-level sound speed scaling (a ~ sqrt(T0)).
	{
		const FCosmBodyInfo Base = MakeAirBody(1.225, EarthLikeScaleHeightM, 288.15, 100000.0, 0.0);
		const FCosmBodyInfo Hot = MakeAirBody(1.225, EarthLikeScaleHeightM, 288.15 * 1.1, 100000.0, 0.0);
		TestTrue(TEXT("Sound speed at sea level scales with sqrt(T0)"),
			FMath::IsNearlyEqual(Hot.SampleAir(0.0).SoundSpeedMps, Base.SampleAir(0.0).SoundSpeedMps * FMath::Sqrt(1.1),
				1.0e-9 * Hot.SampleAir(0.0).SoundSpeedMps));
	}
	return true;
}

// Input clamps and boundaries that keep the analytic profile safe for any config.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAirAtmosphereEdgesTest, "CosmFoundry.Orbital.AtmosphereEdges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAirAtmosphereEdgesTest::RunTest(const FString&)
{
	// Airless bodies: even below the datum everything is vacuum at 3 K.
	{
		const FCosmBodyInfo Vacuum = MakeAirBody(0.0, 9000.0, 288.15, 0.0, 0.0);
		for (const double Altitude : {-1000.0, 0.0, 50000.0})
		{
			const FCosmAirSample Air = Vacuum.SampleAir(Altitude);
			TestTrue(TEXT("Airless body returns vacuum"), Air.DensityKgM3 == 0.0 && Air.PressurePa == 0.0
				&& Air.SoundSpeedMps == 0.0 && Air.TemperatureK == 3.0);
		}
	}
	// Temperature clamp: T0 is clamped to [80, 1500] K.
	{
		const FCosmBodyInfo Cold = MakeAirBody(1.225, 8434.425364, 1.0, 100000.0, 0.0);
		const FCosmBodyInfo Hot = MakeAirBody(1.225, 8434.425364, 5000.0, 100000.0, 0.0);
		TestTrue(TEXT("Cold T0 clamps to 80 K"), FMath::IsNearlyEqual(Cold.SampleAir(0.0).TemperatureK, 80.0, 1.0e-9));
		TestTrue(TEXT("Hot T0 clamps to 1500 K"), FMath::IsNearlyEqual(Hot.SampleAir(0.0).TemperatureK, 1500.0, 1.0e-9));
	}
	// Below the datum the density stays anchored (no extrapolated increase).
	{
		const FCosmBodyInfo Earth = MakeAirBody(1.225, EarthLikeScaleHeightM, 288.15, 100000.0, 0.0);
		const FCosmAirSample Below = Earth.SampleAir(-1000.0);
		TestTrue(TEXT("Below datum stays finite and anchored at datum density"),
			FMath::IsNearlyEqual(Below.DensityKgM3, 1.225, 1.0e-9) && Below.PressurePa > 0.0);
	}
	// Degenerate scale heights stay finite, thermodynamically consistent and non-increasing
	// (underflow to zero density counts as vacuum at altitude).
	for (const double H : {1.0, 100.0, 20000.0})
	{
		const FCosmBodyInfo Body = MakeAirBody(1.225, H, 288.15, 100000.0, 0.0);
		double PreviousPressure = TNumericLimits<double>::Max();
		double PreviousDensity = TNumericLimits<double>::Max();
		for (int32 Step = 0; Step < 100; ++Step)
		{
			const double Altitude = Step * 1000.0;
			const FCosmAirSample Air = Body.SampleAir(Altitude);
			TestTrue(TEXT("Edge profile finite and positive temperature"),
				FMath::IsFinite(Air.TemperatureK) && Air.TemperatureK > 0.0
				&& FMath::IsFinite(Air.PressurePa) && Air.PressurePa >= 0.0
				&& FMath::IsFinite(Air.DensityKgM3) && Air.DensityKgM3 >= 0.0
				&& FMath::IsFinite(Air.SoundSpeedMps) && Air.SoundSpeedMps > 0.0);
			TestTrue(TEXT("Edge profile keeps p = rho R T"),
				FMath::IsNearlyEqual(Air.PressurePa, AirGasConstant * Air.DensityKgM3 * Air.TemperatureK,
					1.0e-9 * FMath::Max(1.0, Air.PressurePa)));
			TestTrue(TEXT("Edge profile stays non-increasing"),
				Air.PressurePa <= PreviousPressure + 1.0e-9 && Air.DensityKgM3 <= PreviousDensity + 1.0e-12);
			PreviousPressure = Air.PressurePa;
			PreviousDensity = Air.DensityKgM3;
		}
	}
	return true;
}

// The dimensionless lapse revision: cold deep atmospheres (T0/H below the old fixed
// 6.5 K/km threshold, e.g. Titan-like T0=94 K, H=20000 m) now decay monotonically, and
// two atmospheres with the same T0/H share normalized T/T0, p/p0 and rho/rho0 at equal Z/H.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAirLapseScalingTest, "CosmFoundry.Orbital.AtmosphereLapseScaling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAirLapseScalingTest::RunTest(const FString&)
{
	const FCosmBodyInfo TitanLike = MakeAirBody(5.3, 20000.0, 94.0, 600000.0, 0.0);
	const FCosmAirSample Surface = TitanLike.SampleAir(0.0);
	const FCosmAirSample ThreeKm = TitanLike.SampleAir(3000.0);
	AddInfo(FString::Printf(
		TEXT("LapseScaling: T0/H=%.3g K/m vs old fixed 0.0065 K/m; rho(0)=%.4f, rho(3000 m)=%.4f"),
		94.0 / 20000.0, Surface.DensityKgM3, ThreeKm.DensityKgM3));
	TestTrue(TEXT("Cold deep atmosphere stays denser at the surface"), ThreeKm.DensityKgM3 < Surface.DensityKgM3);
	TestTrue(TEXT("Cold deep atmosphere pressure decreases with altitude"), ThreeKm.PressurePa < Surface.PressurePa);

	// Dimensionless similarity: (T0, H) and (2*T0, 2*H) share T/T0 and p/p0 at equal Z/H.
	const FCosmBodyInfo Base = MakeAirBody(1.2, 8000.0, 240.0, 120000.0, 0.0);
	const FCosmBodyInfo Scaled = MakeAirBody(1.2, 16000.0, 480.0, 240000.0, 0.0);
	const FCosmAirSample BaseDatum = Base.SampleAir(0.0);
	const FCosmAirSample ScaledDatum = Scaled.SampleAir(0.0);
	for (const double HeightOverH : {0.4, 0.9, 1.7, 2.8, 4.2})
	{
		const FCosmAirSample A = Base.SampleAir(HeightOverH * 8000.0);
		const FCosmAirSample B = Scaled.SampleAir(HeightOverH * 16000.0);
		TestTrue(*FString::Printf(TEXT("Dimensionless similarity at Z/H=%.1f"), HeightOverH),
			FMath::IsNearlyEqual(A.TemperatureK / 240.0, B.TemperatureK / 480.0, 1.0e-12)
			&& FMath::IsNearlyEqual(A.PressurePa / BaseDatum.PressurePa, B.PressurePa / ScaledDatum.PressurePa, 1.0e-12)
			&& FMath::IsNearlyEqual(A.DensityKgM3 / BaseDatum.DensityKgM3, B.DensityKgM3 / ScaledDatum.DensityKgM3, 1.0e-12));
	}
	return true;
}

#endif
