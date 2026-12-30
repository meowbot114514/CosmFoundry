#if WITH_DEV_AUTOMATION_TESTS

#include "CosmLighting.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmPlanetTypes.h"
#include "CosmBodyRotation.h"
#include "HAL/IConsoleManager.h"
#include "CosmSun.h"
#include "Misc/AutomationTest.h"

namespace
{
	constexpr double BodyRadiusM = 2.0e6;
	const FVector TestBodyUniM(0.0, 0.0, 0.0);
	const FVector TestStarUniM(1.0e11, 0.0, 0.0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSunEclipseTest, "CosmFoundry.Lighting.SunEclipse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSunEclipseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Day side: the body is behind the ship, so the star is visible.
	TestEqual(TEXT("Day side is fully lit"),
		CosmSun::EclipseFraction(FVector(BodyRadiusM * 5.0, 0.0, 0.0), TestStarUniM, TestBodyUniM, BodyRadiusM),
		0.0, 1.e-6);

	// Night side: the body sits between the ship and the star.
	TestEqual(TEXT("Night side is fully eclipsed"),
		CosmSun::EclipseFraction(FVector(-BodyRadiusM * 5.0, 0.0, 0.0), TestStarUniM, TestBodyUniM, BodyRadiusM),
		1.0, 1.e-6);

	// Offset beyond the body radius misses the shadow cylinder.
	TestEqual(TEXT("Offset beyond the radius is lit"),
		CosmSun::EclipseFraction(FVector(-BodyRadiusM * 5.0, BodyRadiusM * 2.0, 0.0), TestStarUniM, TestBodyUniM, BodyRadiusM),
		0.0, 1.e-6);

	const CosmSun::FCosmSunState Sun = CosmSun::Evaluate(
		FVector(BodyRadiusM * 5.0, 0.0, 0.0), TestStarUniM, TestBodyUniM, BodyRadiusM);
	TestTrue(TEXT("Sun direction points from the body to the star"),
		Sun.DirectionUni.Equals(FVector(1.0, 0.0, 0.0), 1.e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLightingStateTest, "CosmFoundry.Lighting.State",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmLightingStateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	FCosmLightingInput Input;
	Input.BodyUniM = TestBodyUniM;
	Input.StarUniM = TestStarUniM;
	Input.BodyRadiusM = BodyRadiusM;
	Input.AtmosphereTopM = 1.0e5;

	// Subsolar: sun at zenith, full day, low enough to be inside the atmosphere.
	Input.ShipUniM = FVector(BodyRadiusM + 5.0e4, 0.0, 0.0);
	const FCosmLightingState Day = CosmLighting::BuildState(Input);
	TestEqual(TEXT("Subsolar elevation is 90 degrees"), Day.SunElevationRad, UE_DOUBLE_PI * 0.5, 1.e-6);
	TestEqual(TEXT("Subsolar is full day"), Day.NightFactor, 0.0, 1.e-6);
	TestTrue(TEXT("Subsolar is in the atmosphere"), Day.bInAtmosphere);

	// Antisolar: sun below the horizon, full night.
	Input.ShipUniM = FVector(-BodyRadiusM * 3.0, 0.0, 0.0);
	const FCosmLightingState Night = CosmLighting::BuildState(Input);
	TestEqual(TEXT("Antisolar is full night"), Night.NightFactor, 1.0, 1.e-6);

	// Eclipse on the night side zeroes the key light.
	TestEqual(TEXT("Eclipse removes the key light"), Night.SunIntensityScale, 0.0, 1.e-6);

	// High orbit is outside the atmosphere.
	Input.ShipUniM = FVector(BodyRadiusM * 10.0, 0.0, 0.0);
	TestFalse(TEXT("High orbit is outside the atmosphere"), CosmLighting::BuildState(Input).bInAtmosphere);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLightingFollowsOrbitTest, "CosmFoundry.Lighting.SunFollowsOrbit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmLightingFollowsOrbitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	FCosmLightingInput Input;
	Input.BodyUniM = TestBodyUniM;
	Input.StarUniM = TestStarUniM;
	Input.BodyRadiusM = BodyRadiusM;
	Input.AtmosphereTopM = 1.0e5;

	// The observer orbits the body in the equatorial plane; the star stays on +X.
	// Day, terminator and night must line up with the observer's longitude.
	const int32 Samples = 8;
	for (int32 Index = 0; Index < Samples; ++Index)
	{
		const double Theta = 2.0 * UE_DOUBLE_PI * Index / Samples;
		Input.ShipUniM = FVector(
			FMath::Cos(Theta), FMath::Sin(Theta), 0.0) * (BodyRadiusM + 2.0e5);
		const FCosmLightingState State = CosmLighting::BuildState(Input);
		// Direction is observer -> star (not body -> star), so the expected
		// elevation uses the same finite-distance vector.
		const FVector Up = (Input.ShipUniM - Input.BodyUniM).GetSafeNormal();
		const FVector ToStar = (Input.StarUniM - Input.ShipUniM).GetSafeNormal();
		const double ExpectedElevation = FMath::Asin(FMath::Clamp(FVector::DotProduct(Up, ToStar), -1.0, 1.0));
		TestEqual(*FString::Printf(TEXT("Sample %d elevation follows longitude"), Index),
			State.SunElevationRad, ExpectedElevation, 1.e-6);
		if (Index == 0)
		{
			TestEqual(TEXT("Subsolar sample is day"), State.NightFactor, 0.0, 1.e-6);
		}
		else if (Index == Samples / 2)
		{
			TestEqual(TEXT("Antisolar sample is night"), State.NightFactor, 1.0, 1.e-6);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLightingContinuityTest, "CosmFoundry.Lighting.SceneContinuity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmLightingContinuityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	FCosmLightingInput Input;
	Input.BodyUniM = TestBodyUniM;
	Input.StarUniM = TestStarUniM;
	Input.BodyRadiusM = BodyRadiusM;
	Input.AtmosphereTopM = 1.0e5;

	// A full orbit in 240 steps must move the night factor smoothly: no step
	// may jump more than 5 degrees of sun elevation.
	const int32 Samples = 240;
	double PreviousElevation = 0.0;
	for (int32 Index = 0; Index <= Samples; ++Index)
	{
		const double Theta = 2.0 * UE_DOUBLE_PI * Index / Samples;
		Input.ShipUniM = FVector(
			FMath::Cos(Theta), FMath::Sin(Theta), 0.0) * (BodyRadiusM + 2.0e5);
		const FCosmLightingState State = CosmLighting::BuildState(Input);
		if (Index > 0)
		{
			const double StepDeg = FMath::RadiansToDegrees(
				FMath::Abs(State.SunElevationRad - PreviousElevation));
			if (!TestTrue(*FString::Printf(TEXT("Step %d is continuous (%.2f deg)"), Index, StepDeg),
				StepDeg < 5.0))
			{
				break;
			}
		}
		PreviousElevation = State.SunElevationRad;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSunStarSoiTest, "CosmFoundry.Lighting.SunDirectionAtStarSOI",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSunStarSoiTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Inside the star's own SOI the centre body is the star itself; the
	// direction must come from the observer, not from a zero body->star vector.
	const FVector Star(0.0, 0.0, 0.0);
	const FVector Ship(0.0, 1.0e9, 0.0);
	const CosmSun::FCosmSunState Sun = CosmSun::Evaluate(Ship, Star, Star, 6.96e8);
	TestTrue(TEXT("Direction points from the observer to the star"),
		Sun.DirectionUni.Equals(FVector(0.0, -1.0, 0.0), 1.e-9));
	TestEqual(TEXT("The star does not occlude itself"), Sun.EclipseFraction, 0.0, 1.e-12);

	// Two positions in the same star SOI must produce distinct, finite
	// directions (the old body-relative form degenerated to +X for both).
	const CosmSun::FCosmSunState OffAxis = CosmSun::Evaluate(
		FVector(3.0e8, 4.0e8, 0.0), Star, Star, 6.96e8);
	TestTrue(TEXT("Off-axis direction is finite and unit length"),
		FMath::IsFinite(OffAxis.DirectionUni.X) && FMath::IsNearlyEqual(OffAxis.DirectionUni.Size(), 1.0, 1.e-9));
	TestTrue(TEXT("Off-axis direction differs from the degenerate fallback"),
		!OffAxis.DirectionUni.Equals(FVector(1.0, 0.0, 0.0), 1.e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSunMultiOccluderTest, "CosmFoundry.Lighting.MultiBodyOcclusion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSunMultiOccluderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const FVector Ship(0.0, 0.0, 0.0);
	const FVector Star(1.0e9, 0.0, 0.0);
	const FVector Satellite(5.0e8, 0.0, 0.0);
	const FVector Planet(0.0, 1.0e9, 0.0);

	// The satellite sits between the ship and the star while the current SOI
	// planet is far off-axis. A renderer that only tests the SOI body would
	// report full sunlight; the shared aggregator must not.
	TArray<CosmSun::FCosmSunOccluder> Occluders;
	Occluders.Add({Planet, 2.0e6});
	Occluders.Add({Satellite, 1.0e6});
	TestEqual(TEXT("Satellite eclipses even though the planet does not"),
		CosmSun::SunVisibility(Ship, Star, Occluders), 0.0, 1.0e-6);

	// Order and extra clear bodies do not change the result.
	TArray<CosmSun::FCosmSunOccluder> Reordered;
	Reordered.Add({Satellite, 1.0e6});
	Reordered.Add({Planet, 2.0e6});
	Reordered.Add({FVector(0.0, -1.0e9, 0.0), 5.0e5});
	TestEqual(TEXT("Aggregation is order independent"),
		CosmSun::SunVisibility(Ship, Star, Reordered), 0.0, 1.0e-6);
	TestEqual(TEXT("Single-body fraction matches the aggregate"),
		CosmSun::MaxEclipseFraction(Ship, Star, Reordered),
		CosmSun::EclipseFraction(Ship, Star, Satellite, 1.0e6), 1.0e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSurfaceLightDirectionTest, "CosmFoundry.Lighting.SurfaceLightDirection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSurfaceLightDirectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// The whole vector flips, not just the vertical component.
	TestTrue(TEXT("Sun in the east lights from the east"),
		CosmLighting::SurfaceLightDirection(FVector(1.0, 0.0, 0.0)).Equals(FVector(-1.0, 0.0, 0.0), 1.e-9));
	TestTrue(TEXT("Sun in the west lights from the west"),
		CosmLighting::SurfaceLightDirection(FVector(-1.0, 0.0, 0.0)).Equals(FVector(1.0, 0.0, 0.0), 1.e-9));
	TestTrue(TEXT("Zenith sun travels straight down"),
		CosmLighting::SurfaceLightDirection(FVector(0.0, 0.0, 1.0)).Equals(FVector(0.0, 0.0, -1.0), 1.e-9));

	const FVector Oblique(0.866, 0.0, 0.5);
	const FVector Light = CosmLighting::SurfaceLightDirection(Oblique);
	TestTrue(TEXT("Oblique sun flips both components"),
		Light.Equals(FVector(-0.866, 0.0, -0.5), 1.e-3));
	TestTrue(TEXT("Degenerate zero direction stays finite"),
		CosmLighting::SurfaceLightDirection(FVector::ZeroVector).Equals(FVector(0.0, 0.0, -1.0), 1.e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAtmosphereLookTest, "CosmFoundry.Lighting.AtmosphereLook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAtmosphereLookTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Airless bodies never use a ground-regime exposure or sky light.
	FCosmAtmosphereLookInput AirlessInput;
	AirlessInput.bHasAtmosphere = false;
	const FCosmAtmosphereLook Airless = CosmLighting::BuildAtmosphereLook(AirlessInput);
	TestFalse(TEXT("Airless look has no atmosphere"), Airless.bHasAtmosphere);
	TestEqual(TEXT("Airless H clamps to 1"), Airless.H, 1.0, 1.0e-6);
	TestEqual(TEXT("Airless sky light base is minimal"), Airless.SkyLightBaseIntensity, 0.01f, 1.0e-5f);
	TestEqual(TEXT("Airless exposure uses the orbit target"), Airless.ExposureBias, -0.95f, 1.0e-4f);
	TestTrue(TEXT("Airless Equals is reflexive"), Airless.Equals(Airless));

	FCosmAtmosphereLookInput Input;
	Input.bHasAtmosphere = true;
	Input.AtmosphereTopM = 100000.0;
	Input.bHasOcean = true;
	Input.OceanColor = FLinearColor(0.04f, 0.19f, 0.41f, 1.0f);
	Input.bHasBiomeTint = true;
	Input.BiomeTint = FLinearColor(0.2f, 0.5f, 0.2f, 1.0f);
	Input.SunElevationSin = 1.0;
	Input.AltitudeM = 0.0;
	const FCosmAtmosphereLook Ground = CosmLighting::BuildAtmosphereLook(Input);
	Input.AltitudeM = 100000.0;
	const FCosmAtmosphereLook Orbit = CosmLighting::BuildAtmosphereLook(Input);

	TestTrue(TEXT("Ground and orbit looks expose H"), Ground.H == 0.0 && Orbit.H == 1.0);
	TestTrue(TEXT("Ground column is denser than the orbital view column so the shell stays visible from space"),
		Ground.RayleighScatteringScale > Orbit.RayleighScatteringScale);
	TestTrue(TEXT("Sky light base is brightest on the ground"),
		Ground.SkyLightBaseIntensity > Orbit.SkyLightBaseIntensity + 0.1f);
	TestTrue(TEXT("Exposure is darker on the ground than in orbit"),
		Ground.ExposureBias < Orbit.ExposureBias - 1.0f);
	TestTrue(TEXT("Bloom and saturation follow the altitude regimes"),
		Ground.BloomIntensity > Orbit.BloomIntensity
		&& Ground.ColorSaturation > Orbit.ColorSaturation);
	TestTrue(TEXT("Ground and orbit looks differ"), !Ground.Equals(Orbit));
	TestTrue(TEXT("Different regimes also differ in their atmosphere fields"),
		!Ground.AtmosphereEquals(Orbit));
	TestTrue(TEXT("Rebuilding the same input is equal"),
		Orbit.Equals(CosmLighting::BuildAtmosphereLook(Input)));

	const FLinearColor ExpectedAlbedo = FMath::Lerp(Input.OceanColor, Input.BiomeTint, 0.45f) * 0.72f;
	TestTrue(TEXT("Ground albedo blends ocean and last biome"),
		FMath::IsNearlyEqual(Ground.GroundAlbedo.R, ExpectedAlbedo.R, 1.0e-5f)
		&& FMath::IsNearlyEqual(Ground.GroundAlbedo.G, ExpectedAlbedo.G, 1.0e-5f)
		&& FMath::IsNearlyEqual(Ground.GroundAlbedo.B, ExpectedAlbedo.B, 1.0e-5f));

	// Continuous sweep through the atmosphere: no NaN and no regime jumps.
	double PrevBias = 0.0;
	float PrevSky = 0.0f;
	float PrevRayleigh = 0.0f;
	for (int32 Step = 0; Step <= 64; ++Step)
	{
		Input.AltitudeM = 100000.0 * Step / 64.0;
		const FCosmAtmosphereLook Look = CosmLighting::BuildAtmosphereLook(Input);
		TestTrue(TEXT("Look values stay finite"), FMath::IsFinite(Look.ExposureBias)
			&& FMath::IsFinite(Look.SkyLightBaseIntensity)
			&& FMath::IsFinite(Look.RayleighScatteringScale));
		if (Step > 0)
		{
			TestTrue(TEXT("Exposure curve has no step discontinuity"),
				FMath::Abs(Look.ExposureBias - PrevBias) < 0.25);
			TestTrue(TEXT("Sky base intensity is continuous"),
				FMath::Abs(Look.SkyLightBaseIntensity - PrevSky) < 0.02f);
			TestTrue(TEXT("Rayleigh scale is continuous"),
				FMath::Abs(Look.RayleighScatteringScale - PrevRayleigh) < 0.02f);
		}
		PrevBias = Look.ExposureBias;
		PrevSky = Look.SkyLightBaseIntensity;
		PrevRayleigh = Look.RayleighScatteringScale;
	}

	// Night bias only applies in the lower atmosphere, not in space.
	FCosmAtmosphereLookInput NightInput = Input;
	NightInput.AltitudeM = 1000.0;
	NightInput.SunElevationSin = -1.0;
	const FCosmAtmosphereLook NightGround = CosmLighting::BuildAtmosphereLook(NightInput);
	TestTrue(TEXT("Night side darkens ground exposure by up to two stops"),
		NightGround.ExposureBias < Ground.ExposureBias - 1.8f);
	NightInput.AltitudeM = 250000.0;
	const FCosmAtmosphereLook NightSpace = CosmLighting::BuildAtmosphereLook(NightInput);
	TestTrue(TEXT("Night bias is disabled high above the atmosphere"),
		FMath::IsNearlyEqual(NightSpace.ExposureBias, -0.95f, 1.0e-4f));

	// Shared twilight / atmosphere visibility helpers.
	TestEqual(TEXT("Subsolar gives zero night factor"),
		CosmLighting::NightFactorFromSunElevationSin(1.0), 0.0, 1.0e-9);
	TestEqual(TEXT("Antisolar gives full night factor"),
		CosmLighting::NightFactorFromSunElevationSin(-1.0), 1.0, 1.0e-9);
	const double TerminatorNight = CosmLighting::NightFactorFromSunElevationSin(0.0);
	TestTrue(TEXT("Terminator sits between day and night"),
		TerminatorNight > 0.0 && TerminatorNight < 0.5);
	TestEqual(TEXT("Atmosphere visibility is zero below the shell"),
		CosmLighting::AtmosphereSpaceVisibility(0.0, 100000.0), 0.0, 1.0e-9);
	TestEqual(TEXT("Atmosphere visibility is clear in space"),
		CosmLighting::AtmosphereSpaceVisibility(200000.0, 100000.0), 1.0, 1.0e-9);
	TestTrue(TEXT("Atmosphere visibility transitions through the limb"),
		FMath::IsNearlyEqual(CosmLighting::AtmosphereSpaceVisibility(140000.0, 100000.0), 0.5, 1.0e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmEffectiveRotationTest, "CosmFoundry.Planetary.EffectiveRotation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmEffectiveRotationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UPlanetDefinition* Definition = NewObject<UPlanetDefinition>();
	Definition->RotationPeriodSec = 86400.0;
	Definition->AxialTiltDeg = 23.4;
	const double QuarterTurnSec = 21600.0;
	const FQuat Theoretical = FCosmBodyRotation::Evaluate(86400.0, 23.4, QuarterTurnSec);

	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.PlanetRotation"));
	if (!TestNotNull(TEXT("cosm.PlanetRotation exists"), CVar))
	{
		return true;
	}
	const int32 Previous = CVar->GetInt();

	// 0 -> 1 -> 0: the applied pose must return to the base identity, so a
	// runtime switch cannot leave the last frame's spin behind.
	CVar->Set(0, ECVF_SetByGameSetting);
	TestTrue(TEXT("Disabled rotation is identity"),
		UCosmPlanetSceneSubsystem::GetEffectiveRotation(*Definition, QuarterTurnSec).Equals(FQuat::Identity));

	CVar->Set(1, ECVF_SetByGameSetting);
	TestTrue(TEXT("Enabled rotation matches the theoretical pose"),
		UCosmPlanetSceneSubsystem::GetEffectiveRotation(*Definition, QuarterTurnSec).Equals(Theoretical, 1.e-9));

	CVar->Set(0, ECVF_SetByGameSetting);
	TestTrue(TEXT("Switching back restores identity"),
		UCosmPlanetSceneSubsystem::GetEffectiveRotation(*Definition, QuarterTurnSec).Equals(FQuat::Identity));

	CVar->Set(Previous, ECVF_SetByGameSetting);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmlightingRotationCycleTest, "CosmFoundry.Lighting.RotationCycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmlightingRotationCycleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A body-fixed point on the equator that faces the star at epoch zero. The
	// body spins, the star does not move, so the point has to walk through noon,
	// sunset, midnight and sunrise once per rotation period. This is the piece
	// the other lighting tests never covered: they check one instant, not a cycle.
	constexpr double PeriodSec = 86400.0;
	constexpr double RadiusM = 2.0e6;
	const FVector BodyUniM(0.0, 0.0, 0.0);
	const FVector StarUniM(1.0e11, 0.0, 0.0);
	const FVector BodyFixedPoint(1.0, 0.0, 0.0);

	auto EvaluateAt = [&](double UniverseTimeSec, double TiltDeg, double& OutElevation, double& OutNight)
	{
		const FQuat Spin = FCosmBodyRotation::Evaluate(PeriodSec, TiltDeg, UniverseTimeSec);
		FCosmLightingInput Input;
		Input.ShipUniM = BodyUniM + Spin.RotateVector(BodyFixedPoint) * RadiusM;
		Input.StarUniM = StarUniM;
		Input.BodyUniM = BodyUniM;
		Input.BodyRadiusM = RadiusM;
		const FCosmLightingState State = CosmLighting::BuildState(Input);
		OutElevation = State.SunElevationRad;
		OutNight = State.NightFactor;
	};

	double NoonElevation = 0.0, NoonNight = 1.0;
	double DuskElevation = 0.0, DuskNight = 1.0;
	double MidnightElevation = 0.0, MidnightNight = 0.0;
	double DawnElevation = 0.0, DawnNight = 1.0;
	double NextNoonElevation = 0.0, NextNoonNight = 1.0;
	EvaluateAt(0.0, 0.0, NoonElevation, NoonNight);
	EvaluateAt(0.25 * PeriodSec, 0.0, DuskElevation, DuskNight);
	EvaluateAt(0.5 * PeriodSec, 0.0, MidnightElevation, MidnightNight);
	EvaluateAt(0.75 * PeriodSec, 0.0, DawnElevation, DawnNight);
	EvaluateAt(PeriodSec, 0.0, NextNoonElevation, NextNoonNight);

	AddInfo(FString::Printf(TEXT("cycle elev noon=%.3f dusk=%.3f mid=%.3f dawn=%.3f next=%.3f rad"),
		NoonElevation, DuskElevation, MidnightElevation, DawnElevation, NextNoonElevation));

	TestTrue(TEXT("The subsolar point stands in full daylight"), NoonElevation > 1.5 && NoonNight < 0.01);
	TestTrue(TEXT("The antipode stands in full night"), MidnightElevation < -1.5 && MidnightNight > 0.99);
	TestTrue(TEXT("A quarter period puts the point on the terminator"),
		FMath::Abs(DuskElevation) < 0.05
		&& DuskNight > NoonNight && DuskNight < MidnightNight && DuskNight < 0.5);
	TestTrue(TEXT("Three quarters is the other terminator"), FMath::Abs(DawnElevation) < 0.05);
	TestTrue(TEXT("A full period returns the point to noon"),
		FMath::IsNearlyEqual(NextNoonElevation, NoonElevation, 1.e-6)
		&& FMath::IsNearlyEqual(NextNoonNight, NoonNight, 1.e-6));
	TestTrue(TEXT("The cycle is monotonic through dusk"), DuskElevation < NoonElevation
		&& MidnightElevation < DuskElevation && DawnElevation > MidnightElevation);

	// The tilt leans the pole, and lighting has to see that: the tilted pole must
	// sit exactly AxialTiltDeg away from the untilted one. (An equator point on the
	// tilt axis keeps its noon elevation, which is why this checks the pole.)
	const FVector TiltedPole = FCosmBodyRotation::Evaluate(PeriodSec, 23.4, 0.0).RotateVector(FVector::UpVector);
	const FVector FlatPole = FCosmBodyRotation::Evaluate(PeriodSec, 0.0, 0.0).RotateVector(FVector::UpVector);
	const double PoleAngleDeg = FMath::RadiansToDegrees(FMath::Acos(
		FMath::Clamp(TiltedPole | FlatPole, -1.0, 1.0)));
	TestTrue(FString::Printf(TEXT("Axial tilt leans the pole by the tilt (%.2f deg)"), PoleAngleDeg),
		FMath::IsNearlyEqual(PoleAngleDeg, 23.4, 0.01));

	// The cycle belongs to the body, not to the starting epoch: sampling one period
	// later must reproduce the same elevation, and a half period offset must differ.
	double OffsetNoon = 0.0, OffsetNight = 1.0;
	EvaluateAt(7.0 * PeriodSec + 0.125 * PeriodSec, 0.0, OffsetNoon, OffsetNight);
	double SamePhase = 0.0, SamePhaseNight = 1.0;
	EvaluateAt(7.0 * PeriodSec + 0.125 * PeriodSec + PeriodSec, 0.0, SamePhase, SamePhaseNight);
	TestTrue(TEXT("The phase repeats every rotation period"),
		FMath::IsNearlyEqual(OffsetNoon, SamePhase, 1.e-6));
	return true;
}
#endif