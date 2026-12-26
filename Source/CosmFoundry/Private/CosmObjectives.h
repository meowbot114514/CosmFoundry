#pragma once

#include "CoreMinimal.h"
#include "CosmCareerState.h"

// A world-local objective observes telemetry. It never runs console commands.
namespace CosmObjectives
{
	enum class EStatus : uint8 { Ready, Running, Complete, Failed, Cancelled };
	struct FCondition
	{
		FString Key, Op;
		double Target = 0;
		bool bEvent = false;
	};
	struct FStep
	{
		FString Label;
		TArray<FCondition> Conditions;
		bool bAny = false;
		double Hold = 0, Timeout = 0;
	};
	struct FTask
	{
		FString Id, Title, RequiresId, Reason;
		TArray<FStep> Steps;
		EStatus Status = EStatus::Ready;
		int32 Index = 0, Reward = 0;
		uint32 Definition = 0;
		double ElapsedOffset = 0, HeldOffset = 0;
		double Since = 0, HeldSince = -1, Progress = 0;
		TMap<FString, int32> Events;
		bool bDockingPair = false;
		FGuid DockHostId, DockGuestId, DockCaptureId;
		int32 DockHostPort = INDEX_NONE, DockGuestPort = INDEX_NONE;
		FString PairLabel;
		TMap<FString,double> PairMetrics;
		void ResetPair();
		FString StateName() const;
		FString Detail() const;
	};
	struct FRuntime
	{
		TArray<FTask> Tasks;
		TArray<FString> History;
		double LastTime = -1;
		bool Load(const FString& Json, FString& Error);
		bool Start(int32 I, double Now, FGuid HostId = {}, FGuid GuestId = {});
		void Cancel(int32 I);
		void Event(const FString& Key);
		void Tick(double Now, const TMap<FString,double>& Metrics);
		TArray<FCosmObjectiveProgress> Snapshot(double Now) const;
		void Resume(const TArray<FCosmObjectiveProgress>& Saved, double Now);
		void Note(const FString& Line);
	};
	FString Examples();
}
