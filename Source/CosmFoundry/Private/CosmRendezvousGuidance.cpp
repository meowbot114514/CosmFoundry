#include "CosmFlightControlSubsystem.h"

#include "CosmCommandAuthority.h"
#include "CosmEncounterWindow.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmTransferPlanner.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"

namespace
{
	constexpr double CloseRangeM = 2000.0;

	bool ChoosePorts(const AVessel& Ship, const AVessel& Target, const FVector& Separation, FCosmRendezvousTask& Task)
	{
		TArray<FCosmDockingPort> ShipPorts, TargetPorts;
		Ship.GetDockingPorts(ShipPorts);
		Target.GetDockingPorts(TargetPorts);
		double Best = TNumericLimits<double>::Max();
		for (const auto& A : ShipPorts)
		{
			for (const auto& B : TargetPorts)
			{
				const double D = (Separation + Target.GetPhysicsAttitude().RotateVector(B.PositionLocalM) - Ship.GetPhysicsAttitude().RotateVector(A.PositionLocalM)).SizeSquared();
				if (A.Size == B.Size && D < Best) { Best = D; Task.Port = A.PartIndex; Task.TargetPort = B.PartIndex; }
			}
		}
		return Task.Port != INDEX_NONE;
	}

	bool MakeNode(AVessel& Ship, double Epoch, const FVector& DesiredVelocity, FCosmManeuverNode& Node)
	{
		FOrbitalElements E;
		FCosmBodyHandle Parent;
		if (!Ship.GetOrbitElements(E, Parent)) { return false; }
		const auto& Orbit = *Ship.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
		const double Now = Ship.GetStateUniverseTimeSec();
		auto Build = [&]() { return CosmTransferPlanner::BuildManeuverNode(Orbit, Node, E, Parent, Now, Epoch, CosmTransferPlanner::ENodeTimeRange::ScheduledEvent); };
		if (!Build()) { return false; }
		const FVector Delta = DesiredVelocity - Node.BaseVelRelM;
		Node.ProgradeMps = Delta | Node.Prograde;
		Node.NormalMps = Delta | Node.Normal;
		Node.RadialMps = Delta | Node.Radial;
		return Build() && Node.bResultBound && Node.DeltaVMps.Equals(Delta, 0.1);
	}
}

bool UCosmFlightControlSubsystem::StartRendezvous(AVessel& Ship, AVessel* Target, bool bDock, FString& Error)
{
	if (!CosmCommandAuthority::CanCommand(Ship))
	{
		Error = TEXT("No command link");
		return false;
	}
	const auto& Current = ReadState(&Ship);
	if (!IsValid(Target) || Target == &Ship || Ship.GetDockHost() || Target->IsDocked() || !Ship.CanOperateAfterDamage() || !Target->CanOperateAfterDamage())
	{
		Error = TEXT("Use an intact host ship and select an unattached target vessel");
		return false;
	}
	if (bDock && (Target->IsPlayerControlled() || ReadState(Target).OwnsFlightControls()))
	{
		Error = TEXT("Docking requires a passive target vessel");
		return false;
	}
	if (Current.HasGuidanceTask() || Current.HasRunningScript() || Current.bAutoTransferActive || Current.bNodeBurnActive
		|| Current.ActiveManeuverNode.bValid || Current.bWarpToTargetActive || Current.bMissionMoonEnroute || Current.bMissionReturnEnroute)
	{
		Error = TEXT("Finish or clear the current flight program");
		return false;
	}
	if (bDock && !Ship.IsRcsEnabled())
	{
		Error = TEXT("RCS is switched off - press R or click RCS ON before docking");
		return false;
	}
	FCosmRendezvousTask Task;
	Task.Body = Ship.GetVelocityReferenceBody();
	Task.TargetId = Target->GetPersistentId();
	Task.Target = Target;
	Task.bDock = bDock;
	FVector P, V, TargetP, TargetV;
	const double Now = Ship.GetStateUniverseTimeSec();
	FCosmBodyInfo Body;
	const auto& Orbit = *GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	if (Target->GetVelocityReferenceBody() != Task.Body || !Orbit.GetBodyInfo(Task.Body, Body)
		|| !Ship.GetBodyRelativeState(Task.Body, P, V) || !Target->SampleFlightState(Task.Body, Now, TargetP, TargetV)
		|| Ship.IsRestingOnGround(Body) || Target->IsRestingOnGround(Body))
	{
		Error = TEXT("Both flying vessels must share an orbital reference body");
		return false;
	}
	const FVector Separation = TargetP - P;
	if (bDock && (Separation.Size() > CloseRangeM || !Ship.HasRcs() || !ChoosePorts(Ship, *Target, Separation, Task)))
	{
		Error = TEXT("Docking requires RCS, matching ports and a target within 2 km");
		return false;
	}
	const bool bFar = Separation.SizeSquared() > FMath::Square(CloseRangeM);
	FCosmManeuverNode Departure;
	if (bFar)
	{
		FOrbitalElements From, To;
		FCosmBodyHandle Frame;
		if (!Ship.GetOrbitElements(From, Frame) || !Target->GetOrbitElements(To, Frame) || From.SemiMajorAxisM <= 0.0 || To.SemiMajorAxisM <= 0.0)
		{
			Error = TEXT("Orbital rendezvous requires two bound orbits");
			return false;
		}
		const double Period = UE_DOUBLE_TWO_PI * FMath::Sqrt(FMath::Pow(From.SemiMajorAxisM, 3.0) / Body.GM);
		CosmEncounterWindow::FSearch Bounds;
		Bounds.EarliestDepartureSec = Now + 15.0;
		Bounds.LatestDepartureSec = Now + FMath::Max(30.0, Period * 0.9);
		Bounds.MinDurationSec = Period * 0.12;
		Bounds.MaxDurationSec = Period * 0.9;
		Bounds.MinimumPeriapsisM = Body.SurfaceRadiusM + Body.AtmosphereTopM;
		CosmEncounterWindow::FWindow Window;
		if (!CosmEncounterWindow::Find(From, To, Body.GM, Bounds, Window) || !MakeNode(Ship, Window.DepartureSec, Window.DepartureVelocityMps, Departure))
		{
			Error = TEXT("No surface-clearing encounter in the next orbit");
			return false;
		}
		Task.ArrivalSec = Window.DepartureSec + Window.DurationSec;
		Task.Phase = ECosmRendezvousPhase::Departure;
		double BurnSec;
		if (Departure.DeltaVMps.Size() >= 0.5 && !BeginNodeBurn(Ship, Departure, true, true, {}, BurnSec, Error, ECosmFlightCommandSource::Rendezvous)) { return false; }
		if (Departure.DeltaVMps.Size() < 0.5) { Task.Phase = ECosmRendezvousPhase::Coast; }
	}
	else if (!Ship.HasRcs() && (Ship.MaxThrustN <= 0.0 || Ship.GetCurrentStageFuelKg() <= 0.0))
	{
		Error = TEXT("Vessel needs fueled RCS or a main engine to match velocity");
		return false;
	}
	auto& State = EditState(&Ship);
	State.CompletedBurn.Reset();
	if (State.bNodeBurnActive) { State.ActiveManeuverNode = Departure; }
	State.Rendezvous = MoveTemp(Task);
	if (bFar && WarpVessel.Get() == &Ship) { GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(MaxNodeWarpIndex); }
	RefreshWarpCap();
	return true;
}

void UCosmFlightControlSubsystem::FinishRendezvous(AVessel& Ship, FCosmVesselFlightState& State, ECosmRendezvousPhase Phase, const FString& Message)
{
	const FString Reason = Message;
	CancelNodeBurn(&Ship, true);
	State.ActiveManeuverNode = {};
	State.Rendezvous->Phase = Phase;
	State.Rendezvous->Status = Reason;
	Ship.StopRcs();
	Ship.SetSasNodeTarget(FVector::ZeroVector, false);
	Ship.SetSasMode(int32(ECosmVesselSasMode::Stability));
	if (WarpVessel.Get() == &Ship) { GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(0); }
}

void UCosmFlightControlSubsystem::CancelRendezvous(AVessel& Ship)
{
	auto* State = States.Find(&Ship);
	if (State && State->Rendezvous && State->Rendezvous->IsRunning())
	{
		FinishRendezvous(Ship, *State, ECosmRendezvousPhase::Cancelled, TEXT("Manual control"));
		RefreshWarpCap();
	}
}

void UCosmFlightControlSubsystem::AdvanceRendezvous(AVessel& Ship, FCosmVesselFlightState& State)
{
	auto& Task = *State.Rendezvous;
	auto Fail = [&](const FString& Why) { FinishRendezvous(Ship, State, ECosmRendezvousPhase::Failed, Why); };
	AVessel* Target = Task.Target.Get();
	if (!Target || Target->IsDocked() || Ship.GetDockHost() || !Ship.CanOperateAfterDamage() || !Target->CanOperateAfterDamage()
		|| (Task.bDock && Ship.IsPortOccupied(Task.Port)) || Ship.GetVelocityReferenceBody() != Task.Body || Target->GetVelocityReferenceBody() != Task.Body)
	{
		Fail(TEXT("Target lost or no longer in the same orbital frame"));
		return;
	}
	if (Task.bDock && (Target->IsPlayerControlled() || ReadState(Target).OwnsFlightControls()))
	{
		Fail(TEXT("Target vessel took control during docking"));
		return;
	}
	const double Now = Ship.GetStateUniverseTimeSec();
	if (Task.Phase == ECosmRendezvousPhase::Departure || Task.Phase == ECosmRendezvousPhase::MatchVelocity)
	{
		if (State.bNodeBurnActive) { return; }
		if (!State.CompletedBurn || !State.CompletedBurn->Error.IsEmpty()) { Fail(State.CompletedBurn ? State.CompletedBurn->Error : TEXT("Maneuver interrupted")); return; }
		State.CompletedBurn.Reset();
		State.ActiveManeuverNode = {};
		Task.Phase = Task.Phase == ECosmRendezvousPhase::Departure ? ECosmRendezvousPhase::Coast : ECosmRendezvousPhase::Approach;
	}
	if (Task.Phase == ECosmRendezvousPhase::Coast)
	{
		if (!Ship.IsOnRails()) { Ship.ToggleManual(); }
		// Arm the velocity match from the measured post-burn conic. The finite-burn executor owns the coast to ignition.
		FOrbitalElements E;
		FCosmBodyHandle Frame;
		FCosmBodyInfo Body;
		CosmKepler::FOrbitalState AtArrival;
		if (!Target->GetOrbitElements(E, Frame) || !GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Task.Body, Body)
			|| !CosmKepler::SolveState(E, Body.GM, Task.ArrivalSec, AtArrival)) { Fail(TEXT("Target orbit unavailable")); return; }
		FCosmManeuverNode Match;
		if (!MakeNode(Ship, Task.ArrivalSec, AtArrival.VelMps, Match)) { Fail(TEXT("Arrival maneuver unavailable")); return; }
		if (Match.DeltaVMps.Size() < 0.5)
		{
			if (Now < Task.ArrivalSec - 3.0) { return; }
			Task.Phase = ECosmRendezvousPhase::Approach;
		}
		else
		{
			double Duration;
			FString Error;
			if (!BeginNodeBurn(Ship, Match, true, true, {}, Duration, Error, ECosmFlightCommandSource::Rendezvous)) { Fail(Error); return; }
			State.ActiveManeuverNode = Match;
			Task.Phase = ECosmRendezvousPhase::MatchVelocity;
			if (WarpVessel.Get() == &Ship) { GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(MaxNodeWarpIndex); }
			return;
		}
	}
	if (WarpVessel.Get() == &Ship) { GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(0); }
	if (Ship.IsOnRails()) { Ship.ToggleManual(); }
	FVector P, V, TargetP, TargetV;
	if (!Ship.GetBodyRelativeState(Task.Body, P, V) || !Target->SampleFlightState(Task.Body, Now, TargetP, TargetV)) { return; }
	const FVector Separation = TargetP - P;
	const FVector RelativeVelocity = V - TargetV;
	const FVector TargetUp = TargetP.GetSafeNormal();
	FVector Goal = Separation + TargetUp * FMath::Max(30.0, Ship.GetGroundContactClearanceM() + Target->GetGroundContactClearanceM() + 8.0);
	if (Task.bDock)
	{
		FCosmDockingPort A, B;
		if (!CosmDocking::ReadPort(Ship.GetVesselDefinition(), Ship.GetCurrentStage(), Task.Port, A)
			|| !CosmDocking::ReadPort(Target->GetVesselDefinition(), Target->GetCurrentStage(), Task.TargetPort, B))
		{
			Fail(TEXT("A selected docking port is no longer attached"));
			return;
		}
		const FVector Face = Target->GetPhysicsAttitude().RotateVector(B.NormalLocal);
		const FVector PortDelta = Separation + Target->GetPhysicsAttitude().RotateVector(B.PositionLocalM) - Ship.GetPhysicsAttitude().RotateVector(A.PositionLocalM);
		const double Alignment = Ship.GetPhysicsAttitude().RotateVector(A.NormalLocal) | -Face;
		const double StandOff = FMath::Max(4.0, A.PositionLocalM.Size() + B.PositionLocalM.Size() + 2.0);
		const FVector Approach = PortDelta + StandOff * Face;
		if (Task.Phase == ECosmRendezvousPhase::Approach && Approach.Size() < 0.6 && Alignment > 0.998 && RelativeVelocity.Size() < 0.35) { Task.Phase = ECosmRendezvousPhase::Closing; }
		if (Task.Phase == ECosmRendezvousPhase::Closing && (Alignment < 0.99 || FVector::VectorPlaneProject(PortDelta, Face).Size() > 1.0)) { Task.Phase = ECosmRendezvousPhase::Approach; }
		Goal = Task.Phase == ECosmRendezvousPhase::Closing ? PortDelta : Approach;
		if (Task.Phase == ECosmRendezvousPhase::Closing && Goal.Size() < 0.4)
		{
			FString Error;
			if (Ship.TryDock(*Target, Task.Port, Task.TargetPort, Error))
			{
				FinishRendezvous(Ship, State, ECosmRendezvousPhase::Complete, TEXT("Ports latched"));
				return;
			}
		}
		if (Ship.GetSasMode() != ECosmVesselSasMode::Node) { Ship.SetSasMode(int32(ECosmVesselSasMode::Node)); }
		Ship.SetAutomationCommand({-Face, 0.0f, 0.0, A.NormalLocal});
	}
	else if (Goal.Size() <= 2.0 && RelativeVelocity.Size() < 0.4)
	{
		FinishRendezvous(Ship, State, ECosmRendezvousPhase::Complete, TEXT("Station keeping position reached"));
		return;
	}
	if (Task.bDock && !Ship.IsRcsEnabled())
	{
		Fail(TEXT("RCS switched off during approach"));
		return;
	}
	if (Ship.GetRcsRemainingSec() > 0.0) { return; }
	const double MainAccel = Ship.GetCurrentStageFuelKg() > 0.0 ? Ship.MaxThrustN / Ship.GetWetMassKg() : 0.0;
	const double SpeedLimit = Task.Phase == ECosmRendezvousPhase::Closing ? 0.28 : 40.0;
	const FVector Toward = Goal.GetSafeNormal();
	const double RcsAuthority = Ship.GetRcsAuthority(Toward);
	const double Authority = Task.bDock || RcsAuthority > 0.0 ? RcsAuthority : MainAccel;
	const double DesiredSpeed = FMath::Min3(Goal.Size() * 0.3, SpeedLimit, FMath::Sqrt(Goal.Size() * FMath::Max(0.1, Authority) * 0.5));
	const FVector Delta = Toward * DesiredSpeed - RelativeVelocity;
	const FVector Dir = Delta.GetSafeNormal();
	const double Thrust = Ship.GetRcsAuthority(Dir);
	if (Thrust > 0.0 || Task.bDock)
	{
		if (!Task.bDock) { Ship.SetAutomationCommand({}); }
		Ship.CutThrottle();
		if (Delta.IsNearlyZero(0.01)) { return; }
		if (Thrust > 0.0 && Ship.RequestRcsPulse(
			Ship.GetPhysicsAttitude().UnrotateVector(Dir) * FMath::Min(1.0, Delta.Size() / Thrust), 0.18, true))
		{
			return;
		}
		if (Task.bDock)
		{
			Fail(TEXT("Insufficient fueled RCS on the required axis"));
			return;
		}
	}
	if (MainAccel <= 0.0) { Fail(TEXT("Propellant depleted during relative approach")); return; }
	const double Alignment = Ship.GetPhysicsUpVector() | Dir;
	if (Ship.GetSasMode() != ECosmVesselSasMode::Node) { Ship.SetSasMode(int32(ECosmVesselSasMode::Node)); }
	Ship.SetAutomationCommand({Dir, 0.0f, Alignment > 0.97 ? FMath::Min(1.0, Delta.Size() / MainAccel) : 0.0});
}
