#pragma once

#include "CoreMinimal.h"

/**
 * Storage-level types for the Cosm performance telemetry system.
 *
 * These are deliberately plain structs (no UCLASS/USTRUCT): they are exported
 * to JSON/CSV, not serialized into the game world save. The performance report
 * schema is independent from UCosmSaveGame::CurrentSchema.
 */

enum class ECosmPerfMode : uint8
{
	/** No custom metrics are recorded. */
	Off = 0,
	/** Counters, gauges and frame samples; low overhead. */
	Counters = 1,
	/** Counters + detailed durations/events. */
	Trace = 2
};

enum class ECosmPerfMetricType : uint8
{
	Counter = 0,
	Gauge = 1,
	Duration = 2,
	Event = 3
};

/** Everything needed to reproduce/compare a run. Unknown values stay empty/0. */
struct FCosmPerfRunMetadata
{
	int32 SchemaVersion = 1;

	FString RunId;
	FString ScenarioId;
	FString GitCommit;
	FString GitBranch;
	FString BuildConfiguration;
	FString EngineVersion;
	FString Platform;

	FString CpuName;
	FString GpuName;
	FString Rhi;
	int32 PhysicalCores = 0;
	int32 LogicalCores = 0;
	int32 RamTotalMb = 0;

	int32 ResolutionX = 0;
	int32 ResolutionY = 0;
	FString MapOrWorld;
	int32 Seed = 0;

	/** realtime | fixed_step; how the runner drove the engine clock. */
	FString ClockMode;
	/** 0 = uncapped; otherwise the runner's -FPS value. */
	int32 FrameCap = 0;
	bool bDeterministic = false;

	FString StartUtc;
	double WarmupSeconds = 0.0;
	double MeasureSeconds = 0.0;
	int32 Iterations = 1;
	int32 WarmupFrames = 0;
	int32 MeasuredFrames = 0;

	ECosmPerfMode Mode = ECosmPerfMode::Counters;

	/** False when the build has no verified GPU frame-time source. */
	bool bGpuFrameTimeAvailable = false;
};

/** One captured frame. -1 means "unavailable", never "zero". */
struct FCosmPerfSample
{
	uint64 FrameIndex = 0;
	double WallTimeSeconds = 0.0;
	double UniverseTimeSeconds = 0.0;

	float FrameTimeMs = 0.0f;
	float GameThreadMs = -1.0f;
	float RenderThreadMs = -1.0f;
	float GpuFrameMs = -1.0f;
	float MemoryMb = -1.0f;
	float PeakMemoryMb = -1.0f;
};

/** A discrete event (SOI handoff, mode transition, rebase, ...). */
struct FCosmPerfEvent
{
	FString Name;
	FString Category;
	double TimeSeconds = 0.0;
	uint64 FrameIndex = 0;
};

/** Aggregated metric. Duration/Event metrics carry percentiles; counters do not need them. */
struct FCosmPerfMetricSummary
{
	FName Name;
	FName Category;
	FString Unit;
	ECosmPerfMetricType Type = ECosmPerfMetricType::Counter;

	int64 Count = 0;
	double Sum = 0.0;
	double Min = 0.0;
	double Max = 0.0;
	double Mean = 0.0;
	double Median = 0.0;
	double P95 = 0.0;
	double P99 = 0.0;
	double Last = 0.0;

	/** Distribution samples retained for percentiles (duration/event only). */
	int32 Retained = 0;
	/** Samples lost to a full buffer (not intentional downsampling). */
	int32 Dropped = 0;
};

struct FCosmPerfAssertion
{
	FString Name;
	bool bPassed = true;
	FString Detail;
};

/** Immutable result of a completed run; Export() reads only this. */
struct FCosmPerfRunReport
{
	FCosmPerfRunMetadata Metadata;

	TArray<FCosmPerfMetricSummary> Metrics;
	TArray<FCosmPerfSample> FrameSamples;
	TArray<FCosmPerfEvent> Events;
	TArray<FCosmPerfAssertion> Assertions;
	TArray<FString> Warnings;

	FString Result = TEXT("UNKNOWN");
	int32 DroppedSamples = 0;
	double DurationSeconds = 0.0;
};