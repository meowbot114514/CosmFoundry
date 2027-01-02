#pragma once

#include "CoreMinimal.h"

class UVesselDefinition;

/** One force direction of an installed game RCS block, in the vessel's local axes. */
struct FCosmRcsJet
{
	FVector PositionM = FVector::ZeroVector;
	FVector ForceN = FVector::ZeroVector;
	int32 Stage = 0;
	double FuelKgPerSec = 0.0;
	int32 PartIndex = INDEX_NONE;
};

struct FCosmRcsSolution
{
	FVector ForceLocalN = FVector::ZeroVector;
	FVector TorqueLocalNm = FVector::ZeroVector;
	TArray<double, TInlineAllocator<8>> FuelKgPerSec;
	TArray<double, TInlineAllocator<16>> JetFractions;
};

namespace CosmRcs
{
	/** Rebuild on craft/stage changes. Positions are relative to the vessel origin in metres. */
	COSMVESSEL_API void BuildJets(const UVesselDefinition& Design, int32 FirstAttachedStage, TArray<FCosmRcsJet>& Out);
	/** Direction and magnitude (0..1) request local translation. Empty stages provide zero authority. */
	COSMVESSEL_API FCosmRcsSolution Allocate(TConstArrayView<FCosmRcsJet> Jets, const FVector& WetCenterM,
		const FVector& Translation, TConstArrayView<double> StageFuelKg, bool bBalance,
		const FVector& RequestedTorqueNm = FVector::ZeroVector);
}
