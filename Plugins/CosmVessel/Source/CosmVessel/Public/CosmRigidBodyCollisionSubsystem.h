#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmRigidBodyCollisionSubsystem.generated.h"

/**
 * Late-frame rigid-body collision pass for detached parts and vessels.
 *
 * Manual AVessel integration is body-relative double precision; ACosmDebris
 * coasts in universe space. This subsystem converts both into the same
 * reference frame and resolves capsule/capsule contacts with impulse,
 * friction and positional separation, so detached stages and fairing pieces
 * behave as physical bodies instead of ghost visuals.
 */
UCLASS()
class COSMVESSEL_API UCosmRigidBodyCollisionSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	/** Public for deterministic tests; normally invoked after actor ticks. */
	void ResolveCollisions(float DeltaSeconds);
	int32 GetTotalImpulseCount() const { return TotalImpulseCount; }
	double GetLastImpulseNs() const { return LastImpulseNs; }
	int32 GetLastContactCount() const { return LastContactCount; }

private:
	void HandlePostActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	FDelegateHandle PostActorTickHandle;
	int32 TotalImpulseCount = 0;
	int32 LastContactCount = 0;
	double LastImpulseNs = 0.0;
};
