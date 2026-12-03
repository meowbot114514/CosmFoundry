#include "CosmFlightControlSubsystem.h"

#include "CosmArchTrace.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"

void UCosmFlightControlSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UCosmOrbitSubsystem>();
	UCosmTimeSubsystem* Time = Collection.InitializeDependency<UCosmTimeSubsystem>();
	Time->OnStepAdvanced().AddUObject(this, &UCosmFlightControlSubsystem::AdvanceBurns);
}

void UCosmFlightControlSubsystem::Deinitialize()
{
	if (UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>())
	{
		Time->OnStepAdvanced().RemoveAll(this);
	}
	States.Reset();
	Super::Deinitialize();
}

FCosmVesselFlightState& UCosmFlightControlSubsystem::EditState(AVessel* Vessel)
{
	return Vessel ? States.FindOrAdd(Vessel) : UnboundState;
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

void UCosmFlightControlSubsystem::CancelNodeBurn(AVessel* Vessel, bool bCutThrottle)
{
	if (Vessel)
	{
		if (FCosmVesselFlightState* State = States.Find(Vessel))
		{
			ResetBurn(*Vessel, *State, bCutThrottle);
			State->CompletedBurn.Reset();
		}
	}
}

void UCosmFlightControlSubsystem::ResetBurn(AVessel& Vessel, FCosmVesselFlightState& State, bool bCutThrottle)
{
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
	State.bManualThrottleHintPending = false;
	State.NodeBurnFollowUpStages.Reset();
}

void UCosmFlightControlSubsystem::AdvanceBurns(const FCosmSimulationStep& Step)
{
	for (auto It = States.CreateIterator(); It; ++It)
	{
		AVessel* Vessel = It.Key().Get();
		if (!Vessel)
		{
			It.RemoveCurrent();
		}
		else if (It.Value().bNodeBurnActive)
		{
			AdvanceBurn(*Vessel, It.Value(), Step.EndUniverseTimeSec);
		}
	}
}

void UCosmFlightControlSubsystem::AdvanceBurn(AVessel& Vessel, FCosmVesselFlightState& State, double NowSec)
{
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

	Vessel.SetSasNodeTarget(State.NodeBurnDirection, true);
	if (State.bNodeBurnAligning)
	{
		Vessel.SetAutomationCommand({true, 0.0f});
		const double Alignment = FVector::DotProduct(Vessel.GetActorUpVector(), State.NodeBurnDirection);
		if (Alignment < FMath::Cos(FMath::DegreesToRadians(5.0)))
		{
			if (State.bNodeBurnAuto && Vessel.GetThrottle() > 0.02)
			{
				Vessel.CutThrottle();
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
		State.NodeBurnStartVel = Velocity;
		State.bNodeBurnIgnitionSet = true;
		COSM_ARCH_EVENT(TEXT("NodeBurn/Ignition"), TEXT("Node"));
	}
	Vessel.SetAutomationCommand({true, State.bNodeBurnAuto ? 1.0f : 0.0f});

	const FVector DeltaV = Velocity - State.NodeBurnStartVel;
	const double Progress = FVector::DotProduct(DeltaV, State.NodeBurnDirection);
	const double Total = DeltaV.Size();
	if (Progress >= State.NodeBurnTargetDv - 0.5 || Total >= State.NodeBurnTargetDv)
	{
		State.CompletedBurn = FCosmNodeBurnOutcome{MoveTemp(State.NodeBurnFollowUpStages), Progress, State.NodeBurnTargetDv, Total};
		ResetBurn(Vessel, State, true);
		COSM_ARCH_EVENT(TEXT("NodeBurn/Complete"), TEXT("Node"));
	}
}
