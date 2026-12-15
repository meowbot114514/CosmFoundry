#include "Performance/CosmLive.h"
#include "DynamicRHI.h"
#include "RenderTimer.h"
#include "HAL/PlatformMemory.h"

namespace CosmLive
{
	static int32 Clients = 0;
	static double Totals[Count] = {};
	static const TCHAR* Names[] = {TEXT("Vessel"), TEXT("Fleet"), TEXT("Orbit"), TEXT("PQS"), TEXT("Colony"),
		TEXT("Signal"), TEXT("Map"), TEXT("Solar"), TEXT("HUD"), TEXT("Career"), TEXT("Save"), TEXT("Load"), TEXT("Objectives")};
	static_assert(UE_ARRAY_COUNT(Names) == Count);
	const TCHAR* Label(EArea A) { return Names[A]; }
	void Attach() { check(IsInGameThread()); ++Clients; }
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
