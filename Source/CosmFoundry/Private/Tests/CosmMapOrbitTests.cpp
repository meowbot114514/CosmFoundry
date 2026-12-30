#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmKepler.h"
#include "CosmMapOrbitMath.h"
#include "CosmMapOrbitCache.h"
#include "CosmTelemetry.h"

namespace
{
	FOrbitalElements ElementsFromState(
		const FVector& Pos, const FVector& Vel, double GM, double Epoch)
	{
		FOrbitalElements Elements;
		CosmKepler::StateToElements(Pos, Vel, GM, Epoch, Elements);
		return Elements;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMapOrbitCacheTest, "CosmFoundry.Map.OrbitCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmMapOrbitCacheTest::RunTest(const FString&)
{
	FCosmMapOrbitCache Cache;
	FOrbitalElements Ship;
	Ship.SemiMajorAxisM = 7.e6;
	Ship.Eccentricity = 0.;
	constexpr double GM = 3.986e14;
	auto* Path = Cache.Ellipse(Ship, 64);
	if (!TestNotNull(TEXT("Bound ellipse can be cached"), Path)) { return false; }
	auto Shifted = Ship;
	Shifted.EpochTimeSec = 42;
	Shifted.MeanAnomalyAtEpoch = .75;
	TestTrue(TEXT("A phase change does not change an outline"), Cache.Ellipse(Shifted, 64) == Path);
	int32 Calls = 0;
	auto Pixel = [&](FVector P, FVector2D& Out)
	{
		++Calls;
		Out = FVector2D(P.X, P.Y);
		return true;
	};
	const FIntRect View(0, 0, 800, 600);
	const FVector Center(400, 300, 0);
	Cache.Project(*Path, Center, 1.e-5, View, FMatrix::Identity, false, Pixel);
	Cache.Project(*Path, Center, 1.e-5, View, FMatrix::Identity, false, Pixel);
	TestEqual(TEXT("Repeated hover projects only once"), Calls, 65);
	TestEqual(TEXT("Block bounds retain the crossing segment"), Path->NearestChord(
		(Path->Pixels[15]+Path->Pixels[16])*.5, 1.), 15);
	TestEqual(TEXT("No chord for a mouse far from the outline"), Path->NearestChord(FVector2D(0,0), 10.), INDEX_NONE);
	Cache.Project(*Path, Center + FVector(5,0,0), 1.e-5, View, FMatrix::Identity, false, Pixel);
	TestEqual(TEXT("Moving the reference body invalidates projected points"), Calls, 130);
	FMatrix Changed = FMatrix::Identity;
	Changed.M[0][0] = 2;
	Cache.Project(*Path, Center + FVector(5,0,0), 1.e-5, View, Changed, false, Pixel);
	TestEqual(TEXT("Changing the camera invalidates projected points"), Calls, 195);
	TestFalse(TEXT("Excessive geometry is rejected"), Cache.Ellipse(Ship, FCosmMapOrbitCache::MaxSegments + 1) != nullptr);

	// Two circular trajectories have an interior conjunction at t=500 s.
	auto Target = Ship;
	Target.SemiMajorAxisM = 9.e6;
	auto Rate = [](double Radius) { return FMath::Sqrt(3.986e14/(Radius*Radius*Radius)); };
	Target.MeanAnomalyAtEpoch = 500.*(Rate(Ship.SemiMajorAxisM) - Rate(Target.SemiMajorAxisM));
	CosmMapOrbit::FClosestApproach CA;
	TestTrue(TEXT("Initial search succeeds"), Cache.ClosestApproach(Ship,Target,GM,0.,1000.,128,CA));
	TestTrue(TEXT("Conjunction occurs inside the window"), FMath::IsNearlyEqual(CA.TimeSec, 500., .01));
	TestTrue(TEXT("Slow advance retains interior conjunction"), Cache.ClosestApproach(Ship,Target,GM,.01,1000.,128,CA));
	TestEqual(TEXT("Sliding window accepts a proven safe suffix"), Cache.ForecastHits(), 1);
	CosmMapOrbit::FClosestApproach Direct;
	TestTrue(TEXT("Fresh solve agrees with rolling forecast"),
		CosmMapOrbit::ClosestApproach(Ship,Target,GM,.01,1000.,128,Direct)
		&& FMath::IsNearlyEqual(Direct.DistanceM, CA.DistanceM, .001)
		&& FMath::IsNearlyEqual(Direct.TimeSec, CA.TimeSec, .01));
	TestTrue(TEXT("Warp past conjunction does not reuse past events"),
		Cache.ClosestApproach(Ship,Target,GM,600.,1000.,128,CA) && CA.TimeSec >= 600.);
	TestTrue(TEXT("Changing the phase invalidates the forecast"),
		Cache.ClosestApproach(Shifted,Target,GM,600.,1000.,128,CA) && Cache.ForecastHits() == 1);
	CosmMapOrbit::FEncounter Flyby;
	TestFalse(TEXT("Disjoint radial bands reject encounter"),
		Cache.EncounterWithBody(Ship,Target,GM,0.,1000.,1.e10,1.e4,1.e5,128,Flyby));
	TestEqual(TEXT("No encounter sweep was needed"), Cache.RejectedPairs(), 1);
	for (int32 I=0; I<FCosmMapOrbitCache::MaxOutlines+3; ++I)
	{
		Ship.InclinationDeg = I;
		Cache.Ellipse(Ship, 32);
		Cache.ClosestApproach(Ship,Target,GM,0.,1000.,16,CA);
	}
	TestEqual(TEXT("Geometry count is bounded while editing"), Cache.NumOutlines(), FCosmMapOrbitCache::MaxOutlines);
	TestEqual(TEXT("Prediction count is bounded while editing"), Cache.NumForecasts(), FCosmMapOrbitCache::MaxForecasts);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmMapOrbitMathTest,
	"CosmFoundry.Map.OrbitMath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmMapOrbitMathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Apsides agree with the orbit plane rotation and produce radial markers.
	FOrbitalElements Elliptic;
	Elliptic.SemiMajorAxisM = 10.0e6;
	Elliptic.Eccentricity = 0.25;
	Elliptic.InclinationDeg = 30.0;
	Elliptic.AscendingNodeDeg = 40.0;
	Elliptic.ArgPeriapsisDeg = 55.0;
	const CosmMapOrbit::FApsides Aps = CosmMapOrbit::DescribeApsides(Elliptic, 5.0e6);
	TestTrue(TEXT("Bound orbit exposes periapsis and apoapsis"), Aps.bValid);
	TestEqual(TEXT("Periapsis radius is a(1-e)"), Aps.PeriapsisRadiusM, 7.5e6, 1.0e-3);
	TestEqual(TEXT("Apoapsis radius is a(1+e)"), Aps.ApoapsisRadiusM, 12.5e6, 1.0e-3);
	TestEqual(TEXT("Periapsis altitude subtracts the surface"), Aps.PeriapsisAltM, 2.5e6, 1.0e-3);
	TestEqual(TEXT("Apoapsis altitude subtracts the surface"), Aps.ApoapsisAltM, 7.5e6, 1.0e-3);
	TArray<FVector> Outline;
	Outline.SetNum(65);
	TestTrue(TEXT("Ellipse outline samples"), CosmKepler::SampleEllipseOutline(Elliptic, Outline));
	TestTrue(TEXT("Periapsis marker direction matches the sampled periapsis"),
		Aps.PeriapsisDir.Equals(Outline[0].GetSafeNormal(), 1.0e-5));
	TestTrue(TEXT("Apoapsis marker points opposite periapsis"),
		Aps.ApoapsisDir.Equals(-Aps.PeriapsisDir, 1.0e-9));

	FOrbitalElements Hyperbolic = ElementsFromState(
		FVector(8.0e6, 0.0, 0.0),
		FVector(0.0, FMath::Sqrt(2.0 * 3.986e14 / 8.0e6) * 1.15, 0.0),
		3.986e14, 0.0);
	TestTrue(TEXT("Escape state converts to a hyperbolic conic"),
		Hyperbolic.SemiMajorAxisM < 0.0 && Hyperbolic.Eccentricity > 1.0);
	const CosmMapOrbit::FApsides HyperAps = CosmMapOrbit::DescribeApsides(Hyperbolic, 6.371e6);
	TestTrue(TEXT("Hyperbola has a periapsis but no apoapsis"), HyperAps.bValid && HyperAps.ApoapsisRadiusM == 0.0);
	TestTrue(TEXT("Hyperbolic periapsis lies near the starting radius"),
		FMath::IsNearlyEqual(HyperAps.PeriapsisRadiusM, 8.0e6, 1.0e3));

	// Zoom-aware tessellation: more segments close up, always clamped.
	const int32 FarSeg = CosmMapOrbit::OrbitSegments(8.2e6, 0.01, 3.0e7, 1080.0, 75.0, 1.0e-5);
	const int32 MidSeg = CosmMapOrbit::OrbitSegments(8.2e6, 0.01, 8.0e5, 1080.0, 75.0, 1.0e-5);
	const int32 NearSeg = CosmMapOrbit::OrbitSegments(8.2e6, 0.01, 2.0e4, 1080.0, 75.0, 1.0e-5);
	TestTrue(TEXT("Closer map zoom increases orbit segments"), NearSeg > MidSeg && MidSeg > FarSeg);
	TestTrue(TEXT("Orbit segments respect the configured clamps"),
		FarSeg >= 48 && NearSeg <= 512);
	TestEqual(TEXT("Extreme far zoom clamps to the minimum"),
		CosmMapOrbit::OrbitSegments(8.2e6, 0.0, 1.0e18, 1080.0, 75.0, 1.0e-5, 48, 512), 48);
	TestEqual(TEXT("Extreme near zoom clamps to the maximum"),
		CosmMapOrbit::OrbitSegments(8.2e6, 0.0, 1.0, 1080.0, 75.0, 1.0e-5, 48, 512), 512);
	const int32 HyperFar = CosmMapOrbit::HyperbolaSegments(1.5, 7.0e6, 5.0e7, 4.0e7, 1080.0, 75.0, 1.0e-5);
	const int32 HyperNear = CosmMapOrbit::HyperbolaSegments(1.5, 7.0e6, 5.0e7, 4.0e4, 1080.0, 75.0, 1.0e-5);
	TestTrue(TEXT("Hyperbola tessellation follows zoom"), HyperNear > HyperFar);
	const int32 ShortArc = CosmMapOrbit::ArcSegments(0.4, 1.0e7, 8.0e5, 1080.0, 75.0, 1.0e-5);
	const int32 LongArc = CosmMapOrbit::ArcSegments(3.0, 1.0e7, 8.0e5, 1080.0, 75.0, 1.0e-5);
	const int32 TightArc = CosmMapOrbit::ArcSegments(3.0, 1.0e7, 8.0e4, 1080.0, 75.0, 1.0e-5);
	TestTrue(TEXT("Longer arcs get more segments than short arcs"), LongArc > ShortArc);
	TestTrue(TEXT("Zoomed-in long arcs get more segments"), TightArc > LongArc);

	// Escape exit state lands exactly on the requested radius, outbound.
	CosmMapOrbit::FEscapeExitState Exit;
	const double MoonGM = 4.9028e12;
	const double MoonSoi = 6.6e7;
	const FVector HyperPos(2.0e6, 0.0, 0.0);
	const FVector HyperVel(0.0, FMath::Sqrt(2.0 * MoonGM / 2.0e6 + 600.0 * 600.0), 0.0);
	const FOrbitalElements EscapeOrbit = ElementsFromState(HyperPos, HyperVel, MoonGM, 1000.0);
	TestTrue(TEXT("Escape reachability computed"),
		CosmMapOrbit::EscapeToRadius(EscapeOrbit, MoonGM, MoonSoi, 1000.0, Exit) && Exit.bValid);
	TestTrue(TEXT("Exit time is in the future"), Exit.ExitTimeSec > 1000.0);
	TestEqual(TEXT("Exit radius equals the SOI radius"), Exit.RelPosM.Size(), MoonSoi, 1.0);
	TestTrue(TEXT("Exit radial velocity is outward"),
		FVector::DotProduct(Exit.RelPosM, Exit.RelVelMps) > 0.0);
	const double ExitEnergy = 0.5 * Exit.RelVelMps.SizeSquared() - MoonGM / Exit.RelPosM.Size();
	TestEqual(TEXT("Exit state preserves hyperbolic excess energy (v_inf = 600 m/s)"),
		ExitEnergy, 0.5 * 600.0 * 600.0, 1.0);
	CosmMapOrbit::FEscapeExitState BoundExit;
	TestFalse(TEXT("Bound orbit has no escape exit"),
		CosmMapOrbit::EscapeToRadius(Elliptic, 3.986e14, 1.0e8, 0.0, BoundExit));

	// A moon escape converts into a concrete bound planet orbit.
	const double MapOrbitPlanetGM = 3.986e14;
	const double PostEscapeOrbitRadiusM = 1.0e8;
	const FVector MoonPlanetPos(PostEscapeOrbitRadiusM, 0.0, 0.0);
	const FVector MoonPlanetVel(0.0, FMath::Sqrt(MapOrbitPlanetGM / PostEscapeOrbitRadiusM), 0.0);
	const FVector NewPlanetPos = MoonPlanetPos + Exit.RelPosM;
	const FVector NewPlanetVel = MoonPlanetVel + Exit.RelVelMps;
	const FOrbitalElements PostEscape = ElementsFromState(NewPlanetPos, NewPlanetVel, MapOrbitPlanetGM, Exit.ExitTimeSec);
	TestTrue(TEXT("Post-escape conic around the parent planet is concrete and bound"),
		PostEscape.SemiMajorAxisM > 0.0 && PostEscape.Eccentricity < 1.0);

	// Closest approach between two conics around a common central body.
	FOrbitalElements TargetCircular;
	TargetCircular.SemiMajorAxisM = 8.0e6;
	TargetCircular.Eccentricity = 0.0;
	TargetCircular.EpochTimeSec = 0.0;
	TargetCircular.MeanAnomalyAtEpoch = 0.0;
	FOrbitalElements VesselCircular = TargetCircular;
	VesselCircular.MeanAnomalyAtEpoch = UE_DOUBLE_PI / 3.0;
	CosmMapOrbit::FClosestApproach Ca;
	const double Horizon = CosmMapOrbit::ClosestApproachHorizonSec(
		VesselCircular, TargetCircular, 3.986e14, 0.0, 600.0, 30.0 * 86400.0);
	TestTrue(TEXT("Closest approach over a shared circular orbit is found"),
		CosmMapOrbit::ClosestApproach(
			VesselCircular, TargetCircular, 3.986e14, 0.0, Horizon, 128, Ca) && Ca.bValid);
	TestEqual(TEXT("Co-orbital 60-degree separation keeps a constant chord equal to R"),
		Ca.DistanceM, 8.0e6, 25.0);

	// Flyby: hyperbolic body-relative pass just above the target surface.
	const double MapOrbitBodyGM = 4.9028e12;
	const double MapOrbitBodyRadiusM = 1.737e6;
	const double MapOrbitBodySoiM = 6.6e7;
	const double R0 = 4.0e8;
	const double TargetV = FMath::Sqrt(MapOrbitPlanetGM / R0);
	FOrbitalElements BodyOrbit;
	BodyOrbit.SemiMajorAxisM = R0;
	BodyOrbit.Eccentricity = 0.0;
	BodyOrbit.EpochTimeSec = 0.0;
	BodyOrbit.MeanAnomalyAtEpoch = 0.0;
	const double FlybyAltM = 120.0e3;
	const double FlybyPeriapsisM = MapOrbitBodyRadiusM + FlybyAltM;
	const FVector FlybyRelPos(0.0, FlybyPeriapsisM, 0.0);
	const double FlybyVInf = 900.0;
	// At the constructed periapsis the relative speed must exceed escape
	// (v^2 = v_esc^2 + v_inf^2) for the pass to be a flyby rather than capture.
	const double FlybyRelSpeed = FMath::Sqrt(
		2.0 * MapOrbitBodyGM / FlybyPeriapsisM + FlybyVInf * FlybyVInf);
	const FVector FlybyRelVel(FlybyRelSpeed, 0.0, 0.0);
	const FOrbitalElements FlybyOrbit = ElementsFromState(
		FVector(R0, 0.0, 0.0) + FlybyRelPos,
		FVector(0.0, TargetV, 0.0) + FlybyRelVel,
		MapOrbitPlanetGM, 0.0);
	CosmMapOrbit::FEncounter Encounter;
	TestTrue(TEXT("Hyperbolic pass inside the SOI is detected"),
		CosmMapOrbit::EncounterWithBody(
			FlybyOrbit, BodyOrbit, MapOrbitPlanetGM, 0.0, 6.0e4,
			MapOrbitBodyGM, MapOrbitBodyRadiusM, MapOrbitBodySoiM, 128, Encounter) && Encounter.bValid);
	TestFalse(TEXT("Hyperbolic pass is classified as a flyby"), Encounter.bCapture);
	TestFalse(TEXT("Flyby clears the surface"), Encounter.bImpact);
	TestTrue(TEXT("Flyby periapsis is close to the constructed altitude"),
		FMath::IsNearlyEqual(Encounter.PeriapsisAltM, FlybyAltM, 25.0e3));
	TestTrue(TEXT("Flyby reports positive hyperbolic excess speed"), Encounter.VInfMps > 0.0);

	// Capture: body-relative energy is negative -> capture classification.
	const double CaptureSpeed = 0.8 * FMath::Sqrt(2.0 * MapOrbitBodyGM / (MapOrbitBodyRadiusM + FlybyAltM));
	const FVector CaptureRelVel(CaptureSpeed, 0.0, 0.0);
	const FOrbitalElements CaptureOrbit = ElementsFromState(
		FVector(R0, 0.0, 0.0) + FlybyRelPos,
		FVector(0.0, TargetV, 0.0) + CaptureRelVel,
		MapOrbitPlanetGM, 0.0);
	CosmMapOrbit::FEncounter Capture;
	TestTrue(TEXT("Bound body-relative pass is detected inside the SOI"),
		CosmMapOrbit::EncounterWithBody(
			CaptureOrbit, BodyOrbit, MapOrbitPlanetGM, 0.0, 6.0e4,
			MapOrbitBodyGM, MapOrbitBodyRadiusM, MapOrbitBodySoiM, 128, Capture) && Capture.bValid);
	TestTrue(TEXT("Negative body-relative energy is classified as capture"), Capture.bCapture);

	// T+/T- hub dragging: phase-to-occurrence unwrapping across the orbit seam.
	TestTrue(TEXT("Occurrence keeps the nearest revolution for a forward phase"),
		FMath::IsNearlyEqual(CosmMapOrbit::ClosestOrbitOccurrence(
			120.0, 2115.0, 1000.0, 1001.0, 3000.0), 2120.0, 1.0e-9));
	TestTrue(TEXT("Crossing the seam forward advances to the next revolution"),
		FMath::IsNearlyEqual(CosmMapOrbit::ClosestOrbitOccurrence(
			10.0, 995.0, 1000.0, 5.0, 2500.0), 1010.0, 1.0e-9));
	TestTrue(TEXT("Crossing the seam backward steps to the previous revolution"),
		FMath::IsNearlyEqual(CosmMapOrbit::ClosestOrbitOccurrence(
			990.0, 10.0, 1000.0, -100.0, 2500.0), -10.0, 1.0e-9));
	TestTrue(TEXT("Occurrence clamps at the earliest allowed node time"),
		FMath::IsNearlyEqual(CosmMapOrbit::ClosestOrbitOccurrence(
			100.0, 100.0, 1000.0, 150.0, 500.0), 150.0, 1.0e-9));
	TestTrue(TEXT("Occurrence clamps at the latest allowed node time"),
		FMath::IsNearlyEqual(CosmMapOrbit::ClosestOrbitOccurrence(
			100.0, 4100.0, 1000.0, 5.0, 2500.0), 2500.0, 1.0e-9));
	TestTrue(TEXT("Invalid period falls back to clamping the phase time"),
		FMath::IsNearlyEqual(CosmMapOrbit::ClosestOrbitOccurrence(
			900.0, 100.0, 0.0, 200.0, 800.0), 800.0, 1.0e-9));
	TestTrue(TEXT("Time hub ring and hit radius are positive constants"),
		CosmVisualizationMath::ManeuverTimeHandleScreenRadiusPx() > 0.0
		&& CosmVisualizationMath::ManeuverTimeHandleHitRadiusPx()
			>= CosmVisualizationMath::ManeuverTimeHandleScreenRadiusPx());

	// Maneuver gizmo scaling: constant screen radius, world proxy capped.
	TestTrue(TEXT("Gizmo screen radius is a constant pixel value"),
		FMath::IsNearlyEqual(CosmVisualizationMath::ManeuverHandleScreenRadiusPx(), 56.0, 1.0e-9));
	const double HandleNear = CosmVisualizationMath::ManeuverHandleWorldLengthM(
		1000.0, 1080.0, 75.0, 1.0e-5);
	const double HandleMid = CosmVisualizationMath::ManeuverHandleWorldLengthM(
		10000.0, 1080.0, 75.0, 1.0e-5);
	const double HandleFar = CosmVisualizationMath::ManeuverHandleWorldLengthM(
		1.0e12, 1080.0, 75.0, 1.0e-5);
	TestTrue(TEXT("World proxy grows with distance until it is capped"),
		HandleMid > HandleNear && HandleFar <= HandleMid * 1.0e8 * 1.001);
	const double MaxAllowedM = 1.0e12 * 0.22 / (1.0e-5 * 100.0);
	TestTrue(TEXT("Far-zoom handle world length stays within the camera-distance cap"),
		HandleFar <= MaxAllowedM + 1.0);
	TestEqual(TEXT("Degenerate gizmo inputs are rejected"),
		CosmVisualizationMath::ManeuverHandleWorldLengthM(0.0, 1080.0, 75.0, 1.0e-5), 0.0);
	return true;
}

#endif
