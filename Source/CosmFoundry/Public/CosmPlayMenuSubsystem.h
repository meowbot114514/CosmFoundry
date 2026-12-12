#pragma once

#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "CosmPlayMenuSubsystem.generated.h"

class ACosmPlayerController;
class AVessel;
class SCosmPlayMenu;
class UInputComponent;

struct FCosmMenuSlot
{
	FString Name;
	FDateTime ModifiedUtc;
};

/** Single-player session UI. Only the save subsystem reads and writes world data. */
UCLASS()
class COSMFOUNDRY_API UCosmPlayMenuSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static bool IsNewBaseSession(const UWorld& World);
	void AttachPlayer(ACosmPlayerController& Controller, UInputComponent* Input);
	void DetachPlayer(ACosmPlayerController& Controller);
	void QueueLaunchCheckpoint(AVessel* Vessel);

	void Pause();
	void Resume();
	bool IsOpen() const { return Menu.IsValid(); }
	bool IsTitle() const { return bOnTitle; }
	bool CanRetry() const { return bHasCurrentLaunch; }
	bool CanSave() const;
	void StartNewGame(bool bCareer);
	void Quit();

	TArray<FCosmMenuSlot> ListSlots() const;
	bool Save(const FString& Slot, FString& Error);
	bool Load(const FString& Slot, FString& Error);
	int32 GetAutosaveMinutes() const { return AutosaveMinutes; }
	void SetAutosaveMinutes(int32 Minutes);
	float GetVolume() const { return Volume; }
	void SetVolume(float Level);

private:
	void OpenTitle();
	void OpenMenu(bool bTitle);
	void QuickAccess();
	void HandleAutosave();
	void ScheduleAutosave();
	void ApplyVolume() const;

	TWeakObjectPtr<ACosmPlayerController> Player;
	TSharedPtr<SCosmPlayMenu> Menu;
	FTimerHandle StartupTimer;
	FTimerHandle CheckpointTimer;
	FTimerHandle AutosaveTimer;
	bool bVisitedWorld = false;
	bool bHasCurrentLaunch = false;
	bool bOnTitle = false;
	bool bOwnsPause = false;
	bool bInteractive = false;
	bool bPreviousCursor = false;
	int32 AutosaveMinutes = 5;
	float Volume = 1.0f;
};
