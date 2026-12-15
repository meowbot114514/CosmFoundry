#pragma once

#include "Performance/CosmPerf.h"

// Game-thread inclusive time. Independent of the bounded benchmark recorder.
namespace CosmLive
{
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
