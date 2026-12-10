#pragma once

#include "CoreMinimal.h"
#include "CosmTypes.h"
#include "CosmOrbitalTypes.h"
#include "CosmManeuverNode.generated.h"

/**
 * One KSP-style maneuver node on the vessel's current osculating orbit.
 * The node is a future point (time + velocity) on the orbit plus a Δv vector
 * expressed in the local orbital frame:
 *   X = prograde, Y = orbit normal, Z = radial outward.
 *
 * The controller edits the node and the map draws the resulting orbit.
 */
USTRUCT()
struct FCosmManeuverNode
{
	GENERATED_BODY()

	UPROPERTY() bool bValid = false;

	UPROPERTY() FCosmBodyHandle ParentBody;
	UPROPERTY() FOrbitalElements BaseElements;
	UPROPERTY() FOrbitalElements ResultElements;
	UPROPERTY() bool bResultBound = false;

	UPROPERTY() double CreatedTimeSec = 0.0;
	UPROPERTY() double NodeTimeSec = 0.0;
	UPROPERTY() double PeriodSec = 0.0;

	UPROPERTY() FVector BasePosRelM = FVector::ZeroVector;
	UPROPERTY() FVector BaseVelRelM = FVector::ZeroVector;
	UPROPERTY() FVector Prograde = FVector(1.0, 0.0, 0.0);
	UPROPERTY() FVector Normal = FVector(0.0, 0.0, 1.0);
	UPROPERTY() FVector Radial = FVector(0.0, 1.0, 0.0);

	UPROPERTY() FVector DeltaVMps = FVector::ZeroVector;
	UPROPERTY() double ProgradeMps = 0.0;
	UPROPERTY() double NormalMps = 0.0;
	UPROPERTY() double RadialMps = 0.0;

	UPROPERTY() FVector ResultPosRelM = FVector::ZeroVector;
	UPROPERTY() FVector ResultVelRelM = FVector::ZeroVector;

	UPROPERTY() FString Status;
};
