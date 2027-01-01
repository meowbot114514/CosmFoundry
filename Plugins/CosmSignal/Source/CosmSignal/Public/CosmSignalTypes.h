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

	/** Root star: contributes solar noise to a directional receiver aimed near it. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	bool bStar = false;

	/** Rain rate at this body in mm/h (0 = dry). Attenuates paths crossing its lower atmosphere. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double RainRateMmPerHour = 0.0;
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

	/** Terminal attitude in universe axes; used by body-fixed antennas. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FQuat Attitude = FQuat::Identity;

	/** Attitude/pointing error in degrees added to body-fixed antenna offsets. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double AttitudeErrorDeg = 0.0;

	/**
	 * Ground-station power budget (SIG-T19). A station needs this many units
	 * of available Power stock from its colony district; stations sharing one
	 * district are served by descending PowerPriority while the stock covers
	 * their cumulative demand. Fixed stations and auto DSN are not budgeted.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double PowerDemandUnits = 1.0;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	int32 PowerPriority = 0;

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

	/** Combined Tx + Rx pointing loss (SIG-T15); 0 for isotropic/tracking antennas. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double PointingLossDb = 0.0;

	/** Rain attenuation along the lower atmosphere (SIG-T15); already included in PathLossDb. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double RainLossDb = 0.0;

	/** Extra receiver noise floor from the star near the receive beam (SIG-T15), dB. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double SolarNoiseDb = 0.0;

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

/**
 * Optional high-fidelity link/protocol model (SIG-T20). Defaults are all off
 * so the legacy full-duplex, lossless-throughput model is unchanged.
 */
USTRUCT(BlueprintType)
struct FCosmSignalModelOptions
{
	GENERATED_BODY()

	/** Every intermediate relay is half-duplex: relay routes (>= 2 hops) run at half rate. */
	UPROPERTY(SaveGame, BlueprintReadOnly, Category = "Signal")
	bool bHalfDuplexRelays = false;

	/** Retransmission overhead: rate factor 1 - 0.5*exp(-max(minMargin,0)/6). */
	UPROPERTY(SaveGame, BlueprintReadOnly, Category = "Signal")
	bool bRetransmission = false;

	/** Fixed protocol overhead fraction (0..0.9) removed from the effective rate. */
	UPROPERTY(SaveGame, BlueprintReadOnly, Category = "Signal")
	double ProtocolOverhead = 0.0;
};

/** One concurrent data flow competing for shared link capacity (SIG-T13). */
USTRUCT(BlueprintType)
struct FCosmSignalFlow
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FName Id;

	/** Connected route whose links carry the flow. Path and Links must match. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FCosmSignalRoute Route;

	/** Higher priority classes are served before lower ones. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	int32 Priority = 0;

	/** Share weight inside one priority class; <= 0 receives no capacity. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double Weight = 1.0;

	/** Requested rate in bits/s; <= 0 means elastic (use the fair share). */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double DemandBps = 0.0;
};

/** Rate granted to one flow by AllocateSharedBandwidth. */
USTRUCT(BlueprintType)
struct FCosmSignalAllocation
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	FName Id;

	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	double GrantedBps = 0.0;

	/** True when the flow received its full requested demand. */
	UPROPERTY(BlueprintReadOnly, Category = "Signal")
	bool bDemandLimited = false;
};

/**
 * One registered ground station persisted with the world. BodyName is empty
 * for a fixed universe position; otherwise PositionM is an offset in metres
 * from that body's centre, so the station follows the body after reload.
 */
USTRUCT(BlueprintType)
struct FCosmSignalStationRecord
{
	GENERATED_BODY()

	UPROPERTY(SaveGame)
	FName Id;

	UPROPERTY(SaveGame)
	FName BodyName;

	UPROPERTY(SaveGame)
	FVector PositionM = FVector::ZeroVector;

	UPROPERTY(SaveGame)
	TArray<FCosmAntennaSpec> Antennas;

	/** Explicit relay flag (antennas with bCanRelay also qualify). */
	UPROPERTY(SaveGame)
	bool bRelay = true;

	/** Colony-grid power budget for this station (SIG-T19). */
	UPROPERTY(SaveGame)
	double PowerDemandUnits = 1.0;

	UPROPERTY(SaveGame)
	int32 PowerPriority = 0;
};

/**
 * Signal network state persisted in a world save. Old saves leave bValid
 * false; restoring a valid state replaces the registered ground stations and
 * restores auto-DSN mode. Relay vessels are restored by the vessel save, and
 * their active antennas/power are solved again on the next refresh.
 */
USTRUCT(BlueprintType)
struct FCosmSignalNetworkState
{
	GENERATED_BODY()

	UPROPERTY(SaveGame)
	bool bValid = false;

	UPROPERTY(SaveGame)
	bool bAutoGroundStations = true;

	UPROPERTY(SaveGame)
	TArray<FCosmSignalStationRecord> GroundStations;

	/** Optional per-body manual rain rate (mm/h) applied to signal links. */
	UPROPERTY(SaveGame)
	TMap<FName, double> BodyRainRates;

	/** Enables deterministic automatic rainfall for bodies without a manual rate. */
	UPROPERTY(SaveGame)
	bool bAutoWeather = false;

	/** Optional high-fidelity model options (all off by default). */
	UPROPERTY(SaveGame)
	FCosmSignalModelOptions Model;
};
