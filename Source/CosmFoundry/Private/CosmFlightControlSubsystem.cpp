#include "CosmFlightControlSubsystem.h"

#include "CosmArchTrace.h"
#include "CosmCheats.h"
#include "CosmCommandAuthority.h"
#include "CosmInterbodyFlight.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselSimulationSubsystem.h"

void UCosmFlightControlSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UCosmOrbitSubsystem>();
	Collection.InitializeDependency<UCosmInterbodySubsystem>();
	CosmInterbodyFlight::BindWindow(*GetWorld());
	Collection.InitializeDependency<UCosmVesselSimulationSubsystem>()->ShouldRetainActor.BindUObject(this, &UCosmFlightControlSubsystem::ShouldRetainActor);
	UCosmTimeSubsystem* Time = Collection.InitializeDependency<UCosmTimeSubsystem>();
	Time->OnStepAdvanced().AddUObject(this, &UCosmFlightControlSubsystem::AdvanceFlight);
}

void UCosmFlightControlSubsystem::Deinitialize()
{
	if (auto* Simulation = GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>()) { Simulation->ShouldRetainActor.Unbind(); }
	if (UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>())
	{
		Time->OnStepAdvanced().RemoveAll(this);
	}
	States.Reset();
	Super::Deinitialize();
}

void UCosmFlightControlSubsystem::SetWarpVessel(AVessel* Vessel)
{
	WarpVessel = Vessel;
}

FCosmVesselFlightState& UCosmFlightControlSubsystem::EditState(AVessel* Vessel)
{
	return Vessel ? States.FindOrAdd(Vessel) : UnboundState;
}

uint64 UCosmFlightControlSubsystem::GetStateVersionFor(AVessel* Vessel) const
{
	return ReadState(Vessel).StateVersion;
}

uint64 UCosmFlightControlSubsystem::BumpStateVersion(AVessel* Vessel)
{
	if (!Vessel)
	{
		return 0;
	}
	FCosmVesselFlightState& State = EditState(Vessel);
	State.BumpStateVersion();
	return State.StateVersion;
}

const FCosmVesselFlightState& UCosmFlightControlSubsystem::ReadState(AVessel* Vessel) const
{
	if (!Vessel)
	{
		return UnboundState;
	}
	const FCosmVesselFlightState* State = States.Find(Vessel);
	return State ? *State : EmptyState();
}

const FCosmVesselFlightState& UCosmFlightControlSubsystem::EmptyState()
{
	static const FCosmVesselFlightState Empty;
	return Empty;
}

bool UCosmFlightControlSubsystem::BeginNodeBurn(AVessel& Vessel, const FCosmManeuverNode& Node,
	bool bAutoThrottle, bool bAutoWarp, const TArray<FCosmManeuverNode>& FollowUpStages,
	double& OutBurnSec, FString& OutError, ECosmFlightCommandSource Source)
{
	if (Source == ECosmFlightCommandSource::Pilot && !CosmCommandAuthority::CanCommand(Vessel))
	{
		OutError = TEXT("No command link");
		return false;
	}
	if (!Vessel.CanOperateAfterDamage()) { OutError = TEXT("Command or power unavailable"); return false; }
	if (ReadState(&Vessel).HasGuidanceTask() && Source != ECosmFlightCommandSource::Rendezvous)
	{
		OutError = TEXT("Stop the active guidance before executing a node");
		return false;
	}
	if (Source == ECosmFlightCommandSource::Pilot && ReadState(&Vessel).HasRunningScript())
	{
		OutError = TEXT("Stop the mission script before taking over the node");
		return false;
	}
	COSM_ARCH_SCOPE_CAT(TEXT("StartNodeBurnNode"), TEXT("Node"));
	const UCosmOrbitSubsystem* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
	FCosmBodyHandle CurrentParent;
	FOrbitalElements CurrentElements;
	if (Vessel.GetOrbitElements(CurrentElements, CurrentParent) && CurrentParent.IsValid() && Node.ParentBody.IsValid())
	{
		if (CurrentParent != Node.ParentBody)
		{
			OutError = TEXT("Node belongs to a different SOI - rebuild it before burning");
			return false;
		}
		FCosmBodyInfo Parent;
		CosmKepler::FOrbitalState AtNode;
		if (Orbit->GetBodyInfo(Node.ParentBody, Parent) && Parent.GM > 0.0
			&& CosmKepler::SolveState(CurrentElements, Parent.GM, Node.NodeTimeSec, AtNode)
			&& (FVector::Dist(AtNode.PosM, Node.BasePosRelM) > 50000.0
				|| FVector::Dist(AtNode.VelMps, Node.BaseVelRelM) > 5.0))
		{
			OutError = TEXT("Node base is not the current trajectory - execute the previous stage first");
			return false;
		}
	}
	const double DeltaV = Node.DeltaVMps.Size();
	if (DeltaV < 0.5)
	{
		OutError = TEXT("Node dV is zero - adjust P/N/R first");
		return false;
	}
	double LeadSec = 0.0;
	if (!GetNodeBurnTiming(Vessel, Node, OutBurnSec, LeadSec))
	{
		OutError = TEXT("No active engine/thrust for this burn");
		return false;
	}

	FCosmVesselFlightState& State = EditState(&Vessel);
	State.CompletedBurn.Reset();
	State.bManualThrottleHintPending = false;
	State.NodeBurnFollowUpStages = FollowUpStages;
	State.bNodeBurnActive = true;
	State.bAutoTransferBurn = false;
	State.bNodeBurnAuto = bAutoThrottle;
	State.bNodeBurnForceWarp = bAutoWarp;
	State.bNodeBurnAligning = true;
	State.bNodeBurnIgnitionSet = false;
	State.bNodeBurnManualNotified = false;
	State.NodeBurnTargetDv = DeltaV;
	State.NodeBurnDirection = Node.DeltaVMps.GetSafeNormal();
	State.NodeBurnFeatherProgressMps = 0.0;
	State.NodeBurnFeatherLastSec = 0.0;
	State.bNodeBurnFeatherReady = false;
	State.NodeBurnEngineBaselineMps.Reset();
	{
		const double StartEpoch = Time->GetUniverseTime();
		const bool bAutoPrimary = State.bAutoTransferActive && State.bHasExecutionReport
			&& State.ExecutionReport.TaskId.StartsWith(TEXT("auto-transfer"));
		if (bAutoPrimary)
		{
			// A burn inside an automatic transfer is a step of that report, not a
			// new task: keep the auto-transfer report alive until the route ends.
			FCosmExecutionReport& Report = State.ExecutionReport;
			Report.UpdatedEpochSec = StartEpoch;
			Report.CurrentStep = State.ActiveRouteStep;
			Report.CommandedControl = FString::Printf(TEXT("node dV %.1f m/s (P %.1f N %.1f R %.1f)"),
				DeltaV, Node.ProgradeMps, Node.NormalMps, Node.RadialMps);
			if (Report.EventLog.Num() < 32)
			{
				FCosmExecutionEvent Event;
				Event.EpochSec = StartEpoch;
				Event.Kind = TEXT("NODE");
				Event.Text = Report.CommandedControl;
				Event.bWarning = false;
				Report.EventLog.Add(MoveTemp(Event));
			}
		}
		else
		{
			State.ExecutionReport = FCosmExecutionReport();
			State.bHasExecutionReport = true;
			FCosmExecutionReport& Report = State.ExecutionReport;
			Report.TaskId = TEXT("node-burn");
			Report.PlanVersion = FMath::Max(1u, State.TaskMachine.PlanVersion);
			Report.ExecutionState = ECosmFlightTaskState::Executing;
			Report.CurrentStep = 0;
			Report.ActualStateVersion = State.StateVersion;
			Report.CommandedControl = FString::Printf(TEXT("node dV %.1f m/s (P %.1f N %.1f R %.1f)"),
				DeltaV, Node.ProgradeMps, Node.NormalMps, Node.RadialMps);
			Report.UpdatedEpochSec = StartEpoch;
			FCosmExecutionDeviation Deviation;
			Deviation.Id = TEXT("delta_v_mps");
			Deviation.Planned = DeltaV;
			Deviation.Actual = 0.0;
			Deviation.Unit = TEXT("m/s");
			Deviation.EpochSec = StartEpoch;
			Report.Deviations.Add(MoveTemp(Deviation));
			FCosmExecutionEvent Event;
			Event.EpochSec = StartEpoch;
			Event.Kind = TEXT("ARMED");
			Event.Text = Report.CommandedControl;
			Event.bWarning = false;
			Report.EventLog.Add(MoveTemp(Event));
		}
	}
	// Every automatic burn is measured by integrated engine delta-v. Measuring
	// inertial velocity change instead includes gravity during the finite burn
	// and stops a long burn short along its direction, which throws a
	// multi-month transfer off target. The baseline is refreshed at ignition so
	// coasting/earlier burns never leak into this burn's progress.
	State.NodeBurnEngineBaselineMps = Vessel.GetEngineDeltaVMps();
	State.NodeBurnIgnitionTime = Node.NodeTimeSec - LeadSec;
	State.bNodeBurnWaiting = State.NodeBurnIgnitionTime - Time->GetUniverseTime() > 0.8;
	State.BumpStateVersion();
	{
		static double LastSchedLogSec = -1.0e9;
		const double NowSec = Time->GetUniverseTime();
		if (NowSec - LastSchedLogSec > 3.0)
		{
			LastSchedLogSec = NowSec;
			UE_LOG(LogTemp, Display,
				TEXT("CosmBurnSched %s nodeT=%.1f lead=%.1f ignition=%.1f now=%.1f ahead=%.1f waiting=%d"),
				*Vessel.GetName(), Node.NodeTimeSec, LeadSec, State.NodeBurnIgnitionTime, NowSec,
				State.NodeBurnIgnitionTime - NowSec, State.bNodeBurnWaiting ? 1 : 0);
		}
	}
	// The universe clock must not step across ignition in one warp frame.
	// Register per vessel: several ships may own simultaneous events.
	if (State.NextEventHandle != 0)
	{
		Time->UnregisterEvent(State.NextEventHandle);
	}
	State.NextEventHandle = Time->RegisterEvent(State.NodeBurnIgnitionTime);
	Vessel.CutThrottle();
	Vessel.SetAutomationCommand({});
	Vessel.SetSasMode(8);
	if (State.bNodeBurnWaiting != Vessel.IsOnRails())
	{
		Vessel.ToggleManual();
	}
	UE_LOG(LogTemp, Warning, TEXT("CosmBurnArm: %s waiting=%d rails=%d ignition=%.1f now=%.1f"),
		*Vessel.GetName(), State.bNodeBurnWaiting ? 1 : 0, Vessel.IsOnRails() ? 1 : 0,
		State.NodeBurnIgnitionTime, Time->GetUniverseTime());
	return true;
}

void UCosmFlightControlSubsystem::CancelNodeBurn(AVessel* Vessel, bool bCutThrottle)
{
	if (Vessel)
	{
		if (FCosmVesselFlightState* State = States.Find(Vessel))
		{
			if (State->bHasExecutionReport && State->ExecutionReport.ExecutionState == ECosmFlightTaskState::Executing
				&& !(State->bAutoTransferActive && State->ExecutionReport.TaskId.StartsWith(TEXT("auto-transfer"))))
			{
				const double StopEpoch = Vessel->GetStateUniverseTimeSec();
				State->ExecutionReport.ExecutionState = ECosmFlightTaskState::Aborted;
				State->ExecutionReport.ConstraintStatus = TEXT("cancelled");
				State->ExecutionReport.UpdatedEpochSec = StopEpoch;
				FCosmExecutionEvent Event;
				Event.EpochSec = StopEpoch;
				Event.Kind = TEXT("ABORTED");
				Event.Text = TEXT("node burn cancelled");
				Event.bWarning = true;
				State->ExecutionReport.EventLog.Add(MoveTemp(Event));
			}
			ResetBurn(*Vessel, *State, bCutThrottle);
			if (State->bHasExecutionReport)
			{
				State->ExecutionReport.ActualStateVersion = State->StateVersion;
			}
			State->CompletedBurn.Reset();
			State->bAutoTransferBurn = false;
		}
	}
}

void UCosmFlightControlSubsystem::ResetBurn(AVessel& Vessel, FCosmVesselFlightState& State, bool bCutThrottle)
{
	if (UCosmTimeSubsystem* Time = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr)
	{
		if (State.NextEventHandle != 0)
		{
			Time->UnregisterEvent(State.NextEventHandle);
			State.NextEventHandle = 0;
		}
	}
	Vessel.SetAutomationCommand({});
	if (bCutThrottle)
	{
		Vessel.CutThrottle();
	}
	if (Vessel.GetSasMode() == ECosmVesselSasMode::Node || Vessel.GetSasMode() == ECosmVesselSasMode::AntiNode)
	{
		Vessel.SetSasMode(1);
	}
	State.bNodeBurnActive = false;
	State.bNodeBurnAuto = false;
	State.bNodeBurnForceWarp = false;
	State.bNodeBurnWaiting = false;
	State.bNodeBurnAligning = false;
	State.bNodeBurnIgnitionSet = false;
	State.bNodeBurnManualNotified = false;
	State.NodeBurnFeatherProgressMps = 0.0;
	State.NodeBurnFeatherLastSec = 0.0;
	State.bNodeBurnFeatherReady = false;
	State.bManualThrottleHintPending = false;
	State.NodeBurnFollowUpStages.Reset();
	State.BumpStateVersion();
}

void UCosmFlightControlSubsystem::AdvanceFlight(const FCosmSimulationStep& Step)
{
	for (auto It = States.CreateIterator(); It; ++It)
	{
		AVessel* Vessel = It.Key().Get();
		if (!Vessel)
		{
			// A vessel can disappear while another vehicle is controlled.
			if (It.Value().NextEventHandle != 0)
			{
				GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->UnregisterEvent(It.Value().NextEventHandle);
			}
			It.RemoveCurrent();
		}
		else
		{
			if (It.Value().bNodeBurnActive) { AdvanceBurn(*Vessel, It.Value(), Step.EndUniverseTimeSec); }
			if (It.Value().HasRunningScript()) { AdvanceMission(*Vessel, It.Value(), Step.EndUniverseTimeSec); }
			if (It.Value().Ascent && It.Value().Ascent->IsRunning()) { AdvanceAscent(*Vessel, *It.Value().Ascent, Step.EndUniverseTimeSec); }
			if (It.Value().Landing && It.Value().Landing->IsRunning()) { AdvanceLanding(*Vessel, *It.Value().Landing, Step.EndUniverseTimeSec); }
			if (It.Value().Rendezvous && It.Value().Rendezvous->IsRunning()) { AdvanceRendezvous(*Vessel, It.Value()); }
		}
	}
	UpdateTransfers(true);
}

void UCosmFlightControlSubsystem::TakeOverGuidance(AVessel& Ship)
{
	CancelAscent(Ship);
	CancelLanding(Ship);
	CancelRendezvous(Ship);
}

void UCosmFlightControlSubsystem::AdvanceBurn(AVessel& Vessel, FCosmVesselFlightState& State, double NowSec)
{
	if (!Vessel.CanOperateAfterDamage())
	{
		ResetBurn(Vessel, State, true);
		State.CompletedBurn = FCosmNodeBurnOutcome{};
		State.CompletedBurn->Error = TEXT("Burn lost command or power");
		return;
	}
	if (State.bNodeBurnWaiting)
	{
		if (NowSec < State.NodeBurnIgnitionTime - 0.1)
		{
			return;
		}
		State.bNodeBurnWaiting = false;
		if (Vessel.IsOnRails())
		{
			Vessel.ToggleManual();
		}
		Vessel.SetSasMode(8);
		State.bNodeBurnAligning = true;
	}

	// Guidance owns the attitude reference for the whole armed burn. A stray
	// SAS mode change (HUD button, Shift+T, map HUD) while aligning would make
	// Node SAS chase the wrong axis (AntiNode points 180 deg away from the burn)
	// and burn the alignment window; re-assert Node before computing the demand.
	if (Vessel.GetSasMode() != ECosmVesselSasMode::Node)
	{
		Vessel.SetSasMode(int32(ECosmVesselSasMode::Node));
	}
	Vessel.SetSasNodeTarget(State.NodeBurnDirection, true);
	if (State.bNodeBurnAligning)
	{
		Vessel.SetAutomationCommand({State.NodeBurnDirection, 0.0f});
		const double Alignment = FVector::DotProduct(Vessel.GetPhysicsUpVector(), State.NodeBurnDirection);
		if (Alignment < FMath::Cos(FMath::DegreesToRadians(5.0)))
		{
			// A stalled alignment is otherwise silent until the scenario times out.
			static double LastAlignLogSec = -100.0;
			const double Wall = GetWorld()->GetRealTimeSeconds();
			if (Wall - LastAlignLogSec >= 0.5)
			{
				LastAlignLogSec = Wall;
				UE_LOG(LogTemp, Warning,
					TEXT("CosmBurnAlign: %s align=%.4f need=%.4f rails=%d sas=%d thr=%.2f pow=%d ec=%.1f/%.0f solar=%.2f gen=%.2f stage=%d parts=%d tq=%.0f"),
					*Vessel.GetName(), Alignment, FMath::Cos(FMath::DegreesToRadians(5.0)),
					Vessel.IsOnRails() ? 1 : 0, Vessel.GetSasMode(), Vessel.GetThrottle(),
					Vessel.HasElectricalPower() ? 1 : 0, Vessel.GetChargeEC(),
					Vessel.GetElectricalBus().CapacityEC, Vessel.GetElectricalBus().SolarECPerSec,
					Vessel.GetElectricalBus().GeneratorECPerSec, Vessel.GetCurrentStage(),
					Vessel.GetVesselDefinition() ? Vessel.GetVesselDefinition()->Parts.Num() : 0,
					Vessel.GetActuatorAuthority().MaxTorqueNm.GetAbsMax());
			}
			if (State.bNodeBurnAuto && Vessel.GetThrottle() > 0.02)
			{
				Vessel.CutThrottle();
			}
			// Waiting forever for an alignment the hull cannot make is worse than saying
			// so: with no power there is no wheel authority and no RCS valve, so the node
			// will never come due. Fail the burn instead of stalling the transfer.
			if (!Vessel.HasElectricalPower()
				&& Vessel.GetActuatorAuthority().MaxTorqueNm.GetAbsMax() <= 0.0)
			{
				ResetBurn(Vessel, State, true);
				State.CompletedBurn = FCosmNodeBurnOutcome{};
				State.CompletedBurn->Error = FString::Printf(
					TEXT("No attitude authority: out of power, %.0f deg off the burn direction"),
					FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Alignment, -1.0, 1.0))));
				UE_LOG(LogTemp, Warning, TEXT("CosmBurnAbort: %s"), *State.CompletedBurn->Error);
				return;
			}
			return;
		}
		State.bNodeBurnAligning = false;
	}
	if (NowSec < State.NodeBurnIgnitionTime - 0.05)
	{
		return;
	}
	if (!State.bNodeBurnIgnitionSet && !State.bNodeBurnAuto && Vessel.GetThrottle() < 0.05)
	{
		if (!State.bNodeBurnManualNotified)
		{
			State.bNodeBurnManualNotified = true;
			State.bManualThrottleHintPending = true;
		}
		return;
	}

	const UCosmOrbitSubsystem* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	FVector Position, Velocity;
	if (!Vessel.GetBodyRelativeState(Orbit->GetRootBodyHandle(), Position, Velocity))
	{
		return;
	}
	if (!State.bNodeBurnIgnitionSet)
	{
		// Ignition snapshot: the capture model predicts the burn from nominal thrust
		// and mass, so record what the ship actually has when the flame lights.
		UE_LOG(LogTemp, Display,
			TEXT("CosmBurnDiag: ignition targetDv=%.0f direction=(%.3f,%.3f,%.3f) thrust=%.0f mass=%.0f stage=%d fuel=%.0f t=%.1f"),
			State.NodeBurnTargetDv, State.NodeBurnDirection.X, State.NodeBurnDirection.Y,
			State.NodeBurnDirection.Z, Vessel.MaxThrustN, Vessel.GetWetMassKg(),
			Vessel.GetCurrentStage(), Vessel.GetCurrentStageFuelKg(),
			Vessel.GetStateUniverseTimeSec());
		State.NodeBurnStartVel = Velocity;
		if (State.NodeBurnEngineBaselineMps) { State.NodeBurnEngineBaselineMps = Vessel.GetEngineDeltaVMps(); }
		State.bNodeBurnIgnitionSet = true;
		COSM_ARCH_EVENT(TEXT("NodeBurn/Ignition"), TEXT("Node"));
	}
	const bool bMeasureThrust = State.NodeBurnEngineBaselineMps.IsSet();
	const FVector DeltaV = bMeasureThrust ? Vessel.GetEngineDeltaVMps() - *State.NodeBurnEngineBaselineMps : Velocity - State.NodeBurnStartVel;
	const double Progress = FVector::DotProduct(DeltaV, State.NodeBurnDirection);
	const double Total = DeltaV.Size();
	// Auto burns: feather the final frames so the cut-off lands on the target
	// instead of overshooting by a whole warp frame of thrust. At 4x warp and
	// 70 m/s^2 a frame delivers ~5 m/s, which is enough to throw a multi-month
	// coast off target (the legacy two-body executor has no mid-course solver).
	// The previous frame's gain predicts this frame's gain; scaling throttle by
	// remaining/gain lands the delivered delta-v within a fraction of a m/s.
	bool bFeatherCutoff = false;
	double FeatherThrottle = 1.0;
	if (State.bNodeBurnAuto && bMeasureThrust)
	{
		if (State.bNodeBurnFeatherReady && NowSec > State.NodeBurnFeatherLastSec)
		{
			const double FrameGain = FMath::Max(0.0, Progress - State.NodeBurnFeatherProgressMps);
			const double Remaining = State.NodeBurnTargetDv - Progress;
			if (FrameGain > 0.0 && Remaining > 0.0 && Remaining <= FrameGain * 1.25)
			{
				bFeatherCutoff = true;
				FeatherThrottle = FMath::Clamp(Remaining / FrameGain, 0.02, 1.0);
			}
		}
		State.NodeBurnFeatherProgressMps = Progress;
		State.NodeBurnFeatherLastSec = NowSec;
		State.bNodeBurnFeatherReady = true;
	}
	if (bFeatherCutoff)
	{
		Vessel.SetAutomationCommand({State.NodeBurnDirection, 0.0f, FeatherThrottle, FVector::ZeroVector});
	}
	else
	{
		Vessel.SetAutomationCommand({State.NodeBurnDirection, State.bNodeBurnAuto ? 1.0f : 0.0f});
	}
	const double ToleranceMps = bMeasureThrust ? FMath::Min(0.2, 0.005 * State.NodeBurnTargetDv) : 0.5;
	const bool bDelivered = Progress >= State.NodeBurnTargetDv - ToleranceMps || (!bMeasureThrust && Total >= State.NodeBurnTargetDv);
	const bool bFlameout = !CosmCheats::bInfiniteFuel && Vessel.GetVesselDefinition() && Vessel.GetCurrentStageFuelKg() <= 0.0;
	if (bDelivered || bFlameout)
	{
		UE_LOG(LogTemp, Display,
			TEXT("CosmBurnDiag: complete progress=%.1f total=%.1f delivered=%d elapsed=%.1f t=%.1f"),
			Progress, Total, bDelivered ? 1 : 0,
			Vessel.GetStateUniverseTimeSec() - State.NodeBurnIgnitionTime,
			Vessel.GetStateUniverseTimeSec());
		State.CompletedBurn = FCosmNodeBurnOutcome{MoveTemp(State.NodeBurnFollowUpStages), Progress, State.NodeBurnTargetDv, Total,
			bDelivered ? FString() : FString(TEXT("Stage propellant depleted before the requested delta-v"))};
		if (State.bHasExecutionReport)
		{
			FCosmExecutionReport& Report = State.ExecutionReport;
			const bool bStandalone = Report.TaskId == TEXT("node-burn");
			if (Report.EventLog.Num() < 32)
			{
				const TCHAR* DeviationId = bStandalone ? TEXT("delta_v_mps") : TEXT("burn_delta_v_mps");
				for (FCosmExecutionDeviation& Deviation : Report.Deviations)
				{
					if (Deviation.Id == DeviationId)
					{
						Deviation.Planned = State.NodeBurnTargetDv;
						Deviation.Actual = Progress;
						Deviation.EpochSec = NowSec;
					}
				}
				bool bHasDeviation = false;
				for (const FCosmExecutionDeviation& Deviation : Report.Deviations)
				{
					bHasDeviation |= Deviation.Id == DeviationId;
				}
				if (!bHasDeviation)
				{
					FCosmExecutionDeviation Deviation;
					Deviation.Id = DeviationId;
					Deviation.Planned = State.NodeBurnTargetDv;
					Deviation.Actual = Progress;
					Deviation.Unit = TEXT("m/s");
					Deviation.EpochSec = NowSec;
					Report.Deviations.Add(MoveTemp(Deviation));
				}
			}
			if (bStandalone)
			{
				Report.CurrentStep = 1;
				Report.ExecutionState = bDelivered ? ECosmFlightTaskState::Completed : ECosmFlightTaskState::Failed;
				Report.ConstraintStatus = bDelivered ? TEXT("within tolerance") : TEXT("propellant depleted before requested delta-v");
				Report.UpdatedEpochSec = NowSec;
			}
			if (Report.EventLog.Num() < 32)
			{
				FCosmExecutionEvent Event;
				Event.EpochSec = NowSec;
				Event.Kind = bStandalone ? (bDelivered ? TEXT("COMPLETE") : TEXT("FAILED")) : TEXT("BURN");
				Event.Text = FString::Printf(TEXT("delivered %.2f / %.2f m/s (error %+.2f m/s) in %.1f s"),
					Progress, State.NodeBurnTargetDv, Progress - State.NodeBurnTargetDv, NowSec - State.NodeBurnIgnitionTime);
				Event.bWarning = !bDelivered;
				Report.EventLog.Add(MoveTemp(Event));
			}
		}
		ResetBurn(Vessel, State, true);
		if (State.bHasExecutionReport)
		{
			State.ExecutionReport.ActualStateVersion = State.StateVersion;
		}
		COSM_ARCH_EVENT(TEXT("NodeBurn/Complete"), TEXT("Node"));
	}
}

bool UCosmFlightControlSubsystem::GetNodeBurnTiming(
	const AVessel& Vessel, const FCosmManeuverNode& Node, double& OutBurnSec, double& OutLeadSec)
{
	OutBurnSec = 0.0;
	OutLeadSec = 0.0;
	if (!Node.bValid)
	{
		return false;
	}
	const double TargetDv = Node.DeltaVMps.Size();
	if (TargetDv < 0.5)
	{
		return false;
	}
	const FCosmVesselStats& S = Vessel.GetStats();
	const int32 Stage = Vessel.GetCurrentStage();
	double ThrustN = (S.StageThrustN.IsValidIndex(Stage)
		? S.StageThrustN[Stage] : S.MaxThrustN);
	double IspSec = (S.StageIspSec.IsValidIndex(Stage)
		? S.StageIspSec[Stage] : S.IspSec);
	if (ThrustN <= 0.0)
	{
		ThrustN = Vessel.MaxThrustN;
	}
	if (IspSec <= 0.0)
	{
		IspSec = Vessel.IspSec;
	}
	if (ThrustN <= 0.0 || IspSec <= 0.0)
	{
		return false;
	}

	constexpr double G0 = 9.80665;
	const double MassKg = Vessel.GetWetMassKg();
	const double MassFlowKgSec = ThrustN / (IspSec * G0);
	if (MassFlowKgSec <= 0.0)
	{
		return false;
	}
	if (CosmCheats::bInfiniteFuel)
	{
		// Infinite fuel keeps mass constant, so the burn duration is simply
		// dv / acceleration. Do not clamp it to the nominal tank capacity:
		// the executor must budget the full burn when testing long transfers.
		const double AccelMps2 = ThrustN / MassKg;
		OutBurnSec = FMath::Clamp(
			TargetDv / FMath::Max(AccelMps2, 0.01), 0.1, 1.0e6);
		OutLeadSec = OutBurnSec * 0.5;
		return true;
	}
	// Tsiolkovsky: m1 = m0 * exp(-dV / (Isp*g0)); time = propellant / flow.
	const double FinalMassKg = MassKg * FMath::Exp(
		-TargetDv / (IspSec * G0));
	const double RequiredFuelKg = FMath::Max(MassKg - FinalMassKg, 0.0);
	const double AvailableFuelKg = FMath::Max(
		Vessel.GetCurrentStageFuelKg(), 0.0);
	const double BurnSec = FMath::Max(
		FMath::Min(RequiredFuelKg, AvailableFuelKg) / MassFlowKgSec, 0.1);
	OutBurnSec = FMath::Clamp(BurnSec, 0.1, 1.0e6);
	OutLeadSec = OutBurnSec * 0.5;
	return true;
}
