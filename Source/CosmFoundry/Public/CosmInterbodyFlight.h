#pragma once

#include "CoreMinimal.h"
#include "CosmInterbodySubsystem.h"

class AVessel;
class UVesselDefinition;
class UCosmOrbitSubsystem;

namespace CosmInterbodyFlight
{
	/** Adds cargo and voyage provisions to the VAB reservation. No stock moves before launch. */
	bool Prepare(UWorld* World, const UVesselDefinition& Definition, FName FromBody,
		const FCosmTileId& From, FName ToBody, int32 Crew, const TMap<FName, double>& BuildCost,
		TMap<FName, double>& InOutSupplies, FCosmInterbodyLoad& OutLoad, FString& Error);
	void Record(AVessel& Ship, const FCosmInterbodyLoad& Load);
	bool HasLoad(const AVessel& Ship);
	FName Destination(const AVessel& Ship);
	bool LandingSite(AVessel& Ship, FName& OutBody, FCosmTileId& OutSite, FString& Error);
	bool CanDeliver(AVessel& Ship, FString& Error);
	bool Deliver(AVessel& Ship, bool bCrewAlreadyAdmitted, FString& Error);
	bool Reload(AVessel& Ship, FName ToBody, FString& Error);
	void BindWindow(UWorld& World);
	void Abandon(AVessel& Ship, int32 RetainedCrew = 0);
	void RestorePayload(AVessel& Ship, int32 RetainedCrew = 0, const FCosmInterbodySnapshot* Snapshot = nullptr);

	/** Sibling-body direct transfer. All samples are parent-relative metres and m/s at universe seconds. */
	bool ResolveWindow(const UCosmOrbitSubsystem& Orbit, const FCosmInterbodyRoute& Route,
		double EpochSec, double& TravelSec, double& NextWindowSec);
}
