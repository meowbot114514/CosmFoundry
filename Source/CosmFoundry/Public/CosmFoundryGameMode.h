#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Engine/TimerHandle.h"
#include "CosmTypes.h"
#include "CosmSurveyFlight.h"
#include "CosmFoundryGameMode.generated.h"

class AVessel;
class ACosmPlanetActor;
class UPlanetDefinition;
class UCosmNoiseStackDef;
class UCosmSessionSubsystem;
struct FCosmLandingSite;

/** One persistent planetary scene for orbit, ground and EVA. */
UCLASS()
class COSMFOUNDRY_API ACosmFoundryGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ACosmFoundryGameMode();

	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual void BeginPlay() override;
	virtual void PostLogin(APlayerController* NewPlayer) override;

protected:
	/** Star system, orbits, shells, vessels: the unchanged space layer. */
	void SetupSpaceWorld();

	void SetupCodeDefaultAssets();
	void StripForeignLevelActors();
	void StripForeignLevelActorsDelayed();

	/** Place the player in the current layer (called from both setup and login). */
	void PlacePlayerPawn(APlayerController* NewPlayer);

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

	UPROPERTY(Transient)
	TObjectPtr<ACosmPlanetActor> HomePlanetActor;

	FCosmBodyHandle PlanetHandle;
	FVector PlanetUniPosM = FVector::ZeroVector;

	/** Universe point that maps to UE world zero (near-orbit observer start). */
	FVector ObserverStartUniM = FVector::ZeroVector;


	FTimerHandle ForeignStripTimer;
	int32 ForeignStripPassesRemaining = 0;
};
