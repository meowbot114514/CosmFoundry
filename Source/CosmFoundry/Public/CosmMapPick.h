#pragma once

#include "CoreMinimal.h"
#include "CosmOrbitalTypes.h"

class AVessel;

// Map-space selection. Times are absolute universe seconds, heights are metres above the parent.
struct FCosmMapPick
{
	FVector2D Screen = FVector2D::ZeroVector;
	FVector PositionCm = FVector::ZeroVector;
	FColor Color = FColor::White;
	FString Label;
	double TimeSec = 0.0;
	double AltitudeM = 0.0;
	double DistancePx = 0.0;
	int32 Stage = INDEX_NONE;
	FCosmBodyHandle Parent;
	TWeakObjectPtr<AVessel> Vessel;
	bool bEvent = false;
	bool bCanPlace = false;
	bool bCanWarp = false;
	double WarpLeadSec = 0.0;
};
