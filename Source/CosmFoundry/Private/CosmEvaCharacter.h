#pragma once

#include "CosmSurfaceCharacter.h"
#include "CosmTypes.h"
#include "CosmEvaCharacter.generated.h"

class ACosmPlanetActor;
struct FCosmBodyInfo;

/** A temporary on-foot representation on a shared-world planet surface. */
UCLASS()
class ACosmEvaCharacter : public ACosmSurfaceCharacter
{
	GENERATED_BODY()

public:
	ACosmEvaCharacter();
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

	/** Spawn point in metres from Body's centre, in the system's inertial axes. */
	bool InitializeSurface(ACosmPlanetActor& Planet, const FCosmBodyInfo& Body, const FVector& SpawnRelM);
	ACosmPlanetActor* GetSurfacePlanet() const;
	const FVector& GetSurfaceUp() const { return SurfaceUp; }
	const FVector& GetSurfaceForward() const { return SurfaceForward; }

protected:
	virtual void UpdateWalking(float DeltaSeconds) override;

private:
	TWeakObjectPtr<ACosmPlanetActor> SurfacePlanet;
	FCosmBodyHandle SurfaceBody;
	// Unit vectors in the body's inertial axes, independent of the UE origin.
	FVector SurfaceUp = FVector::UpVector;
	FVector SurfaceForward = FVector::ForwardVector;
	double GroundRadiusM = 0.0;
};
