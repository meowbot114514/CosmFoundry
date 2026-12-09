#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"
#include "Performance/CosmPerfTypes.h"

/**
 * Low-overhead performance telemetry for CosmFoundry.
 *
 * Design rules:
 *  - Recording is a no-op unless a run is active and the mode is not Off.
 *  - The hot path never formats strings, writes files or logs.
 *  - Per-thread fixed-size buffers feed a bounded aggregate; overflow is
 *    counted and exported, never silently ignored.
 *  - Reports are exported only on explicit Export(), never per frame.
 *  - The report schema is independent from the game world save schema.
 *
 * Stable metric names use the "cosm.<module>.<system>.<name>" convention and
 * always declare a unit ("ms", "s", "ratio", "count", "mb", ...).
 */
namespace CosmPerf
{
	/** Handle returned by RegisterMetric. Copyable and stable across runs. */
	struct FCosmPerfMetricHandle
	{
		int32 Index = INDEX_NONE;

		bool IsValid() const { return Index != INDEX_NONE; }
	};

	/** Global capture mode. Off by default; Shipping keeps Off unless asked. */
	COSMCORE_API void SetMode(ECosmPerfMode NewMode);
	COSMCORE_API ECosmPerfMode GetMode();
	COSMCORE_API bool IsRunning();
	COSMCORE_API bool IsCapturing();
	COSMCORE_API bool IsTrace();

	/**
	 * Register (or find) a metric. Safe from any thread. Registration is only
	 * expected on first use, not per frame.
	 */
	COSMCORE_API FCosmPerfMetricHandle RegisterMetric(
		const TCHAR* Name,
		ECosmPerfMetricType Type,
		const TCHAR* Unit,
		const TCHAR* Category);
	COSMCORE_API FCosmPerfMetricHandle FindMetric(const TCHAR* Name);

	// -- hot recording API -------------------------------------------------

	COSMCORE_API void AddCounter(FCosmPerfMetricHandle Handle, int64 Delta = 1);
	COSMCORE_API void SetGauge(FCosmPerfMetricHandle Handle, double Value);
	COSMCORE_API void RecordDuration(FCosmPerfMetricHandle Handle, double DurationMs);
	COSMCORE_API void AddEvent(FCosmPerfMetricHandle Handle);

	/**
	 * Convenience overloads by name. They perform a metric lookup and are
	 * intended for low-frequency call sites; cache a handle in hot paths.
	 */
	COSMCORE_API void AddCounter(const TCHAR* Name, int64 Delta = 1);
	COSMCORE_API void SetGauge(const TCHAR* Name, double Value);
	COSMCORE_API void RecordDuration(const TCHAR* Name, double DurationMs);
	COSMCORE_API void AddEvent(const TCHAR* Name);

	// -- run lifecycle -----------------------------------------------------

	/** Starts a run. Returns false if a run is already active or mode is Off. */
	COSMCORE_API bool BeginRun(const FCosmPerfRunMetadata& Metadata);
	COSMCORE_API void EndRun();
	COSMCORE_API const FCosmPerfRunReport& GetLastReport();
	COSMCORE_API FString GetRunId();
	COSMCORE_API FString GetScenarioId();

	COSMCORE_API void AddAssertion(
		const TCHAR* Name,
		bool bPassed,
		const TCHAR* Detail = TEXT(""));
	COSMCORE_API void AddWarning(const TCHAR* Warning);

	/**
	 * Ends/report export. OutputDir empty means
	 * Saved/TestReports/Performance/<ScenarioId>/<RunId>/.
	 */
	COSMCORE_API bool Export(const FString& OutputDir, FString& OutError);
	COSMCORE_API bool Export(const FString& OutputDir = FString());

	// -- frame/time bridge -------------------------------------------------

	/** Called by the frame sampler; only one writer (game thread). */
	COSMCORE_API void CaptureFrameSample(const FCosmPerfSample& Sample);
	/** UCosmTimeSubsystem publishes the current universe time here. */
	COSMCORE_API void SetUniverseTime(double TimeSec);
	COSMCORE_API double GetUniverseTime();

	COSMCORE_API int32 GetDroppedSampleCount();
	COSMCORE_API FString GetStatusLine();
}

/**
 * RAII duration recorder. The constructor and destructor are no-ops when no
 * run is active; this is the preferred instrumentation primitive for
 * functions with multiple return paths.
 */
class COSMCORE_API FCosmPerfDurationScope
{
public:
	explicit FCosmPerfDurationScope(CosmPerf::FCosmPerfMetricHandle InHandle)
		: Handle(InHandle)
	{
		if (Handle.IsValid() && CosmPerf::IsCapturing())
		{
			StartSeconds = FPlatformTime::Seconds();
			bActive = true;
		}
	}

	~FCosmPerfDurationScope()
	{
		if (bActive)
		{
			CosmPerf::RecordDuration(
				Handle, (FPlatformTime::Seconds() - StartSeconds) * 1000.0);
		}
	}

	FCosmPerfDurationScope(const FCosmPerfDurationScope&) = delete;
	FCosmPerfDurationScope& operator=(const FCosmPerfDurationScope&) = delete;

private:
	CosmPerf::FCosmPerfMetricHandle Handle;
	double StartSeconds = 0.0;
	bool bActive = false;
};

#define COSM_PERF_CONCAT_IMPL(A, B) A##B
#define COSM_PERF_CONCAT(A, B) COSM_PERF_CONCAT_IMPL(A, B)

/** Time a scope and record it as a Duration metric. */
#define COSM_PERF_SCOPE(Handle) \
	FCosmPerfDurationScope COSM_PERF_CONCAT(CosmPerfScope_, __LINE__)(Handle)