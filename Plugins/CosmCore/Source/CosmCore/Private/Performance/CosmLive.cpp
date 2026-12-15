#include "Performance/CosmLive.h"
#include "DynamicRHI.h"
#include "RenderTimer.h"
#include "HAL/PlatformMemory.h"

namespace CosmLive
{
	static FCriticalSection JobLock;
	static FJob Recent[512];
	static uint64 Sequence = 0;
	static int32 Clients = 0;
	static double Totals[Count] = {};
	static const TCHAR* Names[] = {TEXT("Vessel"), TEXT("Fleet"), TEXT("Orbit"), TEXT("PQS"), TEXT("Colony"),
		TEXT("Signal"), TEXT("Map"), TEXT("Solar"), TEXT("HUD"), TEXT("Career"), TEXT("Save"), TEXT("Load"), TEXT("Objectives")};
	static_assert(UE_ARRAY_COUNT(Names) == Count);
	const TCHAR* Label(EArea A) { return Names[A]; }
	void Attach()
	{
		check(IsInGameThread());
		if (!Clients++)
		{
			FScopeLock Lock(&JobLock);
			for (auto& Job : Recent) { Job = {}; }
		}
	}
	uint64 Submit(uint32 World, FString Name)
	{
		if (!Clients) { return 0; }
		FScopeLock Lock(&JobLock);
		const uint64 Id = ++Sequence;
		auto& Job = Recent[Id % UE_ARRAY_COUNT(Recent)];
		Job = {};
		Job.Id = Id; Job.World = World; Job.Name = MoveTemp(Name);
		Job.State = TEXT("Queued"); Job.Enqueued = FPlatformTime::Seconds();
		return Id;
	}
	void StartJob(uint64 Id)
	{
		if (!Id) { return; }
		FScopeLock Lock(&JobLock);
		auto& J = Recent[Id % UE_ARRAY_COUNT(Recent)];
		if (J.Id!=Id || J.Consumed || J.Started) { return; }
		J.Started = FPlatformTime::Seconds();
		J.Thread = FPlatformTLS::GetCurrentThreadId();
		J.State = TEXT("Running");
	}
	void FinishJob(uint64 Id)
	{
		if (!Id) { return; }
		FScopeLock Lock(&JobLock);
		auto& J = Recent[Id % UE_ARRAY_COUNT(Recent)];
		if (J.Id!=Id || J.Consumed || J.Finished || !J.Started) { return; }
		J.Finished = FPlatformTime::Seconds();
		J.State = TEXT("Ready");
	}
	void Consume(uint64 Id, const TCHAR* State)
	{
		if (!Id) { return; }
		FScopeLock Lock(&JobLock);
		auto& J = Recent[Id % UE_ARRAY_COUNT(Recent)];
		if (J.Id!=Id || J.Consumed) { return; }
		J.Consumed = FPlatformTime::Seconds();
		J.State = State;
	}
	TArray<FJob> Jobs(uint32 World, int32 Limit)
	{
		TArray<FJob> Out;
		FScopeLock Lock(&JobLock);
		for (uint64 I=0; I<UE_ARRAY_COUNT(Recent) && I<Sequence && Out.Num()<Limit; ++I)
		{
			const auto& J = Recent[(Sequence-I)%UE_ARRAY_COUNT(Recent)];
			if (J.Id && J.World==World) { Out.Add(J); }
		}
		return Out;
	}
	void Detach() { check(IsInGameThread() && Clients > 0); --Clients; }
	bool Enabled() { return IsInGameThread() && (Clients > 0 || CosmPerf::IsCapturing()); }
	void ReadTotals(double* Dest) { FMemory::Memcpy(Dest, Totals, sizeof(Totals)); }

	void Add(EArea A, double Ms)
	{
		Totals[A] += Ms;
		if (CosmPerf::IsCapturing())
		{
			static CosmPerf::FCosmPerfMetricHandle Handles[Count];
			if (!Handles[A].IsValid())
			{
				const FString Name = FString::Printf(TEXT("cosm.live.%s_ms"), Names[A]).ToLower();
				Handles[A] = CosmPerf::RegisterMetric(*Name, ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Live"));
			}
			CosmPerf::RecordDuration(Handles[A], Ms);
		}
	}

	void SampleEngine(FCosmPerfSample& S, bool bMemory)
	{
		if (GGameThreadTime) { S.GameThreadMs = FPlatformTime::ToMilliseconds(GGameThreadTime); }
		if (GDynamicRHI && !GUsingNullRHI)
		{
			if (GRenderThreadTime) { S.RenderThreadMs = FPlatformTime::ToMilliseconds(GRenderThreadTime); }
			const uint32 Cycles = RHIGetGPUFrameCycles(0);
			if (Cycles) { S.GpuFrameMs = FPlatformTime::ToMilliseconds(Cycles); }
		}
		if (bMemory)
		{
			const auto Stats = FPlatformMemory::GetStats();
			S.MemoryMb = Stats.UsedPhysical / 1048576.0f;
			S.PeakMemoryMb = Stats.PeakUsedPhysical / 1048576.0f;
		}
	}
}
