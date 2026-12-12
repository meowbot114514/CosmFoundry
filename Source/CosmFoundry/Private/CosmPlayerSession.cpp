#include "CosmPlayerController.h"

#include "CosmCareerPanel.h"
#include "CosmCareerSubsystem.h"
#include "CosmCheats.h"
#include "CosmCommandAuthority.h"
#include "CosmVesselActor.h"
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"

void ACosmPlayerController::AttachCareerPanel()
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (Viewport && IsLocalController() && !CareerPanel)
	{
		CareerPanel = MakeCosmCareerPanel(*GetGameInstance());
		Viewport->AddViewportWidgetContent(CareerPanel.ToSharedRef(), 110);
	}
}

FGuid ACosmPlayerController::GetBaseVesselId() const
{
	const AVessel* Parked = DemoBaseVessel.Get();
	return Parked ? Parked->GetPersistentId() : FGuid{};
}

void ACosmPlayerController::RestoreBaseView(AVessel* ParkedVessel, int32 Stage)
{
	DemoBaseVessel = ParkedVessel;
	bDemoBaseValid = IsValid(ParkedVessel);
	bDemoBaseMode = bDemoBaseValid;
	DemoStage = bDemoBaseValid ? FMath::Clamp(Stage, 0, 4) : 0;
	if (GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->IsEnabled())
	{
		CosmCheats::bInfiniteFuel = false;
		bEnableSeamlessSurfacePatch = true;
	}
}

bool ACosmPlayerController::CanIssueFlightCommand() const
{
	const AVessel* Ship = GetFlightVessel();
	return Ship && CosmCommandAuthority::CanCommand(*Ship);
}

bool ACosmPlayerController::IsCareerFlight() const
{
	return bStartingCareer || GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->IsEnabled();
}

bool ACosmPlayerController::AllowSandboxTools() const
{
	if (!IsCareerFlight()) { return true; }
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(40, 3.0f, FColor::Orange, TEXT("Available in Sandbox only"));
	}
	return false;
}
