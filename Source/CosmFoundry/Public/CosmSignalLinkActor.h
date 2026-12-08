#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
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