#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "CosmVesselTypes.h"
#include "CosmSessionSubsystem.generated.h"

/**
 * One landing site. This is the ONLY data shared between the space world and
 * the separate surface world. The two worlds do not share actors, time,
 * coordinates or simulation; they only exchange this landing record (and the
 * space time) in near orbit.
 */
USTRUCT(BlueprintType)
struct FCosmLandingSite
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Landing")
	bool bValid = false;

	UPROPERTY(BlueprintReadWrite, Category = "Landing")
	FString PlanetName;

	UPROPERTY(BlueprintReadWrite, Category = "Landing")
	double PlanetRadiusM = 2000000.0;

	UPROPERTY(BlueprintReadWrite, Category = "Landing")
	double SurfaceGravity = 9.81;

	UPROPERTY(BlueprintReadWrite, Category = "Landing")
	double AtmosphereTopM = 140000.0;

	/** Planet-local unit direction of the landing tile. */
	UPROPERTY(BlueprintReadWrite, Category = "Landing")
	FVector Direction = FVector(0.0, 0.0, 1.0);

	UPROPERTY(BlueprintReadWrite, Category = "Landing")
	int32 Seed = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Landing")
	FString BiomeName;

	UPROPERTY(BlueprintReadWrite, Category = "Landing")
	double TempC = 20.0;

	UPROPERTY(BlueprintReadWrite, Category = "Landing")
	double Moisture = 0.5;

	// ---- planet-scale geography (shared so the surface world reproduces the
	// same continents/oceans/climate as the orbit shell) ----

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Geography")
	int32 PlanetSeed = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Geography")
	int32 TectonicPlateCount = 18;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Geography")
	double ContinentalPlateFraction = 0.42;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Geography")
	double PlanetSeaLevelM = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Geography")
	double PlanetBaseTemperatureC = 26.0;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Geography")
	bool bPlanetHasOcean = true;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Geography")
	double PlanetOceanFraction = 0.68;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Geography")
	FLinearColor PlanetOceanColor = FLinearColor(0.0045f, 0.0843f, 0.2158f, 1.0f);

	/** Planet elevation above sea level at the landing direction (m). */
	UPROPERTY(BlueprintReadWrite, Category = "Landing|Geography")
	double LandingElevationM = 0.0;

	// ---- global large-tile map coordinates ----

	/** Cube-sphere large tile containing the landing point (level 6 by default). */
	UPROPERTY(BlueprintReadWrite, Category = "Landing|Tile")
	int32 TileFace = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Tile")
	int32 TileLevel = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Tile")
	int32 TileX = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Tile")
	int32 TileY = 0;

	/** Direction of the tile center; the local surface map is anchored here. */
	UPROPERTY(BlueprintReadWrite, Category = "Landing|Tile")
	FVector TileCenterDirection = FVector(0.0, 0.0, 1.0);

	/** Approximate tile edge length (m). */
	UPROPERTY(BlueprintReadWrite, Category = "Landing|Tile")
	double TileSizeM = 0.0;

	/** Stable label, e.g. "F4/32/17 L6". */
	UPROPERTY(BlueprintReadWrite, Category = "Landing|Tile")
	FString TileName;

	/** Landing point offset from the tile center in the tile's local frame (m). */
	UPROPERTY(BlueprintReadWrite, Category = "Landing|Tile")
	double TileLocalX = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "Landing|Tile")
	double TileLocalY = 0.0;
};

/**
 * Cross-world handoff mode for the rocket launch/entry loop. The surface and
 * space worlds still load separately; these records make the 100 km handoff
 * carry the vessel's direction/fuel/stage instead of resetting the run.
 */
UENUM(BlueprintType)
enum class ECosmHandoffMode : uint8
{
	None,
	LaunchToSpace,
	EntryToSurface
};

/**
 * Cross-world session state.
 *
 * Space -> Surface: store the space time + the landing site, then OpenLevel.
 * Surface -> Space: clear bSurfaceMode, OpenLevel; the space GameMode restores
 * the universe time and places the observer in NEAR ORBIT above the landing
 * direction (the only point where the two systems interact).
 */
UCLASS()
class COSMFOUNDRY_API UCosmSessionSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** True while the separate surface world is running. */
	UPROPERTY(BlueprintReadWrite, Category = "Session")
	bool bSurfaceMode = false;

	/** Universe time of the space world when we left it. */
	UPROPERTY(BlueprintReadWrite, Category = "Session")
	double SpaceTimeSec = 0.0;

	/** Star lighting resolved in the space world, reused by the surface world. */
	UPROPERTY(BlueprintReadWrite, Category = "Session|Lighting")
	FLinearColor StarLightColor = FLinearColor::White;

	UPROPERTY(BlueprintReadWrite, Category = "Session|Lighting")
	float StarLightIntensity = 6.0f;

	UPROPERTY(BlueprintReadWrite, Category = "Session|Lighting")
	float StarTemperatureK = 5800.0f;

	/** Last landing site (used to restore the near-orbit observer on return). */
	UPROPERTY(BlueprintReadWrite, Category = "Session")
	FCosmLandingSite Landing;

	// ---- high-altitude vessel handoff (launch / entry) ----

	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	ECosmHandoffMode HandoffMode = ECosmHandoffMode::None;

	/** Planet-local sub-point direction of the handoff. */
	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	FVector HandoffDirection = FVector(0.0, 0.0, 1.0);

	/** Handoff altitude above the local ground / sea (m). */
	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	double HandoffAltitudeM = 0.0;

	/** Remaining fuel and current stage to preserve through the handoff. */
	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	double HandoffFuelKg = 0.0;

	/** Per-stage propellant at handoff (index = stage number). */
	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	bool bHasStageFuelState = false;

	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	TArray<double> HandoffStageFuelKg;

	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	int32 HandoffStage = 0;

	/** Radial velocity for the atmosphere-entry handoff (m/s, negative = down). */
	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	double HandoffVerticalSpeedMps = 0.0;

	/**
	 * Full inherited flight state (launch handoff). Position is planet-local
	 * relative to the body center (m); velocity is relative to the body (m/s).
	 * When bHasHandoffFlightState is false the space layer falls back to the
	 * old insertion-assist path.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	bool bHasHandoffFlightState = false;

	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	FVector HandoffLocalPositionM = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	FVector HandoffLocalVelocityMps = FVector::ZeroVector;

	/** Rocket body axes mapped into planet-local space. */
	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	FVector HandoffAttitudeUp = FVector(0.0, 0.0, 1.0);

	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	FVector HandoffAttitudeForward = FVector(1.0, 0.0, 0.0);

	/** Radius above the planet datum (m), for HUD/fallback. */
	UPROPERTY(BlueprintReadWrite, Category = "Session|Handoff")
	double HandoffDatumAltitudeM = 0.0;

	// ---- VAB design carried across the surface/space handoff ----

	UPROPERTY(BlueprintReadWrite, Category = "Session|VAB")
	bool bHasVabConfig = false;

	UPROPERTY(BlueprintReadWrite, Category = "Session|VAB")
	FCosmVabConfig VabConfig;
};
