#pragma once

#include "CoreMinimal.h"
#include "CosmTypes.h"
#include "CosmOrbitalTypes.h"

/**
 * One KSP-style maneuver node on the vessel's current osculating orbit.
 * The node is a future point (time + velocity) on the orbit plus a Δv vector
 * expressed in the local orbital frame:
 *   X = prograde, Y = orbit normal, Z = radial outward.
 *
 * The controller edits the node and the map draws the resulting orbit.
 */
struct FCosmManeuverNode
{
	bool bValid = false;

	FCosmBodyHandle ParentBody;
	FOrbitalElements BaseElements;
	FOrbitalElements ResultElements;
	bool bResultBound = false;

	double CreatedTimeSec = 0.0;
	double NodeTimeSec = 0.0;
	double PeriodSec = 0.0;

	FVector BasePosRelM = FVector::ZeroVector;
	FVector BaseVelRelM = FVector::ZeroVector;
	FVector Prograde = FVector(1.0, 0.0, 0.0);
	FVector Normal = FVector(0.0, 0.0, 1.0);
	FVector Radial = FVector(0.0, 1.0, 0.0);

	FVector DeltaVMps = FVector::ZeroVector;
	double ProgradeMps = 0.0;
	double NormalMps = 0.0;
	double RadialMps = 0.0;

	FVector ResultPosRelM = FVector::ZeroVector;
	FVector ResultVelRelM = FVector::ZeroVector;

	FString Status;
};
