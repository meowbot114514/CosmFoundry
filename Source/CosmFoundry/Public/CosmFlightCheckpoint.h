#pragma once

#include "CosmFlightState.h"
#include "CosmVesselRecord.h"
#include "CosmFlightCheckpoint.generated.h"

class UCosmOrbitSubsystem;

/** File representation of a vessel's flight program. A nonzero body reference
 *  inside Program is a one-based index into BodyNames, local to this checkpoint. */
USTRUCT()
struct FCosmFlightCheckpoint
{
	GENERATED_BODY()

	UPROPERTY() FGuid VesselId;
	UPROPERTY() TArray<FName> BodyNames;
	UPROPERTY() FCosmVesselFlightState Program;
	UPROPERTY() FCosmVesselSteeringState Steering;

	bool Capture(const FCosmVesselFlightState& State, const UCosmOrbitSubsystem& Orbit, FString& Error);
	bool Resolve(const TMap<FName, FCosmBodyHandle>& Bodies, FCosmVesselFlightState& Out, FString& Error) const;
};
