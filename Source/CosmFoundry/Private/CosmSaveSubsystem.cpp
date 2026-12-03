#include "CosmSaveSubsystem.h"

#include "CosmContentCatalog.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmSaveGame.h"
#include "CosmSessionSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselTypes.h"

#include "Engine/World.h"
#include "Misc/EngineVersion.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "EngineUtils.h"

namespace
{
	void CaptureVesselSave(
		AVessel& Vessel, FCosmVesselSave& OutSave, bool bControlled)
	{
		OutSave = FCosmVesselSave();
		OutSave.VesselName = Vessel.GetName();
		OutSave.bControlled = bControlled;
		OutSave.UniPosM = Vessel.GetUniversePosMeters();
		OutSave.UniVelMps = Vessel.GetUniverseVelMps();
		OutSave.Rotation = Vessel.GetActorRotation();
		OutSave.bOnRails = Vessel.IsOnRails();
		OutSave.bLandedSleep = Vessel.IsLandedSleeping();
		OutSave.CurrentStage = Vessel.GetCurrentStage();
		OutSave.bHasStageFuelState = true;
		OutSave.StageFuelKg = Vessel.GetStageFuelKgArray();
		OutSave.PartStates = Vessel.GetPartStates();
		OutSave.DecouplerLinks = Vessel.GetDecouplerLinks();

		const UVesselDefinition* Definition = Vessel.GetVesselDefinition();
		if (!Definition)
		{
			return;
		}
		for (const FCosmVesselPartInstance& Instance : Definition->Parts)
		{
			if (!Instance.Part)
			{
				continue;
			}
			FCosmVesselPartSave Part;
			Part.PartId = Instance.Part->PartId;
			Part.Stage = Instance.Stage;
			Part.RelTransform = Instance.RelTransform;
			OutSave.Parts.Add(Part);
		}
	}

	UVesselDefinition* RebuildVesselDefinition(
		const FCosmVesselSave& VesselSave, UObject* Outer, const UCosmContentCatalog& Content)
	{
		if (VesselSave.Parts.Num() == 0)
		{
			return nullptr;
		}
		UVesselDefinition* Definition = NewObject<UVesselDefinition>(
			Outer ? Outer : GetTransientPackage());
		if (!Definition)
		{
			return nullptr;
		}
		for (const FCosmVesselPartSave& SavedPart : VesselSave.Parts)
		{
			UPartDefinition* Part = Content.ResolvePart(SavedPart.PartId);
			if (!Part)
			{
				continue;
			}
			FCosmVesselPartInstance& Instance = Definition->Parts.AddDefaulted_GetRef();
			Instance.Part = Part;
			Instance.Stage = SavedPart.Stage;
			Instance.RelTransform = SavedPart.RelTransform;
		}
		return Definition->Parts.Num() > 0 ? Definition : nullptr;
	}

	void ApplyVesselSaveState(AVessel& Vessel, const FCosmVesselSave& VesselSave)
	{
		if (VesselSave.bOnRails)
		{
			Vessel.ForceRailsState(VesselSave.UniPosM, VesselSave.UniVelMps);
		}
		else
		{
			Vessel.SetUniverseState(VesselSave.UniPosM, VesselSave.UniVelMps);
		}
		Vessel.SetActorRotation(VesselSave.Rotation);
		if (VesselSave.bHasStageFuelState)
		{
			Vessel.RestoreStageFuelState(
				VesselSave.CurrentStage, VesselSave.StageFuelKg);
		}
		Vessel.SetLandedSleep(VesselSave.bLandedSleep);
	}
}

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

	AVessel* ControlledVessel = FindSaveVessel();
	TArray<AVessel*> Vessels;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		Vessels.Add(*It);
	}
	if (!ControlledVessel && Vessels.Num() > 0)
	{
		ControlledVessel = Vessels[0];
	}
	Vessels.Sort([ControlledVessel](const AVessel& A, const AVessel& B)
	{
		if (&A == ControlledVessel) { return true; }
		if (&B == ControlledVessel) { return false; }
		return A.GetName() < B.GetName();
	});
	for (AVessel* Vessel : Vessels)
	{
		FCosmVesselSave VesselSave;
		CaptureVesselSave(*Vessel, VesselSave, Vessel == ControlledVessel);
		Save->Vessels.Add(MoveTemp(VesselSave));
	}

	if (ControlledVessel)
	{
		FCosmPlayerSave& Player = Save->Player;
		Player.bValid = true;
		Player.VesselName = ControlledVessel->GetName();
		Player.UniPosM = ControlledVessel->GetUniversePosMeters();
		Player.UniVelMps = ControlledVessel->GetUniverseVelMps();
		Player.Rotation = ControlledVessel->GetActorRotation();
		Player.bOnRails = ControlledVessel->IsOnRails();
		Player.bLandedSleep = ControlledVessel->IsLandedSleeping();
		Player.CurrentStage = ControlledVessel->GetCurrentStage();
		Player.bHasStageFuelState = true;
		Player.StageFuelKg = ControlledVessel->GetStageFuelKgArray();
		Player.PartStates = ControlledVessel->GetPartStates();
		Player.DecouplerLinks = ControlledVessel->GetDecouplerLinks();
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
		const FCosmFlightHandoff& Snapshot = Session->FlightHandoff;
		S.HandoffMode = Snapshot.Mode;
		S.HandoffDirection = Snapshot.Direction;
		S.HandoffAltitudeM = Snapshot.AltitudeM;
		S.HandoffFuelKg = Snapshot.FuelKg;
		S.bHasStageFuelState = Snapshot.bHasStageFuel;
		S.HandoffStageFuelKg = Snapshot.StageFuelKg;
		S.HandoffStage = Snapshot.Stage;
		S.HandoffVerticalSpeedMps = Snapshot.VerticalSpeedMps;
		S.bHasHandoffFlightState = Snapshot.HasBodyState();
		S.HandoffLocalPositionM = Snapshot.BodyPositionM;
		S.HandoffLocalVelocityMps = Snapshot.BodyVelocityMps;
		S.HandoffAttitudeUp = Snapshot.BodyAttitude.GetAxisZ();
		S.HandoffAttitudeForward = Snapshot.BodyAttitude.GetAxisX();
		S.HandoffDatumAltitudeM = Snapshot.DatumAltitudeM;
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
	const UCosmContentCatalog* Content = GameInstance->GetSubsystem<UCosmContentCatalog>();
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	if (!Time || !Orbit || !Origin || !Content)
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
		FCosmFlightHandoff Snapshot;
		Snapshot.Mode = S.HandoffMode;
		Snapshot.Frame = S.bHasHandoffFlightState ? ECosmHandoffFrame::BodyCentredInertial : ECosmHandoffFrame::LegacyAltitude;
		Snapshot.BodyName = FName(*S.Landing.PlanetName);
		Snapshot.EpochSec = S.SpaceTimeSec;
		Snapshot.Direction = S.HandoffDirection;
		Snapshot.AltitudeM = S.HandoffAltitudeM;
		Snapshot.FuelKg = S.HandoffFuelKg;
		Snapshot.bHasStageFuel = S.bHasStageFuelState;
		Snapshot.StageFuelKg = S.HandoffStageFuelKg;
		Snapshot.Stage = S.HandoffStage;
		Snapshot.VerticalSpeedMps = S.HandoffVerticalSpeedMps;
		Snapshot.BodyPositionM = S.HandoffLocalPositionM;
		Snapshot.BodyVelocityMps = S.HandoffLocalVelocityMps;
		Snapshot.BodyAttitude = FRotationMatrix::MakeFromXZ(S.HandoffAttitudeForward, S.HandoffAttitudeUp).ToQuat();
		Snapshot.DatumAltitudeM = S.HandoffDatumAltitudeM;
		Session->FlightHandoff = MoveTemp(Snapshot);
		Session->HandoffCraft = nullptr;
		Session->bHasVabConfig = Save.Player.bHasVabConfig;
		if (Save.Player.bHasVabConfig)
		{
			Session->VabConfig = Save.Player.VabConfig;
		}
	}

	TArray<AVessel*> LoadedVessels;
	AVessel* ControlledVessel = nullptr;

	auto FindVesselByName = [World](const FString& Name) -> AVessel*
	{
		if (Name.IsEmpty())
		{
			return nullptr;
		}
		for (TActorIterator<AVessel> It(World); It; ++It)
		{
			if (It->GetName() == Name)
			{
				return *It;
			}
		}
		return nullptr;
	};

	if (Save.Vessels.Num() > 0)
	{
		FString ControlledName = Save.Player.VesselName;
		for (const FCosmVesselSave& VesselSave : Save.Vessels)
		{
			if (VesselSave.bControlled)
			{
				ControlledName = VesselSave.VesselName;
				break;
			}
		}

		for (const FCosmVesselSave& VesselSave : Save.Vessels)
		{
			UVesselDefinition* Definition = RebuildVesselDefinition(
				VesselSave, this, *Content);
			AVessel* Vessel = FindVesselByName(VesselSave.VesselName);
			if (!Vessel)
			{
				if (!Definition)
				{
					OutError = FString::Printf(
						TEXT("Vessel '%s' has no saved parts and does not exist"),
						*VesselSave.VesselName);
					return false;
				}
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride =
					ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				Vessel = World->SpawnActorDeferred<AVessel>(
					AVessel::StaticClass(), FTransform::Identity,
					nullptr, nullptr,
					ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
				if (!Vessel)
				{
					OutError = FString::Printf(
						TEXT("Could not spawn saved vessel '%s'"),
						*VesselSave.VesselName);
					return false;
				}
				Vessel->SetVesselDefinition(Definition);
				Vessel->FinishSpawning(FTransform::Identity);
			}
			else if (Definition)
			{
				Vessel->ApplyCraftDefinition(Definition);
			}
			ApplyVesselSaveState(*Vessel, VesselSave);
			LoadedVessels.Add(Vessel);
			if (VesselSave.bControlled
				|| VesselSave.VesselName == ControlledName)
			{
				ControlledVessel = Vessel;
			}
		}

		// A load is authoritative: remove vessels that are not in the save
		// (e.g. a child left over from the session that is being replaced).
		TArray<AVessel*> StaleVessels;
		for (TActorIterator<AVessel> It(World); It; ++It)
		{
			if (*It && !LoadedVessels.Contains(*It))
			{
				StaleVessels.Add(*It);
			}
		}
		for (AVessel* Stale : StaleVessels)
		{
			Stale->Destroy();
		}
	}
	else if (Save.Player.bValid)
	{
		// Schema 1: one controlled vessel, rebuilt from the VAB recipe.
		AVessel* Vessel = FindVesselByName(Save.Player.VesselName);
		if (!Vessel)
		{
			Vessel = FindSaveVessel();
		}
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
		LoadedVessels.Add(Vessel);
		ControlledVessel = Vessel;
	}

	if (!ControlledVessel && LoadedVessels.Num() > 0)
	{
		ControlledVessel = LoadedVessels[0];
	}
	if (ControlledVessel)
	{
		Origin->SetFocusActor(ControlledVessel);
		Origin->InitializeOriginAt(ControlledVessel->GetUniversePosMeters());
		Origin->SetRebaseEnabled(true);

		// Every vessel must be re-mapped through the origin chosen for the
		// controlled ship; the state setters above ran against the pre-load
		// origin and are intentionally overwritten here.
		for (AVessel* Vessel : LoadedVessels)
		{
			Vessel->SetActorLocation(
				Origin->ToWorldCm(Vessel->GetUniversePosMeters()));
		}

		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (PC->GetPawn() != ControlledVessel)
			{
				PC->Possess(ControlledVessel);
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
