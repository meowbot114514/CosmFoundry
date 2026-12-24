#pragma once

#include "CoreMinimal.h"
#include "CosmVesselTypes.h"

/**
 * In-game configurable payload fairing kit.
 *
 * Legacy catalog IDs fairing_s/m/xl are interface rings. Players stack Barrel
 * and Nose parts above a ring along +Z and pick the petal count (2/3/4/6) in
 * the VAB fairing designer; every part in the same stack follows that count.
 * This header holds the pure rules shared by the VAB, flight visuals, saves
 * and tests; no renderer or world state is touched here.
 */
namespace CosmFairing
{
	/** Supported petal counts around the height (Z) axis. */
	COSMVESSEL_API const TArray<int32>& SupportedPetalCounts();
	COSMVESSEL_API bool IsSupportedPetals(int32 Petals);
	/** Clamp any value to the supported set: <=2 -> 2, 3, 4/5 -> 4, >=6 -> 6. */
	COSMVESSEL_API int32 NormalizePetals(int32 Petals);

	COSMVESSEL_API bool IsRing(const UPartDefinition* Part);
	COSMVESSEL_API bool IsBarrel(const UPartDefinition* Part);
	COSMVESSEL_API bool IsNose(const UPartDefinition* Part);
	COSMVESSEL_API bool IsSection(const UPartDefinition* Part);
	COSMVESSEL_API bool IsFairingPart(const UPartDefinition* Part);

	/** True when a ring still carries the implicit pre-designer default shroud. */
	COSMVESSEL_API bool IsLegacyShroudActive(const UPartDefinition* Part, const FCosmFairingConfig& Config);

	/** Configuration for a freshly placed VAB part; sections inherit a parent fairing's petals. */
	COSMVESSEL_API FCosmFairingConfig DefaultConfigForPart(
		const UPartDefinition& Part, const FCosmFairingConfig* ParentConfig = nullptr);

	/** Old fairing length (ring bottom to nose tip) for the implicit legacy shroud. */
	COSMVESSEL_API float LegacyShroudHeightM(const UPartDefinition& RingPart);
	/** Old fairing dry mass including the ring. */
	COSMVESSEL_API float LegacyShroudMassKg(const UPartDefinition& RingPart);
	/** Barrel and nose heights of the implicit legacy shroud stacked on the ring. */
	COSMVESSEL_API void GetLegacyShroudSectionHeightsM(
		const UPartDefinition& RingPart, float& OutBarrelHeightM, float& OutNoseHeightM);
	/** Nominal ring height used when an old snapshot lacks the redesigned ring size. */
	COSMVESSEL_API float DefaultRingHeightM(float DiameterM);

	/**
	 * Upgrade an older craft/save record: missing fairing config becomes the
	 * implicit legacy shroud and an old full-height fairing transform shrinks
	 * to the new interface ring while keeping its bottom plane fixed.
	 */
	COSMVESSEL_API void MigrateLegacyRing(
		FCosmFairingConfig& Config, const UPartDefinition& Part, FTransform& InOutTransform);

	/** One petal piece released on jettison. */
	struct FPetalPlacement
	{
		ECosmFairingPartRole Role = ECosmFairingPartRole::None;
		int32 PetalIndex = 0;
		int32 Petals = 2;
		/** Vessel-local transform (cm) including the petal's share of the circumference. */
		FTransform RelTransform = FTransform::Identity;
		/** Vessel-local unit direction from the stack axis toward the petal midpoint. */
		FVector RadialRel = FVector::ForwardVector;
		double MassKg = 0.0;
	};

	/**
	 * Decompose one vessel instance into released petals. Real Barrel/Nose
	 * sections produce N petals each; a legacy ring with no explicit config
	 * produces the implicit barrel + nose shroud petals.
	 */
	COSMVESSEL_API void AppendJettisonPetals(
		const FCosmVesselPartInstance& Instance, TArray<FPetalPlacement>& Out);
}
