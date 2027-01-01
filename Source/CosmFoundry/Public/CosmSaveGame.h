#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "CosmOrbitalTypes.h"
#include "CosmPartModule.h"
#include "CosmSessionSubsystem.h"
#include "CosmVesselTypes.h"
#include "CosmColonyState.h"
#include "CosmFlightCheckpoint.h"
#include "CosmDocking.h"
#include "CosmFlightLog.h"
#include "CosmSurveyFlight.h"
#include "CosmCareerState.h"
#include "CosmSignalTypes.h"
#include "CosmInterbodySubsystem.h"
#include "CosmVesselSystems.h"
#include "CosmSurfaceAttachment.h"
#include "CosmSaveGame.generated.h"

/**
 * CosmFoundry save header.  The format/schema pair is intentionally explicit:
 * loading code must reject an unknown schema instead of guessing.
 */
USTRUCT(BlueprintType)
struct FCosmSaveHeader
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FString Format = TEXT("cosmfoundry.save");

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	int32 Schema = 1;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FString GameVersion;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FString EngineVersion;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FString CreatedAtUtc;

	/**
	 * World-scale profile that produced this save ("A" for older saves).
	 * Loading into a different profile is refused: body distances, SOI and
	 * transfer windows would all change under the saved state.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FString ScaleProfile = TEXT("A");

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	double UniverseTimeSec = 0.0;

	/** Schema 3 content identities and versions required by this save. */
	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FName SystemId;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TMap<FName, FString> RequiredPackages;
};

/** One celestial body's parent-relative Keplerian state. */
USTRUCT(BlueprintType)
struct FCosmBodySave
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FName Name;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FOrbitalElements Elements;
};

/** The controlled vessel.  Absolute universe state is authoritative; the
 *  world transform is always reconstructed through the origin subsystem. */
USTRUCT(BlueprintType)
struct FCosmPlayerSave
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bValid = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FString VesselName;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector UniPosM = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector UniVelMps = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FRotator Rotation = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bOnRails = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bLandedSleep = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	int32 CurrentStage = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bHasStageFuelState = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TArray<double> StageFuelKg;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TArray<FCosmPartState> PartStates;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TArray<FCosmDecouplerLink> DecouplerLinks;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bHasVabConfig = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FCosmVabConfig VabConfig;
};

/** One placed part in a saved vessel. The runtime definition is rebuilt from
 *  the part catalog by PartId, so a saved child vessel does not need the VAB
 *  recipe that originally produced it. */
USTRUCT(BlueprintType)
struct FCosmVesselPartSave
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FName PartId;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	int32 Stage = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FTransform RelTransform = FTransform::Identity;

	/** Stock procedural definitions have no package ID and carry their authored data. */
	UPROPERTY()
	FString StockGeneratedDefinition;

	UPROPERTY()
	FCosmPartLinks Links;

	/** Optional fairing petal count / legacy-shroud state (missing in old saves). */
	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FCosmFairingConfig Fairing;

	/** Optional editable part options (landing leg angle, engine closure shroud). */
	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FCosmPartCustomization Customization;
};

/** One independent vessel in the universe. Absolute universe state is
 *  authoritative; stage fuel and part states are restored after the
 *  definition is rebuilt. */
USTRUCT(BlueprintType)
struct FCosmVesselSave
{
	GENERATED_BODY()

	UPROPERTY() FCosmVesselSystemsState Systems;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FString VesselName;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FGuid PersistentId;

	/** A schema 3 position and velocity are relative to this body's centre. */
	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FName FrameBodyName;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector BodyPositionM = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector BodyVelocityMps = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	double StateTimeSec = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bControlled = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector UniPosM = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector UniVelMps = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FRotator Rotation = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bOnRails = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bLandedSleep = false;

	/**
	 * Optional in schema 6. A parked vessel on a spinning body is stored as a
	 * body-fixed anchor, so loading does not have to re-derive it from an
	 * inertial position that has already drifted away from the ground.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bHasSurfaceAttachment = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FCosmSurfaceAttachment SurfaceAttachment;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	int32 CurrentStage = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bHasStageFuelState = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TArray<double> StageFuelKg;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TArray<FCosmPartState> PartStates;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TArray<FCosmDecouplerLink> DecouplerLinks;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TArray<FCosmVesselPartSave> Parts;
};

/**
 * Cross-world session record.  This is deliberately a save DTO rather than a
 * live actor pointer; it lets a save restore the space/surface handoff after
 * the process has exited.
 */
USTRUCT(BlueprintType)
struct FCosmSessionSave
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bSurfaceMode = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	double SpaceTimeSec = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FLinearColor StarLightColor = FLinearColor::White;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	float StarLightIntensity = 6.0f;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	float StarTemperatureK = 5800.0f;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FCosmLandingSite Landing;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	ECosmHandoffMode HandoffMode = ECosmHandoffMode::None;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector HandoffDirection = FVector(0.0, 0.0, 1.0);

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	double HandoffAltitudeM = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	double HandoffFuelKg = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bHasStageFuelState = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TArray<double> HandoffStageFuelKg;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	int32 HandoffStage = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	double HandoffVerticalSpeedMps = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	bool bHasHandoffFlightState = false;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector HandoffLocalPositionM = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector HandoffLocalVelocityMps = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector HandoffAttitudeUp = FVector(0.0, 0.0, 1.0);

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FVector HandoffAttitudeForward = FVector(1.0, 0.0, 0.0);

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	double HandoffDatumAltitudeM = 0.0;

	UPROPERTY()
	FCosmFlightHandoff FlightHandoff;

	UPROPERTY()
	TArray<FCosmVesselPartSave> HandoffCraftParts;
};

USTRUCT()
struct FCosmSurfaceRocketState
{
	GENERATED_BODY()

	UPROPERTY() FGuid PersistentId;
	/** Position and velocity in the saved landing tile frame, in m and m/s. */
	UPROPERTY() FVector2D PadLocalM = FVector2D::ZeroVector;
	UPROPERTY() FVector PositionM = FVector::ZeroVector;
	UPROPERTY() FVector VelocityMps = FVector::ZeroVector;
	UPROPERTY() FQuat EntryAttitude = FQuat::Identity;
	UPROPERTY() double ThrustYawDeg = 0.0;
	UPROPERTY() double ThrustPitchDeg = 0.0;
	UPROPERTY() double Throttle = 0.0;
	UPROPERTY() int32 Stage = 0;
	UPROPERTY() TArray<double> StageFuelKg;
	UPROPERTY() bool bOnPad = true;
	UPROPERTY() bool bEntrySpawn = false;
	UPROPERTY() bool bControlled = false;
	UPROPERTY() TArray<FCosmVesselPartSave> Parts;
};

USTRUCT()
struct FCosmBuildingSave
{
	GENERATED_BODY()

	UPROPERTY() FGuid PersistentId;
	UPROPERTY() FName DefinitionId;
	UPROPERTY() FName FrameBodyName;
	UPROPERTY() FVector PositionM = FVector::ZeroVector;
	UPROPERTY() FQuat Rotation = FQuat::Identity;
	UPROPERTY() double ProgressSec = 0.0;
	/** Schema 5: owning colony district. Empty in schema 4 saves. */
	UPROPERTY() FCosmTileId TileId;
};

/** Root USaveGame object written to Saved/SaveGames/<slot>.sav. */
UCLASS(BlueprintType)
class COSMFOUNDRY_API UCosmSaveGame : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FCosmSaveHeader Header;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TArray<FCosmBodySave> Bodies;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FCosmPlayerSave Player;

	/** Schema 2+: every independent vessel in the universe, including the
	 *  controlled one (Player is retained for schema-1 readers). */
	UPROPERTY(BlueprintReadWrite, Category = "Save")
	TArray<FCosmVesselSave> Vessels;

	/** Optional in schema 5. Idle vessels need no flight-program record. */
	UPROPERTY()
	TArray<FCosmFlightCheckpoint> FlightPrograms;
	UPROPERTY() TArray<FCosmDockingJoint> DockingJoints;

	/** Schema 6. Older sandbox saves have no career or parked launch-site vessel. */
	UPROPERTY() FCosmCareerState Career;

	/**
	 * Optional schema 7 field: registered ground stations (including relay
	 * stations) and auto-DSN mode. Older saves leave bValid false and keep the
	 * legacy reconstruction (career Home_Base or auto DSN).
	 */
	UPROPERTY() FCosmSignalNetworkState SignalNetwork;

	/** Schema 7. Each physical manifest or scheduled interbody trip is stored once. */
	UPROPERTY() FCosmInterbodySnapshot Transport;
	UPROPERTY() TArray<FCosmObjectiveProgress> Objectives;
	UPROPERTY() FGuid BaseVesselId;
	UPROPERTY() FVector LaunchSiteDir = FVector::ZeroVector;
	UPROPERTY() int32 BaseStage = 0;

	UPROPERTY()
	TArray<FCosmFlightLog> FlightLogs;

	UPROPERTY(BlueprintReadWrite, Category = "Save")
	FCosmSessionSave Session;

	UPROPERTY()
	TArray<FCosmBuildingSave> Buildings;

	/** Schema 5: claimed district state, colonies and routes per body. */
	UPROPERTY()
	TArray<FCosmBodyColonyState> ColonyBodies;

	/** Schema 4 live state for the independent surface world. */
	UPROPERTY()
	FCosmSurfaceRocketState SurfaceRocket;

	UPROPERTY()
	TOptional<FCosmSurveyFlight> SurveyFlight;

	/** Returns false for a missing/foreign format or schema > current. */
	static bool ValidateHeader(const FCosmSaveHeader& InHeader, FString& OutError);
	/** Resolve live references before overwriting a slot or replacing actors. */
	bool ValidateBaseAndCrew(FString& OutError) const;

	static constexpr int32 CurrentSchema = 7;
};
