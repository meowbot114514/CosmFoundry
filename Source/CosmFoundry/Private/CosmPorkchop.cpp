#include "CosmPorkchop.h"

#include "CosmEncounterWindow.h"
#include "CosmKepler.h"
#include "CosmLambert.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTransferPlanner.h"
#include "CosmVesselActor.h"
#include "HAL/PlatformTime.h"

namespace CosmPorkchop
{
	namespace
	{
		FGrid FailGrid(const TCHAR* Message)
		{
			FGrid Grid;
			Grid.Error = Message;
			Grid.ObjectiveLabel = DefaultObjectiveLabel();
			return Grid;
		}

		double WrapProgradeAngle(const FVector& FromDir, const FVector& ToDir, const FVector& Normal, bool bLongWay)
		{
			const FVector Cross = FVector::CrossProduct(FromDir, ToDir);
			double Angle = FMath::Atan2(Cross.Size(), FMath::Clamp(FromDir | ToDir, -1.0, 1.0));
			if ((Cross | Normal) < 0.0)
			{
				Angle = 2.0 * UE_DOUBLE_PI - Angle;
			}
			if (Angle <= 0.0)
			{
				Angle += 2.0 * UE_DOUBLE_PI;
			}
			if (bLongWay)
			{
				Angle = 2.0 * UE_DOUBLE_PI - Angle;
			}
			return Angle;
		}
	}

	FGrid Compute(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmBodyHandle TargetHandle,
		const FOptions& Options, TFunction<bool()> ShouldCancel)
	{
		const double WallStart = FPlatformTime::Seconds();
		FGrid Grid = FailGrid(TEXT("PORKCHOP: not computed"));
		Grid.ObjectiveLabel = DefaultObjectiveLabel();
		Grid.ModelAssumption = TEXT("Two-body patched-conic estimate: heliocentric Lambert arc, escape burn from the current origin parking orbit and tangential capture at the target stock parking orbit; no plane-change optimisation.");
		const double Now = Vessel.GetStateUniverseTimeSec();
		Grid.NowSec = Now;
		const FCosmBodyHandle OriginHandle = Orbit.FindSOIBodyAtTime(Vessel.GetUniversePosMeters(), Now);
		FCosmBodyInfo CenterInfo, OriginInfo, TargetInfo;
		if (!Orbit.GetBodyInfoAtTime(OriginHandle, Now, OriginInfo)
			|| !Orbit.GetBodyInfoAtTime(TargetHandle, Now, TargetInfo))
		{
			Grid.Error = TEXT("PORKCHOP: current SOI or target body is unavailable");
			return Grid;
		}
		if (TargetHandle == OriginHandle)
		{
			Grid.Error = TEXT("PORKCHOP: pick a different target body");
			return Grid;
		}
		if (!TargetInfo.ParentHandle.IsValid() || TargetInfo.ParentHandle != OriginInfo.ParentHandle
			|| !Orbit.GetBodyInfoAtTime(OriginInfo.ParentHandle, Now, CenterInfo) || CenterInfo.GM <= 0.0)
		{
			Grid.Error = TEXT("PORKCHOP: target must orbit the same parent body (sibling transfer)");
			return Grid;
		}
		FOrbitalElements OriginElements, TargetElements;
		if (!Orbit.GetBodyElements(OriginHandle, OriginElements) || !Orbit.GetBodyElements(TargetHandle, TargetElements)
			|| OriginElements.SemiMajorAxisM <= 0.0 || TargetElements.SemiMajorAxisM <= 0.0)
		{
			Grid.Error = TEXT("PORKCHOP: origin/target orbit elements are unavailable");
			return Grid;
		}
		FOrbitalElements ParkingElements;
		FCosmBodyHandle ParkingParent;
		if (!Vessel.GetOrbitElements(ParkingElements, ParkingParent) || ParkingParent != OriginHandle
			|| ParkingElements.SemiMajorAxisM <= 0.0 || ParkingElements.Eccentricity >= 1.0
			|| OriginInfo.GM <= 0.0)
		{
			Grid.Error = TEXT("PORKCHOP: vessel needs a bound parking orbit around the origin body");
			return Grid;
		}
		if (TargetInfo.GM <= 0.0)
		{
			Grid.Error = TEXT("PORKCHOP: target body has no gravity field");
			return Grid;
		}

		const double Mu = CenterInfo.GM;
		const double TargetRadiusM = CosmTransferPlanner::ParkingRadiusForBody(TargetInfo);
		const double ParkingMinPe = OriginInfo.SurfaceRadiusM + FMath::Max(OriginInfo.AtmosphereTopM, 0.0) + 5000.0;
		const double HohmannT = UE_DOUBLE_PI * FMath::Sqrt(
			FMath::Pow(0.5 * (OriginElements.SemiMajorAxisM + TargetElements.SemiMajorAxisM), 3.0) / Mu);
		Grid.RefTofSec = HohmannT;
		const int32 DepCount = FMath::Clamp(Options.DepartureSamples, 2, 128);
		const int32 TofCount = FMath::Clamp(Options.TofSamples, 2, 128);
		const double Span = FMath::Clamp(Options.DepartureSpanSec, 86400.0, 3.0 * 365.0 * 86400.0);
		Grid.DepartureStartSec = Now + FMath::Max(Options.StartOffsetSec, 60.0);
		Grid.DepartureEndSec = Grid.DepartureStartSec + Span;
		const double TofMinFactor = FMath::Clamp(Options.TofMinFactor, 0.2, 5.0);
		const double TofMaxFactor = FMath::Clamp(FMath::Max(Options.TofMaxFactor, TofMinFactor + 0.05), 0.25, 6.0);
		Grid.TofStartSec = HohmannT * TofMinFactor;
		Grid.TofEndSec = HohmannT * TofMaxFactor;
		Grid.DepartureSamples = DepCount;
		Grid.TofSamples = TofCount;
		Grid.CenterBody = CenterInfo.Handle;
		Grid.OriginBody = OriginHandle;
		Grid.TargetBody = TargetHandle;
		Grid.Cells.SetNum(DepCount * TofCount);

		const double MaximumMs = Options.MaxComputeMs;
		bool bTimedOut = false;
		bool bCancelRequested = false;

		for (int32 DepIndex = 0; DepIndex < DepCount; ++DepIndex)
		{
			if (ShouldCancel && ShouldCancel())
			{
				bCancelRequested = true;
				break;
			}
			if (MaximumMs > 0.0 && (FPlatformTime::Seconds() - WallStart) * 1000.0 > MaximumMs)
			{
				bTimedOut = true;
				break;
			}
			const double DepFrac = DepCount > 1 ? static_cast<double>(DepIndex) / (DepCount - 1) : 0.0;
			const double DepSec = FMath::Lerp(Grid.DepartureStartSec, Grid.DepartureEndSec, DepFrac);
			CosmKepler::FOrbitalState OriginAtDep;
			CosmKepler::FOrbitalState ParkingAtDep;
			if (!CosmKepler::SolveState(OriginElements, Mu, DepSec, OriginAtDep)
				|| !CosmKepler::SolveState(ParkingElements, OriginInfo.GM, DepSec, ParkingAtDep))
			{
				continue;
			}
			const FVector OriginDir = OriginAtDep.PosM.GetSafeNormal();
			if (OriginDir.IsNearlyZero())
			{
				continue;
			}
			for (int32 TofIndex = 0; TofIndex < TofCount; ++TofIndex)
			{
				FCell& Cell = Grid.Cells[DepIndex * TofCount + TofIndex];
				Cell.DepIndex = DepIndex;
				Cell.TofIndex = TofIndex;
				Cell.DepartureSec = DepSec;
				const double TofFrac = TofCount > 1 ? static_cast<double>(TofIndex) / (TofCount - 1) : 0.0;
				const double TofSec = FMath::Lerp(Grid.TofStartSec, Grid.TofEndSec, TofFrac);
				Cell.TofSec = TofSec;
				Cell.ArrivalSec = DepSec + TofSec;
				++Grid.ComputedCells;

				CosmKepler::FOrbitalState TargetAtArrival;
				if (!CosmKepler::SolveState(TargetElements, Mu, Cell.ArrivalSec, TargetAtArrival))
				{
					continue;
				}
				const FVector TargetDir = TargetAtArrival.PosM.GetSafeNormal();
				const FVector Normal = FVector::CrossProduct(TargetAtArrival.PosM, TargetAtArrival.VelMps).GetSafeNormal();
				if (TargetDir.IsNearlyZero() || Normal.IsNearlyZero())
				{
					continue;
				}
				const double Angle = WrapProgradeAngle(OriginDir, TargetDir, Normal, Options.bLongWay);
				if (Angle <= 1.0e-5 || Angle >= 2.0 * UE_DOUBLE_PI - 1.0e-5)
				{
					continue;
				}
				FVector L1, L2;
				if (!CosmLambert::LambertVelocities(OriginAtDep.PosM, TargetAtArrival.PosM, TofSec, Mu, Angle, L1, L2))
				{
					continue;
				}
				const FVector VInfCenter = L1 - OriginAtDep.VelMps;
				FVector EscapeVelocityMps;
				if (!CosmEncounterWindow::EscapeVelocity(ParkingAtDep, OriginInfo.GM, VInfCenter,
					ParkingMinPe, EscapeVelocityMps))
				{
					continue;
				}
				const double DepDv = (EscapeVelocityMps - ParkingAtDep.VelMps).Size();
				const FVector VRelArr = L2 - TargetAtArrival.VelMps;
				const double ArrVInf = VRelArr.Size();
				const double CaptureSpeed = FMath::Sqrt(ArrVInf * ArrVInf + 2.0 * TargetInfo.GM / TargetRadiusM);
				const double CircularSpeed = FMath::Sqrt(TargetInfo.GM / TargetRadiusM);
				const double ArrDv = FMath::Max(0.0, CaptureSpeed - CircularSpeed);
				if (!FMath::IsFinite(DepDv) || !FMath::IsFinite(ArrDv) || !FMath::IsFinite(ArrVInf))
				{
					continue;
				}
				Cell.DepartureDeltaVMps = DepDv;
				Cell.ArrivalDeltaVMps = ArrDv;
				Cell.TotalDeltaVMps = DepDv + ArrDv;
				Cell.DepartureVInfMps = VInfCenter.Size();
				Cell.ArrivalVInfMps = ArrVInf;
				Cell.bValid = true;
				++Grid.ValidCells;
				if (Grid.BestDepIndex < 0 || Cell.TotalDeltaVMps < Grid.BestTotalDeltaVMps)
				{
					Grid.BestTotalDeltaVMps = Cell.TotalDeltaVMps;
					Grid.BestDepIndex = DepIndex;
					Grid.BestTofIndex = TofIndex;
					Grid.BestDepartureSec = DepSec;
					Grid.BestArrivalSec = Cell.ArrivalSec;
					Grid.BestTofSec = TofSec;
				}
			}
		}
		Grid.ComputeMs = (FPlatformTime::Seconds() - WallStart) * 1000.0;
		if (bCancelRequested || bTimedOut)
		{
			Grid.bCancelled = true;
			Grid.Error = bCancelRequested ? FString(TEXT("PORKCHOP: cancelled by request"))
				: FString::Printf(TEXT("PORKCHOP: timed out after %.0f ms"), MaximumMs);
		}
		if (Grid.ValidCells <= 0)
		{
			if (!Grid.bCancelled)
			{
				Grid.Error = TEXT("PORKCHOP: no valid Lambert cells in the selected range");
			}
			Grid.bValid = false;
			return Grid;
		}
		Grid.bValid = true;
		return Grid;
	}
} // namespace CosmPorkchop
