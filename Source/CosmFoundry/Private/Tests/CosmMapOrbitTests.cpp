#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmKepler.h"
#include "CosmMapOrbitMath.h"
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
