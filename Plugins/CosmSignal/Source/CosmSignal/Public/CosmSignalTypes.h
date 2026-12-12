#pragma once

#include "CoreMinimal.h"
#include "CosmVesselTypes.h"
#include "CosmSignalTypes.generated.h"

/**
 * One opaque body used by the signal solver. A body blocks any segment that
 * passes through its solid sphere; its atmosphere adds absorption but does not
 * block radio.
 */
USTRUCT(BlueprintType)
struct FCosmSignalBody
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FName Name;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FVector PositionM = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double RadiusM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double AtmosphereTopM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	bool bOpaque = true;
};

/** A vessel, ground station or relay satellite participating in the graph. */
USTRUCT(BlueprintType)
struct FCosmSignalTerminal
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FName Id;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FVector PositionM = FVector::ZeroVector;

	/** Multiple radios; the solver picks the best compatible pair. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	TArray<FCosmAntennaSpec> Antennas;

	/** Ground stations are route destinations (DSN, colony uplink). */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	bool bGroundStation = false;

	/** Explicit relay flag; antennas with bCanRelay also qualify. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	bool bRelay = false;

	/** Preserve the map endpoint and diagnostics when its radio loses power. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	bool bPowered = true;

	bool CanRelay() const
	{
		if (!bPowered)
		{
			return false;
		}
		if (bRelay)
		{
			return true;
		}
		for (const FCosmAntennaSpec& Antenna : Antennas)
		{
			if (Antenna.bCanRelay)
			{
				return true;
			}
		}
		return false;
	}

	bool HasAnyAntenna() const
	{
		if (!bPowered)
		{
			return false;
		}
		for (const FCosmAntennaSpec& Antenna : Antennas)
		{
			if (Antenna.IsValidAntenna())
			{
				return true;
			}
		}
		return false;
	}
};

/** Result of one point-to-point link. */
USTRUCT(BlueprintType)
struct FCosmSignalLink
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	bool bValid = false;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double DistanceM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double FrequencyHz = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FName Band;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double PathLossDb = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double AtmosphericLossDb = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double ReceivedPowerDbW = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double SnrDb = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double MarginDb = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double DataRateBps = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double LatencySec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	bool bOccluded = false;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FName Blocker;
};

/** A relay path from a terminal to a ground station. */
USTRUCT(BlueprintType)
struct FCosmSignalRoute
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	bool bConnected = false;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	TArray<FName> Path;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	TArray<FCosmSignalLink> Links;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double MinMarginDb = -1.0e9;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double TotalLatencySec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double DataRateBps = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FName BlockedBy;
};

/** Cached per-vessel result exposed by the subsystem/console. */
USTRUCT(BlueprintType)
struct FCosmSignalStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FName TerminalId;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	bool bConnected = false;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	int32 Hops = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FCosmSignalRoute Route;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FString Summary;
};
