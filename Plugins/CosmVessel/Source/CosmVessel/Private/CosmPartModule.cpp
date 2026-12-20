#include "CosmPartModule.h"

void UCosmPartModule::Initialize(
	UPartDefinition* InDefinition, int32 InStage, FGuid InstanceId)
{
	Definition = InDefinition;
	State = FCosmPartState();
	if (!Definition)
	{
		return;
	}
	State.PartId = Definition->PartId;
	State.InstanceId = InstanceId;
	State.Stage = InStage;
	State.bActive = true;
	State.DryMassKg = Definition->Physics.DryMassKg;
	State.FuelCapacityKg = Definition->Tank.CapacityKg;
	State.MaxThrustN = Definition->Engine.MaxThrustN;
	State.IspSec = Definition->Engine.IspSec;
	State.bEngine = Definition->Engine.MaxThrustN > 0.0;
	State.bTank = Definition->Tank.CapacityKg > 0.0;
	State.bDecoupler = Definition->bDecoupler;
}

void UCosmPartModule::OnStage(int32 NewStage)
{
	State.bActive = State.Stage >= NewStage;
}

namespace CosmPartModules
{
	TArray<FCosmPartState> BuildStates(
		const UVesselDefinition& Definition, int32 MinStage)
	{
		TArray<FCosmPartState> States;
		for (const FCosmVesselPartInstance& Instance : Definition.Parts)
		{
			const UPartDefinition* Part = Instance.Part;
			if (!Part || Instance.Stage < MinStage)
			{
				continue;
			}
			FCosmPartState State;
			State.PartId = Part->PartId;
			State.InstanceId = Instance.Links.InstanceId;
			State.Stage = Instance.Stage;
			State.bActive = true;
			State.DryMassKg = Part->Physics.DryMassKg;
			State.FuelCapacityKg = Part->Tank.CapacityKg;
			State.MaxThrustN = Part->Engine.MaxThrustN;
			State.IspSec = Part->Engine.IspSec;
			State.bEngine = Part->Engine.MaxThrustN > 0.0;
			State.bTank = Part->Tank.CapacityKg > 0.0;
			State.bDecoupler = Part->bDecoupler;
			States.Add(State);
		}
		return States;
	}

	UCosmPartModule* CreateForPart(
		UObject* Outer, UPartDefinition* Definition, int32 Stage, FGuid InstanceId)
	{
		if (!Definition)
		{
			return nullptr;
		}
		UCosmPartModule* Module = nullptr;
		if (Definition->Engine.MaxThrustN > 0.0)
		{
			Module = NewObject<UCosmEngineModule>(Outer);
		}
		else if (Definition->Tank.CapacityKg > 0.0)
		{
			Module = NewObject<UCosmTankModule>(Outer);
		}
		else
		{
			Module = NewObject<UCosmPartModule>(Outer);
		}
		if (Module)
		{
			Module->Initialize(Definition, Stage, InstanceId);
		}
		return Module;
	}
}
