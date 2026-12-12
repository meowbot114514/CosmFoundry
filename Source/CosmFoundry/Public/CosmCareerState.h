#pragma once

#include "CoreMinimal.h"
#include "CosmSignalTransfer.h"
#include "CosmTileTypes.h"
#include "CosmCareerState.generated.h"

UENUM()
enum class ECosmCareerStage : uint8
{
	Atmosphere,
	OrbitalResearch,
	Survey,
	ExpeditionResearch,
	Expedition,
	ManualFreight,
	AutomaticFreight,
	Manufacturing,
	Relaunch,
	Complete
};

/** Signed by a particular mission flight. Coordinates use the Foundry-1 body frame. */
USTRUCT()
struct FCosmCareerObservation
{
	GENERATED_BODY()

	UPROPERTY() FGuid VesselId;
	UPROPERTY() double EpochSec = 0.0;
	UPROPERTY() double AltitudeM = 0.0;
	UPROPERTY() FVector SiteDir = FVector::ZeroVector;
	UPROPERTY() FCosmTileId District;
	UPROPERTY() FCosmSignalTransfer Transfer;
	UPROPERTY() bool bRecovered = false;

	bool Received() const { return bRecovered || Transfer.IsDelivered(); }
};

USTRUCT()
struct FCosmCareerState
{
	GENERATED_BODY()

	UPROPERTY() bool bEnabled = false;
	UPROPERTY() ECosmCareerStage Stage = ECosmCareerStage::Atmosphere;
	UPROPERTY() FCosmTileId Home;
	UPROPERTY() FName HomeColony;
	UPROPERTY() FVector HomeRelativeM = FVector::ZeroVector;
	UPROPERTY() FVector HangarDir = FVector::ZeroVector;
	UPROPERTY() FGuid BaseShip;
	UPROPERTY() FGuid FlightId;
	UPROPERTY() bool bLiftedOff = false;
	UPROPERTY() int32 Kits = 4;
	UPROPERTY() TMap<FGuid, int32> FlightCrew;
	UPROPERTY() FCosmCareerObservation Atmosphere;
	UPROPERTY() FCosmCareerObservation Survey;
	UPROPERTY() FName Outpost;
	UPROPERTY() FGuid Lane;
	UPROPERTY() FGuid ManualBatch;
	UPROPERTY() double InitialProduction = 0.0;
	UPROPERTY() double RolloutParts = 0.0;
};
