#include "CosmAeroLabWindow.h"
#include "CosmAeroLab.h"
#include "CosmVesselTypes.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SWidget.h"

namespace CosmAeroLab
{
namespace
{
	TSharedPtr<SWidget> GStandaloneWidget;
	TStrongObjectPtr<UVesselDefinition> GStandaloneCraft;
	TSharedPtr<FBaseline> GStandaloneBaseline;
	TArray<FCosmBodyInfo> GStandaloneBodies;
	bool GStandaloneOpen = false;
}

void StartStandalone(UWorld& World, const FString& SystemPath)
{
	APlayerController* Player = World.GetFirstPlayerController();
	UGameViewportClient* View = World.GetGameViewport();
	if (!Player || !View || GStandaloneOpen) { return; }

	FString HomeName;
	GStandaloneBodies = LoadStandaloneBodies(&World, SystemPath, &HomeName);
	if (GStandaloneBodies.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("AeroLab: no surface bodies loaded from %s"), *SystemPath);
	}
	UVesselDefinition* Craft = MakeStandaloneCraft(&World);
	if (!Craft) { Craft = MakeReducerStack(); }
	if (!Craft)
	{
		UE_LOG(LogTemp, Error, TEXT("AeroLab: stock craft could not be built"));
		return;
	}
	GStandaloneCraft.Reset(Craft);
	GStandaloneBaseline = MakeShared<FBaseline>();

	TWeakObjectPtr<UWorld> WeakWorld(&World);
	TFunction<void()> Close = [WeakWorld]()
	{
		if (GStandaloneWidget.IsValid())
		{
			if (UWorld* W = WeakWorld.Get())
			{
				if (UGameViewportClient* V = W->GetGameViewport())
				{
					V->RemoveViewportWidgetContent(GStandaloneWidget.ToSharedRef());
				}
			}
			GStandaloneWidget.Reset();
		}
		GStandaloneOpen = false;
		FPlatformMisc::RequestExit(false);
	};

	GStandaloneWidget = CreateStandalone(*Craft, GStandaloneBodies, TEXT("Foundry Launch Vehicle"),
		GStandaloneBaseline.ToSharedRef(), Close);
	GStandaloneOpen = true;
	Player->bShowMouseCursor = true;
	if (GEngine) { GEngine->bEnableOnScreenDebugMessagesDisplay = false; }
	View->AddViewportWidgetContent(GStandaloneWidget.ToSharedRef(), 210);
	FInputModeUIOnly Input;
	Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	Input.SetWidgetToFocus(GStandaloneWidget.ToSharedRef());
	Player->SetInputMode(Input);
	UE_LOG(LogTemp, Display, TEXT("AeroLab: standalone window opened (%d bodies, %d parts)"),
		GStandaloneBodies.Num(), Craft->Parts.Num());
}
}
