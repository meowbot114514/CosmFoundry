#include "CosmSaveSubsystem.h"

#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmSaveGame.h"
#include "CosmSessionSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"

#include "Engine/World.h"
#include "Misc/EngineVersion.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "EngineUtils.h"

void UCosmSaveSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LastError.Reset();
	PendingStartupSlot.Reset();
}

FString UCosmSaveSubsystem::SanitizeSlotName(const FString& SlotName)
{
	FString Clean = FPaths::GetCleanFilename(SlotName);
	Clean.ReplaceInline(TEXT("/"), TEXT("_"));
	Clean.ReplaceInline(TEXT("\\"), TEXT("_"));
	Clean.ReplaceInline(TEXT(":"), TEXT("_"));
	Clean.TrimStartAndEndInline();
	return Clean.IsEmpty() ? TEXT("quick") : Clean;
}

FString UCosmSaveSubsystem::SlotFilePath(const FString& SlotName)
{
	return FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("SaveGames"),
		SanitizeSlotName(SlotName) + TEXT(".sav"));
}

bool UCosmSaveSubsystem::DoesSlotExist(const FString& SlotName) const
{
	return IFileManager::Get().FileExists(*SlotFilePath(SlotName));
}

TArray<FString> UCosmSaveSubsystem::ListSlots() const
{
	TArray<FString> Result;
	TArray<FString> Files;
	const FString Dir = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("SaveGames"));
	IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.sav")), true, false);
	for (const FString& File : Files)
	{
		Result.Add(FPaths::GetBaseFilename(File));
	}
	Result.Sort();
	return Result;
}

bool UCosmSaveSubsystem::DeleteSlot(const FString& SlotName)
{
	return IFileManager::Get().Delete(
		*SlotFilePath(SlotName), false, true, true);
}

void UCosmSaveSubsystem::RequestLoadOnStartup(const FString& SlotName)
{
	PendingStartupSlot = SanitizeSlotName(SlotName);
}

bool UCosmSaveSubsystem::ConsumeStartupLoad(FString& OutSlotName)
{
	if (PendingStartupSlot.IsEmpty())
	{
		return false;
	}
	OutSlotName = PendingStartupSlot;
	PendingStartupSlot.Reset();
	return true;
}

AVessel* UCosmSaveSubsystem::FindSaveVessel() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
	{
		if (AVessel* FocusVessel = Cast<AVessel>(Origin->GetFocusActor()))
		{
			return FocusVessel;
		}
	}
	if (APlayerController* PC = World->GetFirstPlayerController())
	{
		if (AVessel* PawnVessel = Cast<AVessel>(PC->GetPawn()))
		{
			return PawnVessel;
		}
	}
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

bool UCosmSaveSubsystem::BuildSave(
	UCosmSaveGame*& OutSave, FString& OutError)
{
	OutSave = nullptr;
	UWorld* World = GetWorld();
	if (!World)
	{
		OutError = TEXT("No current world");
		return false;
	}
	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UGameInstance* GameInstance = GetGameInstance();
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	if (!Time || !Orbit)
	{
		OutError = TEXT("Time/Orbit subsystem unavailable");
		return false;
	}

	UCosmSaveGame* Save = NewObject<UCosmSaveGame>(this);
	Save->Header.Format = TEXT("cosmfoundry.save");
	Save->Header.Schema = UCosmSaveGame::CurrentSchema;
	Save->Header.GameVersion = FApp::GetBuildVersion();
	Save->Header.EngineVersion = FEngineVersion::Current().ToString();
	Save->Header.CreatedAtUtc = FDateTime::UtcNow().ToIso8601();
	Save->Header.UniverseTimeSec = Time->GetUniverseTime();

	TArray<FCosmBodyInfo> Infos;
	Orbit->GetAllBodies(Infos);
	for (const FCosmBodyInfo& Info : Infos)
	{
		FOrbitalElements Elements;
		if (!Orbit->GetBodyElements(Info.Handle, Elements))
		{
			// The root star has no parent-relative conic.
			continue;
		}
		FCosmBodySave BodySave;
		BodySave.Name = Info.Name;
		BodySave.Elements = Elements;
		Save->Bodies.Add(BodySave);
	}

	AVessel* Vessel = FindSaveVessel();
	if (Vessel)
	{
		FCosmPlayerSave& Player = Save->Player;
		Player.bValid = true;
		Player.VesselName = Vessel->GetName();
		Player.UniPosM = Vessel->GetUniversePosMeters();
		Player.UniVelMps = Vessel->GetUniverseVelMps();
		Player.Rotation = Vessel->GetActorRotation();
		Player.bOnRails = Vessel->IsOnRails();
		Player.bLandedSleep = Vessel->IsLandedSleeping();
		Player.CurrentStage = Vessel->GetCurrentStage();
		Player.bHasStageFuelState = true;
		Player.StageFuelKg = Vessel->GetStageFuelKgArray();
		Player.PartStates = Vessel->GetPartStates();
		Player.DecouplerLinks = Vessel->GetDecouplerLinks();
	}

	if (Session)
	{
		FCosmSessionSave& S = Save->Session;
		S.bSurfaceMode = Session->bSurfaceMode;
		S.SpaceTimeSec = Session->SpaceTimeSec;
		S.StarLightColor = Session->StarLightColor;
		S.StarLightIntensity = Session->StarLightIntensity;
		S.StarTemperatureK = Session->StarTemperatureK;
		S.Landing = Session->Landing;
		S.HandoffMode = Session->HandoffMode;
		S.HandoffDirection = Session->HandoffDirection;
		S.HandoffAltitudeM = Session->HandoffAltitudeM;
		S.HandoffFuelKg = Session->HandoffFuelKg;
		S.bHasStageFuelState = Session->bHasStageFuelState;
		S.HandoffStageFuelKg = Session->HandoffStageFuelKg;
		S.HandoffStage = Session->HandoffStage;
		S.HandoffVerticalSpeedMps = Session->HandoffVerticalSpeedMps;
		S.bHasHandoffFlightState = Session->bHasHandoffFlightState;
		S.HandoffLocalPositionM = Session->HandoffLocalPositionM;
		S.HandoffLocalVelocityMps = Session->HandoffLocalVelocityMps;
		S.HandoffAttitudeUp = Session->HandoffAttitudeUp;
		S.HandoffAttitudeForward = Session->HandoffAttitudeForward;
		S.HandoffDatumAltitudeM = Session->HandoffDatumAltitudeM;
		if (Session->bHasVabConfig)
		{
			Save->Player.bHasVabConfig = true;
			Save->Player.VabConfig = Session->VabConfig;
		}
	}

	OutSave = Save;
	return true;
}

bool UCosmSaveSubsystem::SaveSlot(
	const FString& SlotName, FString& OutError)
{
	OutError.Reset();
	LastError.Reset();
	UCosmSaveGame* Save = nullptr;
	if (!BuildSave(Save, OutError))
	{
		LastError = OutError;
		return false;
	}

	const FString CleanSlot = SanitizeSlotName(SlotName);
	const FString TempSlot = CleanSlot + TEXT("__tmp");
	const FString TempPath = SlotFilePath(TempSlot);
	const FString FinalPath = SlotFilePath(CleanSlot);
	IFileManager::Get().Delete(*TempPath, false, true, true);
	if (!UGameplayStatics::SaveGameToSlot(Save, TempSlot, 0))
	{
		OutError = FString::Printf(
			TEXT("Could not write temporary save slot '%s'"), *TempSlot);
		LastError = OutError;
		return false;
	}

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(FinalPath), true);
	if (!IFileManager::Get().Move(*FinalPath, *TempPath, true, true, false, true))
	{
		IFileManager::Get().Delete(*TempPath, false, true, true);
		OutError = FString::Printf(
			TEXT("Could not finalize save slot '%s'"), *CleanSlot);
		LastError = OutError;
		return false;
	}
	return true;
}

bool UCosmSaveSubsystem::ApplySave(
	const UCosmSaveGame& Save, FString& OutError)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		OutError = TEXT("No current world");
		return false;
	}
	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UGameInstance* GameInstance = GetGameInstance();
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	if (!Time || !Orbit || !Origin)
	{
		OutError = TEXT("Time/Orbit/Origin subsystem unavailable");
		return false;
	}

	Time->SetUniverseTime(Save.Header.UniverseTimeSec);
	for (const FCosmBodySave& Body : Save.Bodies)
	{
		if (!Orbit->SetBodyElementsByName(Body.Name, Body.Elements))
		{
			OutError = FString::Printf(
				TEXT("Save references unknown body '%s'"), *Body.Name.ToString());
			return false;
		}
	}
	Orbit->UpdatePositionsNow();

	if (Session)
	{
		const FCosmSessionSave& S = Save.Session;
		Session->bSurfaceMode = S.bSurfaceMode;
		Session->SpaceTimeSec = S.SpaceTimeSec;
		Session->StarLightColor = S.StarLightColor;
		Session->StarLightIntensity = S.StarLightIntensity;
		Session->StarTemperatureK = S.StarTemperatureK;
		Session->Landing = S.Landing;
		Session->HandoffMode = S.HandoffMode;
		Session->HandoffDirection = S.HandoffDirection;
		Session->HandoffAltitudeM = S.HandoffAltitudeM;
		Session->HandoffFuelKg = S.HandoffFuelKg;
		Session->bHasStageFuelState = S.bHasStageFuelState;
		Session->HandoffStageFuelKg = S.HandoffStageFuelKg;
		Session->HandoffStage = S.HandoffStage;
		Session->HandoffVerticalSpeedMps = S.HandoffVerticalSpeedMps;
		Session->bHasHandoffFlightState = S.bHasHandoffFlightState;
		Session->HandoffLocalPositionM = S.HandoffLocalPositionM;
		Session->HandoffLocalVelocityMps = S.HandoffLocalVelocityMps;
		Session->HandoffAttitudeUp = S.HandoffAttitudeUp;
		Session->HandoffAttitudeForward = S.HandoffAttitudeForward;
		Session->HandoffDatumAltitudeM = S.HandoffDatumAltitudeM;
		Session->bHasVabConfig = Save.Player.bHasVabConfig;
		if (Save.Player.bHasVabConfig)
		{
			Session->VabConfig = Save.Player.VabConfig;
		}
	}

	AVessel* Vessel = FindSaveVessel();
	if (Save.Player.bValid && !Save.Player.VesselName.IsEmpty())
	{
		for (TActorIterator<AVessel> It(World); It; ++It)
		{
			if (It->GetName() == Save.Player.VesselName)
			{
				Vessel = *It;
				break;
			}
		}
	}
	if (Save.Player.bValid)
	{
		if (!Vessel)
		{
			OutError = TEXT("Save contains a vessel but the world has none");
			return false;
		}
		if (Save.Player.bHasVabConfig)
		{
			Vessel->ApplyVabConfig(Save.Player.VabConfig);
		}
		if (Save.Player.bOnRails)
		{
			Vessel->ForceRailsState(
				Save.Player.UniPosM, Save.Player.UniVelMps);
		}
		else
		{
			Vessel->SetUniverseState(
				Save.Player.UniPosM, Save.Player.UniVelMps);
		}
		Vessel->SetActorRotation(Save.Player.Rotation);
		if (Save.Player.bHasStageFuelState)
		{
			Vessel->RestoreStageFuelState(
				Save.Player.CurrentStage, Save.Player.StageFuelKg);
		}
		Vessel->SetLandedSleep(Save.Player.bLandedSleep);
	}

	if (Vessel)
	{
		Origin->SetFocusActor(Vessel);
		Origin->InitializeOriginAt(Vessel->GetUniversePosMeters());
		Origin->SetRebaseEnabled(true);
		Vessel->SetActorLocation(FVector::ZeroVector);
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (PC->GetPawn() != Vessel)
			{
				PC->Possess(Vessel);
			}
		}
	}

	// Push planet actors once more through the new origin mapping.
	Orbit->UpdatePositionsNow();
	return true;
}

bool UCosmSaveSubsystem::LoadSlot(
	const FString& SlotName, FString& OutError)
{
	OutError.Reset();
	LastError.Reset();
	const FString CleanSlot = SanitizeSlotName(SlotName);
	if (!DoesSlotExist(CleanSlot))
	{
		OutError = FString::Printf(
			TEXT("Save slot '%s' does not exist"), *CleanSlot);
		LastError = OutError;
		return false;
	}
	USaveGame* RawSave = UGameplayStatics::LoadGameFromSlot(CleanSlot, 0);
	UCosmSaveGame* Save = Cast<UCosmSaveGame>(RawSave);
	if (!Save)
	{
		OutError = FString::Printf(
			TEXT("Save slot '%s' is not a CosmFoundry save"), *CleanSlot);
		LastError = OutError;
		return false;
	}
	if (!UCosmSaveGame::ValidateHeader(Save->Header, OutError))
	{
		LastError = OutError;
		return false;
	}
	if (!ApplySave(*Save, OutError))
	{
		LastError = OutError;
		return false;
	}
	return true;
}
