#pragma once

#include "CoreMinimal.h"
#include "CosmSurveyFlight.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "CosmSaveSubsystem.generated.h"

class UCosmSaveGame;
class AVessel;
class ACosmLocalMapActor;
class ACosmSurfaceRocket;
class UPlanetDefinition;
class UVesselDefinition;
struct FCosmSurfaceRocketState;

/**
 * Global save/load facade for the current game instance.
 *
 * The subsystem snapshots authoritative universe state (time, body elements,
 * vessel state, VAB and session handoff) into UCosmSaveGame and restores it
 * without storing actor pointers or world transforms.  Writes use a temporary
 * slot followed by a replace so a failed write cannot destroy the old save.
 */
UCLASS()
class COSMFOUNDRY_API UCosmSaveSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	//~ End USubsystem

	/** Save the current world to a user slot. */
	UFUNCTION(BlueprintCallable, Category = "Cosm|Save")
	bool SaveSlot(const FString& SlotName, FString& OutError);

	/** Restore a space save in place or open the saved surface site and resume its rocket. */
	UFUNCTION(BlueprintCallable, Category = "Cosm|Save")
	bool LoadSlot(const FString& SlotName, FString& OutError);

	UFUNCTION(BlueprintCallable, Category = "Cosm|Save")
	bool DeleteSlot(const FString& SlotName);

	UFUNCTION(BlueprintPure, Category = "Cosm|Save")
	TArray<FString> ListSlots() const;

	FDateTime GetSlotModifiedUtc(const FString& SlotName) const;

	UFUNCTION(BlueprintPure, Category = "Cosm|Save")
	bool DoesSlotExist(const FString& SlotName) const;

	/** Game-mode/startup hook: keep a load request until the first player and
	 *  vessel exist, then apply it once. */
	void RequestLoadOnStartup(const FString& SlotName);
	bool ConsumeStartupLoad(FString& OutSlotName);
	void BindPendingSurfaceSession();
	const FCosmSurfaceRocketState* GetPendingSurfaceState() const;
	const UPlanetDefinition* GetPendingSurfacePlanet() const { return PendingSurfacePlanet; }
	TOptional<FCosmSurveyFlight> FinishSurfaceRestore(ACosmLocalMapActor& Map, ACosmSurfaceRocket& Rocket);

	/** Last human-readable error, for console/HUD output. */
	const FString& GetLastError() const { return LastError; }

private:
	bool BuildSave(UCosmSaveGame*& OutSave, FString& OutError);
	bool ApplySave(const UCosmSaveGame& Save, FString& OutError);
	bool QueueSurfaceRestore(UCosmSaveGame& Save, FString& OutError);

	AVessel* FindSaveVessel() const;
	static FString SanitizeSlotName(const FString& SlotName);
	static FString SlotFilePath(const FString& SlotName);

	FString LastError;
	FString PendingStartupSlot;

	UPROPERTY(Transient)
	TObjectPtr<UCosmSaveGame> PendingSurfaceSave;
	UPROPERTY(Transient)
	TObjectPtr<UVesselDefinition> PendingSurfaceCraft;

	UPROPERTY(Transient)
	TObjectPtr<UPlanetDefinition> PendingSurfacePlanet;
};
