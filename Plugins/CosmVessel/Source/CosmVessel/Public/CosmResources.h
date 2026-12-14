#pragma once

#include "CoreMinimal.h"
#include "CosmResources.generated.h"

/**
 * Generic resource registry and containers (handoff 2026-12-13, S7).
 *
 * The simulation currently stores propellant per stage and electrical charge on
 * the bus. This module is the shared vocabulary for both: a typed resource
 * registry plus a container that can move amounts without losing or inventing
 * mass/charge. Fuel and EC storage still live where they did; transfers and the
 * HUD/diagnostics snapshot go through these helpers so the future container
 * migration has one implementation to move to.
 */

/** Unit a resource is measured in; the container math is unit-agnostic. */
UENUM()
enum class ECosmResourceUnit : uint8
{
	Kilogram,
	ElectricCharge,
	Unit
};

USTRUCT()
struct COSMVESSEL_API FCosmResourceType
{
	GENERATED_BODY()

	UPROPERTY() FName Id;
	UPROPERTY() FText DisplayName;
	UPROPERTY() ECosmResourceUnit Unit = ECosmResourceUnit::Kilogram;
	/** kg per unit for volume/mass conversions; 1 for mass and charge. */
	UPROPERTY() double DensityKgPerUnit = 1.0;

	bool IsValid() const { return !Id.IsNone(); }
};

/** A typed amount with a capacity; all mutations clamp and stay finite. */
USTRUCT()
struct COSMVESSEL_API FCosmResourceContainer
{
	GENERATED_BODY()

	UPROPERTY() FName TypeId;
	UPROPERTY() double Amount = 0.0;
	UPROPERTY() double Capacity = 0.0;

	bool IsValid() const { return !TypeId.IsNone() && Capacity >= 0.0; }
	bool IsEmpty() const { return Amount <= 0.0; }
	bool IsFull() const { return Amount >= Capacity; }
	double GetFree() const { return FMath::Max(0.0, Capacity - Amount); }
	double GetFraction() const { return Capacity > 0.0 ? FMath::Clamp(Amount / Capacity, 0.0, 1.0) : 0.0; }

	/** Add up to Requested; returns what actually fit. */
	double Add(double Requested);

	/** Remove up to Requested; returns what was actually available. */
	double Remove(double Requested);

	/** Move up to Requested into To; returns the moved amount. */
	double TransferTo(FCosmResourceContainer& To, double Requested);
};

namespace CosmResources
{
	/** Built-in resource ids: LFO (kg), MONO (kg), EC (charge). */
	COSMVESSEL_API const FCosmResourceType* FindType(FName Id);
	COSMVESSEL_API const TArray<FCosmResourceType>& GetTypes();
	COSMVESSEL_API bool RegisterType(const FCosmResourceType& Type);

	COSMVESSEL_API FName LFO();
	COSMVESSEL_API FName Mono();
	COSMVESSEL_API FName EC();

	/**
	 * Clamp-and-move between two plain amounts. Returns the moved amount and
	 * writes the post-transfer values. Negative/non-finite input moves nothing.
	 */
	COSMVESSEL_API double TransferAmount(
		double FromAmount, double ToAmount, double ToCapacity, double Requested,
		double& OutFromAmount, double& OutToAmount);

	/** Make a container with the resource's default unit and a capacity. */
	COSMVESSEL_API FCosmResourceContainer MakeContainer(FName TypeId, double Capacity, double Amount = 0.0);

	/** Total amount (and capacity) of one resource across a container list. */
	COSMVESSEL_API void SumAmount(
		TConstArrayView<FCosmResourceContainer> Containers, FName TypeId,
		double& OutAmount, double& OutCapacity);

	/** True when every container is finite, non-negative and within capacity. */
	COSMVESSEL_API bool AreConsistent(TConstArrayView<FCosmResourceContainer> Containers);
}