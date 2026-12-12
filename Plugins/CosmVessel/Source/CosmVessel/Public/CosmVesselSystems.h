#pragma once

#include "CoreMinimal.h"
#include "CosmVesselSystems.generated.h"

class UVesselDefinition;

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

	bool IsValid() const;
};

/** Electrical totals of the installed parts. Rebuild only on assembly changes. */
struct COSMVESSEL_API FCosmElectricalBus
{
	double CapacityEC = 0.0;
	double ChargeEC = 0.0;
	double SolarECPerSec = 0.0;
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
	void Advance(double ElapsedSec, bool bSunlit, bool bSas, double RcsPulseSec);
};

namespace CosmVesselSystems
{
	/** Visibility of the star along a finite segment. All positions in universe metres at one epoch. */
	COSMVESSEL_API bool OccludesStar(const FVector& ShipM, const FVector& StarM, const FVector& CentreM, double RadiusM);
	/** Transfer in one shared unit, either kg or EC. Returns the quantity actually moved. */
	COSMVESSEL_API double Transfer(double& From, double& To, double Capacity, double Requested);
}
