#pragma once

#include "Performance/CosmPerf.h"

// Game-thread inclusive time. Independent of the bounded benchmark recorder.
namespace CosmLive
{
	// Tickets contain no UObject references. A late worker cannot mutate a reused slot.
	struct FJob
	{
		uint64 Id = 0;
		uint32 World = 0, Thread = 0;
		FString Name, State;
		double Enqueued = 0, Started = 0, Finished = 0, Consumed = 0;
	};
	COSMCORE_API uint64 Submit(uint32 World, FString Name);
	COSMCORE_API void StartJob(uint64 Id);
	COSMCORE_API void FinishJob(uint64 Id);
	COSMCORE_API void Consume(uint64 Id, const TCHAR* State);
	COSMCORE_API TArray<FJob> Jobs(uint32 World, int32 Limit = 32);

	enum EArea : uint8 { Vessel, Fleet, Orbit, Terrain, Colony, Signal, Map, Solar, Hud, Career, Save, Load, Objectives, Count };
	COSMCORE_API const TCHAR* Label(EArea Area);
	COSMCORE_API void SampleEngine(FCosmPerfSample& Sample, bool bMemory);
	COSMCORE_API void Attach();
	COSMCORE_API void Detach();
	COSMCORE_API void ReadTotals(double* Dest);
	COSMCORE_API bool Enabled();
	COSMCORE_API void Add(EArea Area, double Ms);
	struct FScope
	{
		EArea Area;
		double Start;
		explicit FScope(EArea A) : Area(A), Start(Enabled() ? FPlatformTime::Seconds() : 0.0) {}
		~FScope() { if (Start > 0) { Add(Area, (FPlatformTime::Seconds() - Start) * 1000.0); } }
	};
}
#define COSM_LIVE(Area) CosmLive::FScope COSM_PERF_CONCAT(CosmLiveScope_, __LINE__)(CosmLive::Area)
