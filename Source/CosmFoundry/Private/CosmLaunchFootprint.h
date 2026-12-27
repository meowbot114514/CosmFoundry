#pragma once

#include "CosmTerrainSampler.h"

/** Shared VAB and lab footprint check. Body-fixed unit direction, datum height in m. */
inline bool CosmLaunchFootprint(const UPlanetDefinition& Definition, const UCosmTerrainSampler& Sampler,
	const FVector& Dir, double MaxHeightAboveSeaM, double& OutHeightM)
{
	const double SeaLevelM = Definition.SeaLevelMeters;
	OutHeightM = Sampler.GetHeightMeters(Dir);
	if (Definition.bHasOcean && OutHeightM < SeaLevelM + 25.0)
	{
		return false;
	}
	if (OutHeightM > SeaLevelM + MaxHeightAboveSeaM)
	{
		return false;
	}
	// Reject a footprint whose surrounding ring drops into water or climbs
	// a steep slope. ~500 m radius on a 2,000 km world.
	const FVector Ref = FMath::Abs(Dir.Z) > 0.9
		? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
	const FVector T1 = FVector::CrossProduct(Dir, Ref).GetSafeNormal();
	const FVector T2 = FVector::CrossProduct(Dir, T1).GetSafeNormal();
	constexpr double RingRad = 0.00025;
	double MinH = OutHeightM;
	double MaxH = OutHeightM;
	for (int32 Ring = 0; Ring < 8; ++Ring)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI
			* static_cast<double>(Ring) / 8.0;
		const FVector Sample = (Dir
			+ T1 * (FMath::Cos(Angle) * RingRad)
			+ T2 * (FMath::Sin(Angle) * RingRad)).GetSafeNormal();
		const double H = Sampler.GetHeightMeters(Sample);
		MinH = FMath::Min(MinH, H);
		MaxH = FMath::Max(MaxH, H);
	}
	if (Definition.bHasOcean && MinH < SeaLevelM + 5.0)
	{
		return false;
	}
	return MaxH - MinH < 350.0;
}
