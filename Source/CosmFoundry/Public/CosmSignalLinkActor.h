#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmSignalLinkActor.generated.h"

class ULineBatchComponent;

/**
 * Draws the live signal graph in the 3D world.
 *
 * Bright green: an edge on the active route to a ground station.
 * Dim cyan: another usable link (radar/relay network).
 * Dashed red: geometry is occluded by a body; it explains why a direct path
 * is unavailable. Ground stations are drawn as cyan points, relays blue and
 * ships white.
 */
UCLASS()
class COSMFOUNDRY_API ACosmSignalLinkActor : public AActor
{
	GENERATED_BODY()

public:
	ACosmSignalLinkActor();

	virtual void Tick(float DeltaSeconds) override;

	void SetLinesVisible(bool bVisible);
	bool AreLinesVisible() const { return bLinesVisible; }
	void ToggleLines();

private:
	UPROPERTY()
	TObjectPtr<ULineBatchComponent> Lines;

	float RefreshTimer = 0.0f;
	bool bLinesVisible = true;
	int32 LastLineCount = -1;

	void RefreshLines();
	void DrawDashedLine(
		const FVector& Start, const FVector& End,
		const FLinearColor& Color, float Thickness);
};

/**
 * Bridges colony power into ground-station signal state (SIG-T16).
 *
 * A body-anchored ground station sitting in a claimed colony district needs
 * available "Power" stock in that district; when the grid is drained the
 * station becomes unpowered (bPowered=false), dropping routes and remote
 * command authority through it until power returns. Fixed stations, auto-DSN
 * stations on unclaimed terrain and stations with no colony tile remain on
 * external power so the legacy sandbox graph still works.
 */
UCLASS()
class COSMFOUNDRY_API UCosmSignalPowerSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual TStatId GetStatId() const override;

	/** Force an immediate evaluation instead of waiting for the next interval. */
	void RefreshPower();
	int32 GetPowerUpdateCount() const { return PowerUpdateCount; }
	int32 GetManagedStationCount() const { return ManagedStationCount; }

private:
	float RefreshAccumulator = 0.0f;
	int32 PowerUpdateCount = 0;
	int32 ManagedStationCount = 0;
	void UpdateGroundStationPower();
};