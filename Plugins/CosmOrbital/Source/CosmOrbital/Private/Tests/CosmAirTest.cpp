#if WITH_DEV_AUTOMATION_TESTS
#include "CosmOrbitalTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAtmosphericLayersTest, "CosmFoundry.Orbital.AtmosphericLayers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAtmosphericLayersTest::RunTest(const FString&)
{
	FCosmBodyInfo Home;
	Home.AtmosphereTopM = 100000.0;
	Home.AtmosphereScaleHeightM = 9000.0;
	Home.AtmosphereDensityKgM3 = 1.0;
	Home.SeaLevelM = 1200.0;
	Home.SeaTemperatureK = 295.15;
	const FCosmAirSample Sea = Home.SampleAir(1200.0);
	TestEqual(TEXT("Datum preserved"), Home.SampleAir(0.0).DensityKgM3, 1.0, 1.e-8);
	TestEqual(TEXT("Physical ocean density"), Sea.DensityKgM3, FMath::Exp(-1200.0 / 9000.0), 1.e-8);
	const double EarthTropLapsePerMeter = 0.0065 * (287.05 * 288.15 / 9.80665) / 288.15;
	const double TroposphericLapse = EarthTropLapsePerMeter * (295.15 / 9000.0);
	TestTrue(TEXT("Near-surface climate lapse scales with T0/H"),
		FMath::IsNearlyEqual(Home.SampleAir(2200.0).TemperatureK, 295.15 - TroposphericLapse * 1000.0, 1.0e-6));
	TestTrue(TEXT("Mach follows temperature"), Sea.SoundSpeedMps > 340.0 && Home.SampleAir(12000).SoundSpeedMps < 310.0);
	FCosmAirSample Previous = Home.SampleAir(0);
	for (int32 H = 100; H < 100000; H += 100)
	{
		const auto Air = Home.SampleAir(H);
		if (!(Air.PressurePa < Previous.PressurePa && Air.DensityKgM3 < Previous.DensityKgM3
			&& Air.DensityKgM3 > 0.0 && FMath::IsNearlyEqual(Air.PressurePa, 287.05 * Air.DensityKgM3 * Air.TemperatureK, 1.e-6)))
		{
			AddError(FString::Printf(TEXT("Pressure or density discontinuity at %d m"), H));
			return false;
		}
		Previous = Air;
	}
	for (const double BoundaryM : {1200., 12450., 21000., 50700., 77700., 95000., 100000.})
	{
		const auto Low = Home.SampleAir(BoundaryM - 0.001);
		const auto High = Home.SampleAir(BoundaryM + 0.001);
		TestTrue(TEXT("No finite force step"), FMath::Abs(Low.PressurePa - High.PressurePa) < 0.03
			&& FMath::Abs(Low.DensityKgM3 - High.DensityKgM3) < 1.e-6);
	}
	Home.SeaTemperatureK = 243.15;
	Home.AtmosphereTopM = 60000.0;
	TestTrue(TEXT("Cold body has slower sound and lower top"),
		Home.SampleAir(1200).SoundSpeedMps < Sea.SoundSpeedMps && Home.SampleAir(60000).PressurePa == 0.0);
	Home.AtmosphereTopM = 0.0;
	const auto Vacuum = Home.SampleAir(-10.0);
	TestTrue(TEXT("Airless below datum too"), Vacuum.DensityKgM3 == 0.0
		&& Vacuum.SoundSpeedMps == 0.0 && Vacuum.PressurePa == 0.0);
	return true;
}
#endif
