#include "CosmTransferCandidates.h"

#include "CosmArchTrace.h"
#include "CosmEncounterWindow.h"
#include "CosmKepler.h"
#include "CosmLambert.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTransferPlanner.h"
#include "CosmVesselActor.h"

namespace
{
	using namespace CosmTransferPlanner;

	double AvailableDeltaVMps(const AVessel& Vessel)
	{
		const double FuelKg = Vessel.GetTotalActiveFuelKg();
		const double WetKg = Vessel.GetWetMassKg();
		const double DryKg = WetKg - FuelKg;
		const double IspSec = Vessel.IspSec > 1.0 ? Vessel.IspSec : 300.0;
		if (FuelKg <= 0.0 || DryKg <= 1.0)
		{
			return 0.0;
		}
		return IspSec * 9.80665 * FMath::Loge(WetKg / DryKg);
	}

	double TargetParkingRadiusM(const FCosmBodyInfo& Target, const FCosmTransferSearchOptions& Options)
	{
		const double Requested = Options.TargetAltitudeM > 0.0
			? Target.SurfaceRadiusM + Options.TargetAltitudeM
			: ParkingRadiusForBody(Target);
		const double FloorM = Target.SurfaceRadiusM + FMath::Max(5000.0, Target.AtmosphereTopM + 5000.0);
		const double CeilingM = FMath::Max(FloorM + 1000.0, Target.SOIRadiusM * 0.9);
		return FMath::Clamp(Requested, FloorM, CeilingM);
	}

	double CaptureEllipseApoapsisM(const FCosmBodyInfo& Target, double PeriapsisM)
	{
		return FMath::Min(
			FMath::Max(PeriapsisM * 4.0, PeriapsisM + 50000.0),
			FMath::Max(PeriapsisM + 1000.0, Target.SOIRadiusM * 0.70));
	}

	struct FTransitCaptureCosts
	{
		double CaptureEllipseMps = 0.0;
		double CircularizeMps = 0.0;
		double CaptureDirectMps = 0.0;
		double TotalCircularMps = 0.0;
		double PeriapsisM = 0.0;
		double ApoapsisM = 0.0;
		double Eccentricity = 0.0;
	};

	FTransitCaptureCosts EvaluateCaptureCosts(const FCosmBodyInfo& Target, double TargetPeriapsisM, double VInfMps)
	{
		FTransitCaptureCosts Costs;
		const double Mu = FMath::Max(Target.GM, 0.0);
		const double Rp = FMath::Max(TargetPeriapsisM, 1.0);
		const double Ra = FMath::Max(CaptureEllipseApoapsisM(Target, Rp), Rp + 1.0);
		const double VCirc = FMath::Sqrt(Mu / Rp);
		const double VArrival = FMath::Sqrt(FMath::Max(0.0, VInfMps * VInfMps + 2.0 * Mu / Rp));
		const double VPeEllipse = FMath::Sqrt(FMath::Max(0.0, Mu * (2.0 / Rp - 2.0 / (Rp + Ra))));
		Costs.CaptureEllipseMps = FMath::Max(0.0, VArrival - VPeEllipse);
		Costs.CircularizeMps = FMath::Max(0.0, VPeEllipse - VCirc);
		Costs.TotalCircularMps = FMath::Max(0.0, VArrival - VCirc);
		Costs.CaptureDirectMps = Costs.TotalCircularMps;
		Costs.PeriapsisM = Rp;
		Costs.ApoapsisM = Ra;
		Costs.Eccentricity = (Ra - Rp) / FMath::Max(Ra + Rp, 1.0);
		return Costs;
	}

	bool FillPlanFromStates(
		const FCosmBodyInfo& Center, const FCosmBodyInfo& Origin, const FCosmBodyInfo& Target,
		const FVector& R1, const FVector& V1, const FVector& TargetPos, const FVector& TargetVel,
		double MuCenter, double DepSec, double ArrSec, double TransferAngleRad,
		double TargetPeriapsisM, bool bLocal, bool bLongWay, double Now,
		FCosmTransferPlan& OutPlan, double& OutVInfMps, double& OutArrivalPeM)
	{
		OutPlan = FCosmTransferPlan();
		FOrbitalElements Transfer;
		if (!CosmKepler::StateToElements(R1, V1, MuCenter, DepSec, Transfer)
			|| Transfer.SemiMajorAxisM <= 0.0 || Transfer.Eccentricity >= 1.0)
		{
			return false;
		}
		FCosmMissionConic Conic;
		if (!EvaluateMissionConic(R1, V1, MuCenter, Conic) || Conic.Eccentricity >= 1.0)
		{
			return false;
		}
		const double PeM = Transfer.SemiMajorAxisM * (1.0 - Transfer.Eccentricity);
		const double ApM = Transfer.SemiMajorAxisM * (1.0 + Transfer.Eccentricity);
		const double MinSafeM = Center.SurfaceRadiusM
			+ FMath::Max(5000.0, Center.AtmosphereTopM + 5000.0);
		if (Center.SurfaceRadiusM > 0.0 && PeM < MinSafeM)
		{
			return false;
		}
		if (bLocal && Center.SOIRadiusM > 0.0 && ApM > Center.SOIRadiusM * 0.85)
		{
			return false;
		}
		CosmKepler::FOrbitalState CandidateArr;
		if (!CosmKepler::SolveState(Transfer, MuCenter, ArrSec, CandidateArr))
		{
			return false;
		}
		const double SoiM = FMath::Max(Target.SOIRadiusM, Target.SurfaceRadiusM * 2.0);
		const double MissM = FVector::Dist(CandidateArr.PosM, TargetPos);
		if (MissM > SoiM * 0.95)
		{
			return false;
		}
		FCosmMissionConic ArrivalConic;
		double ArrivalPeM = TargetPeriapsisM;
		if (EvaluateMissionConic(CandidateArr.PosM - TargetPos, CandidateArr.VelMps - TargetVel, Target.GM, ArrivalConic))
		{
			const double SafePeM = Target.SurfaceRadiusM + FMath::Max(2000.0, Target.AtmosphereTopM + 2000.0);
			if (ArrivalConic.PeriapsisM < SafePeM)
			{
				return false;
			}
			ArrivalPeM = ArrivalConic.PeriapsisM;
		}
		OutVInfMps = (CandidateArr.VelMps - TargetVel).Size();

		OutPlan.bValid = true;
		OutPlan.bLocalMoonTransfer = bLocal;
		OutPlan.bEscapeOrigin = !bLocal;
		OutPlan.bTargetIsCenter = false;
		OutPlan.bOptimizedWindow = !bLocal;
		OutPlan.OriginName = bLocal ? TEXT("SHIP") : Origin.Name.ToString();
		OutPlan.TargetName = Target.Name.ToString();
		OutPlan.CenterName = Center.Name.ToString();
		OutPlan.OriginBody = bLocal ? Center.Handle : Origin.Handle;
		OutPlan.TargetBody = Target.Handle;
		OutPlan.CenterBody = Center.Handle;
		OutPlan.CreatedTimeSec = Now;
		OutPlan.DepartureTimeSec = DepSec;
		OutPlan.ArrivalTimeSec = ArrSec;
		OutPlan.TimeToWindowSec = FMath::Max(0.0, DepSec - Now);
		OutPlan.TransferDurationSec = ArrSec - DepSec;
		OutPlan.CenterGM = MuCenter;
		OutPlan.OriginRadiusM = R1.Size();
		OutPlan.TargetRadiusM = TargetPos.Size();
		OutPlan.TransferSemiMajorM = Transfer.SemiMajorAxisM;
		OutPlan.TransferEccentricity = Transfer.Eccentricity;
		OutPlan.TransferParameterM = Conic.PeriapsisM * (1.0 + Conic.Eccentricity);
		OutPlan.PlaneNormal = Conic.Normal;
		OutPlan.PlaneP = Conic.PeriapsisDir;
		OutPlan.PlaneQ = FVector::CrossProduct(Conic.Normal, Conic.PeriapsisDir).GetSafeNormal();
		OutPlan.StartTrueAnomalyRad = FMath::Atan2(R1 | OutPlan.PlaneQ, R1 | OutPlan.PlaneP);
		OutPlan.EndTrueAnomalyRad = OutPlan.StartTrueAnomalyRad + TransferAngleRad;
		OutPlan.DepartureRelM = R1;
		OutPlan.DepartureRelVelMps = V1;
		OutPlan.ArrivalRelM = TargetPos;
		OutPlan.VInfMps = OutVInfMps;
		OutPlan.Status = FString::Printf(
			TEXT("%s -> %s via %s  %s  T+%s  flight %s"),
			*OutPlan.OriginName, *OutPlan.TargetName, *OutPlan.CenterName,
			bLongWay ? TEXT("Lambert long-way") : (bLocal ? TEXT("Lambert short-way") : TEXT("Lambert transfer")),
			*FormatDuration(OutPlan.TimeToWindowSec), *FormatDuration(OutPlan.TransferDurationSec));
		OutArrivalPeM = ArrivalPeM;
		return true;
	}

	struct FCandidateDraft
	{
		FCosmTransferPlan Plan;
		double DepartureDvMps = 0.0;
		double VInfMps = 0.0;
		double TotalCircularMps = 0.0;
		FTransitCaptureCosts Capture;
		int32 WindowIndex = 0;
		int32 SlotIndex = 0;
		bool bLongWay = false;
		ECosmTransferCandidateKind Kind = ECosmTransferCandidateKind::Hohmann;
		FString Source;
	};

	void AddCaptureVariants(
		TArray<FCosmTransferCandidate>& Out,
		const FCandidateDraft& Draft,
		const TArray<FCosmTransferRouteStep>& Route,
		const FCosmBodyInfo& Target,
		const FCosmTransferSearchOptions& Options,
		double AvailableDv,
		double CreatedSec,
		bool bLocal)
	{
		const FCosmTransferRouteStep& FirstStep = Route[0];
		auto Add = [&](const TCHAR* CaptureMode, ECosmTransferCaptureMode Mode, double CaptureDv, double CircularizeDv,
			double TotalDv, int32 BurnCount, bool bExecutable, bool bElliptical, double ArrivalPeM, double ArrivalApM, double ArrivalE)
		{
			FCosmTransferCandidate C;
			C.Source = Draft.Source;
			C.Kind = Draft.Kind;
			C.WindowIndex = Draft.WindowIndex;
			C.CaptureModeLabel = CaptureMode;
			C.CaptureMode = Mode;
			C.Route = Route;
			C.LegPlans.Add(Draft.Plan);
			C.RouteSummary = DescribeRoute(Route, 0);
			C.CreatedTimeSec = CreatedSec;
			C.DepartureTimeSec = Draft.Plan.DepartureTimeSec;
			C.ArrivalTimeSec = Draft.Plan.ArrivalTimeSec;
			C.TimeToWindowSec = FMath::Max(0.0, C.DepartureTimeSec - CreatedSec);
			C.TransferDurationSec = FMath::Max(0.0, C.ArrivalTimeSec - C.DepartureTimeSec);
			C.DepartureDeltaVMps = Draft.DepartureDvMps;
			C.CaptureDeltaVMps = CaptureDv;
			C.CircularizeDeltaVMps = CircularizeDv;
			C.TotalDeltaVMps = TotalDv;
			C.AvailableDeltaVMps = AvailableDv;
			C.ArrivalPeriapsisM = ArrivalPeM;
			C.ArrivalApoapsisM = ArrivalApM;
			C.ArrivalEccentricity = ArrivalE;
			C.TargetSurfaceRadiusM = Target.SurfaceRadiusM;
			C.TargetSOIRadiusM = Target.SOIRadiusM;
			C.BurnCount = BurnCount;
			C.bExecutable = bExecutable;
			C.bEllipticalArrival = bElliptical;
			C.Label = FString::Printf(TEXT("%s  %s  T+%s  %s  %.2f km/s"),
				*C.Source, *C.CaptureModeLabel, *FormatDuration(C.TimeToWindowSec),
				*FormatDuration(C.TransferDurationSec), C.TotalDeltaVMps / 1000.0);
			C.Summary = FString::Printf(
				TEXT("%s | dep %.2f + cap %.2f + circ %.2f = %.2f km/s | %d burns"),
				*C.CaptureModeLabel, C.DepartureDeltaVMps / 1000.0, C.CaptureDeltaVMps / 1000.0,
				C.CircularizeDeltaVMps / 1000.0, C.TotalDeltaVMps / 1000.0, C.BurnCount);
			C.Key = FString::Printf(TEXT("%s|%d|%d|%d|%s"), *C.Source, (int32)C.Kind,
				Draft.WindowIndex, Draft.SlotIndex, CaptureMode);
			Out.Add(MoveTemp(C));
		};

		const FTransitCaptureCosts& Cap = Draft.Capture;
		const int32 BaseBurns = bLocal ? 2 : 3;
		// Standard automatic profile: insert into an ellipse, circularize at periapsis.
		Add(TEXT("Ellipse capture + circularize"), ECosmTransferCaptureMode::EllipseCircularize,
			Cap.CaptureEllipseMps, Cap.CircularizeMps,
			Draft.DepartureDvMps + Cap.TotalCircularMps, BaseBurns + 1, true, false,
			Cap.PeriapsisM, Cap.ApoapsisM, Cap.Eccentricity);
		if (Options.bIncludeCaptureVariants)
		{
			// One-burn direct insertion into the circular target orbit (same total
			// delta-v, one fewer burn than the ellipse + circularize profile).
			Add(TEXT("Direct circular insertion"), ECosmTransferCaptureMode::DirectCircular,
				Cap.CaptureDirectMps, 0.0,
				Draft.DepartureDvMps + Cap.TotalCircularMps, BaseBurns, true, false,
				Cap.PeriapsisM, Cap.PeriapsisM, 0.0);
			// Capture into the ellipse and stop there (no circularization burn).
			Add(TEXT("Ellipse only (no circularize)"), ECosmTransferCaptureMode::EllipseOnly,
				Cap.CaptureEllipseMps, 0.0,
				Draft.DepartureDvMps + Cap.CaptureEllipseMps, BaseBurns, true, true,
				Cap.PeriapsisM, Cap.ApoapsisM, Cap.Eccentricity);
		}
	}

	void AddBaselineCandidate(
		TArray<FCosmTransferCandidate>& Out,
		const FCosmTransferPlan& Plan,
		const TArray<FCosmTransferRouteStep>& Route,
		const FCosmBodyInfo& Target,
		const FCosmTransferSearchOptions& Options,
		double AvailableDv,
		double CreatedSec,
		const TCHAR* SourceLabel,
		int32 WindowIndex)
	{
		if (!Plan.bValid) { return; }
		FCosmTransferCandidate C;
		C.Source = SourceLabel;
		C.Kind = ECosmTransferCandidateKind::Hohmann;
		C.WindowIndex = WindowIndex;
		C.CaptureModeLabel = TEXT("Ellipse capture + circularize");
		C.Route = Route;
		C.LegPlans.Add(Plan);
		C.RouteSummary = DescribeRoute(Route, 0);
		C.CreatedTimeSec = CreatedSec;
		C.DepartureTimeSec = Plan.DepartureTimeSec;
		C.ArrivalTimeSec = Plan.ArrivalTimeSec;
		C.TimeToWindowSec = FMath::Max(0.0, Plan.DepartureTimeSec - CreatedSec);
		C.TransferDurationSec = FMath::Max(0.0, Plan.ArrivalTimeSec - Plan.DepartureTimeSec);
		C.DepartureDeltaVMps = Plan.DepartureDeltaVMps;
		C.CaptureDeltaVMps = Plan.CaptureDeltaVMps;
		C.CircularizeDeltaVMps = 0.0;
		C.TotalDeltaVMps = FMath::Max(Plan.DeltaVMps, Plan.DepartureDeltaVMps + Plan.CaptureDeltaVMps);
		C.AvailableDeltaVMps = AvailableDv;
		const double ParkingR = TargetParkingRadiusM(Target, Options);
		C.ArrivalPeriapsisM = ParkingR;
		C.ArrivalApoapsisM = ParkingR;
		C.ArrivalEccentricity = 0.0;
		C.TargetSurfaceRadiusM = Target.SurfaceRadiusM;
		C.TargetSOIRadiusM = Target.SOIRadiusM;
		C.BurnCount = 3;
		C.bExecutable = true;
		C.Key = FString::Printf(TEXT("baseline|%d|%s"), WindowIndex, SourceLabel);
		C.Label = FString::Printf(TEXT("%s  T+%s  %s  %.2f km/s"),
			SourceLabel, *FormatDuration(C.TimeToWindowSec),
			*FormatDuration(C.TransferDurationSec), C.TotalDeltaVMps / 1000.0);
		C.Summary = FString::Printf(TEXT("%s | dep %.2f + cap %.2f = %.2f km/s | %d burns"),
			SourceLabel, C.DepartureDeltaVMps / 1000.0, C.CaptureDeltaVMps / 1000.0,
			C.TotalDeltaVMps / 1000.0, C.BurnCount);
		Out.Add(MoveTemp(C));
	}

	void FinalizeCandidates(
		TArray<FCosmTransferCandidate>& Candidates,
		const FCosmTransferSearchOptions& Options,
		double AvailableDv,
		double CreatedSec)
	{
		const double Budget = AvailableDv * (1.0 - FMath::Clamp(Options.BudgetReserveFraction, 0.0, 0.2));
		for (FCosmTransferCandidate& C : Candidates)
		{
			C.CreatedTimeSec = CreatedSec;
			C.TimeToWindowSec = FMath::Max(0.0, C.DepartureTimeSec - CreatedSec);
			C.TransferDurationSec = FMath::Max(0.0, C.ArrivalTimeSec - C.DepartureTimeSec);
			C.AvailableDeltaVMps = AvailableDv;
			C.MarginFraction = AvailableDv > 1.0
				? (Budget - C.TotalDeltaVMps) / AvailableDv
				: (C.TotalDeltaVMps <= 0.0 ? 1.0 : -1.0);
			if (AvailableDv <= 1.0)
			{
				C.Feasibility = ECosmTransferFeasibility::Insufficient;
				C.Warnings.AddUnique(TEXT("No propellant available"));
			}
			else if (C.TotalDeltaVMps > Budget + 0.5)
			{
				C.Feasibility = ECosmTransferFeasibility::Insufficient;
				C.Warnings.AddUnique(FString::Printf(TEXT("Needs %.0f m/s over budget"),
					C.TotalDeltaVMps - Budget));
			}
			else if (C.MarginFraction < 0.05)
			{
				C.Feasibility = ECosmTransferFeasibility::Tight;
				C.Warnings.AddUnique(TEXT("Low delta-v margin"));
			}
			else
			{
				C.Feasibility = ECosmTransferFeasibility::Ready;
			}
			if (!C.bExecutable)
			{
				C.Warnings.AddUnique(C.bEllipticalArrival
					? TEXT("Preview only: auto transfer inserts into an ellipse and circularizes")
					: TEXT("Preview only: auto transfer uses ellipse capture + circularize"));
			}
			if (C.Route.Num() > 1)
			{
				C.Warnings.AddUnique(TEXT("Downstream legs are re-planned when each leg is reached"));
			}
			// Prefer earlier windows when delta-v is nearly equal: an arc months
			// later that saves a few metres per second is not a better
			// recommendation than the same profile at the next window. The weight
			// is 0.02 m/s per hour of wait (negligible next to real delta-v gaps).
			constexpr double LaunchWaitWeightMpsPerSec = 0.02 / 3600.0;
			C.Score = C.TotalDeltaVMps + LaunchWaitWeightMpsPerSec * C.TimeToWindowSec;
		}

		// Executable, affordable solutions that finish in a circular orbit first;
		// then ellipse-only arrivals (cheaper, but they do not circularize); then
		// non-executable estimates and over-budget arcs.
		Candidates.Sort([](const FCosmTransferCandidate& A, const FCosmTransferCandidate& B)
		{
			auto Rank = [](const FCosmTransferCandidate& C)
			{
				const bool bCircularArrival = C.CaptureMode != ECosmTransferCaptureMode::EllipseOnly;
				if (C.IsFeasible() && C.bExecutable && bCircularArrival) { return 0; }
				if (C.IsFeasible() && C.bExecutable) { return 1; }
				if (C.IsFeasible()) { return 2; }
				return 3;
			};
			const int32 RA = Rank(A), RB = Rank(B);
			if (RA != RB) { return RA < RB; }
			if (!FMath::IsNearlyEqual(A.Score, B.Score, 0.01))
			{
				return A.Score < B.Score;
			}
			if (!FMath::IsNearlyEqual(A.TotalDeltaVMps, B.TotalDeltaVMps, 0.01))
			{
				return A.TotalDeltaVMps < B.TotalDeltaVMps;
			}
			if (!FMath::IsNearlyEqual(A.DepartureTimeSec, B.DepartureTimeSec, 1.0))
			{
				return A.DepartureTimeSec < B.DepartureTimeSec;
			}
			return A.Key < B.Key;
		});
		const int32 MaxCandidates = FMath::Clamp(Options.MaxCandidates, 2, 32);
		if (Candidates.Num() > MaxCandidates)
		{
			// Keep the list informative rather than merely the cheapest rows:
			// seed one representative of every (kind, executable, capture mode)
			// profile, then one per search window, then fill by rank. This keeps
			// Hohmann, short-way, long-way and capture-variant rows visible even
			// when several windows produce cheaper copies of the same profile.
			TArray<bool> Kept;
			Kept.Init(false, Candidates.Num());
			int32 KeptCount = 0;
			auto Keep = [&Candidates, &Kept, &KeptCount, MaxCandidates](int32 Index)
			{
				if (Index < 0 || Index >= Candidates.Num() || Kept[Index] || KeptCount >= MaxCandidates)
				{
					return;
				}
				Kept[Index] = true;
				++KeptCount;
			};
			TSet<FString> SeenProfiles;
			for (int32 I = 0; I < Candidates.Num() && KeptCount < MaxCandidates; ++I)
			{
				const FCosmTransferCandidate& C = Candidates[I];
				const FString Profile = FString::Printf(TEXT("%d|%d|%s"),
					static_cast<int32>(C.Kind), C.bExecutable ? 1 : 0, *C.CaptureModeLabel);
				if (!SeenProfiles.Contains(Profile))
				{
					SeenProfiles.Add(Profile);
					Keep(I);
				}
			}
			TSet<int32> SeenWindows;
			for (int32 I = 0; I < Candidates.Num() && KeptCount < MaxCandidates; ++I)
			{
				if (!SeenWindows.Contains(Candidates[I].WindowIndex))
				{
					SeenWindows.Add(Candidates[I].WindowIndex);
					Keep(I);
				}
			}
			for (int32 I = 0; I < Candidates.Num() && KeptCount < MaxCandidates; ++I)
			{
				Keep(I);
			}
			TArray<FCosmTransferCandidate> Filtered;
			Filtered.Reserve(KeptCount);
			for (int32 I = 0; I < Candidates.Num(); ++I)
			{
				if (Kept[I])
				{
					Filtered.Add(MoveTemp(Candidates[I]));
				}
			}
			Candidates = MoveTemp(Filtered);
		}

		int32 RecommendedIndex = INDEX_NONE;
		int32 RecommendedCircularIndex = INDEX_NONE;
		int32 CheapestIndex = INDEX_NONE;
		int32 FastestIndex = INDEX_NONE;
		double BestScore = TNumericLimits<double>::Max();
		double BestCircularScore = TNumericLimits<double>::Max();
		double BestTotal = TNumericLimits<double>::Max();
		double BestDuration = TNumericLimits<double>::Max();
		for (int32 I = 0; I < Candidates.Num(); ++I)
		{
			const FCosmTransferCandidate& C = Candidates[I];
			if (C.bExecutable && C.IsFeasible())
			{
				if (C.Score < BestScore)
				{
					BestScore = C.Score;
					RecommendedIndex = I;
				}
				if (C.CaptureMode != ECosmTransferCaptureMode::EllipseOnly && C.Score < BestCircularScore)
				{
					BestCircularScore = C.Score;
					RecommendedCircularIndex = I;
				}
				if (C.TotalDeltaVMps < BestTotal)
				{
					BestTotal = C.TotalDeltaVMps;
					CheapestIndex = I;
				}
				if (C.TransferDurationSec < BestDuration)
				{
					BestDuration = C.TransferDurationSec;
					FastestIndex = I;
				}
			}
		}
		// Prefer a circular-final arrival for the default recommendation unless the
		// only affordable executable candidates are ellipse-only.
		if (RecommendedCircularIndex != INDEX_NONE)
		{
			RecommendedIndex = RecommendedCircularIndex;
		}
		if (RecommendedIndex == INDEX_NONE)
		{
			// No executable, affordable candidate: still mark the cheapest executable one
			// so the default selection is useful rather than blank.
			for (int32 I = 0; I < Candidates.Num(); ++I)
			{
				if (Candidates[I].bExecutable && Candidates[I].Score < BestScore)
				{
					BestScore = Candidates[I].Score;
					RecommendedIndex = I;
				}
			}
		}
		if (RecommendedIndex != INDEX_NONE)
		{
			Candidates[RecommendedIndex].bRecommended = true;
			Candidates[RecommendedIndex].Tags.AddUnique(TEXT("RECOMMENDED"));
		}
		if (CheapestIndex != INDEX_NONE)
		{
			Candidates[CheapestIndex].Tags.AddUnique(TEXT("CHEAPEST"));
		}
		if (FastestIndex != INDEX_NONE && FastestIndex != RecommendedIndex)
		{
			Candidates[FastestIndex].Tags.AddUnique(TEXT("FASTEST"));
		}
		for (FCosmTransferCandidate& C : Candidates)
		{
			if (C.Feasibility == ECosmTransferFeasibility::Tight) { C.Tags.AddUnique(TEXT("LOW MARGIN")); }
			if (C.Feasibility == ECosmTransferFeasibility::Insufficient) { C.Tags.AddUnique(TEXT("INSUFFICIENT")); }
			if (C.bEllipticalArrival) { C.Tags.AddUnique(TEXT("ELLIPTICAL")); }
			if (C.CaptureMode == ECosmTransferCaptureMode::DirectCircular) { C.Tags.AddUnique(TEXT("DIRECT")); }
			if (!C.bExecutable) { C.Tags.AddUnique(TEXT("PREVIEW")); }
		}
		// Stable output key (used as selection identity across live refreshes).
		for (FCosmTransferCandidate& C : Candidates)
		{
			if (C.Key.IsEmpty())
			{
				C.Key = FString::Printf(TEXT("%s|%d|%.0f|%.0f|%s"), *C.Source, (int32)C.Kind,
					C.DepartureTimeSec, C.ArrivalTimeSec, *C.CaptureModeLabel);
			}
		}
	}
}

namespace CosmTransferPlanner
{
	bool GenerateTransferCandidates(
		const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmBodyHandle TargetHandle,
		const FCosmTransferSearchOptions& Options, TArray<FCosmTransferCandidate>& OutCandidates,
		FString* OutError, uint64 SourceStateVersion, uint32 PlanVersion)
	{
		COSM_ARCH_SCOPE_CAT(TEXT("GenerateTransferCandidates"), TEXT("Planner"));
		OutCandidates.Reset();
		auto Fail = [OutError](const FString& Message)
		{
			if (OutError) { *OutError = Message; }
			return false;
		};
		const double Now = Vessel.GetStateUniverseTimeSec();
		FCosmBodyInfo Current, Target;
		const FCosmBodyHandle CurrentHandle =
			Orbit.FindSOIBodyAtTime(Vessel.GetUniversePosMeters(), Now);
		if (!Orbit.GetBodyInfoAtTime(CurrentHandle, Now, Current)
			|| !Orbit.GetBodyInfoAtTime(TargetHandle, Now, Target))
		{
			return Fail(TEXT("Current or target body is unavailable"));
		}
		if (TargetHandle == CurrentHandle)
		{
			return Fail(TEXT("Already in that body's sphere of influence"));
		}
		if (TargetHandle == Orbit.GetRootBodyHandle())
		{
			return Fail(TEXT("The star is not a capture target"));
		}
		if (CurrentHandle == Orbit.GetRootBodyHandle())
		{
			return Fail(TEXT("Enter a planet or moon orbit before planning a transfer"));
		}

		FOrbitalElements ParkingElements;
		FCosmBodyHandle ParkingParent;
		if (!Vessel.GetOrbitElements(ParkingElements, ParkingParent)
			|| ParkingParent != CurrentHandle
			|| ParkingElements.SemiMajorAxisM <= 0.0
			|| ParkingElements.Eccentricity >= 1.0)
		{
			return Fail(TEXT("A stable bound parking orbit is required"));
		}
		const double ParkingPeM = ParkingElements.SemiMajorAxisM * (1.0 - ParkingElements.Eccentricity);
		const double SafePeM = Current.SurfaceRadiusM
			+ FMath::Max(Current.AtmosphereTopM, 0.0) + 5000.0;
		if (ParkingPeM < SafePeM)
		{
			return Fail(FString::Printf(TEXT("Parking periapsis %.1f km is below the safe %.1f km"),
				(ParkingPeM - Current.SurfaceRadiusM) / 1000.0,
				(SafePeM - Current.SurfaceRadiusM) / 1000.0));
		}

		TArray<FCosmTransferRouteStep> Route;
		const FCosmBodyHandle StartSoi = Orbit.FindSOIBodyAtTime(
			Vessel.GetUniversePosMeters(), Vessel.GetStateUniverseTimeSec());
		if (!BuildRoute(Orbit, StartSoi, TargetHandle, Route) || Route.IsEmpty())
		{
			return Fail(TEXT("No patched-conic route to this body"));
		}
		const FCosmTransferRouteStep& FirstStep = Route[0];
		const double AvailableDv = AvailableDeltaVMps(Vessel);
		const double TargetParkingM = TargetParkingRadiusM(Target, Options);

		FCosmTransferPlan BasePlan;
		const bool bHaveBase = BuildLegPlan(Orbit, Vessel, FirstStep, BasePlan) && BasePlan.bValid;

		if (FirstStep.Kind == ECosmTransferLegKind::Local)
		{
			if (bHaveBase)
			{
				AddBaselineCandidate(OutCandidates, BasePlan, Route, Target, Options, AvailableDv, Now,
					TEXT("Hohmann window"), 0);
			}
			if (Options.bIncludeLambert)
			{
				FCosmBodyInfo Center;
				if (!Orbit.GetBodyInfoAtTime(FirstStep.CenterBody, Now, Center) || Center.GM <= 0.0)
				{
					return Fail(TEXT("Transfer center body is unavailable"));
				}
				FOrbitalElements VesselElements, TargetElements;
				FCosmBodyHandle VesselParent;
				if (Vessel.GetOrbitElements(VesselElements, VesselParent) && VesselParent == Center.Handle
					&& VesselElements.SemiMajorAxisM > 0.0 && VesselElements.Eccentricity < 1.0
					&& Orbit.GetBodyElements(Target.Handle, TargetElements))
				{
					const double Mu = Center.GM;
					const double TargetPeM = TargetParkingM;
					const double TargetSoiM = FMath::Max(Target.SOIRadiusM, Target.SurfaceRadiusM * 2.0);
					const double AimMaxM = TargetSoiM * 0.95;
					const double VesselA = VesselElements.SemiMajorAxisM;
					const double VesselPeriod = 2.0 * UE_DOUBLE_PI * FMath::Sqrt(VesselA * VesselA * VesselA / Mu);
					const double TargetA = TargetElements.SemiMajorAxisM > 0.0
						? TargetElements.SemiMajorAxisM : (Target.UniPosM - Center.UniPosM).Size();
					CosmKepler::FOrbitalState VNow;
					if (CosmKepler::SolveState(VesselElements, Mu, Now, VNow))
					{
						const double ScanAT = 0.5 * (VNow.PosM.Size() + TargetA);
						const double HohmannT = UE_DOUBLE_PI * FMath::Sqrt(ScanAT * ScanAT * ScanAT / Mu);
						const double TargetPeriod = TargetA > 0.0
							? 2.0 * UE_DOUBLE_PI * FMath::Sqrt(TargetA * TargetA * TargetA / Mu)
							: VesselPeriod * 8.0;
						// A target whose period is several parking revolutions long (a moon
						// at 6.9 vessel periods already changes phase by ~50 degrees during a
						// three-orbit wait) needs a departure scan over half its period, not
						// over three parking orbits; otherwise the cheapest short-way arcs
						// only appear for a lucky phase at plan time.
						const bool bLongPhaseTarget = TargetPeriod > VesselPeriod * 6.0;
						const int32 Windows = FMath::Clamp(Options.WindowCount, 1, 6);
						const double BaseSpan = bLongPhaseTarget
							? FMath::Clamp(FMath::Max(VesselPeriod, TargetPeriod * 0.5), VesselPeriod, 3.0 * 86400.0)
							: VesselPeriod;
						const double DepSpan = FMath::Min(BaseSpan * Windows, 30.0 * 86400.0);
						// Resolve the parking-orbit phase (about twelve samples per vessel
						// revolution). A coarse fixed grid aliases against the vessel period
						// and can miss every low-energy short-way opportunity at some epochs,
						// leaving only long-way arcs in the list.
						const int32 DepSteps = FMath::Clamp(
							FMath::CeilToInt(static_cast<double>(Windows) * BaseSpan
								/ FMath::Max(VesselPeriod / 12.0, 1.0)),
							bLongPhaseTarget ? 24 : FMath::Max(12 * Windows, 16), 192);
						const int32 TofSamples = FMath::Clamp(Options.TofSamples, 2, 12);
						const double TofMin = FMath::Clamp(Options.TofMinFactor, 0.25, 1.5);
						const double TofMax = FMath::Max(Options.TofMaxFactor, TofMin + 0.1);
						bool bLogScan = false;
						{
							static double LastScanLogSec = -1.0e9;
							const double WallSec = FPlatformTime::Seconds();
							if (WallSec - LastScanLogSec > 5.0)
							{
								LastScanLogSec = WallSec;
								bLogScan = true;
							}
						}
						int32 ScanPairs = 0, ScanLambertOk = 0, ScanAimOk = 0, ScanPlanOk = 0;

						struct FTraj
						{
							FCosmTransferPlan Plan;
							double DepDvMps = 0.0;
							double VInfMps = 0.0;
							double TotalCircularMps = 0.0;
							double ArrivalPeM = 0.0;
							double ArrivalApM = 0.0;
							double ArrivalE = 0.0;
							int32 WindowIndex = 0;
							bool bLongWay = false;
						};
						TArray<FTraj> Trajectories;
						for (int32 DepIndex = 0; DepIndex <= DepSteps; ++DepIndex)
						{
							const double Dep = Now + 60.0
								+ (DepSpan - 60.0) * static_cast<double>(DepIndex) / DepSteps;
							const int32 WindowIndex = FMath::Clamp(
								DepIndex * Windows / (DepSteps + 1), 0, Windows - 1);
							CosmKepler::FOrbitalState VDep;
							if (!CosmKepler::SolveState(VesselElements, Mu, Dep, VDep)) { continue; }
							FVector L1, L2;
							for (int32 TofIndex = 0; TofIndex <= TofSamples; ++TofIndex)
							{
								const double Factor = FMath::Lerp(TofMin, TofMax,
									static_cast<double>(TofIndex) / TofSamples);
								const double Tof = HohmannT * Factor;
								const double Arr = Dep + Tof;
								CosmKepler::FOrbitalState TArr;
								if (!CosmKepler::SolveState(TargetElements, Mu, Arr, TArr)) { continue; }
								const FVector N = FVector::CrossProduct(TArr.PosM, TArr.VelMps).GetSafeNormal();
								if (N.IsNearlyZero()) { continue; }
								const FVector U1 = VDep.PosM.GetSafeNormal();
								const FVector U2 = TArr.PosM.GetSafeNormal();
								const FVector CrossU = FVector::CrossProduct(U1, U2);
								double Dnu = FMath::Atan2(CrossU.Size(), FMath::Clamp(U1 | U2, -1.0, 1.0));
								if ((CrossU | N) < 0.0) { Dnu = 2.0 * UE_DOUBLE_PI - Dnu; }
								if (Dnu <= 0.0) { Dnu += 2.0 * UE_DOUBLE_PI; }
								const bool bFirstShort = Dnu <= UE_DOUBLE_PI;
								const double Angles[2] = { Dnu, 2.0 * UE_DOUBLE_PI - Dnu };
								const int32 BranchCount = Options.bIncludeLongWay ? 2 : 1;
								for (int32 Branch = 0; Branch < BranchCount; ++Branch)
								{
									const double Angle = Angles[Branch];
									if (Angle <= 1.0e-6 || Angle >= 2.0 * UE_DOUBLE_PI - 1.0e-6) { continue; }
									FVector Aim = TArr.PosM;
									++ScanPairs;
									if (!CosmLambert::LambertVelocities(VDep.PosM, Aim, Tof, Mu, Angle, L1, L2))
									{
										continue;
									}
									++ScanLambertOk;
									bool bAimOk = true;
									for (int32 Pass = 0; Pass < 8; ++Pass)
									{
										const FVector VRel = L2 - TArr.VelMps;
										const double VRelMag = VRel.Size();
										if (VRelMag < 1.0) { bAimOk = false; break; }
										const double ImpactM = TargetPeM * FMath::Sqrt(
											1.0 + 2.0 * Target.GM / (TargetPeM * VRelMag * VRelMag));
										const double AimM = FMath::Min(ImpactM, AimMaxM);
										FVector Side = FVector::CrossProduct(VRel.GetSafeNormal(), N).GetSafeNormal();
										if (Side.IsNearlyZero()) { Side = FVector::CrossProduct(VRel, TArr.PosM).GetSafeNormal(); }
										if (Side.IsNearlyZero()) { bAimOk = false; break; }
										Aim = TArr.PosM + Side * AimM;
										const FVector U2A = Aim.GetSafeNormal();
										const FVector CrossA = FVector::CrossProduct(U1, U2A);
										double AngleA = FMath::Atan2(CrossA.Size(), FMath::Clamp(U1 | U2A, -1.0, 1.0));
										if ((CrossA | N) < 0.0) { AngleA = 2.0 * UE_DOUBLE_PI - AngleA; }
										if (AngleA <= 0.0) { AngleA += 2.0 * UE_DOUBLE_PI; }
										if (Branch == 1) { AngleA = 2.0 * UE_DOUBLE_PI - AngleA; }
										if (!CosmLambert::LambertVelocities(VDep.PosM, Aim, Tof, Mu, AngleA, L1, L2))
										{
											bAimOk = false;
											break;
										}
									}
									if (!bAimOk) { continue; }
									++ScanAimOk;
									const double DepDv = (L1 - VDep.VelMps).Size();
									if (!FMath::IsFinite(DepDv)) { continue; }
									FCosmTransferPlan Plan;
									double VInf = 0.0, ArrivalPeM = TargetPeM;
									if (!FillPlanFromStates(Center, Center, Target, VDep.PosM, L1, TArr.PosM, TArr.VelMps,
										Mu, Dep, Arr, Angle, TargetPeM, true, Branch == 1, Now, Plan, VInf, ArrivalPeM))
									{
										continue;
									}
									++ScanPlanOk;
									const FTransitCaptureCosts CaptureCosts = EvaluateCaptureCosts(Target, ArrivalPeM, VInf);
									FTraj Traj;
									Traj.Plan = Plan;
									Traj.DepDvMps = DepDv;
									Traj.VInfMps = VInf;
									Traj.TotalCircularMps = DepDv + CaptureCosts.TotalCircularMps;
									Traj.ArrivalPeM = CaptureCosts.PeriapsisM;
									Traj.ArrivalApM = CaptureCosts.ApoapsisM;
									Traj.ArrivalE = CaptureCosts.Eccentricity;
									Traj.WindowIndex = WindowIndex;
									Traj.bLongWay = Branch == 1;
									// Keep the best solution per (window, TOF sample, branch) to bound memory/time.
									const double TofKey = Tof;
									FTraj* Existing = Trajectories.FindByPredicate(
										[&](const FTraj& T)
										{
											return T.WindowIndex == WindowIndex && T.bLongWay == Traj.bLongWay
												&& FMath::Abs((T.Plan.ArrivalTimeSec - T.Plan.DepartureTimeSec) - TofKey) < 30.0;
										});
									if (!Existing) { Trajectories.Add(MoveTemp(Traj)); }
									else if (Traj.TotalCircularMps < Existing->TotalCircularMps) { *Existing = MoveTemp(Traj); }
								}
							}
					}

						if (bLogScan)
						{
							UE_LOG(LogTemp, Display,
								TEXT("CosmTransferScan: local vesselP=%.0f targetP=%.0f baseSpan=%.0f depSpan=%.0f depSteps=%d tofSamples=%d hohmann=%.0f now=%.0f pairs=%d lambert=%d aim=%d plan=%d traj=%d"),
								VesselPeriod, TargetPeriod, BaseSpan, DepSpan, DepSteps, TofSamples, HohmannT, Now,
								ScanPairs, ScanLambertOk, ScanAimOk, ScanPlanOk, Trajectories.Num());
						}
						// Pick diverse trajectories: cheapest distinct arcs, at most 2 per window,
						// plus the fastest one so a time-of-flight trade-off is always visible.
						Trajectories.Sort([](const FTraj& A, const FTraj& B)
						{
							if (!FMath::IsNearlyEqual(A.TotalCircularMps, B.TotalCircularMps, 1.0))
							{
								return A.TotalCircularMps < B.TotalCircularMps;
							}
							return A.Plan.ArrivalTimeSec < B.Plan.ArrivalTimeSec;
						});
						TArray<FTraj> Picked;
						TArray<int32> PerWindow;
						PerWindow.Init(0, FMath::Max(1, Options.WindowCount));
						const int32 MaxTrajectories = Options.bIncludeCaptureVariants ? 3 : 5;
						auto IsDistinct = [&Picked](const FTraj& T)
						{
							for (const FTraj& P : Picked)
							{
								if (P.bLongWay == T.bLongWay
									&& FMath::Abs(P.Plan.DepartureTimeSec - T.Plan.DepartureTimeSec) < 300.0
									&& FMath::Abs(P.Plan.ArrivalTimeSec - T.Plan.ArrivalTimeSec) < 600.0)
								{
									return false;
								}
							}
							return true;
						};
						for (const FTraj& T : Trajectories)
						{
							if (Picked.Num() >= MaxTrajectories) { break; }
							if (PerWindow.IsValidIndex(T.WindowIndex) && PerWindow[T.WindowIndex] >= 2) { continue; }
							if (!IsDistinct(T)) { continue; }
							Picked.Add(T);
							if (PerWindow.IsValidIndex(T.WindowIndex)) { ++PerWindow[T.WindowIndex]; }
						}
						if (Options.bIncludeLongWay)
						{
							// Always expand the cheapest long-way arc when one exists so the
							// short/long branch choice is visible instead of being crowded out
							// by cheaper short-way trajectories.
							const FTraj* CheapestLong = Trajectories.FindByPredicate([](const FTraj& T) { return T.bLongWay; });
							if (CheapestLong && IsDistinct(*CheapestLong))
							{
								Picked.Add(*CheapestLong);
							}
						}
						if (!Trajectories.IsEmpty())
						{
							const FTraj* Fastest = nullptr;
							for (const FTraj& T : Trajectories)
							{
								if (!Fastest || T.Plan.TransferDurationSec < Fastest->Plan.TransferDurationSec)
								{
									Fastest = &T;
								}
							}
							if (Fastest && IsDistinct(*Fastest))
							{
								Picked.Add(*Fastest);
							}
						}
						for (int32 Slot = 0; Slot < Picked.Num(); ++Slot)
						{
							const FTraj& T = Picked[Slot];
							// Recompute the capture numbers for this trajectory's actual value.
							const double VInf = T.VInfMps;
							const FTransitCaptureCosts Costs = EvaluateCaptureCosts(Target, T.Plan.ArrivalRelM.IsNearlyZero()
								? TargetParkingM : T.ArrivalPeM, VInf);
							FCandidateDraft Draft;
							Draft.Plan = T.Plan;
							Draft.DepartureDvMps = T.DepDvMps;
							Draft.VInfMps = VInf;
							Draft.TotalCircularMps = T.TotalCircularMps;
							Draft.Capture = Costs;
							Draft.WindowIndex = T.WindowIndex;
							Draft.SlotIndex = Slot;
							Draft.bLongWay = T.bLongWay;
							Draft.Kind = T.bLongWay ? ECosmTransferCandidateKind::LambertLong : ECosmTransferCandidateKind::LambertShort;
							Draft.Source = T.bLongWay ? TEXT("Lambert long-way") : TEXT("Lambert short-way");
							// Keep the plan's execution delta-v consistent with the circularized profile.
							Draft.Plan.DepartureDeltaVMps = Draft.DepartureDvMps;
							Draft.Plan.CaptureDeltaVMps = Costs.TotalCircularMps;
							Draft.Plan.DeltaVMps = Draft.DepartureDvMps + Costs.TotalCircularMps;
							AddCaptureVariants(OutCandidates, Draft, Route, Target, Options, AvailableDv, Now, true);
						}
					}
				}
			}
		}
		else if (FirstStep.Kind == ECosmTransferLegKind::Sibling)
		{
			FCosmBodyInfo Center, Origin;
			if (!Orbit.GetBodyInfoAtTime(FirstStep.CenterBody, Now, Center)
				|| !Orbit.GetBodyInfoAtTime(FirstStep.OriginBody, Now, Origin)
				|| Center.GM <= 0.0)
			{
				return Fail(TEXT("Transfer frame bodies are unavailable"));
			}
			FOrbitalElements OriginElements, TargetElements;
			if (!Orbit.GetBodyElements(FirstStep.OriginBody, OriginElements)
				|| !Orbit.GetBodyElements(FirstStep.TargetBody, TargetElements)
				|| OriginElements.SemiMajorAxisM <= 0.0 || TargetElements.SemiMajorAxisM <= 0.0)
			{
				return Fail(TEXT("Origin or target orbit elements are unavailable"));
			}
			if (bHaveBase)
			{
				AddBaselineCandidate(OutCandidates, BasePlan, Route, Target, Options, AvailableDv, Now,
					TEXT("Optimized window"), 0);
			}
			if (Options.bIncludeLambert)
			{
				const double Mu = Center.GM;
				const double TargetPeM = TargetParkingM;
				const double TargetSoiM = FMath::Max(Target.SOIRadiusM, Target.SurfaceRadiusM * 2.0);
				const double AimMaxM = TargetSoiM * 0.95;
				const double TargetMu = FMath::Max(Target.GM, 0.0);
				// The escape burn leaves the actual parking orbit, so price every
				// departure sample with the finite-radius hyperbola from the ship's
				// position at that epoch. The prograde-Oberth scalar is only a lower
				// bound: at many departure epochs the required asymptote would dive
				// below the safe periapsis or demand an expensive plane change, and
				// the executor would reject the window.
				FOrbitalElements OriginParkingElements;
				FCosmBodyHandle ParkingParentHandle;
				const bool bHaveParking = Vessel.GetOrbitElements(OriginParkingElements, ParkingParentHandle)
					&& ParkingParentHandle == Origin.Handle
					&& OriginParkingElements.SemiMajorAxisM > 0.0
					&& OriginParkingElements.Eccentricity < 1.0
					&& Origin.GM > 0.0;
				const double ParkingPeriod = bHaveParking
					? 2.0 * UE_DOUBLE_PI * FMath::Sqrt(
						FMath::Pow(OriginParkingElements.SemiMajorAxisM, 3.0) / Origin.GM)
					: 3600.0;
				const double ParkingMinPe = Origin.SurfaceRadiusM
					+ FMath::Max(Origin.AtmosphereTopM, 0.0) + 5000.0;
				const double MotionOrigin = FMath::Sqrt(Mu / FMath::Pow(OriginElements.SemiMajorAxisM, 3.0));
				const double MotionTarget = FMath::Sqrt(Mu / FMath::Pow(TargetElements.SemiMajorAxisM, 3.0));
				const double OriginPeriod = MotionOrigin > 0.0 ? 2.0 * UE_DOUBLE_PI / MotionOrigin : 86400.0;
				const double WindowStride = FMath::Min(
					2.0 * UE_DOUBLE_PI / FMath::Max(FMath::Abs(MotionOrigin - MotionTarget), MotionOrigin * 0.1),
					10.0 * OriginPeriod);
				const double HohmannT = UE_DOUBLE_PI * FMath::Sqrt(
					FMath::Pow(0.5 * (OriginElements.SemiMajorAxisM + TargetElements.SemiMajorAxisM), 3.0) / Mu);
				const double RefDep = bHaveBase ? FMath::Max(BasePlan.DepartureTimeSec, Now + 60.0) : Now + 120.0;
				const double RefTof = bHaveBase && BasePlan.TransferDurationSec > 10.0
					? BasePlan.TransferDurationSec : HohmannT;
				const int32 Windows = FMath::Clamp(Options.WindowCount, 1, 6);
				const int32 TofSamples = FMath::Clamp(Options.TofSamples, 2, 8);
				const double TofMin = FMath::Clamp(Options.TofMinFactor, 0.3, 1.5);
				const double TofMax = FMath::Max(Options.TofMaxFactor, TofMin + 0.1);
				// Seven heliocentric offsets locate the phase window; six parking-phase
				// samples across one revolution pick the cheapest feasible burn point
				// (the parking period is hours, the heliocentric window is days).
				const double DepOffsetsSec[] = {
					-2.0 * 86400.0, -86400.0, -21600.0, 0.0, 21600.0, 86400.0, 2.0 * 86400.0 };
				constexpr int32 PhaseSamples = 6;
				struct FTraj
				{
					FCosmTransferPlan Plan;
					double DepDvMps = 0.0;
					double VInfMps = 0.0;
					double TotalCircularMps = 0.0;
					double ArrivalPeM = 0.0;
					double ArrivalApM = 0.0;
					double ArrivalE = 0.0;
					int32 WindowIndex = 0;
					bool bLongWay = false;
				};
				TArray<FTraj> Trajectories;
				for (int32 Window = 0; Window < Windows; ++Window)
				{
					const double WindowCenter = RefDep + Window * WindowStride;
					for (const double OffsetSec : DepOffsetsSec)
					{
						for (int32 PhaseIndex = 0; PhaseIndex < PhaseSamples; ++PhaseIndex)
						{
							const double PhaseSec = (static_cast<double>(PhaseIndex) / PhaseSamples - 0.5) * ParkingPeriod;
							const double Dep = WindowCenter + OffsetSec + PhaseSec;
							if (Dep < Now + 60.0) { continue; }
							CosmKepler::FOrbitalState ODep;
							CosmKepler::FOrbitalState ParkingState;
							if (!CosmKepler::SolveState(OriginElements, Mu, Dep, ODep)
								|| !bHaveParking
								|| !CosmKepler::SolveState(OriginParkingElements, Origin.GM, Dep, ParkingState))
							{
								continue;
							}
							FVector L1, L2;
							for (int32 TofIndex = 0; TofIndex <= TofSamples; ++TofIndex)
							{
							const double Factor = FMath::Lerp(TofMin, TofMax,
								static_cast<double>(TofIndex) / TofSamples);
							const double Tof = RefTof * Factor;
							const double Arr = Dep + Tof;
							CosmKepler::FOrbitalState TArr;
							if (!CosmKepler::SolveState(TargetElements, Mu, Arr, TArr)) { continue; }
							const FVector N = FVector::CrossProduct(TArr.PosM, TArr.VelMps).GetSafeNormal();
							if (N.IsNearlyZero()) { continue; }
							const FVector U1 = ODep.PosM.GetSafeNormal();
							const FVector U2 = TArr.PosM.GetSafeNormal();
							const FVector CrossU = FVector::CrossProduct(U1, U2);
							double Dnu = FMath::Atan2(CrossU.Size(), FMath::Clamp(U1 | U2, -1.0, 1.0));
							if ((CrossU | N) < 0.0) { Dnu = 2.0 * UE_DOUBLE_PI - Dnu; }
							if (Dnu <= 0.0) { Dnu += 2.0 * UE_DOUBLE_PI; }
							const double Angles[2] = { Dnu, 2.0 * UE_DOUBLE_PI - Dnu };
							const int32 BranchCount = Options.bIncludeLongWay ? 2 : 1;
							for (int32 Branch = 0; Branch < BranchCount; ++Branch)
							{
								const double Angle = Angles[Branch];
								if (Angle <= 1.0e-6 || Angle >= 2.0 * UE_DOUBLE_PI - 1.0e-6) { continue; }
								FVector Aim = TArr.PosM;
								if (!CosmLambert::LambertVelocities(ODep.PosM, Aim, Tof, Mu, Angle, L1, L2))
								{
									continue;
								}
								bool bAimOk = true;
								if (TargetMu > 0.0 && TargetPeM > 0.0)
								{
									for (int32 Pass = 0; Pass < 8; ++Pass)
									{
										const FVector VRel = L2 - TArr.VelMps;
										const double VRelMag = VRel.Size();
										if (VRelMag < 1.0) { bAimOk = false; break; }
										const double ImpactM = TargetPeM * FMath::Sqrt(
											1.0 + 2.0 * TargetMu / (TargetPeM * VRelMag * VRelMag));
										const double AimM = FMath::Min(ImpactM, AimMaxM);
										FVector Side = FVector::CrossProduct(VRel.GetSafeNormal(), N).GetSafeNormal();
										if (Side.IsNearlyZero()) { Side = FVector::CrossProduct(VRel, TArr.PosM).GetSafeNormal(); }
										if (Side.IsNearlyZero()) { bAimOk = false; break; }
										Aim = TArr.PosM + Side * AimM;
										const FVector U2A = Aim.GetSafeNormal();
										const FVector CrossA = FVector::CrossProduct(U1, U2A);
										double AngleA = FMath::Atan2(CrossA.Size(), FMath::Clamp(U1 | U2A, -1.0, 1.0));
										if ((CrossA | N) < 0.0) { AngleA = 2.0 * UE_DOUBLE_PI - AngleA; }
										if (AngleA <= 0.0) { AngleA += 2.0 * UE_DOUBLE_PI; }
										if (Branch == 1) { AngleA = 2.0 * UE_DOUBLE_PI - AngleA; }
										if (!CosmLambert::LambertVelocities(ODep.PosM, Aim, Tof, Mu, AngleA, L1, L2))
										{
											bAimOk = false;
											break;
										}
									}
								}
								if (!bAimOk) { continue; }
								const FVector VInfCenter = L1 - ODep.VelMps;
								FVector EscapeVelocityMps;
								if (!CosmEncounterWindow::EscapeVelocity(
									ParkingState, Origin.GM, VInfCenter, ParkingMinPe, EscapeVelocityMps))
								{
									continue;
								}
								const double DepDv = (EscapeVelocityMps - ParkingState.VelMps).Size();
								if (!FMath::IsFinite(DepDv)) { continue; }
								FCosmTransferPlan Plan;
								double VInf = 0.0, ArrivalPeM = TargetPeM;
								if (!FillPlanFromStates(Center, Origin, Target, ODep.PosM, L1, TArr.PosM, TArr.VelMps,
									Mu, Dep, Arr, Angle, TargetPeM, false, Branch == 1, Now, Plan, VInf, ArrivalPeM))
								{
									continue;
								}
								Plan.OriginBody = Origin.Handle;
								Plan.OriginName = Origin.Name.ToString();
								Plan.bEscapeOrigin = true;
								Plan.bOptimizedWindow = true;
								const FTransitCaptureCosts CaptureCosts = EvaluateCaptureCosts(Target, ArrivalPeM, VInf);
								FTraj Traj;
								Traj.Plan = Plan;
								Traj.DepDvMps = DepDv;
								Traj.VInfMps = VInf;
								Traj.TotalCircularMps = DepDv + CaptureCosts.TotalCircularMps;
								Traj.ArrivalPeM = CaptureCosts.PeriapsisM;
								Traj.ArrivalApM = CaptureCosts.ApoapsisM;
								Traj.ArrivalE = CaptureCosts.Eccentricity;
								Traj.WindowIndex = Window;
								Traj.bLongWay = Branch == 1;
								FTraj* Existing = Trajectories.FindByPredicate(
									[&](const FTraj& T)
									{
										return T.WindowIndex == Window && T.bLongWay == Traj.bLongWay
											&& FMath::Abs((T.Plan.ArrivalTimeSec - T.Plan.DepartureTimeSec) - Tof) < 3600.0;
									});
								if (!Existing) { Trajectories.Add(MoveTemp(Traj)); }
								else if (Traj.TotalCircularMps < Existing->TotalCircularMps) { *Existing = MoveTemp(Traj); }
							}
						}
					}
					}
				}
				Trajectories.Sort([](const FTraj& A, const FTraj& B)
				{
					if (!FMath::IsNearlyEqual(A.TotalCircularMps, B.TotalCircularMps, 1.0))
					{
						return A.TotalCircularMps < B.TotalCircularMps;
					}
					return A.Plan.ArrivalTimeSec < B.Plan.ArrivalTimeSec;
				});
				TArray<FTraj> Picked;
				TArray<int32> PerWindow;
				PerWindow.Init(0, FMath::Max(1, Windows));
				const int32 MaxTrajectories = Options.bIncludeCaptureVariants ? 3 : 5;
				auto IsDistinct = [&Picked](const FTraj& T)
				{
					for (const FTraj& P : Picked)
					{
						if (P.bLongWay == T.bLongWay
							&& FMath::Abs(P.Plan.DepartureTimeSec - T.Plan.DepartureTimeSec) < 6.0 * 3600.0
							&& FMath::Abs(P.Plan.ArrivalTimeSec - T.Plan.ArrivalTimeSec) < 12.0 * 3600.0)
						{
							return false;
						}
					}
					return true;
				};
				for (const FTraj& T : Trajectories)
				{
					if (Picked.Num() >= MaxTrajectories) { break; }
					if (PerWindow.IsValidIndex(T.WindowIndex) && PerWindow[T.WindowIndex] >= 1) { continue; }
					if (!IsDistinct(T)) { continue; }
					Picked.Add(T);
					if (PerWindow.IsValidIndex(T.WindowIndex)) { ++PerWindow[T.WindowIndex]; }
				}
				if (Options.bIncludeLongWay)
				{
					// Keep the cheapest long-way arc visible next to the short-way rows.
					const FTraj* CheapestLong = Trajectories.FindByPredicate([](const FTraj& T) { return T.bLongWay; });
					if (CheapestLong && IsDistinct(*CheapestLong))
					{
						Picked.Add(*CheapestLong);
					}
				}
				if (!Trajectories.IsEmpty())
				{
					const FTraj* Fastest = nullptr;
					for (const FTraj& T : Trajectories)
					{
						if (!Fastest || T.Plan.TransferDurationSec < Fastest->Plan.TransferDurationSec)
						{
							Fastest = &T;
						}
					}
					if (Fastest && IsDistinct(*Fastest)) { Picked.Add(*Fastest); }
				}
				for (int32 Slot = 0; Slot < Picked.Num(); ++Slot)
				{
					const FTraj& T = Picked[Slot];
					const FTransitCaptureCosts Costs = EvaluateCaptureCosts(Target,
						T.ArrivalPeM > 0.0 ? T.ArrivalPeM : TargetParkingM, T.VInfMps);
					FCandidateDraft Draft;
					Draft.Plan = T.Plan;
					Draft.DepartureDvMps = T.DepDvMps;
					Draft.VInfMps = T.VInfMps;
					Draft.TotalCircularMps = T.TotalCircularMps;
					Draft.Capture = Costs;
					Draft.WindowIndex = T.WindowIndex;
					Draft.SlotIndex = Slot;
					Draft.bLongWay = T.bLongWay;
					Draft.Kind = T.bLongWay ? ECosmTransferCandidateKind::LambertLong : ECosmTransferCandidateKind::LambertShort;
					Draft.Source = T.bLongWay ? TEXT("Lambert long-way") : TEXT("Lambert short-way");
					Draft.Plan.DepartureDeltaVMps = Draft.DepartureDvMps;
					Draft.Plan.CaptureDeltaVMps = Costs.TotalCircularMps;
					Draft.Plan.DeltaVMps = Draft.DepartureDvMps + Costs.TotalCircularMps;
					AddCaptureVariants(OutCandidates, Draft, Route, Target, Options, AvailableDv, Now, false);
				}
			}
		}
		else
		{
			// Parent return / other escape legs keep the existing planner as the baseline.
			if (bHaveBase)
			{
				AddBaselineCandidate(OutCandidates, BasePlan, Route, Target, Options, AvailableDv, Now,
					TEXT("Parent return window"), 0);
			}
		}

		if (OutCandidates.IsEmpty())
		{
			return Fail(TEXT("No valid transfer candidates in the current search range"));
		}
		FinalizeCandidates(OutCandidates, Options, AvailableDv, Now);
		for (FCosmTransferCandidate& Candidate : OutCandidates)
		{
			Candidate.PlanId = Candidate.Key;
			Candidate.PlanVersion = FMath::Max(PlanVersion, 1u);
			Candidate.SourceStateVersion = SourceStateVersion;
			Candidate.bStale = false;
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmTransferCandidates: target=%s route=%d candidates=%d best=%.0f m/s available=%.0f"),
			*Target.Name.ToString(), Route.Num(), OutCandidates.Num(),
			OutCandidates[0].TotalDeltaVMps, AvailableDv);
		return true;
	}
}
