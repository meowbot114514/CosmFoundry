#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Async/Future.h"
#include "CosmTypes.h"
#include "CosmObjectives.h"
#include "CosmTelemetry.h"
#include "Performance/CosmLive.h"
#include "CosmMonitorSubsystem.generated.h"

class ACosmPlayerController;

// Real wall time between consecutive world ticks, independent of simulation warp.
struct FCosmFrameWindow
{
	double BudgetMs = 1000.0 / 60, HitchMs = 50, WorstMs = 0;
	uint64 WorstFrame = 0;
	int32 Count = 0, Over = 0, Hitches = 0;

	void Add(double Ms, uint64 Frame)
	{
		++Count;
		if (Ms > BudgetMs) { ++Over; }
		if (Ms >= HitchMs) { ++Hitches; }
		if (Ms > WorstMs) { WorstMs = Ms; WorstFrame = Frame; }
	}
};

/** One vessel or debris piece in the fleet roster. */
struct FCosmEntitySample
{
	FString Id;
	/** "vessel" or "debris". */
	FString Kind;
	FString Soi;
	double AltitudeM = 0.0;
	double SpeedMps = 0.0;
	double MassKg = 0.0;
	int32 Parts = 0;
	/** Distance to the controlled craft, metres; -1 when there is none. */
	double DistanceM = -1.0;
	/** Bit 0 rails, bit 1 manual, bit 2 asleep. */
	int32 State = 0;
};

/** One flight event line for the monitor panel and the live JSON. */
struct FCosmMonitorEvent
{
	double EpochSec = 0.0;
	FString Kind;
	FString Vessel;
	FString Detail;
	bool bWarning = false;
};

struct FCosmMonitorSample
{
	double Ms = 0, Gt = -1, Rt = -1, Gpu = -1, P95 = 0, P99 = 0, Low = 0, P999 = 0, Low01 = 0;
	double Ram = -1, Peak = -1, Epoch = 0;
	FCosmFrameWindow Window;
	uint64 TotalHitches = 0;
	double WorstModules[CosmLive::Count] = {};
	double Modules[CosmLive::Count] = {};
	TMap<FString,double> Metrics, GpuPasses;
	FString Diagnosis;
	FString Career, Vessel;
	/** Reference body (SOI) the craft is in, for the panel and the telemetry JSON. */
	FString Soi;
	/** Every vessel and debris piece, nearest first, capped; the fleet view. */
	TArray<FCosmEntitySample> Entities;
	int32 VesselCount = 0;
	int32 DebrisCount = 0;

	// ---- S14 flight telemetry / visualization summary ----
	/** True when a live controller and telemetry subsystem supplied the fields below. */
	bool bTelemetryValid = false;
	FString TaskKind = TEXT("MANUAL");
	FString TaskPhase;
	FString NextEvent;
	FString NavTarget;
	FString AutopilotProgram = TEXT("MANUAL CONTROL");
	FString AutopilotPhase;
	bool bAutopilotOwns = false;
	bool bHasAttitude = false;
	double AutopilotAttitudeErrorDeg = -1.0;
	double AutopilotCommandThrottle = -1.0;
	double AutopilotActualThrottle = 0.0;
	TArray<FCosmVizAlarm> Alarms;
	TArray<FCosmMonitorEvent> RecentEvents;
	int32 VizPanelsOpen = 0;
	bool bVizHubOpen = false;
	FString VizPanelsText;
	double VizSnapshotMs = 0.0, VizPaintMs = 0.0;
	bool bTelemetryExportOn = true;
	FString ExportFile;
	int64 ExportedSamples = 0, ExportedEvents = 0;
	int32 TelemetryRotations = 0, TelemetryRingSamples = 0, TelemetryRingEvents = 0;
	double ChargeEC = 0.0, ChargeCapacityEC = 0.0, NetPowerECPerSec = 0.0;
	double HeatTempK = 300.0, HeatLimitK = 1500.0, HeatShieldCoverage = 0.0;
	FName CriticalPartId;
	double AblatorRemaining01 = 0.0, CriticalShieldProtection01 = 0.0;
	double MaxJointUtilization = 0.0, TotalDeltaVMps = 0.0, CurrentStageDeltaVMps = 0.0;
};

UCLASS()
class UCosmObjectiveTravel : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	TArray<FCosmObjectiveProgress> Pending;
};


UCLASS()
class UCosmMonitorSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual TStatId GetStatId() const override;
	virtual void OnWorldEndPlay(UWorld& InWorld) override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	void RestoreObjectives(const TArray<FCosmObjectiveProgress>& Saved, double Now);
	void Toggle();
	void Record();
	void Reload();
	/** Flush the independent automatic telemetry export (samples/events CSV + summary). */
	void FlushTelemetryExport();
	/** Toggle the F2 visualization hub (same action as the monitor's VIZ HUB button). */
	void ToggleVisualizationHub();
	/** True while the cursor is over the visible F4 monitor panel (not its full-screen host). */
	bool IsCursorOverPanel() const;
	void Objects(bool Enable);
	void ScanObjects();
	int32 NewObjects = 0, Survivors = 0;
	bool bObjects = false;
	void Run(int32 Index);
	UFUNCTION() void Observe(const FCosmosEvent& Event);

	FCosmMonitorSample View;
	CosmObjectives::FRuntime Runtime;
	TArray<FCosmFrameWindow> History;
	FString Message;
	FString CaptureId;
	int32 Selected = 0;
	bool bFrozen = false;
	bool IsRecording() const;
private:
	void Publish();
	bool BindDockingPair(int32 Index, double Now);
	void SampleDockingPairs();
	/** Copy the S14 visualization snapshot / telemetry export state into the monitor sample. */
	void FillTelemetryView(ACosmPlayerController& Controller, UWorld& World,
		FCosmMonitorSample& Sample, TMap<FString,double>& Metrics);
	void Collected() { ++GcEpoch; }
	uint64 WriteTrace = 0;
	double NextScan = 0;
	/** Wall clock of the last memory trend line. */
	double LastMemDiagWall = 0;
	int32 GcEpoch = 0;
	TSet<TWeakObjectPtr<UObject>> Baseline;
	TMap<TWeakObjectPtr<UObject>,int32> FirstSeen;
	TArray<FString> ObjectRows;
	void Diagnose(double Wall);
	TArray<TPair<double,double>> MemoryHistory;
	void SetLive(bool bActive);
	TSharedPtr<SWidget> Panel;
	/** The 500x700 SCosmMonitor leaf; the host SBox is full-screen and self-hit-invisible. */
	TSharedPtr<SWidget> MonitorContent;
	/**
	 * Fixed-capacity frame-time ring. The old array shifted 300 doubles every
	 * frame to stay bounded, which is pure memmove for a value nothing reads
	 * out of order.
	 */
	struct FCosmFrameRing
	{
		static constexpr int32 Capacity = 300;
		double Values[Capacity] = {};
		int32 Head = 0;
		int32 Count = 0;

		void Reset() { Head = 0; Count = 0; }
		void Add(double Ms)
		{
			if (Count < Capacity) { Values[(Head + Count) % Capacity] = Ms; ++Count; }
			else { Values[Head] = Ms; Head = (Head + 1) % Capacity; }
		}
		double At(int32 Index) const { return Values[(Head + Index) % Capacity]; }
		/** Offset 0 is the newest frame. */
		double Latest(int32 Back) const { return At(Count - 1 - Back); }
		void CopyTo(TArray<double>& Out) const
		{
			Out.Reset(Count);
			for (int32 I = 0; I < Count; ++I) { Out.Add(At(I)); }
		}
	};
	FCosmFrameRing Frames;
	/** Longer wall-time ring (~14 s at 144 Hz) for the 0.1% low: a 300-frame
	 *  window's 0.1% quantile is just its single worst frame. */
	struct FCosmLongFrameRing
	{
		static constexpr int32 Capacity = 2048;
		double Values[Capacity] = {};
		int32 Head = 0;
		int32 Count = 0;

		void Add(double Ms)
		{
			if (Count < Capacity) { Values[(Head + Count) % Capacity] = Ms; ++Count; }
			else { Values[Head] = Ms; Head = (Head + 1) % Capacity; }
		}
		void CopyTo(TArray<double>& Out) const
		{
			Out.Reset(Count);
			for (int32 I = 0; I < Count; ++I) { Out.Add(Values[(Head + I) % Capacity]); }
		}
	};
	FCosmLongFrameRing LongFrames;
	double LastWall = 0, NextPublish = 0, NextProbe = 0;
	/** Last state actually written, so an idle monitor stops rewriting the file. */
	double LastWrittenEpoch = -1.0;
	double LastWriteWall = 0.0;
	void ResetWindow();
	FCosmFrameWindow Pending;
	double PriorTick[CosmLive::Count] = {};
	double WorstModules[CosmLive::Count] = {};
	double Previous[CosmLive::Count] = {};
	int32 BucketFrames = 0;
	double NextGpu = 0;
	bool bGpuRequested = false, bBenchmark = false;
	/** A command-line request to open the panel, retried until the viewport exists. */
	bool bWantPanel = false;
	bool bRestored = false, bLive = false, bRemote = false, bInitial = true, bStream = false;
	FString Directory;
	TFuture<bool> Write;
	/** When the in-flight telemetry write started, so a stalled one can be abandoned. */
	double WriteStartWall = 0.0;
};
