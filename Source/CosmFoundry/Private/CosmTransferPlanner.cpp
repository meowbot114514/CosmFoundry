#include "CosmTransferPlanner.h"

#include "CosmArchTrace.h"
#include "CosmKepler.h"
#include "CosmManeuverNode.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselActor.h"

namespace CosmTransferPlanner
{

	double WrapPositiveAngle(double Angle)
	{
		const double TwoPi = 2.0 * UE_DOUBLE_PI;
		Angle = FMath::Fmod(Angle, TwoPi);
		if (Angle < 0.0)
		{
			Angle += TwoPi;
		}
		return Angle;
	}

	static double SignedAngleBetween(
		const FVector& From, const FVector& To, const FVector& Normal)
	{
		const FVector A = From.GetSafeNormal();
		const FVector B = To.GetSafeNormal();
		if (A.IsNearlyZero() || B.IsNearlyZero())
		{
			return 0.0;
		}
		return FMath::Atan2(
			FVector::DotProduct(FVector::CrossProduct(A, B), Normal),
			FVector::DotProduct(A, B));
	}

	FString FormatDuration(double Seconds)
	{
		if (Seconds < 60.0)
		{
			return FString::Printf(TEXT("%.0f s"), Seconds);
		}
		if (Seconds < 86400.0)
		{
			return FString::Printf(
				TEXT("%.1f h"), Seconds / 3600.0);
		}
		return FString::Printf(TEXT("%.1f d"), Seconds / 86400.0);
	}

	double ParkingRadiusForBody(const FCosmBodyInfo& Body)
	{
		if (Body.SurfaceRadiusM <= 0.0)
		{
			return FMath::Max(Body.SOIRadiusM * 0.5, 10000.0);
		}
		const double AltM = Body.AtmosphereTopM > 0.0
			? FMath::Max(200000.0, Body.AtmosphereTopM + 20000.0)
			: (Body.SurfaceRadiusM < 1000000.0 ? 80000.0 : 100000.0);
		return Body.SurfaceRadiusM + AltM;
	}

	static double ParkingAltitudeForBody(const FCosmBodyInfo& Body)
	{
		return FMath::Max(ParkingRadiusForBody(Body)
			- Body.SurfaceRadiusM, 0.0);
	}

	bool BuildPlan(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmBodyHandle TargetHandle,
		FCosmTransferPlan& OutPlan)
	{
		COSM_ARCH_SCOPE_CAT(TEXT("BuildTransferPlan"), TEXT("Planner"));
		OutPlan = FCosmTransferPlan();

		const double Now = Vessel.GetStateUniverseTimeSec();
		FCosmBodyInfo Current;
		FCosmBodyInfo Target;
		const FCosmBodyHandle CurrentHandle =
			Orbit.FindSOIBodyAtTime(Vessel.GetUniversePosMeters(), Now);
		if (!Orbit.GetBodyInfoAtTime(CurrentHandle, Now, Current)
			|| !Orbit.GetBodyInfoAtTime(TargetHandle, Now, Target))
		{
			return false;
		}

		const bool bLocal = Target.ParentHandle == Current.Handle;
		const bool bSibling = Current.ParentHandle.IsValid()
			&& Target.ParentHandle == Current.ParentHandle;
		if (!bLocal && !bSibling)
		{
			return false;
		}

		FCosmBodyInfo Center;
		if (!Orbit.GetBodyInfoAtTime(
			bLocal ? Current.Handle : Current.ParentHandle, Now, Center)
			|| Center.GM <= 0.0)
		{
			return false;
		}

		const double Mu = Center.GM;

		FVector OriginRel = bLocal
			? Vessel.GetUniversePosMeters() - Center.UniPosM
			: Current.UniPosM - Center.UniPosM;
		FVector TargetRel = Target.UniPosM - Center.UniPosM;
		FVector TargetVelRel = Target.UniVelMps - Center.UniVelMps;
		if (OriginRel.IsNearlyZero() || TargetRel.IsNearlyZero())
		{
			return false;
		}

		// A low-altitude vessel still plans from a sane parking orbit above the
		// atmosphere. Use the actual radius when the launch handoff is already
		// above it; otherwise the transfer would be short of the target.
		const double MinParkingR = Center.SurfaceRadiusM
			+ FMath::Max(5000.0, Center.AtmosphereTopM + 5000.0);
		double OriginR = OriginRel.Size();
		if (OriginR < MinParkingR)
		{
			OriginRel = OriginRel.GetSafeNormal() * MinParkingR;
			OriginR = MinParkingR;
		}
		const double TargetRNow = TargetRel.Size();
		if (TargetRNow < 1000.0)
		{
			return false;
		}

		const double AT = 0.5 * (OriginR + TargetRNow);
		const double E = FMath::Abs(TargetRNow - OriginR)
			/ FMath::Max(OriginR + TargetRNow, 1.0);
		const double TransferDuration = UE_DOUBLE_PI
			* FMath::Sqrt(AT * AT * AT / Mu);
		const double NOrigin = FMath::Sqrt(Mu / (OriginR * OriginR * OriginR));
		const double NTarget = FMath::Sqrt(Mu / (TargetRNow * TargetRNow * TargetRNow));

		FVector Normal = FVector::CrossProduct(TargetRel, TargetVelRel).GetSafeNormal();
		if (Normal.IsNearlyZero())
		{
			Normal = FVector::CrossProduct(OriginRel, TargetRel).GetSafeNormal();
		}
		if (Normal.IsNearlyZero())
		{
			Normal = FVector(0.0, 0.0, 1.0);
		}

		const double CurrentPhase = SignedAngleBetween(OriginRel, TargetRel, Normal);
		const double RequiredPhase = UE_DOUBLE_PI - NTarget * TransferDuration;
		const double DeltaPhase = WrapPositiveAngle(RequiredPhase - CurrentPhase);
		const double RelativeRate = NTarget - NOrigin;

		double Wait = 0.0;
		if (FMath::Abs(RelativeRate) > 1.0e-15)
		{
			const double Synodic = 2.0 * UE_DOUBLE_PI / FMath::Abs(RelativeRate);
			Wait = DeltaPhase / RelativeRate;
			Wait = FMath::Fmod(Wait, Synodic);
			if (Wait < 0.0)
			{
				Wait += Synodic;
			}
		}
		if (Wait < 1.0)
		{
			Wait = 0.0;
		}

		const double Departure = Now + Wait;
		const double Arrival = Departure + TransferDuration;

		FOrbitalElements TargetElements;
		CosmKepler::FOrbitalState TargetDepState;
		CosmKepler::FOrbitalState TargetArrState;
		if (!Orbit.GetBodyElements(Target.Handle, TargetElements)
			|| !CosmKepler::SolveState(TargetElements, Mu, Departure, TargetDepState)
			|| !CosmKepler::SolveState(TargetElements, Mu, Arrival, TargetArrState))
		{
			TargetDepState.PosM = TargetRel;
			TargetArrState.PosM = TargetRel;
		}

		CosmKepler::FOrbitalState OriginDepState;
		if (bLocal)
		{
			FOrbitalElements VesselElements;
			FCosmBodyHandle VesselParent;
			if (Vessel.GetOrbitElements(VesselElements, VesselParent)
				&& VesselParent == Current.Handle
				&& CosmKepler::SolveState(VesselElements, Mu, Departure, OriginDepState))
			{
				// Vessel state at the window.
			}
			else
			{
				OriginDepState.PosM = OriginRel;
				OriginDepState.VelMps = FVector::CrossProduct(
					Normal, OriginRel.GetSafeNormal()) * NOrigin * OriginR;
			}
		}
		else
		{
			FOrbitalElements OriginElements;
			if (Orbit.GetBodyElements(Current.Handle, OriginElements)
				&& CosmKepler::SolveState(OriginElements, Mu, Departure, OriginDepState))
			{
				// Origin body state at the window.
			}
			else
			{
				OriginDepState.PosM = OriginRel;
				OriginDepState.VelMps = Current.UniVelMps - Center.UniVelMps;
			}
		}

		const double DepartureR = FMath::Max(OriginDepState.PosM.Size(), 1000.0);
		const bool bOutbound = DepartureR < TargetRNow;
		const FVector PeriapsisDir = bOutbound
			? OriginDepState.PosM.GetSafeNormal()
			: -OriginDepState.PosM.GetSafeNormal();
		FVector ProgradeQ = FVector::CrossProduct(Normal, PeriapsisDir).GetSafeNormal();
		if (ProgradeQ.IsNearlyZero())
		{
			ProgradeQ = FVector(0.0, 1.0, 0.0);
		}

		const double StartNu = bOutbound ? 0.0 : UE_DOUBLE_PI;
		const double EndNu = bOutbound ? UE_DOUBLE_PI : 2.0 * UE_DOUBLE_PI;
		const double TransferP = AT * (1.0 - E * E);
		const double VTransfer = FMath::Sqrt(
			Mu * (2.0 / DepartureR - 1.0 / AT));
		const FVector VelocityDir = (
			-PeriapsisDir * FMath::Sin(StartNu)
			+ ProgradeQ * (E + FMath::Cos(StartNu))).GetSafeNormal();
		const FVector DepartureVel = VelocityDir * VTransfer;

		OutPlan.bValid = true;
		OutPlan.bLocalMoonTransfer = bLocal;
		OutPlan.OriginName = bLocal ? TEXT("SHIP") : Current.Name.ToString();
		OutPlan.TargetName = Target.Name.ToString();
		OutPlan.CenterName = Center.Name.ToString();
		OutPlan.OriginBody = bLocal ? Current.Handle : Current.Handle;
		OutPlan.TargetBody = Target.Handle;
		OutPlan.CenterBody = Center.Handle;
		OutPlan.CreatedTimeSec = Now;
		OutPlan.DepartureTimeSec = Departure;
		OutPlan.ArrivalTimeSec = Arrival;
		OutPlan.TimeToWindowSec = Wait;
		OutPlan.CenterGM = Mu;
		OutPlan.OriginRadiusM = DepartureR;
		OutPlan.TargetRadiusM = TargetRNow;
		OutPlan.TransferSemiMajorM = AT;
		OutPlan.TransferEccentricity = E;
		OutPlan.TransferParameterM = TransferP;
		OutPlan.TransferDurationSec = TransferDuration;
		OutPlan.PlaneP = PeriapsisDir;
		OutPlan.PlaneQ = ProgradeQ;
		OutPlan.PlaneNormal = Normal;
		OutPlan.StartTrueAnomalyRad = StartNu;
		OutPlan.EndTrueAnomalyRad = EndNu;
		OutPlan.PhaseAngleDeg = FMath::RadiansToDegrees(
			WrapPositiveAngle(CurrentPhase));
		OutPlan.RequiredPhaseDeg = FMath::RadiansToDegrees(
			WrapPositiveAngle(RequiredPhase));
		OutPlan.DepartureRelM = OriginDepState.PosM.GetSafeNormal() * DepartureR;
		OutPlan.DepartureRelVelMps = DepartureVel;
		OutPlan.ArrivalRelM = TargetArrState.PosM;

		if (bLocal)
		{
			OutPlan.DeltaVMps = (DepartureVel - OriginDepState.VelMps).Size();
			OutPlan.VInfMps = 0.0;
		}
		else
		{
			OutPlan.VInfMps = (DepartureVel - OriginDepState.VelMps).Size();
			const double ParkingR = Current.SurfaceRadiusM + OutPlan.ParkingAltitudeM;
			const double ParkingGM = Current.GM > 0.0
				? Current.GM : 9.81 * Current.SurfaceRadiusM * Current.SurfaceRadiusM;
			const double VCirc = FMath::Sqrt(ParkingGM / ParkingR);
			const double VEsc = FMath::Sqrt(2.0 * ParkingGM / ParkingR);
			OutPlan.DeltaVMps = FMath::Sqrt(
				VEsc * VEsc + OutPlan.VInfMps * OutPlan.VInfMps) - VCirc;
		}

		OutPlan.Status = FString::Printf(
			TEXT("%s -> %s via %s  window +%s  phase %.0f/%.0f deg  dv %.2f km/s%s"),
			*OutPlan.OriginName, *OutPlan.TargetName, *OutPlan.CenterName,
			*FormatDuration(Wait), OutPlan.PhaseAngleDeg, OutPlan.RequiredPhaseDeg,
			OutPlan.DeltaVMps / 1000.0,
			bLocal ? TEXT("  (local moon transfer)") : TEXT("  (interplanetary)"));

		return true;
	}

	bool BuildRoute(const UCosmOrbitSubsystem& Orbit, FCosmBodyHandle Start, FCosmBodyHandle TargetHandle,
		TArray<FCosmTransferRouteStep>& OutRoute)
	{
		COSM_ARCH_SCOPE_CAT(TEXT("BuildTransferRoute"), TEXT("Planner"));
		OutRoute.Reset();
		if (!Start.IsValid() || !TargetHandle.IsValid() || Start == TargetHandle)
		{
			return false;
		}
		const FCosmBodyHandle Root = Orbit.GetRootBodyHandle();
		if (TargetHandle == Root)
		{
			// The star is a navigation target, not a landing/capture destination.
			return false;
		}

		TArray<FCosmBodyHandle> StartPath;
		TArray<FCosmBodyHandle> TargetPath;
		auto BuildPath = [&Orbit](FCosmBodyHandle Handle, TArray<FCosmBodyHandle>& Path)
		{
			for (int32 Guard = 0; Guard < 32 && Handle.IsValid(); ++Guard)
			{
				Path.Add(Handle);
				FCosmBodyInfo Info;
				if (!Orbit.GetBodyInfo(Handle, Info))
				{
					return false;
				}
				Handle = Info.ParentHandle;
			}
			return Path.Num() > 0;
		};
		if (!BuildPath(Start, StartPath) || !BuildPath(TargetHandle, TargetPath))
		{
			return false;
		}

		int32 StartLcaIndex = INDEX_NONE;
		int32 TargetLcaIndex = INDEX_NONE;
		for (int32 I = 0; I < StartPath.Num() && StartLcaIndex == INDEX_NONE; ++I)
		{
			for (int32 J = 0; J < TargetPath.Num(); ++J)
			{
				if (StartPath[I] == TargetPath[J])
				{
					StartLcaIndex = I;
					TargetLcaIndex = J;
					break;
				}
			}
		}
		if (StartLcaIndex == INDEX_NONE || TargetLcaIndex == INDEX_NONE)
		{
			return false;
		}
		const FCosmBodyHandle Lca = StartPath[StartLcaIndex];

		auto AddStep = [&Orbit, &OutRoute](
			ECosmTransferLegKind Kind,
			FCosmBodyHandle Center,
			FCosmBodyHandle Origin,
			FCosmBodyHandle Target,
			bool bTargetIsCenter)
		{
			FCosmBodyInfo OInfo;
			FCosmBodyInfo CInfo;
			FCosmBodyInfo TInfo;
			Orbit.GetBodyInfo(Origin, OInfo);
			Orbit.GetBodyInfo(Center, CInfo);
			Orbit.GetBodyInfo(Target, TInfo);

			FCosmTransferRouteStep Step;
			Step.Kind = Kind;
			Step.CenterBody = Center;
			Step.OriginBody = Origin;
			Step.TargetBody = Target;
			Step.bTargetIsCenter = bTargetIsCenter;
			switch (Kind)
			{
			case ECosmTransferLegKind::ParentReturn:
				Step.Label = FString::Printf(TEXT("%s -> %s (escape)"),
					*OInfo.Name.ToString(), *TInfo.Name.ToString());
				break;
			case ECosmTransferLegKind::Sibling:
				Step.Label = FString::Printf(TEXT("%s -> %s via %s"),
					*OInfo.Name.ToString(), *TInfo.Name.ToString(),
					*CInfo.Name.ToString());
				break;
			default:
				Step.Label = FString::Printf(TEXT("%s -> %s"),
					*CInfo.Name.ToString(), *TInfo.Name.ToString());
				break;
			}
			OutRoute.Add(Step);
		};

		if (Lca == Start)
		{
			// Descend from the current SOI to a descendant target.
			for (int32 I = TargetLcaIndex; I > 0; --I)
			{
				AddStep(ECosmTransferLegKind::Local,
					TargetPath[I], TargetPath[I], TargetPath[I - 1], false);
			}
		}
		else if (Lca == TargetHandle)
		{
			// Climb to an ancestor target (usually a moon returning to its planet).
			for (int32 I = 0; I < StartLcaIndex; ++I)
			{
				AddStep(ECosmTransferLegKind::ParentReturn,
					StartPath[I + 1], StartPath[I], StartPath[I + 1], true);
			}
		}
		else
		{
			const FCosmBodyHandle StartBranch = StartLcaIndex > 0
				? StartPath[StartLcaIndex - 1] : Lca;
			const FCosmBodyHandle TargetBranch = TargetLcaIndex > 0
				? TargetPath[TargetLcaIndex - 1] : Lca;

			for (int32 I = 0; I + 1 < StartLcaIndex; ++I)
			{
				AddStep(ECosmTransferLegKind::ParentReturn,
					StartPath[I + 1], StartPath[I], StartPath[I + 1], true);
			}
			if (StartBranch != TargetBranch)
			{
				AddStep(ECosmTransferLegKind::Sibling,
					Lca, StartBranch, TargetBranch, false);
			}
			for (int32 I = TargetLcaIndex - 1; I > 0; --I)
			{
				AddStep(ECosmTransferLegKind::Local,
					TargetPath[I], TargetPath[I], TargetPath[I - 1], false);
			}
		}

		return !OutRoute.IsEmpty();
	}

	static bool BuildEscapePlan(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel,
		const FCosmTransferRouteStep& Step, FCosmTransferPlan& OutPlan)
	{
		COSM_ARCH_SCOPE_CAT(TEXT("BuildEscapeTransferPlan"), TEXT("Planner"));
		OutPlan = FCosmTransferPlan();
		const double Now = Vessel.GetStateUniverseTimeSec();
		FCosmBodyInfo Origin;
		FCosmBodyInfo Center;
		FCosmBodyInfo Target;
		if (!Orbit.GetBodyInfoAtTime(Step.OriginBody, Now, Origin)
			|| !Orbit.GetBodyInfoAtTime(Step.CenterBody, Now, Center)
			|| !Orbit.GetBodyInfoAtTime(Step.TargetBody, Now, Target))
		{
			return false;
		}
		const bool bParentReturn = Step.bTargetIsCenter
			|| Step.TargetBody == Step.CenterBody;
		if (Step.Kind != ECosmTransferLegKind::Sibling
			&& Step.Kind != ECosmTransferLegKind::ParentReturn)
		{
			return false;
		}
		if (Origin.ParentHandle != Center.Handle
			|| (!bParentReturn && Target.ParentHandle != Center.Handle))
		{
			return false;
		}
		if (Center.GM <= 0.0 || Origin.GM <= 0.0
			|| (bParentReturn && Center.SurfaceRadiusM <= 0.0)
			|| (!bParentReturn && Target.GM <= 0.0))
		{
			return false;
		}

		const double MuC = Center.GM;
		const double MuO = Origin.GM;
		const FVector OriginRel = Origin.UniPosM - Center.UniPosM;
		const FVector OriginVel = Origin.UniVelMps - Center.UniVelMps;
		FVector TargetRel = Target.UniPosM - Center.UniPosM;
		FVector TargetVel = Target.UniVelMps - Center.UniVelMps;
		if (bParentReturn)
		{
			TargetRel = OriginRel;
			TargetVel = OriginVel;
		}
		if (OriginRel.IsNearlyZero()
			|| (!bParentReturn && TargetRel.IsNearlyZero()))
		{
			return false;
		}

		const double ROriginNowM = OriginRel.Size();
		const double RTargetNowM = bParentReturn
			? ParkingRadiusForBody(Center) : TargetRel.Size();
		FVector Normal = FVector::CrossProduct(OriginRel, OriginVel).GetSafeNormal();
		if (Normal.IsNearlyZero() && !bParentReturn)
		{
			Normal = FVector::CrossProduct(TargetRel, TargetVel).GetSafeNormal();
		}
		if (Normal.IsNearlyZero())
		{
			Normal = FVector(0.0, 0.0, 1.0);
		}

		FOrbitalElements OriginElements;
		FOrbitalElements TargetElements;
		const bool bHaveOriginElements =
			Orbit.GetBodyElements(Origin.Handle, OriginElements);
		const bool bHaveTargetElements =
			!bParentReturn && Orbit.GetBodyElements(Target.Handle, TargetElements);
		const double AOriginM = bHaveOriginElements
			&& OriginElements.SemiMajorAxisM > 0.0
			? OriginElements.SemiMajorAxisM : ROriginNowM;
		const double ATargetM = bHaveTargetElements
			&& TargetElements.SemiMajorAxisM > 0.0
			? TargetElements.SemiMajorAxisM : RTargetNowM;
		const double NOrigin = FMath::Sqrt(MuC / (AOriginM * AOriginM * AOriginM));
		const double NTarget = FMath::Sqrt(MuC / (ATargetM * ATargetM * ATargetM));
		const double TransferAM = 0.5 * (ROriginNowM + RTargetNowM);
		const double TransferEM = FMath::Abs(RTargetNowM - ROriginNowM)
			/ FMath::Max(ROriginNowM + RTargetNowM, 1.0);
		const double TransferDurationSec = UE_DOUBLE_PI
			* FMath::Sqrt(TransferAM * TransferAM * TransferAM / MuC);

		double WaitSec = 0.0;
		double CurrentPhaseDeg = 0.0;
		double RequiredPhaseDeg = 0.0;
		if (!bParentReturn)
		{
			const double CurrentPhase = SignedAngleBetween(
				OriginRel, TargetRel, Normal);
			const double RequiredPhase = UE_DOUBLE_PI - NTarget * TransferDurationSec;
			const double DeltaPhase = WrapPositiveAngle(RequiredPhase - CurrentPhase);
			const double RelativeRate = NTarget - NOrigin;
			if (FMath::Abs(RelativeRate) > 1.0e-15)
			{
				const double Synodic = 2.0 * UE_DOUBLE_PI / FMath::Abs(RelativeRate);
				WaitSec = DeltaPhase / RelativeRate;
				WaitSec = FMath::Fmod(WaitSec, Synodic);
				if (WaitSec < 0.0)
				{
					WaitSec += Synodic;
				}
			}
			if (WaitSec < 1.0)
			{
				WaitSec = 0.0;
			}
			CurrentPhaseDeg = FMath::RadiansToDegrees(WrapPositiveAngle(CurrentPhase));
			RequiredPhaseDeg = FMath::RadiansToDegrees(
				WrapPositiveAngle(RequiredPhase));
		}

		const double Departure = Now + WaitSec;
		const double Arrival = Departure + TransferDurationSec;

		auto SolveBodyState = [&Orbit, MuC](
			const FCosmBodyHandle& Handle,
			double AtTime,
			const FVector& FallbackPos,
			const FVector& FallbackVel,
			CosmKepler::FOrbitalState& OutState)
		{
			FOrbitalElements Elements;
			if (Orbit.GetBodyElements(Handle, Elements)
				&& CosmKepler::SolveState(Elements, MuC, AtTime, OutState))
			{
				return true;
			}
			OutState.PosM = FallbackPos;
			OutState.VelMps = FallbackVel;
			return false;
		};

		CosmKepler::FOrbitalState OriginDepState;
		CosmKepler::FOrbitalState TargetArrState;
		SolveBodyState(Origin.Handle, Departure, OriginRel, OriginVel, OriginDepState);
		if (!bParentReturn)
		{
			SolveBodyState(Target.Handle, Arrival, TargetRel, TargetVel, TargetArrState);
		}
		else
		{
			TargetArrState.PosM = FVector::ZeroVector;
			TargetArrState.VelMps = FVector::ZeroVector;
		}

		const double ROriginM = OriginDepState.PosM.Size();
		const double RTargetM = bParentReturn
			? ParkingRadiusForBody(Center) : TargetArrState.PosM.Size();
		if (ROriginM < 1000.0 || RTargetM < 1000.0)
		{
			return false;
		}
		const bool bOutbound = ROriginM < RTargetM;
		const FVector PeriapsisDir = bOutbound
			? OriginDepState.PosM.GetSafeNormal()
			: -OriginDepState.PosM.GetSafeNormal();
		FVector ProgradeQ = FVector::CrossProduct(
			Normal, PeriapsisDir).GetSafeNormal();
		if (ProgradeQ.IsNearlyZero())
		{
			ProgradeQ = OriginDepState.VelMps.GetSafeNormal();
		}
		if (ProgradeQ.IsNearlyZero())
		{
			return false;
		}

		FVector TransferNormal = FVector::CrossProduct(
			OriginDepState.PosM, OriginDepState.VelMps).GetSafeNormal();
		if (TransferNormal.IsNearlyZero())
		{
			TransferNormal = Normal;
		}
		const double StartNu = bOutbound ? 0.0 : UE_DOUBLE_PI;
		const double EndNu = bOutbound ? UE_DOUBLE_PI : 2.0 * UE_DOUBLE_PI;
		const double TransferP = TransferAM * (1.0 - TransferEM * TransferEM);
		const double VTransfer = FMath::Sqrt(
			MuC * (2.0 / ROriginM - 1.0 / TransferAM));
		const FVector DepartureVel = (
			-PeriapsisDir * FMath::Sin(StartNu)
			+ ProgradeQ * (TransferEM + FMath::Cos(StartNu))).GetSafeNormal()
			* VTransfer;

		double ParkingRadiusOriginM = ParkingRadiusForBody(Origin);
		const FCosmBodyHandle VesselSoi =
			Orbit.FindSOIBodyAtTime(Vessel.GetUniversePosMeters(), Now);
		if (VesselSoi == Origin.Handle)
		{
			const double CurrentRM = FVector::Dist(
				Vessel.GetUniversePosMeters(), Origin.UniPosM);
			if (CurrentRM > Origin.SurfaceRadiusM + 10000.0
				&& CurrentRM < FMath::Max(Origin.SOIRadiusM * 0.9, 1.0))
			{
				ParkingRadiusOriginM = CurrentRM;
			}
		}
		const double VCircOrigin = FMath::Sqrt(MuO / ParkingRadiusOriginM);
		const double VInfOrigin = (DepartureVel - OriginDepState.VelMps).Size();
		const double DepartureDv = FMath::Max(
			FMath::Sqrt(2.0 * MuO / ParkingRadiusOriginM
				+ VInfOrigin * VInfOrigin) - VCircOrigin, 0.0);

		double CaptureDv = 0.0;
		FVector ArrivalRelM = FVector::ZeroVector;
		if (bParentReturn)
		{
			const double VArrival = FMath::Sqrt(
				MuC * (2.0 / RTargetM - 1.0 / TransferAM));
			const double VCircCenter = FMath::Sqrt(MuC / RTargetM);
			CaptureDv = FMath::Max(VArrival - VCircCenter, 0.0);
			ArrivalRelM = PeriapsisDir * RTargetM;
		}
		else
		{
			const double VArrival = FMath::Sqrt(
				MuC * (2.0 / RTargetM - 1.0 / TransferAM));
			const FVector ArrivalVel = (
				-PeriapsisDir * FMath::Sin(EndNu)
				+ ProgradeQ * (TransferEM + FMath::Cos(EndNu))).GetSafeNormal()
				* VArrival;
			const double VInfTarget = (ArrivalVel - TargetArrState.VelMps).Size();
			const double ParkingRadiusTargetM = ParkingRadiusForBody(Target);
			const double VCircTarget = FMath::Sqrt(Target.GM / ParkingRadiusTargetM);
			CaptureDv = FMath::Max(
				FMath::Sqrt(2.0 * Target.GM / ParkingRadiusTargetM
					+ VInfTarget * VInfTarget) - VCircTarget, 0.0);
			ArrivalRelM = TargetArrState.PosM;
		}

		OutPlan.bValid = true;
		OutPlan.bLocalMoonTransfer = false;
		OutPlan.bEscapeOrigin = true;
		OutPlan.bTargetIsCenter = bParentReturn;
		OutPlan.OriginName = Origin.Name.ToString();
		OutPlan.TargetName = bParentReturn ? Center.Name.ToString() : Target.Name.ToString();
		OutPlan.CenterName = Center.Name.ToString();
		OutPlan.OriginBody = Origin.Handle;
		OutPlan.TargetBody = bParentReturn ? Center.Handle : Target.Handle;
		OutPlan.CenterBody = Center.Handle;
		OutPlan.CreatedTimeSec = Now;
		OutPlan.DepartureTimeSec = Departure;
		OutPlan.ArrivalTimeSec = Arrival;
		OutPlan.TimeToWindowSec = WaitSec;
		OutPlan.CenterGM = MuC;
		OutPlan.OriginRadiusM = ROriginM;
		OutPlan.TargetRadiusM = RTargetM;
		OutPlan.TransferSemiMajorM = TransferAM;
		OutPlan.TransferEccentricity = TransferEM;
		OutPlan.TransferParameterM = TransferP;
		OutPlan.TransferDurationSec = TransferDurationSec;
		OutPlan.PlaneP = PeriapsisDir;
		OutPlan.PlaneQ = ProgradeQ;
		OutPlan.PlaneNormal = TransferNormal;
		OutPlan.StartTrueAnomalyRad = StartNu;
		OutPlan.EndTrueAnomalyRad = EndNu;
		OutPlan.PhaseAngleDeg = CurrentPhaseDeg;
		OutPlan.RequiredPhaseDeg = RequiredPhaseDeg;
		OutPlan.VInfMps = VInfOrigin;
		OutPlan.DepartureDeltaVMps = DepartureDv;
		OutPlan.CaptureDeltaVMps = CaptureDv;
		OutPlan.DeltaVMps = DepartureDv + CaptureDv;
		OutPlan.DepartureRelM = OriginDepState.PosM;
		OutPlan.DepartureRelVelMps = DepartureVel;
		OutPlan.ArrivalRelM = ArrivalRelM;
		OutPlan.ParkingAltitudeM = ParkingAltitudeForBody(Origin);
		OutPlan.Status = FString::Printf(
			TEXT("%s -> %s via %s  window +%s  esc %.2f + cap %.2f = %.2f km/s%s"),
			*OutPlan.OriginName, *OutPlan.TargetName, *OutPlan.CenterName,
			*FormatDuration(WaitSec), DepartureDv / 1000.0,
			CaptureDv / 1000.0, OutPlan.DeltaVMps / 1000.0,
			bParentReturn ? TEXT("  (parent return)") : TEXT("  (sibling transfer)"));
		return true;
	}

	bool BuildLegPlan(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, const FCosmTransferRouteStep& Step,
		FCosmTransferPlan& OutPlan)
	{
		if (Step.Kind == ECosmTransferLegKind::Local)
		{
			if (!BuildPlan(Orbit, Vessel, Step.TargetBody, OutPlan))
			{
				return false;
			}
			FCosmBodyInfo Center;
			FCosmBodyInfo Target;
			if (!Orbit.GetBodyInfoAtTime(Step.CenterBody, OutPlan.CreatedTimeSec, Center)
				|| !Orbit.GetBodyInfoAtTime(Step.TargetBody, OutPlan.CreatedTimeSec, Target))
			{
				return false;
			}
			const double MuC = Center.GM;
			const double MuT = Target.GM;
			const double RTarget = FVector::Dist(Target.UniPosM, Center.UniPosM);
			const double TransferA = OutPlan.TransferSemiMajorM;
			if (MuC <= 0.0 || MuT <= 0.0 || TransferA <= 0.0 || RTarget < 1000.0)
			{
				return false;
			}
			const double VArrival = FMath::Sqrt(
				MuC * (2.0 / RTarget - 1.0 / TransferA));
			const double VTargetOrbit = FVector::Dist(
				Target.UniVelMps, Center.UniVelMps);
			const double VInfTarget = FMath::Abs(VArrival - VTargetOrbit);
			const double ParkingRadius = ParkingRadiusForBody(Target);
			const double VCirc = FMath::Sqrt(MuT / ParkingRadius);
			const double CaptureDv = FMath::Max(
				FMath::Sqrt(2.0 * MuT / ParkingRadius
					+ VInfTarget * VInfTarget) - VCirc, 0.0);
			OutPlan.bEscapeOrigin = false;
			OutPlan.bTargetIsCenter = false;
			OutPlan.DepartureDeltaVMps = OutPlan.DeltaVMps;
			OutPlan.CaptureDeltaVMps = CaptureDv;
			OutPlan.DeltaVMps += CaptureDv;
			OutPlan.Status += FString::Printf(
				TEXT("  cap %.2f km/s  total %.2f km/s"),
				CaptureDv / 1000.0, OutPlan.DeltaVMps / 1000.0);
			return true;
		}
		if (!BuildEscapePlan(Orbit, Vessel, Step, OutPlan)) { return false; }
		if (Step.Kind == ECosmTransferLegKind::ParentReturn && Vessel.GetVelocityReferenceBody() == Step.OriginBody)
		{
			if (!OptimizeParentReturn(Orbit, Vessel, OutPlan))
			{
				OutPlan.bValid = false;
				return false;
			}
		}
		if (Step.Kind == ECosmTransferLegKind::Sibling && !OutPlan.bTargetIsCenter)
		{
			OptimizeSiblingWindow(Orbit, Vessel, OutPlan);
		}
		return true;
	}

	bool EvaluateMissionConic(
		const FVector& RelPosM, const FVector& RelVelMps, double Mu,
		FCosmMissionConic& Out)
	{
		Out = FCosmMissionConic();
		const double RMag = RelPosM.Size();
		const FVector H = FVector::CrossProduct(RelPosM, RelVelMps);
		const double HMag = H.Size();
		if (Mu <= 0.0 || RMag < 1.0 || HMag < 1.0)
		{
			return false;
		}
		const FVector EVec = FVector::CrossProduct(RelVelMps, H) / Mu
			- RelPosM / RMag;
		const double E = EVec.Size();
		Out.bValid = true;
		Out.Eccentricity = E;
		Out.PeriapsisM = (HMag * HMag / Mu) / FMath::Max(1.0 + E, 1.0e-9);
		Out.PeriapsisDir = E > 1.0e-8 ? EVec / E : RelPosM / RMag;
		Out.Normal = H / HMag;
		return true;
	}

	double TimeToApsisFromElements(
		const FOrbitalElements& Elements, double Mu, double NowSec,
		bool bApoapsis)
	{
		const double A = Elements.SemiMajorAxisM;
		const double E = Elements.Eccentricity;
		if (Mu <= 0.0 || A <= 0.0 || E < 0.0 || E >= 1.0)
		{
			return 0.0;
		}
		const double N = FMath::Sqrt(Mu / (A * A * A));
		if (N <= 0.0)
		{
			return 0.0;
		}
		const double M = CosmTransferPlanner::WrapPositiveAngle(
			Elements.MeanAnomalyAtEpoch
			+ N * (NowSec - Elements.EpochTimeSec));
		const double TargetM = bApoapsis ? UE_DOUBLE_PI : 0.0;
		double Delta = TargetM - M;
		while (Delta < 0.0)
		{
			Delta += 2.0 * UE_DOUBLE_PI;
		}
		const double ToApsis = Delta / N;
		return ToApsis < 5.0 ? 0.0 : ToApsis;
	}

	double TimeToPeriapsisFromElements(
		const FOrbitalElements& Elements, double Mu, double NowSec)
	{
		const double A = Elements.SemiMajorAxisM;
		if (Mu <= 0.0 || FMath::Abs(A) <= 0.0)
		{
			return 0.0;
		}
		const double AbsA = FMath::Abs(A);
		const double N = FMath::Sqrt(Mu / (AbsA * AbsA * AbsA));
		if (N <= 0.0)
		{
			return 0.0;
		}
		if (A < 0.0)
		{
			const double M = Elements.MeanAnomalyAtEpoch
				+ N * (NowSec - Elements.EpochTimeSec);
			return M < 0.0 ? -M / N : 0.0;
		}
		const double M = CosmTransferPlanner::WrapPositiveAngle(
			Elements.MeanAnomalyAtEpoch
			+ N * (NowSec - Elements.EpochTimeSec));
		const double ToPe = (2.0 * UE_DOUBLE_PI - M) / N;
		return (M < 1.0e-4 || ToPe < 5.0) ? 0.0 : ToPe;
	}

	bool BuildManeuverNode(const UCosmOrbitSubsystem& Orbit, FCosmManeuverNode& Node,
		const FOrbitalElements& BaseElements, FCosmBodyHandle ParentBody, double Now, double NodeTimeSec, ENodeTimeRange Range)
	{
		FCosmBodyInfo ParentInfo;
		if (!Orbit.GetBodyInfo(ParentBody, ParentInfo) || ParentInfo.GM <= 0.0)
		{
			Node.bValid = false;
			return false;
		}

		const double MU = ParentInfo.GM;
		const double A = BaseElements.SemiMajorAxisM;
		const double BaseE = BaseElements.Eccentricity;
		if (FMath::Abs(A) <= 0.0)
		{
			Node.bValid = false;
			return false;
		}
		const bool bHyperbolicBase = A < 0.0 && BaseE > 1.0;
		const double AbsA = FMath::Abs(A);
		const double Period = 2.0 * UE_DOUBLE_PI
			* FMath::Sqrt(AbsA * AbsA * AbsA / MU);
		const double MinTime = Now + 5.0;
		const double MaxTime = Now + (bHyperbolicBase
			? FMath::Max(Period * 0.5, 172800.0)
			: FMath::Max(Period * 1.5, 60.0));
		if (!FMath::IsFinite(NodeTimeSec)) { Node.bValid = false; return false; }
		NodeTimeSec = Range == ENodeTimeRange::ScheduledEvent ? FMath::Max(NodeTimeSec, MinTime) : FMath::Clamp(NodeTimeSec, MinTime, MaxTime);

		Node.bValid = true;
		Node.ParentBody = ParentBody;
		Node.BaseElements = BaseElements;
		Node.CreatedTimeSec = Now;
		Node.NodeTimeSec = NodeTimeSec;
		Node.PeriodSec = Period;
		Node.ProgradeMps = FMath::Clamp(Node.ProgradeMps, -50000.0, 50000.0);
		Node.NormalMps = FMath::Clamp(Node.NormalMps, -50000.0, 50000.0);
		Node.RadialMps = FMath::Clamp(Node.RadialMps, -50000.0, 50000.0);

		CosmKepler::FOrbitalState BaseState;
		if (!CosmKepler::SolveState(BaseElements, MU, NodeTimeSec, BaseState))
		{
			Node.bValid = false;
			return false;
		}
		Node.BasePosRelM = BaseState.PosM;
		Node.BaseVelRelM = BaseState.VelMps;
		Node.Prograde = BaseState.VelMps.GetSafeNormal();
		Node.Normal = FVector::CrossProduct(
			BaseState.PosM, BaseState.VelMps).GetSafeNormal();
		if (Node.Prograde.IsNearlyZero() || Node.Normal.IsNearlyZero())
		{
			Node.bValid = false;
			return false;
		}
		Node.Radial = FVector::CrossProduct(
			Node.Prograde, Node.Normal).GetSafeNormal();
		Node.DeltaVMps = Node.Prograde * Node.ProgradeMps
			+ Node.Normal * Node.NormalMps
			+ Node.Radial * Node.RadialMps;
		Node.ResultPosRelM = Node.BasePosRelM;
		Node.ResultVelRelM = Node.BaseVelRelM + Node.DeltaVMps;
		// Clear any previous conic first: a degenerate burn (e.g. cancelling all
		// tangential speed leaves a radial/near-parabolic orbit) fails
		// StateToElements, and keeping the old ResultElements would let the map
		// draw a stale escape orbit and report a stale periapsis.
		Node.ResultElements = FOrbitalElements();
		const bool bHaveResult = CosmKepler::StateToElements(
			Node.ResultPosRelM, Node.ResultVelRelM, MU,
			Node.NodeTimeSec, Node.ResultElements);
		if (!bHaveResult)
		{
			Node.ResultElements.SemiMajorAxisM = 0.0;
			Node.ResultElements.Eccentricity = 0.0;
		}
		Node.bResultBound = bHaveResult
			&& Node.ResultElements.SemiMajorAxisM > 0.0
			&& Node.ResultElements.Eccentricity < 1.0;

		const double TotalDeltaV = Node.DeltaVMps.Size();
		Node.Status = FString::Printf(
			TEXT("NODE T+%s  dV %.0f m/s (P %.0f / N %.0f / R %.0f)"),
			*CosmTransferPlanner::FormatDuration(NodeTimeSec - Now), TotalDeltaV,
			Node.ProgradeMps, Node.NormalMps, Node.RadialMps);
		if (Node.bResultBound)
		{
			const double PeM = Node.ResultElements.SemiMajorAxisM
				* (1.0 - Node.ResultElements.Eccentricity)
				- ParentInfo.SurfaceRadiusM;
			const double ApM = Node.ResultElements.SemiMajorAxisM
				* (1.0 + Node.ResultElements.Eccentricity)
				- ParentInfo.SurfaceRadiusM;
			Node.Status += FString::Printf(
				TEXT("  Pe %.0f km Ap %.0f km e %.3f"),
				PeM / 1000.0, ApM / 1000.0,
				Node.ResultElements.Eccentricity);
		}
		else if (bHaveResult && Node.ResultElements.Eccentricity > 1.0)
		{
			const double PeM = Node.ResultElements.SemiMajorAxisM
				* (1.0 - Node.ResultElements.Eccentricity)
				- ParentInfo.SurfaceRadiusM;
			Node.Status += FString::Printf(
				TEXT("  hyperbolic Pe %.0f km e %.2f"),
				PeM / 1000.0, Node.ResultElements.Eccentricity);
		}
		else
		{
			Node.Status += TEXT("  escape/unbound");
		}
		return true;
	}

	FString DescribeRoute(const TArray<FCosmTransferRouteStep>& Route, int32 StepIndex)
	{
		if (Route.IsEmpty())
		{
			return FString(TEXT("No route planned."));
		}
		FString Summary = FString::Printf(
			TEXT("ROUTE %d/%d  "), StepIndex + 1, Route.Num());
		for (int32 Index = 0; Index < Route.Num(); ++Index)
		{
			if (Index > 0)
			{
				Summary += TEXT("  |  ");
			}
			Summary += Route[Index].Label;
		}
		return Summary;
	}
}
