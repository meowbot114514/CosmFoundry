#include "CosmFlightCheckpoint.h"

#include "Algo/AllOf.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmMonitorSubsystem.h"
#include "CosmFlightRecorderSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"

namespace
{
	bool HasProgram(const FCosmVesselFlightState& S)
	{
		return S.ActiveManeuverNode.bValid || !S.ManeuverNodeChain.IsEmpty() || S.bNodeBurnActive
			|| S.CompletedBurn.IsSet() || S.bAutoTransferActive || S.ActiveTransferPlan.bValid
			|| S.bWarpToTargetActive || S.bMissionMoonEnroute || S.bMissionReturnEnroute || S.MoonMissionPhase != 0
			|| S.Mission.IsSet() || S.Landing.IsSet() || S.Ascent.IsSet() || S.Rendezvous.IsSet();
	}

	// Manual flight retains actuator state and angular momentum between ticks.
	// Held keys and virtual axes are transient inputs, outside the checkpoint.
	bool HasPersistentSteering(const FCosmVesselSteeringState& Steering)
	{
		return Steering.Throttle != 0.0 || Steering.SasMode != uint8(ECosmVesselSasMode::Off)
			|| !Steering.ManualAngularVelocityLocalRad.IsZero()
			|| Steering.RcsRemainingSec > 0.0 || !Steering.bBalanceRcs || !Steering.bRcsEnabled
			|| !Steering.GimbalDeflectionRad.IsNearlyZero(1.0e-9)
			|| !Steering.WheelMomentumNms.IsNearlyZero(1.0e-6);
	}

	bool VisitBodyReferences(FCosmVesselFlightState& S, TFunctionRef<bool(FCosmBodyHandle&)> Visit)
	{
		auto Nodes = [&Visit](TArray<FCosmManeuverNode>& List)
		{
			for (FCosmManeuverNode& Node : List)
			{
				if (!Visit(Node.ParentBody)) { return false; }
			}
			return true;
		};
		for (FCosmTransferRouteStep& Leg : S.ActiveRoute)
		{
			if (!Visit(Leg.OriginBody) || !Visit(Leg.CenterBody) || !Visit(Leg.TargetBody)) { return false; }
		}
		FCosmTransferPlan& Plan = S.ActiveTransferPlan;
		if (S.Landing && !Visit(S.Landing->Body)) { return false; }
		if (S.Ascent && !Visit(S.Ascent->Body)) { return false; }
		if (S.Rendezvous && !Visit(S.Rendezvous->Body)) { return false; }
		return Visit(Plan.OriginBody) && Visit(Plan.CenterBody) && Visit(Plan.TargetBody)
			&& Visit(S.AutoTransferTarget) && Visit(S.RouteEscapeBody) && Visit(S.NodeBaseOverrideParent)
			&& Visit(S.ActiveManeuverNode.ParentBody) && Nodes(S.ManeuverNodeChain) && Nodes(S.NodeBurnFollowUpStages)
			&& (!S.CompletedBurn.IsSet() || Nodes(S.CompletedBurn->FollowUpStages));
	}

	bool ValidOrbit(const FOrbitalElements& E)
	{
		return FMath::IsFinite(E.SemiMajorAxisM) && FMath::IsFinite(E.Eccentricity)
			&& FMath::IsFinite(E.InclinationDeg) && FMath::IsFinite(E.AscendingNodeDeg)
			&& FMath::IsFinite(E.ArgPeriapsisDeg) && FMath::IsFinite(E.MeanAnomalyAtEpoch) && FMath::IsFinite(E.EpochTimeSec)
			&& ((E.SemiMajorAxisM > 0.0 && E.Eccentricity >= 0.0 && E.Eccentricity < 1.0)
				|| (E.SemiMajorAxisM < 0.0 && E.Eccentricity > 1.0));
	}

	bool ValidNode(const FCosmManeuverNode& N)
	{
		return N.bValid && N.ParentBody.IsValid() && ValidOrbit(N.BaseElements)
			&& (!N.bResultBound || ValidOrbit(N.ResultElements))
			&& FMath::IsFinite(N.NodeTimeSec) && FMath::IsFinite(N.CreatedTimeSec) && FMath::IsFinite(N.PeriodSec)
			&& FMath::IsFinite(N.ProgradeMps) && FMath::IsFinite(N.NormalMps) && FMath::IsFinite(N.RadialMps)
			&& !N.BasePosRelM.ContainsNaN() && !N.BaseVelRelM.ContainsNaN() && !N.DeltaVMps.ContainsNaN()
			&& !N.Prograde.ContainsNaN() && !N.Normal.ContainsNaN() && !N.Radial.ContainsNaN()
			&& !N.ResultPosRelM.ContainsNaN() && !N.ResultVelRelM.ContainsNaN();
	}

	bool ValidProgram(const FCosmVesselFlightState& S)
	{
		if (S.Ascent && (!S.Ascent->Body.IsValid() || !FMath::IsFinite(S.Ascent->StartTimeSec)
			|| !FMath::IsFinite(S.Ascent->PadRadiusM) || S.Ascent->PadRadiusM < 1.0
			|| S.Ascent->PlaneNormal.ContainsNaN() || !S.Ascent->PlaneNormal.IsNormalized()
			|| S.Ascent->Phase > ECosmAscentPhase::Cancelled
			|| S.Ascent->Mode > ECosmAscentGuidanceMode::Circularize
			|| !FMath::IsFinite(S.Ascent->ModeStartTimeSec) || !FMath::IsFinite(S.Ascent->TargetAltitudeM)
			|| S.Ascent->TargetAltitudeM < 0.0
			|| !FMath::IsFinite(S.Ascent->MaxDynamicPressurePa) || !FMath::IsFinite(S.Ascent->MaxAccelerationG)
			|| !FMath::IsFinite(S.Ascent->LastThrottle) || !FMath::IsFinite(S.Ascent->LastTelemetryTimeSec)
			|| !FMath::IsFinite(S.Ascent->MaxDynamicPressureTimeSec) || !FMath::IsFinite(S.Ascent->MaxAccelerationTimeSec)
			|| !FMath::IsFinite(S.Ascent->MaxAngleOfAttackDeg) || !FMath::IsFinite(S.Ascent->MaxAngleOfAttackTimeSec)
			|| !FMath::IsFinite(S.Ascent->MaxQAlphaPaDeg) || !FMath::IsFinite(S.Ascent->MaxQAlphaTimeSec)
			|| !FMath::IsFinite(S.Ascent->IdealDeltaVMps) || !FMath::IsFinite(S.Ascent->GravityLossMps)
			|| !FMath::IsFinite(S.Ascent->DragLossMps) || !FMath::IsFinite(S.Ascent->SteeringLossMps)
			|| !FMath::IsFinite(S.Ascent->LastLossTimeSec) || !FMath::IsFinite(S.Ascent->LastProfileSampleSec)
			|| !FMath::IsFinite(S.Ascent->FinalPeriapsisAltM) || !FMath::IsFinite(S.Ascent->FinalApoapsisAltM)
			|| !FMath::IsFinite(S.Ascent->FinalEccentricity) || !FMath::IsFinite(S.Ascent->OrbitAltitudeErrorM)
			|| S.Ascent->AltitudeProfile.Num() > 2048 || S.Ascent->ModeEvents.Num() > 32
			|| (S.Ascent->IsRunning() && (S.bAutoTransferActive || S.bNodeBurnActive || S.HasRunningScript()
				|| S.bMissionMoonEnroute || S.bMissionReturnEnroute || S.bWarpToTargetActive || S.ActiveManeuverNode.bValid
				|| (S.Landing && S.Landing->IsRunning()) || (S.Rendezvous && S.Rendezvous->IsRunning()))))) { return false; }
		if (S.Rendezvous && (!S.Rendezvous->Body.IsValid() || !S.Rendezvous->TargetId.IsValid() || !FMath::IsFinite(S.Rendezvous->ArrivalSec)
			|| S.Rendezvous->Phase > ECosmRendezvousPhase::Cancelled || (S.Rendezvous->bDock && (S.Rendezvous->Port < 0 || S.Rendezvous->TargetPort < 0))
			|| (S.Rendezvous->IsRunning() && (S.bAutoTransferActive || S.HasRunningScript() || (S.Landing && S.Landing->IsRunning()))))) { return false; }
		if (S.Landing && (!S.Landing->Body.IsValid() || !S.Landing->TargetDirection.IsNormalized() || S.Landing->TargetDirection.ContainsNaN()
			|| !FMath::IsFinite(S.Landing->SiteRadiusM) || S.Landing->SiteRadiusM < 0.0
			|| !FMath::IsFinite(S.Landing->ApproachTimeSec) || !FMath::IsFinite(S.Landing->MissDistanceM) || S.Landing->ContactVelocityMps.ContainsNaN()
			|| S.Landing->Phase > ECosmLandingPhase::Failed || (S.Landing->IsRunning() && (S.bAutoTransferActive || S.bNodeBurnActive || S.HasRunningScript())))) { return false; }
		const int32 NodeCount = S.ManeuverNodeChain.Num() + int32(S.ActiveManeuverNode.bValid);
		if (S.SelectedManeuverStage < 0 || S.SelectedManeuverStage >= FMath::Max(NodeCount, 1)
			|| (S.ActiveManeuverNode.bValid && !ValidNode(S.ActiveManeuverNode))
			|| !Algo::AllOf(S.ManeuverNodeChain, ValidNode) || !Algo::AllOf(S.NodeBurnFollowUpStages, ValidNode)
			|| (S.bNodeBaseOverride && (!S.NodeBaseOverrideParent.IsValid() || !ValidOrbit(S.NodeBaseOverrideElements))))
		{
			return false;
		}
		if (S.CompletedBurn && (!Algo::AllOf(S.CompletedBurn->FollowUpStages, ValidNode)
			|| !FMath::IsFinite(S.CompletedBurn->ProgressMps) || !FMath::IsFinite(S.CompletedBurn->TargetMps)
			|| !FMath::IsFinite(S.CompletedBurn->TotalMps) || S.bNodeBurnActive))
		{
			return false;
		}
		if (S.bNodeBurnActive && (!FMath::IsFinite(S.NodeBurnTargetDv) || S.NodeBurnTargetDv <= 0.0
			|| !FMath::IsFinite(S.NodeBurnIgnitionTime) || S.NodeBurnStartVel.ContainsNaN()
			|| !FMath::IsFinite(S.NodeBurnFeatherProgressMps) || !FMath::IsFinite(S.NodeBurnFeatherLastSec)
			|| (S.NodeBurnEngineBaselineMps && S.NodeBurnEngineBaselineMps->ContainsNaN())
			|| S.NodeBurnDirection.ContainsNaN() || !S.NodeBurnDirection.IsNormalized()))
		{
			return false;
		}
		const FCosmTransferPlan& P = S.ActiveTransferPlan;
		if (P.bValid && (!P.CenterBody.IsValid() || !P.TargetBody.IsValid() || (P.bEscapeOrigin && !P.OriginBody.IsValid())
			|| !FMath::IsFinite(P.CreatedTimeSec) || !FMath::IsFinite(P.DepartureTimeSec) || !FMath::IsFinite(P.ArrivalTimeSec)
			|| !FMath::IsFinite(P.CenterGM) || !FMath::IsFinite(P.TimeToWindowSec) || !FMath::IsFinite(P.OriginRadiusM)
			|| !FMath::IsFinite(P.TargetRadiusM) || !FMath::IsFinite(P.TransferSemiMajorM) || !FMath::IsFinite(P.TransferEccentricity)
			|| !FMath::IsFinite(P.TransferParameterM) || !FMath::IsFinite(P.StartTrueAnomalyRad) || !FMath::IsFinite(P.EndTrueAnomalyRad)
			|| !FMath::IsFinite(P.PhaseAngleDeg) || !FMath::IsFinite(P.RequiredPhaseDeg) || !FMath::IsFinite(P.VInfMps)
			|| !FMath::IsFinite(P.DepartureDeltaVMps) || !FMath::IsFinite(P.CaptureDeltaVMps) || !FMath::IsFinite(P.ParkingAltitudeM)
			|| !FMath::IsFinite(P.TransferDurationSec) || !FMath::IsFinite(P.DeltaVMps)
			|| P.DepartureRelM.ContainsNaN() || P.DepartureRelVelMps.ContainsNaN()
			|| P.ArrivalRelM.ContainsNaN() || P.PlaneP.ContainsNaN() || P.PlaneQ.ContainsNaN() || P.PlaneNormal.ContainsNaN()))
		{
			return false;
		}
		const bool bValidRoute = Algo::AllOf(S.ActiveRoute, [](const FCosmTransferRouteStep& Step)
		{
			return Step.Kind <= ECosmTransferLegKind::ParentReturn && Step.CenterBody.IsValid()
				&& Step.OriginBody.IsValid() && Step.TargetBody.IsValid();
		});
		return bValidRoute && S.ActiveRouteStep >= 0 && S.ActiveRouteStep <= S.ActiveRoute.Num()
			&& S.AutoTransferPhase <= 6 && S.MoonMissionPhase <= 5
			&& (!S.bAutoTransferActive || S.AutoTransferTarget.IsValid())
			&& FMath::IsFinite(S.WarpTargetSec) && FMath::IsFinite(S.RouteLegArrivalTimeSec)
			&& FMath::IsFinite(S.MoonMissionTargetPeM) && FMath::IsFinite(S.MoonSoiEntrySec)
			&& FMath::IsFinite(S.AutoSoiEntrySec) && FMath::IsFinite(S.AutoManualRetrySec) && FMath::IsFinite(S.RouteEscapeClearM)
			&& FMath::IsFinite(S.AutoTransferPhaseStartSec) && FMath::IsFinite(S.MoonMissionPhaseStartSec);
	}
}

bool FCosmFlightCheckpoint::Capture(const FCosmVesselFlightState& State, const UCosmOrbitSubsystem& Orbit, FString& Error)
{
	Program = State;
	BodyNames.Reset();
	return VisitBodyReferences(Program, [&](FCosmBodyHandle& Ref)
	{
		if (!Ref.IsValid()) { return true; }
		FCosmBodyInfo Body;
		if (!Orbit.GetBodyInfo(Ref, Body) || Body.Name.IsNone())
		{
			Error = TEXT("Flight program references an unregistered body");
			return false;
		}
		Ref.Handle = BodyNames.AddUnique(Body.Name) + 1;
		return true;
	});
}

bool FCosmFlightCheckpoint::Resolve(const TMap<FName, FCosmBodyHandle>& Bodies, FCosmVesselFlightState& Out, FString& Error) const
{
	Out = Program;
	if (Out.Mission && !Out.Mission->Bind(Bodies, Error)) { return false; }
	if (!VisitBodyReferences(Out, [&](FCosmBodyHandle& Ref)
	{
		if (!Ref.IsValid()) { return true; }
		if (Ref.Handle > 0 && Ref.Handle <= BodyNames.Num())
		{
			if (const FCosmBodyHandle* Found = Bodies.Find(BodyNames[Ref.Handle - 1]))
			{
				Ref = *Found;
				return true;
			}
		}
		Error = FString::Printf(TEXT("Unknown flight program body for vessel %s"), *VesselId.ToString());
		return false;
	}))
	{
		return false;
	}
	if ((!HasProgram(Out) && !HasPersistentSteering(Steering)) || !ValidProgram(Out) || Steering.SasMode > uint8(ECosmVesselSasMode::AntiTarget)
		|| !FMath::IsFinite(Steering.RcsRemainingSec) || Steering.RcsRemainingSec < 0.0
		|| Steering.RcsTranslation.ContainsNaN() || Steering.RcsTranslation.SizeSquared() > 1.000001
		|| !FMath::IsFinite(Steering.Throttle) || Steering.Throttle < 0.0 || Steering.Throttle > 1.0
		|| !FMath::IsFinite(Steering.GuidanceThrottleAxis) || FMath::Abs(Steering.GuidanceThrottleAxis) > 1.0f
		|| (Steering.GuidanceThrottleTarget && (!FMath::IsFinite(*Steering.GuidanceThrottleTarget) || *Steering.GuidanceThrottleTarget < 0.0 || *Steering.GuidanceThrottleTarget > 1.0))
		|| Steering.GuidanceAlignmentAxis.ContainsNaN() || (!Steering.GuidanceAlignmentAxis.IsNearlyZero() && !Steering.GuidanceAlignmentAxis.IsNormalized())
		|| Steering.GuidanceDirection.ContainsNaN() || Steering.EngineDeltaVMps.ContainsNaN() || Steering.ManualAngularVelocityLocalRad.ContainsNaN()
		|| Steering.GimbalDeflectionRad.ContainsNaN() || Steering.WheelMomentumNms.ContainsNaN()
		|| Steering.SasHoldRotation.ContainsNaN() || Steering.SasNodeDirection.ContainsNaN()
		|| !ValidJointDamage(JointDamage, JointDamageEnvelope))
	{
		Error = FString::Printf(TEXT("Invalid flight program for vessel %s"), *VesselId.ToString());
		return false;
	}
	return true;
}

bool FCosmFlightCheckpoint::ValidJointDamage(const TArray<double>& Damage, const TArray<double>& Envelope)
{
	if (Damage.Num() != Envelope.Num())
	{
		return false;
	}
	for (const double Value : Damage)
	{
		if (!FMath::IsFinite(Value) || Value < 0.0 || Value > 1.0)
		{
			return false;
		}
	}
	for (const double Value : Envelope)
	{
		if (!FMath::IsFinite(Value) || Value < 0.0)
		{
			return false;
		}
	}
	return true;
}

bool UCosmFlightControlSubsystem::ShouldRetainActor(AVessel& Vessel) const
{
	if (HasProgram(ReadState(&Vessel))) { return true; }
	if (const auto* Monitor = GetWorld()->GetSubsystem<UCosmMonitorSubsystem>())
	{
		const FGuid Id = Vessel.GetPersistentId();
		for (const auto& Task : Monitor->Runtime.Tasks)
		{
			if (Task.bDockingPair && Task.Status == CosmObjectives::EStatus::Running
				&& (Id == Task.DockHostId || Id == Task.DockGuestId)) { return true; }
		}
	}
	const auto* Recorder = GetWorld()->GetSubsystem<UCosmFlightRecorderSubsystem>();
	const FCosmFlightLog* Log = Recorder ? Recorder->Find(Vessel.GetPersistentId()) : nullptr;
	if (Log && Log->bRecording) { return true; }
	for (const auto& Entry : States)
	{
		const auto& Task = Entry.Value.Rendezvous;
		if (Task && Task->IsRunning() && Task->Target.Get() == &Vessel) { return true; }
	}
	return false;
}

bool UCosmFlightControlSubsystem::CaptureProgram(AVessel& Vessel, TArray<FCosmFlightCheckpoint>& Programs, FString& Error) const
{
	const FCosmVesselFlightState& State = ReadState(&Vessel);
	const FCosmVesselSteeringState Steering = Vessel.CaptureSteeringState();
	if (!HasProgram(State) && !HasPersistentSteering(Steering)) { return true; }
	FCosmFlightCheckpoint Checkpoint;
	Checkpoint.VesselId = Vessel.GetPersistentId();
	Checkpoint.Steering = Steering;
	Checkpoint.JointDamage = Vessel.CaptureJointDamageArray();
	Checkpoint.JointDamageEnvelope = Vessel.CaptureJointDamageEnvelopeArray();
	if (!Checkpoint.Capture(State, *GetWorld()->GetSubsystem<UCosmOrbitSubsystem>(), Error)) { return false; }
	Programs.Add(MoveTemp(Checkpoint));
	return true;
}

void UCosmFlightControlSubsystem::ResetProgramsForLoad()
{
	for (auto& Entry : States)
	{
		if (AVessel* Ship = Entry.Key.Get())
		{
			Ship->OnTerrainContact.RemoveAll(this);
			if (Entry.Value.bNodeBurnActive || Entry.Value.bAutoTransferActive) { ResetBurn(*Ship, Entry.Value, true); }
			if (Entry.Value.bWarpPointMass) { Ship->SetDeepSpacePointMass(false); }
		}
	}
	States.Reset();
	UnboundState = {};
}

void UCosmFlightControlSubsystem::RestoreProgram(AVessel& Vessel, FCosmVesselFlightState&& Program,
	const FCosmVesselSteeringState& Steering)
{
	RestoreProgram(Vessel, MoveTemp(Program), Steering, TArray<double>(), TArray<double>());
}

void UCosmFlightControlSubsystem::RestoreProgram(AVessel& Vessel, FCosmVesselFlightState&& Program,
	const FCosmVesselSteeringState& Steering,
	const TArray<double>& JointDamage, const TArray<double>& JointDamageEnvelope)
{
	Vessel.RestoreSteeringState(Steering);
	Vessel.SetDeepSpacePointMass(Program.bWarpPointMass);
	if (Program.Landing && Program.Landing->IsRunning()) { Vessel.OnTerrainContact.AddUObject(this, &ThisClass::OnLandingContact); }
	EditState(&Vessel) = MoveTemp(Program);
	if (!JointDamage.IsEmpty() || !JointDamageEnvelope.IsEmpty())
	{
		if (!Vessel.RestoreJointDamageArrays(JointDamage, JointDamageEnvelope))
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmDamage: %s ignored checkpoint joint damage (%d/%d)"),
				*Vessel.GetName(), JointDamage.Num(), JointDamageEnvelope.Num());
		}
	}
}
