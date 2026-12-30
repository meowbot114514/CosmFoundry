#include "CosmMapOrbitMath.h"

#include "CosmKepler.h"

namespace
{
	double ScreenRadiusPx(
		double RadiusM,
		double CameraDistanceCm,
		double ViewHeightPx,
		double FieldOfViewDeg,
		double MapScale)
	{
		if (!(RadiusM > 0.0) || !(CameraDistanceCm > 0.0) || !(ViewHeightPx > 0.0)
			|| !(FieldOfViewDeg > 0.0) || !(MapScale > 0.0))
		{
			return 0.0;
		}
		const double ToMapCm = MapScale * 100.0;
		const double FovRad = FMath::DegreesToRadians(FMath::Clamp(FieldOfViewDeg, 5.0, 170.0));
		const double FocalPx = ViewHeightPx / (2.0 * FMath::Tan(FovRad * 0.5));
		return RadiusM * ToMapCm / CameraDistanceCm * FocalPx;
	}

	double OrbitPeriodSec(const FOrbitalElements& Elements, double GM)
	{
		if (!(GM > 0.0) || !(Elements.SemiMajorAxisM > 0.0)
			|| Elements.Eccentricity < 0.0 || Elements.Eccentricity >= 1.0
			|| !FMath::IsFinite(Elements.SemiMajorAxisM))
		{
			return 0.0;
		}
		const double A3 = Elements.SemiMajorAxisM * Elements.SemiMajorAxisM
			* Elements.SemiMajorAxisM;
		return 2.0 * UE_DOUBLE_PI * FMath::Sqrt(A3 / GM);
	}

	double OrbitCharacteristicSec(const FOrbitalElements& Elements, double GM)
	{
		if (!(GM > 0.0) || !FMath::IsFinite(Elements.SemiMajorAxisM)
			|| FMath::Abs(Elements.SemiMajorAxisM) <= 0.0)
		{
			return 0.0;
		}
		const double AbsA = FMath::Abs(Elements.SemiMajorAxisM);
		return 2.0 * UE_DOUBLE_PI * FMath::Sqrt(AbsA * AbsA * AbsA / GM);
	}

	double DistanceAt(
		const FOrbitalElements& VesselOrbit,
		const FOrbitalElements& TargetOrbit,
		double CentralGM,
		double TimeSec,
		CosmKepler::FOrbitalState* OutVessel = nullptr,
		CosmKepler::FOrbitalState* OutTarget = nullptr)
	{
		CosmKepler::FOrbitalState Vessel, Target;
		if (!CosmKepler::SolveState(VesselOrbit, CentralGM, TimeSec, Vessel)
			|| !CosmKepler::SolveState(TargetOrbit, CentralGM, TimeSec, Target))
		{
			return TNumericLimits<double>::Max();
		}
		if (OutVessel) { *OutVessel = Vessel; }
		if (OutTarget) { *OutTarget = Target; }
		return (Vessel.PosM - Target.PosM).Size();
	}

	double AsinhSafe(double X)
	{
		const double AX = FMath::Abs(X);
		const double R = FMath::Loge(AX + FMath::Sqrt(AX * AX + 1.0));
		return X < 0.0 ? -R : R;
	}
}

namespace CosmMapOrbit
{
	FApsides DescribeApsides(const FOrbitalElements& Elements, double SurfaceRadiusM)
	{
		FApsides Out;
		const double A = Elements.SemiMajorAxisM;
		const double E = Elements.Eccentricity;
		if (!FMath::IsFinite(A) || !FMath::IsFinite(E) || E < 0.0
			|| !FMath::IsFinite(Elements.InclinationDeg)
			|| !FMath::IsFinite(Elements.AscendingNodeDeg)
			|| !FMath::IsFinite(Elements.ArgPeriapsisDeg))
		{
			return Out;
		}
		if (A > 0.0 && E < 1.0)
		{
			Out.PeriapsisRadiusM = A * (1.0 - E);
			Out.ApoapsisRadiusM = A * (1.0 + E);
		}
		else if (A < 0.0 && E > 1.0)
		{
			Out.PeriapsisRadiusM = FMath::Abs(A) * (E - 1.0);
			Out.ApoapsisRadiusM = 0.0;
		}
		else
		{
			return Out;
		}
		const FQuat Plane = FQuat(FVector(0.0, 0.0, 1.0), FMath::DegreesToRadians(Elements.AscendingNodeDeg))
			* FQuat(FVector(1.0, 0.0, 0.0), FMath::DegreesToRadians(Elements.InclinationDeg))
			* FQuat(FVector(0.0, 0.0, 1.0), FMath::DegreesToRadians(Elements.ArgPeriapsisDeg));
		Out.PeriapsisDir = Plane.RotateVector(FVector(1.0, 0.0, 0.0)).GetSafeNormal();
		Out.ApoapsisDir = -Out.PeriapsisDir;
		Out.PeriapsisAltM = Out.PeriapsisRadiusM - SurfaceRadiusM;
		Out.ApoapsisAltM = Out.ApoapsisRadiusM - SurfaceRadiusM;
		Out.bValid = true;
		return Out;
	}

	int32 OrbitSegments(
		double SemiMajorAxisM,
		double Eccentricity,
		double CameraDistanceCm,
		double ViewHeightPx,
		double FieldOfViewDeg,
		double MapScale,
		int32 MinSegments,
		int32 MaxSegments)
	{
		const int32 MinSeg = FMath::Max(8, MinSegments);
		const int32 MaxSeg = FMath::Max(MinSeg, MaxSegments);
		const double Radius = FMath::Abs(SemiMajorAxisM);
		const double E = FMath::Clamp(Eccentricity, 0.0, 0.99);
		const double Rpx = ScreenRadiusPx(
			Radius, CameraDistanceCm, ViewHeightPx, FieldOfViewDeg, MapScale);
		const double Raw = 32.0 + 6.0 * FMath::Sqrt(FMath::Max(Rpx, 1.0)) + 96.0 * E;
		return FMath::Clamp(FMath::RoundToInt(Raw), MinSeg, MaxSeg);
	}

	int32 HyperbolaSegments(
		double Eccentricity,
		double PeriapsisM,
		double MaxRadiusM,
		double CameraDistanceCm,
		double ViewHeightPx,
		double FieldOfViewDeg,
		double MapScale,
		int32 MinSegments,
		int32 MaxSegments)
	{
		const int32 MinSeg = FMath::Max(8, MinSegments);
		const int32 MaxSeg = FMath::Max(MinSeg, MaxSegments);
		const double E = FMath::Max(Eccentricity, 1.0);
		const double Rpx = ScreenRadiusPx(
			FMath::Max(MaxRadiusM, PeriapsisM),
			CameraDistanceCm, ViewHeightPx, FieldOfViewDeg, MapScale);
		const double Raw = 48.0 + 5.0 * FMath::Sqrt(FMath::Max(Rpx, 1.0))
			+ 40.0 * FMath::Min(E - 1.0, 4.0);
		return FMath::Clamp(FMath::RoundToInt(Raw), MinSeg, MaxSeg);
	}

	int32 ArcSegments(
		double SpanRadians,
		double RepresentativeRadiusM,
		double CameraDistanceCm,
		double ViewHeightPx,
		double FieldOfViewDeg,
		double MapScale,
		int32 MinSegments,
		int32 MaxSegments)
	{
		const int32 MinSeg = FMath::Max(8, MinSegments);
		const int32 MaxSeg = FMath::Max(MinSeg, MaxSegments);
		const double Span = FMath::Clamp(SpanRadians, 0.0, 2.0 * UE_DOUBLE_PI);
		const double Full = static_cast<double>(OrbitSegments(
			RepresentativeRadiusM, 0.75, CameraDistanceCm, ViewHeightPx,
			FieldOfViewDeg, MapScale, 48, 512));
		const double Raw = Full * FMath::Clamp(Span / (2.0 * UE_DOUBLE_PI), 0.08, 1.0);
		return FMath::Clamp(FMath::RoundToInt(Raw), MinSeg, MaxSeg);
	}

	bool SampleHyperbola(
		const FVector& RelPosM,
		const FVector& RelVelMps,
		double ParentGM,
		double MaxRadiusM,
		int32 Segments,
		TArray<FVector>& OutPoints,
		double& OutEccentricity,
		double& OutVInfMps,
		double* OutPeriapsisM)
	{
		OutPoints.Reset();
		OutEccentricity = 0.0;
		OutVInfMps = 0.0;
		if (OutPeriapsisM) { *OutPeriapsisM = 0.0; }
		if (!(ParentGM > 0.0) || Segments < 8)
		{
			return false;
		}

		const FVector H = FVector::CrossProduct(RelPosM, RelVelMps);
		const double HMag = H.Size();
		const double R = RelPosM.Size();
		if (HMag < 1.0 || R < 1.0)
		{
			return false;
		}

		const FVector Hhat = H / HMag;
		const FVector EccVec =
			FVector::CrossProduct(RelVelMps, H) / ParentGM - RelPosM.GetSafeNormal();
		const double Ecc = EccVec.Size();
		if (Ecc <= 1.000001 || !FMath::IsFinite(Ecc))
		{
			return false;
		}

		const FVector Phat = EccVec / Ecc;
		const FVector Qhat = FVector::CrossProduct(Hhat, Phat).GetSafeNormal();
		if (Qhat.IsNearlyZero())
		{
			return false;
		}
		const double P = HMag * HMag / ParentGM;
		const double NuInf = FMath::Acos(FMath::Clamp(-1.0 / Ecc, -1.0, 1.0));
		const double SafeMaxR = FMath::Max(MaxRadiusM, R * 1.5);
		const double CosLimit = FMath::Clamp((P / SafeMaxR - 1.0) / Ecc, -1.0, 1.0);
		const double NuLimit = FMath::Min(NuInf * 0.998, FMath::Acos(CosLimit));
		if (NuLimit <= 0.0)
		{
			return false;
		}

		OutEccentricity = Ecc;
		OutVInfMps = FMath::Sqrt(FMath::Max(
			RelVelMps.SizeSquared() - 2.0 * ParentGM / R, 0.0));
		if (OutPeriapsisM)
		{
			*OutPeriapsisM = P / (1.0 + Ecc);
		}
		OutPoints.Reserve(Segments + 1);
		for (int32 Index = 0; Index <= Segments; ++Index)
		{
			const double Nu = -NuLimit + (2.0 * NuLimit)
				* static_cast<double>(Index) / Segments;
			const double Radius = P / (1.0 + Ecc * FMath::Cos(Nu));
			if (!FMath::IsFinite(Radius) || Radius <= 0.0)
			{
				continue;
			}
			OutPoints.Add((Phat * FMath::Cos(Nu) + Qhat * FMath::Sin(Nu)) * Radius);
		}
		return OutPoints.Num() >= 2;
	}

	bool EscapeToRadius(
		const FOrbitalElements& Elements,
		double ParentGM,
		double TargetRadiusM,
		double FromTimeSec,
		FEscapeExitState& Out)
	{
		Out = FEscapeExitState();
		if (!(ParentGM > 0.0) || !(TargetRadiusM > 1.0)
			|| !FMath::IsFinite(FromTimeSec)
			|| !FMath::IsFinite(Elements.SemiMajorAxisM)
			|| !FMath::IsFinite(Elements.Eccentricity)
			|| Elements.Eccentricity <= 1.000001
			|| Elements.SemiMajorAxisM >= 0.0)
		{
			return false;
		}

		CosmKepler::FOrbitalState Now;
		if (!CosmKepler::SolveState(Elements, ParentGM, FromTimeSec, Now)
			|| Now.PosM.SizeSquared() < 1.0)
		{
			return false;
		}
		const double RNow = Now.PosM.Size();
		const double RadialNow = FVector::DotProduct(Now.PosM, Now.VelMps);
		if (RNow >= TargetRadiusM && RadialNow >= 0.0)
		{
			Out.bValid = true;
			Out.ExitTimeSec = FromTimeSec;
			Out.RelPosM = Now.PosM;
			Out.RelVelMps = Now.VelMps;
			return true;
		}

		const FVector H = FVector::CrossProduct(Now.PosM, Now.VelMps);
		const double HMag = H.Size();
		if (HMag < 1.0)
		{
			return false;
		}
		const FVector EccVec =
			FVector::CrossProduct(Now.VelMps, H) / ParentGM - Now.PosM.GetSafeNormal();
		const double Ecc = EccVec.Size();
		if (Ecc <= 1.000001 || !FMath::IsFinite(Ecc))
		{
			return false;
		}
		const FVector Hhat = H / HMag;
		const FVector Phat = EccVec / Ecc;
		const FVector Qhat = FVector::CrossProduct(Hhat, Phat).GetSafeNormal();
		if (Qhat.IsNearlyZero())
		{
			return false;
		}
		const double P = HMag * HMag / ParentGM;
		const double Periapsis = P / (1.0 + Ecc);
		if (TargetRadiusM <= Periapsis)
		{
			return false;
		}
		const double CosNu = FMath::Clamp((P / TargetRadiusM - 1.0) / Ecc, -1.0, 1.0);
		const double NuExit = FMath::Acos(CosNu);
		const double Denom = 1.0 + Ecc * FMath::Cos(NuExit);
		if (Denom <= 1.0e-9)
		{
			return false;
		}
		const double SinhH = FMath::Sqrt(Ecc * Ecc - 1.0) * FMath::Sin(NuExit) / Denom;
		const double HAnom = AsinhSafe(SinhH);
		const double MExit = Ecc * FMath::Sinh(HAnom) - HAnom;

		const double AbsA = FMath::Abs(Elements.SemiMajorAxisM);
		const double MeanMotion = FMath::Sqrt(ParentGM / (AbsA * AbsA * AbsA));
		if (!(MeanMotion > 0.0) || !FMath::IsFinite(MExit))
		{
			return false;
		}
		double ExitTimeSec = Elements.EpochTimeSec
			+ (MExit - Elements.MeanAnomalyAtEpoch) / MeanMotion;
		if (!FMath::IsFinite(ExitTimeSec))
		{
			return false;
		}
		// The conic is only meaningful once the burn/capture happened. If the
		// exit crossing lies before the requested epoch, fall back to the
		// current state when it is already on the outbound leg; otherwise the
		// requested window is inconsistent.
		if (ExitTimeSec < FromTimeSec)
		{
			if (RNow >= TargetRadiusM && RadialNow >= 0.0)
			{
				ExitTimeSec = FromTimeSec;
			}
			else if (MExit <= Elements.MeanAnomalyAtEpoch
				+ MeanMotion * (FromTimeSec - Elements.EpochTimeSec))
			{
				return false;
			}
		}

		const FVector Direction = (Phat * FMath::Cos(NuExit) + Qhat * FMath::Sin(NuExit)).GetSafeNormal();
		const double SpeedScale = FMath::Sqrt(ParentGM / P);
		const FVector ExitVel = (Phat * (-FMath::Sin(NuExit)) + Qhat * (Ecc + FMath::Cos(NuExit)))
			* SpeedScale;
		if (!FMath::IsFinite(ExitVel.X) || Direction.IsNearlyZero())
		{
			return false;
		}
		Out.bValid = true;
		Out.ExitTimeSec = ExitTimeSec;
		Out.RelPosM = Direction * TargetRadiusM;
		Out.RelVelMps = ExitVel;
		return true;
	}

	bool ClosestApproach(
		const FOrbitalElements& VesselOrbit,
		const FOrbitalElements& TargetOrbit,
		double CentralGM,
		double StartSec,
		double HorizonSec,
		int32 Samples,
		FClosestApproach& Out)
	{
		Out = FClosestApproach();
		if (!(CentralGM > 0.0) || !FMath::IsFinite(StartSec)
			|| !(HorizonSec > 0.0) || !FMath::IsFinite(HorizonSec))
		{
			return false;
		}
		const int32 Count = FMath::Clamp(Samples, 16, 1024);
		double BestDistance = TNumericLimits<double>::Max();
		double BestTime = StartSec;
		int32 BestIndex = INDEX_NONE;
		for (int32 Index = 0; Index <= Count; ++Index)
		{
			const double TimeSec = StartSec + HorizonSec * static_cast<double>(Index) / Count;
			const double Distance = DistanceAt(VesselOrbit, TargetOrbit, CentralGM, TimeSec);
			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				BestTime = TimeSec;
				BestIndex = Index;
			}
		}
		if (BestIndex == INDEX_NONE || !FMath::IsFinite(BestDistance))
		{
			return false;
		}

		const double Step = HorizonSec / Count;
		double Lo = FMath::Max(StartSec, BestTime - Step);
		double Hi = FMath::Min(StartSec + HorizonSec, BestTime + Step);
		for (int32 Iter = 0; Iter < 28; ++Iter)
		{
			const double M1 = Lo + (Hi - Lo) / 3.0;
			const double M2 = Hi - (Hi - Lo) / 3.0;
			const double D1 = DistanceAt(VesselOrbit, TargetOrbit, CentralGM, M1);
			const double D2 = DistanceAt(VesselOrbit, TargetOrbit, CentralGM, M2);
			if (D1 <= D2) { Hi = M2; }
			else { Lo = M1; }
		}
		const double RefinedTime = 0.5 * (Lo + Hi);
		CosmKepler::FOrbitalState Vessel, Target;
		const double RefinedDistance = DistanceAt(
			VesselOrbit, TargetOrbit, CentralGM, RefinedTime, &Vessel, &Target);
		if (!(RefinedDistance < TNumericLimits<double>::Max() * 0.5))
		{
			return false;
		}
		// Keep the coarse minimum if the local refinement produced a worse
		// sample (can happen when a sample is invalid near a conic boundary).
		if (RefinedDistance > BestDistance)
		{
			if (!CosmKepler::SolveState(VesselOrbit, CentralGM, BestTime, Vessel)
				|| !CosmKepler::SolveState(TargetOrbit, CentralGM, BestTime, Target))
			{
				return false;
			}
			Out.bValid = true;
			Out.TimeSec = BestTime;
			Out.DistanceM = BestDistance;
		}
		else
		{
			Out.bValid = true;
			Out.TimeSec = RefinedTime;
			Out.DistanceM = RefinedDistance;
		}
		Out.VesselRelM = Vessel.PosM;
		Out.VesselVelMps = Vessel.VelMps;
		Out.TargetRelM = Target.PosM;
		Out.TargetVelMps = Target.VelMps;
		return true;
	}

	double ClosestApproachHorizonSec(
		const FOrbitalElements& VesselOrbit,
		const FOrbitalElements& TargetOrbit,
		double CentralGM,
		double StartSec,
		double MinHorizonSec,
		double MaxHorizonSec)
	{
		(void)StartSec;
		const double MinH = FMath::Max(MinHorizonSec, 1.0);
		const double MaxH = FMath::Max(MinH, MaxHorizonSec);
		const double VesselPeriod = OrbitPeriodSec(VesselOrbit, CentralGM);
		const double TargetPeriod = OrbitPeriodSec(TargetOrbit, CentralGM);
		double Horizon = FMath::Max(VesselPeriod, TargetPeriod);
		if (Horizon <= 0.0)
		{
			const double VesselChar = OrbitCharacteristicSec(VesselOrbit, CentralGM);
			const double TargetChar = OrbitCharacteristicSec(TargetOrbit, CentralGM);
			Horizon = FMath::Max(VesselChar, TargetChar);
		}
		if (!(Horizon > 0.0) || !FMath::IsFinite(Horizon))
		{
			Horizon = MinH;
		}
		return FMath::Clamp(Horizon, MinH, MaxH);
	}

	bool EncounterWithBody(
		const FOrbitalElements& VesselOrbit,
		const FOrbitalElements& BodyOrbit,
		double CentralGM,
		double StartSec,
		double HorizonSec,
		double BodyGM,
		double BodySurfaceRadiusM,
		double BodySoiRadiusM,
		int32 Samples,
		FEncounter& Out)
	{
		Out = FEncounter();
		FClosestApproach Closest;
		return BodyGM > 0.0 && ClosestApproach(
			VesselOrbit, BodyOrbit, CentralGM, StartSec, HorizonSec, Samples, Closest)
			&& ClassifyEncounter(Closest, BodyGM, BodySurfaceRadiusM, BodySoiRadiusM, Out);
	}

	bool ClassifyEncounter(const FClosestApproach& Closest, double BodyGM, double BodySurfaceRadiusM,
		double BodySoiRadiusM, FEncounter& Out)
	{
		Out = FEncounter();
		const double SoiRadiusM = BodySoiRadiusM > 0.0
			? BodySoiRadiusM : FMath::Max(BodySurfaceRadiusM * 2.0, 1000.0);
		if (!Closest.bValid || !(BodyGM > 0.0) || Closest.DistanceM > SoiRadiusM)
		{
			return false;
		}
		const FVector RelPosM = Closest.VesselRelM - Closest.TargetRelM;
		const FVector RelVelMps = Closest.VesselVelMps - Closest.TargetVelMps;
		if (RelPosM.SizeSquared() < 1.0)
		{
			return false;
		}
		FOrbitalElements RelativeElements;
		if (!CosmKepler::StateToElements(
			RelPosM, RelVelMps, BodyGM, Closest.TimeSec, RelativeElements))
		{
			return false;
		}
		const double Eccentricity = RelativeElements.Eccentricity;
		const double HMag = FVector::CrossProduct(RelPosM, RelVelMps).Size();
		const double ParameterM = HMag * HMag / BodyGM;
		const double PeriapsisRadiusM = ParameterM / FMath::Max(1.0 + Eccentricity, 1.0e-9);
		const double SpecificEnergy = 0.5 * RelVelMps.SizeSquared() - BodyGM / RelPosM.Size();
		Out.bValid = true;
		Out.bCapture = SpecificEnergy < 0.0 && Eccentricity < 1.0;
		Out.bImpact = PeriapsisRadiusM < BodySurfaceRadiusM;
		Out.TimeSec = Closest.TimeSec;
		Out.DistanceM = Closest.DistanceM;
		Out.Eccentricity = Eccentricity;
		Out.VInfMps = FMath::Sqrt(FMath::Max(
			2.0 * FMath::Max(SpecificEnergy, 0.0), 0.0));
		Out.PeriapsisRadiusM = PeriapsisRadiusM;
		Out.PeriapsisAltM = PeriapsisRadiusM - BodySurfaceRadiusM;
		Out.VesselRelM = Closest.VesselRelM;
		Out.TargetRelM = Closest.TargetRelM;
		Out.RelPosM = RelPosM;
		Out.RelVelMps = RelVelMps;
		Out.RelativeElements = RelativeElements;
		return true;
	}

	double ClosestOrbitOccurrence(
		double PhaseTimeSec,
		double ReferenceTimeSec,
		double PeriodSec,
		double MinTimeSec,
		double MaxTimeSec)
	{
		double Occurrence = PhaseTimeSec;
		if (PeriodSec > 0.0 && FMath::IsFinite(PeriodSec)
			&& FMath::IsFinite(ReferenceTimeSec) && FMath::IsFinite(PhaseTimeSec))
		{
			Occurrence += FMath::RoundToDouble(
				(ReferenceTimeSec - PhaseTimeSec) / PeriodSec) * PeriodSec;
		}
		const double Lower = FMath::Min(MinTimeSec, MaxTimeSec);
		const double Upper = FMath::Max(MinTimeSec, MaxTimeSec);
		return FMath::Clamp(Occurrence, Lower, Upper);
	}
}
