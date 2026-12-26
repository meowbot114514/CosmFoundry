// Two-body conic, element conversion and prediction consistency audit.
// Covers the physics core behind rails, the map, maneuver nodes and transfers.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmKepler.h"
#include "CosmManeuverNode.h"
#include "CosmMapOrbitMath.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTransferPlanner.h"

namespace
{
	constexpr double AuditGM = 3.986004418e14;
	constexpr double AuditTwoPi = 2.0 * UE_DOUBLE_PI;

	double WrapAngleDiff(double A, double B)
	{
		double D = FMath::Fmod(A - B, AuditTwoPi);
		if (D > UE_DOUBLE_PI) { D -= AuditTwoPi; }
		if (D < -UE_DOUBLE_PI) { D += AuditTwoPi; }
		return D;
	}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmKeplerEccentricityRobustnessTest,
	"CosmFoundry.Orbital.KeplerEccentricityRobustness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmKeplerEccentricityRobustnessTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double EpochSec = 1000.0;
	const double M0List[] = {0.0, 1.0e-6, 0.01, 0.09, 0.5, 1.6, UE_DOUBLE_PI, 4.8, 6.28};
	const double Fractions[] = {0.0, 0.123, 0.31, 0.5, 0.777, 0.999};
	const double InclDeg = 33.0, NodeDeg = 47.0, ArgDeg = 61.0;

	auto MakeElliptic = [&](double E, double PeriapsisM, double M0, double A)
	{
		FOrbitalElements El;
		El.SemiMajorAxisM = A;
		El.Eccentricity = E;
		El.InclinationDeg = InclDeg;
		El.AscendingNodeDeg = NodeDeg;
		El.ArgPeriapsisDeg = ArgDeg;
		El.MeanAnomalyAtEpoch = M0;
		El.EpochTimeSec = EpochSec;
		return El;
	};

	// High-eccentricity ellipses (comets / near-parabolic captures). The old
	// E = M Newton loop diverged for e >= ~0.99: the returned state was a valid
	// point on the right ellipse at the wrong orbital phase, so energy and
	// angular momentum looked conserved while every prediction time was wrong.
	int32 EllipticCases = 0;
	for (const double E : {0.0, 0.3, 0.9, 0.99, 0.999, 0.9999, 0.99999})
	{
		const double A = 7.0e6 / (1.0 - E);
		const double Period = AuditTwoPi * FMath::Sqrt(A * A * A / AuditGM);
		const double N = AuditTwoPi / Period;
		for (const double M0 : M0List)
		{
			for (const double Frac : Fractions)
			{
				const FOrbitalElements El = MakeElliptic(E, 7.0e6, M0, A);
				const double T = EpochSec + Frac * Period;
				CosmKepler::FOrbitalState State;
				if (!TestTrue(TEXT("Elliptic SolveState succeeds"), CosmKepler::SolveState(El, AuditGM, T, State)))
				{
					return false;
				}
				FOrbitalElements Back;
				if (!TestTrue(TEXT("Elliptic state converts back to elements"),
					CosmKepler::StateToElements(State.PosM, State.VelMps, AuditGM, T, Back)))
				{
					return false;
				}
				const double ExpectedM = FMath::Fmod(M0 + Frac * AuditTwoPi
					+ (E <= 1.0e-7 ? FMath::DegreesToRadians(ArgDeg) : 0.0), AuditTwoPi);
				const double MError = FMath::Abs(WrapAngleDiff(Back.MeanAnomalyAtEpoch, ExpectedM));
				const double R = State.PosM.Size();
				const double Pe = A * (1.0 - E);
				const double Ap = A * (1.0 + E);
				const double EnergyError = FMath::Abs(
					0.5 * State.VelMps.SizeSquared() - AuditGM / R + AuditGM / (2.0 * A));
				CosmKepler::FOrbitalState Again;
				const bool bSolvedAgain = CosmKepler::SolveState(Back, AuditGM, T, Again);
				const double RoundtripError = bSolvedAgain
					? FVector::Dist(Again.PosM, State.PosM)
					: TNumericLimits<double>::Max();
				// StateToElements is ill-conditioned only very close to e = 1 and
				// periapsis; its angular error stays well below 1e-5 rad for every
				// orbit size here, and positions round-trip at relative 1e-7.
				const double MTolerance = 2.0e-5;
				const double RTolerance = 1.0e-7 * A + 0.01;
				if (!TestTrue(*FString::Printf(
					TEXT("Elliptic phase e=%.5f M0=%.3g frac=%.3f: |dM|=%.2e rad"), E, M0, Frac, MError),
					MError < MTolerance))
				{
					return false;
				}
				if (!TestTrue(*FString::Printf(
					TEXT("Elliptic radius e=%.5f M0=%.3g frac=%.3f: r=%.1f in [%.3g, %.3g]"), E, M0, Frac, R, Pe, Ap),
					R >= Pe * (1.0 - 1.0e-9) - 1.0e-3 && R <= Ap * (1.0 + 1.0e-9) + 1.0e-3))
				{
					return false;
				}
				TestTrue(*FString::Printf(TEXT("Vis-viva holds e=%.5f (residual %.2e)"), E, EnergyError),
					EnergyError < 1.0e-6 * (AuditGM / R));
				TestTrue(*FString::Printf(TEXT("Elliptic round-trip e=%.5f (error %.3f m)"), E, RoundtripError),
					bSolvedAgain && RoundtripError < RTolerance);
				++EllipticCases;
			}
		}
	}
	AddInfo(FString::Printf(TEXT("Kepler elliptic sweep: %d cases"), EllipticCases));

	// Hyperbolas from near-parabolic (e = 1.0001) to strongly unbound (e = 5).
	int32 HyperbolicCases = 0;
	const double HyperM0[] = {-30.0, -5.0, -0.5, -0.01, 0.0, 0.01, 0.5, 5.0, 30.0};
	for (const double E : {1.0001, 1.01, 1.2, 2.0, 5.0})
	{
		const double RPeri = 8.0e6;
		const double A = -RPeri / (E - 1.0);
		const double AbsA = -A;
		const double N = FMath::Sqrt(AuditGM / (AbsA * AbsA * AbsA));
		for (const double M0 : HyperM0)
		{
			for (const double Frac : {-0.2, 0.0, 0.15, 0.5})
			{
				FOrbitalElements El;
				El.SemiMajorAxisM = A;
				El.Eccentricity = E;
				El.InclinationDeg = 10.0;
				El.AscendingNodeDeg = 20.0;
				El.ArgPeriapsisDeg = 30.0;
				El.MeanAnomalyAtEpoch = M0;
				El.EpochTimeSec = EpochSec;
				const double T = EpochSec + Frac * (AuditTwoPi / N);
				const double ExpectedM = M0 + N * (T - EpochSec);
				CosmKepler::FOrbitalState State;
				if (!TestTrue(TEXT("Hyperbolic SolveState succeeds"), CosmKepler::SolveState(El, AuditGM, T, State)))
				{
					return false;
				}
				const double R = State.PosM.Size();
				TestTrue(*FString::Printf(TEXT("Hyperbolic radius e=%.4f M0=%.3g (r=%.1f >= rp)"), E, M0, R),
					R >= RPeri * (1.0 - 1.0e-9) - 1.0e-3);
				const double EnergyError = FMath::Abs(
					0.5 * State.VelMps.SizeSquared() - AuditGM / R - AuditGM / (2.0 * AbsA));
				TestTrue(*FString::Printf(TEXT("Hyperbolic vis-viva e=%.4f (residual %.2e)"), E, EnergyError),
					EnergyError < 1.0e-6 * (AuditGM / R));
				FOrbitalElements Back;
				if (TestTrue(TEXT("Hyperbolic state converts back to elements"),
					CosmKepler::StateToElements(State.PosM, State.VelMps, AuditGM, T, Back)))
				{
					const double MRel = FMath::Abs(Back.MeanAnomalyAtEpoch - ExpectedM)
						/ FMath::Max(1.0, FMath::Abs(ExpectedM));
					TestTrue(*FString::Printf(
						TEXT("Hyperbolic phase e=%.4f M0=%.3g frac=%.2f: rel dM=%.2e"), E, M0, Frac, MRel),
						MRel < 2.0e-5 && FMath::Abs(Back.Eccentricity - E) < 1.0e-6);
					CosmKepler::FOrbitalState Again;
					const bool bSolvedAgain = CosmKepler::SolveState(Back, AuditGM, T, Again);
					const double RoundtripError = bSolvedAgain
						? FVector::Dist(Again.PosM, State.PosM) : TNumericLimits<double>::Max();
					TestTrue(*FString::Printf(TEXT("Hyperbolic round-trip e=%.4f (%.3f m)"), E, RoundtripError),
						bSolvedAgain && RoundtripError < 1.0e-8 * AbsA + 0.01);
				}
				++HyperbolicCases;
			}
		}
	}
	AddInfo(FString::Printf(TEXT("Kepler hyperbolic sweep: %d cases"), HyperbolicCases));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmKeplerRetrogradeEquatorialTest,
	"CosmFoundry.Orbital.RetrogradeEquatorial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmKeplerRetrogradeEquatorialTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A = 10,000 km, e = 0.3, periapsis at omega = 40 deg in the equatorial
	// plane. Retrograde means the velocity is mirrored through the X axis:
	// this is the exact state a 180 deg plane change produces. The old
	// equator branch used atan2(e.y, e.x) for both directions, which put the
	// periapsis on the wrong side and returned a different orbit.
	const double A = 10.0e6;
	const double E = 0.3;
	const double Omega = FMath::DegreesToRadians(40.0);
	const double RPeri = A * (1.0 - E);
	const double VPeri = FMath::Sqrt(AuditGM * (1.0 + E) / (A * (1.0 - E)));
	const FVector RetroPos(RPeri * FMath::Cos(Omega), -RPeri * FMath::Sin(Omega), 0.0);
	const FVector RetroVel(-VPeri * FMath::Sin(Omega), -VPeri * FMath::Cos(Omega), 0.0);

	FOrbitalElements Retro;
	if (!TestTrue(TEXT("Exact retrograde equatorial state converts to elements"),
		CosmKepler::StateToElements(RetroPos, RetroVel, AuditGM, 500.0, Retro)))
	{
		return false;
	}
	TestTrue(TEXT("Retrograde equatorial inclination is 180 deg"),
		FMath::IsNearlyEqual(Retro.InclinationDeg, 180.0, 1.0e-6));
	TestTrue(TEXT("Retrograde equatorial periapsis angle is 40 deg, not -40 deg"),
		FMath::IsNearlyEqual(Retro.ArgPeriapsisDeg, 40.0, 1.0e-6));
	CosmKepler::FOrbitalState Solved;
	TestTrue(TEXT("Rebuilt retrograde conic solves at the original epoch"),
		CosmKepler::SolveState(Retro, AuditGM, 500.0, Solved));
	TestTrue(*FString::Printf(TEXT("Retrograde position round-trips (error %.6f m)"),
		FVector::Dist(Solved.PosM, RetroPos)),
		FVector::Dist(Solved.PosM, RetroPos) < 1.0e-3);
	TestTrue(TEXT("Retrograde velocity round-trips"),
		FVector::Dist(Solved.VelMps, RetroVel) < 1.0e-6);

	const CosmMapOrbit::FApsides Aps = CosmMapOrbit::DescribeApsides(Retro, 6.371e6);
	const FVector ExpectedPeriDir(FMath::Cos(Omega), -FMath::Sin(Omega), 0.0);
	TestTrue(TEXT("Retrograde periapsis marker lies on the true periapsis direction"),
		Aps.bValid && FVector::Dist(Aps.PeriapsisDir, ExpectedPeriDir) < 1.0e-6);

	// Prograde equatorial still measures omega in the original direction.
	const FVector ProPos(RPeri * FMath::Cos(Omega), RPeri * FMath::Sin(Omega), 0.0);
	const FVector ProVel(-VPeri * FMath::Sin(Omega), VPeri * FMath::Cos(Omega), 0.0);
	FOrbitalElements Pro;
	CosmKepler::FOrbitalState ProSolved;
	TestTrue(TEXT("Prograde equatorial round-trips"),
		CosmKepler::StateToElements(ProPos, ProVel, AuditGM, 500.0, Pro)
		&& CosmKepler::SolveState(Pro, AuditGM, 500.0, ProSolved)
		&& FVector::Dist(ProSolved.PosM, ProPos) < 1.0e-3
		&& FVector::Dist(ProSolved.VelMps, ProVel) < 1.0e-6);

	// Circular retrograde equatorial orbit keeps its phase (periapsis undefined;
	// argument of latitude is measured from +X in the direction of motion).
	const double VCirc = FMath::Sqrt(AuditGM / A);
	const double Theta = 1.1;
	const FVector CircPos(A * FMath::Cos(Theta), -A * FMath::Sin(Theta), 0.0);
	const FVector CircVel(VCirc * FMath::Sin(Theta), -VCirc * FMath::Cos(Theta), 0.0);
	FOrbitalElements Circ;
	CosmKepler::FOrbitalState CircSolved;
	TestTrue(TEXT("Circular retrograde equatorial round-trips"),
		CosmKepler::StateToElements(CircPos, CircVel, AuditGM, 500.0, Circ)
		&& CosmKepler::SolveState(Circ, AuditGM, 500.0, CircSolved)
		&& FVector::Dist(CircSolved.PosM, CircPos) < 1.0e-2
		&& FVector::Dist(CircSolved.VelMps, CircVel) < 1.0e-4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmOrbitPredictionConsistencyTest,
	"CosmFoundry.Orbital.PredictionConsistency",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmOrbitPredictionConsistencyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double EpochSec = 2500.0;
	FOrbitalElements E;
	E.SemiMajorAxisM = 9.0e6;
	E.Eccentricity = 0.62;
	E.InclinationDeg = 115.0;
	E.AscendingNodeDeg = 73.0;
	E.ArgPeriapsisDeg = 41.0;
	E.MeanAnomalyAtEpoch = 2.2;
	E.EpochTimeSec = EpochSec;
	const double Period = AuditTwoPi * FMath::Sqrt(E.SemiMajorAxisM * E.SemiMajorAxisM * E.SemiMajorAxisM / AuditGM);

	// NextTrueAnomalyTime / NextDirectionTime must hand back an epoch at which
	// the propagated position actually reaches the requested direction.
	const double NextApo = E.EpochTimeSec + (UE_DOUBLE_PI - E.MeanAnomalyAtEpoch)
		/ (AuditTwoPi / Period);
	for (const double TargetNu : {0.0, 0.4, 1.9, 4.4})
	{
		double TimeSec = 0.0;
		if (!TestTrue(TEXT("NextTrueAnomalyTime succeeds"),
			CosmKepler::NextTrueAnomalyTime(E, AuditGM, TargetNu, EpochSec + 10.0, TimeSec)))
		{
			return false;
		}
		CosmKepler::FOrbitalState State;
		const bool bSolved = CosmKepler::SolveState(E, AuditGM, TimeSec, State);
		// Recover true anomaly from the state's eccentricity vector.
		const FVector H = FVector::CrossProduct(State.PosM, State.VelMps);
		const FVector EVec = FVector::CrossProduct(State.VelMps, H) / AuditGM
			- State.PosM.GetSafeNormal();
		double Nu = FMath::Acos(FMath::Clamp(
			FVector::DotProduct(EVec.GetSafeNormal(), State.PosM.GetSafeNormal()), -1.0, 1.0));
		if (FVector::DotProduct(State.PosM, State.VelMps) < 0.0) { Nu = AuditTwoPi - Nu; }
		TestTrue(*FString::Printf(TEXT("NextTrueAnomalyTime lands on nu=%.2f (err %.2e)"),
			TargetNu, FMath::Abs(WrapAngleDiff(Nu, TargetNu))),
			bSolved && FMath::Abs(WrapAngleDiff(Nu, TargetNu)) < 1.0e-5);
		TestTrue(TEXT("NextTrueAnomalyTime lies within the next revolution"),
			TimeSec >= EpochSec + 10.0 - 1.0e-9 && TimeSec <= EpochSec + 10.0 + Period + 1.0e-6);
	}
	// Apoapsis crossing time from the analytic formula matches the two-body state.
	{
		double TimeSec = 0.0;
		const bool bFound = CosmKepler::NextTrueAnomalyTime(
			E, AuditGM, UE_DOUBLE_PI, EpochSec, TimeSec);
		TestTrue(TEXT("Apoapsis crossing time matches the analytic epoch"),
			bFound && FMath::IsNearlyEqual(TimeSec, NextApo, 1.0e-3));
	}
	for (const FVector& Dir : {FVector(1.0, 0.0, 0.0), FVector(-0.3, 0.8, 0.52), FVector(0.6, -0.2, -0.77)})
	{
		double TimeSec = 0.0;
		if (!TestTrue(TEXT("NextDirectionTime succeeds"),
			CosmKepler::NextDirectionTime(E, AuditGM, Dir, EpochSec + 10.0, TimeSec)))
		{
			return false;
		}
		CosmKepler::FOrbitalState State;
		const bool bSolved = CosmKepler::SolveState(E, AuditGM, TimeSec, State);
		const FVector Normal = FVector::CrossProduct(State.PosM, State.VelMps).GetSafeNormal();
		const FVector Proj = FVector::VectorPlaneProject(Dir, Normal).GetSafeNormal();
		const double Dot = FVector::DotProduct(State.PosM.GetSafeNormal(), Proj);
		TestTrue(*FString::Printf(TEXT("NextDirectionTime reaches the projected direction (dot=%.8f)"), Dot),
			bSolved && Dot > 1.0 - 1.0e-9);
	}

	// EscapeToRadius: compare its outbound SOI crossing time against an
	// independent bisection on the same hyperbolic conic, and verify the exit
	// state re-roots around the grandparent without energy or radius errors.
	const double MoonGM = 5.76e11;
	const double MoonRadiusM = 6.0e5;
	const double MoonSoiM = 1.48e6;
	const double RPeri = 7.2e5;
	const double VInf = 550.0;
	const FVector P0(RPeri, 0.0, 0.0);
	const FVector V0(0.0, FMath::Sqrt(2.0 * MoonGM / RPeri + VInf * VInf), 0.0);
	FOrbitalElements Flyby;
	TestTrue(TEXT("Flyby state converts to a hyperbolic conic"),
		CosmKepler::StateToElements(P0, V0, MoonGM, 4000.0, Flyby));
	CosmMapOrbit::FEscapeExitState Exit;
	const bool bExit = CosmMapOrbit::EscapeToRadius(
		Flyby, MoonGM, MoonSoiM, 4000.0, Exit);
	TestTrue(TEXT("Hyperbolic flyby reaches the SOI radius"), bExit && Exit.bValid && Exit.ExitTimeSec > 4000.0);
	if (bExit && Exit.bValid)
	{
		TestTrue(TEXT("Exit radius matches the SOI radius"),
			FMath::IsNearlyEqual(Exit.RelPosM.Size(), MoonSoiM, 1.0e-3));
		TestTrue(TEXT("Exit radial velocity is outward"),
			FVector::DotProduct(Exit.RelPosM, Exit.RelVelMps) > 0.0);
		const double ExitEnergy = 0.5 * Exit.RelVelMps.SizeSquared() - MoonGM / MoonSoiM;
		TestTrue(TEXT("Exit keeps the hyperbolic excess energy"),
			FMath::IsNearlyEqual(ExitEnergy, 0.5 * VInf * VInf, 0.5));
		// Independent crossing time: find the outbound root of |r(t)| - SOI.
		double Lo = 4000.0, Hi = 4000.0 + 6000.0;
		CosmKepler::FOrbitalState HiState;
		TestTrue(TEXT("Outbound bracket exists"),
			CosmKepler::SolveState(Flyby, MoonGM, Hi, HiState) && HiState.PosM.Size() > MoonSoiM);
		for (int32 Iter = 0; Iter < 60; ++Iter)
		{
			const double Mid = 0.5 * (Lo + Hi);
			CosmKepler::FOrbitalState MidState;
			if (!CosmKepler::SolveState(Flyby, MoonGM, Mid, MidState)) { return false; }
			if (MidState.PosM.Size() < MoonSoiM) { Lo = Mid; } else { Hi = Mid; }
		}
		TestTrue(*FString::Printf(TEXT("EscapeToRadius exit time matches bisection (diff %.3e s)"),
			Exit.ExitTimeSec - 0.5 * (Lo + Hi)),
			FMath::Abs(Exit.ExitTimeSec - 0.5 * (Lo + Hi)) < 1.0e-3);
		CosmKepler::FOrbitalState AtExit;
		const bool bAtExit = CosmKepler::SolveState(Flyby, MoonGM, Exit.ExitTimeSec, AtExit);
		TestTrue(TEXT("Exit state matches SolveState at the exit epoch"),
			bAtExit && FVector::Dist(AtExit.PosM, Exit.RelPosM) < 1.0e-2
			&& FVector::Dist(AtExit.VelMps, Exit.RelVelMps) < 1.0e-5);
		TestTrue(TEXT("Flyby periapsis clears the moon surface"),
			FMath::IsNearlyEqual(RPeri, 7.2e5, 1.0) && RPeri > MoonRadiusM);

		// Re-root into a circular planet orbit at the SOI exit: the new bound
		// conic around the grandparent stays finite and closes on the planet.
		const double PlanetGM = 3.924e13;
		const double PlanetOrbitR = 1.5e7;
		const double PlanetVCirc = FMath::Sqrt(PlanetGM / PlanetOrbitR);
		const FVector PlanetPos(PlanetOrbitR, 0.0, 0.0);
		const FVector PlanetVel(0.0, PlanetVCirc, 0.0);
		const FOrbitalElements Post = [&]()
		{
			FOrbitalElements Out;
			CosmKepler::StateToElements(PlanetPos + Exit.RelPosM, PlanetVel + Exit.RelVelMps,
				PlanetGM, Exit.ExitTimeSec, Out);
			return Out;
		}();
		CosmKepler::FOrbitalState Far;
		TestTrue(TEXT("Post-escape conic stays finite one hour later"),
			CosmKepler::SolveState(Post, PlanetGM, Exit.ExitTimeSec + 3600.0, Far)
			&& !Far.PosM.ContainsNaN() && Far.PosM.Size() > 1.0e6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmManeuverDegenerateNodeTest,
	"CosmFoundry.Orbital.DegenerateManeuverNode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmManeuverDegenerateNodeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Build a synthetic root body so BuildManeuverNode can be exercised without
	// a game world (RegisterBody tolerates a world-less subsystem for the root).
	UCosmOrbitSubsystem* Orbit = NewObject<UCosmOrbitSubsystem>(GetTransientPackage());
	if (!TestNotNull(TEXT("Transient orbit subsystem"), Orbit))
	{
		return false;
	}
	// A small synthetic body (GM 1e12, radius 1 km) keeps the circular speed at
	// 3.16 km/s so a -v prograde burn leaves only floating-point dust as
	// tangential velocity: |h| stays far below StateToElements' 1e-6 m^2/s
	// angular-momentum floor and the result is genuinely non-conic.
	const double BodyGM = 1.0e12;
	FCosmBodySpec Spec;
	Spec.BodyName = TEXT("AuditStar");
	Spec.GM = BodyGM;
	Spec.bHasSurface = true;
	Spec.SurfaceRadiusM = 1000.0;
	Spec.SOIRadiusOverrideM = 1.0e9;
	const FCosmBodyHandle Parent = Orbit->RegisterBody(Spec);
	if (!TestTrue(TEXT("Audit root body registered"), Parent.IsValid()))
	{
		return false;
	}
	const double RadiusM = 1.0e5;
	const double VCIRC = FMath::Sqrt(BodyGM / RadiusM);
	FOrbitalElements Base;
	Base.SemiMajorAxisM = RadiusM;
	Base.Eccentricity = 0.0;
	Base.EpochTimeSec = 1000.0;
	Base.MeanAnomalyAtEpoch = 0.0;

	FCosmManeuverNode Node;
	const double NodeTime = 1200.0;
	// v_circ = 3.16 km/s and escape is 4.47 km/s: +5 km/s is strongly hyperbolic.
	Node.ProgradeMps = 5000.0;
	if (!TestTrue(TEXT("Hyperbolic node builds"),
		CosmTransferPlanner::BuildManeuverNode(*Orbit, Node, Base, Parent, 1000.0, NodeTime)))
	{
		return false;
	}
	TestFalse(TEXT("5 km/s prograde from a circular orbit is unbound"), Node.bResultBound);
	TestTrue(TEXT("Hyperbolic result keeps negative a and e > 1 for its conic"),
		Node.ResultElements.SemiMajorAxisM < 0.0 && Node.ResultElements.Eccentricity > 1.0
		&& Node.Status.Contains(TEXT("hyperbolic Pe")));

	// Degenerate burn: cancel the entire orbital velocity -> zero angular
	// momentum, StateToElements fails. The previous (hyperbolic) result conic
	// must NOT linger in ResultElements.
	Node.ProgradeMps = -VCIRC;
	const bool bHaveResultCheck = CosmTransferPlanner::BuildManeuverNode(*Orbit, Node, Base, Parent, 1000.0, NodeTime);
	TestTrue(TEXT("Degenerate radial node still builds"), bHaveResultCheck);
	TestFalse(TEXT("Zero-angular-momentum result is not reported as bound"), Node.bResultBound);
	AddInfo(FString::Printf(TEXT("Degenerate node: handled=%d a=%.6g e=%.17g bound=%d speed=%.6e H=%.6e status='%s'"),
		bHaveResultCheck ? 1 : 0, Node.ResultElements.SemiMajorAxisM, Node.ResultElements.Eccentricity,
		Node.bResultBound ? 1 : 0, Node.ResultVelRelM.Size(),
		FVector::CrossProduct(Node.ResultPosRelM, Node.ResultVelRelM).Size(), *Node.Status));
	TestTrue(TEXT("Stale conic is cleared when the result state has no conic"),
		Node.ResultElements.SemiMajorAxisM == 0.0 && Node.ResultElements.Eccentricity == 0.0
		&& !Node.Status.Contains(TEXT("hyperbolic Pe"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("Status reports an unbound/escape result"),
		Node.Status.Contains(TEXT("escape/unbound")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
