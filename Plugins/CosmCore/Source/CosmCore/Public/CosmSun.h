#pragma once

#include "CoreMinimal.h"

/**
 * Star direction and body eclipse, in universe metres at one epoch.
 *
 * Pure data + pure math so the render lighting and the electrical bus cannot
 * disagree about whether a ship is in sunlight. No actor or world access.
 */
namespace CosmSun
{
	struct FCosmSunState
	{
		/** Unit vector from the body centre to the star, universe axes. */
		FVector DirectionUni = FVector::ForwardVector;

		/** 0 = fully lit, 1 = fully eclipsed by the body. */
		double EclipseFraction = 0.0;
	};

	/** Direction from BodyUniM to StarUniM plus the eclipse at ShipUniM. */
	COSMCORE_API FCosmSunState Evaluate(const FVector& ShipUniM, const FVector& StarUniM,
		const FVector& BodyUniM, double BodyRadiusM);

	/** Fraction of the star disc hidden by the body at ShipUniM, 0..1. */
	COSMCORE_API double EclipseFraction(const FVector& ShipUniM, const FVector& StarUniM,
		const FVector& BodyUniM, double BodyRadiusM);

	/** One occluding body for the shared multi-body visibility query. */
	struct FCosmSunOccluder
	{
		FVector CentreUniM = FVector::ZeroVector;
		double RadiusM = 0.0;
	};

	/** Largest single-occluder eclipse fraction (union is approximated by max). */
	COSMCORE_API double MaxEclipseFraction(const FVector& ShipUniM, const FVector& StarUniM,
		const TArray<FCosmSunOccluder>& Occluders);

	/** 1 - MaxEclipseFraction, the value both the bus and the renderer consume. */
	COSMCORE_API double SunVisibility(const FVector& ShipUniM, const FVector& StarUniM,
		const TArray<FCosmSunOccluder>& Occluders);
}