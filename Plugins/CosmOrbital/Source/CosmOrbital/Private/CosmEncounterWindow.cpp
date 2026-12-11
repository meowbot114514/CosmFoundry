#include "CosmEncounterWindow.h"
#include "CosmLambert.h"

namespace
{
	double ParkingImpulse(double ExcessSquared, double CircularMps)
	{
		return FMath::Sqrt(ExcessSquared + 2.0 * CircularMps * CircularMps) - CircularMps;
	}
}

bool CosmEncounterWindow::Find(const FOrbitalElements& From, const FOrbitalElements& To, double ParentGM,
	const FSearch& Range, FWindow& Out)
{
	if (!(ParentGM > 0.0 && Range.EarliestDepartureSec <= Range.LatestDepartureSec && Range.MinDurationSec > 1.0
		&& Range.MaxDurationSec >= Range.MinDurationSec && Range.MinimumPeriapsisM >= 0.0
		&& Range.DepartureParkingMps >= 0.0 && Range.ArrivalParkingMps >= 0.0)) { return false; }
	double BestCost = TNumericLimits<double>::Max();
	double FirstDep = Range.EarliestDepartureSec, LastDep = Range.LatestDepartureSec;
	double Shortest = Range.MinDurationSec, Longest = Range.MaxDurationSec;
	// The first grid covers the requested window. Each refinement spans one cell on either side of the current best.
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		const int32 DepSteps = Pass == 0 ? 24 : 8;
		const int32 TofSteps = Pass == 0 ? 16 : 8;
		const double DDep = (LastDep - FirstDep) / DepSteps, DTof = (Longest - Shortest) / TofSteps;
		for (int32 D = 0; D <= (DDep > 0.0 ? DepSteps : 0); ++D)
		{
			const double Dep = FirstDep + DDep * D;
			CosmKepler::FOrbitalState Origin;
			if (!CosmKepler::SolveState(From, ParentGM, Dep, Origin)) { continue; }
			const FVector Normal = FVector::CrossProduct(Origin.PosM, Origin.VelMps).GetSafeNormal();
			for (int32 T = 0; T <= (DTof > 0.0 ? TofSteps : 0); ++T)
			{
				const double Duration = Shortest + T * DTof;
				CosmKepler::FOrbitalState Dest;
				if (!CosmKepler::SolveState(To, ParentGM, Dep + Duration, Dest)) { continue; }
				const FVector U = Origin.PosM.GetSafeNormal(), V = Dest.PosM.GetSafeNormal();
				const FVector Cross = FVector::CrossProduct(U, V);
				double Angle = FMath::Atan2(Cross.Size(), U | V);
				if ((Cross | Normal) < 0.0) { Angle = UE_DOUBLE_TWO_PI - Angle; }
				FVector V1, V2;
				if (!CosmLambert::LambertVelocities(Origin.PosM, Dest.PosM, Duration, ParentGM, Angle, V1, V2)) { continue; }
				const double Dv1 = ParkingImpulse((V1 - Origin.VelMps).SizeSquared(), Range.DepartureParkingMps);
				const double Dv2 = ParkingImpulse((V2 - Dest.VelMps).SizeSquared(), Range.ArrivalParkingMps);
				if (Dv1 + Dv2 >= BestCost) { continue; }
				FOrbitalElements Transfer;
				if (!CosmKepler::StateToElements(Origin.PosM, V1, ParentGM, Dep, Transfer) || Transfer.SemiMajorAxisM <= 0.0
					|| Transfer.SemiMajorAxisM * (1.0 - Transfer.Eccentricity) < Range.MinimumPeriapsisM) { continue; }
				BestCost = Dv1 + Dv2;
				Out = {Dep, Duration, Origin, Dest, V1, V2, Dv1, Dv2};
			}
		}
		if (BestCost == TNumericLimits<double>::Max()) { return false; }
		if (DDep == 0.0 && DTof == 0.0) { break; }
		FirstDep = FMath::Max(Range.EarliestDepartureSec, Out.DepartureSec - DDep);
		LastDep = FMath::Min(Range.LatestDepartureSec, Out.DepartureSec + DDep);
		Shortest = FMath::Max(Range.MinDurationSec, Out.DurationSec - DTof);
		Longest = FMath::Min(Range.MaxDurationSec, Out.DurationSec + DTof);
	}
	return true;
}

bool CosmEncounterWindow::EscapeVelocity(const CosmKepler::FOrbitalState& Parking, double GM, const FVector& ExcessMps,
	double MinimumPeriapsisM, FVector& OutVelocityMps)
{
	const double R = Parking.PosM.Size(), Excess = ExcessMps.Size();
	if (!(GM > 0.0 && R > 1.0 && Excess > 0.01 && R >= MinimumPeriapsisM)) { return false; }
	const FVector Up = Parking.PosM / R, Outgoing = ExcessMps / Excess;
	const double Cos = FMath::Clamp(Up | Outgoing, -1.0, 1.0);
	const FVector Across = Outgoing - Cos * Up;
	const double Sin = Across.Size();
	if (Sin < 1.e-8) { return false; }
	const FVector Tangent = Across / Sin;
	// At infinity e = (v_inf x h)/mu - r_hat. At departure p/r = 1 + e.r_hat,
	// so h^2 - r*v_inf*sin(theta)*h - mu*r*(1-cos(theta)) = 0 for signed h.
	const double Linear = R * Excess * Sin;
	const double Constant = GM * R * (1.0 - Cos);
	const double PositiveH = 0.5 * (Linear + FMath::Sqrt(Linear * Linear + 4.0 * Constant));
	double BestSquared = TNumericLimits<double>::Max();
	for (const double H : {PositiveH, -Constant / PositiveH})
	{
		if (FMath::Abs(H) < 1.0) { continue; }
		const double Eccentricity = FMath::Sqrt(1.0 + FMath::Square(Excess * H / GM));
		if (H * H / (GM * (1.0 + Eccentricity)) < MinimumPeriapsisM) { continue; }
		const FVector V = (Excess * Cos + GM * Sin / H) * Up + (H / R) * Tangent;
		const double CostSquared = (V - Parking.VelMps).SizeSquared();
		if (CostSquared < BestSquared) { BestSquared = CostSquared; OutVelocityMps = V; }
	}
	return BestSquared < TNumericLimits<double>::Max();
}
