#pragma once

#include "CoreMinimal.h"
#include "CosmSun.h"
#include "CosmVesselSystems.generated.h"

class UVesselDefinition;
class UCosmOrbitSubsystem;

/** Saved by mount, not by part type. Multiple identical parts heat independently. */
USTRUCT()
struct COSMVESSEL_API FCosmPartHeat
{
	GENERATED_BODY()

	UPROPERTY() FGuid InstanceId;
	UPROPERTY() FName PartId;
	UPROPERTY() double TemperatureK = 300.0;
	UPROPERTY() double AblatedKg = 0.0;
	/** -1 marks a legacy save or a part without a core. */
	UPROPERTY() double CoreTemperatureK = -1.0;
};

/** Stored once per hull. A -1 charge marks a legacy save with no electrical state. */
USTRUCT()
struct COSMVESSEL_API FCosmVesselSystemsState
{
	GENERATED_BODY()

	UPROPERTY() double ChargeEC = -1.0;
	UPROPERTY() bool bRequiresElectricalPower = false;
	UPROPERTY() bool bPowerUnavailable = false;
	UPROPERTY() bool bImpactDamage = false;
	UPROPERTY() bool bStructureLost = false;
	UPROPERTY() double HullTemperatureK = 300.0;
	UPROPERTY() double ImpactSpeedMps = 0.0;
	/** Body-relative incoming velocity at the first contact of an ongoing touchdown. */
	UPROPERTY() TOptional<FVector> TerrainContactMps;
	UPROPERTY() TOptional<double> GroundContactRadiusM;
	UPROPERTY() double GroundContactOffsetM = 0.0;
	UPROPERTY() bool bHasLaunchPadSupport = false;
	/** Canopy state survives save/load so a deployed chute stays deployed. */
	UPROPERTY() bool bParachutesDeployed = false;
	/** 0 stowed, 1 drogue, 2 main. Old saves leave this at 0. */
	UPROPERTY() int32 ChutePhase = 0;
	/** Shield mass burned away by ablation, kg. */
	UPROPERTY() double AblatedMassKg = 0.0;
	/** Empty in legacy saves. New saves retain the aggregate fields above. */
	UPROPERTY() TArray<FCosmPartHeat> ThermalParts;
	UPROPERTY() double ThermalFailureDelaySec = 0.0;
	UPROPERTY() bool bBurnedOut = false;
	/** S27 optional joint damage per structural edge (0..1); empty in older saves. */
	UPROPERTY() TArray<double> JointDamage;
	/** S27 optional peak-hold utilization envelope per structural edge; empty in older saves. */
	UPROPERTY() TArray<double> JointDamageEnvelope;

	bool IsValid() const;
};

/** Electrical totals of the installed parts. Rebuild only on assembly changes. */
struct COSMVESSEL_API FCosmElectricalBus
{
	double CapacityEC = 0.0;
	double ChargeEC = 0.0;
	double SolarECPerSec = 0.0;
	/** Engine-driven generation at the current throttle, EC/s. */
	double GeneratorECPerSec = 0.0;
	double StandbyECPerSec = 0.0;
	double GenerationECPerSec = 0.0;
	double DrawECPerSec = 0.0;
	bool bRequiresPower = false;

	bool IsInstalled() const { return CapacityEC > 0.0 || SolarECPerSec > 0.0; }
	bool IsPowered() const
	{
		return (!bRequiresPower && !IsInstalled()) || ChargeEC > 0.0
			|| (GenerationECPerSec > 0.0 && GenerationECPerSec >= DrawECPerSec);
	}
	double FillFraction() const { return CapacityEC > 0.0 ? ChargeEC / CapacityEC : 1.0; }
	void Configure(const UVesselDefinition& Definition, int32 FirstStage, double Fill);
	/** SunVisibility is the 0..1 fraction of the star disc that is visible. */
	void Advance(double ElapsedSec, double SunVisibility, bool bSas, double RcsPulseSec, double Throttle = 0.0);
};

namespace CosmSolarSettlement
{
	/**
	 * Settles the electrical bus across [StartEpochSec, StartEpochSec + TotalSec]
	 * in <=10 s slices, sampling the sun visibility (all occluders except the
	 * star) at each slice midpoint. One long interval must not be settled with a
	 * single sample: a coast can pass through a full eclipse and back.
	 */
	COSMVESSEL_API void Settle(FCosmElectricalBus& Bus, const FVector& ShipUniM,
		double StartEpochSec, double TotalSec, bool bSas, double RcsPulseSec,
		const UCosmOrbitSubsystem& Orbit);

	/** Per-slice ship position (universe metres at MidSec). */
	using FShipPositionSampler = TFunction<FVector(double MidSec)>;

	/** Per-slice star + occluder snapshot. Returns false when the star is unknown. */
	using FOccluderSampler = TFunction<bool(double MidSec, const FVector& ShipUniM,
		FVector& OutStarUniM, TArray<CosmSun::FCosmSunOccluder>& OutOccluders)>;

	/**
	 * Core settlement loop with caller-provided samplers. The orbit-aware
	 * overloads build these from UCosmOrbitSubsystem; tests can feed analytic
	 * trajectories without a world.
	 */
	/** Straight-line sample inside an already-simulated interval [Start, End]. */
	COSMVESSEL_API FShipPositionSampler MakeLinearIntervalSampler(
		const FVector& StartPosM, const FVector& EndPosM, double StartSec, double EndSec);

	COSMVESSEL_API void SettleSampled(FCosmElectricalBus& Bus,
		double StartEpochSec, double TotalSec, bool bSas, double RcsPulseSec,
		const FShipPositionSampler& ShipAtSec, const FOccluderSampler& OccludersAtSec);

	/**
	 * Same settlement, but the ship position is re-evaluated for every slice.
	 * A fixed start/end position misses an eclipse that happens mid-interval
	 * while both endpoints are in sunlight.
	 */
	COSMVESSEL_API void Settle(FCosmElectricalBus& Bus,
		double StartEpochSec, double TotalSec, bool bSas, double RcsPulseSec,
		const UCosmOrbitSubsystem& Orbit, const FShipPositionSampler& ShipAtSec);
}

namespace CosmVesselSystems
{
	/** Visibility of the star along a finite segment. All positions in universe metres at one epoch. */
	COSMVESSEL_API bool OccludesStar(const FVector& ShipM, const FVector& StarM, const FVector& CentreM, double RadiusM);
	/** Transfer in one shared unit, either kg or EC. Returns the quantity actually moved. */
	COSMVESSEL_API double Transfer(double& From, double& To, double Capacity, double Requested);
}
