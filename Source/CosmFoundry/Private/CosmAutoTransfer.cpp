#include "CosmFlightControlSubsystem.h"
#include "CosmEncounterWindow.h"

#include "CosmArchTrace.h"
#include "CosmCommandAuthority.h"
#include "CosmKepler.h"
#include "CosmLambert.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmTransferCandidates.h"
#include "CosmTransferPlanner.h"
#include "CosmVesselActor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

namespace
{
	using CosmTransferPlanner::BuildLegPlan;
	using CosmTransferPlanner::BuildManeuverNode;
	using CosmTransferPlanner::BuildRoute;
	using CosmTransferPlanner::DescribeRoute;

	/**
	 * Seconds until a conic around its parent first reaches RadiusM on the
	 * outbound leg. Returns -1 when the conic never exits that radius and 0 when
	 * the body is already at or outside it. Used to stop huge coast jumps at the
	 * origin SOI boundary so the next phase (centre-frame transfer or capture)
	 * gets its frame on the very next update.
	 */
	double TimeToRadiusExitSec(const FOrbitalElements& Elements, double GM, double RadiusM, double NowSec)
	{
		const double A = Elements.SemiMajorAxisM;
		const double Ecc = Elements.Eccentricity;
		if (!(GM > 0.0 && RadiusM > 0.0 && FMath::IsFinite(A) && FMath::IsFinite(Ecc) && FMath::IsFinite(NowSec)))
		{
			return -1.0;
		}
		CosmKepler::FOrbitalState NowState;
		if (!CosmKepler::SolveState(Elements, GM, NowSec, NowState))
		{
			return -1.0;
		}
		if (NowState.PosM.Size() >= RadiusM)
		{
			return 0.0;
		}
		if (A > 0.0 && Ecc >= 0.0 && Ecc < 1.0)
		{
			if (RadiusM >= A * (1.0 + Ecc)) { return -1.0; }
			const double N = FMath::Sqrt(GM / (A * A * A));
			const double CosE = FMath::Clamp((1.0 - RadiusM / A) / FMath::Max(Ecc, 1.0e-12), -1.0, 1.0);
			// r(E) = a(1 - e cos E) increases on (0, pi), so Acos picks the
			// outbound crossing of this revolution.
			const double EOut = FMath::Acos(CosE);
			const double MOut = EOut - Ecc * FMath::Sin(EOut);
			const double MNow = Elements.MeanAnomalyAtEpoch + N * (NowSec - Elements.EpochTimeSec);
			const double FullTurnRad = 2.0 * UE_DOUBLE_PI;
			double Delta = FMath::Fmod(MOut - MNow, FullTurnRad);
			if (Delta <= 1.0e-9) { Delta += FullTurnRad; }
			return Delta / N;
		}
		if (A < 0.0 && Ecc > 1.0)
		{
			const double AbsA = -A;
			const double N = FMath::Sqrt(GM / (AbsA * AbsA * AbsA));
			const double CosH = (RadiusM / AbsA + 1.0) / Ecc;
			if (CosH <= 1.0) { return -1.0; }
			const double HOut = FMath::Loge(CosH + FMath::Sqrt(CosH * CosH - 1.0));
			const double MOut = Ecc * FMath::Sinh(HOut) - HOut;
			const double MNow = Elements.MeanAnomalyAtEpoch + N * (NowSec - Elements.EpochTimeSec);
			const double Delta = MOut - MNow;
			return Delta > 0.0 ? Delta / N : -1.0;
		}
		return -1.0;
	}

	// The runner only borrows the vessel's world-owned state for one update.
	// Task lifetime and phase never depend on the player's current pawn.
	class FCosmAutomaticTransfer
	{
	public:
		FCosmAutomaticTransfer(UCosmFlightControlSubsystem& InControl, AVessel& InVessel,
			FCosmVesselFlightState& InState, bool bInOwnsWarp)
			: Control(InControl), Vessel(&InVessel), State(InState),
			  Orbit(InVessel.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()),
			  Time(InVessel.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()), bOwnsWarp(bInOwnsWarp)
		{
		}

		void Advance();
		double GetWarpCap() const;
		bool DesignLunarDepartureNode(
			const FCosmTransferPlan& Plan,
			const FCosmBodyInfo& Moon,
			double TargetPeM,
			double& OutPeM);
		bool CreateLunarCaptureNode(
			const FCosmBodyInfo& Moon,
			FString& OutMessage);
		bool TryRaiseCapturePeriapsis(
			const FCosmBodyInfo& Moon);
		bool DesignLocalLambertNode(
			const FCosmBodyInfo& Center,
			const FCosmBodyInfo& Target,
			double& OutDepSec,
			double& OutArrSec,
			double& OutPeM,
			double& OutDepartureDvMps,
			double& OutCaptureDvMps,
			FString& OutMessage);
		/** Fly an exact departure/arrival window selected in the transfer planner. */
		bool DesignLocalLambertNodeAtWindow(
			const FCosmBodyInfo& Center,
			const FCosmBodyInfo& Target,
			double& OutDepSec,
			double& OutArrSec,
			double& OutPeM,
			double& OutDepartureDvMps,
			double& OutCaptureDvMps,
			bool bLongWay,
			FString& OutMessage);
		void DisableAutoTransfer();
		void StartAutoTransferTo(const FCosmBodyHandle& Target, const FCosmTransferCandidate* Candidate = nullptr);
		bool StartAutoLeg();
		bool CreateEscapeNode(
			const FCosmTransferPlan& Plan,
			FString& OutMessage);
		bool BuildAndStartAutoRoute();
		bool StartAutoCircularize();
		bool StartAutoMidCourse();
		void AdvanceAutoLeg();
		void UpdateAutoTransfer();

	private:
		bool BuildTransferRoute(FCosmBodyHandle Target, TArray<FCosmTransferRouteStep>& Out) const;
		bool BuildRouteLegPlan(const FCosmTransferRouteStep& Step, FCosmTransferPlan& Out) const;
		FString GetRouteSummary() const { return DescribeRoute(State.ActiveRoute, State.ActiveRouteStep); }
		/** Capture profile for the leg in progress: planner override on the final leg, standard otherwise. */
		ECosmTransferCaptureMode CurrentCaptureMode() const
		{
			if (!State.bAutoUseSelectedCandidate || State.ActiveRoute.Num() <= 0
				|| State.ActiveRouteStep != State.ActiveRoute.Num() - 1)
			{
				return ECosmTransferCaptureMode::EllipseCircularize;
			}
			const int32 Mode = static_cast<int32>(State.AutoSelectedCaptureMode);
			return (Mode >= 0 && Mode <= static_cast<int32>(ECosmTransferCaptureMode::EllipseOnly))
				? static_cast<ECosmTransferCaptureMode>(Mode)
				: ECosmTransferCaptureMode::EllipseCircularize;
		}
		bool RebuildManeuverNode(double TimeSec, bool bAllowScheduled = false);
		void ExecuteAutoNode();
		void RequestWarp(int32 Index) const;
		void ShowMessage(const FString& Message, const FColor& Color) const;

		UCosmFlightControlSubsystem& Control;
		AVessel* Vessel;
		FCosmVesselFlightState& State;
		UCosmOrbitSubsystem* Orbit;
		UCosmTimeSubsystem* Time;
		bool bOwnsWarp;
	};

	bool FCosmAutomaticTransfer::BuildTransferRoute(FCosmBodyHandle Target, TArray<FCosmTransferRouteStep>& Out) const
	{
		const FCosmBodyHandle Start = Orbit->FindSOIBodyAtTime(Vessel->GetUniversePosMeters(), Vessel->GetStateUniverseTimeSec());
		return BuildRoute(*Orbit, Start, Target, Out);
	}

	bool FCosmAutomaticTransfer::BuildRouteLegPlan(const FCosmTransferRouteStep& Step, FCosmTransferPlan& Out) const
	{
		if (!BuildLegPlan(*Orbit, *Vessel, Step, Out))
		{
			return false;
		}
		Out.RouteSummary = GetRouteSummary();
		return true;
	}

	bool FCosmAutomaticTransfer::RebuildManeuverNode(double TimeSec, bool bAllowScheduled)
	{
		{
			// One-shot trap for the transfer that re-arms its node at Now + 60 every
			// frame: dump who is rebuilding it the first time it lands there.
			static bool bDumped = false;
			if (!bDumped && FMath::IsNearlyEqual(TimeSec - Time->GetUniverseTime(), 60.0, 1.0))
			{
				bDumped = true;
				UE_LOG(LogTemp, Warning,
					TEXT("CosmAutoDiag: node rebuilt at Now+%.0f - dumping the caller stack"),
					TimeSec - Time->GetUniverseTime());
				FDebug::DumpStackTraceToLog(ELogVerbosity::Display);
			}
		}
		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		if (State.bNodeBaseOverride && State.NodeBaseOverrideParent.IsValid())
		{
			Elements = State.NodeBaseOverrideElements;
			Parent = State.NodeBaseOverrideParent;
		}
		else if (!Vessel->GetOrbitElements(Elements, Parent))
		{
			State.ActiveManeuverNode.bValid = false;
			return false;
		}
		const bool bScheduled = bAllowScheduled || State.ActiveTransferPlan.bOptimizedWindow;
		return BuildManeuverNode(*Orbit, State.ActiveManeuverNode, Elements, Parent, Time->GetUniverseTime(), TimeSec,
			bScheduled ? CosmTransferPlanner::ENodeTimeRange::ScheduledEvent : CosmTransferPlanner::ENodeTimeRange::MapArc);
	}

	void FCosmAutomaticTransfer::RequestWarp(int32 Index) const
	{
		if (Index != 0)
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmWarpReq: owns=%d index=%d"), bOwnsWarp ? 1 : 0, Index);
		}
		// Ownership is granted by the player controller and is not held while an
		// automatic transfer runs, which used to leave the transfer waiting for its
		// own node at 1x: the clock barely advanced and every long leg timed out.
		// A burn this transfer armed itself is its own job, so it may warp for it,
		// and it must be able to drop back to 1x for alignment/burn even after the
		// player has switched to another vessel (otherwise the background ship is
		// put straight back on rails by the high-warp rule and can never align).
		if (bOwnsWarp || Index == 0 || (Index != 0 && State.bNodeBurnWaiting))
		{
			Time->SetWarpIndex(Index);
		}
	}

	void FCosmAutomaticTransfer::ShowMessage(const FString& Message, const FColor& Color) const
	{
		if (bOwnsWarp && GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 3.0f, Color, Message);
		}
	}

	namespace
	{
		/**
		* Total remaining delta-v of the stack, treating what is left as one stage.
		* The planner prices a transfer in metres per second but never asked whether
		* the ship could pay; this is the other half of that comparison.
		*/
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
	}

	void FCosmAutomaticTransfer::ExecuteAutoNode()
	{
		double BurnSec = 0.0;
		FString Error;
		const double NodeDvMps = State.ActiveManeuverNode.DeltaVMps.Size();
		const double AvailableMps = AvailableDeltaVMps(*Vessel);
		if (AvailableMps > 0.0 && NodeDvMps > AvailableMps)
		{
			State.AutoTransferStatus = FString::Printf(
				TEXT("BURN EXCEEDS PROPELLANT: %.0f m/s needed, %.0f m/s left"), NodeDvMps, AvailableMps);
			UE_LOG(LogTemp, Warning, TEXT("CosmAutoDiag: %s"), *State.AutoTransferStatus);
			ShowMessage(State.AutoTransferStatus, FColor::Orange);
			DisableAutoTransfer();
			return;
		}
		if (!Control.BeginNodeBurn(*Vessel, State.ActiveManeuverNode, true, true, {}, BurnSec, Error, ECosmFlightCommandSource::Transfer))
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmAutoDiag: node burn refused: %s"), *Error);
			DisableAutoTransfer();
			State.AutoTransferStatus = Error;
			ShowMessage(Error, FColor::Orange);
			return;
		}
		State.bAutoTransferBurn = true;
		// A node whose ignition is still ahead must be in the waiting state, or the warp
		// cap pins the clock at 1x and the ignition can never fall due - which is exactly
		// how a lunar capture node sat at "T-0.2 h" for two hundred seconds.
		if (!State.bNodeBurnWaiting)
		{
			const double IgnitionAhead = State.ActiveManeuverNode.NodeTimeSec
				- Time->GetUniverseTime();
			if (IgnitionAhead > 1.0)
			{
				State.NodeBurnIgnitionTime = State.ActiveManeuverNode.NodeTimeSec;
				State.bNodeBurnWaiting = true;
				UE_LOG(LogTemp, Display,
					TEXT("CosmAutoDiag: node ignition was not scheduled (%.1f s ahead) - scheduling it now"),
					IgnitionAhead);
			}
		}
		const int32 WaitingWarp = State.ActiveTransferPlan.bOptimizedWindow ? UCosmTimeSubsystem::GetWarpRates().Num() - 1
			: UCosmFlightControlSubsystem::MaxNodeWarpIndex;
		// Jump to the window instead of warping to it. A cruise of millions of
		// seconds takes minutes of wall clock even at the top warp rate, which is
		// what pinned the interplanetary tests at their timeout; the clock is the
		// authoritative state and everything on rails is analytic, so moving it is
		// the same operation the ephemeris already does every frame - just further.
		if (State.bNodeBurnWaiting && Vessel->IsOnRails())
		{
			const double NowSec = Time->GetUniverseTime();
			const double WaitSec = State.NodeBurnIgnitionTime - NowSec;
			const double MaxRate = UCosmTimeSubsystem::GetWarpRates().Num() > 0
				? UCosmTimeSubsystem::GetWarpRates().Last() : 1.0;
			if (WaitSec > 120.0 && WaitSec / FMath::Max(MaxRate, 1.0) > 8.0)
			{
				const double LeadSec = FMath::Clamp(WaitSec * 0.02, 30.0, 600.0);
				const double TargetSec = State.NodeBurnIgnitionTime - LeadSec;
				Time->SetUniverseTime(TargetSec);
				// Phase timers are universe-time deltas; rebase them or the
				// "burn did not start" guard fires the moment the clock moves.
				State.AutoTransferPhaseStartSec = TargetSec;
				if (State.AutoSoiEntrySec >= 0.0) { State.AutoSoiEntrySec = TargetSec; }
				State.AutoManualRetrySec = -1.0;
				UE_LOG(LogTemp, Display,
					TEXT("CosmAuto: jumped %.0f s to the burn window (%s, %.0f s lead, %.1f s wall at max warp)"),
					TargetSec - NowSec, *Vessel->GetName(), LeadSec,
					WaitSec / FMath::Max(MaxRate, 1.0));
				ShowMessage(FString::Printf(TEXT("AUTO TRANSFER: jumped %.0f s to the window"),
					TargetSec - NowSec), FColor(120, 235, 180));
			}
		}
		RequestWarp(State.bNodeBurnWaiting && Vessel->IsOnRails() ? WaitingWarp : 0);
		UE_LOG(LogTemp, Display, TEXT("CosmAuto: armed %s at T=%.1f s (%.1f s burn)"),
			*Vessel->GetName(), State.NodeBurnIgnitionTime, BurnSec);
	}

	void FCosmAutomaticTransfer::Advance()
	{
		{
			// Phase heartbeat: a transfer that stops making progress leaves the
			// orbit at whatever the last burn produced, so say which phase it sits in.
			static double LastPhaseBeat = -1.0e9;
			static int32 LastBeatPhase = -1;
			static int32 LastBeatSoi = -999;
			const double BeatNow = Time->GetUniverseTime();
			const int32 BeatSoi = Vessel->GetVelocityReferenceBody().Handle;
			const bool bTimelineChange = State.AutoTransferPhase != LastBeatPhase || BeatSoi != LastBeatSoi;
			if (State.bAutoTransferActive && (BeatNow - LastPhaseBeat > 30.0 || bTimelineChange))
			{
				LastPhaseBeat = BeatNow;
				LastBeatPhase = State.AutoTransferPhase;
				LastBeatSoi = BeatSoi;
				UE_LOG(LogTemp, Display,
					TEXT("CosmAutoDiag: heartbeat phase=%d step=%d/%d soi=%d rails=%d nodeValid=%d burnActive=%d waiting=%d warpIdx=%d t=%.0f status=%s"),
					State.AutoTransferPhase, State.ActiveRouteStep, State.ActiveRoute.Num(),
					BeatSoi, Vessel->IsOnRails() ? 1 : 0,
					State.ActiveManeuverNode.bValid ? 1 : 0, State.bNodeBurnActive ? 1 : 0,
					State.bNodeBurnWaiting ? 1 : 0, Time->GetWarpRateIndex(), BeatNow,
					*State.AutoTransferStatus);
			}
		}
		if (State.bAutoTransferBurn)
		{
			if (State.CompletedBurn)
			{
				const FString Error = MoveTemp(State.CompletedBurn->Error);
				const double DeliveredMps = State.CompletedBurn->ProgressMps;
				State.CompletedBurn.Reset();
				State.bAutoTransferBurn = false;
				State.ActiveManeuverNode = FCosmManeuverNode{};
				State.ManeuverNodeChain.Reset();
				State.SelectedManeuverStage = 0;
				Vessel->SetSasNodeTarget(FVector::ZeroVector, false);
				if (!Error.IsEmpty())
				{
					UE_LOG(LogTemp, Warning, TEXT("CosmAutoDiag: burn finished with error: %s"), *Error);
					// A stage that runs dry mid-burn stops a transfer that the ship can
					// still finish: the next stage is full. Stage over and re-arm the
					// shortfall in the same direction instead of giving up.
					const double RemainingMps = State.NodeBurnTargetDv - DeliveredMps;
					const FVector Direction = State.NodeBurnDirection;
					if (RemainingMps > 5.0 && !Direction.IsNearlyZero()
						&& AvailableDeltaVMps(*Vessel) > RemainingMps * 1.2
						&& Vessel->GetCurrentStage() < Vessel->GetStats().StageThrustN.Num() - 1)
					{
						Vessel->StageVessel();
						State.NodeBurnTargetDv = 0.0;
						State.ActiveManeuverNode = FCosmManeuverNode();
						const double ResumeTime = Time->GetUniverseTime() + 20.0;
						if (RebuildManeuverNode(ResumeTime))
						{
							const FVector Dv = Direction * RemainingMps;
							State.ActiveManeuverNode.ProgradeMps =
								FVector::DotProduct(Dv, State.ActiveManeuverNode.Prograde);
							State.ActiveManeuverNode.NormalMps =
								FVector::DotProduct(Dv, State.ActiveManeuverNode.Normal);
							State.ActiveManeuverNode.RadialMps =
								FVector::DotProduct(Dv, State.ActiveManeuverNode.Radial);
							if (RebuildManeuverNode(ResumeTime))
							{
								State.AutoTransferStatus = FString::Printf(
									TEXT("STAGED FOR %.0f m/s REMAINING"), RemainingMps);
								UE_LOG(LogTemp, Display,
									TEXT("CosmAuto: staged over to finish %.0f m/s of the burn"), RemainingMps);
								ExecuteAutoNode();
								return;
							}
						}
					}
					DisableAutoTransfer();
					State.AutoTransferStatus = Error;
					ShowMessage(Error, FColor::Orange);
					return;
				}
			}
			else if (State.bNodeBurnActive && !State.bNodeBurnWaiting)
			{
				RequestWarp(0);
			}
		}
		UpdateAutoTransfer();
	}

	double FCosmAutomaticTransfer::GetWarpCap() const
	{
		if (!State.bAutoTransferActive && !State.bNodeBurnActive)
		{
			return 100000.0;
		}
		if (!Vessel->IsOnRails())
		{
			return 1.0;
		}
		if (State.bNodeBurnActive)
		{
			return State.bNodeBurnWaiting
				? FMath::Max(1.0, State.NodeBurnIgnitionTime - Time->GetUniverseTime()) : 1.0;
		}
		if (State.AutoTransferPhase != 2 || !State.ActiveTransferPlan.bValid)
		{
			return 100000.0;
		}
		// A parent return starts inside the target's SOI. Limit the outward
		// crossing of the moon instead of holding the whole coast at 1x.
		if (State.ActiveTransferPlan.bTargetIsCenter)
		{
			FCosmBodyInfo Moon;
			FVector R, V;
			if (Vessel->GetVelocityReferenceBody() != State.ActiveTransferPlan.OriginBody
				|| !Orbit->GetBodyInfo(State.ActiveTransferPlan.OriginBody, Moon)
				|| !Vessel->GetBodyRelativeState(Moon.Handle, R, V)) { return 1.0; }
			return FMath::Clamp((Moon.SOIRadiusM - R.Size()) / FMath::Max(1.0, V.Size()), 1.0, 1000.0);
		}
		FCosmBodyInfo Target;
		FVector PositionM, VelocityMps;
		if (!Orbit->GetBodyInfo(State.ActiveTransferPlan.TargetBody, Target)
			|| !Vessel->GetBodyRelativeState(Target.Handle, PositionM, VelocityMps))
		{
			return 100000.0;
		}
		const double DistanceM = PositionM.Size();
		const double SoiM = FMath::Max(Target.SOIRadiusM, Target.SurfaceRadiusM * 2.0);
		if (DistanceM <= SoiM)
		{
			// Inside the target sphere the hazard is the surface, not the boundary.
			// Pinning the whole SOI to 1x made a capture burn scheduled at the next
			// apsis unreachable - the clock crawled for hours of universe time.
			const double AltitudeM = DistanceM - Target.SurfaceRadiusM;
			if (AltitudeM < 200000.0)
			{
				return 1.0;
			}
			return FMath::Clamp(AltitudeM / 1000.0, 1.0, 1000.0);
		}
		const double ClosingMps = -FVector::DotProduct(VelocityMps, PositionM.GetSafeNormal());
		return FMath::Max(4.0, 20.0 * (DistanceM - SoiM) / FMath::Max(1.0, ClosingMps));
	}

	bool FCosmAutomaticTransfer::DesignLunarDepartureNode(
		const FCosmTransferPlan& Plan,
		const FCosmBodyInfo& Moon,
		double TargetPeM,
		double& OutPeM)
	{
		OutPeM = 0.0;
		FCosmBodyInfo Center;
		FOrbitalElements MoonElements;
		if (!State.ActiveManeuverNode.bValid
			|| !Orbit->GetBodyInfo(Plan.CenterBody, Center)
			|| Center.GM <= 0.0
			|| !Orbit->GetBodyElements(Moon.Handle, MoonElements)
			|| Moon.GM <= 0.0)
		{
			return false;
		}
		if (State.ActiveManeuverNode.ParentBody != Plan.CenterBody)
		{
			return false;
		}

		const double Mu = Center.GM;
		const double MoonMu = Moon.GM;
		const double Dep = State.ActiveManeuverNode.NodeTimeSec;
		const double Duration = FMath::Max(Plan.TransferDurationSec, 60.0);
		const FVector R0 = State.ActiveManeuverNode.BasePosRelM;
		const FVector V0 = State.ActiveManeuverNode.BaseVelRelM;
		const FVector BaseDv = Plan.DepartureRelVelMps - V0;
		const FVector AxP = State.ActiveManeuverNode.Prograde;
		const FVector AxN = State.ActiveManeuverNode.Normal;
		const FVector AxR = State.ActiveManeuverNode.Radial;
		if (R0.IsNearlyZero() || V0.IsNearlyZero()
			|| AxP.IsNearlyZero() || AxN.IsNearlyZero()
			|| AxR.IsNearlyZero())
		{
			return false;
		}

		auto MoonStateAt = [&MoonElements, Mu](
			double AtTime, FVector& OutPos, FVector& OutVel) -> bool
		{
			CosmKepler::FOrbitalState MoonState;
			if (!CosmKepler::SolveState(MoonElements, Mu, AtTime, MoonState))
			{
				return false;
			}
			OutPos = MoonState.PosM;
			OutVel = MoonState.VelMps;
			return true;
		};

		const double End = Dep + FMath::Max(Duration * 2.0, 3600.0);
		const int32 Samples = 220;
		const double SampleStep = (End - Dep) / Samples;

		auto Evaluate = [&](double Dp, double Dn, double Dr,
			double& OutPeM, double& OutMissM) -> double
		{
			OutPeM = -1.0;
			OutMissM = 1.0e30;
			const FVector Dv = BaseDv + AxP * Dp + AxN * Dn + AxR * Dr;
			FOrbitalElements Post;
			if (!CosmKepler::StateToElements(
				R0, V0 + Dv, Mu, Dep, Post))
			{
				return 1.0e12;
			}
			// A local transfer must remain inside the origin SOI. The previous
			// lunar auto burn targeted a slightly lower periapsis and selected a
			// conic whose apoapsis crossed the Foundry-1 SOI; the patched-conic
			// transition then re-rooted the vessel at the star, producing the
			// "auto transfer teleports to a huge heliocentric orbit" failure.
			if (Post.SemiMajorAxisM <= 0.0 || Post.Eccentricity >= 1.0)
			{
				return 1.0e12;
			}
			const double PostPeM = Post.SemiMajorAxisM
				* (1.0 - Post.Eccentricity);
			const double MinPeM = Center.SurfaceRadiusM
				+ FMath::Max(5000.0, Center.AtmosphereTopM + 5000.0);
			if (Center.SurfaceRadiusM > 0.0 && PostPeM < MinPeM)
			{
				// A burn that reaches the target but puts the post-node conic
				// through the origin body is not a transfer; it crashed the
				// Ceria -> Vesper local leg.
				return 1.0e12;
			}
			const double PostApM = Post.SemiMajorAxisM
				* (1.0 + Post.Eccentricity);
			if (PostApM > Center.SOIRadiusM * 0.85)
			{
				return 1.0e9 + PostApM;
			}

			auto DistAt = [&](double AtTime, FVector* OutRel, FVector* OutRelVel) -> double
			{
				CosmKepler::FOrbitalState VState;
				FVector MRelPos;
				FVector MRelVel;
				if (!CosmKepler::SolveState(Post, Mu, AtTime, VState)
					|| !MoonStateAt(AtTime, MRelPos, MRelVel))
				{
					return 1.0e30;
				}
				const FVector Rel = VState.PosM - MRelPos;
				if (OutRel)
				{
					*OutRel = Rel;
				}
				if (OutRelVel)
				{
					*OutRelVel = VState.VelMps - MRelVel;
				}
				return Rel.Size();
			};

			double BestT = Dep;
			double BestD = 1.0e30;
			for (int32 Index = 0; Index <= Samples; ++Index)
			{
				const double T = Dep + SampleStep * Index;
				const double D = DistAt(T, nullptr, nullptr);
				if (D < BestD)
				{
					BestD = D;
					BestT = T;
				}
			}
			if (BestD > 1.0e29)
			{
				return 1.0e12;
			}

			// Refine the closest-approach sample (the encounter is a sharp
			// minimum relative to the lunar SOI radius).
			double Lo = FMath::Max(Dep, BestT - SampleStep);
			double Hi = FMath::Min(End, BestT + SampleStep);
			for (int32 Iter = 0; Iter < 48; ++Iter)
			{
				const double M1 = Lo + (Hi - Lo) / 3.0;
				const double M2 = Hi - (Hi - Lo) / 3.0;
				if (DistAt(M1, nullptr, nullptr) <= DistAt(M2, nullptr, nullptr))
				{
					Hi = M2;
				}
				else
				{
					Lo = M1;
				}
			}
			FVector RelPos;
			FVector RelVel;
			OutMissM = DistAt(0.5 * (Lo + Hi), &RelPos, &RelVel);
			if (OutMissM > 1.0e29)
			{
				return 1.0e12;
			}

			const double SoiM = FMath::Max(Moon.SOIRadiusM, Moon.SurfaceRadiusM * 2.0);
			if (OutMissM > SoiM * 1.02)
			{
				// A near miss is not a capture candidate; score it by distance so
				// the search still walks toward the moon.
				return 1.0e9 + OutMissM;
			}
			CosmTransferPlanner::FCosmMissionConic Conic;
			if (!CosmTransferPlanner::EvaluateMissionConic(RelPos, RelVel, MoonMu, Conic))
			{
				return 1.0e12;
			}
			OutPeM = Conic.PeriapsisM;
			return FMath::Abs(OutPeM - TargetPeM);
		};

		double BestDp = 0.0;
		double BestDn = 0.0;
		double BestDr = 0.0;
		double BestPe = 0.0;
		double BestMiss = 0.0;
		double BestScore = Evaluate(0.0, 0.0, 0.0, BestPe, BestMiss);
		UE_LOG(LogTemp, Display,
			TEXT("CosmMission: lunar node search base Pe=%.0f km miss=%.0f km score=%.0f"),
			BestPe / 1000.0, BestMiss / 1000.0, BestScore);

		// Fine steps at the end: at an interplanetary arrival the target's
		// gravity focuses the trajectory, so 0.5 m/s of departure delta-v can
		// move the flyby periapsis by >100 km. Stopping at 0.5 m/s left the
		// hill-climb stuck ~30 km from the requested periapsis.
		const double StepSchedule[] = {
			200.0, 100.0, 50.0, 25.0, 10.0, 5.0, 2.0, 1.0, 0.5,
			0.2, 0.1, 0.05, 0.02, 0.01, 0.005, 0.002, 0.001 };
		for (const double Step : StepSchedule)
		{
			for (int32 Pass = 0; Pass < 24; ++Pass)
			{
				bool bImproved = false;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					for (int32 Sign = -1; Sign <= 1; Sign += 2)
					{
						const double Dp = BestDp + (Axis == 0 ? Sign * Step : 0.0);
						const double Dn = BestDn + (Axis == 1 ? Sign * Step : 0.0);
						const double Dr = BestDr + (Axis == 2 ? Sign * Step : 0.0);
						double Pe = 0.0;
						double Miss = 0.0;
						const double Score = Evaluate(Dp, Dn, Dr, Pe, Miss);
						if (Score < BestScore - 0.5)
						{
							BestScore = Score;
							BestDp = Dp;
							BestDn = Dn;
							BestDr = Dr;
							BestPe = Pe;
							BestMiss = Miss;
							bImproved = true;
						}
					}
				}
				if (!bImproved)
				{
					break;
				}
			}
		}

		UE_LOG(LogTemp, Display,
			TEXT("CosmMission: lunar node tuned dP=%.1f dN=%.1f dR=%.1f Pe=%.0f km miss=%.0f km score=%.0f"),
			BestDp, BestDn, BestDr, BestPe / 1000.0,
			BestMiss / 1000.0, BestScore);
		if (BestScore > 5000.0)
		{
			return false;
		}

		const FVector BestDv =
			BaseDv + AxP * BestDp + AxN * BestDn + AxR * BestDr;
		State.ActiveManeuverNode.ProgradeMps = FVector::DotProduct(BestDv, AxP);
		State.ActiveManeuverNode.NormalMps = FVector::DotProduct(BestDv, AxN);
		State.ActiveManeuverNode.RadialMps = FVector::DotProduct(BestDv, AxR);
		State.ActiveManeuverNode.NodeTimeSec = Dep;
		if (!RebuildManeuverNode(Dep))
		{
			return false;
		}
		OutPeM = BestPe;
		return true;
	}

	bool FCosmAutomaticTransfer::CreateLunarCaptureNode(
		const FCosmBodyInfo& Moon,
		FString& OutMessage)
	{
		COSM_ARCH_SCOPE_CAT(TEXT("CreateLunarCaptureNode"), TEXT("AutoTransfer"));
		if (Moon.GM <= 0.0)
		{
			OutMessage = TEXT("Lunar capture state unavailable");
			return false;
		}

		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		const double Now = Time->GetUniverseTime();
		if (!Vessel->GetOrbitElements(Elements, Parent)
			|| Parent != Moon.Handle)
		{
			OutMessage = TEXT("No lunar conic to capture from");
			return false;
		}
		State.bNodeBaseOverride = false;

		const double ToPe = CosmTransferPlanner::TimeToPeriapsisFromElements(Elements, Moon.GM, Now);
		const double NodeTime = Now + FMath::Max(ToPe, 20.0);
		CosmKepler::FOrbitalState BaseState;
		if (!CosmKepler::SolveState(Elements, Moon.GM, NodeTime, BaseState))
		{
			OutMessage = TEXT("Lunar periapsis state could not be solved");
			return false;
		}
		const double RPe = BaseState.PosM.Size();
		UE_LOG(LogTemp, Display,
			TEXT("CosmAuto: capture elements a=%.0f km e=%.4f conicPe=%.0f km M=%.5f epoch=%.0f now=%.0f toPe=%.0f r=%.0f km"),
			Elements.SemiMajorAxisM / 1000.0,
			Elements.Eccentricity,
			Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) / 1000.0,
			Elements.MeanAnomalyAtEpoch,
			Elements.EpochTimeSec,
			Now, ToPe, RPe / 1000.0);
		const bool bParentReturn = State.bAutoTransferActive && State.ActiveTransferPlan.bTargetIsCenter;
		const ECosmTransferCaptureMode CaptureMode = CurrentCaptureMode();
		const bool bEllipseOnlyArrival = CaptureMode == ECosmTransferCaptureMode::EllipseOnly;
		const bool bDirectCircularCapture =
			CaptureMode == ECosmTransferCaptureMode::DirectCircular
			|| (bParentReturn && !bEllipseOnlyArrival);
		const double SafeR = Moon.SurfaceRadiusM + 5000.0 + (bParentReturn ? Moon.AtmosphereTopM : 0.0);
		if (RPe < SafeR)
		{
			OutMessage = FString::Printf(
				TEXT("Lunar periapsis %.0f km is below the surface - aborting capture"),
				(RPe - Moon.SurfaceRadiusM) / 1000.0);
			return false;
		}

		const FVector Normal = FVector::CrossProduct(
			BaseState.PosM, BaseState.VelMps).GetSafeNormal();
		if (Normal.IsNearlyZero())
		{
			OutMessage = TEXT("Lunar approach plane is undefined");
			return false;
		}
		FVector Prograde = FVector::CrossProduct(
			Normal, BaseState.PosM.GetSafeNormal()).GetSafeNormal();
		if (FVector::DotProduct(Prograde, BaseState.VelMps) < 0.0)
		{
			Prograde = -Prograde;
		}
		// Planner capture profiles:
		//  - EllipseCircularize (default): insert into an ellipse, phase 3/5 circularizes.
		//  - DirectCircular: one periapsis burn straight into the circular target orbit.
		//    Returning ships are already on bound parent ellipses, so parent-return
		//    arrivals keep using direct circular insertion unless ellipse-only was chosen.
		//  - EllipseOnly: capture into the ellipse; phase 3 skips circularization.
		// The impulse solution and the finite burn differ: with a high arrival VInf
		// the executed capture ends wider than designed, so the target keeps a
		// margin below the SOI instead of sitting right on it.
		const double CaptureApR = bDirectCircularCapture
			? RPe
			: FMath::Min(
				FMath::Max(RPe * 4.0, RPe + 50000.0),
				FMath::Max(RPe + 1000.0, Moon.SOIRadiusM * 0.70));
		// Measure the arrival against the planned target: the SOI clamp above can
		// only fail when the actual periapsis is already outside it, and that is an
		// arrival-aim question, not a capture-burn question.
		const double PlannedPeM = CosmTransferPlanner::ParkingRadiusForBody(Moon);
		UE_LOG(LogTemp, Display,
			TEXT("CosmAutoDiag: capture aim planned=%.0f km actual=%.0f km diff=%.0f km soi=%.0f km apClamp=%.0f km"),
			(PlannedPeM - Moon.SurfaceRadiusM) / 1000.0,
			(RPe - Moon.SurfaceRadiusM) / 1000.0,
			(RPe - PlannedPeM) / 1000.0,
			Moon.SOIRadiusM / 1000.0,
			(CaptureApR - Moon.SurfaceRadiusM) / 1000.0);
		// Direct circular insertion targets the periapsis radius itself; the
		// standard profile inserts into a transfer ellipse first.
		const double CaptureA = bDirectCircularCapture ? RPe : 0.5 * (RPe + CaptureApR);
		const double VPe = FMath::Sqrt(
			Moon.GM * (2.0 / RPe - 1.0 / CaptureA));
		FVector Dv = Prograde * VPe - BaseState.VelMps;
		// The impulse answer assumes the whole delta-v lands at one instant. The real
		// burn spans seconds of orbital motion, and at a high arrival VInf the executed
		// capture ends wider than designed - wide enough to leave a small moon SOI.
		// Integrate the actual burn (gravity plus a constant inertial thrust vector)
		// and scale the delta-v until the executed apoapsis matches the design.
		if (!bParentReturn && Vessel->MaxThrustN > 0.0 && Dv.Size() > 0.5)
		{
			const double AccelMps2 = Vessel->MaxThrustN / FMath::Max(Vessel->GetWetMassKg(), 1.0);
			auto GravityAt = [&](const FVector& P) { return -P * (Moon.GM / FMath::Pow(FMath::Max(P.Size(), 1.0), 3.0)); };
			auto RunBurn = [&](const FVector& DvVec, double& OutApM) -> bool
			{
				OutApM = 0.0;
				const double BurnSec = DvVec.Size() / FMath::Max(AccelMps2, 0.01);
				if (BurnSec <= 0.0 || BurnSec > 600.0) { return false; }
				const FVector ThrustAccel = DvVec / BurnSec;
				constexpr int32 Steps = 24;
				const double H = BurnSec / Steps;
				FVector Pos = BaseState.PosM;
				FVector Vel = BaseState.VelMps;
				auto Integrate = [&](double Dt, const FVector& Extra)
				{
					auto Deriv = [&](const FVector& P, const FVector& V, FVector& OutDV, FVector& OutDP)
					{
						OutDP = V;
						OutDV = GravityAt(P) + Extra;
					};
					FVector K1P, K1V, K2P, K2V, K3P, K3V, K4P, K4V;
					Deriv(Pos, Vel, K1V, K1P);
					Deriv(Pos + K1P * (Dt * 0.5), Vel + K1V * (Dt * 0.5), K2V, K2P);
					Deriv(Pos + K2P * (Dt * 0.5), Vel + K2V * (Dt * 0.5), K3V, K3P);
					Deriv(Pos + K3P * Dt, Vel + K3V * Dt, K4V, K4P);
					Pos += (K1P + K2P * 2.0 + K3P * 2.0 + K4P) * (Dt / 6.0);
					Vel += (K1V + K2V * 2.0 + K3V * 2.0 + K4V) * (Dt / 6.0);
				};
				for (int32 I = 0; I < Steps; ++I) { Integrate(-H, FVector::ZeroVector); }
				for (int32 I = 0; I < Steps; ++I) { Integrate(H, ThrustAccel); }
				FOrbitalElements Post;
				if (!CosmKepler::StateToElements(Pos, Vel, Moon.GM, NodeTime, Post)) { return false; }
				OutApM = Post.Eccentricity >= 1.0
					? TNumericLimits<double>::Max()
					: Post.SemiMajorAxisM * (1.0 + Post.Eccentricity);
				return true;
			};
			double ExecutedApM = 0.0;
			const bool bPredicted = RunBurn(Dv, ExecutedApM);
			UE_LOG(LogTemp, Display,
				TEXT("CosmAutoDiag: capture prediction designAp=%.0f km predictedAp=%.0f km dv=%.0f m/s"),
				(CaptureApR - Moon.SurfaceRadiusM) / 1000.0,
				(bPredicted && ExecutedApM < TNumericLimits<double>::Max() / 2.0)
					? (ExecutedApM - Moon.SurfaceRadiusM) / 1000.0 : -1.0,
				Dv.Size());
			if (bPredicted && ExecutedApM > CaptureApR * 1.01)
			{
				const double DesignedMps = Dv.Size();
				for (int32 Pass = 0; Pass < 4 && ExecutedApM > CaptureApR * 1.005; ++Pass)
				{
					const double Ratio = FMath::Clamp(ExecutedApM / CaptureApR, 1.0, 6.0);
					Dv *= 1.0 + 0.30 * (Ratio - 1.0);
					if (!RunBurn(Dv, ExecutedApM)) { break; }
				}
				UE_LOG(LogTemp, Display,
					TEXT("CosmMission: capture finite-burn trim dv %.0f -> %.0f m/s, executed Ap %.0f km (design %.0f km)"),
					DesignedMps, Dv.Size(), ExecutedApM / 1000.0, CaptureApR / 1000.0);
			}
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmMission: capture %s Pe=%.0f km Ap=%.0f km dv=%.0f"),
			bDirectCircularCapture ? TEXT("circular") : (bEllipseOnlyArrival ? TEXT("ellipse-only") : TEXT("ellipse")),
			(RPe - Moon.SurfaceRadiusM) / 1000.0,
			(CaptureApR - Moon.SurfaceRadiusM) / 1000.0,
			Dv.Size());
		// A capture the ship cannot pay for does not fail loudly today: the burn runs
		// the stage dry, delivers less than requested and leaves a wide orbit that
		// silently exits the SOI. Refuse it instead, so the transfer reports a budget
		// problem rather than an unexplained orbit.
		// Keep a margin: the ideal delta-v assumes no steering or gravity loss, and a
		// burn that only just fits ends short of its target instead of failing loudly.
		// The old 0.90 discount made the guard approve captures the ship could not pay
		// for: the burn ran the stage dry, delivered less than designed, and left a
		// hyperbolic arrival that read as "never captured". Keep a small reserve and let
		// the affordable-capture path handle the rest.
		const double AvailableForCapture = AvailableDeltaVMps(*Vessel) * 0.98;
		UE_LOG(LogTemp, Display,
			TEXT("CosmAutoDiag: capture guard need=%.0f available=%.0f margin=0.90 fuel=%.0f wet=%.0f parentReturn=%d"),
			Dv.Size(), AvailableForCapture, Vessel->GetTotalActiveFuelKg(),
			Vessel->GetWetMassKg(), bParentReturn ? 1 : 0);
		if (AvailableForCapture > 0.0 && Dv.Size() > AvailableForCapture)
		{
			// A tight circular capture may be unaffordable when a loose one is not. Burn
			// whatever brings the arrival conic below escape: a bound, very eccentric
			// orbit is a capture, and the periapsis raiser can tighten it later with fuel
			// the mission actually has.
			const FVector VelDir = BaseState.VelMps.GetSafeNormal();
			const double ApsisSpeed = BaseState.VelMps.Size();
			// Aim at the loosest orbit that stays inside the moon sphere: just under escape
			// leaves an apoapsis far outside it, which reads as "never arrived".
			const double ApsisRM = FMath::Max(BaseState.PosM.Size(), 1.0);
			const double SoiTargetM = FMath::Max(Moon.SOIRadiusM * 0.85, ApsisRM * 1.5);
			const double TargetA = 0.5 * (ApsisRM + SoiTargetM);
			const double TargetSpeed = FMath::Sqrt(
				Moon.GM * (2.0 / ApsisRM - 1.0 / TargetA));
			const double MinimumBurn = FMath::Max(ApsisSpeed - TargetSpeed, 0.0);
			if (MinimumBurn > 0.0 && MinimumBurn <= AvailableForCapture && !VelDir.IsNearlyZero())
			{
				Dv = VelDir * (TargetSpeed - ApsisSpeed);
				UE_LOG(LogTemp, Warning,
					TEXT("CosmAuto: circular capture needs %.0f m/s, only %.0f available - capturing bound and eccentric for %.0f m/s"),
					FMath::Sqrt(FMath::Square(ApsisSpeed) - FMath::Square(TargetSpeed)), AvailableForCapture,
					Dv.Size());
			}
			else
			{
				OutMessage = FString::Printf(
					TEXT("Capture needs %.0f m/s but only %.0f m/s remain - wait for a cheaper window"),
					Dv.Size(), AvailableForCapture);
				UE_LOG(LogTemp, Warning, TEXT("CosmAuto: %s"), *OutMessage);
				return false;
			}
		}

		State.ActiveManeuverNode = FCosmManeuverNode();
		if (!RebuildManeuverNode(NodeTime))
		{
			OutMessage = TEXT("Could not build the lunar capture node");
			return false;
		}
		State.ActiveManeuverNode.ProgradeMps =
			FVector::DotProduct(Dv, State.ActiveManeuverNode.Prograde);
		State.ActiveManeuverNode.NormalMps =
			FVector::DotProduct(Dv, State.ActiveManeuverNode.Normal);
		State.ActiveManeuverNode.RadialMps =
			FVector::DotProduct(Dv, State.ActiveManeuverNode.Radial);
		if (!RebuildManeuverNode(NodeTime))
		{
			OutMessage = TEXT("Lunar capture node is not representable");
			return false;
		}
		// The rebuild places the node but does not stamp its epoch, and everything that
		// schedules the ignition reads NodeTimeSec: without this the burn reads as due at
		// epoch zero, never waits, and the warp cap holds the clock at 1x forever.
		State.ActiveManeuverNode.NodeTimeSec = NodeTime;

		OutMessage = FString::Printf(
			TEXT("LUNAR CAPTURE NODE (%s): T-%s  retro %.0f m/s  at %.0f km"),
			bDirectCircularCapture ? TEXT("direct circular") : (bEllipseOnlyArrival ? TEXT("ellipse only") : TEXT("ellipse + circularize")),
			*CosmTransferPlanner::FormatDuration(NodeTime - Now), Dv.Size(),
			(RPe - Moon.SurfaceRadiusM) / 1000.0);
		UE_LOG(LogTemp, Display,
			TEXT("CosmMission: capture node T-%.0f s dV=%.0f m/s Pe=%.0f km r=%.0f km"),
			NodeTime - Now, Dv.Size(),
			(RPe - Moon.SurfaceRadiusM) / 1000.0, RPe / 1000.0);
		return true;
	}

	bool FCosmAutomaticTransfer::TryRaiseCapturePeriapsis(
		const FCosmBodyInfo& Moon)
	{
		COSM_ARCH_SCOPE_CAT(TEXT("TryRaiseCapturePeriapsis"), TEXT("AutoTransfer"));
		if (State.AutoCaptureRaiseCount >= 2)
		{
			return false;
		}
		if (Moon.GM <= 0.0)
		{
			return false;
		}
		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		if (!Vessel->GetOrbitElements(Elements, Parent)
			|| Parent != Moon.Handle)
		{
			return false;
		}
		const double PeNowM = Elements.SemiMajorAxisM
			* (1.0 - Elements.Eccentricity);
		const double SafeRM = Moon.SurfaceRadiusM + FMath::Max(Moon.SafeWarpAltitudeM, 5000.0);
		const bool bCorrectReturn = State.ActiveTransferPlan.bTargetIsCenter
			&& FMath::Abs(PeNowM - CosmTransferPlanner::ParkingRadiusForBody(Moon)) > 25000.0;
		if (!FMath::IsFinite(PeNowM) || (!bCorrectReturn && PeNowM >= SafeRM))
		{
			return false;
		}

		const double Now = Time->GetUniverseTime();
		const double NodeTime = Now + 30.0;
		CosmKepler::FOrbitalState Base;
		if (!CosmKepler::SolveState(Elements, Moon.GM, NodeTime, Base))
		{
			return false;
		}
		const FVector R = Base.PosM;
		const FVector V = Base.VelMps;
		const FVector H = FVector::CrossProduct(R, V);
		const FVector Hhat = H.GetSafeNormal();
		const FVector Rhat = R.GetSafeNormal();
		const FVector That =
			FVector::CrossProduct(Hhat, Rhat).GetSafeNormal();
		if (H.Size() < 1.0 || That.IsNearlyZero())
		{
			return false;
		}

		const double RadiusM = R.Size();
		double TargetPeM = FMath::Min(CosmTransferPlanner::ParkingRadiusForBody(Moon), RadiusM - 1000.0);
		// Raising the periapsis also raises the apoapsis. On a moon whose SOI is
		// only a few radii wide, chasing the parking radius can therefore throw the
		// far side of the orbit out of the SOI. Lower the target until the resulting
		// apoapsis fits, and accept a lower periapsis rather than leaving the SOI.
		const double ApLimitM = 0.85 * Moon.SOIRadiusM;
		const double RadialSpeedPre = FVector::DotProduct(V, Rhat);
		auto ApoapsisForTarget = [&](double PeCandM)
		{
			if (PeCandM <= 0.0 || PeCandM >= RadiusM) { return TNumericLimits<double>::Max(); }
			const double TanSq = (FMath::Square(RadialSpeedPre)
				+ 2.0 * Moon.GM * (1.0 / PeCandM - 1.0 / RadiusM))
				/ (FMath::Square(RadiusM / PeCandM) - 1.0);
			if (TanSq <= 0.0) { return TNumericLimits<double>::Max(); }
			const double SpeedSq = FMath::Square(RadialSpeedPre) + TanSq;
			const double Energy = 0.5 * SpeedSq - Moon.GM / RadiusM;
			if (Energy >= 0.0) { return TNumericLimits<double>::Max(); }
			const double SemiMajor = -Moon.GM / (2.0 * Energy);
			return 2.0 * SemiMajor - PeCandM;
		};
		if (ApLimitM > 0.0 && ApoapsisForTarget(TargetPeM) > ApLimitM)
		{
			double Low = SafeRM;
			double High = TargetPeM;
			for (int32 Step = 0; Step < 20; ++Step)
			{
				const double Mid = 0.5 * (Low + High);
				if (ApoapsisForTarget(Mid) > ApLimitM) { High = Mid; } else { Low = Mid; }
			}
			TargetPeM = Low;
			UE_LOG(LogTemp, Display,
				TEXT("CosmAuto: capture raise limited to Pe %.0f km so Ap stays inside %.0f km (SOI)"),
				(TargetPeM - Moon.SurfaceRadiusM) / 1000.0, ApLimitM / 1000.0);
		}
		if (TargetPeM < SafeRM)
		{
			return false;
		}
		// Conserve orbital energy and angular momentum from the burn to periapsis.
		// Keeping the tangential velocity's sign selects the smaller burn.
		const double RadialSpeed = FVector::DotProduct(V, Rhat);
		const double TangentialSpeedSquared = (FMath::Square(RadialSpeed)
			+ 2.0 * Moon.GM * (1.0 / TargetPeM - 1.0 / RadiusM))
			/ (FMath::Square(RadiusM / TargetPeM) - 1.0);
		const double DeltaV = FMath::Sqrt(TangentialSpeedSquared) - FVector::DotProduct(V, That);
		if (FMath::Abs(DeltaV) < 0.5) { return false; }

		State.ActiveManeuverNode = FCosmManeuverNode();
		State.bNodeBaseOverride = false;
		if (!RebuildManeuverNode(NodeTime))
		{
			return false;
		}
		const FVector DvVec = That * DeltaV;
		State.ActiveManeuverNode.ProgradeMps =
			FVector::DotProduct(DvVec, State.ActiveManeuverNode.Prograde);
		State.ActiveManeuverNode.NormalMps =
			FVector::DotProduct(DvVec, State.ActiveManeuverNode.Normal);
		State.ActiveManeuverNode.RadialMps =
			FVector::DotProduct(DvVec, State.ActiveManeuverNode.Radial);
		if (!RebuildManeuverNode(NodeTime))
		{
			return false;
		}
		++State.AutoCaptureRaiseCount;
		State.AutoTransferStatus = FString::Printf(
			TEXT("CAPTURE RAISE %.0f m/s"), DeltaV);
		UE_LOG(LogTemp, Display,
			TEXT("CosmAuto: capture raise Pe %.0f -> %.0f km dV=%.0f m/s pod=%.0f km"),
			(PeNowM - Moon.SurfaceRadiusM) / 1000.0,
			(TargetPeM - Moon.SurfaceRadiusM) / 1000.0,
			DeltaV, RadiusM / 1000.0);
		ShowMessage(
			FString::Printf(
				TEXT("AUTO CAPTURE RAISE: %s  Pe %.0f km  dV %.0f m/s"),
				*Moon.Name.ToString(),
				(TargetPeM - Moon.SurfaceRadiusM) / 1000.0,
				DeltaV),
			FColor(120, 235, 180));
		ExecuteAutoNode();
		return true;
	}

	bool FCosmAutomaticTransfer::DesignLocalLambertNode(
		const FCosmBodyInfo& Center,
		const FCosmBodyInfo& Target,
		double& OutDepSec,
		double& OutArrSec,
		double& OutPeM,
		double& OutDepartureDvMps,
		double& OutCaptureDvMps,
		FString& OutMessage)
	{
		COSM_ARCH_SCOPE_CAT(TEXT("DesignLocalLambertNode"), TEXT("Lambert"));
		OutDepSec = 0.0;
		OutArrSec = 0.0;
		OutPeM = 0.0;
		OutDepartureDvMps = 0.0;
		OutCaptureDvMps = 0.0;
		if (Center.GM <= 0.0 || Target.GM <= 0.0)
		{
			OutMessage = TEXT("Local Lambert frames unavailable");
			return false;
		}

		FOrbitalElements VesselElements;
		FOrbitalElements TargetElements;
		FCosmBodyHandle VesselParent;
		if (!Vessel->GetOrbitElements(VesselElements, VesselParent)
			|| VesselParent != Center.Handle
			|| VesselElements.SemiMajorAxisM <= 0.0
			|| VesselElements.Eccentricity >= 1.0
			|| !Orbit->GetBodyElements(Target.Handle, TargetElements))
		{
			OutMessage = TEXT("No local parking orbit");
			return false;
		}

		const double Now = Time->GetUniverseTime();
		const double Mu = Center.GM;
		const double TargetPeM = CosmTransferPlanner::ParkingRadiusForBody(Target);
		const double TargetSoiM = FMath::Max(
			Target.SOIRadiusM, Target.SurfaceRadiusM * 2.0);
		const double AimMaxM = TargetSoiM * 0.95;
		const double MinSafeM = Center.SurfaceRadiusM
			+ FMath::Max(5000.0, Center.AtmosphereTopM + 5000.0);
		const double VesselA = VesselElements.SemiMajorAxisM;
		const double VesselPeriod = 2.0 * UE_DOUBLE_PI
			* FMath::Sqrt(VesselA * VesselA * VesselA / Mu);
		const double TargetA = TargetElements.SemiMajorAxisM > 0.0
			? TargetElements.SemiMajorAxisM
			: (Target.UniPosM - Center.UniPosM).Size();

		CosmKepler::FOrbitalState VNow;
		if (!CosmKepler::SolveState(VesselElements, Mu, Now, VNow))
		{
			OutMessage = TEXT("Local parking state unavailable");
			return false;
		}
		const double ScanAT = 0.5 * (VNow.PosM.Size() + TargetA);
		const double HohmannT = UE_DOUBLE_PI * FMath::Sqrt(
			ScanAT * ScanAT * ScanAT / Mu);

		// A target whose period is many parking revolutions long (e.g. a moon at
		// 1.8 d versus a 90 min orbit) needs a departure scan over its phase, not
		// over one parking revolution. Short-period targets keep the legacy scan
		// so their behaviour does not change.
		const double TargetPeriod = TargetElements.SemiMajorAxisM > 0.0
			? 2.0 * UE_DOUBLE_PI * FMath::Sqrt(
				TargetElements.SemiMajorAxisM * TargetElements.SemiMajorAxisM
				* TargetElements.SemiMajorAxisM / Mu)
			: VesselPeriod * 8.0;
		const bool bLongPhaseTarget = TargetPeriod > VesselPeriod * 15.0;
		const double DepSpan = bLongPhaseTarget
			? FMath::Clamp(FMath::Max(VesselPeriod, TargetPeriod * 0.5), VesselPeriod, 3.0 * 86400.0)
			: VesselPeriod;
		const int32 DepSteps = bLongPhaseTarget ? 24 : 10;
		constexpr int32 TofSteps = 14;
		double BestScore = 1.0e30;
		double BestDep = 0.0;
		double BestArr = 0.0;
		double BestDv = 0.0;
		double BestVInf = 0.0;
		FVector BestV1 = FVector::ZeroVector;
		bool bFound = false;

		for (int32 DepIndex = 0; DepIndex <= DepSteps; ++DepIndex)
		{
			const double Dep = Now + 60.0
				+ (DepSpan - 60.0)
					* static_cast<double>(DepIndex) / DepSteps;
			CosmKepler::FOrbitalState VDep;
			if (!CosmKepler::SolveState(VesselElements, Mu, Dep, VDep))
			{
				continue;
			}
			for (int32 TofIndex = 0; TofIndex <= TofSteps; ++TofIndex)
			{
				// A wider flight-time range: a low-energy transfer can be much slower
				// than the Hohmann estimate, and the cheap arrivals live out there.
				const double Tof = HohmannT * (0.40 + 2.60
					* static_cast<double>(TofIndex) / TofSteps);
				const double Arr = Dep + Tof;
				CosmKepler::FOrbitalState TArr;
				if (!CosmKepler::SolveState(TargetElements, Mu, Arr, TArr))
				{
					continue;
				}
				const FVector N = FVector::CrossProduct(
					TArr.PosM, TArr.VelMps).GetSafeNormal();
				if (N.IsNearlyZero())
				{
					continue;
				}
				const FVector U1 = VDep.PosM.GetSafeNormal();
				const FVector U2 = TArr.PosM.GetSafeNormal();
				const FVector CrossU = FVector::CrossProduct(U1, U2);
				double Dnu = FMath::Atan2(
					CrossU.Size(),
					FMath::Clamp(FVector::DotProduct(U1, U2), -1.0, 1.0));
				if (FVector::DotProduct(CrossU, N) < 0.0)
				{
					Dnu = 2.0 * UE_DOUBLE_PI - Dnu;
				}
				if (Dnu <= 0.0)
				{
					Dnu += 2.0 * UE_DOUBLE_PI;
				}
				const double Angles[2] = {
					Dnu, 2.0 * UE_DOUBLE_PI - Dnu };
				for (const double Angle : Angles)
				{
					FVector Aim = TArr.PosM;
					FVector L1;
					FVector L2;
					if (!CosmLambert::LambertVelocities(
						VDep.PosM, Aim, Tof, Mu, Angle, L1, L2))
					{
						continue;
					}
					bool bAimOk = true;
					for (int32 Pass = 0; Pass < 3; ++Pass)
					{
						const FVector VRel = L2 - TArr.VelMps;
						const double VRelMag = VRel.Size();
						if (VRelMag < 1.0)
						{
							bAimOk = false;
							break;
						}
						const double ImpactM = TargetPeM * FMath::Sqrt(
							1.0 + 2.0 * Target.GM
								/ (TargetPeM * VRelMag * VRelMag));
						const double AimM = FMath::Min(ImpactM, AimMaxM);
						FVector Side = FVector::CrossProduct(
							VRel.GetSafeNormal(), N).GetSafeNormal();
						if (Side.IsNearlyZero())
						{
							Side = FVector::CrossProduct(
								VRel, TArr.PosM).GetSafeNormal();
						}
						if (Side.IsNearlyZero())
						{
							bAimOk = false;
							break;
						}
						Aim = TArr.PosM + Side * AimM;
						const FVector U2A = Aim.GetSafeNormal();
						const FVector CrossA = FVector::CrossProduct(U1, U2A);
						double AngleA = FMath::Atan2(
							CrossA.Size(),
							FMath::Clamp(
								FVector::DotProduct(U1, U2A), -1.0, 1.0));
						if (FVector::DotProduct(CrossA, N) < 0.0)
						{
							AngleA = 2.0 * UE_DOUBLE_PI - AngleA;
						}
						if (AngleA <= 0.0)
						{
							AngleA += 2.0 * UE_DOUBLE_PI;
						}
						if (!CosmLambert::LambertVelocities(
							VDep.PosM, Aim, Tof, Mu, AngleA, L1, L2))
						{
							bAimOk = false;
							break;
						}
					}
					if (!bAimOk)
					{
						continue;
					}
					const double Dv = (L1 - VDep.VelMps).Size();
					const double VInf = (L2 - TArr.VelMps).Size();
					if (!FMath::IsFinite(Dv) || !FMath::IsFinite(VInf))
					{
						continue;
					}
					FOrbitalElements Post;
					if (!CosmKepler::StateToElements(
						VDep.PosM, L1, Mu, Dep, Post))
					{
						continue;
					}
					const double PostPeM = Post.SemiMajorAxisM
						* (1.0 - Post.Eccentricity);
					if (Center.SurfaceRadiusM > 0.0
						&& PostPeM < MinSafeM)
					{
						continue;
					}
					const double PostApM = Post.SemiMajorAxisM
						* (1.0 + Post.Eccentricity);
					if (Post.SemiMajorAxisM > 0.0
						&& PostApM > Center.SOIRadiusM * 0.85)
					{
						continue;
					}
					// The capture burn has to remove the arrival relative speed, so it
					// costs about VInf - not a third of it. Weighting it down made the
					// solver prefer fast arrivals that save departure delta-v and then
					// arrive too fast to capture.
					const double Score = Dv + VInf;
					if (Score < BestScore)
					{
						BestScore = Score;
						BestDep = Dep;
						BestArr = Arr;
						BestDv = Dv;
						BestVInf = VInf;
						BestV1 = L1;
						bFound = true;
					}
				}
			}
		}
		if (!bFound)
		{
			OutMessage = TEXT("No local Lambert solution");
			UE_LOG(LogTemp, Display,
				TEXT("CosmAuto: local lambert found no solution target=%s"),
				*Target.Name.ToString());
			return false;
		}

		State.bNodeBaseOverride = false;
		State.ActiveManeuverNode = FCosmManeuverNode();
		if (!RebuildManeuverNode(BestDep, bLongPhaseTarget))
		{
			OutMessage = TEXT("Local Lambert node not representable");
			return false;
		}
		const FVector DvVec = BestV1 - State.ActiveManeuverNode.BaseVelRelM;
		State.ActiveManeuverNode.ProgradeMps =
			FVector::DotProduct(DvVec, State.ActiveManeuverNode.Prograde);
		State.ActiveManeuverNode.NormalMps =
			FVector::DotProduct(DvVec, State.ActiveManeuverNode.Normal);
		State.ActiveManeuverNode.RadialMps =
			FVector::DotProduct(DvVec, State.ActiveManeuverNode.Radial);
		if (!RebuildManeuverNode(BestDep, bLongPhaseTarget))
		{
			OutMessage = TEXT("Local Lambert node is not representable");
			return false;
		}

		CosmKepler::FOrbitalState TargetArr;
		CosmKepler::FOrbitalState ResultArr;
		double MissM = 1.0e30;
		if (CosmKepler::SolveState(
				TargetElements, Mu, BestArr, TargetArr)
			&& CosmKepler::SolveState(
				State.ActiveManeuverNode.ResultElements, Mu, BestArr, ResultArr))
		{
			MissM = (ResultArr.PosM - TargetArr.PosM).Size();
		}
		if (!FMath::IsFinite(MissM) || MissM > TargetSoiM * 0.95)
		{
			OutMessage = TEXT("Local Lambert node does not enter the target SOI");
			return false;
		}

		OutDepSec = BestDep;
		OutArrSec = BestArr;
		OutPeM = TargetPeM;
		OutDepartureDvMps = BestDv;
		// Capture cost is not the arrival relative speed: the burn happens deep in
		// the moon gravity well, so the Oberth effect makes it much cheaper. Use the
		// circularisation burn at the target periapsis instead, or the trip budget
		// gate rejects windows the ship could actually fly.
		{
			const double CaptureRpM = FMath::Max(TargetPeM, 1.0);
			const double VCirc = FMath::Sqrt(FMath::Max(Target.GM, 0.0) / CaptureRpM);
			const double VArrival = FMath::Sqrt(FMath::Max(0.0,
				BestVInf * BestVInf + 2.0 * FMath::Max(Target.GM, 0.0) / CaptureRpM));
			OutCaptureDvMps = FMath::Max(0.0, VArrival - VCirc);
		}
		CosmTransferPlanner::FCosmMissionConic Conic;
		if (CosmKepler::SolveState(
				State.ActiveManeuverNode.ResultElements, Mu, BestArr, ResultArr)
			&& CosmKepler::SolveState(
				TargetElements, Mu, BestArr, TargetArr)
			&& CosmTransferPlanner::EvaluateMissionConic(
				ResultArr.PosM - TargetArr.PosM,
				ResultArr.VelMps - TargetArr.VelMps,
				Target.GM, Conic))
		{
			OutPeM = Conic.PeriapsisM;
		}
		OutMessage = FString::Printf(
			TEXT("LOCAL LAMBERT: %s  dV %.0f m/s  Pe %.0f km"),
			*Target.Name.ToString(), BestDv,
			(OutPeM - Target.SurfaceRadiusM) / 1000.0);
		UE_LOG(LogTemp, Display,
			TEXT("CosmAuto: local lambert node dV=%.0f vinf=%.0f miss=%.0f km Pe=%.0f km dep=+%.0f tof=%.0f"),
			BestDv, BestVInf, MissM / 1000.0,
			(OutPeM - Target.SurfaceRadiusM) / 1000.0,
			BestDep - Now, BestArr - BestDep);
		return true;
	}

	bool FCosmAutomaticTransfer::DesignLocalLambertNodeAtWindow(
		const FCosmBodyInfo& Center,
		const FCosmBodyInfo& Target,
		double& OutDepSec,
		double& OutArrSec,
		double& OutPeM,
		double& OutDepartureDvMps,
		double& OutCaptureDvMps,
		bool bLongWay,
		FString& OutMessage)
	{
		OutPeM = 0.0;
		OutDepartureDvMps = 0.0;
		OutCaptureDvMps = 0.0;
		if (Center.GM <= 0.0 || Target.GM <= 0.0)
		{
			OutMessage = TEXT("Local Lambert frames unavailable");
			return false;
		}
		FOrbitalElements VesselElements;
		FOrbitalElements TargetElements;
		FCosmBodyHandle VesselParent;
		if (!Vessel->GetOrbitElements(VesselElements, VesselParent)
			|| VesselParent != Center.Handle
			|| VesselElements.SemiMajorAxisM <= 0.0
			|| VesselElements.Eccentricity >= 1.0
			|| !Orbit->GetBodyElements(Target.Handle, TargetElements))
		{
			OutMessage = TEXT("No local parking orbit");
			return false;
		}
		const double Now = Time->GetUniverseTime();
		const double Mu = Center.GM;
		const double TargetPeM = CosmTransferPlanner::ParkingRadiusForBody(Target);
		const double TargetSoiM = FMath::Max(Target.SOIRadiusM, Target.SurfaceRadiusM * 2.0);
		const double AimMaxM = TargetSoiM * 0.95;
		const double MinSafeM = Center.SurfaceRadiusM
			+ FMath::Max(5000.0, Center.AtmosphereTopM + 5000.0);
		const double VesselPeriod = 2.0 * UE_DOUBLE_PI * FMath::Sqrt(
			FMath::Pow(VesselElements.SemiMajorAxisM, 3.0) / Mu);

		const double Dep = FMath::Max(OutDepSec, Now);
		const double Arr = OutArrSec;
		const double Tof = Arr - Dep;
		if (!FMath::IsFinite(Dep) || !FMath::IsFinite(Arr) || Tof <= 1.0)
		{
			OutMessage = TEXT("Selected window has no duration");
			return false;
		}
		if (OutDepSec < Now - 5.0)
		{
			OutMessage = TEXT("Selected departure window has already passed");
			return false;
		}
		CosmKepler::FOrbitalState VDep;
		CosmKepler::FOrbitalState TArr;
		if (!CosmKepler::SolveState(VesselElements, Mu, Dep, VDep)
			|| !CosmKepler::SolveState(TargetElements, Mu, Arr, TArr))
		{
			OutMessage = TEXT("Selected window state unavailable");
			return false;
		}
		const FVector N = FVector::CrossProduct(
			TArr.PosM, TArr.VelMps).GetSafeNormal();
		if (N.IsNearlyZero())
		{
			OutMessage = TEXT("Selected window target frame unavailable");
			return false;
		}
		const FVector U1 = VDep.PosM.GetSafeNormal();
		const FVector U2 = TArr.PosM.GetSafeNormal();
		const FVector CrossU = FVector::CrossProduct(U1, U2);
		double Dnu = FMath::Atan2(
			CrossU.Size(),
			FMath::Clamp(FVector::DotProduct(U1, U2), -1.0, 1.0));
		if (FVector::DotProduct(CrossU, N) < 0.0)
		{
			Dnu = 2.0 * UE_DOUBLE_PI - Dnu;
		}
		if (Dnu <= 0.0)
		{
			Dnu += 2.0 * UE_DOUBLE_PI;
		}
		const double Angle = bLongWay ? (2.0 * UE_DOUBLE_PI - Dnu) : Dnu;
		if (Angle <= 1.0e-6 || Angle >= 2.0 * UE_DOUBLE_PI - 1.0e-6)
		{
			OutMessage = TEXT("Selected window transfer angle is degenerate");
			return false;
		}
		FVector Aim = TArr.PosM;
		FVector L1;
		FVector L2;
		if (!CosmLambert::LambertVelocities(
			VDep.PosM, Aim, Tof, Mu, Angle, L1, L2))
		{
			OutMessage = TEXT("Selected window has no Lambert solution");
			return false;
		}
		bool bAimOk = true;
		for (int32 Pass = 0; Pass < 8; ++Pass)
		{
			const FVector VRel = L2 - TArr.VelMps;
			const double VRelMag = VRel.Size();
			if (VRelMag < 1.0)
			{
				bAimOk = false;
				break;
			}
			const double ImpactM = TargetPeM * FMath::Sqrt(
				1.0 + 2.0 * Target.GM / (TargetPeM * VRelMag * VRelMag));
			const double AimM = FMath::Min(ImpactM, AimMaxM);
			FVector Side = FVector::CrossProduct(
				VRel.GetSafeNormal(), N).GetSafeNormal();
			if (Side.IsNearlyZero())
			{
				Side = FVector::CrossProduct(VRel, TArr.PosM).GetSafeNormal();
			}
			if (Side.IsNearlyZero())
			{
				bAimOk = false;
				break;
			}
			Aim = TArr.PosM + Side * AimM;
			const FVector U2A = Aim.GetSafeNormal();
			const FVector CrossA = FVector::CrossProduct(U1, U2A);
			double AngleA = FMath::Atan2(
				CrossA.Size(),
				FMath::Clamp(FVector::DotProduct(U1, U2A), -1.0, 1.0));
			if (FVector::DotProduct(CrossA, N) < 0.0)
			{
				AngleA = 2.0 * UE_DOUBLE_PI - AngleA;
			}
			if (AngleA <= 0.0)
			{
				AngleA += 2.0 * UE_DOUBLE_PI;
			}
			if (bLongWay)
			{
				AngleA = 2.0 * UE_DOUBLE_PI - AngleA;
			}
			if (!CosmLambert::LambertVelocities(
				VDep.PosM, Aim, Tof, Mu, AngleA, L1, L2))
			{
				bAimOk = false;
				break;
			}
		}
		if (!bAimOk)
		{
			OutMessage = TEXT("Selected window aim refinement failed");
			return false;
		}
		const double Dv = (L1 - VDep.VelMps).Size();
		const double VInf = (L2 - TArr.VelMps).Size();
		if (!FMath::IsFinite(Dv) || !FMath::IsFinite(VInf))
		{
			OutMessage = TEXT("Selected window impulse is not finite");
			return false;
		}
		FOrbitalElements Post;
		if (!CosmKepler::StateToElements(VDep.PosM, L1, Mu, Dep, Post)
			|| Post.SemiMajorAxisM <= 0.0 || Post.Eccentricity >= 1.0)
		{
			OutMessage = TEXT("Selected window is not a bound transfer");
			return false;
		}
		const double PostPeM = Post.SemiMajorAxisM * (1.0 - Post.Eccentricity);
		if (Center.SurfaceRadiusM > 0.0 && PostPeM < MinSafeM)
		{
			OutMessage = TEXT("Selected window periapsis is below the safe altitude");
			return false;
		}
		const double PostApM = Post.SemiMajorAxisM * (1.0 + Post.Eccentricity);
		if (Center.SOIRadiusM > 0.0 && PostApM > Center.SOIRadiusM * 0.85)
		{
			OutMessage = TEXT("Selected window would leave the origin SOI");
			return false;
		}
		CosmKepler::FOrbitalState CandidateArr;
		double MissM = 1.0e30;
		if (CosmKepler::SolveState(Post, Mu, Arr, CandidateArr))
		{
			MissM = FVector::Dist(CandidateArr.PosM, TArr.PosM);
		}
		if (!FMath::IsFinite(MissM) || MissM > TargetSoiM * 0.95)
		{
			OutMessage = TEXT("Selected window does not enter the target SOI");
			return false;
		}
		State.bNodeBaseOverride = false;
		State.ActiveManeuverNode = FCosmManeuverNode();
		const bool bAllowScheduled = Dep - Now > VesselPeriod;
		if (!RebuildManeuverNode(Dep, bAllowScheduled))
		{
			OutMessage = TEXT("Selected departure node not representable");
			return false;
		}
		const FVector DvVec = L1 - State.ActiveManeuverNode.BaseVelRelM;
		State.ActiveManeuverNode.ProgradeMps =
			FVector::DotProduct(DvVec, State.ActiveManeuverNode.Prograde);
		State.ActiveManeuverNode.NormalMps =
			FVector::DotProduct(DvVec, State.ActiveManeuverNode.Normal);
		State.ActiveManeuverNode.RadialMps =
			FVector::DotProduct(DvVec, State.ActiveManeuverNode.Radial);
		if (!RebuildManeuverNode(Dep, bAllowScheduled)
			|| !State.ActiveManeuverNode.bResultBound
			|| State.ActiveManeuverNode.ResultElements.SemiMajorAxisM <= 0.0
			|| State.ActiveManeuverNode.ResultElements.Eccentricity >= 1.0)
		{
			OutMessage = TEXT("Selected departure node is not a bound transfer");
			return false;
		}
		if (State.ActiveManeuverNode.ParentBody != Center.Handle)
		{
			OutMessage = TEXT("Selected departure node is in the wrong SOI");
			return false;
		}
		OutDepSec = Dep;
		OutArrSec = Arr;
		OutDepartureDvMps = Dv;
		OutPeM = TargetPeM;
		CosmTransferPlanner::FCosmMissionConic Conic;
		CosmKepler::FOrbitalState ResultArr;
		if (CosmKepler::SolveState(State.ActiveManeuverNode.ResultElements, Mu, Arr, ResultArr)
			&& CosmTransferPlanner::EvaluateMissionConic(
				ResultArr.PosM - TArr.PosM,
				ResultArr.VelMps - TArr.VelMps,
				Target.GM, Conic))
		{
			OutPeM = Conic.PeriapsisM;
		}
		// Capture happens at the periapsis the bolted node actually reaches, so
		// price it there rather than at the requested parking radius. This keeps
		// the planner estimate, the executor log and the arrival ellipse aligned.
		const double CaptureRpM = FMath::Max(OutPeM, 1.0);
		const double VCirc = FMath::Sqrt(FMath::Max(Target.GM, 0.0) / CaptureRpM);
		const double VArrival = FMath::Sqrt(FMath::Max(0.0,
			VInf * VInf + 2.0 * FMath::Max(Target.GM, 0.0) / CaptureRpM));
		OutCaptureDvMps = FMath::Max(0.0, VArrival - VCirc);
		OutMessage = FString::Printf(
			TEXT("LOCAL LAMBERT WINDOW: %s  dV %.0f m/s  Pe %.0f km  %s"),
			*Target.Name.ToString(), Dv,
			(OutPeM - Target.SurfaceRadiusM) / 1000.0,
			bLongWay ? TEXT("long-way") : TEXT("short-way"));
		UE_LOG(LogTemp, Display,
			TEXT("CosmAuto: selected local lambert window dV=%.0f vinf=%.0f miss=%.0f km Pe=%.0f km dep=+%.0f tof=%.0f long=%d"),
			Dv, VInf, MissM / 1000.0, (OutPeM - Target.SurfaceRadiusM) / 1000.0,
			Dep - Now, Arr - Dep, bLongWay ? 1 : 0);
		return true;
	}

	void FCosmAutomaticTransfer::DisableAutoTransfer()
	{
		// Why a transfer stopped is the only thing a failing leg does not say by
		// itself: the orbit is left as whatever the last burn produced.
		UE_LOG(LogTemp, Display, TEXT("CosmAutoDiag: transfer stopped status=%s phase=%d step=%d/%d fuel=%.0f"),
			*State.AutoTransferStatus, State.AutoTransferPhase, State.ActiveRouteStep,
			State.ActiveRoute.Num(), Vessel->GetTotalActiveFuelKg());
		{
			// One-shot trap for the transfer that stops while circularising at the
			// destination: dump who decided to stop.
			static bool bDumpedPhase5Stop = false;
			if (!bDumpedPhase5Stop && State.AutoTransferPhase == 5)
			{
				bDumpedPhase5Stop = true;
				UE_LOG(LogTemp, Warning, TEXT("CosmAutoDiag: transfer stopped in phase 5 - dumping the caller stack"));
				FDebug::DumpStackTraceToLog(ELogVerbosity::Display);
			}
		}
		if (State.bNodeBurnActive)
		{
			Control.CancelNodeBurn(Vessel, true);
		}
		if (State.bWarpToTargetActive)
		{
			State.bWarpToTargetActive = false;
		}
		if (State.bAutoTransferActive)
		{
			RequestWarp(0);
		}
		{
			const double StopTime = Time ? Time->GetUniverseTime() : 0.0;
			auto StopTask = [this, StopTime](ECosmFlightTaskState To, const TCHAR* Trigger)
			{
				FString Error;
				const FString Controller = FString::Printf(TEXT("auto transfer owns=%d"), State.OwnsFlightControls() ? 1 : 0);
				if (State.TaskMachine.CanTransitionTo(ECosmFlightTaskState::Aborting))
				{
					State.TaskMachine.TransitionTo(ECosmFlightTaskState::Aborting, StopTime, Trigger, TEXT("auto"), Controller,
						FString(), FString(), &Error);
				}
				if (State.TaskMachine.CanTransitionTo(To))
				{
					State.TaskMachine.TransitionTo(To, StopTime, Trigger, TEXT("auto"), Controller,
						FString(), FString(), &Error);
				}
				else if (State.TaskMachine.CanTransitionTo(ECosmFlightTaskState::Idle))
				{
					State.TaskMachine.TransitionTo(ECosmFlightTaskState::Idle, StopTime, Trigger, TEXT("auto"), Controller,
						FString(), FString(), &Error);
				}
			};
			if (State.TaskMachine.State == ECosmFlightTaskState::Executing
				|| State.TaskMachine.State == ECosmFlightTaskState::Paused
				|| State.TaskMachine.State == ECosmFlightTaskState::ConstraintViolation)
			{
				StopTask(ECosmFlightTaskState::Aborted, TEXT("auto transfer stopped"));
			}
			else if (State.TaskMachine.State != ECosmFlightTaskState::Idle
				&& State.TaskMachine.State != ECosmFlightTaskState::Aborted
				&& State.TaskMachine.State != ECosmFlightTaskState::Completed
				&& State.TaskMachine.State != ECosmFlightTaskState::Failed)
			{
				StopTask(ECosmFlightTaskState::Idle, TEXT("auto transfer cancelled"));
			}
		}
		{
			const double StopEpoch = Time ? Time->GetUniverseTime() : 0.0;
			FCosmExecutionReport& Report = State.ExecutionReport;
			if (State.bHasExecutionReport && Report.TaskId.StartsWith(TEXT("auto-transfer"))
				&& (Report.ExecutionState == ECosmFlightTaskState::Executing || Report.ExecutionState == ECosmFlightTaskState::Paused))
			{
				Report.ExecutionState = ECosmFlightTaskState::Aborted;
				Report.ConstraintStatus = TEXT("cancelled or stopped");
				Report.UpdatedEpochSec = StopEpoch;
				FCosmExecutionEvent Event;
				Event.EpochSec = StopEpoch;
				Event.Kind = TEXT("ABORTED");
				Event.Text = TEXT("auto transfer stopped");
				Event.bWarning = true;
				Report.EventLog.Add(MoveTemp(Event));
			}
			State.AutoSelectedPlannedArrivalPeM = 0.0;
			State.AutoSelectedPlannedArrivalApM = 0.0;
			State.AutoSelectedPlannedArrivalE = 0.0;
		}
		State.bAutoTransferActive = false;
		State.AutoTransferPhase = 0;
		State.AutoTransferTarget = FCosmBodyHandle();
		State.AutoTransferStatus = TEXT("OFF");
		State.bAutoCenterNodeDone = false;
		State.bAutoCaptureNodeCreated = false;
		State.AutoCaptureRaiseCount = 0;
		State.AutoMccAttempts = 0;
		State.bAutoCircularizeForArrival = false;
		State.bRouteLegEnroute = false;
		State.bRouteEscapeHold = false;
		State.bAutoUseSelectedCandidate = false;
		State.AutoSelectedCandidateKey.Reset();
		State.AutoSelectedFirstLegPlan = FCosmTransferPlan();
		State.bAutoSelectedLongWay = false;
		State.AutoSelectedCaptureMode = 0;
		State.BumpStateVersion();
		if (State.bHasExecutionReport)
		{
			State.ExecutionReport.ActualStateVersion = State.StateVersion;
		}
		ShowMessage(TEXT("AUTO TRANSFER: OFF"), FColor(180, 200, 230));
	}

	void FCosmAutomaticTransfer::StartAutoTransferTo(const FCosmBodyHandle& Target, const FCosmTransferCandidate* Candidate)
	{
		COSM_ARCH_SCOPE_CAT(TEXT("StartAutoTransferTo"), TEXT("AutoTransfer"));
		auto RunTaskTransition = [this](ECosmFlightTaskState To, const TCHAR* Trigger) -> bool
		{
			const double NowSec = Time ? Time->GetUniverseTime() : 0.0;
			FString Error;
			const bool bOk = State.TaskMachine.TransitionTo(To, NowSec, Trigger, TEXT("auto"),
				FString::Printf(TEXT("transfer owns=%d phase=%d"), State.OwnsFlightControls() ? 1 : 0, State.AutoTransferPhase),
				FString(), FString(), &Error);
			if (!bOk)
			{
				UE_LOG(LogTemp, Warning, TEXT("CosmTask: %s"), *Error);
			}
			return bOk;
		};
		auto BeginTransferTask = [this, &RunTaskTransition](const TCHAR* PlanTrigger)
		{
			State.TaskMachine.Reset();
			State.TaskMachine.PlanVersion = 1;
			State.TaskMachine.StateVersion = State.StateVersion + 1;
			RunTaskTransition(ECosmFlightTaskState::Configuring, TEXT("auto transfer requested"));
			RunTaskTransition(ECosmFlightTaskState::Planning, PlanTrigger);
			RunTaskTransition(ECosmFlightTaskState::PlanReady, TEXT("plan ready"));
			RunTaskTransition(ECosmFlightTaskState::AwaitingConfirmation, TEXT("pilot start command"));
			RunTaskTransition(ECosmFlightTaskState::Executing, TEXT("start transfer"));
		};
		if (!Target.IsValid())
		{
			ShowMessage(TEXT("No vessel/target for auto transfer"), FColor::Orange);
			return;
		}

		Orbit->UpdatePositionsNow();
		const FCosmBodyHandle CurrentSoi =
			Orbit->FindSOIBodyAtTime(Vessel->GetUniversePosMeters(), Vessel->GetStateUniverseTimeSec());
		FCosmBodyInfo TargetInfo;
		FCosmBodyInfo CurrentInfo;
		if (!Orbit->GetBodyInfo(Target, TargetInfo)
			|| !Orbit->GetBodyInfo(CurrentSoi, CurrentInfo))
		{
			ShowMessage(TEXT("Target body is unavailable"), FColor::Orange);
			return;
		}
		if (Target == CurrentSoi)
		{
			ShowMessage(
				TEXT("You are already in that body's SOI"),
				FColor::Orange);
			return;
		}
		if (Target == Orbit->GetRootBodyHandle())
		{
			ShowMessage(
				TEXT("The star is not a capture target"),
				FColor::Orange);
			return;
		}
		if (CurrentSoi == Orbit->GetRootBodyHandle())
		{
			ShowMessage(
				TEXT("AUTO TRANSFER: return to a planet/moon orbit first (CONTROLS > HOME 200)"),
				FColor::Orange);
			return;
		}

		FOrbitalElements ParkingElements;
		FCosmBodyHandle ParkingParent;
		if (!Vessel->GetOrbitElements(ParkingElements, ParkingParent)
			|| ParkingParent != CurrentSoi
			|| ParkingElements.SemiMajorAxisM <= 0.0)
		{
			ShowMessage(
				TEXT("AUTO TRANSFER: need a bound parking orbit (press Z for rails)"),
				FColor::Orange);
			return;
		}
		const double PeAltKm = (ParkingElements.SemiMajorAxisM
			* (1.0 - ParkingElements.Eccentricity)
			- CurrentInfo.SurfaceRadiusM) / 1000.0;
		const double ApAltKm = (ParkingElements.SemiMajorAxisM
			* (1.0 + ParkingElements.Eccentricity)
			- CurrentInfo.SurfaceRadiusM) / 1000.0;

		// Any bound orbit is accepted. If it is eccentric or too high, fix the
		// eccentricity first with a real circularization node, then re-plan the
		// target route from the resulting orbit.
		if (ParkingElements.Eccentricity >= 0.10
			|| PeAltKm < (CurrentInfo.AtmosphereTopM + 5000.0) / 1000.0
			|| ApAltKm > 5000.0)
		{
			State.MoonMissionPhase = 0;
			State.bMissionMoonEnroute = false;
			State.bMissionMoonApproachReady = false;
			if (State.bNodeBurnActive)
			{
				Control.CancelNodeBurn(Vessel, true);
			}
			if (State.bWarpToTargetActive)
			{
				State.bWarpToTargetActive = false;
			}
			State.AutoTransferTarget = Target;
			State.bAutoTransferActive = true;
			State.AutoEccFixAttempts = 1;
			State.bAutoCircularizeForArrival = false;
			State.AutoTransferPhase = 5;
			State.AutoTransferPhaseStartSec = Time->GetUniverseTime();
			State.AutoTransferStatus = FString::Printf(
				TEXT("CIRCULARIZE first (Pe %.0f km Ap %.0f km e %.3f)"),
				PeAltKm, ApAltKm, ParkingElements.Eccentricity);
			ShowMessage(
				FString::Printf(
					TEXT("AUTO TRANSFER: eccentricity first  Pe %.0f km  Ap %.0f km  e %.3f"),
					PeAltKm, ApAltKm, ParkingElements.Eccentricity),
				FColor(120, 235, 180));
			State.bAutoCircularizeForArrival = false;
			State.ExecutionReport = FCosmExecutionReport();
			State.bHasExecutionReport = true;
			{
				const double StartEpoch = Time->GetUniverseTime();
				FCosmExecutionReport& Report = State.ExecutionReport;
				Report.TaskId = TEXT("auto-transfer[circularize-first]");
				Report.PlanVersion = 1;
				Report.ExecutionState = ECosmFlightTaskState::Executing;
				Report.CurrentStep = 0;
				Report.ActualStateVersion = State.StateVersion;
				Report.CommandedControl = State.AutoTransferStatus;
				Report.UpdatedEpochSec = StartEpoch;
				FCosmExecutionEvent Event;
				Event.EpochSec = StartEpoch;
				Event.Kind = TEXT("START");
				Event.Text = TEXT("circularize parking orbit before transfer");
				Event.bWarning = false;
				Report.EventLog.Add(MoveTemp(Event));
			}
			BeginTransferTask(TEXT("eccentricity circularization"));
			State.BumpStateVersion();
			if (!StartAutoCircularize())
			{
				DisableAutoTransfer();
			}
			return;
		}
		State.AutoEccFixAttempts = 0;
		if (!Vessel->IsOnRails())
		{
			Vessel->ToggleManual();
		}
		if (!Vessel->IsOnRails())
		{
			ShowMessage(
				TEXT("AUTO TRANSFER needs a stable rail orbit (press Z above the atmosphere)"),
				FColor::Orange);
			return;
		}

		TArray<FCosmTransferRouteStep> Route;
		if (!BuildTransferRoute(Target, Route) || Route.IsEmpty())
		{
			ShowMessage(
				FString::Printf(TEXT("No patched-conic route to %s from %s"),
					*TargetInfo.Name.ToString(), *CurrentInfo.Name.ToString()),
				FColor::Orange);
			return;
		}

		bool bUseCandidate = false;
		if (Candidate)
		{
			bool bRouteMatches = Candidate->Route.Num() == Route.Num();
			for (int32 I = 0; bRouteMatches && I < Route.Num(); ++I)
			{
				bRouteMatches = Candidate->Route[I].Kind == Route[I].Kind
					&& Candidate->Route[I].CenterBody == Route[I].CenterBody
					&& Candidate->Route[I].OriginBody == Route[I].OriginBody
					&& Candidate->Route[I].TargetBody == Route[I].TargetBody;
			}
			if (!Candidate->bExecutable || !Candidate->IsFeasible()
				|| Candidate->LegPlans.IsEmpty() || !Candidate->LegPlans[0].bValid)
			{
				ShowMessage(TEXT("AUTO TRANSFER: selected candidate is preview-only or over budget"),
					FColor::Orange);
				return;
			}
			if (!bRouteMatches
				|| Candidate->LegPlans[0].DepartureTimeSec <= Time->GetUniverseTime() - 5.0)
			{
				ShowMessage(TEXT("AUTO TRANSFER: selected window has expired or the route changed - replan"),
					FColor::Orange);
				return;
			}
			bUseCandidate = true;
		}

		// The generic target route supersedes the fixed lunar mission and any
		// assisted leg that was already running.
		State.MoonMissionPhase = 0;
		State.bMissionMoonEnroute = false;
		State.bMissionMoonApproachReady = false;
		State.bMissionMoonWarpEngaged = false;
		if (State.bNodeBurnActive)
		{
			Control.CancelNodeBurn(Vessel, true);
		}
		if (State.bWarpToTargetActive)
		{
			State.bWarpToTargetActive = false;
		}
		State.bRouteLegEnroute = false;
		State.bRouteEscapeHold = false;

		State.ActiveRoute = Route;
		State.ActiveRouteStep = 0;
		State.AutoTransferTarget = Target;
		State.bAutoTransferActive = true;
		State.AutoTransferPhase = 4;
		State.AutoTransferPhaseStartSec = Time->GetUniverseTime();
		State.AutoSoiEntrySec = -1.0;
		State.AutoManualRetrySec = -1.0;
		State.bAutoCenterNodeDone = false;
		State.bAutoCaptureNodeCreated = false;
		State.AutoCaptureRaiseCount = 0;
		State.AutoMccAttempts = 0;
		State.bAutoCircularizeForArrival = false;
		State.bAutoUseSelectedCandidate = bUseCandidate;
		State.AutoSelectedCandidateKey = bUseCandidate ? Candidate->Key : FString();
		State.AutoSelectedFirstLegPlan = bUseCandidate ? Candidate->LegPlans[0] : FCosmTransferPlan();
		State.bAutoSelectedLongWay = bUseCandidate
			&& Candidate->Kind == ECosmTransferCandidateKind::LambertLong;
		State.AutoSelectedCaptureMode = bUseCandidate
			? static_cast<uint8>(Candidate->CaptureMode) : 0;
		State.AutoSelectedPlannedArrivalPeM = bUseCandidate ? Candidate->ArrivalPeriapsisM : 0.0;
		State.AutoSelectedPlannedArrivalApM = bUseCandidate ? Candidate->ArrivalApoapsisM : 0.0;
		State.AutoSelectedPlannedArrivalE = bUseCandidate ? Candidate->ArrivalEccentricity : 0.0;
		State.AutoTransferStatus = FString::Printf(
			TEXT("ROUTE %s"), *GetRouteSummary());
		State.ExecutionReport = FCosmExecutionReport();
		State.bHasExecutionReport = true;
		{
			const double StartEpoch = Time->GetUniverseTime();
			FCosmExecutionReport& Report = State.ExecutionReport;
			Report.TaskId = bUseCandidate
				? FString::Printf(TEXT("auto-transfer[%s]"), *Candidate->Key) : FString(TEXT("auto-transfer[scan]"));
			Report.PlanVersion = 1;
			Report.ExecutionState = ECosmFlightTaskState::Executing;
			Report.CurrentStep = 0;
			Report.ActualStateVersion = State.StateVersion;
			Report.CommandedControl = FString::Printf(TEXT("route legs=%d capture=%s"),
				State.ActiveRoute.Num(), bUseCandidate ? *Candidate->CaptureModeLabel : TEXT("ellipse+capture"));
			Report.ConstraintStatus = bUseCandidate
				? FString::Printf(TEXT("selected candidate margin %+.1f%%"), 100.0 * Candidate->MarginFraction)
				: FString(TEXT("auto route scan"));
			Report.UpdatedEpochSec = StartEpoch;
			FCosmExecutionEvent Event;
			Event.EpochSec = StartEpoch;
			Event.Kind = TEXT("START");
			Event.Text = Report.CommandedControl;
			Event.bWarning = false;
			Report.EventLog.Add(MoveTemp(Event));
		}
		BeginTransferTask(bUseCandidate ? TEXT("selected planner candidate") : TEXT("route scan"));
		State.BumpStateVersion();
		ShowMessage(
			FString::Printf(
				TEXT("AUTO TRANSFER: %s\n%s"),
				*GetRouteSummary(), *State.AutoTransferStatus),
			FColor(120, 235, 180));
		UE_LOG(LogTemp, Display,
			TEXT("CosmAuto: start target=%s routeSteps=%d"),
			*TargetInfo.Name.ToString(), State.ActiveRoute.Num());
		StartAutoLeg();
	}

	bool FCosmAutomaticTransfer::StartAutoLeg()
	{
		COSM_ARCH_SCOPE_CAT(TEXT("StartAutoLeg"), TEXT("AutoTransfer"));
		if (!State.bAutoTransferActive)
		{
			return false;
		}
		if (!State.ActiveRoute.IsValidIndex(State.ActiveRouteStep))
		{
			AdvanceAutoLeg();
			return false;
		}

		FCosmTransferPlan Plan;
		bool bUseSelectedPlan = false;
		if (State.bAutoUseSelectedCandidate && State.ActiveRouteStep == 0
			&& State.AutoSelectedFirstLegPlan.bValid)
		{
			const FCosmTransferRouteStep& Step = State.ActiveRoute[State.ActiveRouteStep];
			const FCosmTransferPlan& Selected = State.AutoSelectedFirstLegPlan;
			if (Selected.TargetBody == Step.TargetBody
				&& Selected.CenterBody == Step.CenterBody
				&& Selected.OriginBody == Step.OriginBody
				&& Selected.DepartureTimeSec > Time->GetUniverseTime() - 5.0)
			{
				Plan = Selected;
				bUseSelectedPlan = true;
				UE_LOG(LogTemp, Display,
					TEXT("CosmAuto: flying planner-selected window key=%s dep=+%.0f tof=%.0f"),
					*State.AutoSelectedCandidateKey, Plan.DepartureTimeSec - Time->GetUniverseTime(),
					Plan.ArrivalTimeSec - Plan.DepartureTimeSec);
			}
			else
			{
				State.AutoTransferStatus = TEXT("Selected window expired or route changed - replan");
				UE_LOG(LogTemp, Warning, TEXT("CosmAuto: %s"), *State.AutoTransferStatus);
				ShowMessage(State.AutoTransferStatus, FColor::Orange);
				DisableAutoTransfer();
				return false;
			}
		}
		if (!bUseSelectedPlan
			&& (!BuildRouteLegPlan(State.ActiveRoute[State.ActiveRouteStep], Plan)
				|| !Plan.bValid))
		{
			UE_LOG(LogTemp, Warning,
				TEXT("CosmAuto: leg plan failed step=%d/%d kind=%d label=%s"),
				State.ActiveRouteStep + 1, State.ActiveRoute.Num(),
				static_cast<int32>(State.ActiveRoute[State.ActiveRouteStep].Kind),
				*State.ActiveRoute[State.ActiveRouteStep].Label);
			ShowMessage(
				TEXT("AUTO TRANSFER: current leg has no stable parking orbit"),
				FColor::Orange);
			DisableAutoTransfer();
			return false;
		}
		Plan.RouteSummary = GetRouteSummary();
		// Whole-trip budget gate. Per-burn checks come too late: by the time the
		// capture is armed the departure has already spent the propellant that the
		// capture needed, and the failure shows up as an unexplained wide orbit.
		// Refuse the window here instead, while nothing has been burned.
		{
			const bool bLocalLeg = Plan.bLocalMoonTransfer;
			const double TripCostMps = Plan.DepartureDeltaVMps + Plan.CaptureDeltaVMps;
			const double AvailableMps = AvailableDeltaVMps(*Vessel);
			// Keep a 3 percent reserve rather than 5: the stock craft carrying its own
			// instruments lands twelve metres per second inside a 5 percent margin, and a
			// window rejected by a rounding error reads as a broken transfer.
			const double BudgetMps = AvailableMps * 0.97;
			UE_LOG(LogTemp, Display,
				TEXT("CosmAutoDiag: trip budget departure=%.0f capture=%.0f total=%.0f available=%.0f fits=%d"),
				Plan.DepartureDeltaVMps, Plan.CaptureDeltaVMps, TripCostMps, AvailableMps,
				(TripCostMps <= BudgetMps) ? 1 : 0);
			if (!bLocalLeg && AvailableMps > 0.0 && TripCostMps > BudgetMps)
			{
				State.AutoTransferStatus = FString::Printf(
					TEXT("Window needs %.0f m/s, ship has %.0f - waiting for a cheaper one"),
					TripCostMps, AvailableMps);
				UE_LOG(LogTemp, Warning, TEXT("CosmAuto: %s"), *State.AutoTransferStatus);
				ShowMessage(State.AutoTransferStatus, FColor::Orange);
				DisableAutoTransfer();
				return false;
			}
		}
		State.ActiveTransferPlan = Plan;
		State.bAutoCenterNodeDone = false;
		State.AutoDiagLastSoi = 0;
		State.bAutoCaptureNodeCreated = false;
		State.AutoCaptureRaiseCount = 0;
		State.AutoMccAttempts = 0;
		State.bAutoCircularizeForArrival = false;
		State.AutoSoiEntrySec = -1.0;
		State.AutoManualRetrySec = -1.0;

		FCosmBodyInfo TargetInfo;
		const FCosmBodyHandle TargetHandle = Plan.bTargetIsCenter
			? Plan.CenterBody : Plan.TargetBody;
		if (!Orbit->GetBodyInfo(TargetHandle, TargetInfo))
		{
			UE_LOG(LogTemp, Warning,
				TEXT("CosmAuto: target body missing handle=%d"), TargetHandle.Handle);
			ShowMessage(TEXT("AUTO TRANSFER: target body missing"), FColor::Orange);
			DisableAutoTransfer();
			return false;
		}

		// The departure node is reached by the normal warp-to-node path. The
		// plan window is kept as built; no time jump or state write is performed
		// here.
		const double Now = Time->GetUniverseTime();

		if (Plan.bLocalMoonTransfer)
		{
			if (State.bWarpToTargetActive)
			{
				State.bWarpToTargetActive = false;
			}
			State.ActiveManeuverNode = FCosmManeuverNode();
			FCosmBodyInfo LocalCenter;
			double DesignedPeM = 0.0;
			bool bLocalNodeReady = false;
			if (Orbit->GetBodyInfo(Plan.CenterBody, LocalCenter))
			{
				FString LambertMsg;
				double LocalDepSec = Plan.DepartureTimeSec;
				double LocalArrSec = Plan.ArrivalTimeSec;
				double LambertDvMps = 0.0;
				double LambertCaptureMps = 0.0;
				const bool bFlySelectedWindow = bUseSelectedPlan && State.bAutoUseSelectedCandidate;
				const bool bLambertReady = bFlySelectedWindow
					? DesignLocalLambertNodeAtWindow(
						LocalCenter, TargetInfo,
						LocalDepSec, LocalArrSec, DesignedPeM,
						LambertDvMps, LambertCaptureMps, State.bAutoSelectedLongWay, LambertMsg)
					: DesignLocalLambertNode(
						LocalCenter, TargetInfo,
						LocalDepSec, LocalArrSec, DesignedPeM,
						LambertDvMps, LambertCaptureMps, LambertMsg);
				// Both solvers describe the same trip; report them on the same cost
				// line so the choice between them can be made from data instead of
				// whichever one happens to run last.
				UE_LOG(LogTemp, Display,
					TEXT("CosmAuto: transfer candidates planner(dv=%.0f cap=%.0f dep=+%.0f) lambert(dv=%.0f cap=%.0f dep=+%.0f ok=%d) avail=%.0f"),
					Plan.DepartureDeltaVMps, Plan.CaptureDeltaVMps, Plan.DepartureTimeSec - Now,
					LambertDvMps, LambertCaptureMps, LocalDepSec - Now, bLambertReady ? 1 : 0,
					AvailableDeltaVMps(*Vessel));
				// The trip gate at leg start can only see the planner numbers, which for
				// a local moon leg are not the ones actually flown: the Lambert design
				// overrides them below. Decide here, where both costs exist, and only
				// fly a solution the ship can pay for.
				const double AvailableNowMps = AvailableDeltaVMps(*Vessel);
				const double PlannerCostMps = Plan.DepartureDeltaVMps + Plan.CaptureDeltaVMps;
				const double LambertCostMps = LambertDvMps + LambertCaptureMps;
				// Same 3 percent reserve as the trip gate: a window inside a few metres per
				// second of the margin must not read as unreachable.
				const bool bPlannerFits = AvailableNowMps <= 0.0 || PlannerCostMps <= AvailableNowMps * 0.97;
				const bool bLambertFits = bLambertReady
					&& (AvailableNowMps <= 0.0 || LambertCostMps <= AvailableNowMps * 0.97);
				UE_LOG(LogTemp, Display,
					TEXT("CosmAutoDiag: local trip budget planner=%.0f(%d) lambert=%.0f(%d) available=%.0f"),
					PlannerCostMps, bPlannerFits ? 1 : 0, LambertCostMps, bLambertFits ? 1 : 0,
					AvailableNowMps);
				if (bFlySelectedWindow && !bLambertReady)
				{
					State.AutoTransferStatus = FString::Printf(
						TEXT("Selected window can no longer be flown: %s"), *LambertMsg);
					UE_LOG(LogTemp, Warning, TEXT("CosmAuto: %s"), *State.AutoTransferStatus);
					ShowMessage(State.AutoTransferStatus, FColor::Orange);
					DisableAutoTransfer();
					return false;
				}
				if (!bPlannerFits && !bLambertFits)
				{
					State.AutoTransferStatus = FString::Printf(
						TEXT("Window needs %.0f m/s, ship has %.0f - waiting for a cheaper one"),
						FMath::Min(PlannerCostMps, LambertCostMps), AvailableNowMps);
					UE_LOG(LogTemp, Warning, TEXT("CosmAuto: %s"), *State.AutoTransferStatus);
					ShowMessage(State.AutoTransferStatus, FColor::Orange);
					DisableAutoTransfer();
					return false;
				}
				if (bLambertFits)
				{
					bLocalNodeReady = true;
					Plan.DepartureTimeSec = LocalDepSec;
					Plan.ArrivalTimeSec = LocalArrSec;
					Plan.TransferDurationSec = LocalArrSec - LocalDepSec;
					Plan.TimeToWindowSec = FMath::Max(0.0, LocalDepSec - Now);
					Plan.DepartureDeltaVMps = LambertDvMps;
					Plan.CaptureDeltaVMps = LambertCaptureMps;
					Plan.DeltaVMps = LambertDvMps + LambertCaptureMps;
					State.ActiveTransferPlan = Plan;
					UE_LOG(LogTemp, Display,
						TEXT("CosmAuto: %s"), *LambertMsg);
				}
			}
			if (!bLocalNodeReady)
			{
				if (!RebuildManeuverNode(Plan.DepartureTimeSec))
				{
					UE_LOG(LogTemp, Warning,
						TEXT("CosmAuto: local node rebuild failed dep=%.0f now=%.0f"),
						Plan.DepartureTimeSec, Time->GetUniverseTime());
					ShowMessage(
						TEXT("AUTO TRANSFER: could not place the local departure node"),
						FColor::Orange);
					DisableAutoTransfer();
					return false;
				}
				if (State.ActiveManeuverNode.ParentBody != Plan.CenterBody)
				{
					UE_LOG(LogTemp, Warning,
						TEXT("CosmAuto: local node frame mismatch nodeParent=%d center=%d"),
						State.ActiveManeuverNode.ParentBody.Handle, Plan.CenterBody.Handle);
					ShowMessage(
						TEXT("AUTO TRANSFER: departure node is in the wrong SOI - aborting"),
						FColor::Orange);
					DisableAutoTransfer();
					return false;
				}
				const double TargetPeM = FMath::Max(
					CosmTransferPlanner::ParkingRadiusForBody(TargetInfo),
					TargetInfo.SurfaceRadiusM + 220000.0);
				if (!DesignLunarDepartureNode(
					Plan, TargetInfo, TargetPeM, DesignedPeM))
				{
					UE_LOG(LogTemp, Warning,
						TEXT("CosmAuto: departure targeter failed target=%s targetPe=%.0f basePe=%.0f dep=%.0f"),
						*TargetInfo.Name.ToString(), TargetPeM,
						Plan.TargetRadiusM, Plan.DepartureTimeSec);
					ShowMessage(
						FString::Printf(
							TEXT("AUTO TRANSFER: no departure node to %s"),
							*TargetInfo.Name.ToString()),
						FColor::Orange);
					DisableAutoTransfer();
					return false;
				}
			}
			{
				FCosmBodyInfo CenterInfo;
				const FOrbitalElements& Result = State.ActiveManeuverNode.ResultElements;
				const double ResultApM = Result.SemiMajorAxisM
					* (1.0 + Result.Eccentricity);
				if (!State.ActiveManeuverNode.bResultBound
					|| Result.SemiMajorAxisM <= 0.0
					|| Result.Eccentricity >= 1.0
					|| (Orbit->GetBodyInfo(Plan.CenterBody, CenterInfo)
						&& ResultApM > CenterInfo.SOIRadiusM * 0.85))
				{
					UE_LOG(LogTemp, Warning,
						TEXT("CosmAuto: departure would leave SOI resultAp=%.0f soi=%.0f dV=%.0f"),
						ResultApM,
						CenterInfo.SOIRadiusM,
						State.ActiveManeuverNode.DeltaVMps.Size());
					ShowMessage(
						TEXT("AUTO TRANSFER: departure would leave the origin SOI - replanning needed"),
						FColor::Orange);
					DisableAutoTransfer();
					return false;
				}
			}
			double BurnSec = 0.0;
			double LeadSec = 0.0;
			if (!Control.GetNodeBurnTiming(*Vessel, State.ActiveManeuverNode, BurnSec, LeadSec))
			{
				UE_LOG(LogTemp, Warning,
					TEXT("CosmAuto: no burn timing throttle=%.2f rails=%d dV=%.0f"),
					Vessel->GetThrottle(), Vessel->IsOnRails() ? 1 : 0,
					State.ActiveManeuverNode.DeltaVMps.Size());
				ShowMessage(
					TEXT("AUTO TRANSFER: no active engine for departure"),
					FColor::Orange);
				DisableAutoTransfer();
				return false;
			}
			State.bAutoLegIsEscape = false;
			State.bAutoCenterNodeDone = true; // local leg has no post-escape node
			State.AutoTransferPhase = 1;
			State.AutoTransferPhaseStartSec = Time->GetUniverseTime();
			State.AutoTransferStatus = FString::Printf(
				TEXT("DEPARTURE node dV %.0f m/s  Pe %.0f km"),
				State.ActiveManeuverNode.DeltaVMps.Size(),
				(DesignedPeM - TargetInfo.SurfaceRadiusM) / 1000.0);
			UE_LOG(LogTemp, Display,
				TEXT("CosmAuto: local leg %d/%d target=%s node dV=%.0f Pe=%.0f km"),
				State.ActiveRouteStep + 1, State.ActiveRoute.Num(),
				*TargetInfo.Name.ToString(),
				State.ActiveManeuverNode.DeltaVMps.Size(),
				(DesignedPeM - TargetInfo.SurfaceRadiusM) / 1000.0);
			ShowMessage(
				FString::Printf(
					TEXT("AUTO DEPARTURE: %s  node dV %.0f m/s  Pe %.0f km"),
					*TargetInfo.Name.ToString(),
					State.ActiveManeuverNode.DeltaVMps.Size(),
					(DesignedPeM - TargetInfo.SurfaceRadiusM) / 1000.0),
				FColor(120, 235, 180));
			ExecuteAutoNode();
			return true;
		}

		FString EscapeMessage;
		if (!CreateEscapeNode(Plan, EscapeMessage))
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmAuto: escape node failed: %s"), *EscapeMessage);
			ShowMessage(EscapeMessage, FColor::Orange);
			DisableAutoTransfer();
			return false;
		}
		State.bAutoLegIsEscape = true;
		// The escape burn puts the vessel in the centre SOI. For a sibling
		// transfer the centre branch will build a second, star-centred node from
		// the actual post-escape state; this corrects the heliocentric phasing
		// instead of relying on the escape conic alone. Parent returns use the
		// same branch for the centre capture node.
		State.bAutoCenterNodeDone = false;
		State.AutoTransferPhase = 1;
		State.AutoTransferPhaseStartSec = Time->GetUniverseTime();
		State.AutoTransferStatus = EscapeMessage;
		UE_LOG(LogTemp, Display,
			TEXT("CosmAuto: escape leg %d/%d origin=%s target=%s"),
			State.ActiveRouteStep + 1, State.ActiveRoute.Num(),
			*Plan.OriginName, *Plan.TargetName);
		ShowMessage(EscapeMessage, FColor(120, 235, 180));
		ExecuteAutoNode();
		return true;
	}

	bool FCosmAutomaticTransfer::CreateEscapeNode(
		const FCosmTransferPlan& Plan,
		FString& OutMessage)
	{
		COSM_ARCH_SCOPE_CAT(TEXT("CreateEscapeNode"), TEXT("AutoTransfer"));
		FCosmBodyInfo Center;
		FCosmBodyInfo Origin;
		if (false
			|| !Orbit->GetBodyInfo(Plan.CenterBody, Center)
			|| !Orbit->GetBodyInfo(Plan.OriginBody, Origin))
		{
			OutMessage = TEXT("AUTO ESCAPE: frame bodies unavailable");
			return false;
		}

		const double Now = Time->GetUniverseTime();

		// Excess velocity relative to the origin body, in the centre frame. This
		// is the direction the escape asymptote should have. It is computed before
		// choosing the parking-orbit phase so we can burn where the local prograde
		// tangent actually matches it.
		FVector OriginRelVel = Origin.UniVelMps - Center.UniVelMps;
		FVector VInf = Plan.DepartureRelVelMps - OriginRelVel;	if (VInf.IsNearlyZero())
		{
			VInf = Plan.PlaneQ;
		}
		FVector VInfDir = VInf.GetSafeNormal();
		if (VInfDir.IsNearlyZero())
		{
			OutMessage = TEXT("AUTO ESCAPE: transfer direction unavailable");
			return false;
		}

		FOrbitalElements Parking;
		FCosmBodyHandle ParkingParent;
		if (!Vessel->GetOrbitElements(Parking, ParkingParent)
			|| Parking.SemiMajorAxisM <= 0.0
			|| Parking.Eccentricity >= 1.0)
		{
			OutMessage = TEXT("AUTO ESCAPE: no stable parking orbit");
			return false;
		}
		const double ParkingPeriod = 2.0 * UE_DOUBLE_PI * FMath::Sqrt(
			Parking.SemiMajorAxisM * Parking.SemiMajorAxisM
			* Parking.SemiMajorAxisM / Origin.GM);
		// Use the plan's exact departure window. Shifting the burn to the nearest
		// parking-orbit tangent alignment changed the heliocentric phase and made
		// the target miss by tens of thousands of kilometres. The node vector
		// below can point anywhere in the parking frame, so the correct phase is
		// more important than a locally prograde burn.
		double BestTime = FMath::Max(Plan.DepartureTimeSec, Now + 60.0);
		double BestDot = -2.0;
		{
			CosmKepler::FOrbitalState ParkingState;
			if (CosmKepler::SolveState(Parking, Origin.GM, BestTime, ParkingState))
			{
				BestDot = FVector::DotProduct(
					ParkingState.VelMps.GetSafeNormal(), VInfDir);
			}
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmAuto: escape phase dot=%.3f period=%.0f s (window kept)"),
			BestDot, ParkingPeriod);

		State.ActiveManeuverNode = FCosmManeuverNode();
		if (!RebuildManeuverNode(BestTime))
		{
			OutMessage = TEXT("AUTO ESCAPE: node needs a stable parking orbit");
			return false;
		}
		if (State.ActiveManeuverNode.ParentBody != Plan.OriginBody)
		{
			OutMessage = TEXT("AUTO ESCAPE: node frame mismatch - aborting");
			return false;
		}

		// Re-evaluate the origin body at the actual burn time. Using its velocity
		// 120 s before the window made the window search report dot=0.99 while the
		// final node was built against a different tangent (dot=0.70).
		{
			FOrbitalElements OriginElements;
			CosmKepler::FOrbitalState OriginState;
			if (Orbit->GetBodyElements(Plan.OriginBody, OriginElements)
				&& CosmKepler::SolveState(
					OriginElements, Center.GM, BestTime, OriginState))
			{
				OriginRelVel = OriginState.VelMps;
				VInf = Plan.DepartureRelVelMps - OriginRelVel;
				if (!VInf.IsNearlyZero())
				{
					VInfDir = VInf.GetSafeNormal();
				}
			}
		}

		const double R = FMath::Max(
			State.ActiveManeuverNode.BasePosRelM.Size(), 1.0);
		const double VHyp = FMath::Sqrt(
			VInf.SizeSquared() + 2.0 * Origin.GM / R);
		// Parent returns are targeted at the actual sphere boundary. Subtracting
		// the moon's velocity gives the planned injection, not the asymptote.
		FVector VDesired = Plan.bTargetIsCenter ? VInf : VInfDir * VHyp;
		if (!Plan.bTargetIsCenter && Plan.bOptimizedWindow && !CosmEncounterWindow::EscapeVelocity(
			{State.ActiveManeuverNode.BasePosRelM, State.ActiveManeuverNode.BaseVelRelM}, Origin.GM, VInf,
			Origin.SurfaceRadiusM + Origin.AtmosphereTopM + 5000.0, VDesired))
		{
			OutMessage = TEXT("Departure orbit changed; refresh the transfer window");
			return false;
		}
		// A purely radial desired velocity has zero angular momentum and cannot
		// be represented by the conic rails; add a tiny tangential component.
		if (FVector::CrossProduct(
			State.ActiveManeuverNode.BasePosRelM, VDesired).SizeSquared() < 1.0)
		{
			VDesired += State.ActiveManeuverNode.Prograde * 1.0;
		}
		const FVector Dv = VDesired - State.ActiveManeuverNode.BaseVelRelM;
		State.ActiveManeuverNode.ProgradeMps =
			FVector::DotProduct(Dv, State.ActiveManeuverNode.Prograde);
		State.ActiveManeuverNode.NormalMps =
			FVector::DotProduct(Dv, State.ActiveManeuverNode.Normal);
		State.ActiveManeuverNode.RadialMps =
			FVector::DotProduct(Dv, State.ActiveManeuverNode.Radial);
		if (!RebuildManeuverNode(BestTime))
		{
			OutMessage = TEXT("AUTO ESCAPE: escape node is not representable");
			return false;
		}
		if (!(State.ActiveManeuverNode.ResultElements.SemiMajorAxisM < 0.0
			&& State.ActiveManeuverNode.ResultElements.Eccentricity > 1.0))
		{
			OutMessage = TEXT("AUTO ESCAPE: escape node did not produce a hyperbola");
			return false;
		}

		// The plan's VInf direction can have a radial component that lowers the
		// hyperbolic periapsis into the atmosphere. If so, fall back to a purely
		// tangential prograde escape; the centre-frame node after SOI exit will
		// establish the actual heliocentric transfer. This is the difference
		// between a clean escape and the "auto transfer re-enters Foundry-1"
		// failure.
		{
			const double ResA = State.ActiveManeuverNode.ResultElements.SemiMajorAxisM;
			const double ResE = State.ActiveManeuverNode.ResultElements.Eccentricity;
			const double ResPeM = ResA * (1.0 - ResE);
			const double SafePeM = Origin.SurfaceRadiusM
				+ Origin.AtmosphereTopM + 5000.0;
			if (ResPeM < SafePeM)
			{
				const double EscapeR = FMath::Max(
					State.ActiveManeuverNode.BasePosRelM.Size(), 1.0);
				const double VNow = State.ActiveManeuverNode.BaseVelRelM.Size();
				const double VEsc = FMath::Sqrt(2.0 * Origin.GM / EscapeR);
				const double Mag = FMath::Max(
					Plan.DepartureDeltaVMps, VEsc - VNow + 250.0);
				const FVector TangentialDv =
					State.ActiveManeuverNode.Prograde * Mag;
				State.ActiveManeuverNode.ProgradeMps = FVector::DotProduct(
					TangentialDv, State.ActiveManeuverNode.Prograde);
				State.ActiveManeuverNode.NormalMps = 0.0;
				State.ActiveManeuverNode.RadialMps = 0.0;
				if (!RebuildManeuverNode(BestTime))
				{
					OutMessage = TEXT("AUTO ESCAPE: tangential escape not representable");
					return false;
				}
				const double FixedA = State.ActiveManeuverNode.ResultElements.SemiMajorAxisM;
				const double FixedE = State.ActiveManeuverNode.ResultElements.Eccentricity;
				const double FixedPeM = FixedA * (1.0 - FixedE);
				if (!(FixedA < 0.0 && FixedE > 1.0)
					|| FixedPeM < SafePeM)
				{
					OutMessage = TEXT("AUTO ESCAPE: tangential escape still unsafe");
					return false;
				}
				UE_LOG(LogTemp, Display,
					TEXT("CosmAuto: tangential escape M=%.0f Pe=%.0f km"),
					Mag, FixedPeM / 1000.0);
			}
		}

		double BurnSec = 0.0;
		double LeadSec = 0.0;
		if (!Control.GetNodeBurnTiming(*Vessel, State.ActiveManeuverNode, BurnSec, LeadSec))
		{
			OutMessage = TEXT("AUTO ESCAPE: no active engine");
			return false;
		}
		OutMessage = FString::Printf(
			TEXT("AUTO ESCAPE: %s -> %s  dV %.0f m/s"),
			*Origin.Name.ToString(), *Center.Name.ToString(),
			State.ActiveManeuverNode.DeltaVMps.Size());
		UE_LOG(LogTemp, Display,
			TEXT("CosmAuto: escape node origin=%s center=%s dV=%.0f burn=%.1f vinf=%.0f dotProg=%.3f dotOrigin=%.3f"),
			*Origin.Name.ToString(), *Center.Name.ToString(),
			State.ActiveManeuverNode.DeltaVMps.Size(), BurnSec,
			VInf.Size(), FVector::DotProduct(VInfDir, State.ActiveManeuverNode.Prograde),
			FVector::DotProduct(
				State.ActiveManeuverNode.Prograde, OriginRelVel.GetSafeNormal()));
		return true;
	}

	bool FCosmAutomaticTransfer::BuildAndStartAutoRoute()
	{
		if (!State.bAutoTransferActive || !State.AutoTransferTarget.IsValid())
		{
			return false;
		}
		TArray<FCosmTransferRouteStep> Route;
		if (!BuildTransferRoute(State.AutoTransferTarget, Route) || Route.IsEmpty())
		{
			ShowMessage(
				TEXT("AUTO TRANSFER: no route from the current orbit"),
				FColor::Orange);
			DisableAutoTransfer();
			return false;
		}
		State.ActiveRoute = Route;
		State.ActiveRouteStep = 0;
		State.bRouteLegEnroute = false;
		State.bRouteEscapeHold = false;
		State.AutoTransferPhase = 4;
		State.AutoTransferPhaseStartSec = 0.0;
		State.AutoTransferStatus = TEXT("PLANNING");
		return StartAutoLeg();
	}

	bool FCosmAutomaticTransfer::StartAutoCircularize()
	{
		COSM_ARCH_SCOPE_CAT(TEXT("StartAutoCircularize"), TEXT("AutoTransfer"));
		if (!Vessel->IsOnRails())
		{
			Vessel->ToggleManual();
		}
		const FCosmBodyHandle Soi =
			Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
		FCosmBodyInfo SoiInfo;
		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		if (!Orbit->GetBodyInfo(Soi, SoiInfo)
			|| !Vessel->GetOrbitElements(Elements, Parent)
			|| Parent != Soi
			|| Elements.SemiMajorAxisM <= 0.0
			|| Elements.Eccentricity >= 1.0)
		{
			ShowMessage(
				TEXT("AUTO TRANSFER: circularization needs a bound orbit"),
				FColor::Orange);
			return false;
		}
		const double PeR = Elements.SemiMajorAxisM
			* (1.0 - Elements.Eccentricity);
		const double ApR = Elements.SemiMajorAxisM
			* (1.0 + Elements.Eccentricity);
		const double SafePeR = SoiInfo.SurfaceRadiusM
			+ SoiInfo.AtmosphereTopM + 5000.0;
		const bool bApoapsis = PeR < SafePeR;
		const double Now = Time->GetUniverseTime();
		const double ToApsis = CosmTransferPlanner::TimeToApsisFromElements(
			Elements, SoiInfo.GM, Now, bApoapsis);
		const double NodeTime = Now + FMath::Max(ToApsis, 20.0);

		CosmKepler::FOrbitalState ApsisState;
		if (!CosmKepler::SolveState(
			Elements, SoiInfo.GM, NodeTime, ApsisState))
		{
			return false;
		}
		const double R = ApsisState.PosM.Size();
		if (R < SoiInfo.SurfaceRadiusM + 5000.0)
		{
			return false;
		}
		const FVector Normal = FVector::CrossProduct(
			ApsisState.PosM, ApsisState.VelMps).GetSafeNormal();
		if (Normal.IsNearlyZero())
		{
			return false;
		}
		FVector Prograde = FVector::CrossProduct(
			Normal, ApsisState.PosM.GetSafeNormal()).GetSafeNormal();
		if (FVector::DotProduct(Prograde, ApsisState.VelMps) < 0.0)
		{
			Prograde = -Prograde;
		}
		const double VCirc = FMath::Sqrt(SoiInfo.GM / R);
		const FVector Dv = Prograde * VCirc - ApsisState.VelMps;
		if (Dv.Size() < 0.5)
		{
			// Already circular: nothing to burn. Rebuilding the route from here used to
			// stop the transfer outright ("no route from the current orbit", because the
			// craft is already at the destination), so finish the leg instead.
			AdvanceAutoLeg();
			return true;
		}

		State.ActiveManeuverNode = FCosmManeuverNode();
		State.bNodeBaseOverride = false;
		if (!RebuildManeuverNode(NodeTime))
		{
			return false;
		}
		State.ActiveManeuverNode.ProgradeMps =
			FVector::DotProduct(Dv, State.ActiveManeuverNode.Prograde);
		State.ActiveManeuverNode.NormalMps =
			FVector::DotProduct(Dv, State.ActiveManeuverNode.Normal);
		State.ActiveManeuverNode.RadialMps =
			FVector::DotProduct(Dv, State.ActiveManeuverNode.Radial);
		if (!RebuildManeuverNode(NodeTime))
		{
			return false;
		}
		State.AutoTransferPhase = 5;
		State.AutoTransferPhaseStartSec = Now;
		State.AutoTransferStatus = FString::Printf(
			TEXT("CIRCULARIZE %s dV %.0f m/s at %.0f km"),
			bApoapsis ? TEXT("Ap") : TEXT("Pe"),
			Dv.Size(), (R - SoiInfo.SurfaceRadiusM) / 1000.0);
		COSM_ARCH_EVENT(TEXT("AutoTransfer/Circularize"), TEXT("AutoTransfer"));
		ShowMessage(
			FString::Printf(
				TEXT("AUTO ECC FIX: circularize at %s  %.0f km  dV %.0f m/s"),
				bApoapsis ? TEXT("apoapsis") : TEXT("periapsis"),
				(R - SoiInfo.SurfaceRadiusM) / 1000.0, Dv.Size()),
			FColor(120, 235, 180));
		UE_LOG(LogTemp, Display,
			TEXT("CosmAuto: circularize %s r=%.0f dV=%.0f e=%.3f"),
			bApoapsis ? TEXT("Ap") : TEXT("Pe"), R, Dv.Size(),
			Elements.Eccentricity);
		ExecuteAutoNode();
		return true;
	}

	bool FCosmAutomaticTransfer::StartAutoMidCourse()
	{
		COSM_ARCH_SCOPE_CAT(TEXT("StartAutoMidCourse"), TEXT("AutoTransfer"));
		if (!State.ActiveTransferPlan.bValid
			|| !State.ActiveTransferPlan.bLocalMoonTransfer)
		{
			return false;
		}
		FCosmBodyInfo TargetInfo;
		if (false
			|| !Orbit->GetBodyInfo(
				State.ActiveTransferPlan.TargetBody, TargetInfo))
		{
			return false;
		}
		const double Now = Time->GetUniverseTime();
		const double Remaining = State.ActiveTransferPlan.ArrivalTimeSec - Now;
		if (Remaining < 180.0)
		{
			return false;
		}
		const double NodeTime = Now + FMath::Min(
			FMath::Max(Remaining * 0.15, 120.0), 900.0);
		FOrbitalElements Base;
		FCosmBodyHandle Parent;
		if (!Vessel->GetOrbitElements(Base, Parent)
			|| Parent != State.ActiveTransferPlan.CenterBody)
		{
			return false;
		}
		CosmKepler::FOrbitalState BaseState;
		if (!CosmKepler::SolveState(
			Base, State.ActiveTransferPlan.CenterGM, NodeTime, BaseState))
		{
			return false;
		}

		FCosmTransferPlan Synthetic = State.ActiveTransferPlan;
		Synthetic.DepartureTimeSec = NodeTime;
		Synthetic.ArrivalTimeSec = State.ActiveTransferPlan.ArrivalTimeSec;
		Synthetic.TransferDurationSec = FMath::Max(
			State.ActiveTransferPlan.ArrivalTimeSec - NodeTime, 60.0);
		Synthetic.DepartureRelM = BaseState.PosM;
		Synthetic.DepartureRelVelMps = BaseState.VelMps;

		State.ActiveManeuverNode = FCosmManeuverNode();
		State.bNodeBaseOverride = false;
		if (!RebuildManeuverNode(NodeTime))
		{
			return false;
		}
		if (State.ActiveManeuverNode.ParentBody != Synthetic.CenterBody)
		{
			return false;
		}
		const double TargetPeM = FMath::Max(
			CosmTransferPlanner::ParkingRadiusForBody(TargetInfo),
			TargetInfo.SurfaceRadiusM + 220000.0);
		double PeM = 0.0;
		if (!DesignLunarDepartureNode(
			Synthetic, TargetInfo, TargetPeM, PeM))
		{
			return false;
		}
		const double Dv = State.ActiveManeuverNode.DeltaVMps.Size();
		if (Dv > 1200.0)
		{
			// A large correction is not a mid-course burn; leave the main leg to
			// the normal coast instead of burning a second transfer.
			State.ActiveManeuverNode = FCosmManeuverNode();
			return false;
		}
		double BurnSec = 0.0;
		double LeadSec = 0.0;
		if (!Control.GetNodeBurnTiming(*Vessel, State.ActiveManeuverNode, BurnSec, LeadSec))
		{
			State.ActiveManeuverNode = FCosmManeuverNode();
			return false;
		}
		State.AutoTransferPhase = 6;
		State.AutoTransferPhaseStartSec = Now;
		State.AutoTransferStatus = FString::Printf(
			TEXT("MID-COURSE dV %.0f m/s -> Pe %.0f km"),
			Dv, (PeM - TargetInfo.SurfaceRadiusM) / 1000.0);
		COSM_ARCH_EVENT(TEXT("AutoTransfer/MidCourse"), TEXT("AutoTransfer"));
		ShowMessage(
			FString::Printf(
				TEXT("AUTO MCC: dV %.0f m/s  target Pe %.0f km"),
				Dv, (PeM - TargetInfo.SurfaceRadiusM) / 1000.0),
			FColor(120, 235, 180));
		UE_LOG(LogTemp, Display,
			TEXT("CosmAuto: mid-course node dV=%.0f targetPe=%.0f km T+%.0f"),
			Dv, (PeM - TargetInfo.SurfaceRadiusM) / 1000.0, NodeTime - Now);
		ExecuteAutoNode();
		return true;
	}

	void FCosmAutomaticTransfer::AdvanceAutoLeg()
	{
		COSM_ARCH_SCOPE_CAT(TEXT("AdvanceAutoLeg"), TEXT("AutoTransfer"));
		// The last record of what the leg actually achieved: the final orbit of the
		// leg is what the arrival assertions see, so log it before moving on.
		{
			FOrbitalElements LegElements;
			FCosmBodyHandle LegParent;
			FCosmBodyInfo LegSoi;
			if (Vessel->GetOrbitElements(LegElements, LegParent)
				&& Orbit->GetBodyInfo(LegParent, LegSoi)
				&& LegElements.SemiMajorAxisM > 0.0 && LegElements.Eccentricity < 1.0)
			{
				UE_LOG(LogTemp, Display,
					TEXT("CosmAutoDiag: leg done step=%d/%d soi=%s pe=%.1f km ap=%.1f km e=%.3f soiRadius=%.0f km"),
					State.ActiveRouteStep + 1, State.ActiveRoute.Num(), *LegSoi.Name.ToString(),
					(LegElements.SemiMajorAxisM * (1.0 - LegElements.Eccentricity) - LegSoi.SurfaceRadiusM) / 1000.0,
					(LegElements.SemiMajorAxisM * (1.0 + LegElements.Eccentricity) - LegSoi.SurfaceRadiusM) / 1000.0,
					LegElements.Eccentricity, LegSoi.SOIRadiusM / 1000.0);
			}
		}
		++State.ActiveRouteStep;
		State.bAutoCenterNodeDone = false;
		State.AutoDiagLastSoi = 0;
		State.bAutoCaptureNodeCreated = false;
		State.AutoCaptureRaiseCount = 0;
		State.AutoMccAttempts = 0;
		State.bAutoCircularizeForArrival = false;
		State.AutoSoiEntrySec = -1.0;
		State.AutoManualRetrySec = -1.0;
		if (!State.ActiveRoute.IsValidIndex(State.ActiveRouteStep))
		{
			FCosmBodyInfo TargetInfo;
			FString TargetName = TEXT("?");
			if (Orbit->GetBodyInfo(State.AutoTransferTarget, TargetInfo))
			{
				TargetName = TargetInfo.Name.ToString();
			}
			if (State.TaskMachine.CanTransitionTo(ECosmFlightTaskState::Completed))
			{
				FString TaskError;
				State.TaskMachine.TransitionTo(ECosmFlightTaskState::Completed, Time->GetUniverseTime(),
					TEXT("route completed"), TEXT("auto"), FString::Printf(TEXT("auto transfer owns=%d"), State.OwnsFlightControls() ? 1 : 0),
					FString(), FString(), &TaskError);
			}
			if (State.bHasExecutionReport && State.ExecutionReport.TaskId.StartsWith(TEXT("auto-transfer")))
			{
				const double DoneEpoch = Time->GetUniverseTime();
				FCosmExecutionReport& Report = State.ExecutionReport;
				Report.ExecutionState = ECosmFlightTaskState::Completed;
				Report.CurrentStep = State.ActiveRouteStep;
				Report.UpdatedEpochSec = DoneEpoch;
				Report.ConstraintStatus = TEXT("arrival complete");
				FOrbitalElements FinalElements;
				FCosmBodyHandle FinalParent;
				FCosmBodyInfo TargetBodyInfo;
				if (Vessel->GetOrbitElements(FinalElements, FinalParent) && FinalElements.SemiMajorAxisM > 0.0
					&& FinalElements.Eccentricity >= 0.0 && FinalElements.Eccentricity < 1.0
					&& Orbit->GetBodyInfo(State.AutoTransferTarget, TargetBodyInfo))
				{
					const double ActualPe = FinalElements.SemiMajorAxisM * (1.0 - FinalElements.Eccentricity) - TargetBodyInfo.SurfaceRadiusM;
					const double ActualAp = FinalElements.SemiMajorAxisM * (1.0 + FinalElements.Eccentricity) - TargetBodyInfo.SurfaceRadiusM;
					const double ActualE = FinalElements.Eccentricity;
					if (State.AutoSelectedPlannedArrivalPeM > 0.0)
					{
						auto SetDeviation = [&Report, DoneEpoch](const TCHAR* Id, double Planned, double Actual, const TCHAR* Unit)
						{
							for (FCosmExecutionDeviation& Deviation : Report.Deviations)
							{
								if (Deviation.Id == Id)
								{
									Deviation.Planned = Planned;
									Deviation.Actual = Actual;
									Deviation.EpochSec = DoneEpoch;
									return;
								}
							}
							FCosmExecutionDeviation Deviation;
							Deviation.Id = Id;
							Deviation.Planned = Planned;
							Deviation.Actual = Actual;
							Deviation.Unit = Unit;
							Deviation.EpochSec = DoneEpoch;
							Report.Deviations.Add(MoveTemp(Deviation));
						};
						SetDeviation(TEXT("arrival_pe_alt_m"), State.AutoSelectedPlannedArrivalPeM, ActualPe, TEXT("m"));
						SetDeviation(TEXT("arrival_ap_alt_m"), State.AutoSelectedPlannedArrivalApM, ActualAp, TEXT("m"));
						SetDeviation(TEXT("arrival_ecc"), State.AutoSelectedPlannedArrivalE, ActualE, TEXT("ratio"));
					}
					FCosmExecutionEvent Event;
					Event.EpochSec = DoneEpoch;
					Event.Kind = TEXT("COMPLETE");
					Event.Text = FString::Printf(TEXT("arrived at %s: Pe %.1f km Ap %.1f km e %.4f"),
						*TargetName, ActualPe / 1000.0, ActualAp / 1000.0, ActualE);
					Event.bWarning = false;
					Report.EventLog.Add(MoveTemp(Event));
				}
			}
			State.bAutoTransferActive = false;
			State.AutoTransferPhase = 0;
			State.bAutoUseSelectedCandidate = false;
			State.AutoSelectedCandidateKey.Reset();
			State.AutoSelectedFirstLegPlan = FCosmTransferPlan();
			State.bAutoSelectedLongWay = false;
			State.AutoSelectedCaptureMode = 0;
			State.AutoSelectedPlannedArrivalPeM = 0.0;
			State.AutoSelectedPlannedArrivalApM = 0.0;
			State.AutoSelectedPlannedArrivalE = 0.0;
			State.BumpStateVersion();
			if (State.bHasExecutionReport)
			{
				State.ExecutionReport.ActualStateVersion = State.StateVersion;
			}
			RequestWarp(0);
			COSM_ARCH_EVENT(TEXT("AutoTransfer/Complete"), TEXT("AutoTransfer"));
			State.AutoTransferStatus = FString::Printf(
				TEXT("COMPLETE at %s"), *TargetName);
			ShowMessage(
				FString::Printf(
					TEXT("AUTO TRANSFER COMPLETE: %s"), *TargetName),
				FColor(120, 235, 180));
			UE_LOG(LogTemp, Display,
				TEXT("CosmAuto: complete target=%s"), *TargetName);
			return;
		}
		State.BumpStateVersion();
		if (State.bHasExecutionReport && State.ExecutionReport.TaskId.StartsWith(TEXT("auto-transfer")))
		{
			State.ExecutionReport.CurrentStep = State.ActiveRouteStep;
			State.ExecutionReport.UpdatedEpochSec = Time->GetUniverseTime();
			if (State.ExecutionReport.EventLog.Num() < 32)
			{
				FCosmExecutionEvent Event;
				Event.EpochSec = State.ExecutionReport.UpdatedEpochSec;
				Event.Kind = TEXT("NEXT LEG");
				Event.Text = FString::Printf(TEXT("leg %d/%d started"), State.ActiveRouteStep + 1, State.ActiveRoute.Num());
				Event.bWarning = false;
				State.ExecutionReport.EventLog.Add(MoveTemp(Event));
			}
			State.ExecutionReport.ActualStateVersion = State.StateVersion;
		}
		State.AutoTransferPhase = 4;
		State.AutoTransferPhaseStartSec = 0.0; // set by UpdateAutoTransfer on next tick
		State.AutoTransferStatus = TEXT("NEXT LEG");
	}

	void FCosmAutomaticTransfer::UpdateAutoTransfer()
	{
		if (!State.bAutoTransferActive)
		{
			return;
		}
		const double Now = Time->GetUniverseTime();
		const FVector Pos = Vessel->GetUniversePosMeters();
		const FCosmBodyHandle Soi = Orbit->FindSOIBodyAtTime(Pos, Vessel->GetStateUniverseTimeSec());
		FCosmBodyInfo PlanTarget;
		if (!Orbit->GetBodyInfo(State.ActiveTransferPlan.TargetBody, PlanTarget))
		{
			PlanTarget = FCosmBodyInfo();
		}

		auto EngageCoastWarp = [&]()
		{
			if (!Vessel->IsOnRails())
			{
				// Retry rails at most every few seconds; below the atmosphere the
				// vessel cannot rail and a per-tick ToggleManual call floods the
				// HUD with "too low for rails".
				if (Now - State.AutoManualRetrySec > 2.0)
				{
					State.AutoManualRetrySec = Now;
					FCosmBodyInfo SoiInfo;
					if (Orbit->GetBodyInfo(Soi, SoiInfo) && SoiInfo.GM > 0.0)
					{
						const double AltM = FVector::Dist(Pos, SoiInfo.UniPosM)
							- SoiInfo.SurfaceRadiusM;
						if (AltM > SoiInfo.AtmosphereTopM + 12000.0)
						{
							Vessel->ToggleManual();
						}
					}
				}
				if (!Vessel->IsOnRails() && State.AutoTransferPhaseStartSec > 0.0
					&& Now - State.AutoTransferPhaseStartSec > 20.0)
				{
					DisableAutoTransfer();
					State.AutoTransferStatus = TEXT("Lost the coast orbit (manual/below rails)");
					ShowMessage(State.AutoTransferStatus, FColor::Orange);
					return;
				}
			}
			if (Vessel->IsOnRails())
			{
				// Cruise is analytic, so a long leg is a clock move rather than a
				// wait: warping millions of seconds costs minutes of wall clock even
				// at the top rate. Jump to shortly before the planned arrival and let
				// the ordinary SOI-entry and capture logic finish the leg.
				{
					// Ownership of the warp rate is granted by the player controller and
					// is not held during the transfer's own cruise; the jump is the
					// transfer doing its job, so it needs the leg to be active and not
					// mid-burn rather than warp ownership.
					const bool bCanJump = State.bAutoTransferActive
						&& !State.bNodeBurnActive && !State.bNodeBurnWaiting
						&& State.ActiveTransferPlan.bValid
						&& State.ActiveTransferPlan.ArrivalTimeSec > 0.0
						// Only an on-rails craft may be jumped over. Off rails the
						// physics step would receive the whole jump as one DeltaTime,
						// which integrates to a nonsense state - a craft flung hundreds
						// of millions of kilometres out with almost no speed.
						&& Vessel->IsOnRails();
					static double LastCoastDiagSec = -1.0e9;
					if (!bCanJump && Now - LastCoastDiagSec > 30.0)
					{
						LastCoastDiagSec = Now;
						UE_LOG(LogTemp, Display,
							TEXT("CosmAutoDiag: coast no-jump ownsWarp=%d planValid=%d arrival=%.1f now=%.1f"),
							bOwnsWarp ? 1 : 0, State.ActiveTransferPlan.bValid ? 1 : 0,
							State.ActiveTransferPlan.ArrivalTimeSec, Now);
					}
					// Jumping along an escape conic is meaningless: the craft is leaving
					// the system, not travelling to the target, and every second of the
					// jump just takes it further away. Only bound arcs may be jumped.
					bool bBoundCruise = true;
					{
						FOrbitalElements JumpElements;
						FCosmBodyHandle JumpParent;
						if (State.ActiveTransferPlan.CenterGM > 0.0
							&& Vessel->GetOrbitElements(JumpElements, JumpParent)
							&& JumpParent == State.ActiveTransferPlan.CenterBody)
						{
							bBoundCruise = JumpElements.Eccentricity < 1.0;
							if (!bBoundCruise)
							{
								static double LastEscapeLog = -1.0e9;
								if (Now - LastEscapeLog > 120.0)
								{
									LastEscapeLog = Now;
									UE_LOG(LogTemp, Warning,
										TEXT("CosmAuto: cruise conic is not bound (e=%.3f) - the departure overshot the system and the transfer cannot arrive"),
										JumpElements.Eccentricity);
									ShowMessage(TEXT("AUTO TRANSFER: departure overshot - craft is escaping"), FColor::Orange);
								}
								State.AutoTransferStatus = TEXT("ESCAPE CONIC - TRANSFER CANNOT ARRIVE");
							}
						}
					}
					{
						// Coast aim diagnostic: real conic versus the design, and the closest
						// approach over the remaining leg. Tells apart "the flown arc is
						// wrong" from "the arc is right and the SOI handoff is missed".
						static double LastAimDiagSec = -1.0e9;
						if (Now - LastAimDiagSec > 5.0)
						{
							LastAimDiagSec = Now;
							FOrbitalElements AimElements;
							FCosmBodyHandle AimParent;
							FCosmBodyInfo AimParentInfo;
							FCosmBodyInfo AimTarget;
							if (Vessel->GetOrbitElements(AimElements, AimParent)
								&& Orbit->GetBodyInfo(AimParent, AimParentInfo)
								&& Orbit->GetBodyInfo(State.ActiveTransferPlan.TargetBody, AimTarget)
								&& AimParentInfo.GM > 0.0)
							{
								const double RemainingAimSec = FMath::Max(0.0, State.ActiveTransferPlan.ArrivalTimeSec - Now);
								auto DistanceAt = [&](double SampleSec) -> double
								{
									CosmKepler::FOrbitalState ShipAt;
									FCosmBodyInfo TargetAt, ParentAt;
									if (!Orbit->GetBodyInfoAtTime(AimParent, SampleSec, ParentAt)
										|| !CosmKepler::SolveState(AimElements, AimParentInfo.GM, SampleSec, ShipAt)
										|| !Orbit->GetBodyInfoAtTime(State.ActiveTransferPlan.TargetBody, SampleSec, TargetAt))
									{
										return -1.0;
									}
									return FVector::Dist(ShipAt.PosM, TargetAt.UniPosM - ParentAt.UniPosM);
								};
								double MinDistM = TNumericLimits<double>::Max();
								constexpr int32 AimSteps = 96;
								for (int32 Step = 0; Step <= AimSteps; ++Step)
								{
									const double SampleSec = Now + 2.0 * RemainingAimSec * Step / AimSteps;
									const double DistM = DistanceAt(SampleSec);
									if (DistM >= 0.0) { MinDistM = FMath::Min(MinDistM, DistM); }
								}
								UE_LOG(LogTemp, Display,
									TEXT("CosmAutoDiag: coast aim epochDelta=%.1f s nowDist=%.0f km arrivalDist=%.0f km minDist=%.0f km soi=%.0f km parent=%s"),
									Vessel->GetStateUniverseTimeSec() - Now, DistanceAt(Now) / 1000.0,
									DistanceAt(State.ActiveTransferPlan.ArrivalTimeSec) / 1000.0,
									MinDistM / 1000.0,
									FMath::Max(AimTarget.SOIRadiusM, AimTarget.SurfaceRadiusM * 2.0) / 1000.0,
									*AimParentInfo.Name.ToString());
							}
						}
					}
					if (bCanJump && bBoundCruise)
					{
						const double ToArrivalSec = State.ActiveTransferPlan.ArrivalTimeSec - Now;
						const double MaxRate = UCosmTimeSubsystem::GetWarpRates().Num() > 0
							? UCosmTimeSubsystem::GetWarpRates().Last() : 1.0;
						if (ToArrivalSec > 600.0 && ToArrivalSec / FMath::Max(MaxRate, 1.0) > 8.0)
						{
							const double LeadSec = FMath::Clamp(ToArrivalSec * 0.02, 60.0, 3600.0);
							// Never overshoot the arrival: a jump longer than the leg
							// would put the craft past the encounter with nothing to do.
							const double JumpCeilSec = State.ActiveTransferPlan.ArrivalTimeSec - LeadSec;
							const double TargetSec = FMath::Min(JumpCeilSec, Now + FMath::Max(0.0, ToArrivalSec - LeadSec));
							// A sibling leg has one more gate before the arrival jump:
							// the vessel must first leave the origin SOI so the
							// centre-frame Lambert burn can be built from its heliocentric
							// state. Jumping straight to ArrivalTimeSec from inside the
							// origin SOI skipped that gate entirely; once the finite
							// escape burn arrives even slightly off the nominal plan the
							// jump flies through the destination SOI before any capture
							// node exists. Cap the jump just short of the SOI exit and
							// let the normal coast warp finish the boundary crossing.
							double JumpTargetSec = TargetSec;
							bool bExitCapReached = false;
							if (!State.ActiveTransferPlan.bLocalMoonTransfer
								&& !State.ActiveTransferPlan.bTargetIsCenter
								&& !State.bAutoCenterNodeDone
								&& Soi == State.ActiveTransferPlan.OriginBody)
							{
								FCosmBodyInfo OriginInfo;
								FOrbitalElements RailElements;
								FCosmBodyHandle RailParent;
								if (Orbit->GetBodyInfo(State.ActiveTransferPlan.OriginBody, OriginInfo)
									&& OriginInfo.SOIRadiusM > 0.0
									&& Vessel->GetOrbitElements(RailElements, RailParent)
									&& RailParent == OriginInfo.Handle)
								{
									const double ExitDelaySec = TimeToRadiusExitSec(
										RailElements, OriginInfo.GM, OriginInfo.SOIRadiusM, Now);
									if (ExitDelaySec >= 0.0)
									{
										bExitCapReached = true;
										JumpTargetSec = FMath::Min(JumpTargetSec,
											Now + FMath::Max(0.0, ExitDelaySec - 8.0));
									}
								}
							}
							if (JumpTargetSec - Now > 1.0)
							{
								Time->SetUniverseTime(JumpTargetSec);
								State.AutoTransferPhaseStartSec = JumpTargetSec;
								if (State.AutoSoiEntrySec >= 0.0) { State.AutoSoiEntrySec = JumpTargetSec; }
								State.AutoManualRetrySec = -1.0;
								UE_LOG(LogTemp, Display,
									TEXT("CosmAuto: jumped %.0f s to the %s (lead %.0f s, %.1f s wall at max warp)"),
									JumpTargetSec - Now,
									bExitCapReached && JumpTargetSec < TargetSec - 1.0 ? TEXT("origin SOI exit") : TEXT("arrival"),
									LeadSec, ToArrivalSec / FMath::Max(MaxRate, 1.0));
								ShowMessage(FString::Printf(TEXT("AUTO TRANSFER: jumped %.0f s"),
									JumpTargetSec - Now), FColor(120, 235, 180));
							}
						}
					}
				}
				// Deep space is defined as coasting on a heliocentric conic. The
				// requested rate may go to x100000 there; the per-frame safety cap
				// still throttles it near a body or a target SOI.
				FCosmBodyHandle RailParent;
				FOrbitalElements RailElements;
				const bool bHeliocentric =
					Vessel->GetOrbitElements(RailElements, RailParent)
					&& Orbit->GetRootBodyHandle().IsValid()
					&& RailParent == Orbit->GetRootBodyHandle();
				const int32 DesiredIndex = bHeliocentric ? 8 : 6;
				// The same ownership rule as the burn wait: an automatic leg warps
				// for its own cruise, otherwise the whole leg advances at 1x and the
				// end game (SOI entry, capture, circularise) never finishes in time.
				if ((bOwnsWarp || State.bAutoTransferActive) && Time->GetWarpRateIndex() < DesiredIndex)
				{
					RequestWarp(DesiredIndex);
					UE_LOG(LogTemp, Display,
						TEXT("CosmAuto: coast warp index=%d heliocentric=%d cap=%.0f"),
						DesiredIndex, bHeliocentric ? 1 : 0,
						Time->GetWarpRateCap());
				}
				const double EffectiveRate = Time->GetEffectiveWarpRate();
				State.AutoTransferStatus = FString::Printf(
					TEXT("COAST x%.0f"), EffectiveRate);
			}
		};

		auto BeginCapture = [&](const FCosmBodyInfo& Body) -> bool
		{
			if (State.AutoSoiEntrySec < 0.0)
			{
				State.AutoSoiEntrySec = Now;
			}
			FString Msg;
			if (!CreateLunarCaptureNode(Body, Msg))
			{
				if (Now - State.AutoSoiEntrySec < 60.0)
				{
					return false;
				}
				ShowMessage(Msg, FColor::Orange);
				UE_LOG(LogTemp, Warning,
					TEXT("CosmAuto: capture failed: %s"), *Msg);
				DisableAutoTransfer();
				return false;
			}
			RequestWarp(0);
			if (State.bWarpToTargetActive)
			{
				State.bWarpToTargetActive = false;
			}
			State.bAutoCaptureNodeCreated = true;
			State.AutoTransferPhase = 3;
			State.AutoTransferPhaseStartSec = Now;
			State.AutoTransferStatus = Msg;
			COSM_ARCH_EVENT(TEXT("AutoTransfer/Capture"), TEXT("AutoTransfer"));
			ShowMessage(Msg, FColor(120, 235, 180));
			ExecuteAutoNode();
			return true;
		};

		if (State.AutoTransferPhase == 1)
		{
			{
				static double LastPhaseDiag = -1.0e9;
				if (Now - LastPhaseDiag > 30.0)
				{
					LastPhaseDiag = Now;
					UE_LOG(LogTemp, Display,
						TEXT("CosmAutoDiag: phase=1 nodeValid=%d nodeActive=%d waiting=%d soiEntry=%.0f now=%.0f"),
						State.ActiveManeuverNode.bValid ? 1 : 0, State.bNodeBurnActive ? 1 : 0,
						State.bNodeBurnWaiting ? 1 : 0, State.AutoSoiEntrySec, Now);
				}
			}
			if (State.bNodeBurnActive)
			{
				return;
			}
			if (State.ActiveManeuverNode.bValid)
			{
				if (!State.bWarpToTargetActive
					&& Now - State.AutoTransferPhaseStartSec > 300.0)
				{
					ShowMessage(
						TEXT("AUTO TRANSFER: departure burn did not start"),
						FColor::Orange);
					DisableAutoTransfer();
				}
				return;
			}
			if (State.ActiveTransferPlan.bLocalMoonTransfer
				&& StartAutoMidCourse())
			{
				return;
			}
			State.AutoTransferPhase = 2;
			State.AutoTransferPhaseStartSec = Now;
			State.AutoSoiEntrySec = -1.0;
			State.AutoManualRetrySec = -1.0;
			State.AutoDiagLastSoi = 0;
			State.AutoTransferStatus = TEXT("COAST");
			COSM_ARCH_EVENT(TEXT("AutoTransfer/Coast"), TEXT("AutoTransfer"));
			UE_LOG(LogTemp, Display,
				TEXT("CosmAuto: coast begin centre=%d target=%d done=%d local=%d"),
				State.ActiveTransferPlan.CenterBody.Handle,
				State.ActiveTransferPlan.TargetBody.Handle,
				State.bAutoCenterNodeDone ? 1 : 0,
				State.ActiveTransferPlan.bLocalMoonTransfer ? 1 : 0);
			return;
		}

		if (State.AutoTransferPhase == 6)
		{
			if (State.bNodeBurnActive)
			{
				return;
			}
			if (State.ActiveManeuverNode.bValid)
			{
				return;
			}
			State.AutoTransferPhase = 2;
			State.AutoTransferPhaseStartSec = Now;
			State.AutoSoiEntrySec = -1.0;
			State.AutoManualRetrySec = -1.0;
			State.AutoDiagLastSoi = 0;
			State.AutoTransferStatus = TEXT("COAST");
			COSM_ARCH_EVENT(TEXT("AutoTransfer/Coast"), TEXT("AutoTransfer"));
			return;
		}

		if (State.AutoTransferPhase == 2)
		{
			if (State.bNodeBurnActive)
			{
				return;
			}
			if (Soi.Handle != State.AutoDiagLastSoi)
			{
				State.AutoDiagLastSoi = Soi.Handle;
				UE_LOG(LogTemp, Display,
					TEXT("CosmAuto: phase2 soi=%d centre=%d target=%d done=%d local=%d parent=%d"),
					Soi.Handle, State.ActiveTransferPlan.CenterBody.Handle,
					State.ActiveTransferPlan.TargetBody.Handle,
					State.bAutoCenterNodeDone ? 1 : 0,
					State.ActiveTransferPlan.bLocalMoonTransfer ? 1 : 0,
					State.ActiveTransferPlan.OriginBody.Handle);
			}
			// Drop to 1x the moment the capture SOI is reached. At deep-space
			// warp a single frame can otherwise cross the whole SOI before the
			// rail re-root and the capture node exist; the 60 s retry window is
			// measured in universe seconds and would expire immediately.
			const bool bAtCaptureSoi =
				Soi == State.ActiveTransferPlan.TargetBody
				|| (State.ActiveTransferPlan.bTargetIsCenter
					&& Soi == State.ActiveTransferPlan.CenterBody);
			if (bAtCaptureSoi)
			{
				RequestWarp(0);
				if (State.bWarpToTargetActive)
				{
					State.bWarpToTargetActive = false;
				}
			}
			// Local moon transfer, or the second (centre-frame) leg of a sibling
			// transfer: wait for the destination SOI.
			if (State.ActiveTransferPlan.bLocalMoonTransfer)
			{
				if (Soi == State.ActiveTransferPlan.TargetBody)
				{
					if (TryRaiseCapturePeriapsis(PlanTarget))
					{
						return;
					}
					BeginCapture(PlanTarget);
					return;
				}
				EngageCoastWarp();
				return;
			}

			// Parent return: escape the moon, then capture at the parent.
			if (State.ActiveTransferPlan.bTargetIsCenter)
			{
				if (Soi == State.ActiveTransferPlan.CenterBody)
				{
					if (Vessel->GetVelocityReferenceBody() != Soi) { return; }
					if (!TryRaiseCapturePeriapsis(PlanTarget)) { BeginCapture(PlanTarget); }
					return;
				}
				if (Now > State.ActiveTransferPlan.ArrivalTimeSec)
				{
					DisableAutoTransfer();
					State.AutoTransferStatus = TEXT("Escape burn missed the return window");
					ShowMessage(State.AutoTransferStatus, FColor::Orange);
					return;
				}
				EngageCoastWarp();
				return;
			}

			// A node whose ignition time is long past and which is not running can never
			// fire again, but it keeps the centre branch skipped. Drop it so the branch
			// can design a fresh burn at a valid epoch - this is the node the diagnostic
			// below caught sitting 4.6 million seconds in the past.
			if (!State.bNodeBurnActive && !State.bNodeBurnWaiting && !State.bAutoTransferBurn
				&& State.ActiveManeuverNode.bValid
				&& State.ActiveManeuverNode.NodeTimeSec < Now - 60.0)
			{
				UE_LOG(LogTemp, Warning,
					TEXT("CosmAuto: dropping an expired node (%.0f s past, dV=%.0f m/s) so the leg can re-arm"),
					Now - State.ActiveManeuverNode.NodeTimeSec,
					State.ActiveManeuverNode.DeltaVMps.Size());
				State.ActiveManeuverNode = FCosmManeuverNode();
			}
			// Why the centre branch does not run: an armed node keeps it skipped, and
			// this line says which node that is and where it points.
			if (Soi == State.ActiveTransferPlan.CenterBody && !State.bAutoCenterNodeDone
				&& State.ActiveManeuverNode.bValid)
			{
				static double LastSkipLogSec = -1.0e9;
				if (Now - LastSkipLogSec > 5.0)
				{
					LastSkipLogSec = Now;
					UE_LOG(LogTemp, Display,
						TEXT("CosmAutoDiag: centre branch skipped by armed node parent=%d dV=%.2f nodeT=%.0f now=%.0f waiting=%d"),
						State.ActiveManeuverNode.ParentBody.Handle,
						State.ActiveManeuverNode.DeltaVMps.Size(),
						State.ActiveManeuverNode.NodeTimeSec, Now,
						State.bNodeBurnWaiting ? 1 : 0);
				}
			}
			// Sibling transfer: after leaving the origin SOI, build a real
			// star-centred transfer node to the destination, then coast again.
			// Never rebuild the centre node while one is already armed: the branch picks
			// the earliest departure candidate (Now + 60) and re-arming it every frame
			// keeps the ignition permanently sixty seconds away, so the coast sits at 1x
			// and the transfer never leaves.
			if (Soi == State.ActiveTransferPlan.CenterBody
				&& !State.bAutoCenterNodeDone
				&& !State.ActiveManeuverNode.bValid)
			{
				UE_LOG(LogTemp, Display,
					TEXT("CosmAuto: centre branch enter soi=%d centre=%d target=%d"),
					Soi.Handle, State.ActiveTransferPlan.CenterBody.Handle,
					State.ActiveTransferPlan.TargetBody.Handle);
				RequestWarp(0);
				if (State.bWarpToTargetActive)
				{
					State.bWarpToTargetActive = false;
				}
				FCosmBodyInfo CenterInfo;
				FCosmBodyInfo OriginInfo;
				FOrbitalElements VesselElements;
				FOrbitalElements TargetElements;
				FCosmBodyHandle VesselParent;
				if (!Orbit->GetBodyInfo(State.ActiveTransferPlan.CenterBody, CenterInfo)
					|| !Orbit->GetBodyInfo(State.ActiveTransferPlan.OriginBody, OriginInfo)
					|| !Orbit->GetBodyElements(PlanTarget.Handle, TargetElements)
					|| !Vessel->GetOrbitElements(VesselElements, VesselParent)
					|| VesselParent != State.ActiveTransferPlan.CenterBody
					|| VesselElements.SemiMajorAxisM <= 0.0
					|| VesselElements.Eccentricity >= 1.0
					|| CenterInfo.GM <= 0.0)
				{
					// The rail re-root happens one or more ticks after FindSOIBody
					// reports the centre. Planning on that transition tick sees
					// the old escape elements and produces a NaN plan.
					State.AutoTransferStatus = TEXT("WAITING FOR CENTRE STATE");
					UE_LOG(LogTemp, Display,
						TEXT("CosmAuto: centre state wait parent=%d a=%.0f e=%.3f"),
						VesselParent.Handle,
						VesselElements.SemiMajorAxisM,
						VesselElements.Eccentricity);
					return;
				}
				if (State.bNodeBurnActive)
				{
					Control.CancelNodeBurn(Vessel, true);
				}

				const double LeadSec = 60.0;
				CosmKepler::FOrbitalState VStart;
				if (!CosmKepler::SolveState(
					VesselElements, CenterInfo.GM, Now + LeadSec, VStart))
				{
					State.AutoTransferStatus = TEXT("WAITING FOR CENTRE STATE");
					return;
				}
				const double TargetA = TargetElements.SemiMajorAxisM > 0.0
					? TargetElements.SemiMajorAxisM
					: (PlanTarget.UniPosM - CenterInfo.UniPosM).Size();
				const double TransferAT = 0.5 * (VStart.PosM.Size() + TargetA);
				const double HohmannT = UE_DOUBLE_PI * FMath::Sqrt(
					TransferAT * TransferAT * TransferAT / CenterInfo.GM);

				// Lambert scan: departure within the next day, time of flight
				// around the Hohmann value. Both transfer directions are tried so
				// a phasing solution is not lost to a >180 degree arc.
				const double DepOffsets[] = {
					60.0, 600.0, 1800.0, 3600.0,
					7200.0, 14400.0, 28800.0, 57600.0,
					86400.0, 172800.0, 259200.0 };
				const double TargetPeM = CosmTransferPlanner::ParkingRadiusForBody(PlanTarget);
				const double TargetMu = PlanTarget.GM;
				const double TargetSoiM = FMath::Max(
					PlanTarget.SOIRadiusM,
					PlanTarget.SurfaceRadiusM * 2.0);
				const double TargetAimMaxM = TargetSoiM * 0.9;
				double BestScore = 1.0e30;
				double BestDep = 0.0;
				double BestArr = 0.0;
				double BestDv = 0.0;
				double BestVInf = 0.0;
				FVector BestV1 = FVector::ZeroVector;
				bool bFound = false;
				int32 CandMiss = 0;
				double BestMissM = 1.0e30;
				for (const double Offset : DepOffsets)
				{
					const double Dep = Now + Offset;
					CosmKepler::FOrbitalState VDep;
					if (!CosmKepler::SolveState(
						VesselElements, CenterInfo.GM, Dep, VDep))
					{
						continue;
					}
					// Include the selected arrival epoch when correcting from the actual SOI exit.
					for (int32 Step = State.ActiveTransferPlan.bOptimizedWindow ? -1 : 0; Step <= 24; ++Step)
					{
						const double Tof = Step < 0 ? State.ActiveTransferPlan.ArrivalTimeSec - Dep : HohmannT
							* (0.35 + 2.05 * static_cast<double>(Step) / 24.0);
						if (Tof <= 1.0) { continue; }
						const double Arr = Dep + Tof;
						CosmKepler::FOrbitalState TArr;
						if (!CosmKepler::SolveState(
							TargetElements, CenterInfo.GM, Arr, TArr))
						{
							continue;
						}
						const FVector N = FVector::CrossProduct(
							TArr.PosM, TArr.VelMps).GetSafeNormal();
						if (N.IsNearlyZero())
						{
							continue;
						}
						const FVector U1 = VDep.PosM.GetSafeNormal();
						const FVector U2 = TArr.PosM.GetSafeNormal();
						const double CosD = FMath::Clamp(
							FVector::DotProduct(U1, U2), -1.0, 1.0);
						const FVector CrossU = FVector::CrossProduct(U1, U2);
						// Use the full 3D angle between the position vectors. The
						// normal component alone under-estimates it when the two
						// orbit planes differ by even a fraction of a degree.
						double Dnu = FMath::Atan2(
							CrossU.Size(), CosD);
						if (FVector::DotProduct(CrossU, N) < 0.0)
						{
							Dnu = 2.0 * UE_DOUBLE_PI - Dnu;
						}
						if (Dnu <= 0.0)
						{
							Dnu += 2.0 * UE_DOUBLE_PI;
						}
						const double Angles[2] = {
							Dnu, 2.0 * UE_DOUBLE_PI - Dnu };
						for (const double Angle : Angles)
						{
							// Aim at the target centre first, then offset the aim
							// point by the required impact parameter so the flyby
							// periapsis equals the parking radius. Small bodies
							// (Cinder, 150 km SOI) cannot be reached by a
							// centre-aimed conic plus a 0.5 m/s hill-climb step.
							FVector Aim = TArr.PosM;
							FVector L1;
							FVector L2;
							if (!CosmLambert::LambertVelocities(
								VDep.PosM, Aim, Tof,
								CenterInfo.GM, Angle, L1, L2))
							{
								continue;
							}
							bool bAimOk = true;
							if (TargetMu > 0.0 && TargetPeM > 0.0
								&& TargetAimMaxM > 0.0)
							{
								for (int32 Pass = 0; Pass < 3; ++Pass)
								{
									const FVector VRel = L2 - TArr.VelMps;
									const double VRelMag = VRel.Size();
									if (VRelMag < 1.0)
									{
										bAimOk = false;
										break;
									}
									const double ImpactM = TargetPeM * FMath::Sqrt(
										1.0 + 2.0 * TargetMu
											/ (TargetPeM * VRelMag * VRelMag));
									const double AimM = FMath::Min(
										ImpactM, TargetAimMaxM);
									FVector Side = FVector::CrossProduct(
										VRel.GetSafeNormal(), N).GetSafeNormal();
									if (Side.IsNearlyZero())
									{
										Side = FVector::CrossProduct(
											VRel, TArr.PosM).GetSafeNormal();
									}
									if (Side.IsNearlyZero())
									{
										bAimOk = false;
										break;
									}
									Aim = TArr.PosM + Side * AimM;
									const FVector U2A = Aim.GetSafeNormal();
									const FVector CrossA = FVector::CrossProduct(
										U1, U2A);
									double AngleA = FMath::Atan2(
										CrossA.Size(),
										FMath::Clamp(
											FVector::DotProduct(U1, U2A),
											-1.0, 1.0));
									if (FVector::DotProduct(CrossA, N) < 0.0)
									{
										AngleA = 2.0 * UE_DOUBLE_PI - AngleA;
									}
									if (AngleA <= 0.0)
									{
										AngleA += 2.0 * UE_DOUBLE_PI;
									}
									if (!CosmLambert::LambertVelocities(
										VDep.PosM, Aim, Tof,
										CenterInfo.GM, AngleA, L1, L2))
									{
										bAimOk = false;
										break;
									}
								}
							}
							if (!bAimOk)
							{
								continue;
							}
							const double Dv = (L1 - VDep.VelMps).Size();
							const double VInf = (L2 - TArr.VelMps).Size();
							if (!FMath::IsFinite(Dv)
								|| !FMath::IsFinite(VInf))
							{
								continue;
							}
							FOrbitalElements Transfer;
							// A candidate must be a bound transfer arc. Without this,
							// an escape conic (e >= 1, negative semi-major axis) fell
							// through the check and produced a craft leaving the system
							// at tens of metres per second, hundreds of millions of
							// kilometres out, with no way to arrive.
							if (!CosmKepler::StateToElements(
								VDep.PosM, L1, CenterInfo.GM, Dep, Transfer)
								|| Transfer.SemiMajorAxisM <= 0.0
								|| Transfer.Eccentricity >= 1.0)
							{
								continue;
							}
							{
								const double Pe = Transfer.SemiMajorAxisM
									* (1.0 - Transfer.Eccentricity);
								if (Pe < CenterInfo.SurfaceRadiusM * 1.05)
								{
									continue;
								}
							}
							// Feasibility, not preference: propagate the candidate to its
							// arrival epoch and require it to actually pass within the
							// target sphere of influence. Scoring the cheapest arc
							// regardless of where it ends was what let a transfer fly for
							// 490 days and miss Ceria entirely.
							{
								CosmKepler::FOrbitalState CandidateArr;
								if (!CosmKepler::SolveState(
									Transfer, CenterInfo.GM, Arr, CandidateArr))
								{
									continue;
								}
								const double MissM = FVector::Dist(CandidateArr.PosM, TArr.PosM);
								BestMissM = FMath::Min(BestMissM, MissM);
								if (MissM > 0.5 * TargetSoiM)
								{
									++CandMiss;
									continue;
								}
							}
							// The capture burn has to remove the arrival relative speed, so it
					// costs about VInf - not a third of it. Weighting it down made the
					// solver prefer fast arrivals that save departure delta-v and then
					// arrive too fast to capture.
					const double Score = Dv + VInf;
							if (Score < BestScore)
							{
								BestScore = Score;
								BestDep = Dep;
								BestArr = Arr;
								BestDv = Dv;
								BestVInf = VInf;
								BestV1 = L1;
								bFound = true;
							}
						}
					}
				}
				UE_LOG(LogTemp, Display,
					TEXT("CosmAutoDiag: centre candidates rejected-for-miss=%d bestMiss=%.0f km soi=%.0f km found=%d"),
					CandMiss, BestMissM / 1000.0, TargetSoiM / 1000.0, bFound ? 1 : 0);
				if (!bFound)
				{
					State.AutoTransferStatus = TEXT("WAITING FOR CENTRE WINDOW");
					UE_LOG(LogTemp, Display,
						TEXT("CosmAuto: centre lambert found no solution"));
					return;
				}

				State.bNodeBaseOverride = false;
				State.ActiveManeuverNode = FCosmManeuverNode();
				if (!RebuildManeuverNode(BestDep))
				{
					State.AutoTransferStatus = TEXT("WAITING FOR CENTRE NODE");
					UE_LOG(LogTemp, Display,
						TEXT("CosmAuto: centre node not representable"));
					return;
				}
				const FVector DvVec =
					BestV1 - State.ActiveManeuverNode.BaseVelRelM;
				State.ActiveManeuverNode.ProgradeMps =
					FVector::DotProduct(DvVec, State.ActiveManeuverNode.Prograde);
				State.ActiveManeuverNode.NormalMps =
					FVector::DotProduct(DvVec, State.ActiveManeuverNode.Normal);
				State.ActiveManeuverNode.RadialMps =
					FVector::DotProduct(DvVec, State.ActiveManeuverNode.Radial);
				if (!RebuildManeuverNode(BestDep))
				{
					State.AutoTransferStatus = TEXT("WAITING FOR CENTRE NODE");
					return;
				}

				CosmKepler::FOrbitalState TargetArr;
				CosmKepler::FOrbitalState ResultArr;
				double MissM = 1.0e30;
				if (CosmKepler::SolveState(
						TargetElements, CenterInfo.GM, BestArr, TargetArr)
					&& CosmKepler::SolveState(
						State.ActiveManeuverNode.ResultElements,
						CenterInfo.GM, BestArr, ResultArr))
				{
					MissM = (ResultArr.PosM - TargetArr.PosM).Size();
				}
				if (!FMath::IsFinite(MissM) || MissM > TargetSoiM * 0.9)
				{
					State.AutoTransferStatus = TEXT("WAITING FOR CENTRE TARGET");
					UE_LOG(LogTemp, Display,
						TEXT("CosmAuto: centre node miss=%.0f km soi=%.0f km"),
						MissM / 1000.0, TargetSoiM / 1000.0);
					return;
				}

				// Lambert aims at the required impact parameter; the hill-climb
				// refines any residual periapsis error from the target's gravity.
				FCosmTransferPlan CentrePlan;
				CentrePlan.bValid = true;
				CentrePlan.bLocalMoonTransfer = true;
				CentrePlan.OriginBody = OriginInfo.Handle;
				CentrePlan.TargetBody = PlanTarget.Handle;
				CentrePlan.CenterBody = CenterInfo.Handle;
				CentrePlan.CenterGM = CenterInfo.GM;
				CentrePlan.OriginName = OriginInfo.Name.ToString();
				CentrePlan.TargetName = PlanTarget.Name.ToString();
				CentrePlan.CenterName = CenterInfo.Name.ToString();
				CentrePlan.DepartureTimeSec = BestDep;
				CentrePlan.ArrivalTimeSec = BestArr;
				CentrePlan.TransferDurationSec = BestArr - BestDep;
				CentrePlan.DepartureRelM =
					State.ActiveManeuverNode.BasePosRelM;
				CentrePlan.DepartureRelVelMps = BestV1;
				double PeM = 0.0;
				if (!DesignLunarDepartureNode(
					CentrePlan, PlanTarget, TargetPeM, PeM))
				{
					State.AutoTransferStatus = TEXT("WAITING FOR CENTRE CAPTURE");
					UE_LOG(LogTemp, Display,
						TEXT("CosmAuto: centre periapsis refine failed dV=%.0f"),
						State.ActiveManeuverNode.DeltaVMps.Size());
					return;
				}

				const bool bOptimizedWindow = State.ActiveTransferPlan.bOptimizedWindow;
				State.ActiveTransferPlan = FCosmTransferPlan();
				State.ActiveTransferPlan.bOptimizedWindow = bOptimizedWindow;
				State.ActiveTransferPlan.bValid = true;
				State.ActiveTransferPlan.bLocalMoonTransfer = true;
				State.ActiveTransferPlan.bTargetIsCenter = false;
				State.ActiveTransferPlan.OriginBody = OriginInfo.Handle;
				State.ActiveTransferPlan.TargetBody = PlanTarget.Handle;
				State.ActiveTransferPlan.CenterBody = CenterInfo.Handle;
				State.ActiveTransferPlan.CenterName =
					CenterInfo.Name.ToString();
				State.ActiveTransferPlan.OriginName =
					OriginInfo.Name.ToString();
				State.ActiveTransferPlan.TargetName =
					PlanTarget.Name.ToString();
				State.ActiveTransferPlan.CenterGM = CenterInfo.GM;
				State.ActiveTransferPlan.CreatedTimeSec = Now;
				State.ActiveTransferPlan.DepartureTimeSec = BestDep;
				State.ActiveTransferPlan.ArrivalTimeSec = BestArr;
				State.ActiveTransferPlan.TransferDurationSec = BestArr - BestDep;
				State.ActiveTransferPlan.DeltaVMps =
					State.ActiveManeuverNode.DeltaVMps.Size();
				State.ActiveTransferPlan.RouteSummary = GetRouteSummary();

				State.bAutoCenterNodeDone = true;
				State.AutoTransferPhase = 1;
				State.AutoTransferPhaseStartSec = Time->GetUniverseTime();
				State.AutoTransferStatus = FString::Printf(
					TEXT("CENTRE BURN dV %.0f m/s"),
					State.ActiveManeuverNode.DeltaVMps.Size());
				// Did the heliocentric burn actually get armed, and in whose frame?
				UE_LOG(LogTemp, Display,
					TEXT("CosmAutoDiag: centre burn armed dV=%.0f parent=%d (origin=%d centre=%d targetPe=%.0f km dep=+%.0f tof=%.0f)"),
					State.ActiveManeuverNode.DeltaVMps.Size(),
					State.ActiveManeuverNode.ParentBody.Handle,
					State.ActiveTransferPlan.OriginBody.Handle, State.ActiveTransferPlan.CenterBody.Handle,
					(PeM - PlanTarget.SurfaceRadiusM) / 1000.0, BestDep - Now, BestArr - BestDep);
				UE_LOG(LogTemp, Display,
					TEXT("CosmAuto: centre node dV=%.0f vinf=%.0f Pe=%.0f km dep=+%.0f tof=%.0f"),
					State.ActiveManeuverNode.DeltaVMps.Size(), BestVInf,
					(PeM - PlanTarget.SurfaceRadiusM) / 1000.0,
					BestDep - Now, BestArr - BestDep);
				ShowMessage(
					FString::Printf(
						TEXT("AUTO CENTRE BURN: %s  dV %.0f m/s  Pe %.0f km"),
						*PlanTarget.Name.ToString(),
						State.ActiveManeuverNode.DeltaVMps.Size(),
						(PeM - PlanTarget.SurfaceRadiusM) / 1000.0),
					FColor(120, 235, 180));
				ExecuteAutoNode();
				return;
			}

			// Sibling leg, centre burn already flown: check that this coast still
			// reaches the target SOI. The plan is a two-body conic and the flown
			// state is not exactly the planned one, so at scale the craft can sail
			// past the encounter by millions of seconds with no way back. Re-design
			// the centre burn from where the craft actually is, a bounded number of
			// times, instead of coasting forever.
			if (State.bAutoCenterNodeDone
				&& !State.ActiveTransferPlan.bLocalMoonTransfer
				&& !State.ActiveTransferPlan.bTargetIsCenter
				&& State.AutoMccAttempts < 4
				&& Soi == State.ActiveTransferPlan.CenterBody)
			{
				FOrbitalElements CruiseElements;
				FOrbitalElements TargetElements;
				FCosmBodyHandle CruiseParent;
				FCosmBodyInfo CenterInfo;
				if (Orbit->GetBodyInfo(State.ActiveTransferPlan.CenterBody, CenterInfo)
					&& Orbit->GetBodyElements(PlanTarget.Handle, TargetElements)
					&& Vessel->GetOrbitElements(CruiseElements, CruiseParent)
					&& CruiseParent == State.ActiveTransferPlan.CenterBody
					&& CenterInfo.GM > 0.0)
				{
					const double ScanEnd = FMath::Max(
						State.ActiveTransferPlan.ArrivalTimeSec, Now + 3600.0) + 3600.0;
					double ClosestM = TNumericLimits<double>::Max();
					double ClosestSec = Now;
					constexpr int32 Steps = 64;
					for (int32 Step = 0; Step <= Steps; ++Step)
					{
						const double SampleSec = Now + (ScanEnd - Now) * Step / Steps;
						CosmKepler::FOrbitalState ShipAt;
						CosmKepler::FOrbitalState TargetAt;
						if (!CosmKepler::SolveState(CruiseElements, CenterInfo.GM, SampleSec, ShipAt)
							|| !CosmKepler::SolveState(TargetElements, CenterInfo.GM, SampleSec, TargetAt))
						{
							continue;
						}
						const double DistM = FVector::Dist(ShipAt.PosM, TargetAt.PosM);
						if (DistM < ClosestM) { ClosestM = DistM; ClosestSec = SampleSec; }
					}
					const double SoiM = FMath::Max(PlanTarget.SOIRadiusM, PlanTarget.SurfaceRadiusM * 2.0);
					if (ClosestM > 0.5 * SoiM)
					{
						++State.AutoMccAttempts;
						State.bAutoCenterNodeDone = false;
						State.AutoTransferPhase = 2;
						UE_LOG(LogTemp, Warning,
							TEXT("CosmAuto: coast misses %s by %.0f km (SOI %.0f km) - re-designing the centre burn (%d/4)"),
							*PlanTarget.Name.ToString(), ClosestM / 1000.0, SoiM / 1000.0,
							State.AutoMccAttempts);
						ShowMessage(FString::Printf(
							TEXT("AUTO MCC: coast misses %s by %.0f km - correcting"),
							*PlanTarget.Name.ToString(), ClosestM / 1000.0), FColor(255, 200, 120));
						return;
					}
				}
			}

			if (Soi == State.ActiveTransferPlan.TargetBody)
			{
				if (TryRaiseCapturePeriapsis(PlanTarget))
				{
					return;
				}
				BeginCapture(PlanTarget);
				return;
			}
			EngageCoastWarp();
			return;
		}

		if (State.AutoTransferPhase == 3)
		{
			if (State.bNodeBurnActive)
			{
				return;
			}
			if (State.ActiveManeuverNode.bValid)
			{
				return;
			}
			if (!Vessel->IsOnRails())
			{
				Vessel->ToggleManual();
			}
			bool bNeedsCircularize = false;
			FOrbitalElements CapturedElements;
			FCosmBodyHandle CapturedParent;
			FCosmBodyInfo CapturedSoi;
			if (Orbit->GetBodyInfo(Soi, CapturedSoi)
				&& Vessel->GetOrbitElements(CapturedElements, CapturedParent)
				&& CapturedParent == Soi
				&& CapturedElements.SemiMajorAxisM > 0.0
				&& CapturedElements.Eccentricity < 1.0)
			{
				const double PeAltKm = (CapturedElements.SemiMajorAxisM
					* (1.0 - CapturedElements.Eccentricity)
					- CapturedSoi.SurfaceRadiusM) / 1000.0;
				const double ApAltKm = (CapturedElements.SemiMajorAxisM
					* (1.0 + CapturedElements.Eccentricity)
					- CapturedSoi.SurfaceRadiusM) / 1000.0;
				// Segment the arrival: this is the orbit right after the capture burn,
				// before the raise and circularise steps run. Comparing it with the
				// final orbit says which step adds the excess.
				UE_LOG(LogTemp, Display,
					TEXT("CosmAutoDiag: post-capture soi=%s pe=%.1f km ap=%.1f km e=%.3f soiRadius=%.0f km"),
					*CapturedSoi.Name.ToString(), PeAltKm, ApAltKm,
					CapturedElements.Eccentricity, CapturedSoi.SOIRadiusM / 1000.0);
				bNeedsCircularize =
					CapturedElements.Eccentricity >= 0.02
					|| FMath::Abs(ApAltKm - PeAltKm) > 50.0;
			}
			// Capture profiles: the default ellipse capture inserts into a transfer
			// ellipse and preserves the orbit-change/circularization step. A direct
			// circular capture already targets the final circular orbit (phase 3 still
			// repairs it if the finite burn left it eccentric); an ellipse-only
			// arrival stops in the capture ellipse without circularizing.
			const ECosmTransferCaptureMode ArrivalMode = CurrentCaptureMode();
			const bool bSkipCircularize = ArrivalMode == ECosmTransferCaptureMode::EllipseOnly;
			if (bSkipCircularize)
			{
				UE_LOG(LogTemp, Display,
					TEXT("CosmAuto: ellipse-only arrival - skipping circularization at %s"),
					*CapturedSoi.Name.ToString());
			}
			if (bNeedsCircularize && !bSkipCircularize && State.AutoEccFixAttempts < 3)
			{
				++State.AutoEccFixAttempts;
				State.bAutoCircularizeForArrival = true;
				if (StartAutoCircularize())
				{
					return;
				}
			}
			if (bNeedsCircularize && bSkipCircularize)
			{
				UE_LOG(LogTemp, Display,
					TEXT("CosmAuto: keeping capture ellipse at %s (e=%.3f)"),
					*CapturedSoi.Name.ToString(), CapturedElements.Eccentricity);
			}
			State.AutoEccFixAttempts = 0;
			State.bAutoCircularizeForArrival = false;
			AdvanceAutoLeg();
			return;
		}

		if (State.AutoTransferPhase == 5)
		{
			if (State.bNodeBurnActive)
			{
				return;
			}
			if (State.ActiveManeuverNode.bValid)
			{
				return;
			}
			// Circularization burn finished. If the orbit is still too eccentric
			// (or out of the low-orbit band), do one more apsis burn; otherwise
			// resume the target route from whatever stable orbit we now have.
			FOrbitalElements Elements;
			FCosmBodyHandle Parent;
			FCosmBodyInfo SoiInfo;
			bool bNeedsFix = false;
			if (Orbit->GetBodyInfo(Soi, SoiInfo)
				&& Vessel->GetOrbitElements(Elements, Parent)
				&& Parent == Soi
				&& Elements.SemiMajorAxisM > 0.0
				&& Elements.Eccentricity < 1.0)
			{
				const double PeAlt = (Elements.SemiMajorAxisM
					* (1.0 - Elements.Eccentricity)
					- SoiInfo.SurfaceRadiusM) / 1000.0;
				const double ApAlt = (Elements.SemiMajorAxisM
					* (1.0 + Elements.Eccentricity)
					- SoiInfo.SurfaceRadiusM) / 1000.0;
				bNeedsFix = Elements.Eccentricity >= 0.10
					|| PeAlt < (SoiInfo.AtmosphereTopM + 5000.0) / 1000.0
					|| ApAlt > 5000.0;
			}
			if (bNeedsFix && State.AutoEccFixAttempts < 2)
			{
				++State.AutoEccFixAttempts;
				if (StartAutoCircularize())
				{
					return;
				}
			}
			State.AutoEccFixAttempts = 0;
			if (State.bAutoCircularizeForArrival)
			{
				State.bAutoCircularizeForArrival = false;
				AdvanceAutoLeg();
			}
			else
			{
				BuildAndStartAutoRoute();
			}
			return;
		}

		if (State.AutoTransferPhase == 4)
		{
			if (State.AutoTransferPhaseStartSec <= 0.0)
			{
				State.AutoTransferPhaseStartSec = Now;
			}
			if (!Vessel->IsOnRails())
			{
				Vessel->ToggleManual();
			}
			FOrbitalElements Elements;
			FCosmBodyHandle Parent;
			if (Vessel->IsOnRails()
				&& Vessel->GetOrbitElements(Elements, Parent)
				&& Elements.SemiMajorAxisM > 0.0
				&& Elements.Eccentricity < 1.0)
			{
				StartAutoLeg();
				return;
			}
			if (Now - State.AutoTransferPhaseStartSec > 30.0)
			{
				ShowMessage(
					TEXT("AUTO TRANSFER: waiting for a stable parking orbit for the next leg"),
					FColor::Orange);
				State.AutoTransferPhaseStartSec = Now;
			}
			return;
		}
	}

}

void UCosmFlightControlSubsystem::StartAutoTransfer(AVessel& Vessel, FCosmBodyHandle Target, ECosmFlightCommandSource Source)
{
	if (Source == ECosmFlightCommandSource::Pilot && !CosmCommandAuthority::CanCommand(Vessel))
	{
		if (!ReadState(&Vessel).bAutoTransferActive) { EditState(&Vessel).AutoTransferStatus = TEXT("No command link"); }
		return;
	}
	if (ReadState(&Vessel).HasGuidanceTask()) { EditState(&Vessel).AutoTransferStatus = TEXT("Stop the active guidance before starting a transfer"); return; }
	if (Source == ECosmFlightCommandSource::Pilot && ReadState(&Vessel).HasRunningScript()) { CancelMissionScript(Vessel); }
	FCosmAutomaticTransfer Transfer(*this, Vessel, EditState(&Vessel), WarpVessel.Get() == &Vessel);
	Transfer.StartAutoTransferTo(Target);
	if (UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>())
	{
		Time->SetFlightWarpRateCap(FMath::Min(Time->GetWarpRateCap(), Transfer.GetWarpCap()));
	}
}

void UCosmFlightControlSubsystem::StartAutoTransferCandidate(AVessel& Vessel, FCosmBodyHandle Target,
	const FCosmTransferCandidate& Candidate, ECosmFlightCommandSource Source)
{
	if (Source == ECosmFlightCommandSource::Pilot && !CosmCommandAuthority::CanCommand(Vessel))
	{
		if (!ReadState(&Vessel).bAutoTransferActive) { EditState(&Vessel).AutoTransferStatus = TEXT("No command link"); }
		return;
	}
	if (ReadState(&Vessel).HasGuidanceTask()) { EditState(&Vessel).AutoTransferStatus = TEXT("Stop the active guidance before starting a transfer"); return; }
	if (Source == ECosmFlightCommandSource::Pilot && ReadState(&Vessel).HasRunningScript()) { CancelMissionScript(Vessel); }
	FCosmAutomaticTransfer Transfer(*this, Vessel, EditState(&Vessel), WarpVessel.Get() == &Vessel);
	Transfer.StartAutoTransferTo(Target, &Candidate);
	if (UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>())
	{
		Time->SetFlightWarpRateCap(FMath::Min(Time->GetWarpRateCap(), Transfer.GetWarpCap()));
	}
}

void UCosmFlightControlSubsystem::CancelAutoTransfer(AVessel& Vessel)
{
	FCosmAutomaticTransfer Transfer(*this, Vessel, EditState(&Vessel), WarpVessel.Get() == &Vessel);
	Transfer.DisableAutoTransfer();
}

bool UCosmFlightControlSubsystem::DesignLunarDepartureNode(AVessel& Vessel, const FCosmTransferPlan& Plan,
	const FCosmBodyInfo& Moon, double TargetPeM, double& OutPeM)
{
	FCosmAutomaticTransfer Transfer(*this, Vessel, EditState(&Vessel), WarpVessel.Get() == &Vessel);
	return Transfer.DesignLunarDepartureNode(Plan, Moon, TargetPeM, OutPeM);
}

bool UCosmFlightControlSubsystem::CreateLunarCaptureNode(AVessel& Vessel, const FCosmBodyInfo& Moon, FString& OutMessage)
{
	FCosmAutomaticTransfer Transfer(*this, Vessel, EditState(&Vessel), WarpVessel.Get() == &Vessel);
	return Transfer.CreateLunarCaptureNode(Moon, OutMessage);
}

void UCosmFlightControlSubsystem::UpdateTransfers(bool bAdvance)
{
	double Cap = 100000.0;
	for (auto& Entry : States)
	{
		AVessel* Vessel = Entry.Key.Get();
		if (Vessel && Entry.Value.Ascent && Entry.Value.Ascent->IsRunning())
		{
			Cap = FMath::Min(Cap, 4.0);
		}
		if (Vessel && Entry.Value.Rendezvous && Entry.Value.Rendezvous->IsRunning() && !Entry.Value.bNodeBurnActive)
		{
			const auto& Task = *Entry.Value.Rendezvous;
			const double TimeLeft = Task.ArrivalSec - GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
			Cap = FMath::Min(Cap, Task.Phase == ECosmRendezvousPhase::Coast ? FMath::Clamp(TimeLeft * 0.5, 1.0, 1000.0) : 1.0);
		}
		if (Vessel && Entry.Value.Landing && Entry.Value.Landing->IsRunning())
		{
			const auto& Landing = *Entry.Value.Landing;
			const double Remaining = Landing.ApproachTimeSec - GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
			Cap = FMath::Min(Cap, Landing.Phase == ECosmLandingPhase::Coast ? FMath::Clamp(Remaining, 1.0, 1000.0) : 1.0);
		}
		if (Vessel && (Entry.Value.bAutoTransferActive || Entry.Value.bNodeBurnActive))
		{
			FCosmAutomaticTransfer Flight(*this, *Vessel, Entry.Value, WarpVessel.Get() == Vessel);
			if (bAdvance && Entry.Value.bAutoTransferActive) { Flight.Advance(); }
			Cap = FMath::Min(Cap, Flight.GetWarpCap());
		}
	}
	GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetFlightWarpRateCap(Cap);
}
