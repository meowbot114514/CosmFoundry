#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmTelemetry.h"
#include "CosmTelemetrySubsystem.generated.h"

class ACosmPlayerController;
class AVessel;
struct FCosmSimulationStep;

/**
 * Always-on flight telemetry with independent automatic disk export.
 *
 * - Samples every vessel at 0.25 s simulated time into a fixed-capacity ring
 *   (used by the six visualization windows for sparklines, trails and the
 *   ground track).
 * - Detects flight events (stage, ignition, SOI, apsides, guidance transitions,
 *   docking, contact) into a bounded event ring.
 * - Independently writes the primary vessel's samples and all events to
 *   Saved/Telemetry/Flights/flight-<stamp>-samples.csv / -events.csv and a
 *   summary JSON. Export is buffered and rotates by size; it does not depend
 *   on the opt-in flight recorder.
 * - Builds the shared visualization snapshot at most every 1/15 s.
 */
UCLASS()
class UCosmTelemetrySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UCosmTelemetrySubsystem* Get(const UObject* WorldContext);

	void SetAutoExportEnabled(bool bEnabled) { bAutoExport = bEnabled; }
	bool IsAutoExportEnabled() const { return bAutoExport; }
	const FString& GetSampleLogPath() const { return SamplePath; }
	const FString& GetEventLogPath() const { return EventPath; }
	const FString& GetSummaryPath() const { return SummaryPath; }
	const FString& GetTelemetryDirectory() const { return Directory; }
	void FlushExports();
	int64 GetExportedSampleRows() const { return ExportedSamples; }
	int64 GetExportedEventRows() const { return ExportedEvents; }
	int32 GetRotationIndex() const { return RotationIndex; }
	double GetLastSnapshotMs() const { return LastSnapshotMs; }
	double GetLastPaintMs() const { return LastPaintMs; }
	void SetLastPaintMs(double Ms) const { LastPaintMs = Ms; }

	/** Shared live snapshot for the visualization windows (15 Hz cache). */
	const FCosmVisualizationSnapshot& GetSnapshot(ACosmPlayerController& Controller);
	/** Un-cached snapshot; used by tests and by the cache above. */
	FCosmVisualizationSnapshot BuildSnapshot(ACosmPlayerController& Controller) const;
	void InvalidateSnapshot() { CachedSnapshotWall = -1.0; }

	int32 GetSampleCount(const FGuid& VesselId) const;
	const TArray<FCosmTelemetryEvent>& GetEvents() const { return Events; }

private:
	struct FVesselState
	{
		TWeakObjectPtr<AVessel> Vessel;
		double LastSampleEpoch = -1.0e9;
		double LastSeenWall = 0.0;
		FCosmVizSampleRing Ring;
		bool bHasPrevious = false;
		FCosmBodyHandle PreviousBody;
		int32 PreviousStage = -1;
		double PreviousThrustN = 0.0;
		double PreviousVerticalSpeed = 0.0;
		bool bPreviousBound = false;
		uint8 PreviousGuidanceKind = 0;
		uint8 PreviousGuidancePhase = 0;
		bool bPreviousNodeBurn = false;
		bool bPreviousDocked = false;
		bool bPreviousContact = false;
		bool bPreviousAutoTransfer = false;
	};

	void OnStep(const FCosmSimulationStep& Step);
	void UpdateVessel(AVessel& Vessel, FVesselState& State, double NowSec, bool bPrimary, double WallNow);
	void AddEvent(const FGuid& VesselId, const FString& VesselName, ECosmTelemetryEventKind Kind,
		const FString& Detail, double NowSec, bool bWarning, bool bWriteCsv,
		double MassKg = -1.0, double FuelKg = -1.0);
	void QueueSampleRow(const FCosmTelemetrySample& Sample, const FGuid& VesselId, const FString& VesselName);
	void QueueEventRow(const FCosmTelemetryEvent& Event);
	void FlushBuffers(bool bForce);
	void StartExportSegment();
	void WriteSummaryFile();
	void ResetEdgeState(FVesselState& State);

	TMap<FGuid, FVesselState> VesselStates;
	TArray<FCosmTelemetryEvent> Events;

	bool bAutoExport = true;
	FString Directory;
	FString SessionStamp;
	FString SamplePath;
	FString EventPath;
	FString SummaryPath;
	FString PendingSamples;
	FString PendingEvents;
	int32 PendingSampleLines = 0;
	int32 PendingEventLines = 0;
	int64 TotalSampleRows = 0;
	int64 TotalEventRows = 0;
	int64 ExportedSamples = 0;
	int64 ExportedEvents = 0;
	int32 RotationIndex = 0;
	double LastFlushWall = 0.0;
	double ExportStartUtc = 0.0;
	TFuture<void> ExportWrite;
	bool bSampleFileCreated = false;
	bool bEventFileCreated = false;

	mutable FCosmVisualizationSnapshot CachedSnapshot;
	mutable double CachedSnapshotWall = -1.0;
	mutable TWeakObjectPtr<ACosmPlayerController> CachedController;
	mutable double LastSnapshotMs = 0.0;
	mutable double LastPaintMs = 0.0;
};
