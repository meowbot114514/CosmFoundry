#pragma once

#include "CoreMinimal.h"
#include "CosmStructure.h"

/**
 * Joint damage accumulation core (S27 pure core).
 *
 * Sustained loads are filtered through a peak-hold utilization envelope and
 * accumulate damage while the envelope stays above 1. Impulse steps (hard
 * contact) convert excess raw utilization directly into damage. Extreme
 * single-step utilization still fails immediately. No UObject/world
 * dependency is allowed here.
 */
namespace CosmDamage
{
	struct COSMVESSEL_API FCosmDamageOptions
	{
		bool bEnabled = true;
		/** Decay time constant of the peak-hold utilization envelope, seconds. */
		double WindowSec = 0.15;
		/** Time scale for sustained overload damage: dD = (Envelope - 1) * dt / OverloadTimeSec. */
		double OverloadTimeSec = 0.20;
		/** Raw utilization at or above this value fails immediately; <= 0 disables. */
		double InstantBreakUtilization = 2.0;
		/** Impulse damage gain: dD = max(0, RawUtilization - 1) * ImpulseDamageGain. */
		double ImpulseDamageGain = 0.5;
	};

	struct COSMVESSEL_API FCosmJointDamageState
	{
		/** Cumulative damage in [0, 1]; 1 means failed. */
		double Damage = 0.0;
		/** Peak-hold filtered utilization envelope. */
		double Envelope = 0.0;
		/** Maximum mode utilization observed in the last update. */
		double LastUtilization = 0.0;
		bool bFailed = false;

		bool IsFinite() const
		{
			return FMath::IsFinite(Damage) && FMath::IsFinite(Envelope) && FMath::IsFinite(LastUtilization);
		}
	};

	struct COSMVESSEL_API FCosmDamageStepResult
	{
		/** Edge/joint indices that crossed from unfailed to failed during this update. */
		TArray<int32> NewlyFailedJoints;
		/** Joint indices whose raw utilization exceeded 1 this update. */
		TArray<int32> OverloadedJoints;
		double MaxUtilization = 0.0;
		double MaxEnvelope = 0.0;
		double MaxDamage = 0.0;
		int32 DamagedJointCount = 0;
		int32 FailedJointCount = 0;
	};

	class COSMVESSEL_API FCosmDamageTracker
	{
	public:
		void Configure(const FCosmDamageOptions& InOptions) { Options = InOptions; }
		const FCosmDamageOptions& GetOptions() const { return Options; }

		/** Clear all damage states (topology rebuild, restore from old save). */
		void Reset();
		/** Ensure the tracker has exactly Count joints; resets states when the count changes. */
		void SetJointCount(int32 Count);
		int32 Num() const { return States.Num(); }

		const FCosmJointDamageState* Find(int32 JointIndex) const;
		double GetDamage(int32 JointIndex) const;
		double GetEnvelope(int32 JointIndex) const;
		bool IsFailed(int32 JointIndex) const;

		/**
		 * Advance one step. EdgeLoads are keyed by Edge.JointIndex; CapacityByJoint
		 * is indexed by joint index (missing entries mean zero capacity).
		 * bImpulse=true applies the impulse damage rule instead of the time window.
		 */
		FCosmDamageStepResult Update(
			double DtSec,
			const TArray<CosmStructure::FCosmEdgeLoad>& EdgeLoads,
			const TArray<CosmStructure::FCosmJointCapacity>& CapacityByJoint,
			bool bImpulse = false);

		/** Apply a discrete impulse-equivalent overload to one joint. Returns true when the joint exists. */
		bool ApplyImpulseDamage(int32 JointIndex, double EquivalentUtilization, double Gain = 1.0);

		/** Snapshot helpers for optional save fields. */
		TArray<FCosmJointDamageState> CaptureStates() const { return States; }
		/** Restores states only when count, finiteness and ranges are all valid; leaves current state untouched on failure. */
		bool RestoreStates(const TArray<FCosmJointDamageState>& InStates);
		static bool IsValidState(const FCosmJointDamageState& State);

	private:
		FCosmDamageOptions Options;
		TArray<FCosmJointDamageState> States;

		static bool IsValidDamageValue(double Value) { return FMath::IsFinite(Value) && Value >= 0.0 && Value <= 1.0; }
	};
}
