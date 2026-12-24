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

	/**
	 * Angular velocity actually applied to a body this frame (rad/s, universe
	 * axes). Zero when cosm.PlanetRotation is off or the body is static, so a
	 * landed vessel can ride the surface only when the planet really spins.
	 */
	static FVector GetEffectiveAngularVelocity(const UWorld* World, FCosmBodyHandle Body);
	/** Push each body's spin onto the vessels riding it (no-op while rotation is off). */
	void PushBodySpinToVessels();
	/** Force the scene's planet/building transforms onto the current ephemeris. */
	void SyncNow(bool bPushBodySpin = true) { SyncPlanetPositionsInternal(bPushBodySpin); }

private:
	void SyncPlanetPositions();
	void SyncPlanetPositionsInternal(bool bPushBodySpin);
	void ProjectDelegatedBuildings();

	TMap<int32, TWeakObjectPtr<ACosmPlanetActor>> Planets;
	uint64 LastProjectedColonyRevision = MAX_uint64;
	/**
	 * Vessels spawned after the last ephemeris update would otherwise keep a zero
	 * spin until the next one, and a vessel that thinks its body is static never
	 * co-rotates, never sleeps on a body-fixed anchor and reports every contact as
	 * an impact. A short timer keeps the push current for every vessel.
	 */
	FTimerHandle SpinTimer;
};
