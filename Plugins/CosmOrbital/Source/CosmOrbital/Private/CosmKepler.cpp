#include "CosmKepler.h"

#include "CosmArchTrace.h"
#include "Performance/CosmPerf.h"

namespace
{
	struct FKeplerPerfMetrics
	{
		CosmPerf::FCosmPerfMetricHandle SolveCount = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.kepler_solve_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle SolveMs = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.kepler_solve_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle StateToElementsCount = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.state_to_elements_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle StateToElementsMs = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.state_to_elements_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Orbital"));
	};

	FKeplerPerfMetrics& GetKeplerPerfMetrics()
	{
		static FKeplerPerfMetrics Metrics;
		return Metrics;
	}

	const double TwoPi = 2.0 * UE_DOUBLE_PI;

	FORCEINLINE double WrapPos(double Angle)
	{
		double A = FMath::Fmod(Angle, TwoPi);
		if (A < 0.0)
		{
			A += TwoPi;
		}
		return A;
	}

	FORCEINLINE double AsinhSafe(double X)
	{
		const double AX = FMath::Abs(X);
		const double R = FMath::Loge(AX + FMath::Sqrt(AX * AX + 1.0));
		return X < 0.0 ? -R : R;
	}

	/** Composite rotation Rz(Omega) * Rx(inc) * Rz(omega): orbital plane -> parent frame. */
	FORCEINLINE FQuat OrbitPlaneRotation(const FOrbitalElements& E)
	{
		const double Omega = FMath::DegreesToRadians(E.AscendingNodeDeg);
		const double Inc = FMath::DegreesToRadians(E.InclinationDeg);
		const double OmegaArg = FMath::DegreesToRadians(E.ArgPeriapsisDeg);
		return FQuat(FVector(0.0, 0.0, 1.0), Omega) * FQuat(FVector(1.0, 0.0, 0.0), Inc) * FQuat(FVector(0.0, 0.0, 1.0), OmegaArg);
	}

	/**
	 * Solve E - e*sin(E) = M for 0 <= e < 1. Uses odd symmetry around pi to
	 * reduce M to [0, pi], where the Kepler function is strictly increasing,
	 * then a safeguarded Newton iteration that falls back to bisection whenever
	 * the Newton step would leave the maintained bracket. The plain Newton
	 * starter E = M diverges for e >= ~0.99 (M near 0); the bracket keeps every
	 * eccentricity and mean anomaly convergent.
	 */
	double SolveEllipticKepler(double M, double e)
	{
		double ReducedM = WrapPos(M);
		const bool bReflect = ReducedM > UE_DOUBLE_PI;
		if (bReflect)
		{
			ReducedM = TwoPi - ReducedM;
		}
		if (ReducedM <= 0.0)
		{
			return bReflect ? TwoPi : 0.0;
		}
		if (e <= 0.0)
		{
			// Circular orbit: E = M exactly.
			return bReflect ? TwoPi - ReducedM : ReducedM;
		}
		// f(E) = E - e*sin(E) - ReducedM. f(0) <= 0, f(pi) = pi - ReducedM >= 0.
		double Lo = 0.0;
		double Hi = UE_DOUBLE_PI;
		// Danby-style starter; for high e and small M it lands near the true
		// shallow root instead of the divergent Newton start E = M.
		double Ecc = FMath::Clamp(ReducedM + 0.85 * e, Lo, Hi);
		for (int32 Iter = 0; Iter < 80; ++Iter)
		{
			const double F = Ecc - e * FMath::Sin(Ecc) - ReducedM;
			if (FMath::Abs(F) < 1e-13)
			{
				break;
			}
			if (F > 0.0) { Hi = Ecc; } else { Lo = Ecc; }
			const double FP = 1.0 - e * FMath::Cos(Ecc);
			double Next = FP > 1e-15 ? Ecc - F / FP : 0.5 * (Lo + Hi);
			if (!(Next > Lo && Next < Hi))
			{
				Next = 0.5 * (Lo + Hi);
			}
			if (FMath::Abs(Next - Ecc) < 1e-14)
			{
				Ecc = Next;
				break;
			}
			Ecc = Next;
		}
		return bReflect ? TwoPi - Ecc : Ecc;
	}

	/**
	 * Solve e*sinh(H) - H = M for e > 1 and any M. The hyperbolic Kepler
	 * function is strictly increasing, so Newton is safeguarded with a bracket
	 * [0, Hi] and bisection fallback. A near-parabolic e makes the function
	 * very flat around H = 0; the cubic/first-order starter plus bisection still
	 * converges where the old asinh starter overshot by thousands of radians.
	 */
	double SolveHyperbolicKepler(double M, double e)
	{
		if (M == 0.0)
		{
			return 0.0;
		}
		const double Sign = M < 0.0 ? -1.0 : 1.0;
		const double Ma = FMath::Abs(M);
		auto FOf = [e, Ma](double H) { return e * FMath::Sinh(H) - H - Ma; };
		double Starter = AsinhSafe(Ma / e);
		if (e < 1.5)
		{
			// Near-parabolic: e*sinh(H) - H ~= (e-1)*H + H^3/6; pick the larger
			// of the linear and cubic estimates as a safe starting point.
			const double Linear = Ma / FMath::Max(e - 1.0, 1e-12);
			const double Cubic = FMath::Pow(6.0 * Ma, 1.0 / 3.0);
			Starter = FMath::Min(FMath::Max(Starter, FMath::Min(Linear, Cubic)), Cubic * 2.0);
		}
		double Lo = 0.0;
		double Hi = FMath::Max(Starter, 1.0);
		int32 Guard = 0;
		while (FOf(Hi) < 0.0 && Guard++ < 64)
		{
			Hi *= 2.0;
		}
		// If the starter already brackets past the root, Hi=Starter is still a
		// valid upper bound because f is increasing and f(Starter) >= 0.
		double H = FMath::Clamp(Starter, Lo, Hi);
		const double Tolerance = 1e-13 * FMath::Max(1.0, Ma);
		for (int32 Iter = 0; Iter < 96; ++Iter)
		{
			const double SinhH = FMath::Sinh(H);
			const double CoshH = FMath::Cosh(H);
			const double F = e * SinhH - H - Ma;
			if (FMath::Abs(F) < Tolerance)
			{
				break;
			}
			if (F > 0.0) { Hi = H; } else { Lo = H; }
			const double FP = FMath::Max(e * CoshH - 1.0, 1e-15);
			double Next = H - F / FP;
			if (!(Next > Lo && Next < Hi))
			{
				Next = 0.5 * (Lo + Hi);
			}
			if (FMath::Abs(Next - H) < 1e-14 * FMath::Max(1.0, FMath::Abs(H)))
			{
				H = Next;
				break;
			}
			H = Next;
		}
		return Sign * H;
	}
}

bool CosmKepler::NextTrueAnomalyTime(const FOrbitalElements& E, double ParentGM, double AnomalyRad,
	double EarliestSec, double& OutUniverseSec)
{
	const double A = E.SemiMajorAxisM, Ecc = E.Eccentricity;
	if (!(A > 0.0 && ParentGM > 0.0 && Ecc >= 0.0 && Ecc < 1.0)) { return false; }
	const double Motion = FMath::Sqrt(ParentGM / A) / A;
	const double TargetE = FMath::Atan2(FMath::Sqrt(1.0 - Ecc * Ecc) * FMath::Sin(AnomalyRad), Ecc + FMath::Cos(AnomalyRad));
	const double TargetM = TargetE - Ecc * FMath::Sin(TargetE);
	const double StartM = E.MeanAnomalyAtEpoch + Motion * (EarliestSec - E.EpochTimeSec);
	const double NextSec = EarliestSec + WrapPos(TargetM - StartM) / Motion;
	if (!FMath::IsFinite(NextSec)) { return false; }
	OutUniverseSec = NextSec;
	return true;
}

bool CosmKepler::NextDirectionTime(const FOrbitalElements& E, double ParentGM, const FVector& Direction,
	double EarliestSec, double& OutUniverseSec)
{
	const FVector Local = OrbitPlaneRotation(E).UnrotateVector(Direction);
	return Local.SizeSquared2D() > 1.e-12 && NextTrueAnomalyTime(E, ParentGM, FMath::Atan2(Local.Y, Local.X), EarliestSec, OutUniverseSec);
}

bool CosmKepler::SolveState(const FOrbitalElements& E, double ParentGM, double UniverseTimeSec, FOrbitalState& OutState)
{
	COSM_ARCH_SCOPE_CAT(TEXT("SolveState"), TEXT("Orbit"));
	FCosmPerfDurationScope PerfScope(GetKeplerPerfMetrics().SolveMs);
	if (CosmPerf::IsCapturing())
	{
		CosmPerf::AddCounter(GetKeplerPerfMetrics().SolveCount);
	}
	const double a = E.SemiMajorAxisM;
	const double e = E.Eccentricity;

	if (ParentGM <= 0.0 || e < 0.0)
	{
		return false;
	}

	if (a > 0.0 && e < 1.0)
	{
		// Elliptical conic. The safeguarded solve handles e -> 1 (comets and
		// near-parabolic captures) where E = M Newton diverges.
		const double n = FMath::Sqrt(ParentGM / (a * a * a));
		const double M = WrapPos(E.MeanAnomalyAtEpoch + n * (UniverseTimeSec - E.EpochTimeSec));
		const double Ecc = SolveEllipticKepler(M, e);

		const double SinE = FMath::Sin(Ecc);
		const double CosE = FMath::Cos(Ecc);
		const double B = a * FMath::Sqrt(1.0 - e * e);

		// Position in the orbital plane (perifocal frame).
		const double X = a * (CosE - e);
		const double Y = B * SinE;

		// Analytic velocity: dE/dt = n / (1 - e cosE).
		const double Edot = n / (1.0 - e * CosE);
		const double VX = -a * SinE * Edot;
		const double VY = B * CosE * Edot;

		const FQuat Q = OrbitPlaneRotation(E);
		OutState.PosM = Q.RotateVector(FVector(X, Y, 0.0));
		OutState.VelMps = Q.RotateVector(FVector(VX, VY, 0.0));
		return true;
	}

	if (a < 0.0 && e > 1.0)
	{
		// Hyperbolic conic. SemiMajorAxisM is negative (a = -mu/(2E)), and
		// MeanAnomalyAtEpoch is the hyperbolic mean anomaly M = e sinh H - H.
		// This is what lets a lunar transfer coast on rails while it crosses
		// the moon's SOI instead of dropping to the manual integrator.
		const double AbsA = -a;
		const double n = FMath::Sqrt(ParentGM / (AbsA * AbsA * AbsA));
		const double M = E.MeanAnomalyAtEpoch
			+ n * (UniverseTimeSec - E.EpochTimeSec);

		// Newton solve of e*sinh(H) - H = M with bracket/symmetry safeguards.
		// asinh(M/e) is the large-|M| asymptote; near-parabolic e and small M
		// need the safeguarded solve to avoid overshoot.
		const double H = SolveHyperbolicKepler(M, e);

		const double SinhH = FMath::Sinh(H);
		const double CoshH = FMath::Cosh(H);
		const double B = -a * FMath::Sqrt(e * e - 1.0);
		const double X = a * (CoshH - e);
		const double Y = B * SinhH;
		const double Hdot = n / FMath::Max(e * CoshH - 1.0, 1e-12);
		const double VX = a * SinhH * Hdot;
		const double VY = B * CoshH * Hdot;

		const FQuat Q = OrbitPlaneRotation(E);
		OutState.PosM = Q.RotateVector(FVector(X, Y, 0.0));
		OutState.VelMps = Q.RotateVector(FVector(VX, VY, 0.0));
		return true;
	}

	return false;
}

bool CosmKepler::TimeToInboundRadius(const FOrbitalElements& E, double ParentGM,
	double FromTimeSec, double TargetRadiusM, double& OutTimeSec)
{
	OutTimeSec = -1.0;
	const double A = E.SemiMajorAxisM;
	const double Ecc = E.Eccentricity;
	if (!(ParentGM > 0.0) || !FMath::IsFinite(A) || !FMath::IsFinite(Ecc)
		|| Ecc < 0.0 || !(TargetRadiusM > 0.0)
		|| !FMath::IsFinite(FromTimeSec) || !FMath::IsFinite(TargetRadiusM))
	{
		return false;
	}

	FOrbitalState Now;
	if (!SolveState(E, ParentGM, FromTimeSec, Now))
	{
		return false;
	}
	const double R0 = Now.PosM.Size();
	if (R0 <= TargetRadiusM + 1.0e-6)
	{
		OutTimeSec = 0.0;
		return true;
	}
	const double RadialMps = FVector::DotProduct(Now.PosM, Now.VelMps) / FMath::Max(R0, 1.0e-9);

	if (A > 0.0 && Ecc < 1.0)
	{
		const double PeriapsisM = A * (1.0 - Ecc);
		const double ApoapsisM = A * (1.0 + Ecc);
		if (TargetRadiusM <= PeriapsisM + 1.0e-6 || TargetRadiusM > ApoapsisM + 1.0e-3)
		{
			return false;
		}
		if (Ecc < 1.0e-12)
		{
			// Circular orbit: the radius is constant, so an outside state never crosses.
			return false;
		}
		// r = a (1 - e cos E). The outbound crossing is at E = Eb and the
		// inbound crossing is at E = 2*pi - Eb.
		const double CosEb = FMath::Clamp((1.0 - TargetRadiusM / A) / Ecc, -1.0, 1.0);
		const double Eb = FMath::Acos(CosEb);
		const double Et = TwoPi - Eb;
		const double MeanMotion = FMath::Sqrt(ParentGM / (A * A * A));
		const double MNow = WrapPos(
			E.MeanAnomalyAtEpoch + MeanMotion * (FromTimeSec - E.EpochTimeSec));
		const double MTarget = WrapPos(Et - Ecc * FMath::Sin(Et));
		const double DeltaM = WrapPos(MTarget - MNow);
		const double Dt = DeltaM / MeanMotion;
		if (!FMath::IsFinite(Dt) || Dt < 0.0)
		{
			return false;
		}
		OutTimeSec = Dt;
		return true;
	}

	if (A < 0.0 && Ecc > 1.0)
	{
		const double AbsA = -A;
		const double PeriapsisM = AbsA * (Ecc - 1.0);
		if (TargetRadiusM <= PeriapsisM + 1.0e-6)
		{
			return false;
		}
		// A hyperbolic outbound leg never returns to the body.
		if (RadialMps >= 0.0)
		{
			return false;
		}
		const double CoshHt = FMath::Max(1.0, (TargetRadiusM / AbsA + 1.0) / Ecc);
		const double CoshH0 = FMath::Max(1.0, (R0 / AbsA + 1.0) / Ecc);
		const double AcoshHt = FMath::Loge(CoshHt + FMath::Sqrt(FMath::Max(0.0, CoshHt * CoshHt - 1.0)));
		const double AcoshH0 = FMath::Loge(CoshH0 + FMath::Sqrt(FMath::Max(0.0, CoshH0 * CoshH0 - 1.0)));
		const double Ht = -AcoshHt;
		const double H0 = -AcoshH0;
		const double MeanMotion = FMath::Sqrt(ParentGM / (AbsA * AbsA * AbsA));
		const double MTarget = Ecc * FMath::Sinh(Ht) - Ht;
		const double MNow = Ecc * FMath::Sinh(H0) - H0;
		const double Dt = (MTarget - MNow) / MeanMotion;
		if (!FMath::IsFinite(Dt) || Dt < 0.0)
		{
			return false;
		}
		OutTimeSec = Dt;
		return true;
	}

	return false;
}

bool CosmKepler::SampleEllipseOutline(
	const FOrbitalElements& Elements, TArrayView<FVector> OutPointsM)
{
	const double A = Elements.SemiMajorAxisM;
	const double E = Elements.Eccentricity;
	const int32 Segments = OutPointsM.Num() - 1;
	if (!(A > 0.0 && E >= 0.0 && E < 1.0) || Segments < 3
		|| !FMath::IsFinite(A) || !FMath::IsFinite(Elements.InclinationDeg)
		|| !FMath::IsFinite(Elements.AscendingNodeDeg) || !FMath::IsFinite(Elements.ArgPeriapsisDeg))
	{
		return false;
	}
	const FQuat Rotation = OrbitPlaneRotation(Elements);
	const FVector Major = Rotation.GetAxisX() * A;
	const FVector Minor = Rotation.GetAxisY() * (A * FMath::Sqrt(1.0 - E * E));
	for (int32 Index = 0; Index < Segments; ++Index)
	{
		const double Angle = TwoPi * Index / Segments;
		OutPointsM[Index] = Major * (FMath::Cos(Angle) - E) + Minor * FMath::Sin(Angle);
	}
	OutPointsM.Last() = OutPointsM[0];
	return true;
}

bool CosmKepler::StateToElements(const FVector& PosM, const FVector& VelMps, double ParentGM, double UniverseTimeSec, FOrbitalElements& OutElements)
{
	COSM_ARCH_SCOPE_CAT(TEXT("StateToElements"), TEXT("Orbit"));
	FCosmPerfDurationScope PerfScope(GetKeplerPerfMetrics().StateToElementsMs);
	if (CosmPerf::IsCapturing())
	{
		CosmPerf::AddCounter(GetKeplerPerfMetrics().StateToElementsCount);
	}
	if (ParentGM <= 0.0)
	{
		return false;
	}

	const double R = PosM.Size();
	if (R < 1.0)
	{
		return false;
	}

	const double V2 = VelMps.SquaredLength();
	const double Energy = V2 / 2.0 - ParentGM / R;
	if (FMath::Abs(Energy) < 1e-9)
	{
		return false; // parabolic: neither a stable ellipse nor a clean hyperbola
	}

	// Ellipses have a > 0; hyperbolas use the standard negative semi-major
	// axis a = -mu / (2E). Both are propagated analytically by SolveState.
	const double A = -ParentGM / (2.0 * Energy);
	if (FMath::Abs(A) <= 0.0)
	{
		return false;
	}

	const FVector H = FVector::CrossProduct(PosM, VelMps);
	const double HMag = H.Size();
	if (HMag < 1e-6)
	{
		return false; // radial trajectory: unsupported in v1
	}

	const FVector EVec = FVector::CrossProduct(VelMps, H) / ParentGM - PosM / R;
	const double E = EVec.Size();
	// The conic must be representable by SolveState (ellipse with a > 0, e < 1
	// or hyperbola with a < 0, e > 1). A near-parabolic state whose
	// eccentricity rounds to exactly 1 would otherwise be accepted here and
	// then fail every later propagation, leaving a vessel stuck on rails.
	if (!((A > 0.0 && E < 1.0) || (A < 0.0 && E > 1.0)))
	{
		return false;
	}

	const double Inc = FMath::Acos(FMath::Clamp(H.Z / HMag, -1.0, 1.0));
	const FVector Node = FVector::CrossProduct(FVector(0.0, 0.0, 1.0), H);
	const double NodeMag = Node.Size();
	// |Z x H| = |H| sin(inc). Compare against the angular momentum scale so
	// floating-point dust on an exactly equatorial (0 or 180 deg) orbit is
	// treated as equatorial instead of fabricating an arbitrary node line.
	const bool bHaveNode = NodeMag > 1.0e-9 * HMag;

	double Omega = 0.0;
	if (bHaveNode)
	{
		Omega = FMath::Atan2(Node.Y, Node.X);
	}

	double OmegaArg = 0.0;
	if (E > 1e-9)
	{
		if (bHaveNode)
		{
			OmegaArg = FMath::Acos(FMath::Clamp(FVector::DotProduct(Node / NodeMag, EVec) / E, -1.0, 1.0));
			if (FVector::DotProduct(FVector::CrossProduct(Node, EVec), H) < 0.0)
			{
				OmegaArg = TwoPi - OmegaArg;
			}
		}
		else
		{
			// Equatorial: measure from the reference +X axis. Rz(Omega) Rx(inc) Rz(omega)
			// maps periapsis to (cos w, -sin w) when inc = 180 deg, so a retrograde
			// equatorial orbit needs the mirrored periapsis angle; using atan2(e.y, e.x)
			// placed the periapsis on the wrong side of the X axis.
			OmegaArg = H.Z >= 0.0
				? FMath::Atan2(EVec.Y, EVec.X)
				: FMath::Atan2(-EVec.Y, EVec.X);
		}
	}
	OmegaArg = WrapPos(OmegaArg);

	// True anomaly / argument of latitude.
	// For a circular orbit the periapsis is undefined, so measuring true
	// anomaly from periapsis loses the phase (the reconstruction would snap
	// the vessel to the ascending node). Use argument of latitude from the
	// node instead, with zero argument of periapsis.
	double Nu = 0.0;
	if (E > 1e-7)
	{
		Nu = FMath::Acos(FMath::Clamp(FVector::DotProduct(EVec, PosM) / (E * R), -1.0, 1.0));
		if (FVector::DotProduct(PosM, VelMps) < 0.0)
		{
			Nu = TwoPi - Nu;
		}
	}
	else
	{
		OmegaArg = 0.0;
		const FVector Hhat = H / HMag;
		const FVector NodeDir = bHaveNode
			? Node / NodeMag : FVector(1.0, 0.0, 0.0);
		const FVector InPlane90 = FVector::CrossProduct(Hhat, NodeDir);
		Nu = FMath::Atan2(
			FVector::DotProduct(PosM, InPlane90),
			FVector::DotProduct(PosM, NodeDir));
	}
	double M = 0.0;
	if (E > 1.0 + 1e-9)
	{
		// Hyperbolic branch: true anomaly is signed around periapsis. The
		// perifocal vector above was built with Nu in [0, 2pi), so convert
		// inbound half-planes back to negative angles before the hyperbolic
		// anomaly solve.
		double SignedNu = Nu > UE_DOUBLE_PI ? Nu - TwoPi : Nu;
		const double CosNu = FMath::Cos(SignedNu);
		const double Denom = 1.0 + E * CosNu;
		if (Denom <= 1e-9)
		{
			return false;
		}
		const double SinhH = FMath::Sqrt(E * E - 1.0)
			* FMath::Sin(SignedNu) / Denom;
		const double HAnom = AsinhSafe(SinhH);
		M = E * FMath::Sinh(HAnom) - HAnom;
	}
	else
	{
		Nu = WrapPos(Nu);
		// Eccentric anomaly from true anomaly.
		const double EAnom = WrapPos(FMath::Atan2(
			FMath::Sqrt(FMath::Max(1.0 - E * E, 0.0)) * FMath::Sin(Nu),
			E + FMath::Cos(Nu)));
		M = WrapPos(EAnom - E * FMath::Sin(EAnom));
	}

	OutElements.SemiMajorAxisM = A;
	OutElements.Eccentricity = E;
	OutElements.InclinationDeg = FMath::RadiansToDegrees(Inc);
	OutElements.AscendingNodeDeg = FMath::RadiansToDegrees(Omega);
	OutElements.ArgPeriapsisDeg = FMath::RadiansToDegrees(OmegaArg);
	OutElements.MeanAnomalyAtEpoch = M;
	OutElements.EpochTimeSec = UniverseTimeSec;
	return true;
}
