#pragma once

#include "CosmTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmPlanetSceneSubsystem.generated.h"

class ACosmPlanetActor;

/** Associates orbital body handles with the planet actors in this world. */
UCLASS()
class UCosmPlanetSceneSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void BindPlanet(FCosmBodyHandle Body, ACosmPlanetActor& Planet);
	static ACosmPlanetActor* FindPlanet(const UWorld* World, FCosmBodyHandle Body);
	static bool SampleSurfaceAtWorldPoint(const UWorld& World, const FVector& PointWorldCm, FCosmSurfaceSample& OutSample);
	/** Force the scene's planet/building transforms onto the current ephemeris. */
	void SyncNow() { SyncPlanetPositions(); }

private:
	void SyncPlanetPositions();
	void ProjectDelegatedBuildings();

	TMap<int32, TWeakObjectPtr<ACosmPlanetActor>> Planets;
	uint64 LastProjectedColonyRevision = MAX_uint64;
};
