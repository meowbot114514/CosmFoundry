#include "CosmTimeSubsystem.h"

#include "CosmArchTrace.h"

#include "Stats/Stats.h"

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
	WarpRateCap = FMath::Clamp(NewCap, 0.1, 100000.0);
}

void UCosmTimeSubsystem::SetUniverseTime(double NewTimeSec)
{
	COSM_ARCH_SCOPE_CAT(TEXT("SetUniverseTime"), TEXT("Time"));
	LastStep = {NewTimeSec, NewTimeSec, 0.0f, GetEffectiveWarpRate()};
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
	const double Rate = GetEffectiveWarpRate();
	const double UniDelta = static_cast<double>(RealDeltaTime) * Rate;
	const double Start = GetUniverseTime();
	LastStep = {Start, Start + UniDelta, RealDeltaTime, Rate};
	StepAdvanced.Broadcast(LastStep);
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
