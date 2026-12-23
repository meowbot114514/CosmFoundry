#include "CosmDamage.h"

namespace
{
	constexpr double DamageTolerance = 1.0e-12;
}

bool CosmDamage::FCosmDamageTracker::IsValidState(const FCosmJointDamageState& State)
{
	if (!State.IsFinite() || State.Damage < 0.0 || State.Damage > 1.0
		|| State.Envelope < 0.0 || State.LastUtilization < 0.0)
	{
		return false;
	}
	const bool bShouldBeFailed = State.Damage >= 1.0 - DamageTolerance;
	return State.bFailed == bShouldBeFailed;
}

void CosmDamage::FCosmDamageTracker::Reset()
{
	States.Reset();
}

void CosmDamage::FCosmDamageTracker::SetJointCount(int32 Count)
{
	const int32 SafeCount = FMath::Max(Count, 0);
	if (States.Num() != SafeCount)
	{
		States.Reset();
		States.SetNum(SafeCount);
	}
}

const CosmDamage::FCosmJointDamageState* CosmDamage::FCosmDamageTracker::Find(int32 JointIndex) const
{
	return States.IsValidIndex(JointIndex) ? &States[JointIndex] : nullptr;
}

double CosmDamage::FCosmDamageTracker::GetDamage(int32 JointIndex) const
{
	return States.IsValidIndex(JointIndex) ? States[JointIndex].Damage : 0.0;
}

double CosmDamage::FCosmDamageTracker::GetEnvelope(int32 JointIndex) const
{
	return States.IsValidIndex(JointIndex) ? States[JointIndex].Envelope : 0.0;
}

bool CosmDamage::FCosmDamageTracker::IsFailed(int32 JointIndex) const
{
	return States.IsValidIndex(JointIndex) && States[JointIndex].bFailed;
}

bool CosmDamage::FCosmDamageTracker::ApplyImpulseDamage(
	int32 JointIndex, double EquivalentUtilization, double Gain)
{
	if (!Options.bEnabled || JointIndex < 0 || !FMath::IsFinite(EquivalentUtilization)
		|| !FMath::IsFinite(Gain) || Gain < 0.0)
	{
		return false;
	}
	if (States.Num() <= JointIndex)
	{
		States.SetNum(JointIndex + 1);
	}
	FCosmJointDamageState& State = States[JointIndex];
	if (State.bFailed)
	{
		return true;
	}
	State.LastUtilization = FMath::Max(State.LastUtilization, EquivalentUtilization);
	State.Envelope = FMath::Max(State.Envelope, EquivalentUtilization);
	if (Options.InstantBreakUtilization > 0.0 && EquivalentUtilization >= Options.InstantBreakUtilization)
	{
		State.Damage = 1.0;
	}
	else if (EquivalentUtilization > 1.0)
	{
		State.Damage = FMath::Clamp(State.Damage + (EquivalentUtilization - 1.0) * Gain, 0.0, 1.0);
	}
	if (State.Damage >= 1.0 - DamageTolerance)
	{
		State.Damage = 1.0;
		State.bFailed = true;
	}
	return true;
}

CosmDamage::FCosmDamageStepResult CosmDamage::FCosmDamageTracker::Update(
	double DtSec,
	const TArray<CosmStructure::FCosmEdgeLoad>& EdgeLoads,
	const TArray<CosmStructure::FCosmJointCapacity>& CapacityByJoint,
	bool bImpulse)
{
	FCosmDamageStepResult Result;
	const double SafeDt = FMath::IsFinite(DtSec) && DtSec > 0.0 ? DtSec : 0.0;
	for (const CosmStructure::FCosmEdgeLoad& Edge : EdgeLoads)
	{
		const int32 JointIndex = Edge.JointIndex;
		if (JointIndex < 0)
		{
			continue;
		}
		if (States.Num() <= JointIndex)
		{
			States.SetNum(JointIndex + 1);
		}
		FCosmJointDamageState& State = States[JointIndex];
		const CosmStructure::FCosmJointCapacity Capacity = CapacityByJoint.IsValidIndex(JointIndex)
			? CapacityByJoint[JointIndex] : CosmStructure::FCosmJointCapacity();
		const double RawUtilization = CosmStructure::EvaluateJointUtilization(Edge.Load, Capacity).Max;
		State.LastUtilization = RawUtilization;
		Result.MaxUtilization = FMath::Max(Result.MaxUtilization, RawUtilization);

		if (!Options.bEnabled)
		{
			Result.MaxEnvelope = FMath::Max(Result.MaxEnvelope, State.Envelope);
			Result.MaxDamage = FMath::Max(Result.MaxDamage, State.Damage);
			continue;
		}
		if (RawUtilization > 1.0)
		{
			Result.OverloadedJoints.Add(JointIndex);
		}

		const bool bWasFailed = State.bFailed;
		if (!bWasFailed)
		{
			if (bImpulse)
			{
				State.Envelope = FMath::Max(State.Envelope, RawUtilization);
				if (Options.InstantBreakUtilization > 0.0 && RawUtilization >= Options.InstantBreakUtilization)
				{
					State.Damage = 1.0;
				}
				else if (RawUtilization > 1.0)
				{
					State.Damage = FMath::Clamp(
						State.Damage + (RawUtilization - 1.0) * Options.ImpulseDamageGain, 0.0, 1.0);
				}
			}
			else
			{
				const double Decay = Options.WindowSec > 0.0 ? FMath::Exp(-SafeDt / Options.WindowSec) : 0.0;
				State.Envelope = FMath::Max(RawUtilization, State.Envelope * Decay);
				if (Options.InstantBreakUtilization > 0.0 && RawUtilization >= Options.InstantBreakUtilization)
				{
					State.Damage = 1.0;
				}
				else if (State.Envelope > 1.0 && SafeDt > 0.0)
				{
					const double TimeScale = Options.OverloadTimeSec > 0.0 ? Options.OverloadTimeSec : 1.0e-6;
					State.Damage = FMath::Clamp(
						State.Damage + (State.Envelope - 1.0) * SafeDt / TimeScale, 0.0, 1.0);
				}
			}
			if (State.Damage >= 1.0 - DamageTolerance)
			{
				State.Damage = 1.0;
				State.bFailed = true;
				Result.NewlyFailedJoints.Add(JointIndex);
			}
		}
		Result.MaxEnvelope = FMath::Max(Result.MaxEnvelope, State.Envelope);
		Result.MaxDamage = FMath::Max(Result.MaxDamage, State.Damage);
	}

	Result.NewlyFailedJoints.Sort();
	Result.OverloadedJoints.Sort();
	for (const FCosmJointDamageState& State : States)
	{
		if (State.Damage > 0.0)
		{
			++Result.DamagedJointCount;
		}
		if (State.bFailed)
		{
			++Result.FailedJointCount;
		}
	}
	return Result;
}

bool CosmDamage::FCosmDamageTracker::RestoreStates(const TArray<FCosmJointDamageState>& InStates)
{
	if (InStates.Num() != States.Num())
	{
		return false;
	}
	for (const FCosmJointDamageState& State : InStates)
	{
		if (!IsValidState(State))
		{
			return false;
		}
	}
	States = InStates;
	return true;
}
