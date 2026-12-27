#if WITH_DEV_AUTOMATION_TESTS

#include "CosmThermalEnvironment.h"
#include "CosmAtmosphere.h"
#include "CosmOrbitSubsystem.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmThermalSkyTest, "CosmFoundry.Vessel.ThermalEnvironment.Background",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmThermalSkyTest::RunTest(const FString&)
{
	const FCosmAirSample Vacuum;
	const auto Space = FCosmThermalEnvironment::FromAir(Vacuum);
	TestEqual(TEXT("Deep space background"), Space.BackgroundK, 3.0);
	TestEqual(TEXT("Air alone supplies no sunlight"), Space.SolarFluxWm2, 0.0);

	FCosmAirSample Air;
	Air.TemperatureK = 288.15;
	Air.DensityKgM3 = 1.225;
	TestEqual(TEXT("Dense atmosphere fills the sky"), FCosmThermalEnvironment::FromAir(Air).BackgroundK,
		Air.TemperatureK, 1.e-9);
	Air.DensityKgM3 = 0.05;
	const auto Thin = FCosmThermalEnvironment::FromAir(Air);
	const auto Fourth = [](double K) { return FMath::Square(FMath::Square(K)); };
	TestEqual(TEXT("Half sky blends power, not temperature"), Fourth(Thin.BackgroundK),
		0.5 * (Fourth(Air.TemperatureK) + Fourth(Space.BackgroundK)), 1.e-4);

	const auto UpperAir = CosmAtmosphere::Sample(99999.0, 100000.0, 1.41229, 8434.43, 1200.0, 288.15);
	TestTrue(TEXT("Warm rarefied air one metre below the boundary"),
		UpperAir.TemperatureK > 200.0 && UpperAir.DensityKgM3 > 0.0);
	TestEqual(TEXT("Longwave radiation continuously approaches vacuum at the boundary"),
		FCosmThermalEnvironment::FromAir(UpperAir).BackgroundK, Space.BackgroundK, 1.e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmThermalSunTest, "CosmFoundry.Vessel.ThermalEnvironment.Sun",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmThermalSunTest::RunTest(const FString&)
{
	auto* Orbit = NewObject<UCosmOrbitSubsystem>(GetTransientPackage());
	const FCosmAirSample Vacuum;
	constexpr double RadiusM = 1.0e9;
	const FVector Day(-RadiusM, 0.0, 0.0);
	const auto Missing = FCosmThermalEnvironment::Sample(*Orbit, Day, FQuat::Identity, 0.0, Vacuum);
	TestTrue(TEXT("No star provides no directional heat"),
		Missing.SolarFluxWm2 == 0.0 && Missing.ToSunLocal.IsZero());

	FCosmBodySpec Star;
	Star.BodyName = TEXT("TestStar");
	Star.GM = 3.75e16;
	FCosmBodySpec Planet;
	Planet.Parent = Orbit->RegisterBody(Star);
	Planet.BodyName = TEXT("Foundry-1");
	Planet.GM = 1.e12;
	Planet.bHasSurface = true;
	Planet.SurfaceRadiusM = 2.e6;
	Planet.Elements.SemiMajorAxisM = RadiusM;
	Planet.Elements.Eccentricity = 0.0;
	Orbit->RegisterBody(Planet);

	const FQuat Attitude(FVector::UpVector, 0.5 * UE_DOUBLE_PI);
	const auto Lit = FCosmThermalEnvironment::Sample(*Orbit, Day, Attitude, 0.0, Vacuum);
	TestEqual(TEXT("Home distance follows the actual system scale"), Lit.SolarFluxWm2, 1361.0, 1.e-6);
	TestTrue(TEXT("Sun direction is in the local frame"),
		Attitude.RotateVector(Lit.ToSunLocal).Equals(FVector::ForwardVector, 1.e-9));
	const auto Near = FCosmThermalEnvironment::Sample(*Orbit, Day * 0.001, Attitude, 0.0, Vacuum);
	TestEqual(TEXT("Close stellar passes have bounded flux"), Near.SolarFluxWm2, 16.0 * Lit.SolarFluxWm2, 1.e-6);
	FCosmAirSample Air;
	Air.DensityKgM3 = 1.225;
	Air.TemperatureK = 288.15;
	const auto Surface = FCosmThermalEnvironment::Sample(*Orbit, Day, Attitude, 0.0, Air);
	TestTrue(TEXT("Air attenuates direct sunlight"),
		Surface.SolarFluxWm2 > 950.0 && Surface.SolarFluxWm2 < 1050.0);

	const FVector Behind = -2.0 * Day;
	const double HalfPeriodSec = UE_DOUBLE_PI * FMath::Sqrt(FMath::Cube(RadiusM) / Star.GM);
	const auto Dark = FCosmThermalEnvironment::Sample(*Orbit, Behind, Attitude, 0.0, Vacuum);
	const auto Later = FCosmThermalEnvironment::Sample(*Orbit, Behind, Attitude, HalfPeriodSec, Vacuum);
	TestEqual(TEXT("The planet blocks the star"), Dark.SolarFluxWm2, 0.0);
	TestEqual(TEXT("The planet moves away and twice the distance gives a quarter of the flux"),
		Later.SolarFluxWm2, Lit.SolarFluxWm2 * 0.25, 1.e-6);

	// Place a second body halfway through the shared 15% penumbra.
	Planet.BodyName = TEXT("Inner");
	Planet.Elements.SemiMajorAxisM = 0.5 * RadiusM;
	Planet.Elements.MeanAnomalyAtEpoch = FMath::Asin(0.925 * Planet.SurfaceRadiusM / Planet.Elements.SemiMajorAxisM);
	Orbit->RegisterBody(Planet);
	const auto Partial = FCosmThermalEnvironment::Sample(*Orbit, -0.75 * Day, Attitude, 0.0, Vacuum);
	TestEqual(TEXT("Partial eclipse by a second body scales irradiance"),
		Partial.SolarFluxWm2, 0.5 * Lit.SolarFluxWm2 / FMath::Square(0.75), 1.e-5);
	return true;
}

#endif
