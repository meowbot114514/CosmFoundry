#pragma once

#include "CoreMinimal.h"
#include "CosmFlightLog.generated.h"

/** Measured at the vessel state epoch, in the named body's inertial frame.
 *  Altitudes are metres above the reference radius. Speeds are metres/second. */
USTRUCT()
struct FCosmFlightSample
{
	GENERATED_BODY()

	UPROPERTY() double EpochSec = 0.0;
	UPROPERTY() FName Body;
	UPROPERTY() FVector PositionRelM = FVector::ZeroVector;
	UPROPERTY() FVector VelocityRelMps = FVector::ZeroVector;
	UPROPERTY() bool bHasSurface = false;
	UPROPERTY() double AltitudeM = 0.0;
	UPROPERTY() bool bBoundOrbit = false;
	UPROPERTY() double ApoapsisM = 0.0;
	UPROPERTY() double PeriapsisM = 0.0;
	UPROPERTY() double FuelKg = 0.0;
	UPROPERTY() int32 Stage = 0;
	UPROPERTY() double Throttle = 0.0;
	UPROPERTY() double AvailableTwr = 0.0;
	UPROPERTY() double DynamicPressurePa = 0.0;

	double VerticalSpeedMps() const { return FVector::DotProduct(VelocityRelMps, PositionRelM.GetSafeNormal()); }
};

/** Rolling flight recorder. Sample(0) is the oldest retained measurement. */
USTRUCT()
struct FCosmFlightLog
{
	GENERATED_BODY()

	static constexpr int32 Capacity = 4096;
	UPROPERTY() FGuid VesselId;
	UPROPERTY() bool bRecording = false;
	UPROPERTY() TArray<FCosmFlightSample> Samples;
	UPROPERTY() int32 Oldest = 0;

	const FCosmFlightSample& Sample(int32 Index) const;
	/** Chronological index, clamped to the oldest sample if the epoch has expired. */
	int32 FindSample(double EpochSec) const;
	void Append(const FCosmFlightSample& Value);
};
