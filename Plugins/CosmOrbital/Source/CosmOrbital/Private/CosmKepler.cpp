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
		// Elliptical conic. The closed-form eccentric-anomaly solve is stable
		// for e < 1; a guard keeps near-parabolic cases on the hyperbolic /
		// universal branch instead of letting Newton diverge.
		const double n = FMath::Sqrt(ParentGM / (a * a * a));
		const double M = WrapPos(E.MeanAnomalyAtEpoch + n * (UniverseTimeSec - E.EpochTimeSec));

		double Ecc = M;
		for (int32 Iter = 0; Iter < 32; ++Iter)
		{
			const double F = Ecc - e * FMath::Sin(Ecc) - M;
			const double FP = FMath::Max(1.0 - e * FMath::Cos(Ecc), 1e-9);
			const double Step = F / FP;
			Ecc -= Step;
			if (FMath::Abs(Step) < 1e-10)
			{
				break;
			}
		}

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

		// Newton solve of e*sinh(H) - H = M. asinh(M/e) is a monotone,
		// well-behaved initial guess for both inbound (M<0) and outbound.
		double H = AsinhSafe(M / e);
		for (int32 Iter = 0; Iter < 64; ++Iter)
		{
			const double SinhH = FMath::Sinh(H);
			const double CoshH = FMath::Cosh(H);
			const double F = e * SinhH - H - M;
			const double FP = FMath::Max(e * CoshH - 1.0, 1e-9);
			const double Step = F / FP;
			H -= Step;
			if (FMath::Abs(Step) < 1e-11)
			{
				break;
			}
		}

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

	const double Inc = FMath::Acos(FMath::Clamp(H.Z / HMag, -1.0, 1.0));
	const FVector Node = FVector::CrossProduct(FVector(0.0, 0.0, 1.0), H);
	const double NodeMag = Node.Size();

	double Omega = 0.0;
	if (NodeMag > 1e-9)
	{
		Omega = FMath::Atan2(Node.Y, Node.X);
	}

	double OmegaArg = 0.0;
	if (E > 1e-9)
	{
		if (NodeMag > 1e-9)
		{
			OmegaArg = FMath::Acos(FMath::Clamp(FVector::DotProduct(Node / NodeMag, EVec) / E, -1.0, 1.0));
			if (FVector::DotProduct(FVector::CrossProduct(Node, EVec), H) < 0.0)
			{
				OmegaArg = TwoPi - OmegaArg;
			}
		}
		else
		{
			// Equatorial: measure from the reference X axis.
			OmegaArg = FMath::Atan2(EVec.Y, EVec.X);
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
		const FVector NodeDir = NodeMag > 1e-9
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
