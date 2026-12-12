#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "CosmVesselTypes.h"
#include "CosmSessionSubsystem.generated.h"

/**
 * Site definition exchanged between worlds alongside the flight handoff.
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

	/**
	 * Star direction in the planet's unrotated local frame at landing time.
	 * Space and surface lighting both derive from this, so the sky matches the
	 * orbit view instead of using a hard-coded sun angle.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "Landing|Lighting")
	FVector SunDirectionLocal = FVector(1.0, 0.0, 0.0);

	/** Same star direction in universe space; the surface map projects it
	 *  onto its own tangent basis so the azimuth is not degenerate. */
	UPROPERTY(BlueprintReadWrite, Category = "Landing|Lighting")
	FVector SunDirectionWorld = FVector(1.0, 0.0, 0.0);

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

UENUM(BlueprintType)
enum class ECosmHandoffFrame : uint8
{
	LegacyAltitude,
	BodyCentredInertial
};

/** Cross-world state at one universe epoch. The body name survives travel.
 * Positions and velocities are relative to its centre in inertial axes. */
USTRUCT(BlueprintType)
struct FCosmFlightHandoff
{
	GENERATED_BODY()

	UPROPERTY() ECosmHandoffMode Mode = ECosmHandoffMode::None;
	UPROPERTY() ECosmHandoffFrame Frame = ECosmHandoffFrame::LegacyAltitude;
	UPROPERTY() FName BodyName;
	UPROPERTY() FGuid VesselId;
	UPROPERTY() double EpochSec = 0.0;
	UPROPERTY() FVector BodyPositionM = FVector::ZeroVector;
	UPROPERTY() FVector BodyVelocityMps = FVector::ZeroVector;
	UPROPERTY() FQuat BodyAttitude = FQuat::Identity;
	UPROPERTY() FVector Direction = FVector::UpVector;
	UPROPERTY() double AltitudeM = 0.0;
	UPROPERTY() double DatumAltitudeM = 0.0;
	UPROPERTY() double VerticalSpeedMps = 0.0;
	UPROPERTY() int32 Stage = 0;
	UPROPERTY() double FuelKg = 0.0;
	UPROPERTY() bool bHasStageFuel = false;
	UPROPERTY() TArray<double> StageFuelKg;

	bool HasBodyState() const { return Frame == ECosmHandoffFrame::BodyCentredInertial; }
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
	/** Forget the previous launch, landing and craft when a new world is selected. */
	void ResetForNewGame();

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

	/** Last flight snapshot received by this game instance. */
	UPROPERTY(BlueprintReadOnly, Category = "Session")
	FCosmFlightHandoff FlightHandoff;

	UPROPERTY(Transient)
	TObjectPtr<UVesselDefinition> HandoffCraft;

	void BeginFlightHandoff(const FCosmFlightHandoff& Snapshot, const FCosmLandingSite& Site, const UVesselDefinition* Craft);

	// ---- VAB design carried across the surface/space handoff ----

	UPROPERTY(BlueprintReadWrite, Category = "Session|VAB")
	bool bHasVabConfig = false;

	UPROPERTY(BlueprintReadWrite, Category = "Session|VAB")
	FCosmVabConfig VabConfig;
};
