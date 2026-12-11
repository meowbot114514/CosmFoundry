#include "CosmTransferPlanner.h"
#include "CosmEncounterWindow.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselActor.h"

namespace
{
	bool RefineParkingDeparture(const FOrbitalElements& Parking, const FOrbitalElements& From, const FOrbitalElements& To,
		const FCosmBodyInfo& Origin, double CenterGM, const CosmEncounterWindow::FSearch& Bounds, CosmEncounterWindow::FWindow& Window)
	{
		const double Period = UE_DOUBLE_TWO_PI * FMath::Sqrt(FMath::Pow(Parking.SemiMajorAxisM, 3.0) / Origin.GM);
		const double Arrival = Window.DepartureSec + Window.DurationSec;
		const double MinPe = Origin.SurfaceRadiusM + Origin.AtmosphereTopM + 5000.0;
		double Center = Window.DepartureSec, Step = Period / 48.0, BestCost = TNumericLimits<double>::Max();
		for (const int32 HalfSteps : {32, 8})
		{
			for (int32 I = -HalfSteps; I <= HalfSteps; ++I)
			{
				const double Departure = Center + Step * I, Duration = Arrival - Departure;
				if (Departure < Bounds.EarliestDepartureSec || Departure > Bounds.LatestDepartureSec
					|| Duration < Bounds.MinDurationSec || Duration > Bounds.MaxDurationSec) { continue; }
				auto Fixed = Bounds;
				Fixed.EarliestDepartureSec = Fixed.LatestDepartureSec = Departure;
				Fixed.MinDurationSec = Fixed.MaxDurationSec = Duration;
				CosmKepler::FOrbitalState Local;
				CosmEncounterWindow::FWindow Trial;
				FVector Escape;
				if (!CosmKepler::SolveState(Parking, Origin.GM, Departure, Local)
					|| !CosmEncounterWindow::Find(From, To, CenterGM, Fixed, Trial)
					|| !CosmEncounterWindow::EscapeVelocity(Local, Origin.GM, Trial.DepartureVelocityMps - Trial.Origin.VelMps, MinPe, Escape)) { continue; }
				Trial.DepartureCostMps = FVector::Dist(Escape, Local.VelMps);
				if (Trial.TotalCostMps() < BestCost) { BestCost = Trial.TotalCostMps(); Window = Trial; }
			}
			if (BestCost == TNumericLimits<double>::Max()) { return false; }
			Center = Window.DepartureSec;
			Step /= 8.0;
		}
		return true;
	}
}

bool CosmTransferPlanner::OptimizeSiblingWindow(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmTransferPlan& Plan)
{
	FOrbitalElements From, To;
	FCosmBodyInfo Center, Origin, Target;
	if (!Plan.bValid || !Plan.bEscapeOrigin || Plan.bTargetIsCenter || !Orbit.GetBodyElements(Plan.OriginBody, From)
		|| !Orbit.GetBodyElements(Plan.TargetBody, To) || !Orbit.GetBodyInfo(Plan.CenterBody, Center)
		|| !Orbit.GetBodyInfo(Plan.OriginBody, Origin) || !Orbit.GetBodyInfo(Plan.TargetBody, Target)
		|| From.SemiMajorAxisM <= 0.0 || To.SemiMajorAxisM <= 0.0 || Center.GM <= 0.0) { return false; }
	double ParkingRadius = ParkingRadiusForBody(Origin);
	FVector P, V;
	if (Vessel.GetVelocityReferenceBody() == Origin.Handle && Vessel.GetBodyRelativeState(Origin.Handle, P, V)) { ParkingRadius = P.Size(); }
	const double MotionFrom = FMath::Sqrt(Center.GM / FMath::Pow(From.SemiMajorAxisM, 3.0));
	const double MotionTo = FMath::Sqrt(Center.GM / FMath::Pow(To.SemiMajorAxisM, 3.0));
	const double Period = UE_DOUBLE_TWO_PI / MotionFrom;
	const double Synodic = UE_DOUBLE_TWO_PI / FMath::Max(FMath::Abs(MotionFrom - MotionTo), MotionFrom * 0.1);
	CosmEncounterWindow::FSearch Bounds;
	Bounds.EarliestDepartureSec = Plan.CreatedTimeSec + 120.0;
	Bounds.LatestDepartureSec = Bounds.EarliestDepartureSec + FMath::Min(Synodic, 10.0 * Period);
	Bounds.MinDurationSec = Plan.TransferDurationSec * 0.55;
	Bounds.MaxDurationSec = Plan.TransferDurationSec * 1.65;
	Bounds.MinimumPeriapsisM = FMath::Max(Center.SurfaceRadiusM + Center.AtmosphereTopM, Center.VisualRadiusM);
	Bounds.DepartureParkingMps = FMath::Sqrt(Origin.GM / ParkingRadius);
	Bounds.ArrivalParkingMps = FMath::Sqrt(Target.GM / ParkingRadiusForBody(Target));
	CosmEncounterWindow::FWindow Best;
	FCosmMissionConic Conic;
	if (!CosmEncounterWindow::Find(From, To, Center.GM, Bounds, Best)) { return false; }
	FOrbitalElements Parking;
	FCosmBodyHandle ParkingBody;
	if (Vessel.GetOrbitElements(Parking, ParkingBody) && ParkingBody == Origin.Handle && Parking.SemiMajorAxisM > 0.0
		&& !RefineParkingDeparture(Parking, From, To, Origin, Center.GM, Bounds, Best)) { return false; }
	if (!EvaluateMissionConic(Best.Origin.PosM, Best.DepartureVelocityMps, Center.GM, Conic) || Conic.Eccentricity >= 1.0)
	{
		return false;
	}
	Plan.bOptimizedWindow = true;
	Plan.DepartureTimeSec = Best.DepartureSec;
	Plan.TimeToWindowSec = Best.DepartureSec - Plan.CreatedTimeSec;
	Plan.ArrivalTimeSec = Best.DepartureSec + Best.DurationSec;
	Plan.TransferDurationSec = Best.DurationSec;
	Plan.DepartureRelM = Best.Origin.PosM;
	Plan.DepartureRelVelMps = Best.DepartureVelocityMps;
	Plan.ArrivalRelM = Best.Destination.PosM;
	Plan.OriginRadiusM = Best.Origin.PosM.Size();
	Plan.TargetRadiusM = Best.Destination.PosM.Size();
	Plan.TransferEccentricity = Conic.Eccentricity;
	Plan.TransferSemiMajorM = Conic.PeriapsisM / (1.0 - Conic.Eccentricity);
	Plan.TransferParameterM = Conic.PeriapsisM * (1.0 + Conic.Eccentricity);
	Plan.PlaneNormal = Conic.Normal;
	Plan.PlaneP = Conic.PeriapsisDir;
	Plan.PlaneQ = FVector::CrossProduct(Conic.Normal, Plan.PlaneP);
	Plan.StartTrueAnomalyRad = FMath::Atan2(Plan.DepartureRelM | Plan.PlaneQ, Plan.DepartureRelM | Plan.PlaneP);
	const double EndAnomaly = FMath::Atan2(Plan.ArrivalRelM | Plan.PlaneQ, Plan.ArrivalRelM | Plan.PlaneP);
	Plan.EndTrueAnomalyRad = Plan.StartTrueAnomalyRad + WrapPositiveAngle(EndAnomaly - Plan.StartTrueAnomalyRad);
	CosmKepler::FOrbitalState TargetAtDeparture;
	if (CosmKepler::SolveState(To, Center.GM, Best.DepartureSec, TargetAtDeparture))
	{
		const FVector A = Best.Origin.PosM.GetSafeNormal(), B = TargetAtDeparture.PosM.GetSafeNormal();
		Plan.RequiredPhaseDeg = FMath::RadiansToDegrees(WrapPositiveAngle(FMath::Atan2(FVector::CrossProduct(A, B) | Conic.Normal, A | B)));
	}
	Plan.VInfMps = (Best.DepartureVelocityMps - Best.Origin.VelMps).Size();
	Plan.DepartureDeltaVMps = Best.DepartureCostMps;
	Plan.CaptureDeltaVMps = Best.ArrivalCostMps;
	Plan.DeltaVMps = Best.TotalCostMps();
	Plan.Status = FString::Printf(TEXT("%s → %s · optimized window +%s · flight %s · escape %.2f + capture %.2f km/s"),
		*Plan.OriginName, *Plan.TargetName, *FormatDuration(Plan.TimeToWindowSec), *FormatDuration(Best.DurationSec),
		Best.DepartureCostMps / 1000.0, Best.ArrivalCostMps / 1000.0);
	return true;
}
