#pragma once

#include "CosmTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmPlanetSceneSubsystem.generated.h"

class ACosmPlanetActor;
class UPlanetDefinition;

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

	/**
	 * Body orientation actually applied this frame. Returns identity when
	 * cosm.PlanetRotation is off, so orbit, landing and surface lighting all
	 * agree and switching the CVar back to 0 restores the base pose.
	 */
	static FQuat GetEffectiveRotation(const UPlanetDefinition& Definition, double UniverseTimeSec);
	/** Force the scene's planet/building transforms onto the current ephemeris. */
	void SyncNow() { SyncPlanetPositions(); }

private:
	void SyncPlanetPositions();
	void ProjectDelegatedBuildings();

	TMap<int32, TWeakObjectPtr<ACosmPlanetActor>> Planets;
	uint64 LastProjectedColonyRevision = MAX_uint64;
};
