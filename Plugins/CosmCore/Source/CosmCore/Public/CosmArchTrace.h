#pragma once

#include "CoreMinimal.h"

/**
 * Runtime architecture tracing for the Cosm debugger.
 *
 * This is a development aid, not gameplay state. Scopes are cheap when
 * tracing is disabled and only build data while the architecture window is
 * open (or capture is explicitly enabled from the console).
 *
 * The trace is intentionally source-agnostic: a new COSM_ARCH_SCOPE in any
 * Cosm module immediately becomes a new node in the live call graph. The
 * structure page uses UClass reflection, so new UObject classes appear there
 * without maintaining a separate architecture file.
 */

struct FCosmArchSpan
{
	uint64 Id = 0;
	uint64 ParentId = 0;
	uint64 OperationId = 0;
	FName Name;
	FName Category;
	double StartSec = 0.0;
	double EndSec = 0.0;
	int32 Depth = 0;
	uint32 ThreadId = 0;
	bool bActive = false;
	bool bEvent = false;
	FString File;
	int32 Line = 0;

	double GetDurationMs() const
	{
		return EndSec > StartSec ? (EndSec - StartSec) * 1000.0 : 0.0;
	}
};

/** Aggregated directed call edge (caller -> callee). */
struct FCosmArchEdge
{
	FName From;
	FName To;
	FName Category;
	int32 Count = 0;
	double TotalMs = 0.0;
	double MaxMs = 0.0;
	bool bActive = false;
};

/** Node summary used by the auto-laid-out call graph. */
struct FCosmArchNodeInfo
{
	FName Name;
	FName Category;
	int32 Depth = 0;
	int32 Count = 0;
	double TotalMs = 0.0;
	bool bActive = false;
};

struct FCosmArchOperationSummary
{
	uint64 Id = 0;
	FName Name;
	FName Category;
	double StartSec = 0.0;
	double EndSec = 0.0;
	int32 SpanCount = 0;
	int32 ErrorCount = 0;
	bool bActive = false;
	bool bTruncated = false;

	double GetDurationMs() const
	{
		return EndSec > StartSec ? (EndSec - StartSec) * 1000.0 : 0.0;
	}
};

struct FCosmArchStats
{
	int32 TotalSpans = 0;
	int32 ActiveSpans = 0;
	int32 OperationCount = 0;
	int32 EdgeCount = 0;
	int32 NodeCount = 0;
	int32 DroppedSpans = 0;
	int32 ThreadCount = 0;
	double TracedMs = 0.0;
};

struct FCosmArchSnapshot
{
	TArray<FCosmArchOperationSummary> Operations;
	TArray<FCosmArchEdge> Edges;
	TArray<FCosmArchNodeInfo> Nodes;
	TArray<FName> ActivePath;
	FCosmArchStats Stats;
	double NowSec = 0.0;
};

namespace CosmArchTrace
{
	/** True while new spans are being recorded. */
	COSMCORE_API bool IsEnabled();

	/** Enable/disable span recording. Disabling does not clear existing data. */
	COSMCORE_API void SetEnabled(bool bEnabled);

	/** Freeze the view without clearing it. Existing active scopes still end. */
	COSMCORE_API bool IsFrozen();
	COSMCORE_API void SetFrozen(bool bFrozen);

	COSMCORE_API void Clear();

	/** Low-level span API. Scopes normally call these through the macros below. */
	COSMCORE_API uint64 BeginSpan(
		const TCHAR* Name,
		const TCHAR* Category,
		const ANSICHAR* File = nullptr,
		int32 Line = 0);
	COSMCORE_API void EndSpan(uint64 SpanId);

	/** Zero-duration marker (state transition, phase change, error, etc.). */
	COSMCORE_API void AddEvent(const TCHAR* Name, const TCHAR* Category);

	COSMCORE_API void GetSnapshot(FCosmArchSnapshot& OutSnapshot);
	COSMCORE_API bool GetOperationSpans(
		uint64 OperationId,
		TArray<FCosmArchSpan>& OutSpans);
	COSMCORE_API FString GetStatsLine();
}

/**
 * RAII scope. The constructor is a no-op when tracing is disabled.
 *
 * Usage:
 *   COSM_ARCH_SCOPE(TEXT("AutoTransfer::StartLeg"));
 *   COSM_ARCH_SCOPE_CAT(TEXT("Lambert"), TEXT("Orbit"));
 */
class COSMCORE_API FCosmArchScope
{
public:
	FCosmArchScope(
		const TCHAR* Name,
		const TCHAR* Category,
		const ANSICHAR* File = nullptr,
		int32 Line = 0)
		: SpanId(CosmArchTrace::BeginSpan(Name, Category, File, Line))
	{
	}

	~FCosmArchScope()
	{
		if (SpanId != 0)
		{
			CosmArchTrace::EndSpan(SpanId);
		}
	}

	FCosmArchScope(const FCosmArchScope&) = delete;
	FCosmArchScope& operator=(const FCosmArchScope&) = delete;

private:
	uint64 SpanId = 0;
};

#define COSM_ARCH_CONCAT_IMPL(A, B) A##B
#define COSM_ARCH_CONCAT(A, B) COSM_ARCH_CONCAT_IMPL(A, B)

/** Record a named scope in the current operation. */
#define COSM_ARCH_SCOPE(Name) \
	FCosmArchScope COSM_ARCH_CONCAT(CosmArchScope_, __LINE__)( \
		Name, TEXT("General"), __FILE__, __LINE__)

/** Record a named scope with an explicit category (used for filtering/color). */
#define COSM_ARCH_SCOPE_CAT(Name, Category) \
	FCosmArchScope COSM_ARCH_CONCAT(CosmArchScope_, __LINE__)( \
		Name, Category, __FILE__, __LINE__)

/** Zero-duration marker; appears in the operation stack without a duration bar. */
#define COSM_ARCH_EVENT(Name, Category) \
	CosmArchTrace::AddEvent(Name, Category)
