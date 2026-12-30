#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "CosmOrbitalTypes.h"

#include "CosmObserverPawn.generated.h"

class UCameraComponent;

/**
 * A fixed observation point on a body surface.
 *
 * The point is stored in the body frame (direction plus radius) and re-placed from
 * the ephemeris every frame, so it rides the planet's rotation and stays exactly
 * where it was put. It exists so the day/night cycle can be watched from the ground
 * at high time compression: an observer is not a vessel, so the vessel ground warp
 * cap does not apply to it.
 */
UCLASS()
class COSMFOUNDRY_API ACosmObserverPawn : public APawn
{
	GENERATED_BODY()

public:
	ACosmObserverPawn();

	/** Anchor at a body-relative direction and radius (metres from the body centre). */
	void InitializeAt(const FCosmBodyHandle& InBody, const FVector& InBodyFixedDir,
		double InRadiusM, const FQuat& InBodyFixedOrientation, APawn* InReturnPawn);

	virtual void Tick(float DeltaSeconds) override;

	/** Authoritative universe position (metres) of the body-fixed anchor at EpochSec. */
	bool GetUniversePositionAt(double EpochSec, FVector& OutUniM) const;

	FCosmBodyHandle GetAnchorBody() const { return AnchorBody; }
	/** The pawn to possess again when the observer is dismissed. */
	APawn* GetReturnPawn() const { return ReturnPawn.Get(); }

protected:
	UPROPERTY()
	TObjectPtr<UCameraComponent> Camera;

	FCosmBodyHandle AnchorBody;
	FVector AnchorDir = FVector::ForwardVector;
	double AnchorRadiusM = 0.0;
	FQuat AnchorOrientation = FQuat::Identity;
	/** Player look, relative to the anchored orientation, so the view rides the planet. */
	FRotator LookOffset = FRotator::ZeroRotator;
	FRotator LastControlRotation = FRotator::ZeroRotator;
	bool bHaveLastControl = false;
	TWeakObjectPtr<APawn> ReturnPawn;
};
