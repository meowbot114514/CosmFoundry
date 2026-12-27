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
struct FCosmObjectiveProgress
{
	GENERATED_BODY()
	UPROPERTY() FString Id;
	UPROPERTY() uint32 Definition = 0;
	UPROPERTY() uint8 Status = 0;
	UPROPERTY() int32 Step = 0;
	UPROPERTY() double Elapsed = 0;
	UPROPERTY() double Held = -1;
	UPROPERTY() double Progress = 0;
	UPROPERTY() FString Reason;
	UPROPERTY() TMap<FString,int32> Events;
	// Optional identity binding. Never restore an in-flight mission to the
	// currently selected map target, which may be a different vessel.
	UPROPERTY() FGuid DockHostId;
	UPROPERTY() FGuid DockGuestId;
	UPROPERTY() FGuid DockCaptureId;
	UPROPERTY() int32 DockHostPort = INDEX_NONE;
	UPROPERTY() int32 DockGuestPort = INDEX_NONE;
};

/** One launch design. Physical project stock is held exclusively by the pad's district. */
USTRUCT()
struct FCosmCareerProject
{
	GENERATED_BODY()

	UPROPERTY() FGuid Id;
	UPROPERTY() FCosmTileId Pad;
	UPROPERTY() FString Design;
	UPROPERTY() FString CraftJson;
	UPROPERTY() FString Name;
	UPROPERTY() TMap<FName, double> Required;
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
	UPROPERTY() double MissionCredit = 0;
	UPROPERTY() TSet<FString> PaidMissions;
	UPROPERTY() int32 Kits = 4;
	UPROPERTY() TMap<FGuid, int32> FlightCrew;
	UPROPERTY() FCosmCareerObservation Atmosphere;
	UPROPERTY() FCosmCareerObservation Survey;
	UPROPERTY() FName Outpost;
	UPROPERTY() FGuid Lane;
	UPROPERTY() FGuid ManualBatch;
	UPROPERTY() double InitialProduction = 0.0;
	UPROPERTY() double RolloutParts = 0.0;

	// Absent in older saves. Never grant starter goods again on restoration.
	UPROPERTY() bool bIndustrial = false;
	/** Overview subscriptions: construction, arrivals and transfer windows. */
	UPROPERTY() uint8 IndustrialNoticeMask = 7;
	UPROPERTY() FCosmCareerProject Project;
	UPROPERTY() FName Destination;
	UPROPERTY() TMap<FName, FCosmTileId> Settlements;
	UPROPERTY() FGuid FirstLunarSupply;
	UPROPERTY() double LaunchedLunarPrecision = 0.0;
	UPROPERTY() FGuid PendingDeepSpaceFlight;
	UPROPERTY() bool bLocalDeepSpaceLaunch = false;
};
