#pragma once

#include "CoreMinimal.h"

/**
 * Universal-variable Lambert solver used by the transfer planner.
 *
 * This is a pure two-body utility so it can be tested without a UWorld.
 * Angle is measured in the transfer plane; the caller chooses the branch
 * (short/long way) by passing the corresponding angle.
 */
namespace CosmLambert
{
	COSMORBITAL_API bool LambertVelocities(
		const FVector& R1,
		const FVector& R2,
		double TimeOfFlightSec,
		double Mu,
		double TransferAngleRad,
		FVector& OutV1,
		FVector& OutV2);
}
