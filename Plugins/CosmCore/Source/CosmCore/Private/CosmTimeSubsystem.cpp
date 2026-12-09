#include "CosmTimeSubsystem.h"

#include "CosmArchTrace.h"
#include "Performance/CosmPerf.h"

#include "Stats/Stats.h"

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
	LastStep = {NewTimeSec, NewTimeSec, 0.0f, GetEffectiveWarpRate()};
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
	bUseCustomRate = false;
	WarpIndex = NewIndex;
	ClampWarpIndex();
}

void UCosmTimeSubsystem::SetWarpRate(double NewRate)
{
	bUseCustomRate = true;
	CustomWarpRate = FMath::Clamp(NewRate, 0.1, 100000.0);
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

double UCosmTimeSubsystem::AdvanceAndGetDelta(float RealDeltaTime)
{
	const bool bCapture = CosmPerf::IsCapturing();
	const double PerfStartSec = bCapture ? FPlatformTime::Seconds() : 0.0;

	const double Rate = GetEffectiveWarpRate();
	const double UniDelta = static_cast<double>(RealDeltaTime) * Rate;
	const double Start = GetUniverseTime();
	LastStep = {Start, Start + UniDelta, RealDeltaTime, Rate};
	StepAdvanced.Broadcast(LastStep);

	CosmPerf::SetUniverseTime(LastStep.EndUniverseTimeSec);
	if (bCapture)
	{
		FTimePerfMetrics& Metrics = GetTimePerfMetrics();
		const double MeasuredRate = RealDeltaTime > UE_SMALL_NUMBER
			? UniDelta / static_cast<double>(RealDeltaTime) : 0.0;
		CosmPerf::AddCounter(Metrics.StepCount);
		CosmPerf::SetGauge(Metrics.RequestedWarp, GetRequestedWarpRate());
		CosmPerf::SetGauge(Metrics.EffectiveWarp, Rate);
		CosmPerf::SetGauge(Metrics.MeasuredWarp, MeasuredRate);
		CosmPerf::SetGauge(Metrics.WarpCap, GetWarpRateCap());
		CosmPerf::SetGauge(Metrics.Locked, bWarpLocked ? 1.0 : 0.0);
		CosmPerf::SetGauge(Metrics.RealDeltaMs, static_cast<double>(RealDeltaTime) * 1000.0);
		CosmPerf::SetGauge(Metrics.UniverseDeltaSec, UniDelta);
		CosmPerf::SetGauge(Metrics.UniverseTimeSec, LastStep.EndUniverseTimeSec);
		CosmPerf::RecordDuration(
			Metrics.AdvanceCostMs, (FPlatformTime::Seconds() - PerfStartSec) * 1000.0);
	}
	return UniDelta;
}

void UCosmTimeSubsystem::Tick(float DeltaTime)
{
	AdvanceAndGetDelta(DeltaTime);
}

TStatId UCosmTimeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmTimeSubsystem, STATGROUP_Tickables);
}
