#include "CosmPlayMenuSubsystem.h"

#include "AudioDevice.h"
#include "AudioDeviceHandle.h"
#include "Components/InputComponent.h"
#include "CosmPlayerController.h"
#include "CosmPlayMenuRules.h"
#include "CosmSaveSubsystem.h"
#include "CosmSessionSubsystem.h"
#include "CosmSurfaceRules.h"
#include "CosmVesselActor.h"
#include "CosmVabSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "SCosmPlayMenu.h"
#include "TimerManager.h"
#include "Widgets/SViewport.h"

namespace CosmPlayMenu
{
	constexpr const TCHAR* SettingsSection = TEXT("CosmFoundry.PlayMenu");

	void Notify(const FString& Message, bool bError)
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 4.f, bError ? FColor::Orange : FColor::Cyan, Message);
		}
		if (bError)
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmPlayMenu: %s"), *Message);
		}
	}
}

bool UCosmPlayMenuSubsystem::IsNewBaseSession(const UWorld& World)
{
	return World.URL.HasOption(TEXT("CosmSandbox")) || World.URL.HasOption(TEXT("CosmCareer"));
}

void UCosmPlayMenuSubsystem::AttachPlayer(ACosmPlayerController& Controller, UInputComponent* Input)
{
	if (!Controller.IsLocalController() || !Controller.GetWorld()->GetGameViewport()) { return; }
	Player = &Controller;
	const TCHAR* Args = FCommandLine::Get();
	const bool bFirstVisit = !bVisitedWorld;
	bVisitedWorld = true;
	bInteractive = CosmPlayMenu::AllowInteraction(Args);
	if (!bInteractive) { return; }

	if (Input)
	{
		Input->BindKey(EKeys::Escape, IE_Pressed, this, &UCosmPlayMenuSubsystem::Pause);
		Input->BindKey(EKeys::F6, IE_Pressed, this, &UCosmPlayMenuSubsystem::QuickAccess);
	}

	if (bFirstVisit)
	{
		GConfig->GetInt(CosmPlayMenu::SettingsSection, TEXT("AutosaveMinutes"), AutosaveMinutes, GGameUserSettingsIni);
		AutosaveMinutes = FMath::Clamp(AutosaveMinutes, 0, 60);
		GConfig->GetFloat(CosmPlayMenu::SettingsSection, TEXT("Volume"), Volume, GGameUserSettingsIni);
		Volume = FMath::Clamp(Volume, 0.f, 1.f);
	}
	ApplyVolume();
	ScheduleAutosave();

	// GameMode finishes spawning and possessing the initial pawn after BeginPlay.
	if (bFirstVisit && !Controller.IsSurveying() && !IsNewBaseSession(*Controller.GetWorld())
		&& CosmPlayMenu::ShouldShowTitle(Args))
	{
		StartupTimer = Controller.GetWorldTimerManager().SetTimerForNextTick(this, &UCosmPlayMenuSubsystem::OpenTitle);
	}
}

void UCosmPlayMenuSubsystem::DetachPlayer(ACosmPlayerController& Controller)
{
	if (Player.IsValid() && Player.Get() != &Controller) { return; }
	FTimerManager& Timers = Controller.GetWorldTimerManager();
	Timers.ClearTimer(StartupTimer);
	Timers.ClearTimer(CheckpointTimer);
	Timers.ClearTimer(AutosaveTimer);
	if (Menu && Controller.GetWorld()->GetGameViewport())
	{
		Controller.GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(Menu.ToSharedRef());
	}
	Menu.Reset();
	bOnTitle = false;
	bOwnsPause = false;
	Player.Reset();
}

void UCosmPlayMenuSubsystem::OpenTitle()
{
	OpenMenu(true);
}

void UCosmPlayMenuSubsystem::Pause()
{
	if (const auto* PC = Player.Get(); PC && PC->IsVabMode())
	{
		auto* Vab = PC->GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if (Vab && Vab->IsFairingDrawing())
		{
			// ESC finishes fairing drawing instead of opening the pause menu;
			// RMB orbit/pan never reaches this path.
			Vab->EndFairingDrawing();
			return;
		}
		if (Vab && Vab->CancelActiveEdit()) { return; }
	}
	OpenMenu(false);
}

void UCosmPlayMenuSubsystem::OpenMenu(bool bTitle)
{
	ACosmPlayerController* PC = Player.Get();
	if (!PC || Menu || !FSlateApplication::IsInitialized()) { return; }
	UGameViewportClient* Viewport = PC->GetWorld()->GetGameViewport();
	if (!Viewport) { return; }

	bOwnsPause = !UGameplayStatics::IsGamePaused(PC);
	if (bOwnsPause && !UGameplayStatics::SetGamePaused(PC, true))
	{
		bOwnsPause = false;
		CosmPlayMenu::Notify(TEXT("Cannot pause during world travel."), true);
		return;
	}
	bPreviousCursor = PC->bShowMouseCursor;
	bOnTitle = bTitle;
	Menu = SNew(SCosmPlayMenu, *this);
	Viewport->AddViewportWidgetContent(Menu.ToSharedRef(), 10000);
	PC->FlushPressedKeys();
	PC->bShowMouseCursor = true;
	FInputModeUIOnly Mode;
	Mode.SetWidgetToFocus(Menu);
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	PC->SetInputMode(Mode);
	// Apply focus immediately as well as through the viewport's next reply.
	// A title opened by a timer has no triggering input event to reply to.
	FSlateApplication::Get().SetKeyboardFocus(Menu);
}

void UCosmPlayMenuSubsystem::Resume()
{
	ACosmPlayerController* PC = Player.Get();
	if (!Menu || !PC) { return; }
	bOnTitle = false;
	UGameViewportClient* Viewport = PC->GetWorld()->GetGameViewport();
	if (Viewport) { Viewport->RemoveViewportWidgetContent(Menu.ToSharedRef()); }
	Menu.Reset();
	PC->FlushPressedKeys();
	PC->bShowMouseCursor = bPreviousCursor;
	if (bPreviousCursor)
	{
		FInputModeGameAndUI Mode;
		Mode.SetHideCursorDuringCapture(false);
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		if (Viewport) { Mode.SetWidgetToFocus(Viewport->GetGameViewportWidget()); }
		PC->SetInputMode(Mode);
	}
	else
	{
		PC->SetInputMode(FInputModeGameOnly());
	}
	if (Viewport && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(Viewport->GetGameViewportWidget());
	}
	if (bOwnsPause) { UGameplayStatics::SetGamePaused(PC, false); }
	bOwnsPause = false;
}

void UCosmPlayMenuSubsystem::StartNewGame(bool bCareer)
{
	if (!Player.IsValid()) { return; }
	Resume();
	bHasCurrentLaunch = false;
	GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>()->ResetForNewGame();
	UGameplayStatics::OpenLevel(Player.Get(), FName(CosmSurface::TransitionLevel), true,
		bCareer ? TEXT("CosmCareer") : TEXT("CosmSandbox"));
}

void UCosmPlayMenuSubsystem::Quit()
{
	if (ACosmPlayerController* PC = Player.Get())
	{
		UKismetSystemLibrary::QuitGame(PC, PC, EQuitPreference::Quit, false);
	}
}

TArray<FCosmMenuSlot> UCosmPlayMenuSubsystem::ListSlots() const
{
	TArray<FCosmMenuSlot> Result;
	if (const auto* Saves = GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>())
	{
		for (const FString& Name : Saves->ListSlots())
		{
			Result.Add(FCosmMenuSlot{Name, Saves->GetSlotModifiedUtc(Name)});
		}
		CosmPlayMenu::SortSlots(Result);
	}
	return Result;
}

bool UCosmPlayMenuSubsystem::CanSave() const
{
	const ACosmPlayerController* PC = Player.Get();
	return PC && !bOnTitle && !PC->IsVabMode() && !PC->IsColonyScreenOpen() && !PC->IsMapMode()
		&& (PC->IsSurveying() || Cast<AVessel>(PC->GetPawn()) != nullptr);
}

bool UCosmPlayMenuSubsystem::Save(const FString& Slot, FString& Error)
{
	if (!CanSave())
	{
		Error = TEXT("Return to the flight view and board your ship before saving.");
		return false;
	}
	return GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>()->SaveSlot(Slot, Error);
}

bool UCosmPlayMenuSubsystem::Load(const FString& Slot, FString& Error)
{
	const ACosmPlayerController* PC = Player.Get();
	if (!PC || PC->IsColonyScreenOpen() || PC->IsVabMode())
	{
		Error = TEXT("Close the colony view or hangar first.");
		return false;
	}
	if (!GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>()->LoadSlot(Slot, Error))
	{
		return false;
	}
	bHasCurrentLaunch = Slot == CosmPlayMenu::LaunchSlot;
	ScheduleAutosave();
	Resume();
	return true;
}

void UCosmPlayMenuSubsystem::QuickAccess()
{
	ACosmPlayerController* PC = Player.Get();
	if (!PC || Menu || PC->IsSlateTextInputFocused()) { return; }
	if (PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift))
	{
		Pause();
		if (Menu) { Menu->RequestLoad(CosmPlayMenu::QuickSlot); }
		return;
	}
	FString Error;
	const bool bSaved = Save(CosmPlayMenu::QuickSlot, Error);
	CosmPlayMenu::Notify(bSaved ? TEXT("Quick save complete.") : Error, !bSaved);
}

void UCosmPlayMenuSubsystem::QueueLaunchCheckpoint(AVessel* Vessel)
{
	if (!bInteractive || !Player.IsValid() || !Vessel) { return; }
	bHasCurrentLaunch = false;
	// OnDemoVabLaunched runs while the VAB pawn still owns control. Wait for
	// ExitVab, then verify the identity before replacing the launch checkpoint.
	const TWeakObjectPtr<AVessel> Expected = Vessel;
	FTimerManager& Timers = Player->GetWorldTimerManager();
	Timers.ClearTimer(CheckpointTimer);
	CheckpointTimer = Timers.SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, Expected]()
	{
		if (!Expected.IsValid() || !Player.IsValid() || Player->GetPawn() != Expected.Get()) { return; }
		FString Error;
		bHasCurrentLaunch = Save(CosmPlayMenu::LaunchSlot, Error);
		if (!bHasCurrentLaunch)
		{
			CosmPlayMenu::Notify(FString::Printf(TEXT("Launch checkpoint unavailable. %s"), *Error), true);
		}
	}));
}

void UCosmPlayMenuSubsystem::HandleAutosave()
{
	if (!CanSave() || IsOpen()) { return; }
	FString Error;
	if (!Save(CosmPlayMenu::NextAutosave(ListSlots()), Error))
	{
		CosmPlayMenu::Notify(FString::Printf(TEXT("Autosave failed. %s"), *Error), true);
	}
}

void UCosmPlayMenuSubsystem::ScheduleAutosave()
{
	if (!Player.IsValid() || !bInteractive) { return; }
	FTimerManager& Timers = Player->GetWorldTimerManager();
	Timers.ClearTimer(AutosaveTimer);
	if (AutosaveMinutes > 0)
	{
		Timers.SetTimer(AutosaveTimer, this, &UCosmPlayMenuSubsystem::HandleAutosave, 60.f * AutosaveMinutes, true);
	}
}

void UCosmPlayMenuSubsystem::SetAutosaveMinutes(int32 Minutes)
{
	AutosaveMinutes = FMath::Clamp(Minutes, 0, 60);
	GConfig->SetInt(CosmPlayMenu::SettingsSection, TEXT("AutosaveMinutes"), AutosaveMinutes, GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
	ScheduleAutosave();
}

void UCosmPlayMenuSubsystem::ApplyVolume() const
{
	if (Player.IsValid())
	{
		FAudioDeviceHandle Device = Player->GetWorld()->GetAudioDevice();
		if (Device.IsValid()) { Device->SetTransientPrimaryVolume(Volume); }
	}
}

void UCosmPlayMenuSubsystem::SetVolume(float Level)
{
	Volume = FMath::Clamp(Level, 0.f, 1.f);
	ApplyVolume();
	GConfig->SetFloat(CosmPlayMenu::SettingsSection, TEXT("Volume"), Volume, GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
}
