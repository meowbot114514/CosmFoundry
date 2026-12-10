#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Engine/TimerHandle.h"
#include "CosmTypes.h"
#include "CosmSurveyFlight.h"
#include "CosmFoundryGameMode.generated.h"

class AVessel;
class ACosmPlanetActor;
class ACosmLocalMapActor;
class ACosmSurfaceRocket;
class UPlanetDefinition;
class UCosmNoiseStackDef;
class UCosmSessionSubsystem;
struct FCosmLandingSite;

/**
 * Two-world orchestrator.
 *
 * The project has exactly ONE playable map (/Engine/Maps/Entry) but TWO
 * independent worlds built by this GameMode at BeginPlay:
 *
 *  - Space world: star system, orbits, 3D map, vessels and whole-planet shells.
 *    The player is a free-flying survey observer in near orbit.
 *  - Surface world: a RimWorld-style local tile map generated from the landing
 *    record in UCosmSessionSubsystem. No orbital actors or systems exist here.
 *
 * They only interact in near orbit (L to land, F to return) and exchange only
 * the landing record + universe time through the GameInstance subsystem.
 */
UCLASS()
class COSMFOUNDRY_API ACosmFoundryGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ACosmFoundryGameMode();

	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual void BeginPlay() override;
	virtual void PostLogin(APlayerController* NewPlayer) override;

	ACosmLocalMapActor* GetLocalMap() const { return LocalMap; }
	const ACosmSurfaceRocket* GetSurfaceRocket() const { return SurfaceRocket; }

	/** Resolve a landing site against the same definitions used to build the surface world. */
	UPlanetDefinition* LoadSurfacePlanet(UObject& DefinitionOwner, FName SystemId, FName BodyName,
		const FCosmLandingSite& Site, FString& OutError) const;

protected:
	/** Star system, orbits, shells, vessels: the unchanged space layer. */
	void SetupSpaceWorld();

	/** Separate local tile map world generated from the session landing site. */
	void SetupSurfaceWorld();

	void SetupCodeDefaultAssets();
	void StripForeignLevelActors();
	void StripForeignLevelActorsDelayed();

	/** Place the player in the current layer (called from both setup and login). */
	void PlacePlayerPawn(APlayerController* NewPlayer);
	TOptional<bool> RestoredSurfaceRocketControl;
	TOptional<FCosmSurveyFlight> RestoredSurveyFlight;

	UCosmSessionSubsystem* GetSessionSubsystem() const;

	/** Remove template level floors/lights/player starts so the procedural world is clean. */
	UPROPERTY(EditDefaultsOnly, Category = "Cosm|System")
	bool bStripForeignLevelActors = true;

	/** System definition path, relative to the project Config directory. */
	UPROPERTY(EditDefaultsOnly, Category = "Cosm|System")
	FString SystemDefinitionFile = TEXT("CosmSystem.json");

	UPROPERTY(Transient)
	TObjectPtr<UPlanetDefinition> PlanetDef;

	UPROPERTY(Transient)
	TObjectPtr<UCosmNoiseStackDef> ShapeDef;

	/** Definitions created by the JSON loader (GC anchor for noise + biomes). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UPlanetDefinition>> LoadedPlanets;

	UPROPERTY(Transient)
	TObjectPtr<AVessel> DemoVessel;

	/** Vessel spawned from the surface 100 km launch handoff. */
	UPROPERTY(Transient)
	TObjectPtr<AVessel> LaunchVessel;

	FCosmBodyHandle LaunchHandoffBody;

	UPROPERTY(Transient)
	TObjectPtr<ACosmPlanetActor> HomePlanetActor;

	/** The local surface map, only valid in the surface world. */
	UPROPERTY(Transient)
	TObjectPtr<ACosmLocalMapActor> LocalMap;

	/** Ground-side launch vehicle / entry vehicle. */
	UPROPERTY(Transient)
	TObjectPtr<ACosmSurfaceRocket> SurfaceRocket;

	FCosmBodyHandle PlanetHandle;
	FVector PlanetUniPosM = FVector::ZeroVector;

	/** Universe point that maps to UE world zero (near-orbit observer start). */
	FVector ObserverStartUniM = FVector::ZeroVector;

	bool bSurfaceWorld = false;

	FTimerHandle ForeignStripTimer;
	int32 ForeignStripPassesRemaining = 0;
};
