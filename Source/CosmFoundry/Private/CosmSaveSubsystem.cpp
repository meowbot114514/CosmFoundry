#include "CosmSaveSubsystem.h"
#include "CosmFairing.h"
#include "CosmStructure.h"
#include "Performance/CosmLive.h"
#include "CosmWorldScale.h"

#include "CosmContentCatalog.h"
#include "CosmCareerSubsystem.h"
#include "CosmInterbodyFlight.h"
#include "CosmProjectLedger.h"
#include "CosmMonitorSubsystem.h"
#include "CosmBuildManager.h"
#include "CosmColonySubsystem.h"
#include "CosmConstructionSite.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmFlightRecorderSubsystem.h"
#include "CosmFoundryGameMode.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmSaveGame.h"
#include "CosmSessionSubsystem.h"
#include "CosmSignalSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmSurfaceFlyer.h"
#include "CosmLocalMapActor.h"
#include "CosmTerrainQuad.h"
#include "CosmFlightSurface.h"
#include "CosmSurfaceRules.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselTypes.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/EngineVersion.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "EngineUtils.h"
#include "Algo/AllOf.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <cstdio>
#endif

namespace
{
	bool ReplaceSaveFile(const FString& Destination, const FString& Temporary)
	{
		FString To = FPaths::ConvertRelativePathToFull(Destination);
		FString From = FPaths::ConvertRelativePathToFull(Temporary);
		FPaths::MakePlatformFilename(To);
		FPaths::MakePlatformFilename(From);
#if PLATFORM_WINDOWS
		return ::MoveFileExW(*From, *To, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
		return std::rename(TCHAR_TO_UTF8(*From), TCHAR_TO_UTF8(*To)) == 0;
#endif
	}

	bool CaptureParts(const UVesselDefinition* Definition, const UCosmContentCatalog& Content,
		TArray<FCosmVesselPartSave>& OutParts, TMap<FName, FString>& Packages, FString& OutError)
	{
		if (!Definition)
		{
			return true;
		}
		for (const FCosmVesselPartInstance& Instance : Definition->Parts)
		{
			if (!Instance.Part)
			{
				continue;
			}
			FCosmVesselPartSave Part;
			Part.Links = Instance.Links;
			Part.PartId = Instance.Part->PartId;
			Part.Stage = Instance.Stage;
			Part.RelTransform = Instance.RelTransform;
			Part.Fairing = Instance.Fairing;
			Part.Customization = Instance.Customization;
			if (Part.PartId.ToString().Contains(TEXT(":")))
			{
				if (!Content.ResolvePart(Part.PartId))
				{
					OutError = FString::Printf(TEXT("Unknown part '%s'"), *Part.PartId.ToString());
					return false;
				}
				Content.CollectPackagesFor(Part.PartId, Packages);
			}
			else if (Content.ResolvePart(Part.PartId) != Instance.Part
				&& !FJsonObjectConverter::UStructToJsonObjectString(*Instance.Part, Part.StockGeneratedDefinition, 0, CPF_Transient))
			{
				OutError = FString::Printf(TEXT("Could not snapshot stock part '%s'"), *Part.PartId.ToString());
				return false;
			}
			OutParts.Add(MoveTemp(Part));
		}
		return true;
	}

	void CaptureVesselSave(
		AVessel& Vessel, const UCosmOrbitSubsystem& Orbit, FCosmVesselSave& OutSave, bool bControlled)
	{
		OutSave = FCosmVesselSave();
		OutSave.VesselName = Vessel.GetName();
		OutSave.PersistentId = Vessel.GetPersistentId();
		OutSave.bControlled = bControlled;
		OutSave.UniPosM = Vessel.GetUniversePosMeters();
		OutSave.UniVelMps = Vessel.GetUniverseVelMps();
		OutSave.Rotation = Vessel.GetActorRotation();
		OutSave.bOnRails = Vessel.IsOnRails();
		OutSave.bLandedSleep = Vessel.IsLandedSleeping();
		if (const FCosmSurfaceAttachment* Anchor = Vessel.GetSurfaceAttachment())
		{
			OutSave.bHasSurfaceAttachment = true;
			OutSave.SurfaceAttachment = *Anchor;
		}
		OutSave.CurrentStage = Vessel.GetCurrentStage();
		OutSave.bHasStageFuelState = true;
		OutSave.StageFuelKg = Vessel.GetStageFuelKgArray();
		OutSave.PartStates = Vessel.GetPartStates();
		OutSave.Systems = Vessel.CaptureSystemsState();
		OutSave.DecouplerLinks = Vessel.GetDecouplerLinks();
		OutSave.StateTimeSec = Vessel.GetStateUniverseTimeSec();
		const FCosmBodyHandle Body = Vessel.GetVelocityReferenceBody();
		FCosmBodyInfo Info;
		if (Orbit.GetBodyInfo(Body, Info)
			&& Vessel.GetBodyRelativeState(Body, OutSave.BodyPositionM, OutSave.BodyVelocityMps))
		{
			OutSave.FrameBodyName = Info.Name;
		}
	}

	UPartDefinition* FindTemplatePart(const UVesselDefinition* Template, FName Id)
	{
		if (Template)
		{
			const FCosmVesselPartInstance* Match = Template->Parts.FindByPredicate([Id](const FCosmVesselPartInstance& Part)
			{
				return Part.Part && Part.Part->PartId == Id;
			});
			return Match ? Match->Part.Get() : nullptr;
		}
		return nullptr;
	}

	bool RestoreParts(const TArray<FCosmVesselPartSave>& Parts, UObject& Owner, const UCosmContentCatalog& Content,
		const UVesselDefinition* LegacyTemplate, UVesselDefinition*& OutDefinition, FString& OutError)
	{
		OutDefinition = Parts.IsEmpty() ? nullptr : NewObject<UVesselDefinition>(&Owner);
		for (const FCosmVesselPartSave& SavedPart : Parts)
		{
			if (SavedPart.Stage < 0 || SavedPart.RelTransform.ContainsNaN())
			{
				OutError = FString::Printf(TEXT("Invalid transform or stage for part '%s'"), *SavedPart.PartId.ToString());
				return false;
			}
			UPartDefinition* Part = FindTemplatePart(LegacyTemplate, SavedPart.PartId);
			const bool bEmbeddedSnapshot = !SavedPart.StockGeneratedDefinition.IsEmpty();
			if (bEmbeddedSnapshot)
			{
				Part = NewObject<UPartDefinition>(OutDefinition);
				if (SavedPart.PartId.ToString().Contains(TEXT(":"))
					|| !FJsonObjectConverter::JsonObjectStringToUStruct(SavedPart.StockGeneratedDefinition, Part, 0, 0)
					|| Part->PartId != SavedPart.PartId)
				{
					OutError = FString::Printf(TEXT("Invalid embedded stock definition '%s'"), *SavedPart.PartId.ToString());
					return false;
				}
				// Schema <= 6 snapshots only carry the flat (transient) fields, so the
				// import above deliberately does not skip transient properties. Lift
				// them into the visual/physics split before any consumer reads the part.
				Part->MigrateLegacyConfig();
				// Old snapshots embedded the fairing as a full-height one-piece shroud.
				// The legacy catalog ID is now the interface ring of the in-game kit; use
				// the current catalog definition and migrate the transform below.
				if (!SavedPart.PartId.ToString().Contains(TEXT(":"))
					&& CosmFairing::IsRing(Part) && Part->FairingRole == ECosmFairingPartRole::None)
				{
					if (UPartDefinition* ModernRing = Content.ResolvePart(SavedPart.PartId);
						ModernRing && ModernRing->FairingRole == ECosmFairingPartRole::InterfaceRing)
					{
						Part = ModernRing;
					}
				}
			}
			else if (!Part)
			{
				Part = Content.ResolvePart(SavedPart.PartId);
			}
			if (!Part)
			{
				OutError = FString::Printf(TEXT("Save requires part '%s'"), *SavedPart.PartId.ToString());
				return false;
			}
			FTransform RelTransform = SavedPart.RelTransform;
			FCosmFairingConfig Fairing = SavedPart.Fairing;
			CosmFairing::MigrateLegacyRing(Fairing, *Part, RelTransform);
			FCosmVesselPartInstance& Instance = OutDefinition->Parts.AddDefaulted_GetRef();
			Instance.Part = Part;
			Instance.Stage = SavedPart.Stage;
			Instance.RelTransform = RelTransform;
			Instance.Fairing = Fairing;
			Instance.Customization = SavedPart.Customization;
			Instance.Links = SavedPart.Links;
		}
		if (OutDefinition && !CosmStructure::ValidateLinks(*OutDefinition))
		{
			OutError = TEXT("Invalid vessel attachment graph in save");
			return false;
		}
		return true;
	}

	void ApplyVesselSaveState(AVessel& Vessel, const FCosmVesselSave& Save, const FCosmBodyInfo& Frame)
	{
		if (Frame.Handle.IsValid())
		{
			if (!Save.bOnRails || !Vessel.ForceRailsStateAround(Frame.Handle, Frame.UniPosM + Save.BodyPositionM, Save.BodyVelocityMps))
			{
				Vessel.SetBodyRelativeState(Frame.Handle, Save.BodyPositionM, Save.BodyVelocityMps);
			}
		}
		else if (Save.bOnRails)
		{
			Vessel.ForceRailsState(Save.UniPosM, Save.UniVelMps);
		}
		else
		{
			Vessel.SetUniverseState(Save.UniPosM, Save.UniVelMps);
		}
		if (Save.PersistentId.IsValid())
		{
			Vessel.RestorePersistentId(Save.PersistentId);
		}
		Vessel.CutThrottle();
		Vessel.StopRcs();
		// Reused actors must have the same defaults as a fresh spawn before checkpoints apply.
		Vessel.SetVirtualAttitude(0.0f, 0.0f, 0.0f);
		Vessel.RestoreSteeringState({});
		Vessel.SetActorRotation(Save.Rotation);
		if (Save.bHasStageFuelState)
		{
			Vessel.RestoreStageFuelState(Save.CurrentStage, Save.StageFuelKg);
		}
		Vessel.RestoreSystemsState(Save.Systems);
		Vessel.SetLandedSleep(Save.bLandedSleep);
		if (Save.bHasSurfaceAttachment)
		{
			Vessel.RestoreSurfaceAttachment(Save.SurfaceAttachment);
		}
	}
}

void UCosmSaveSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LastError.Reset();
	PendingStartupSlot.Reset();
	FString StartupSlot;
	if (FParse::Value(FCommandLine::Get(), TEXT("CosmLoadSlot="), StartupSlot) && !StartupSlot.IsEmpty())
	{
		RequestLoadOnStartup(StartupSlot);
	}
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

FDateTime UCosmSaveSubsystem::GetSlotModifiedUtc(const FString& SlotName) const
{
	return IFileManager::Get().GetTimeStamp(*SlotFilePath(SlotName));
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

bool UCosmSaveSubsystem::ImportLegacySurface(UCosmSaveGame& Save, FString& OutError)
{
	UWorld* World = GetWorld();
	const UCosmContentCatalog* Content = GetGameInstance()->GetSubsystem<UCosmContentCatalog>();
	if (!World || !Content)
	{
		OutError = TEXT("Planetary scene is not ready");
		return false;
	}
	if (!Content->ValidatePackages(Save.Header.RequiredPackages, OutError))
	{
		return false;
	}
	const FCosmSurfaceRocketState& State = Save.SurfaceRocket;
	if (Save.SurveyFlight && (!Save.SurveyFlight->IsValid() || State.bControlled))
	{
		OutError = TEXT("Invalid survey aircraft state or conflicting pilot in surface save");
		return false;
	}
	const FCosmLandingSite& Site = Save.Session.Landing;
	if (!Site.bValid || Site.PlanetName.IsEmpty() || Site.Direction.ContainsNaN()
		|| !State.PersistentId.IsValid() || State.PadLocalM.ContainsNaN() || State.PositionM.ContainsNaN()
		|| State.VelocityMps.ContainsNaN() || !State.EntryAttitude.IsNormalized() || State.Stage < 0
		|| !FMath::IsFinite(State.ThrustYawDeg) || !FMath::IsFinite(State.ThrustPitchDeg)
		|| !FMath::IsFinite(State.Throttle) || State.Throttle < 0.0 || State.Throttle > 1.0
		|| !Algo::AllOf(State.StageFuelKg, [](double Fuel) { return FMath::IsFinite(Fuel) && Fuel >= 0.0; })
		|| State.Parts.IsEmpty() || !State.Parts.ContainsByPredicate([&State](const FCosmVesselPartSave& Part)
		{
			return Part.Stage >= State.Stage;
		}))
	{
		OutError = TEXT("Invalid surface rocket or landing site in save");
		return false;
	}
	FCosmBodyHandle Handle;
	FCosmBodyInfo Frame;
	auto* Planet = ACosmLocalMapActor::ResolveSite(World, Site, Handle, Save.Session.FlightHandoff.BodyName);
	if (!Planet || !World->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Handle, Frame)
		|| Site.TileLevel < 0 || Site.TileLevel > 30)
	{
		OutError = TEXT("Invalid PQS body or legacy landing direction");
		return false;
	}
	const auto* SurfacePlanet = Planet->GetPlanetDefinition();
	if (!SurfacePlanet) { OutError = TEXT("Missing planet definition"); return false; }
	const auto* Body = &Frame;
	// Reconstruct the old tangent frame once, then use the standard fleet transaction.
	FVector Up = Site.Direction.GetSafeNormal();
	FVector East = FVector::CrossProduct(FMath::Abs(Up.Z) < 0.999 ? FVector::UpVector : FVector::RightVector, Up).GetSafeNormal();
	FVector North = FVector::CrossProduct(Up, East);
	if (Site.TileLevel > 0 && Site.TileSizeM > 0)
	{
		if (Site.TileFace < 0 || Site.TileFace >= 6 || Site.TileX < 0 || Site.TileY < 0 ||
			Site.TileX >= (1 << Site.TileLevel) || Site.TileY >= (1 << Site.TileLevel))
		{
			OutError = TEXT("Invalid legacy tile coordinates");
			return false;
		}
		CosmSurfaceTiles::QuadFrame(FCosmQuadId(Site.TileFace, Site.TileLevel, Site.TileX, Site.TileY), Up, East, North);
	}
	const FQuat Basis = FRotationMatrix::MakeFromXZ(East, Up).ToQuat();
	double BaseM = TNumericLimits<double>::Max();
	for (int32 X = -8; X <= 8; ++X)
	{
		for (int32 Y = -8; Y <= 8; ++Y)
		{
			const FVector Dir = (Up * Body->SurfaceRadiusM + (East * X + North * Y) * 3200.0).GetSafeNormal();
			BaseM = FMath::Min(BaseM, Planet->GetHeightAtDirMeters(Dir) - SurfacePlanet->SeaLevelMeters);
		}
	}
	const FVector Anchor = Up * (Body->SurfaceRadiusM + BaseM);
	FCosmVesselSave Ship;
	Ship.PersistentId = State.PersistentId;
	Ship.VesselName = TEXT("SurfaceRocket");
	Ship.FrameBodyName = Body->Name;
	Ship.bControlled = true;
	Ship.StateTimeSec = Save.Header.UniverseTimeSec;
	Ship.BodyPositionM = Anchor + Basis.RotateVector(State.PositionM);
	Ship.BodyVelocityMps = Basis.RotateVector(State.VelocityMps);
	const FQuat Steering = FRotator(State.ThrustPitchDeg, 0.0, State.ThrustYawDeg).Quaternion();
	Ship.Rotation = (Basis * State.EntryAttitude * Steering).Rotator();
	Ship.CurrentStage = State.Stage;
	Ship.StageFuelKg = State.StageFuelKg;
	Ship.bHasStageFuelState = true;
	Ship.bLandedSleep = State.bOnPad;
	Ship.Parts = State.Parts;
	Save.Vessels.Add(MoveTemp(Ship));
	if (Save.SurveyFlight)
	{
		auto& Survey = Save.SurveyFlight.GetValue();
		const FVector NewUp = Site.Direction.GetSafeNormal();
		const FVector NewEast = FVector::CrossProduct(FMath::Abs(NewUp.Z) < 0.999 ? FVector::UpVector : FVector::RightVector, NewUp).GetSafeNormal();
		const FQuat NewBasis = FRotationMatrix::MakeFromXZ(NewEast, NewUp).ToQuat();
		Survey.TilePositionM = NewBasis.UnrotateVector(Anchor + Basis.RotateVector(Survey.TilePositionM) - NewUp * Body->SurfaceRadiusM);
		Survey.TileAttitude = NewBasis.Inverse() * Basis * Survey.TileAttitude;
	}
	Save.Session.bSurfaceMode = false;
	Save.Session.FlightHandoff.Mode = ECosmHandoffMode::None;
	return ApplySave(Save, OutError);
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
		if (const ACosmPlayerController* CosmPC = Cast<ACosmPlayerController>(PC))
		{
			if (AVessel* Survey = CosmPC->GetSurveyShip()) { return Survey; }
			if (AVessel* EvaVessel = CosmPC->GetEvaVessel())
			{
				return EvaVessel;
			}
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
	const UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UGameInstance* GameInstance = GetGameInstance();
	const UCosmContentCatalog* Content = GameInstance ? GameInstance->GetSubsystem<UCosmContentCatalog>() : nullptr;
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	if (!Time || !Orbit || !Origin || !Content)
	{
		OutError = TEXT("World simulation or content catalog unavailable");
		return false;
	}

	UCosmSaveGame* Save = NewObject<UCosmSaveGame>(this);
	Save->Header.Format = TEXT("cosmfoundry.save");
	Save->Header.Schema = UCosmSaveGame::CurrentSchema;
	Save->Header.GameVersion = FApp::GetBuildVersion();
	Save->Header.EngineVersion = FEngineVersion::Current().ToString();
	Save->Header.CreatedAtUtc = FDateTime::UtcNow().ToIso8601();
	Save->Header.UniverseTimeSec = Time->GetUniverseTime();
	Save->Header.SystemId = Content->GetActiveSystemId();
	Save->Header.ScaleProfile = CosmWorldScale::GetActiveProfile().Id;
	Save->Objectives = World->GetSubsystem<UCosmMonitorSubsystem>()->Runtime.Snapshot(Save->Header.UniverseTimeSec);
	Save->Career = GameInstance->GetSubsystem<UCosmCareerSubsystem>()->GetState();
	if (const UCosmSignalSubsystem* Signal = World->GetSubsystem<UCosmSignalSubsystem>())
	{
		Save->SignalNetwork = Signal->CaptureNetworkState();
	}
	if (const auto* Lines = World->GetSubsystem<UCosmInterbodySubsystem>())
	{
		Save->Transport = Lines->GetState();
		if (!UCosmInterbodySubsystem::Validate(Save->Transport, OutError)) { return false; }
	}
	if (!UCosmCareerSubsystem::Validate(Save->Career, OutError))
	{
		return false;
	}
	if (const auto* Pilot = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
	{
		Save->BaseVesselId = Pilot->GetBaseVesselId();
		Save->BaseStage = Pilot->GetDemoStage();
		if (Save->BaseVesselId.IsValid())
		{
			Save->LaunchSiteDir = World->GetSubsystem<UCosmVabSubsystem>()->CaptureSiteDirection();
		}
	}
	Content->CollectPackagesFor(Save->Header.SystemId, Save->Header.RequiredPackages);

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
	if (ControlledVessel)
	{
		ControlledVessel = ControlledVessel->GetDockControlVessel();
	}
	Vessels.Sort([ControlledVessel](const AVessel& A, const AVessel& B)
	{
		if ((&A == ControlledVessel) != (&B == ControlledVessel))
		{
			return &A == ControlledVessel;
		}
		return A.GetName() < B.GetName();
	});
	UCosmFlightControlSubsystem* Flight = World->GetSubsystem<UCosmFlightControlSubsystem>();
	for (AVessel* Vessel : Vessels)
	{
		FCosmVesselSave VesselSave;
		CaptureVesselSave(*Vessel, *Orbit, VesselSave, Vessel == ControlledVessel);
		Save->DockingJoints.Append(Vessel->GetDockingJoints());
		if (!Flight->CaptureProgram(*Vessel, Save->FlightPrograms, OutError))
		{
			return false;
		}
		if (!CaptureParts(Vessel->GetVesselDefinition(), *Content, VesselSave.Parts, Save->Header.RequiredPackages, OutError))
		{
			return false;
		}
		Save->Vessels.Add(MoveTemp(VesselSave));
	}

	World->GetSubsystem<UCosmFlightRecorderSubsystem>()->Capture(Save->FlightLogs);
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
		S.bSurfaceMode = false;
		S.SpaceTimeSec = Session->SpaceTimeSec;
		S.StarLightColor = Session->StarLightColor;
		S.StarLightIntensity = Session->StarLightIntensity;
		S.StarTemperatureK = Session->StarTemperatureK;
		S.Landing = Session->Landing;
		const FCosmFlightHandoff& Snapshot = Session->FlightHandoff;
		S.FlightHandoff = Snapshot;
		if (!S.bSurfaceMode
			&& !CaptureParts(Session->HandoffCraft, *Content, S.HandoffCraftParts, Save->Header.RequiredPackages, OutError))
		{
			return false;
		}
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
	if (APlayerController* Pilot = World->GetFirstPlayerController())
	{
		if (const auto* Aircraft = Cast<ACosmSurfaceFlyer>(Pilot->GetPawn()))
		{
			const auto* Frame = Cast<ACosmLocalMapActor>(Aircraft->GetAttachParentActor());
			if (!Frame) { OutError = TEXT("Missing PQS survey frame"); return false; }
			Save->SurveyFlight = Aircraft->CaptureFlight(*Frame);
		}
	}

	if (const UCosmBuildManager* Build = World->GetSubsystem<UCosmBuildManager>())
	{
		for (const ACosmConstructionSite* Site : Build->GetPlacedBuildings())
		{
			if (!IsValid(Site) || !Site->BuildingDef)
			{
				continue;
			}
			FCosmBuildingSave& Building = Save->Buildings.AddDefaulted_GetRef();
			Building.PersistentId = Site->GetPersistentId();
			Building.DefinitionId = Site->BuildingDef->BuildingId;
			Building.TileId = Site->GetTileId();
			Building.PositionM = Origin->ToUniverseM(Site->GetActorLocation());
			Building.Rotation = Site->GetActorQuat();
			Building.ProgressSec = Site->GetBuildProgress();
			if (!Content->ResolveBuilding(Building.DefinitionId))
			{
				OutError = FString::Printf(TEXT("Unregistered building '%s'"), *Building.DefinitionId.ToString());
				return false;
			}
			FCosmBodyInfo Frame;
			if (Orbit->GetBodyInfo(Site->GetAnchorBody(), Frame))
			{
				Building.FrameBodyName = Frame.Name;
				Building.PositionM = Site->GetAnchorPositionM();
			}
			Content->CollectPackagesFor(Building.DefinitionId, Save->Header.RequiredPackages);
		}
	if (const UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>())
		{
			for (const TPair<FName, FCosmBodyColonyState>& Pair : Colony->GetBodyStates())
			{
				Save->ColonyBodies.Add(Pair.Value);
			}
		}
	}

	if (!Save->ValidateBaseAndCrew(OutError) || !FCosmProjectLedger::Validate(Save->ColonyBodies, Save->Career.Project.Id,
		Save->Career.Project.Pad, Save->Career.Project.Required, OutError)) { return false; }
	OutSave = Save;
	return true;
}

bool UCosmSaveSubsystem::SaveSlot(
	const FString& SlotName, FString& OutError)
{
	COSM_LIVE(Save);
	OutError.Reset();
	LastError.Reset();
	UCosmSaveGame* Save = nullptr;
	if (!BuildSave(Save, OutError))
	{
		LastError = OutError;
		return false;
	}

	const FString CleanSlot = SanitizeSlotName(SlotName);
	const FString FinalPath = SlotFilePath(CleanSlot);
	const FString TempPath = FinalPath + TEXT(".writing-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(FinalPath), true);
	TArray<uint8> Bytes;
	if (!UGameplayStatics::SaveGameToMemory(Save, Bytes) || !FFileHelper::SaveArrayToFile(Bytes, *TempPath))
	{
		IFileManager::Get().Delete(*TempPath, false, true, true);
		OutError = FString::Printf(
			TEXT("Could not write temporary data for '%s'"), *CleanSlot);
		LastError = OutError;
		return false;
	}

	if (!ReplaceSaveFile(FinalPath, TempPath))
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
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmBuildManager* Build = World ? World->GetSubsystem<UCosmBuildManager>() : nullptr;
	UGameInstance* Instance = GetGameInstance();
	UCosmSessionSubsystem* Session = Instance ? Instance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	const UCosmContentCatalog* Content = Instance ? Instance->GetSubsystem<UCosmContentCatalog>() : nullptr;
	if (!World || !Time || !Orbit || !Origin || !Build || !Content || !Session)
	{
		OutError = TEXT("World simulation or content catalog unavailable");
		return false;
	}
	if (!Content->ValidatePackages(Save.Header.RequiredPackages, OutError))
	{
		return false;
	}
	if (!Save.Header.SystemId.IsNone() && Save.Header.SystemId != Content->GetActiveSystemId())
	{
		OutError = FString::Printf(TEXT("Save requires system '%s'"), *Save.Header.SystemId.ToString());
		return false;
	}

	// Everything through preparation leaves the current world and its clock intact.
	TArray<FCosmBodyInfo> Bodies;
	Orbit->GetAllBodies(Bodies);
	TMap<FName, FCosmBodyHandle> BodyHandles;
	for (const FCosmBodyInfo& Body : Bodies)
	{
		BodyHandles.Add(Body.Name, Body.Handle);
	}
	TSet<FName> SeenBodies;
	for (const FCosmBodySave& Body : Save.Bodies)
	{
		const FOrbitalElements& Elements = Body.Elements;
		const bool bValidElements = FMath::IsFinite(Elements.SemiMajorAxisM) && Elements.SemiMajorAxisM > 0.0
			&& FMath::IsFinite(Elements.Eccentricity) && Elements.Eccentricity >= 0.0 && Elements.Eccentricity < 1.0
			&& FMath::IsFinite(Elements.InclinationDeg) && FMath::IsFinite(Elements.AscendingNodeDeg)
			&& FMath::IsFinite(Elements.ArgPeriapsisDeg) && FMath::IsFinite(Elements.MeanAnomalyAtEpoch)
			&& FMath::IsFinite(Elements.EpochTimeSec);
		if (!BodyHandles.Contains(Body.Name) || SeenBodies.Contains(Body.Name) || !bValidElements)
		{
			OutError = FString::Printf(TEXT("Unknown, duplicate or invalid body '%s' in save"), *Body.Name.ToString());
			return false;
		}
		SeenBodies.Add(Body.Name);
	}

	FCosmBodyHandle SurveyBody;
	if (Save.SurveyFlight && (!Save.SurveyFlight->IsValid() || Save.Vessels.IsEmpty()
		|| !ACosmLocalMapActor::ResolveSite(World, Save.Session.Landing, SurveyBody)))
	{
		OutError = TEXT("Invalid survey flight or unavailable PQS body");
		return false;
	}
	const FCosmSessionSave& SavedSession = Save.Session;
	FCosmFlightHandoff Handoff = SavedSession.FlightHandoff;
	if (Save.Header.Schema < 3)
	{
		Handoff.Mode = SavedSession.HandoffMode;
		Handoff.Frame = SavedSession.bHasHandoffFlightState ? ECosmHandoffFrame::BodyCentredInertial : ECosmHandoffFrame::LegacyAltitude;
		Handoff.BodyName = FName(*SavedSession.Landing.PlanetName);
		Handoff.EpochSec = SavedSession.SpaceTimeSec;
		Handoff.Direction = SavedSession.HandoffDirection;
		Handoff.AltitudeM = SavedSession.HandoffAltitudeM;
		Handoff.FuelKg = SavedSession.HandoffFuelKg;
		Handoff.bHasStageFuel = SavedSession.bHasStageFuelState;
		Handoff.StageFuelKg = SavedSession.HandoffStageFuelKg;
		Handoff.Stage = SavedSession.HandoffStage;
		Handoff.VerticalSpeedMps = SavedSession.HandoffVerticalSpeedMps;
		Handoff.BodyPositionM = SavedSession.HandoffLocalPositionM;
		Handoff.BodyVelocityMps = SavedSession.HandoffLocalVelocityMps;
		Handoff.BodyAttitude = FRotationMatrix::MakeFromXZ(SavedSession.HandoffAttitudeForward, SavedSession.HandoffAttitudeUp).ToQuat();
		Handoff.DatumAltitudeM = SavedSession.HandoffDatumAltitudeM;
	}
	UVesselDefinition* HandoffCraft = nullptr;
	if (!RestoreParts(SavedSession.HandoffCraftParts, *Session, *Content, nullptr, HandoffCraft, OutError))
	{
		return false;
	}

	TArray<AVessel*> OldVessels;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		OldVessels.Add(*It);
	}
	struct FVesselRestore
	{
		const FCosmVesselSave* Record = nullptr;
		FCosmBodyHandle Frame;
		UVesselDefinition* Definition = nullptr;
		AVessel* Actor = nullptr;
	};
	TArray<FVesselRestore> Fleet;
	TSet<FGuid> VesselIds;
	TSet<FString> LegacyNames;
	const UVesselDefinition* LegacyDemo = nullptr;
	for (const FCosmVesselSave& Saved : Save.Vessels)
	{
		if (!Saved.Systems.IsValid() || Saved.UniPosM.ContainsNaN() || Saved.UniVelMps.ContainsNaN()
			|| Saved.BodyPositionM.ContainsNaN() || Saved.BodyVelocityMps.ContainsNaN()
			|| Saved.Rotation.ContainsNaN() || Saved.CurrentStage < 0 || !FMath::IsFinite(Saved.StateTimeSec)
			|| !Algo::AllOf(Saved.StageFuelKg, [](double Fuel) { return FMath::IsFinite(Fuel) && Fuel >= 0.0; }))
		{
			OutError = FString::Printf(TEXT("Invalid flight state for '%s'"), *Saved.VesselName);
			return false;
		}
		if (Save.Header.Schema >= 3)
		{
			if (!Saved.PersistentId.IsValid() || VesselIds.Contains(Saved.PersistentId))
			{
				OutError = FString::Printf(TEXT("Missing or duplicate vessel ID for '%s'"), *Saved.VesselName);
				return false;
			}
			VesselIds.Add(Saved.PersistentId);
		}
		else
		{
			if (LegacyNames.Contains(Saved.VesselName))
			{
				OutError = FString::Printf(TEXT("Duplicate legacy vessel '%s'"), *Saved.VesselName);
				return false;
			}
			LegacyNames.Add(Saved.VesselName);
		}
		FVesselRestore& Entry = Fleet.AddDefaulted_GetRef();
		Entry.Record = &Saved;
		Entry.Frame = BodyHandles.FindRef(Saved.FrameBodyName);
		if (!Saved.FrameBodyName.IsNone() && !Entry.Frame.IsValid())
		{
			OutError = FString::Printf(TEXT("Vessel '%s' requires body '%s'"), *Saved.VesselName, *Saved.FrameBodyName.ToString());
			return false;
		}
		for (AVessel* Vessel : OldVessels)
		{
			const bool bMatches = Save.Header.Schema >= 3 ? Vessel->GetPersistentId() == Saved.PersistentId
				: Vessel->GetName() == Saved.VesselName;
			if (bMatches)
			{
				Entry.Actor = Vessel;
				break;
			}
		}
		const UVesselDefinition* LegacyParts = nullptr;
		if (Save.Header.Schema < 3 && Saved.Parts.ContainsByPredicate([Content](const FCosmVesselPartSave& Part)
		{
			return !Content->ResolvePart(Part.PartId);
		}))
		{
			if (!LegacyDemo)
			{
				LegacyDemo = CosmVesselAssembler::CreateDemoRocket(this);
			}
			LegacyParts = LegacyDemo;
			if (Save.Player.bHasVabConfig && (Saved.bControlled || Saved.VesselName == Save.Player.VesselName)
				&& Saved.Parts.ContainsByPredicate([](const FCosmVesselPartSave& Part)
				{
					return Part.PartId.ToString().StartsWith(TEXT("stage0_"));
				}))
			{
				LegacyParts = CosmVesselAssembler::CreateConfiguredRocket(this, Save.Player.VabConfig);
			}
		}
		if (!RestoreParts(Saved.Parts, *this, *Content, LegacyParts, Entry.Definition, OutError))
		{
			return false;
		}
		if (!Entry.Actor && !Entry.Definition)
		{
			OutError = FString::Printf(TEXT("Vessel '%s' has no recoverable parts"), *Saved.VesselName);
			return false;
		}
	}

	// Resolve program references before changing the clock, spending fuel or replacing any live actors.
	TMap<FGuid, const FVesselRestore*> ById;
	for (const auto& Entry : Fleet) { ById.Add(Entry.Record->PersistentId, &Entry); }
	TSet<FGuid> Coupled;
	TMap<FGuid, FGuid> HostsByGuest;
	if (!CosmDocking::ValidateTopology(Save.DockingJoints, OutError))
	{
		return false;
	}
	for (const auto& Link : Save.DockingJoints)
	{
		const auto* Host = ById.FindRef(Link.HostId);
		const auto* Guest = ById.FindRef(Link.GuestId);
		if (!Host || !Guest || Host->Frame != Guest->Frame
			|| !CosmDocking::ValidJoint(Link, Host->Definition, Host->Record->CurrentStage, Guest->Definition, Guest->Record->CurrentStage))
		{
			OutError = TEXT("Missing vessel, incompatible port or invalid pose in a docking connection");
			return false;
		}
		Coupled.Add(Link.HostId);
		Coupled.Add(Link.GuestId);
		HostsByGuest.Add(Link.GuestId, Link.HostId);
	}
	TMap<FGuid, FCosmVesselFlightState> FlightPrograms;
	for (const FCosmFlightCheckpoint& Saved : Save.FlightPrograms)
	{
		if (!VesselIds.Contains(Saved.VesselId) || FlightPrograms.Contains(Saved.VesselId))
		{
			OutError = FString::Printf(TEXT("Missing or duplicate flight program vessel %s"), *Saved.VesselId.ToString());
			return false;
		}
		if (!Saved.Resolve(BodyHandles, FlightPrograms.Add(Saved.VesselId), OutError))
		{
			return false;
		}
		const auto& Task = FlightPrograms.FindChecked(Saved.VesselId).Rendezvous;
		if (Task && Task->IsRunning())
		{
			const auto* Ship = ById.FindRef(Saved.VesselId);
			const auto* Target = ById.FindRef(Task->TargetId);
			const bool bOccupied = Task->bDock && Save.DockingJoints.ContainsByPredicate(
				[&](const FCosmDockingJoint& Joint)
				{
					return Joint.HostId == Saved.VesselId && Joint.HostPort == Task->Port;
				});
			FCosmDockingPort A, B;
			if (!Target || !Ship || Target == Ship || Target->Frame != Task->Body || Ship->Frame != Task->Body || Coupled.Contains(Task->TargetId)
				|| HostsByGuest.Contains(Saved.VesselId) || bOccupied || (Task->bDock && (!CosmDocking::ReadPort(Ship->Definition, Ship->Record->CurrentStage, Task->Port, A)
					|| !CosmDocking::ReadPort(Target->Definition, Target->Record->CurrentStage, Task->TargetPort, B) || A.Size != B.Size)))
			{
				OutError = TEXT("Unresolvable rendezvous vessel or docking port");
				return false;
			}
		}
	}

	if (!UCosmFlightRecorderSubsystem::Validate(Save.FlightLogs, VesselIds, BodyHandles, OutError))
	{
		return false;
	}

	FCosmVesselSave LegacyPlayer;
	if (Fleet.IsEmpty() && Save.Player.bValid)
	{
		const FCosmPlayerSave& Player = Save.Player;
		AVessel* Vessel = FindSaveVessel();
		if (AVessel** Named = OldVessels.FindByPredicate([&Player](const AVessel* Candidate)
		{
			return Candidate->GetName() == Player.VesselName;
		}))
		{
			Vessel = *Named;
		}
		if (!Vessel || Player.UniPosM.ContainsNaN() || Player.UniVelMps.ContainsNaN() || Player.Rotation.ContainsNaN()
			|| Player.CurrentStage < 0 || !Algo::AllOf(Player.StageFuelKg, [](double Fuel) { return FMath::IsFinite(Fuel) && Fuel >= 0.0; }))
		{
			OutError = TEXT("The legacy player vessel cannot be restored in this world");
			return false;
		}
		LegacyPlayer.VesselName = Player.VesselName;
		LegacyPlayer.bControlled = true;
		LegacyPlayer.UniPosM = Player.UniPosM;
		LegacyPlayer.UniVelMps = Player.UniVelMps;
		LegacyPlayer.Rotation = Player.Rotation;
		LegacyPlayer.bOnRails = Player.bOnRails;
		LegacyPlayer.bLandedSleep = Player.bLandedSleep;
		LegacyPlayer.CurrentStage = Player.CurrentStage;
		LegacyPlayer.bHasStageFuelState = Player.bHasStageFuelState;
		LegacyPlayer.StageFuelKg = Player.StageFuelKg;
		UVesselDefinition* Recipe = Player.bHasVabConfig
			? CosmVesselAssembler::CreateCatalogRocket(this, Player.VabConfig) : nullptr;
		Fleet.Add({&LegacyPlayer, {}, Recipe, Vessel});
	}

	struct FBuildingRestore
	{
		const FCosmBuildingSave* Record = nullptr;
		FCosmBodyHandle Frame;
		UBuildingDefinition* Definition = nullptr;
		ACosmConstructionSite* Actor = nullptr;
	};
	TArray<FBuildingRestore> BuildingStates;
	TSet<FGuid> BuildingIds;
	for (const FCosmBuildingSave& Saved : Save.Buildings)
	{
		UBuildingDefinition* Definition = Content->ResolveBuilding(Saved.DefinitionId);
		const FCosmBodyHandle Frame = BodyHandles.FindRef(Saved.FrameBodyName);
		if (!Definition || (!Saved.FrameBodyName.IsNone() && !Frame.IsValid())
			|| !Saved.PersistentId.IsValid() || BuildingIds.Contains(Saved.PersistentId)
			|| Saved.PositionM.ContainsNaN() || !Saved.Rotation.IsNormalized()
			|| !FMath::IsFinite(Saved.ProgressSec) || Saved.ProgressSec < 0.0)
		{
			OutError = FString::Printf(TEXT("Unknown definition or invalid building state '%s'"), *Saved.DefinitionId.ToString());
			return false;
		}
		BuildingIds.Add(Saved.PersistentId);
		BuildingStates.Add({&Saved, Frame, Definition, nullptr});
	}

	TArray<AActor*> Spawned;
	const auto RejectStagedActors = [&Spawned]()
	{
		for (AActor* Actor : Spawned)
		{
			Actor->Destroy();
		}
	};
	for (FVesselRestore& Entry : Fleet)
	{
		if (Entry.Actor)
		{
			continue;
		}
		Entry.Actor = World->SpawnActorDeferred<AVessel>(AVessel::StaticClass(), FTransform::Identity,
			nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Entry.Actor)
		{
			RejectStagedActors();
			OutError = FString::Printf(TEXT("Could not spawn saved vessel '%s'"), *Entry.Record->VesselName);
			return false;
		}
		Entry.Actor->SetVesselDefinition(Entry.Definition);
		Entry.Definition = nullptr;
		Entry.Actor->SetActorHiddenInGame(true);
		Entry.Actor->FinishSpawning(FTransform::Identity);
		Entry.Actor->SetActorTickEnabled(false);
		Spawned.Add(Entry.Actor);
	}
	TSet<FGuid> IndustrialSites;
	for (const auto& Body : Save.ColonyBodies)
	{
		for (const auto& Pair : Body.Tiles)
		{
			if (Body.Colonies.ContainsByPredicate([&Pair](const auto& Settlement)
				{ return Settlement.bIndustrialEconomy && Settlement.ColonyId == Pair.Value.ColonyId; }))
			{
				IndustrialSites.Append(Pair.Value.Buildings);
			}
		}
	}
	for (FBuildingRestore& Entry : BuildingStates)
	{
		Entry.Actor = World->SpawnActor<ACosmConstructionSite>();
		if (!Entry.Actor)
		{
			RejectStagedActors();
			OutError = FString::Printf(TEXT("Could not spawn saved building '%s'"), *Entry.Record->DefinitionId.ToString());
			return false;
		}
		Entry.Actor->SetActorHiddenInGame(true);
		if (IndustrialSites.Contains(Entry.Record->PersistentId))
		{
			Entry.Definition = DuplicateObject<UBuildingDefinition>(Entry.Definition, Entry.Actor);
			double Duration = 0.;
			Entry.Definition->BuildCost = UCosmColonySubsystem::IndustryCost(*Entry.Definition, 0, Duration);
			Entry.Definition->BuildTimeSec = Duration;
		}
		Entry.Actor->InitFromDefinition(Entry.Definition, false);
		Entry.Actor->SetActorEnableCollision(false);
		Spawned.Add(Entry.Actor);
	}

	// Commit only after every entity and reference is ready.
	APlayerController* PlayerController = World->GetFirstPlayerController();
	if (ACosmPlayerController* Controller = Cast<ACosmPlayerController>(PlayerController))
	{
		Controller->PrepareForWorldRestore();
	}
	Time->SetUniverseTime(Save.Header.UniverseTimeSec);
	for (const FCosmBodySave& Body : Save.Bodies)
	{
		Orbit->SetBodyElementsByName(Body.Name, Body.Elements);
	}
	Orbit->UpdatePositionsNow();

	Session->bSurfaceMode = SavedSession.bSurfaceMode;
	Session->SpaceTimeSec = SavedSession.SpaceTimeSec;
	Session->StarLightColor = SavedSession.StarLightColor;
	Session->StarLightIntensity = SavedSession.StarLightIntensity;
	Session->StarTemperatureK = SavedSession.StarTemperatureK;
	Session->Landing = SavedSession.Landing;
	Session->FlightHandoff = MoveTemp(Handoff);
	Session->HandoffCraft = HandoffCraft;
	Session->bHasVabConfig = Save.Player.bHasVabConfig;
	if (Save.Player.bHasVabConfig)
	{
		Session->VabConfig = Save.Player.VabConfig;
	}

	AVessel* Controlled = nullptr;
	TMap<FGuid, AVessel*> RestoredVessels;
	UCosmFlightControlSubsystem* Flight = World->GetSubsystem<UCosmFlightControlSubsystem>();
	if (auto* Pilot = Cast<ACosmPlayerController>(PlayerController); Pilot && Pilot->IsSurveying()) { Pilot->CosmRocket(); }
	Flight->ResetProgramsForLoad();
	for (AVessel* Old : OldVessels) { Old->UndockAll(); }
	for (const FVesselRestore& Entry : Fleet)
	{
		if (Entry.Definition)
		{
			Entry.Actor->ApplyCraftDefinition(Entry.Definition);
		}
		FCosmBodyInfo Frame;
		Orbit->GetBodyInfo(Entry.Frame, Frame);
		ApplyVesselSaveState(*Entry.Actor, *Entry.Record, Frame);
		// Guests must have their final inertia before hosts rebuild the joint.
		CosmInterbodyFlight::RestorePayload(*Entry.Actor, Save.Career.FlightCrew.FindRef(Entry.Actor->GetPersistentId()), &Save.Transport);
		if (Save.SurfaceRocket.PersistentId.IsValid() && Save.SurfaceRocket.PersistentId == Entry.Record->PersistentId)
		{
			Entry.Actor->SetPilotThrottle(Save.SurfaceRocket.Throttle);
			if (Save.SurfaceRocket.bOnPad)
			{
				FCosmSurfaceSample Sample;
				if (ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Entry.Frame);
					Planet && CosmFlightSurface::SampleContact(*Planet, Entry.Frame, Entry.Record->StateTimeSec, Entry.Record->BodyPositionM, Sample))
				{
					const double Radius = Frame.SurfaceRadiusM + Sample.GetSurfaceHeightM();
					const double Offset = Entry.Actor->GetGroundContactClearanceM();
					Entry.Actor->SetBodyRelativeState(Entry.Frame, Entry.Record->BodyPositionM.GetSafeNormal() * (Radius + Offset), FVector::ZeroVector);
					Entry.Actor->SetGroundContact(Entry.Frame, Radius, Offset);
					Entry.Actor->SetLandedSleep(true);
				}
			}
		}
		RestoredVessels.Add(Entry.Actor->GetPersistentId(), Entry.Actor);
		Entry.Actor->SetActorHiddenInGame(false);
		Entry.Actor->SetActorTickEnabled(true);
		if (Entry.Record->bControlled || (Save.Header.Schema < 3 && Entry.Record->VesselName == Save.Player.VesselName))
		{
			Controlled = Entry.Actor;
		}
	}
	if (!Controlled && !Fleet.IsEmpty())
	{
		Controlled = Fleet[0].Actor;
	}
	if (Controlled)
	{
		// Older files can name a passive guest as the player vessel.
		if (const FGuid* HostId = HostsByGuest.Find(Controlled->GetPersistentId()))
		{
			Controlled = RestoredVessels.FindChecked(*HostId);
		}
		Origin->SetFocusActor(Controlled);
		Origin->InitializeOriginAt(Controlled->GetUniversePosMeters());
		Origin->SetRebaseEnabled(true);
		for (const FVesselRestore& Entry : Fleet)
		{
			Entry.Actor->SetActorLocation(Origin->ToWorldCm(Entry.Actor->GetUniversePosMeters()));
		}
		if (PlayerController && PlayerController->GetPawn() != Controlled)
		{
			PlayerController->Possess(Controlled);
			// Possession may leave rails. A restored warp-to-ignition must continue
			// on its saved conic until the executor enters manual flight itself.
			if (!Controlled->IsOnRails() && FlightPrograms.Contains(Controlled->GetPersistentId()))
			{
				for (const FVesselRestore& Entry : Fleet)
				{
					if (Entry.Actor == Controlled && Entry.Record->bOnRails)
					{
						FCosmBodyInfo Frame;
						Orbit->GetBodyInfo(Entry.Frame, Frame);
						Controlled->ForceRailsStateAround(Entry.Frame, Frame.UniPosM + Entry.Record->BodyPositionM, Entry.Record->BodyVelocityMps);
						break;
					}
				}
			}
		}
	}
	// Possession initializes the pilot's controls. Restore the saved commands afterwards.
	for (const auto& Link : Save.DockingJoints)
	{
		RestoredVessels.FindChecked(Link.HostId)->RestoreDockingJoint(*RestoredVessels.FindChecked(Link.GuestId), Link);
	}
	for (const FCosmFlightCheckpoint& Saved : Save.FlightPrograms)
	{
		AVessel* Vessel = RestoredVessels.FindChecked(Saved.VesselId);
		auto& Program = FlightPrograms.FindChecked(Saved.VesselId);
		if (Program.Rendezvous) { Program.Rendezvous->Target = RestoredVessels.FindRef(Program.Rendezvous->TargetId); }
		Flight->RestoreProgram(*Vessel, MoveTemp(Program), Saved.Steering, Saved.JointDamage, Saved.JointDamageEnvelope);
	}
	Flight->SetWarpVessel(Controlled);
	Flight->RefreshWarpCap();
	World->GetSubsystem<UCosmFlightRecorderSubsystem>()->Restore(Save.FlightLogs, RestoredVessels);
	if (!Save.Vessels.IsEmpty())
	{
		for (AVessel* Old : OldVessels)
		{
			if (!Fleet.ContainsByPredicate([Old](const FVesselRestore& Entry) { return Entry.Actor == Old; }))
			{
				Old->Destroy();
			}
		}
	}
	if (Save.Header.Schema >= 3)
	{
		TArray<TObjectPtr<ACosmConstructionSite>> LoadedBuildings;
		for (const FBuildingRestore& Entry : BuildingStates)
		{
			FVector BodyCentre = FVector::ZeroVector;
			Orbit->GetBodyPosition(Entry.Frame, BodyCentre);
			Entry.Actor->SetActorLocationAndRotation(
				Origin->ToWorldCm(BodyCentre + Entry.Record->PositionM), Entry.Record->Rotation);
			Entry.Actor->SetSurfaceAnchor(Entry.Frame, Entry.Record->PositionM);
			Entry.Actor->RestoreProgress(Entry.Record->PersistentId, Entry.Record->ProgressSec);
			Entry.Actor->SetActorHiddenInGame(false);
			Entry.Actor->SetActorEnableCollision(true);
			LoadedBuildings.Add(Entry.Actor);
		}
		Build->ReplaceBuildings(MoveTemp(LoadedBuildings));
	}

	if (UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>())
	{
		if (Save.Header.Schema >= 5)
		{
			Colony->RestoreBodyStates(Save.ColonyBodies);
		}

		for (FBuildingRestore& Entry : BuildingStates)
		{
			ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Entry.Frame);
			if (!Planet || !Entry.Actor || !Entry.Definition)
			{
				continue;
			}

			FCosmTileId TileId = Entry.Record->TileId;
			if (!TileId.IsValid())
			{
				// Schema 4 and older: derive the district from the body-relative
				// anchor and adopt the building into a fresh colony.
				Colony->GetTileIdAtDir(Planet, Entry.Record->PositionM, TileId);
				if (!TileId.IsValid())
				{
					continue;
				}
				if (!Colony->GetTileState(Planet, TileId.CellIndex))
				{
					FName LegacyColonyId;
					FString LegacyError;
					Colony->FoundColony(
						Planet, TileId.CellIndex, Entry.Record->PersistentId,
						LegacyColonyId, LegacyError, /*bUsesWorkforce=*/false);
				}
				FName LegacyColonyId;
				FString LegacyError;
				Colony->PlaceBuilding(
					Planet, TileId.CellIndex, Entry.Record->PersistentId,
					*Entry.Definition, LegacyColonyId, LegacyError);
			}

			FCosmTileAttributes Attributes;
			if (Colony->GetTileAttributes(Planet, TileId.CellIndex, Attributes))
			{
				Entry.Actor->SetTile(TileId, Attributes);
			}
			Colony->RegisterBuilding(*Entry.Actor, Colony->GetBodyName(Planet));
		}
	}
	// Route validation requires the restored districts and reserved berths.
	if (!World->GetSubsystem<UCosmInterbodySubsystem>()->Restore(Save.Transport, OutError)) { return false; }
	GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->Restore(Save.Career);
	// Career restore rebuilds Home_Base; the saved network snapshot is
	// authoritative when present and replaces it (including sandbox radar
	// stations that are not re-registered by any other restore path).
	if (UCosmSignalSubsystem* Signal = World->GetSubsystem<UCosmSignalSubsystem>())
	{
		if (Save.SignalNetwork.bValid)
		{
			Signal->RestoreNetworkState(Save.SignalNetwork);
		}
		else
		{
			Signal->Recalculate();
		}
	}
	if (auto* Pilot = Cast<ACosmPlayerController>(PlayerController))
	{
		Pilot->RestoreBaseView(RestoredVessels.FindRef(Save.BaseVesselId), Save.BaseStage);
	}
	Orbit->UpdatePositionsNow();
	World->GetSubsystem<UCosmVabSubsystem>()->RestoreSiteDirection(Save.LaunchSiteDir);
	if (Save.SurveyFlight && Controlled)
	{
		if (auto* Pilot = Cast<ACosmPlayerController>(PlayerController))
		{
			Pilot->BeginSurvey(*Controlled, Save.Session.Landing, &Save.SurveyFlight.GetValue());
		}
	}
	World->GetSubsystem<UCosmMonitorSubsystem>()->RestoreObjectives(Save.Objectives,Save.Header.UniverseTimeSec);
	return true;
}

bool UCosmSaveSubsystem::LoadSlot(
	const FString& SlotName, FString& OutError)
{
	COSM_LIVE(Load);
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
	if (!UCosmSaveGame::ValidateHeader(Save->Header, OutError)
		|| !UCosmCareerSubsystem::Validate(Save->Career, OutError)
		|| !UCosmInterbodySubsystem::Validate(Save->Transport, OutError)
		|| !FCosmProjectLedger::Validate(Save->ColonyBodies, Save->Career.Project.Id, Save->Career.Project.Pad,
			Save->Career.Project.Required, OutError)
		|| !Save->ValidateBaseAndCrew(OutError))
	{
		LastError = OutError;
		return false;
	}
	// Refuse a save from another world-scale profile: its body distances, SOI
	// and transfer windows do not match this world.
	const FString SavedProfile = Save->Header.ScaleProfile.IsEmpty()
		? CosmWorldScale::GetProfileA().Id : Save->Header.ScaleProfile;
	const FCosmWorldScaleProfile& ActiveProfile = CosmWorldScale::GetActiveProfile();
	if (!SavedProfile.Equals(ActiveProfile.Id, ESearchCase::IgnoreCase))
	{
		OutError = FString::Printf(
			TEXT("Save '%s' was authored with world scale '%s' but this build runs '%s'"),
			*CleanSlot, *SavedProfile, *ActiveProfile.Id);
		LastError = OutError;
		return false;
	}
	const bool bRestoreSurface = Save->Header.Schema >= 4 && Save->Session.bSurfaceMode;
	if (!(bRestoreSurface ? ImportLegacySurface(*Save, OutError) : ApplySave(*Save, OutError)))
	{
		LastError = OutError;
		return false;
	}
	return true;
}
