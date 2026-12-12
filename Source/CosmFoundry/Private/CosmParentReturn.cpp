#include "CosmTransferPlanner.h"

#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselActor.h"

bool CosmTransferPlanner::OptimizeParentReturn(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmTransferPlan& Plan)
{
	FCosmBodyInfo Moon, Home;
	FOrbitalElements Parking, Satellite;
	FCosmBodyHandle Parent;
	if (!Plan.bTargetIsCenter || !Orbit.GetBodyInfo(Plan.OriginBody, Moon) || !Orbit.GetBodyInfo(Plan.CenterBody, Home)
		|| Moon.ParentHandle != Home.Handle || !Orbit.GetBodyElements(Moon.Handle, Satellite)
		|| !Vessel.GetOrbitElements(Parking, Parent) || Parent != Moon.Handle || Parking.SemiMajorAxisM <= 0.0
		|| Moon.GM <= 0.0 || Home.GM <= 0.0 || Moon.SOIRadiusM <= Moon.SurfaceRadiusM) { return false; }

	const double FirstSec = Plan.CreatedTimeSec + 120.0;
	const double Period = UE_DOUBLE_TWO_PI * FMath::Sqrt(FMath::Pow(Parking.SemiMajorAxisM, 3.0) / Moon.GM);
	const double DesiredPe = ParkingRadiusForBody(Home);
	const double MinPe = Home.SurfaceRadiusM + FMath::Max(Home.SafeWarpAltitudeM, Home.AtmosphereTopM + 5000.0);
	const double ReferenceSpeed = FMath::Max(Plan.VInfMps, 100.0);
	double BestCost = TNumericLimits<double>::Max();

	// For a tangential injection, the burn radius is hyperbolic periapsis.
	// Compute the exact outward crossing time from the hyperbolic anomaly.
	// At that epoch add the moon's position AND velocity in the parent's frame.
	auto TryDeparture = [&](double TimeSec, double ExcessMps)
	{
		CosmKepler::FOrbitalState Start, AtBurn, AtExit;
		if (TimeSec < FirstSec || !CosmKepler::SolveState(Parking, Moon.GM, TimeSec, Start)
			|| !CosmKepler::SolveState(Satellite, Home.GM, TimeSec, AtBurn)) { return; }
		const double R = Start.PosM.Size();
		if (R < Moon.SurfaceRadiusM + Moon.AtmosphereTopM + 5000.0 || R >= Moon.SOIRadiusM) { return; }
		const FVector Up = Start.PosM.GetSafeNormal();
		const FVector Tangent = FVector::VectorPlaneProject(Start.VelMps, Up).GetSafeNormal();
		if (Tangent.IsNearlyZero()) { return; }
		const double A = Moon.GM / FMath::Square(ExcessMps);
		const double E = 1.0 + R / A;
		const double CoshH = (Moon.SOIRadiusM / A + 1.0) / E;
		const double SinhH = FMath::Sqrt(FMath::Max(0.0, CoshH * CoshH - 1.0));
		const double ExitSec = TimeSec + (E * SinhH - FMath::Loge(CoshH + SinhH)) * A / ExcessMps;
		if (!CosmKepler::SolveState(Satellite, Home.GM, ExitSec, AtExit)) { return; }
		const double Parameter = R * (1.0 + E);
		const double C = FMath::Clamp((Parameter / Moon.SOIRadiusM - 1.0) / E, -1.0, 1.0);
		const double S = FMath::Sqrt(1.0 - C * C);
		const FVector ExitPos = AtExit.PosM + Moon.SOIRadiusM * (C * Up + S * Tangent);
		const FVector ExitVel = AtExit.VelMps + FMath::Sqrt(Moon.GM / Parameter) * ((E + C) * Tangent - S * Up);
		FCosmMissionConic Conic;
		if ((ExitPos | ExitVel) >= 0.0 || !EvaluateMissionConic(ExitPos, ExitVel, Home.GM, Conic)
			|| Conic.Eccentricity >= 1.0 || Conic.PeriapsisM < MinPe) { return; }
		const double TransferA = Conic.PeriapsisM / (1.0 - Conic.Eccentricity);
		if (Home.SOIRadiusM > 0.0 && TransferA * (1.0 + Conic.Eccentricity) >= Home.SOIRadiusM) { return; }
		const FVector Injection = Tangent * FMath::Sqrt(2.0 * Moon.GM / R + ExcessMps * ExcessMps);
		const double Burn = (Injection - Start.VelMps).Size();
		const double Capture = FMath::Sqrt(Home.GM / Conic.PeriapsisM) * (FMath::Sqrt(1.0 + Conic.Eccentricity) - 1.0);
		const double Cost = Burn + Capture + FMath::Abs(Conic.PeriapsisM - DesiredPe) / 100.0;
		if (Cost >= BestCost) { return; }
		FOrbitalElements ReturnOrbit;
		if (!CosmKepler::StateToElements(ExitPos, ExitVel, Home.GM, ExitSec, ReturnOrbit)) { return; }
		BestCost = Cost;
		Plan.DepartureTimeSec = TimeSec;
		Plan.TimeToWindowSec = TimeSec - Plan.CreatedTimeSec;
		Plan.ArrivalTimeSec = ExitSec + TimeToPeriapsisFromElements(ReturnOrbit, Home.GM, ExitSec);
		Plan.TransferDurationSec = Plan.ArrivalTimeSec - TimeSec;
		Plan.DepartureRelM = AtBurn.PosM + Start.PosM;
		Plan.DepartureRelVelMps = AtBurn.VelMps + Injection;
		Plan.ArrivalRelM = Conic.PeriapsisDir * Conic.PeriapsisM;
		Plan.OriginRadiusM = Plan.DepartureRelM.Size();
		Plan.TargetRadiusM = Conic.PeriapsisM;
		Plan.ParkingAltitudeM = Conic.PeriapsisM - Home.SurfaceRadiusM;
		Plan.TransferSemiMajorM = TransferA;
		Plan.TransferEccentricity = Conic.Eccentricity;
		Plan.TransferParameterM = Conic.PeriapsisM * (1.0 + Conic.Eccentricity);
		Plan.PlaneP = Conic.PeriapsisDir;
		Plan.PlaneNormal = Conic.Normal;
		Plan.PlaneQ = FVector::CrossProduct(Conic.Normal, Conic.PeriapsisDir);
		Plan.StartTrueAnomalyRad = FMath::Atan2(ExitPos | Plan.PlaneQ, ExitPos | Plan.PlaneP);
		Plan.EndTrueAnomalyRad = 0.0;
		Plan.VInfMps = ExcessMps;
		Plan.DepartureDeltaVMps = Burn;
		Plan.CaptureDeltaVMps = Capture;
		Plan.DeltaVMps = Burn + Capture;
	};

	double StepSec = Period / 96.0;
	for (int32 Sample = 0; Sample < 120; ++Sample)
	{
		for (double Scale : {0.25, 0.5, 0.75, 1.0, 1.25, 1.5})
		{
			TryDeparture(FirstSec + Sample * StepSec, ReferenceSpeed * Scale);
		}
	}
	if (BestCost == TNumericLimits<double>::Max()) { return false; }
	for (int32 Pass = 0; Pass < 4; ++Pass)
	{
		const double Center = Plan.DepartureTimeSec;
		StepSec *= 0.125;
		for (int32 I = -8; I <= 8; ++I) { TryDeparture(Center + I * StepSec, Plan.VInfMps); }
	}
	Plan.bOptimizedWindow = true;
	Plan.Status = FString::Printf(TEXT("Return to %s in %s · departure %.0f m/s · capture %.0f m/s · Pe %.0f km"),
		*Home.Name.ToString(), *FormatDuration(Plan.TransferDurationSec), Plan.DepartureDeltaVMps,
		Plan.CaptureDeltaVMps, Plan.ParkingAltitudeM / 1000.0);
	return true;
}
