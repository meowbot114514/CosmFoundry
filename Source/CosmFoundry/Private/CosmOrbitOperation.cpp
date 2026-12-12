#include "CosmOrbitOperation.h"

#include "CosmCommandAuthority.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmTransferPlanner.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"

namespace
{
	bool BuildOperation(const UCosmOrbitSubsystem& Orbit, const FOrbitalElements& Base, const FCosmBodyInfo& Body,
		double StartSec, double EarliestSec, ECosmOrbitOperation Op, double Target, FCosmManeuverNode& Out, FString& Error)
	{
		if (Base.SemiMajorAxisM <= 0.0 || Base.Eccentricity < 0.0 || Base.Eccentricity >= 1.0 || !FMath::IsFinite(Target))
		{
			Error = TEXT("This operation requires a bound orbit and finite target");
			return false;
		}
		const bool bPlaneChange = Op == ECosmOrbitOperation::SetInclination;
		const bool bAtApoapsis = Op == ECosmOrbitOperation::CircularizeAtApoapsis || Op == ECosmOrbitOperation::SetPeriapsis;
		bool bAscending = true;
		const double Anomaly = bPlaneChange ? -FMath::DegreesToRadians(Base.ArgPeriapsisDeg) : (bAtApoapsis ? UE_DOUBLE_PI : 0.0);
		double EpochSec;
		if (!CosmKepler::NextTrueAnomalyTime(Base, Body.GM, Anomaly, EarliestSec, EpochSec))
		{
			Error = TEXT("Cannot determine next orbital crossing");
			return false;
		}
		if (bPlaneChange)
		{
			if (Target < 0.0 || Target > 180.0) { Error = TEXT("Inclination must be between 0 and 180 degrees"); return false; }
			double DescendingSec;
			if (CosmKepler::NextTrueAnomalyTime(Base, Body.GM, Anomaly + UE_DOUBLE_PI, EarliestSec, DescendingSec) && DescendingSec < EpochSec)
			{
				EpochSec = DescendingSec;
				bAscending = false;
			}
		}
		Out = {};
		if (!CosmTransferPlanner::BuildManeuverNode(Orbit, Out, Base, Body.Handle, StartSec, EpochSec)
			|| !FMath::IsNearlyEqual(Out.NodeTimeSec, EpochSec, 1.e-4))
		{
			Error = TEXT("Orbital crossing exceeds this node's planning range");
			return false;
		}
		const double RadiusM = Out.BasePosRelM.Size();
		const FVector Radial = Out.BasePosRelM.GetSafeNormal();
		FVector Velocity;
		if (bPlaneChange)
		{
			const double Turn = (bAscending ? 1.0 : -1.0) * (Target - Base.InclinationDeg);
			Velocity = FQuat(Radial, FMath::DegreesToRadians(Turn)).RotateVector(Out.BaseVelRelM);
		}
		else
		{
			const bool bSetApsis = Op == ECosmOrbitOperation::SetApoapsis || Op == ECosmOrbitOperation::SetPeriapsis;
			const double OppositeM = bSetApsis ? Body.SurfaceRadiusM + Target : RadiusM;
			if ((bSetApsis && Target < 0.0) || (bAtApoapsis && OppositeM > RadiusM + 0.01)
				|| (!bAtApoapsis && OppositeM < RadiusM - 0.01) || (Body.SOIRadiusM > 0.0 && OppositeM >= Body.SOIRadiusM))
			{
				Error = TEXT("Requested apsis must clear the surface, stay inside the SOI and lie on the correct side of the burn");
				return false;
			}
			const double NewA = 0.5 * (RadiusM + OppositeM);
			Velocity = FVector::CrossProduct(Out.Normal, Radial) * FMath::Sqrt(Body.GM * (2.0 / RadiusM - 1.0 / NewA));
		}
		const FVector Delta = Velocity - Out.BaseVelRelM;
		if (Delta.Size() < 0.5) { Error = TEXT("Orbit already satisfies the target within the node burn tolerance"); return false; }
		Out.ProgradeMps = Delta | Out.Prograde;
		Out.NormalMps = Delta | Out.Normal;
		Out.RadialMps = Delta | Out.Radial;
		if (!CosmTransferPlanner::BuildManeuverNode(Orbit, Out, Base, Body.Handle, StartSec, EpochSec)
			|| !Out.bResultBound || !Out.DeltaVMps.Equals(Delta, 0.01))
		{
			Error = TEXT("Requested burn exceeds node limits");
			return false;
		}
		return true;
	}
}

bool UCosmFlightControlSubsystem::QueueOrbitOperation(AVessel& Vessel, ECosmOrbitOperation Operation, double Target, FString& Result,
	ECosmFlightCommandSource Source)
{
	if (Source == ECosmFlightCommandSource::Pilot && !CosmCommandAuthority::CanCommand(Vessel))
	{
		Result = TEXT("No command link");
		return false;
	}
	const FCosmVesselFlightState& Current = ReadState(&Vessel);
	if (Current.HasGuidanceTask() || Current.bNodeBurnActive || Current.bAutoTransferActive || Current.CompletedBurn || Current.bWarpToTargetActive
		|| (Source != ECosmFlightCommandSource::Script && Current.HasRunningScript()))
	{
		Result = TEXT("Finish or cancel the active flight command before adding a maneuver");
		return false;
	}
	if (Current.ManeuverNodeChain.Num() >= 8) { Result = TEXT("The maneuver queue is full"); return false; }
	const auto& Orbit = *GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	const double Now = GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
	const auto& Last = Current.ActiveManeuverNode;
	FOrbitalElements Base;
	FCosmBodyHandle Parent;
	double StartSec = Now;
	if (Last.bValid)
	{
		if (!Last.bResultBound || Last.NodeTimeSec <= Now) { Result = TEXT("Clear expired or unbound nodes before extending the plan"); return false; }
		Base = Last.ResultElements;
		Parent = Last.ParentBody;
		StartSec = Last.NodeTimeSec;
	}
	else if (!Vessel.GetOrbitElements(Base, Parent)) { Result = TEXT("Vessel has no current orbit"); return false; }
	FCosmBodyInfo Body;
	if (!Orbit.GetBodyInfo(Parent, Body)) { Result = TEXT("Reference body unavailable"); return false; }
	FCosmManeuverNode Node;
	if (!BuildOperation(Orbit, Base, Body, StartSec, StartSec + 6.0, Operation, Target, Node, Result)) { return false; }
	double BurnSec, LeadSec;
	if (GetNodeBurnTiming(Vessel, Node, BurnSec, LeadSec) && Node.NodeTimeSec - LeadSec < StartSec + 2.0)
	{
		if (!BuildOperation(Orbit, Base, Body, StartSec, StartSec + LeadSec + 2.0, Operation, Target, Node, Result)) { return false; }
	}
	Node.CreatedTimeSec = Now;
	FCosmVesselFlightState& State = EditState(&Vessel);
	if (State.ActiveManeuverNode.bValid)
	{
		State.NodeBaseOverrideElements = Base;
		State.NodeBaseOverrideParent = Parent;
		State.ManeuverNodeChain.Add(State.ActiveManeuverNode);
	}
	State.bNodeBaseOverride = !State.ManeuverNodeChain.IsEmpty();
	State.SelectedManeuverStage = State.ManeuverNodeChain.Num();
	Result = Node.Status;
	State.ActiveManeuverNode = MoveTemp(Node);
	return true;
}
