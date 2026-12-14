#pragma once

#include "CoreMinimal.h"
#include "CosmWorldScale.generated.h"

/**
 * Named world-scale profile (handoff 2026-12-13, S8c item 2).
 *
 * The candidate "B" scale changes star mass, moon distances and SOI radii at
 * once. Saves record which profile produced them: a save authored under one
 * profile must not silently load into the other, because every body position,
 * transfer window and SOI boundary would differ.
 */
USTRUCT()
struct FCosmWorldScaleProfile
{
	GENERATED_BODY()

	/** Stable id written into save headers ("A", "B", ...). */
	UPROPERTY() FString Id = TEXT("A");
	UPROPERTY() FString Description;

	/** Multiplier on the root body's GM (star mass). */
	UPROPERTY() double StarGMMultiplier = 1.0;
	/** Multiplier on every non-root parent-relative semi-major axis. */
	UPROPERTY() double MoonDistanceMultiplier = 1.0;
	/** Multiplier on explicit SOI radii (auto SOI is derived from GM and a). */
	UPROPERTY() double SOIMultiplier = 1.0;

	bool IsIdentity() const
	{
		return FMath::IsNearlyEqual(StarGMMultiplier, 1.0)
			&& FMath::IsNearlyEqual(MoonDistanceMultiplier, 1.0)
			&& FMath::IsNearlyEqual(SOIMultiplier, 1.0);
	}
};

namespace CosmWorldScale
{
	/** Profile A (shipping defaults) and B (candidate real-scale) with lookups. */
	COSMFOUNDRY_API const FCosmWorldScaleProfile& GetProfileA();
	COSMFOUNDRY_API const FCosmWorldScaleProfile& GetProfileB();
	COSMFOUNDRY_API bool FindProfile(const FString& Id, FCosmWorldScaleProfile& OutProfile);

	/** Profile selected by -CosmScale=<id>; A when absent or unknown. */
	COSMFOUNDRY_API const FCosmWorldScaleProfile& GetActiveProfile();

	/** True when the id names a profile this build knows (A or B). */
	COSMFOUNDRY_API bool IsKnownProfile(const FString& Id);

	/** Applies the profile multipliers to one body spec, root vs child. */
	COSMFOUNDRY_API void ApplyToBody(bool bIsRoot, double& InOutGM, double& InOutSemiMajorAxisM,
		double& InOutSOIRadiusM);
}