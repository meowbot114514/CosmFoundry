#include "CosmTimeSubsystem.h"

#include "CosmArchTrace.h"
#include "Performance/CosmPerf.h"

#include "Stats/Stats.h"
#include "Engine/World.h"

namespace
{
	struct FTimePerfMetrics
	{
		CosmPerf::FCosmPerfMetricHandle RequestedWarp = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.requested_warp_ratio"),
			ECosmPerfMetricType::Gauge, TEXT("ratio"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle EffectiveWarp = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.effective_warp_ratio"),
			ECosmPerfMetricType::Gauge, TEXT("ratio"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle MeasuredWarp = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.measured_warp_ratio"),
			ECosmPerfMetricType::Gauge, TEXT("ratio"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle WarpCap = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.warp_cap_ratio"),
			ECosmPerfMetricType::Gauge, TEXT("ratio"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle Locked = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.warp_locked"),
			ECosmPerfMetricType::Gauge, TEXT("bool"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle RealDeltaMs = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.real_delta_ms"),
			ECosmPerfMetricType::Gauge, TEXT("ms"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle UniverseDeltaSec = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.universe_delta_s"),
			ECosmPerfMetricType::Gauge, TEXT("s"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle UniverseTimeSec = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.universe_time_s"),
			ECosmPerfMetricType::Gauge, TEXT("s"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle StepCount = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.step_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle AdvanceCostMs = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.advance_cost_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle JumpCount = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.jump_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle LockChangeCount = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.lock_change_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Core.Time"));
		CosmPerf::FCosmPerfMetricHandle CapChangeCount = CosmPerf::RegisterMetric(
			TEXT("cosm.core.time.cap_change_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Core.Time"));
	};

	FTimePerfMetrics& GetTimePerfMetrics()
	{
		static FTimePerfMetrics Metrics;
		return Metrics;
	}
}

// Fine control near a planet (1x..4x), then decade steps for deterministic
// deep-space coasting. The controller applies a proximity cap so these large
// rates are only reachable away from a body.
TArray<double> UCosmTimeSubsystem::WarpRates = TArray<double>({
	1.0, 2.0, 3.0, 4.0,
	10.0, 100.0, 1000.0, 10000.0, 100000.0 });

const TArray<double>& UCosmTimeSubsystem::GetWarpRates()
{
	return WarpRates;
}

void UCosmTimeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Tickable world subsystems normally run after actor physics. Advancing there
	// puts the rotating terrain one frame ahead of its vessels and landing pads.
	if (GetWorld()->IsGameWorld())
	{
		FWorldDelegates::OnWorldPreActorTick.AddWeakLambda(this,
			[this](UWorld* World, ELevelTick TickType, float DeltaSeconds)
			{
				if (World == GetWorld() && TickType != LEVELTICK_TimeOnly && World->HasBegunPlay())
				{
					AdvanceAndGetDelta(DeltaSeconds);
				}
			});
	}
	LastStep = FCosmSimulationStep{};
	WarpIndex = 0;
	bWarpLocked = false;
	bUseCustomRate = false;
	CustomWarpRate = 1.0;
	WarpRateCap = 100000.0;
	FlightWarpRateCap = 100000.0;
}

void UCosmTimeSubsystem::SetWarpRateCap(double NewCap)
{
	COSM_ARCH_SCOPE_CAT(TEXT("SetWarpRateCap"), TEXT("Time"));
	const double OldCap = GetWarpRateCap();
	WarpRateCap = FMath::Clamp(NewCap, 0.1, 100000.0);
	if (CosmPerf::IsCapturing())
	{
		FTimePerfMetrics& Metrics = GetTimePerfMetrics();
		CosmPerf::SetGauge(Metrics.WarpCap, GetWarpRateCap());
		if (!FMath::IsNearlyEqual(OldCap, GetWarpRateCap()))
		{
			CosmPerf::AddCounter(Metrics.CapChangeCount);
		}
	}
}

void UCosmTimeSubsystem::SetUniverseTime(double NewTimeSec)
{
	COSM_ARCH_SCOPE_CAT(TEXT("SetUniverseTime"), TEXT("Time"));
	PendingUniverseSec = 0.0;
	LastEffectiveRate = GetEffectiveWarpRate();
	LastStep = {NewTimeSec, NewTimeSec, 0.0, GetEffectiveWarpRate()};
	CosmPerf::SetUniverseTime(NewTimeSec);
	if (CosmPerf::IsCapturing())
	{
		FTimePerfMetrics& Metrics = GetTimePerfMetrics();
		CosmPerf::AddCounter(Metrics.JumpCount);
		CosmPerf::SetGauge(Metrics.UniverseTimeSec, NewTimeSec);
	}
}

void UCosmTimeSubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldPreActorTick.RemoveAll(this);
	StepAdvanced.Clear();
	Super::Deinitialize();
}

double UCosmTimeSubsystem::GetEffectiveWarpRate() const
{
	if (bWarpLocked)
	{
		return 1.0;
	}
	return FMath::Max(0.1, FMath::Min(GetRequestedWarpRate(), GetWarpRateCap()));
}

double UCosmTimeSubsystem::GetRequestedWarpRate() const
{
	if (bUseCustomRate)
	{
		return FMath::Clamp(CustomWarpRate, 0.1, 100000.0);
	}
	return WarpRates[WarpIndex];
}

void UCosmTimeSubsystem::WarpUp()
{
	bUseCustomRate = false;
	WarpIndex = FMath::Min(WarpIndex + 1, WarpRates.Num() - 1);
	ClampWarpIndex();
}

void UCosmTimeSubsystem::WarpDown()
{
	bUseCustomRate = false;
	WarpIndex = FMath::Max(WarpIndex - 1, 0);
}

void UCosmTimeSubsystem::SetWarpIndex(int32 NewIndex)
{
	COSM_ARCH_SCOPE_CAT(TEXT("SetWarpIndex"), TEXT("Time"));
	const double OldRate = GetRequestedWarpRate();
	bUseCustomRate = false;
	WarpIndex = NewIndex;
	ClampWarpIndex();
	// Only a real rate change invalidates the backlog; repeated writes of the
	// same preset (the controller does this every frame) must not drop time.
	if (!FMath::IsNearlyEqual(OldRate, GetRequestedWarpRate()))
	{
		CancelledUniverseSec += PendingUniverseSec;
		PendingUniverseSec = 0.0;
	}
}

void UCosmTimeSubsystem::SetWarpRate(double NewRate)
{
	const double OldRate = GetRequestedWarpRate();
	bUseCustomRate = true;
	CustomWarpRate = FMath::Clamp(NewRate, 0.1, 100000.0);
	if (!FMath::IsNearlyEqual(OldRate, GetRequestedWarpRate()))
	{
		CancelledUniverseSec += PendingUniverseSec;
		PendingUniverseSec = 0.0;
	}
}

void UCosmTimeSubsystem::AddUniverseTime(double Seconds)
{
	if (FMath::IsFinite(Seconds))
	{
		SetUniverseTime(GetUniverseTime() + Seconds);
	}
}

void UCosmTimeSubsystem::SetWarpLocked(bool bLocked)
{
	if (bWarpLocked != bLocked)
	{
		bWarpLocked = bLocked;
		if (CosmPerf::IsCapturing())
		{
			FTimePerfMetrics& Metrics = GetTimePerfMetrics();
			CosmPerf::SetGauge(Metrics.Locked, bWarpLocked ? 1.0 : 0.0);
			CosmPerf::AddCounter(Metrics.LockChangeCount);
		}
	}
}

void UCosmTimeSubsystem::ClampWarpIndex()
{
	if (!WarpRates.IsValidIndex(WarpIndex))
	{
		WarpIndex = FMath::Clamp(WarpIndex, 0, WarpRates.Num() - 1);
	}
}

double UCosmTimeSubsystem::AdvanceAndGetDelta(double RealDeltaTime)
{
	const bool bCapture = CosmPerf::IsCapturing();
	const double PerfStartSec = bCapture ? FPlatformTime::Seconds() : 0.0;

	// Sanitise the frame delta once so a paused/NaN frame cannot poison the
	// carried universe backlog.
	const double SafeRealDelta = FMath::IsFinite(RealDeltaTime)
		? FMath::Max(RealDeltaTime, 0.0) : 0.0;
	const double Rate = GetEffectiveWarpRate();
	// A rate drop (WarpDown, flight cap, safety slowdown) must cancel the
	// backlog accumulated at the old rate; otherwise the clock would keep
	// rushing for seconds after the player dropped to 1x.
	if (Rate + 1.0e-9 < LastEffectiveRate)
	{
		CancelledUniverseSec += PendingUniverseSec;
		PendingUniverseSec = 0.0;
	}
	LastEffectiveRate = Rate;
	// High warp at low frame rate asks for far more universe time than one
	// frame should hand to the simulation. Carry the remainder instead of
	// dropping it; the budget covers 20 FPS at 100000x (5000 s/frame).
	constexpr double MaxUniverseStepSec = 8000.0;
	PendingUniverseSec += SafeRealDelta * Rate;
	double UniDelta = FMath::Min(PendingUniverseSec, MaxUniverseStepSec);
	const double Start = GetUniverseTime();
	// Never step past the earliest pending event: ignition, SOI crossing or
	// contact. Stop exactly on the event time (do not reconstruct it as
	// Start + (Event - Start), which can round a fraction of an ulp past the
	// event) and carry only the tail. The tail stays pending until the owners
	// handle their events.
	double End = Start + UniDelta;
	const double NextEventSec = GetNextEventTime(Start);
	if (NextEventSec > Start && NextEventSec - Start <= UniDelta)
	{
		End = NextEventSec;
		UniDelta = FMath::Max(0.0, End - Start);
	}
	PendingUniverseSec = FMath::Max(0.0, PendingUniverseSec - UniDelta);
	LastStep = {Start, End, SafeRealDelta, Rate};
	StepAdvanced.Broadcast(LastStep);

	CosmPerf::SetUniverseTime(LastStep.EndUniverseTimeSec);
	if (bCapture)
	{
		FTimePerfMetrics& Metrics = GetTimePerfMetrics();
		const double MeasuredRate = SafeRealDelta > UE_SMALL_NUMBER
			? UniDelta / SafeRealDelta : 0.0;
		CosmPerf::AddCounter(Metrics.StepCount);
		CosmPerf::SetGauge(Metrics.RequestedWarp, GetRequestedWarpRate());
		CosmPerf::SetGauge(Metrics.EffectiveWarp, Rate);
		CosmPerf::SetGauge(Metrics.MeasuredWarp, MeasuredRate);
		CosmPerf::SetGauge(Metrics.WarpCap, GetWarpRateCap());
		CosmPerf::SetGauge(Metrics.Locked, bWarpLocked ? 1.0 : 0.0);
		CosmPerf::SetGauge(Metrics.RealDeltaMs, SafeRealDelta * 1000.0);
		CosmPerf::SetGauge(Metrics.UniverseDeltaSec, UniDelta);
		CosmPerf::SetGauge(Metrics.UniverseTimeSec, LastStep.EndUniverseTimeSec);
		CosmPerf::RecordDuration(
			Metrics.AdvanceCostMs, (FPlatformTime::Seconds() - PerfStartSec) * 1000.0);
	}
	return UniDelta;
}

void UCosmTimeSubsystem::Tick(float DeltaTime)
{
	if (!GetWorld()->IsGameWorld()) { AdvanceAndGetDelta(DeltaTime); }
}

TStatId UCosmTimeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmTimeSubsystem, STATGROUP_Tickables);
}

UCosmTimeSubsystem::FCosmEventHandle UCosmTimeSubsystem::RegisterEvent(double UniverseTimeSec)
{
	const FCosmEventHandle Handle = NextEventHandle++;
	ScheduledEvents.Add(Handle, UniverseTimeSec);
	return Handle;
}

void UCosmTimeSubsystem::UpdateEvent(FCosmEventHandle Handle, double UniverseTimeSec)
{
	if (ScheduledEvents.Contains(Handle))
	{
		ScheduledEvents[Handle] = UniverseTimeSec;
	}
}

void UCosmTimeSubsystem::UnregisterEvent(FCosmEventHandle Handle)
{
	ScheduledEvents.Remove(Handle);
}

void UCosmTimeSubsystem::ClearAllEvents()
{
	ScheduledEvents.Reset();
}

double UCosmTimeSubsystem::GetNextEventTime(double UniverseTimeSec) const
{
	double BestSec = -1.0;
	for (const TPair<FCosmEventHandle, double>& Entry : ScheduledEvents)
	{
		if (Entry.Value > UniverseTimeSec && (BestSec < 0.0 || Entry.Value < BestSec))
		{
			BestSec = Entry.Value;
		}
	}
	return BestSec;
}