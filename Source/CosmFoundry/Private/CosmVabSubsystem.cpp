#include "CosmVabSubsystem.h"
#include "Misc/ScopeExit.h"
#include "CosmLaunchFootprint.h"
#include "CosmCareerSubsystem.h"
#include "CosmProjectLedger.h"

#include "CosmPlanetSceneSubsystem.h"
#include "CosmContentCatalog.h"

#include "CosmArchTrace.h"
#include "CosmColonySubsystem.h"

#include "CosmVabHangar.h"
#include "CosmVabPawn.h"
#include "CosmVabScreen.h"
#include "CosmVabCatalogView.h"
#include "Misc/CoreDelegates.h"
#include "CosmAeroLab.h"
#include "CosmVabGraph.h"
#include "CosmFairing.h"
#include "CosmStructure.h"
#include "HAL/IConsoleManager.h"
#include "CosmPlayerController.h"

#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmSun.h"
#include "CosmSessionSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselVisuals.h"
#include "CosmPlanetActor.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "SceneView.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/GameplayStatics.h"
#include "SceneTypes.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Widgets/SWidget.h"
#include "Widgets/SViewport.h"

namespace
{
	constexpr double VabG0 = 9.80665;
	constexpr double VabFitDistanceCm = 600.0;
	constexpr double VabGizmoAxisPickRadiusPx = 8.0;
	constexpr double VabGizmoRingPickRadiusPx = 6.0;
	constexpr double VabGizmoCenterDeadZonePx = 9.0;
	constexpr double VabGizmoStartFraction = 0.22;
	constexpr double VabSnapPixels = 90.0;

	double VabChildAttachRadiusCm(const UPartDefinition& Child)
	{
		const FCosmPartPhysicsSpec& S = Child.Physics;
		if (S.IsFrustum())
		{
			return 25.0 * (S.SizeM.X + S.TopDiameterM);
		}
		return FMath::Max(S.SizeM.X, S.SizeM.Y) * 50.0;
	}

	/** Half-width of a radial child measured tangentially around the parent axis. */
	double VabChildRadialHalfWidthCm(const UPartDefinition& Child)
	{
		const FCosmPartPhysicsSpec& S = Child.Physics;
		if (S.IsFrustum())
		{
			return 25.0 * (S.SizeM.X + S.TopDiameterM);
		}
		if (S.AeroShape == ECosmPartShape::Wing)
		{
			// Wings orient local Y along the radial direction; only the thin X
			// thickness occupies angular width around the parent.
			return FMath::Max(S.SizeM.X * 50.0, 1.5);
		}
		return FMath::Max(S.SizeM.X, S.SizeM.Y) * 50.0;
	}

	double VabPartRadialHalfWidthCm(const FCosmVabPart& Part)
	{
		return Part.Part ? VabChildRadialHalfWidthCm(*Part.Part) : 0.0;
	}

	UStaticMesh* LoadVabShape(ECosmPartShape Shape)
	{
		const TCHAR* Path = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
		switch (Shape)
		{
		case ECosmPartShape::Cone:
			Path = TEXT("/Engine/BasicShapes/Cone.Cone");
			break;
		case ECosmPartShape::Cube:
		case ECosmPartShape::Wing:
			Path = TEXT("/Engine/BasicShapes/Cube.Cube");
			break;
		case ECosmPartShape::Sphere:
			Path = TEXT("/Engine/BasicShapes/Sphere.Sphere");
			break;
		case ECosmPartShape::Cylinder:
		default:
			break;
		}
		return LoadObject<UStaticMesh>(nullptr, Path);
	}

	FString CategoryName(EPartCategory Category)
	{
		switch (Category)
		{
		case EPartCategory::Engine: return TEXT("Engine");
		case EPartCategory::FuelTank: return TEXT("Fuel tank");
		case EPartCategory::Command: return TEXT("Command");
		case EPartCategory::Utility: return TEXT("Utility");
		case EPartCategory::Science: return TEXT("Science");
		case EPartCategory::Wing: return TEXT("Aerodynamic");
		case EPartCategory::Structure:
		default: return TEXT("Structure");
		}
	}

	FString SanitizeCraftName(const FString& In)
	{
		FString Out;
		for (TCHAR Ch : In)
		{
			if (FChar::IsAlnum(Ch) || Ch == TEXT('_') || Ch == TEXT('-'))
			{
				Out.AppendChar(Ch);
			}
			else if (Ch == TEXT(' '))
			{
				Out.AppendChar(TEXT('_'));
			}
		}
		return Out.IsEmpty() ? TEXT("PlayerCraft") : Out;
	}

	const FCosmVabSite GVabSites[] = {
		{ TEXT("JIUQUAN"), TEXT("Jiuquan"), 41.1180, 100.3160 },
		{ TEXT("XICHANG"), TEXT("Xichang"), 28.2000, 102.0000 },
		{ TEXT("TAIYUAN"), TEXT("Taiyuan"), 38.8492, 111.6080 },
		{ TEXT("WENCHANG"), TEXT("Wenchang"), 19.3166667, 109.8000 },
		{ TEXT("EQUATOR"), TEXT("Equator"), 0.0000, 0.0000 }
	};
	constexpr int32 NumVabSites = UE_ARRAY_COUNT(GVabSites);

	FVector LatLonToLocalDir(double LatDeg, double LonDeg)
	{
		const double Lat = FMath::DegreesToRadians(LatDeg);
		const double Lon = FMath::DegreesToRadians(LonDeg);
		return FVector(
			FMath::Cos(Lat) * FMath::Cos(Lon),
			FMath::Cos(Lat) * FMath::Sin(Lon),
			FMath::Sin(Lat));
	}

	void LocalDirToLatLon(const FVector& Dir, double& OutLatDeg, double& OutLonDeg)
	{
		const FVector N = Dir.GetSafeNormal();
		OutLatDeg = FMath::RadiansToDegrees(
			FMath::Asin(FMath::Clamp(N.Z, -1.0, 1.0)));
		OutLonDeg = FMath::RadiansToDegrees(FMath::Atan2(N.Y, N.X));
	}

	bool ResolveLaunchPadDistrict(
		UCosmColonySubsystem* Colony, FCosmBodyHandle Body, const FVector& PadRelM,
		ACosmPlanetActor*& OutPlanet, FCosmTileId& OutTileId, FString& OutError)
	{
		if (!Colony)
		{
			OutError = TEXT("Launch Parts: colony subsystem unavailable.");
			return false;
		}

		OutPlanet = Colony->FindPlanet(Body);
		if (!OutPlanet || !Colony->GetTileIdAtDir(OutPlanet, PadRelM, OutTileId))
		{
			OutError = TEXT("Launch Parts: could not resolve the launch pad district.");
			return false;
		}

		const FCosmTileState* Tile = Colony->GetTileState(OutPlanet, OutTileId.CellIndex);
		if (!Tile || Tile->ColonyId.IsNone())
		{
			OutError = TEXT("Launch Parts: the launch pad district must be claimed.");
			return false;
		}
		return true;
	}
}

TStatId UCosmVabSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmVabSubsystem, STATGROUP_Tickables);
}

bool UCosmVabSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game
		|| WorldType == EWorldType::PIE
		|| WorldType == EWorldType::GamePreview;
}

void UCosmVabSubsystem::Deinitialize()
{
	FCoreDelegates::GetMemoryTrimDelegate().Remove(CatalogTrimHandle);
	RemoveUI();
	CachedCatalogView.Reset();
	DestroyGhostPreview();
	ClearVabBodyFramePin();
	if (VabPawn)
	{
		VabPawn->Destroy();
		VabPawn = nullptr;
	}
	if (Hangar)
	{
		Hangar->Destroy();
		Hangar = nullptr;
	}
	Super::Deinitialize();
}

void UCosmVabSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (!bInVab)
	{
		// A persistent base hangar keeps its lights on outside the VAB too,
		// but never let a distant base override the current planet's sun.
		if (Hangar)
		{
			bool bNearBase = true;
			if (PC)
			{
				if (const APawn* Pawn = PC->GetPawn())
				{
					bNearBase = FVector::Dist(
						Pawn->GetActorLocation(), Hangar->GetActorLocation())
						< 2000000.0;
				}
			}
			if (bNearBase)
			{
				if (const UWorld* World = GetWorld())
				{
					const double Now = World->GetTimeSeconds();
					if (Now - LastStarLightingTime > 0.2)
					{
						LastStarLightingTime = Now;
						UpdateStarLighting();
					}
				}
			}
		}
		return;
	}

	if (const UWorld* World = GetWorld())
	{
		const double Now = World->GetTimeSeconds();
		if (Now - LastStarLightingTime > 0.2)
		{
			LastStarLightingTime = Now;
			UpdateStarLighting();
		}
	}

	if (IsAeroLabOpen()) { return; }
	if (bFairingDrawActive)
	{
		UpdateFairingDrawing(DeltaTime);
		DrawVabDebug();
		return;
	}
	if (Interaction == ECosmVabInteraction::GizmoDrag)
	{
		UpdateGizmoDrag();
	}
	else
	{
		UpdateInteraction();
	}
	if (Interaction == ECosmVabInteraction::Idle && !bGizmoDragging)
	{
		UpdateHover();
	}
	DrawVabDebug();

	if (bLaunching)
	{
		LaunchTimer += DeltaTime;
		const float Alpha = FMath::Clamp(LaunchTimer / 2.0f, 0.0f, 1.0f);
		if (Hangar)
		{
			Hangar->SetDoorOpen(Alpha);
			Hangar->SetPlatformLowered(Alpha);
		}
		if (LaunchTimer >= 4.0f)
		{
			FinishLaunch();
		}
	}
}

void UCosmVabSubsystem::ClearVabBodyFramePin()
{
	if (!bVabBodyFramePinned)
	{
		return;
	}
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ACosmPlanetActor> It(World); It; ++It)
		{
			if (It->IsVisualRotationFrozen())
			{
				It->SetVisualRotationFrozen(false);
			}
		}
		// Resume co-rotating frame drag; SetFrameRotationEnabled re-captures the
		// origin offsets against the planet's real current rotation, so the
		// origin does not jump even after a long frozen-rotation session.
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			Origin->SetFrameRotationEnabled(true);
		}
	}
	bVabBodyFramePinned = false;
	VabPinBody = FCosmBodyHandle();
	VabSiteBodyFixedM = FVector::ZeroVector;
	VabSiteBodyFixedRot = FQuat::Identity;
}

bool UCosmVabSubsystem::ResolveVabPadAtEpoch(
	FCosmBodyInfo& OutInfo, FVector& OutPadRelM,
	FVector& OutPadUp, FVector& OutPadForward) const
{
	if (!bVabBodyFramePinned)
	{
		return false;
	}
	const UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	const UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	const ACosmPlanetActor* Planet = Cast<ACosmPlanetActor>(HomePlanetActor.Get());
	const UPlanetDefinition* Def = Planet ? Planet->GetPlanetDefinition() : nullptr;
	if (!Orbit || !Def || !Time || !VabPinBody.IsValid())
	{
		return false;
	}
	const double NowSec = Time->GetUniverseTime();
	if (!Orbit->GetBodyInfoAtTime(VabPinBody, NowSec, OutInfo))
	{
		return false;
	}
	const FQuat BodyNow = ACosmPlanetActor::RotationAt(*Def, NowSec);
	// Hangar-local pad centre: 280 m forward of the shed root, 1 m above the
	// root ground point (see ACosmVabHangar::GetLaunchPadWorld).
	const FVector PadLocalM(280.0, 0.0, 1.0);
	const FVector PadBodyFixedM = VabSiteBodyFixedM
		+ VabSiteBodyFixedRot.RotateVector(PadLocalM);
	OutPadRelM = BodyNow.RotateVector(PadBodyFixedM);
	OutPadUp = BodyNow.RotateVector(
		VabSiteBodyFixedRot.RotateVector(FVector::UpVector)).GetSafeNormal();
	OutPadForward = BodyNow.RotateVector(
		VabSiteBodyFixedRot.RotateVector(FVector::ForwardVector)).GetSafeNormal();
	return true;
}

bool UCosmVabSubsystem::EnterVab(ACosmPlayerController* InPC)
{
	COSM_ARCH_SCOPE_CAT(TEXT("EnterVab"), TEXT("VAB"));
	if (bInVab)
	{
		return true;
	}
	CloseFairingDesigner();
	UWorld* World = GetWorld();
	AVessel* Vessel = InPC ? Cast<AVessel>(InPC->GetPawn()) : nullptr;
	if (!World || !InPC || !Vessel)
	{
		if (InPC)
		{
			InPC->ClientMessage(TEXT("Board a vessel first (V)"));
		}
		return false;
	}

	PC = InPC;
	SourceVessel = Vessel;
	if (const auto* Career = InPC->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
		Career && Career->IsEnabled())
	{
		LocalDirToLatLon(Career->GetState().HangarDir, CustomSiteLatDeg, CustomSiteLonDeg);
		bUseCustomSite = true;
		SelectedSite = NumVabSites;
		bEnforceColonyLaunchParts = Career->RequiresParts();
	}
	LoadCatalog();
	ClearSiteHangars();
	BuildDefaultCraft();

	FVector Up = FVector::UpVector;
	FVector HangarWorld = Vessel->GetActorLocation();
	FRotator HangarRot = Vessel->GetActorRotation();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();

	ClearVabBodyFramePin();
	{
		LocateHomeBody();

		// Anchor the floating origin at the pad before spawning the bay. This
		// keeps the hangar and preview at local coordinates near zero. Use an
		// engine world-origin shift instead of only re-basing the universe
		// mapping so every existing actor/PQS chunk/light moves together even
		// when the player arrives from a far-away flight.
		UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
		ACosmPlanetActor* HomePlanet = Cast<ACosmPlanetActor>(HomePlanetActor.Get());
		if (Origin)
		{
			Origin->SetRebaseEnabled(false);
			// Keep the SOI frame drag enabled: it moves the universe origin
			// with the planet, so its centre stays fixed in UE world space.
			Origin->SetFrameDragEnabled(true);
		}
		const bool bHaveSite = ComputeSiteTransform(SelectedSite, HangarWorld, HangarRot, Up);
		if (!bHaveSite)
		{
			// Fallback: keep the VAB near the vessel if the planet list is
			// not ready yet.
			HangarWorld = Vessel->GetActorLocation();
			Up = Vessel->GetActorUpVector();
			HangarRot = FRotationMatrix::MakeFromZ(Up).Rotator();
		}
		if (Origin)
		{
			const FVector SiteUniM = Origin->ToUniverseM(HangarWorld);
			const double EpochSec = Time
				? Time->GetUniverseTime() : Vessel->GetStateUniverseTimeSec();
			FCosmBodyInfo SiteInfo;
			const UPlanetDefinition* PlanetDef = HomePlanet
				? HomePlanet->GetPlanetDefinition() : nullptr;
			if (bHaveSite && Orbit && HomePlanet && PlanetDef
				&& Orbit->GetBodyInfoAtTime(HomeBodyHandle, EpochSec, SiteInfo))
			{
				const FQuat BodyAtEntry = HomePlanet->GetActorQuat();
				VabPinBody = HomeBodyHandle;
				VabSiteBodyFixedM = BodyAtEntry.UnrotateVector(SiteUniM - SiteInfo.UniPosM);
				VabSiteBodyFixedRot = (BodyAtEntry.Inverse() * HangarRot.Quaternion()).GetNormalized();
				bVabBodyFramePinned = true;
				// Let the terrain under the shed stay still while the editor is
				// open. The real body rotation is restored on launch/exit.
				// Frame drag keeps following the planet's translation, but must not
				// co-rotate with the real spin while the visual planet is frozen.
				Origin->SetFrameRotationEnabled(false);
				HomePlanet->SetVisualRotationFrozen(true, BodyAtEntry);
				if (!Origin->RebaseWorldToUniverseOrigin(SiteUniM))
				{
					// Fallback for worlds that cannot rebase (e.g. a pending
					// visibility request): keep the mapping coherent for newly
					// spawned actors and let the periodic ephemeris sync move
					// the scene.
					Origin->InitializeOriginAt(SiteUniM);
				}
			}
			else
			{
				Origin->InitializeOriginAt(SiteUniM);
			}
			HangarWorld = Origin->ToWorldCm(SiteUniM);
		}
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride =
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	Hangar = World->SpawnActor<ACosmVabHangar>(
		ACosmVabHangar::StaticClass(), HangarWorld,
		HangarRot, Params);
	if (!Hangar)
	{
		ClearVabBodyFramePin();
		return false;
	}
	Hangar->BuildHangar();

	VabPawn = World->SpawnActor<ACosmVabPawn>(
		ACosmVabPawn::StaticClass(), Hangar->GetActorLocation(),
		HangarRot, Params);
	if (!VabPawn)
	{
		Hangar->Destroy();
		Hangar = nullptr;
		ClearVabBodyFramePin();
		return false;
	}
	VabPawn->SetBaseRotation(HangarRot);
	VabPawn->SetInteriorBounds(Hangar->GetActorLocation(), 6000.0f, 8000.0f);
	VabPawn->SetHangarYaw(135.0f);
	VabPawn->FocusOn(
		Hangar->GetCraftWorldLocation() + Up * 1300.0, 3500.0f);


	Vessel->SetActorHiddenInGame(true);
	// Keep the source ticking while hidden so a landed/orbiting vessel keeps
	// following its body frame across a long VAB session. Background-vessel
	// work (camera, flex, shake) is already skipped in AVessel::Tick.
	Vessel->SetActorTickEnabled(true);
	Vessel->SetActorEnableCollision(false);

	bInVab = true;
	if (PC)
	{
		PC->SetVabMode(true);
		PC->Possess(VabPawn);
	}
	if (Origin)
	{
		// Keep the PQS/LOD focus on the static hangar, not the orbiting VAB
		// camera. Moving the camera must not rebuild terrain chunks.
		Origin->SetFocusActor(Hangar);
	}

	RefreshCraft();
	CreateUI();
	UE_LOG(LogTemp, Display,
		TEXT("CosmVab: site=%s hangar=%s rot=%s up=%s pawn=%s"),
		*GetSelectedSiteText(), *HangarWorld.ToCompactString(),
		*HangarRot.ToString(), *Up.ToCompactString(),
		*VabPawn->GetActorLocation().ToCompactString());
	Notify(TEXT("VAB ready. Pick a catalog part, then click a node on the craft."));
	return true;
}

void UCosmVabSubsystem::ExitVab(bool bApplyCraft)
{
	COSM_ARCH_SCOPE_CAT(TEXT("ExitVab"), TEXT("VAB"));
	if (!bInVab)
	{
		return;
	}
	if (Interaction != ECosmVabInteraction::Idle) { CancelActiveEdit(); }
	if (bApplyCraft)
	{
		ApplyCraftToVessel();
	}

	RemoveUI();
	bInVab = false;
	bLaunching = false;
	LaunchTimer = 0.0f;
	DestroyGhostPreview();
	DragPart = nullptr;
	Interaction = ECosmVabInteraction::Idle;
	InteractionHint.Reset();

	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	const bool bKeepHangar = bKeepHangarOnLaunch && Hangar && Origin;
	const FCosmBodyHandle PinBody = VabPinBody;
	const FVector PinSiteFixedM = VabSiteBodyFixedM;
	const FQuat PinSiteFixedRot = VabSiteBodyFixedRot;
	const bool bHadPin = bVabBodyFramePinned;
	AVessel* ReturnVessel = LaunchVessel
		? LaunchVessel.Get() : SourceVessel.Get();
	if (ReturnVessel)
	{
		ReturnVessel = ReturnVessel->GetDockControlVessel();
	}
	if (Origin && ReturnVessel)
	{
		// Re-anchor the floating origin to the ship that will be controlled
		// after the VAB: the new pad vessel for a launch, otherwise the source.
		// Shift the engine world origin so every existing actor/PQS chunk is
		// dragged to the new mapping in one frame instead of only new actors.
		Origin->SetFrameDragEnabled(true);
		Origin->SetRebaseEnabled(true);
		const FVector ReturnUniM = ReturnVessel->GetUniversePosMeters();
		if (!Origin->RebaseWorldToUniverseOrigin(ReturnUniM))
		{
			Origin->InitializeOriginAt(ReturnUniM);
		}
		ReturnVessel->SetActorLocation(
			Origin->ToWorldCm(ReturnUniM));
	}

	// Release the presentation-only body lock and immediately resync the
	// planet's true spin/location for the new world origin. Do not push the
	// body spin into vessels here: StartLaunch hands the fresh pad hull to
	// callers in the same frame, and its baseline pad state is zero body-relative
	// velocity until the normal 0.5 s spin push / first tick. Pushing spin inside
	// ExitVab made an immediately armed career ascent read the hull as sliding.
	ClearVabBodyFramePin();
	if (UCosmPlanetSceneSubsystem* Scene = World
		? World->GetSubsystem<UCosmPlanetSceneSubsystem>() : nullptr)
	{
		Scene->SyncNow(false);
	}

	if (bKeepHangar && Origin && Hangar && bHadPin && PinBody.IsValid())
	{
		// Keep the shed at the true current body-fixed base site, then pin it
		// to the body so it stays on the base while the planet coasts/spins.
		UCosmOrbitSubsystem* Orbit = World
			? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		UCosmTimeSubsystem* Time = World
			? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
		FCosmBodyInfo SiteInfo;
		const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, PinBody);
		if (!Planet) { Planet = Cast<ACosmPlanetActor>(HomePlanetActor.Get()); }
		const UPlanetDefinition* Def = Planet ? Planet->GetPlanetDefinition() : nullptr;
		if (Orbit && Time && Def && Orbit->GetBodyInfoAtTime(PinBody, Time->GetUniverseTime(), SiteInfo))
		{
			const FQuat BodyNow = ACosmPlanetActor::RotationAt(*Def, Time->GetUniverseTime());
			const FVector HangarUniM = SiteInfo.UniPosM
				+ BodyNow.RotateVector(PinSiteFixedM);
			Hangar->SetActorLocationAndRotation(
				Origin->ToWorldCm(HangarUniM),
				(BodyNow * PinSiteFixedRot).Rotator(),
				false, nullptr, ETeleportType::TeleportPhysics);
		}
		Hangar->SetBodyAnchor(PinBody, PinSiteFixedM, PinSiteFixedRot);
	}

	// The source vessel is never moved or replaced by a launch; it returns to
	// the exact universe state it had when the VAB was entered.
	if (SourceVessel)
	{
		if (Origin)
		{
			SourceVessel->SetActorLocation(
				Origin->ToWorldCm(SourceVessel->GetUniversePosMeters()));
		}
		SourceVessel->SetActorHiddenInGame(false);
		SourceVessel->SetActorTickEnabled(true);
		SourceVessel->SetActorEnableCollision(true);
	}

	if (ReturnVessel)
	{
		if (PC)
		{
			PC->Possess(ReturnVessel);
			if (bHasLaunchView)
			{
				PC->SetControlRotation(LaunchViewRotation);
			}
		}
		if (Origin)
		{
			Origin->SetFocusActor(ReturnVessel);
		}
	}
	bHasLaunchView = false;

	if (PC)
	{
		PC->SetVabMode(false);
	}

	if (VabPawn)
	{
		VabPawn->Destroy();
		VabPawn = nullptr;
	}
	ClearPreview();
	if (Hangar)
	{
		if (bKeepHangar)
		{
			// Leave the shed and its exterior launch pad in the world.
			Hangar = nullptr;
		}
		else
		{
			Hangar->Destroy();
			Hangar = nullptr;
		}
	}
	bKeepHangarOnLaunch = false;

	CloseFairingDesigner();
	SelectedIndex = INDEX_NONE;
	HoveredIndex = INDEX_NONE;
	PendingPartId = NAME_None;
	SourceVessel = nullptr;
	LaunchVessel = nullptr;
	PC = nullptr;
}

void UCosmVabSubsystem::UpdateStarLighting()
{
	UWorld* World = GetWorld();
	if (!World || !Hangar)
	{
		return;
	}
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	FCosmBodyInfo Info;
	FVector StarUniM;
	if (!Origin || !Orbit
		|| !Orbit->GetBodyInfo(HomeBodyHandle, Info)
		|| !Orbit->GetBodyPosition(Orbit->GetRootBodyHandle(), StarUniM))
	{
		return;
	}
	const FVector SiteUniM = Origin->ToUniverseM(Hangar->GetActorLocation());
	const FVector ToStar = (StarUniM - SiteUniM).GetSafeNormal();
	if (ToStar.IsNearlyZero())
	{
		return;
	}
	const FVector Up = Hangar->GetActorUpVector().GetSafeNormal();
	const double SunElev = FVector::DotProduct(Up, ToStar);
	// Civil-twilight style blend: the bay lights ramp up as the star sets.
	const double DayT = FMath::Clamp((SunElev + 0.10) / 0.25, 0.0, 1.0);
	// Star/fill direction, sky light and exposure are owned by
	// UCosmosLightingSubsystem; this only scales the hangar's local lights.
	Hangar->SetInteriorLightScale(
		FMath::Lerp(1.0f, 0.55f, static_cast<float>(DayT)));
}
FString UCosmVabSubsystem::GetPerformanceText() const
{
	if (!PC)
	{
		return FString();
	}
	const double Fps = PC->GetSmoothedFps();
	const double Ms = Fps > 0.0 ? 1000.0 / Fps : 0.0;
	return FString::Printf(
		TEXT("FPS %.0f   %.1f ms   1%%LOW %.0f   0.1%%LOW %.0f"),
		Fps, Ms, PC->GetOnePercentLowFps(), PC->GetPointOnePercentLowFps());
}

void UCosmVabSubsystem::LoadCatalog()
{
	const auto* Content = UCosmContentCatalog::Get(*this);
	TArray<TObjectPtr<UPartDefinition>> Next;
	if (Content) { Next = Content->ListParts(); }
	if (Next != Catalog)
	{
		CachedCatalogView.Reset();
		Catalog = MoveTemp(Next);
	}
}

TSharedPtr<FCosmVabCatalogView> UCosmVabSubsystem::AcquireCatalogView()
{
	if (!CachedCatalogView)
	{
		CachedCatalogView = MakeShared<FCosmVabCatalogView>(Catalog);
		if (!CatalogTrimHandle.IsValid())
		{
			CatalogTrimHandle = FCoreDelegates::GetMemoryTrimDelegate().AddUObject(this, &UCosmVabSubsystem::TrimIdleCatalog);
		}
	}
	// The same camera may have been showing a rotating part when the previous
	// screen closed. Reuse the atlas, never the previous hover interaction.
	CachedCatalogView->Hover(NAME_None, true);
	return CachedCatalogView;
}

void UCosmVabSubsystem::TrimIdleCatalog()
{
	if (!bInVab) { CachedCatalogView.Reset(); }
}

void UCosmVabSubsystem::LocateHomeBody()
{
	HomeBodyHandle = FCosmBodyHandle();
	HomePlanetActor = nullptr;

	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit)
	{
		return;
	}

	TArray<FCosmBodyInfo> Bodies;
	Orbit->GetAllBodies(Bodies);
	FCosmBodyInfo Chosen;
	bool bFound = false;
	for (const FCosmBodyInfo& B : Bodies)
	{
		if (B.bHasSurface && B.Name.ToString().Equals(
			TEXT("Foundry-1"), ESearchCase::IgnoreCase))
		{
			Chosen = B;
			bFound = true;
			break;
		}
	}
	if (!bFound)
	{
		double BestRadius = -1.0;
		for (const FCosmBodyInfo& B : Bodies)
		{
			if (B.bHasSurface && B.SurfaceRadiusM > BestRadius)
			{
				BestRadius = B.SurfaceRadiusM;
				Chosen = B;
				bFound = true;
			}
		}
	}
	if (!bFound)
	{
		return;
	}

	HomeBodyHandle = Chosen.Handle;
	HomePlanetActor = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), HomeBodyHandle);
}

bool UCosmVabSubsystem::GetSelectedSiteLocalDir(FVector& OutLocalDir) const
{
	if (SelectedSite == NumVabSites && bUseCustomSite)
	{
		OutLocalDir = LatLonToLocalDir(CustomSiteLatDeg, CustomSiteLonDeg);
		return true;
	}
	if (SelectedSite >= 0 && SelectedSite < NumVabSites)
	{
		const FCosmVabSite& Site = GVabSites[SelectedSite];
		OutLocalDir = LatLonToLocalDir(Site.LatDeg, Site.LonDeg);
		return true;
	}
	return false;
}

bool UCosmVabSubsystem::ComputeSiteTransform(
	int32 Index, FVector& OutWorldPos, FRotator& OutRot,
	FVector& OutWorldUp) const
{
	FVector LocalDir;
	if (Index == NumVabSites && bUseCustomSite)
	{
		LocalDir = LatLonToLocalDir(CustomSiteLatDeg, CustomSiteLonDeg);
	}
	else if (Index >= 0 && Index < NumVabSites)
	{
		const FCosmVabSite& Site = GVabSites[Index];
		LocalDir = LatLonToLocalDir(Site.LatDeg, Site.LonDeg);
	}
	else
	{
		return false;
	}
	return ComputeSiteTransformFromDir(
		LocalDir, OutWorldPos, OutRot, OutWorldUp);
}

bool UCosmVabSubsystem::ComputeSiteTransformFromDir(
	const FVector& LocalDir, FVector& OutWorldPos, FRotator& OutRot,
	FVector& OutWorldUp) const
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	FCosmBodyInfo Info;
	if (!Orbit || !Origin || !HomeBodyHandle.IsValid()
		|| !Orbit->GetBodyInfo(HomeBodyHandle, Info))
	{
		return false;
	}

	ACosmPlanetActor* Planet = Cast<ACosmPlanetActor>(HomePlanetActor.Get());

	double GroundHeightM = 0.0;
	FVector WorldUp = LocalDir;
	if (Planet)
	{
		// Use the mapped point's own ground height. The building sits flush
		// at that point; the deep foundation reaches down over the rest of
		// the footprint instead of lifting the whole bay to the highest bump.
		FCosmSurfaceSample Ground;
		const FVector FixedM = LocalDir * Info.SurfaceRadiusM;
		if (!Planet->SampleFixedSurface(HomeBodyHandle, Info.UniverseTimeSec, FixedM, Ground)) { return false; }
		GroundHeightM = Ground.GetSurfaceHeightM();
		WorldUp = Ground.GetRadialUp();
	}
	const FVector PlanetUp = WorldUp;
	const FVector SurfaceUniM = Info.UniPosM + PlanetUp
		* (Info.SurfaceRadiusM + GroundHeightM);
	FVector FinalWorldPos = Origin->ToWorldCm(SurfaceUniM);
	FVector FinalUp = PlanetUp;

	// A streaming mesh can change LOD during assembly. Use the same PQS datum
	// as the launch pad even when a different collision mesh is under the ray.
	OutWorldPos = FinalWorldPos;
	OutWorldUp = FinalUp;

	FVector Axis = Planet ? Planet->GetActorUpVector() : FVector::UpVector;
	FVector East = FVector::CrossProduct(Axis, FinalUp).GetSafeNormal();
	if (East.IsNearlyZero())
	{
		East = FVector::CrossProduct(FVector::RightVector, FinalUp)
			.GetSafeNormal();
		if (East.IsNearlyZero())
		{
			East = FVector::ForwardVector;
		}
	}
	// Door faces local +X, so align the bay with east at the pad.
	OutRot = FRotationMatrix::MakeFromXZ(East, FinalUp).Rotator();
	return true;
}

int32 UCosmVabSubsystem::GetSiteCount() const
{
	return NumVabSites;
}

FString UCosmVabSubsystem::GetSiteName(int32 Index) const
{
	return Index >= 0 && Index < NumVabSites
		? GVabSites[Index].Name : FString();
}

FString UCosmVabSubsystem::GetSiteSummary(int32 Index) const
{
	if (Index < 0 || Index >= NumVabSites)
	{
		return FString();
	}
	const FCosmVabSite& Site = GVabSites[Index];
	return FString::Printf(TEXT("%s\n%.4f N   %.4f E"),
		*Site.DisplayName, Site.LatDeg, Site.LonDeg);
}

FString UCosmVabSubsystem::GetSelectedSiteText() const
{
	if (SelectedSite == NumVabSites && bUseCustomSite)
	{
		return FString::Printf(
			TEXT("Equator Base (sunlit)   %.4f N  %.4f E"),
			CustomSiteLatDeg, CustomSiteLonDeg);
	}
	if (SelectedSite < 0 || SelectedSite >= NumVabSites)
	{
		return FString();
	}
	const FCosmVabSite& Site = GVabSites[SelectedSite];
	return FString::Printf(TEXT("%s   %.4f N  %.4f E"),
		*Site.DisplayName, Site.LatDeg, Site.LonDeg);
}

void UCosmVabSubsystem::SetLaunchSite(int32 Index)
{
	if (GetWorld() && GetWorld()->GetGameInstance()
		&& GetWorld()->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->IsEnabled())
	{
		Notify(TEXT("The flight program launches from the home district."), true);
		return;
	}
	if (Index < 0 || Index >= NumVabSites)
	{
		return;
	}
	bUseCustomSite = false;
	SelectedSite = Index;
	if (!HomeBodyHandle.IsValid())
	{
		LocateHomeBody();
	}

	if (!bInVab)
	{
		return;
	}
	FVector Pos;
	FVector Up;
	FRotator Rot;
	if (!ComputeSiteTransform(SelectedSite, Pos, Rot, Up))
	{
		Notify(TEXT("Could not resolve the launch site on the planet."), true);
		return;
	}

	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (Origin)
	{
		// Re-anchor at the new pad so the hangar and preview stay local.
		const FVector SiteUniM = Origin->ToUniverseM(Pos);
		Origin->SetRebaseEnabled(false);
		Origin->InitializeOriginAt(SiteUniM);
		Pos = Origin->ToWorldCm(SiteUniM);
	}

	if (Hangar)
	{
		Hangar->SetActorLocationAndRotation(Pos, Rot);
	}
	if (VabPawn)
	{
		VabPawn->SetBaseRotation(Rot);
		VabPawn->SetInteriorBounds(
			Hangar ? Hangar->GetActorLocation() : Pos, 6000.0f, 8000.0f);
		VabPawn->SetHangarYaw(135.0f);
		const FVector Focus = Hangar
			? Hangar->GetCraftWorldLocation() + Up * 1300.0
			: Pos + Up * 1300.0;
		VabPawn->FocusOn(Focus, 3500.0f);
	}
	if (Origin)
	{
		Origin->SetFocusActor(Hangar);
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmVab: switched site=%s pos=%s rot=%s"),
		*GetSelectedSiteText(), *Pos.ToCompactString(), *Rot.ToString());
	Notify(FString::Printf(TEXT("Launch site: %s"),
		*GetSelectedSiteText()));
}

void UCosmVabSubsystem::SetLaunchSiteByName(const FString& SiteName)
{
	for (int32 Index = 0; Index < NumVabSites; ++Index)
	{
		if (GVabSites[Index].Name.Equals(SiteName, ESearchCase::IgnoreCase)
			|| GVabSites[Index].DisplayName.Equals(
				SiteName, ESearchCase::IgnoreCase))
		{
			SetLaunchSite(Index);
			return;
		}
	}
}

bool UCosmVabSubsystem::PlaceBaseHangar(const FString& SiteName)
{
	if (bInVab || !GetWorld())
	{
		return false;
	}
	SetLaunchSiteByName(SiteName);
	if (!HomeBodyHandle.IsValid())
	{
		LocateHomeBody();
	}
	return PlaceBaseHangarAtSelectedSite();
}

FVector UCosmVabSubsystem::CaptureSiteDirection() const
{
	FVector Direction;
	return GetSelectedSiteLocalDir(Direction) ? Direction : FVector::ZeroVector;
}

void UCosmVabSubsystem::ClearSiteHangars()
{
	// A shed retained after rollout is body-anchored and no longer held by Hangar.
	for (TActorIterator<ACosmVabHangar> It(GetWorld()); It; ++It)
	{
		It->Destroy();
	}
	Hangar = nullptr;
}

void UCosmVabSubsystem::RestoreSiteDirection(const FVector& Direction)
{
	ClearSiteHangars();
	bEnforceColonyLaunchParts = false;
	bUseCustomSite = Direction.IsNormalized();
	SelectedSite = bUseCustomSite ? NumVabSites : 0;
	if (!bUseCustomSite) { return; }
	LocalDirToLatLon(Direction, CustomSiteLatDeg, CustomSiteLonDeg);
	PlaceSunlitEquatorBase();
}

bool UCosmVabSubsystem::PlaceSunlitEquatorBase()
{
	if (bInVab || !GetWorld())
	{
		return false;
	}
	if (!HomeBodyHandle.IsValid())
	{
		LocateHomeBody();
	}
	if (!bUseCustomSite)
	{
		FString SiteLog;
		if (FindSunlitEquatorSite(
			CustomSiteLatDeg, CustomSiteLonDeg, SiteLog))
		{
			bUseCustomSite = true;
			SelectedSite = NumVabSites;
			UE_LOG(LogTemp, Display, TEXT("CosmDemo: %s"), *SiteLog);
		}
		else
		{
			// No equatorial land found (or the surface map is not ready):
			// keep the old fixed pad as a safe fallback.
			bUseCustomSite = false;
			SelectedSite = NumVabSites - 1;
			for (int32 Index = 0; Index < NumVabSites; ++Index)
			{
				if (GVabSites[Index].Name == TEXT("EQUATOR"))
				{
					SelectedSite = Index;
					break;
				}
			}
			UE_LOG(LogTemp, Warning,
				TEXT("CosmDemo: sunlit equator search failed (%s); using fixed Equator pad"),
				*SiteLog);
		}
	}
	return PlaceBaseHangarAtSelectedSite();
}

bool UCosmVabSubsystem::FindSunlitEquatorSite(
	double& OutLatDeg, double& OutLonDeg, FString& OutLog) const
{
	OutLog.Reset();
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	ACosmPlanetActor* Planet = Cast<ACosmPlanetActor>(HomePlanetActor.Get());
	FCosmBodyInfo Info;
	if (!Orbit || !Planet || !HomeBodyHandle.IsValid()
		|| !Orbit->GetBodyInfo(HomeBodyHandle, Info))
	{
		OutLog = TEXT("home planet unavailable");
		return false;
	}
	const UPlanetDefinition* Definition = Planet->GetPlanetDefinition();
	if (!Definition)
	{
		OutLog = TEXT("planet definition missing");
		return false;
	}
	FVector StarUniM;
	const FCosmBodyHandle StarHandle = Orbit->GetRootBodyHandle();
	if (!Orbit->GetBodyPosition(StarHandle, StarUniM))
	{
		OutLog = TEXT("star position unavailable");
		return false;
	}
	// Startup epoch can put a moon between the home world and the star
	// (e.g. Dustmoon's shadow band). Exclude shadowed candidate sites so the
	// demo base never opens in a solar eclipse.
	TArray<CosmSun::FCosmSunOccluder> EclipseOccluders;
	{
		TArray<FCosmBodyInfo> AllBodies;
		Orbit->GetAllBodies(AllBodies);
		for (const FCosmBodyInfo& Body : AllBodies)
		{
			if (Body.Handle != StarHandle && Body.SurfaceRadiusM > 0.0)
			{
				CosmSun::FCosmSunOccluder& Occluder = EclipseOccluders.AddDefaulted_GetRef();
				Occluder.CentreUniM = Body.UniPosM;
				Occluder.RadiusM = Body.SurfaceRadiusM;
			}
		}
	}

	// Subsolar direction in the planet's local frame. The local XY plane is
	// the equator, so projecting the star onto it gives the equatorial
	// longitude that faces the star most directly.
	const FVector LocalStar = Planet->GetActorQuat().UnrotateVector(
		StarUniM - Info.UniPosM).GetSafeNormal();
	FVector EquatorDir(LocalStar.X, LocalStar.Y, 0.0);
	if (EquatorDir.SizeSquared() < 1.0e-8)
	{
		EquatorDir = FVector(1.0, 0.0, 0.0);
	}
	EquatorDir = EquatorDir.GetSafeNormal();
	double BaseLonDeg = FMath::RadiansToDegrees(
		FMath::Atan2(EquatorDir.Y, EquatorDir.X));

	const double SeaLevelM = Definition->SeaLevelMeters;
	auto MatchesSite = [&](const FVector& Dir, double MaxHeightAboveSeaM, double& OutHeightM)
	{
		return Planet->GetSampler()
			&& CosmLaunchFootprint(*Definition, *Planet->GetSampler(), Dir, MaxHeightAboveSeaM, OutHeightM);
	};

	// Search for the best day-side equatorial site, not merely the first land
	// point. A site directly under the star can be a 4 km barren plateau; a
	// lowland site 20-60 degrees east/west is still daytime and much more
	// suitable for the 400 m bay. Prefer low elevation, then proximity to the
	// subsolar longitude, and keep the base on the lit side.
	struct FCandidate
	{
		FVector Dir = FVector::ZeroVector;
		double HeightM = 0.0;
		double Score = TNumericLimits<double>::Max();
	};
	FCandidate Best;
	auto* Districts = World->GetSubsystem<UCosmColonySubsystem>();
	const auto* Controller = Cast<ACosmPlayerController>(World->GetFirstPlayerController());
	const bool bCareerStart = Controller && Controller->IsStartingCareer();
	const double MaxLonOffsetDeg = 75.0;
	auto ScanPass = [&](double MaxHeightAboveSeaM)
	{
		for (int32 LatRing = 0; LatRing <= 3; ++LatRing)
		{
			const double LatDeg = (LatRing == 0)
				? 0.0 : ((LatRing % 2 == 1) ? 2.0 : -2.0)
					* static_cast<double>((LatRing + 1) / 2);
			for (int32 Step = 0; Step <= static_cast<int32>(MaxLonOffsetDeg); Step += 2)
			{
				const int32 Signs[2] = { 1, -1 };
				for (int32 SignIndex = 0; SignIndex < 2; ++SignIndex)
				{
					if (Step == 0 && SignIndex == 1)
					{
						continue;
					}
					const double OffsetDeg = static_cast<double>(
						Signs[SignIndex] * Step);
					const double LonDeg = BaseLonDeg + OffsetDeg;
					const FVector Dir = LatLonToLocalDir(LatDeg, LonDeg);
					double HeightM = 0.0;
					if (!MatchesSite(Dir, MaxHeightAboveSeaM, HeightM))
					{
						continue;
					}
					if (EclipseOccluders.Num() > 0)
					{
						const FVector WorldDir = Planet->GetActorQuat().RotateVector(Dir);
						const FVector SiteUniM = Info.UniPosM
							+ WorldDir * (Info.SurfaceRadiusM + FMath::Max(HeightM, 0.0));
						if (CosmSun::MaxEclipseFraction(SiteUniM, StarUniM, EclipseOccluders) > 0.02)
						{
							continue;
						}
					}
					const double HeightAboveSeaM =
						FMath::Max(HeightM - SeaLevelM, 0.0);
					const double Score = FMath::Abs(OffsetDeg) * 0.4
						+ FMath::Abs(LatDeg) * 1.5
						+ HeightAboveSeaM * 0.01;
					if (Score < Best.Score)
					{
						// A sunny point may be a tiny island inside a non-buildable ocean tile.
						FCosmTileAttributes District;
						if (bCareerStart && (!Districts || !Districts->GetTileAttributesAtDir(Planet, Dir, District)
							|| District.Terrain == ECosmTileTerrain::Ocean
							|| District.AreaM2 * District.BuildableFraction * 0.6 < 1200.0))
						{
							continue;
						}
						Best.Dir = Dir;
						Best.HeightM = HeightM;
						Best.Score = Score;
					}
				}
			}
		}
	};

	// First pass: lowland. Second pass: relaxed elevation if the day-side
	// band has no lowland plateau at all.
	ScanPass(1500.0);
	if (Best.Dir.IsNearlyZero())
	{
		ScanPass(4200.0);
	}
	if (Best.Dir.IsNearlyZero())
	{
		OutLog = TEXT("no land found in the day-side equatorial band");
		return false;
	}
	const FVector FoundDir = Best.Dir;
	const double FoundHeightM = Best.HeightM;

	LocalDirToLatLon(FoundDir, OutLatDeg, OutLonDeg);
	const FVector WorldDir = Planet->GetActorQuat().RotateVector(FoundDir);
	const double SunCos = FVector::DotProduct(
		WorldDir, (StarUniM - Info.UniPosM).GetSafeNormal());
	const double ZenithDeg = FMath::RadiansToDegrees(
		FMath::Acos(FMath::Clamp(SunCos, -1.0, 1.0)));
	const FVector FoundUniM = Info.UniPosM
		+ WorldDir * (Info.SurfaceRadiusM + FMath::Max(FoundHeightM, 0.0));
	const double SiteEclipse = EclipseOccluders.Num() > 0
		? CosmSun::MaxEclipseFraction(FoundUniM, StarUniM, EclipseOccluders) : 0.0;
	OutLog = FString::Printf(
		TEXT("sunlit equator base lat=%.3f lon=%.3f height=%.0f m (sea %.0f, sun zenith %.1f deg, eclipse %.2f)"),
		OutLatDeg, OutLonDeg, FoundHeightM, SeaLevelM, ZenithDeg, SiteEclipse);
	return true;
}

bool UCosmVabSubsystem::PlaceBaseHangarAtSelectedSite()
{
	FVector Pos;
	FVector Up;
	FRotator Rot;
	if (!ComputeSiteTransform(SelectedSite, Pos, Rot, Up))
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmVab: could not place base hangar at %s"),
			*GetSelectedSiteText());
		return false;
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride =
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACosmVabHangar* Base = GetWorld()->SpawnActor<ACosmVabHangar>(
		ACosmVabHangar::StaticClass(), Pos, Rot, Params);
	if (!Base)
	{
		return false;
	}
	Base->BuildHangar();
	Hangar = Base;
	if (UWorld* World = GetWorld())
	{
		UCosmOriginSubsystem* Origin =
			World->GetSubsystem<UCosmOriginSubsystem>();
		UCosmOrbitSubsystem* Orbit =
			World->GetSubsystem<UCosmOrbitSubsystem>();
		if (Origin && Orbit)
		{
			// Anchor from the freshly computed site transform, not the actor
			// transform: the latter can still show the pre-origin setup value.
			const FVector PosUniM = Origin->ToUniverseM(Pos);
			const FCosmBodyHandle Body = Orbit->FindSOIBody(PosUniM);
			FCosmBodyInfo Info;
			if (Orbit->GetBodyInfo(Body, Info))
			{
				const AActor* BodyActor = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Body);
				const FQuat BodyQuat = BodyActor
					? BodyActor->GetActorQuat() : FQuat::Identity;
				Base->SetBodyAnchor(
					Body,
					BodyQuat.UnrotateVector(PosUniM - Info.UniPosM),
					BodyQuat.Inverse() * Rot.Quaternion());
			}
		}
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmDemo: base hangar placed at %s pos=%s rot=%s"),
		*GetSelectedSiteText(), *Pos.ToCompactString(), *Rot.ToString());
	return true;
}

int32 UCosmVabSubsystem::GetHangarLightCount() const
{
	return Hangar ? Hangar->GetLightCount() : 0;
}

void UCosmVabSubsystem::AnchorHangarToBody(ACosmVabHangar* InHangar)
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!InHangar || !Orbit || !Origin)
	{
		return;
	}
	const FVector PosUniM =
		Origin->ToUniverseM(InHangar->GetActorLocation());
	const FCosmBodyHandle Body = Orbit->FindSOIBody(PosUniM);
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(Body, Info))
	{
		return;
	}
	const AActor* BodyActor = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Body);
	const FQuat BodyQuat = BodyActor
		? BodyActor->GetActorQuat() : FQuat::Identity;
	InHangar->SetBodyAnchor(
		Body,
		BodyQuat.UnrotateVector(PosUniM - Info.UniPosM),
		BodyQuat.Inverse() * InHangar->GetActorQuat());
}

bool UCosmVabSubsystem::GetBasePadWorld(
	FVector& OutLoc, FVector& OutUp, FVector& OutForward) const
{
	if (!Hangar)
	{
		return false;
	}
	Hangar->GetLaunchPadWorld(OutLoc, OutUp, OutForward);
	return true;
}

UPartDefinition* UCosmVabSubsystem::CreateCatalogPart(FName PartId)
{
	if (const UCosmContentCatalog* Content = UCosmContentCatalog::Get(*this))
	{
		if (UPartDefinition* Part = Content->ResolvePart(PartId))
		{
			return Part;
		}
	}
	// Bare automation worlds and catalog snapshots may have no content catalog
	// subsystem; the stock code catalog still resolves the permanent part IDs.
	return CosmPartCatalog::CreatePart(this, PartId);
}

void UCosmVabSubsystem::BuildDefaultCraft()
{
	CloseFairingDesigner();
	FCosmVabConfig Config;
	Config.CraftName = TEXT("Foundry Launch Vehicle");
	Config.StageCount = 3;
	Config.BoosterCount = 0;
	Config.TankScale = 1;
	Config.CoreEngineCount = 1;
	Config.PayloadMassKg = 0.0;
	Config.StrutCount = 0;

	if (UVesselDefinition* Def =
		CosmVesselAssembler::CreateCatalogRocket(this, Config))
	{
		RebuildFromDefinition(*Def, true);
		{
			// The radio, batteries and solar panels belong to the vehicle, not the game
			// mode: leaving them out of a sandbox build gave the stock craft 50 EC and no
			// generation at all.
			const int32 Pod = Parts.IndexOfByPredicate([](const FCosmVabPart& P)
			{
				return P.Part && P.Part->CrewCapacity > 0;
			});
			if (Pod != INDEX_NONE)
			{
				// Balance the 25 kg radio with two batteries and the thermometer.
				// Explicit radial links keep all instruments on the pod during staging.
				auto Mount = [this, Pod](FName Id, const FVector& OffsetCm)
				{
					UPartDefinition* Part = CreateCatalogPart(Id);
					if (!Part) { return; }
					auto& Mounted = Parts.AddDefaulted_GetRef();
					Mounted.Links.InstanceId = FGuid::NewGuid();
					Mounted.Part = Part;
					Mounted.PartId = Id;
					Mounted.Stage = Parts[Pod].Stage;
					Mounted.Parent = Pod;
					Mounted.ParentAttach = ECosmVabAttach::Radial;
					Mounted.Transform = FTransform(FQuat::Identity,
						Parts[Pod].Transform.GetLocation() + OffsetCm, Part->Physics.SizeM);
				};
				Mount(TEXT("antenna_omni"), FVector(96, 0, 0));
				Mount(TEXT("battery_s"), FVector(-96, 0, 21));
				Mount(TEXT("battery_s"), FVector(-96, 0, -21));
				Mount(TEXT("thermo"), FVector(-96, 0, 0));
				Mount(TEXT("solar_s"), FVector(0, -108, 0));
				Mount(TEXT("solar_s"), FVector(0, 108, 0));
			}
		}
		CraftName = Config.CraftName;
		UndoStack.Reset();
		RedoStack.Reset();
		SelectedIndex = INDEX_NONE;
		ActiveStage = 0;
		RefreshCraft();
	}
}

void UCosmVabSubsystem::NewEmptyCraft()
{
	PushUndo();
	CloseFairingDesigner();
	Parts.Reset();
	SelectedIndex = INDEX_NONE;
	HoveredIndex = INDEX_NONE;
	PendingPartId = NAME_None;
	CraftName = TEXT("Untitled Craft");
	RefreshCraft();
	Notify(TEXT("New empty craft. Pick a command pod or tank first."));
}

void UCosmVabSubsystem::RebuildFromDefinition(
	const UVesselDefinition& Definition, bool bSitOnPad)
{
	Parts.Reset();
	for (const FCosmVesselPartInstance& Inst : Definition.Parts)
	{
		if (!Inst.Part)
		{
			continue;
		}
		FCosmVabPart& P = Parts.AddDefaulted_GetRef();
		P.Links = Inst.Links;
		if (!P.Links.InstanceId.IsValid()) { P.Links.InstanceId = FGuid::NewGuid(); }
		P.PartId = Inst.Part->PartId;
		P.Part = Inst.Part;
		P.Transform = Inst.RelTransform;
		P.Stage = Inst.Stage;
		P.Parent = INDEX_NONE;
		P.ParentAttach = ECosmVabAttach::Root;
		P.ReleaseOrder = INDEX_NONE;
		P.ActionStage = INDEX_NONE;
		P.Fairing = Inst.Fairing;
		P.Customization = Inst.Customization;
		CosmFairing::MigrateLegacyRing(P.Fairing, *P.Part, P.Transform);
	}

	if (CosmStructure::HasLinks(Definition))
	{
		TMap<FGuid, int32> Indices;
		for (int32 I = 0; I < Parts.Num(); ++I) { Indices.Add(Parts[I].Links.InstanceId, I); }
		for (auto& P : Parts)
		{
			if (const int32* Parent = Indices.Find(P.Links.ParentId))
			{
				P.Parent = *Parent;
				P.ParentAttach = static_cast<ECosmVabAttach>(P.Links.ParentAttach);
			}
		}
	}
	else { CosmVabGraph::InferParentLinks(Parts); }
	CosmVabGraph::NormalizeReleaseOrders(Parts);

	if (bSitOnPad && Parts.Num() > 0)
	{
		// The catalog recipe is authored around the pod. Shift the whole
		// stack so its lowest engine sits on the platform, without changing
		// any relative geometry.
		double MinZ = TNumericLimits<double>::Max();
		for (const FCosmVabPart& P : Parts)
		{
			const double HalfZ = P.Part ? P.Part->Physics.SizeM.Z * 50.0 : 0.0;
			MinZ = FMath::Min(MinZ, P.Transform.GetLocation().Z - HalfZ);
		}
		if (MinZ < TNumericLimits<double>::Max())
		{
			for (FCosmVabPart& P : Parts)
			{
				P.Transform.AddToTranslation(FVector(0.0, 0.0, -MinZ));
			}
		}
	}
}

bool UCosmVabSubsystem::IsCatalogPartVisible(const UPartDefinition* Part) const
{
	if (!Part)
	{
		return false;
	}
	if (CategoryFilter > 0
		&& static_cast<int32>(Part->Category) != CategoryFilter - 1)
	{
		return false;
	}
	if (FilterText.IsEmpty())
	{
		return true;
	}
	return Part->DisplayName.ToString().Contains(FilterText, ESearchCase::IgnoreCase)
		|| Part->PartId.ToString().Contains(FilterText, ESearchCase::IgnoreCase);
}

FString UCosmVabSubsystem::GetPartLine(const UPartDefinition* Part) const
{
	if (!Part)
	{
		return FString();
	}
	FString Extra;
	if (Part->HasEngine())
	{
		Extra = FString::Printf(TEXT("%.0f kN  Isp %.0f"),
			Part->Engine.MaxThrustN / 1000.0, Part->Engine.IspSec);
	}
	else if (Part->HasTank())
	{
		Extra = FString::Printf(TEXT("%.0f kg fuel"), Part->Tank.CapacityKg);
	}
	else if (Part->HasAntenna())
	{
		const bool bOptical = Part->Antenna.FrequencyHz >= 1.0e12;
		if (bOptical)
		{
			Extra = FString::Printf(TEXT("%s %.0f THz  %.0f dBi%s"),
				*Part->Antenna.Band.ToString(),
				Part->Antenna.FrequencyHz / 1.0e12,
				Part->Antenna.TxGainDbi,
				Part->Antenna.bCanRelay ? TEXT("  RELAY") : TEXT(""));
		}
		else
		{
			Extra = FString::Printf(TEXT("%s %.2f GHz  %.0f dBi%s"),
				*Part->Antenna.Band.ToString(),
				Part->Antenna.FrequencyHz / 1.0e9,
				Part->Antenna.TxGainDbi,
				Part->Antenna.bCanRelay ? TEXT("  RELAY") : TEXT(""));
		}
	}
	else
	{
		Extra = FString::Printf(TEXT("%.1f t"), Part->Physics.DryMassKg / 1000.0);
	}
	return FString::Printf(TEXT("%s  |  %s"),
		*Part->DisplayName.ToString(), *Extra);
}

void UCosmVabSubsystem::SetPendingPart(FName PartId)
{
	PendingPartId = PartId;
	if (Parts.Num() > 0 && !Parts.IsValidIndex(SelectedIndex))
	{
		int32 Best = 0;
		double BestZ = -TNumericLimits<double>::Max();
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			const double Z = Parts[Index].Transform.GetLocation().Z;
			if (Z > BestZ)
			{
				BestZ = Z;
				Best = Index;
			}
		}
		SelectedIndex = Best;
	}
	Notify(FString::Printf(
		TEXT("Selected %s. Click a green node on the craft, or use TOP / BOTTOM / RADIAL."),
		*PartId.ToString()));
}

void UCosmVabSubsystem::SetSelectedIndex(int32 Index)
{
	SelectedIndex = Parts.IsValidIndex(Index) ? Index : INDEX_NONE;
	if (Parts.IsValidIndex(SelectedIndex) && Parts[SelectedIndex].Part
		&& CosmFairing::IsFairingPart(Parts[SelectedIndex].Part))
	{
		// Clicking a fairing part opens its floating editor ready for drawing.
		FairingDesignerPartIndex = SelectedIndex;
		bFairingDesignerOpen = true;
	}
	else if (bFairingDesignerOpen)
	{
		bFairingDesignerOpen = false;
		bFairingDrawActive = false;
		bFairingDrawPlaneValid = false;
		bFairingNavAbsorb = false;
		FairingDesignerPartIndex = INDEX_NONE;
	}
	UpdateVisualHighlights();
}

int32 UCosmVabSubsystem::GetSelectedStage() const
{
	return Parts.IsValidIndex(SelectedIndex) ? Parts[SelectedIndex].Stage : INDEX_NONE;
}

void UCosmVabSubsystem::SelectStage(int32 Stage)
{
	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		if (Parts[I].Stage == Stage)
		{
			SelectedIndex = I;
			ActiveStage = Stage;
			Notify(FString::Printf(TEXT("Selected stage %d"), Stage));
			return;
		}
	}
	Notify(FString::Printf(TEXT("Stage %d has no parts"), Stage), true);
}

FTransform UCosmVabSubsystem::MakeAttachTransform(
	int32 ParentIndex, ECosmVabAttach Side, const FVector& RadialDir,
	const UPartDefinition& Child) const
{
	const FCosmVabPart& Parent = Parts[ParentIndex];
	const FTransform& PT = Parent.Transform;
	const double ParentHalfZ = Parent.Part ? Parent.Part->Physics.SizeM.Z * 50.0 : 0.0;
	const double ChildHalfZ = Child.Physics.SizeM.Z * 50.0;
	const double ParentRadius = CosmVabGraph::GetPartRadiusCm(Parent);
	const double ChildRadius = Child.Physics.IsFrustum()
		? 25.*(Child.Physics.SizeM.X + Child.Physics.TopDiameterM)
		: FMath::Max(Child.Physics.SizeM.X, Child.Physics.SizeM.Y) * 50.0;

	const FVector Up = PT.TransformVectorNoScale(FVector(0.0, 0.0, 1.0));
	FVector Loc = PT.GetLocation();
	FRotator Rot = PT.Rotator();

	switch (Side)
	{
	case ECosmVabAttach::Top:
		Loc += Up * (ParentHalfZ + ChildHalfZ);
		break;
	case ECosmVabAttach::Bottom:
		Loc -= Up * (ParentHalfZ + ChildHalfZ);
		break;
	case ECosmVabAttach::Radial:
	default:
	{
		FVector Dir = RadialDir;
		Dir -= Up * FVector::DotProduct(Dir, Up);
		if (!Dir.Normalize())
		{
			Dir = PT.TransformVectorNoScale(FVector(1.0, 0.0, 0.0));
		}
		// At the stack mid-plane a reducer has its mean diameter.
		Loc += Dir * (ParentRadius + ChildRadius);
		// Wing geometry and SolveParts use +Y for span and +Z for chord.
		Rot = Child.Category == EPartCategory::Wing
			? FRotationMatrix::MakeFromZY(Up, Dir).Rotator()
			: FRotator(PT.Rotator().Pitch, Dir.Rotation().Yaw, PT.Rotator().Roll);
		break;
	}
	}

	return FTransform(Rot, Loc, Child.GetVisualScaleM());
}

bool UCosmVabSubsystem::RadialDirectionFreeForChild(
	int32 ParentIndex, const FVector& Direction, const UPartDefinition* Child,
	int32 IgnoreGroup, int32 IgnorePart, bool bIncludeAxisCopies) const
{
	if (!Parts.IsValidIndex(ParentIndex) || !Parts[ParentIndex].Part)
	{
		return false;
	}
	const FCosmVabPart& Parent = Parts[ParentIndex];
	const FVector Up = Parent.Transform.TransformVectorNoScale(FVector(0.0, 0.0, 1.0)).GetSafeNormal();
	FVector Dir = Direction - Up * (Direction | Up);
	if (!Dir.Normalize())
	{
		return false;
	}
	const double ParentRadius = GetPartRadiusCm(ParentIndex);
	const double ChildRadius = Child ? VabChildAttachRadiusCm(*Child) : 0.0;
	const double ChildHalfWidth = Child ? VabChildRadialHalfWidthCm(*Child) : 0.0;
	const double NewDist = FMath::Max(ParentRadius + ChildRadius, 1.0);
	auto CheckDir = [&](const FVector& TestDir) -> bool
	{
		for (auto It = RadialChildren.CreateConstKeyIterator(ParentIndex); It; ++It)
		{
			const int32 OtherIndex = It.Value();
			if (OtherIndex == IgnorePart || OtherIndex == ParentIndex
				|| !Parts.IsValidIndex(OtherIndex) || !Parts[OtherIndex].Part)
			{
				continue;
			}
			if (IgnoreGroup != INDEX_NONE && Parts[OtherIndex].SymmetryGroup == IgnoreGroup)
			{
				continue;
			}
			const FVector Offset = GetPartCenterLocal(OtherIndex) - GetPartCenterLocal(ParentIndex);
			FVector OtherDir = Offset - Up * (Offset | Up);
			if (!OtherDir.Normalize())
			{
				continue;
			}
			const double Angle = FMath::Acos(FMath::Clamp(TestDir | OtherDir, -1.0, 1.0));
			const double OtherDist = FMath::Max(Offset.Size(), 1.0);
			const double Clearance = FMath::Atan2(ChildHalfWidth, NewDist)
				+ FMath::Atan2(VabPartRadialHalfWidthCm(Parts[OtherIndex]), OtherDist)
				+ 0.02;
			if (Angle < Clearance)
			{
				return false;
			}
		}
		return true;
	};
	if (!CheckDir(Dir))
	{
		return false;
	}
	if (bIncludeAxisCopies && SymmetryMode == ECosmVabSymmetryMode::Radial && SymmetryCount > 1)
	{
		for (int32 Copy = 1; Copy < SymmetryCount; ++Copy)
		{
			const double AngleDeg = 360.0 * Copy / SymmetryCount;
			const FVector Rotated = Dir.RotateAngleAxis(AngleDeg, Up);
			if (!CheckDir(Rotated))
			{
				return false;
			}
		}
	}
	return true;
}

FVector UCosmVabSubsystem::ResolveFreeRadialDirection(
	int32 ParentIndex, const FVector& DesiredDir, const UPartDefinition* Child,
	int32 IgnoreGroup, int32 IgnorePart, bool bIncludeAxisCopies) const
{
	if (!Parts.IsValidIndex(ParentIndex) || !Parts[ParentIndex].Part)
	{
		return DesiredDir;
	}
	const FCosmVabPart& Parent = Parts[ParentIndex];
	const FVector Up = Parent.Transform.TransformVectorNoScale(FVector(0.0, 0.0, 1.0)).GetSafeNormal();
	FVector Dir = DesiredDir - Up * (DesiredDir | Up);
	if (!Dir.Normalize())
	{
		Dir = Parent.Transform.TransformVectorNoScale(FVector(1.0, 0.0, 0.0));
		Dir -= Up * (Dir | Up);
		if (!Dir.Normalize())
		{
			Dir = FVector::CrossProduct(Up, FVector::ForwardVector).GetSafeNormal();
		}
	}
	if (RadialDirectionFreeForChild(ParentIndex, Dir, Child, IgnoreGroup, IgnorePart, bIncludeAxisCopies))
	{
		return Dir;
	}
	// Sweep outward in 2 degree steps so a free side direction is found near the
	// cursor even when parts already occupy part of the ring.
	for (int32 Step = 1; Step <= 90; ++Step)
	{
		const double AngleDeg = 2.0 * Step;
		for (const double Sign : {1.0, -1.0})
		{
			const FVector Rotated = Dir.RotateAngleAxis(Sign * AngleDeg, Up);
			if (RadialDirectionFreeForChild(ParentIndex, Rotated, Child, IgnoreGroup, IgnorePart, bIncludeAxisCopies))
			{
				return Rotated.GetSafeNormal();
			}
		}
	}
	return Dir;
}

bool UCosmVabSubsystem::RadialSlotTaken(int32 ParentIndex, const FVector& Direction, int32 Ignore) const
{
	return !RadialDirectionFreeForChild(ParentIndex, Direction, nullptr, INDEX_NONE, Ignore, false);
}

bool UCosmVabSubsystem::IsNodeOccupied(int32 ParentIndex, ECosmVabAttach Side) const
{
	return (Side == ECosmVabAttach::Top && TopOccupied.IsValidIndex(ParentIndex) && TopOccupied[ParentIndex])
		|| (Side == ECosmVabAttach::Bottom && BottomOccupied.IsValidIndex(ParentIndex) && BottomOccupied[ParentIndex]);
}

void UCosmVabSubsystem::AddPart(
	UPartDefinition* Part, const FTransform& Transform, int32 Stage,
	int32 Parent, ECosmVabAttach Attach, int32 SymmetryGroup,
	int32 SymmetryIndex, int32 InSymmetryCount,
	ECosmVabSymmetryMode InSymmetryMode)
{
	if (!Part)
	{
		return;
	}
	// Sections inherit the petal count of the fairing stack they are attached to.
	bool bHasParentConfig = false;
	FCosmFairingConfig ParentConfig;
	for (int32 Ancestor = Parent; Parts.IsValidIndex(Ancestor); Ancestor = Parts[Ancestor].Parent)
	{
		if (CosmFairing::IsFairingPart(Parts[Ancestor].Part))
		{
			ParentConfig = Parts[Ancestor].Fairing;
			bHasParentConfig = true;
			break;
		}
	}
	FCosmFairingConfig NewConfig = CosmFairing::DefaultConfigForPart(
		*Part, bHasParentConfig ? &ParentConfig : nullptr);
	FCosmVabPart& P = Parts.AddDefaulted_GetRef();
	P.Links.InstanceId = FGuid::NewGuid();
	P.PartId = Part->PartId;
	P.Part = Part;
	P.Transform = Transform;
	P.Stage = FMath::Clamp(Stage, 0, 7);
	P.Parent = Parent;
	P.ParentAttach = Attach;
	P.SymmetryGroup = SymmetryGroup;
	P.SymmetryIndex = SymmetryIndex;
	P.SymmetryCount = InSymmetryCount;
	P.SymmetryMode = InSymmetryMode;
	P.ReleaseOrder = INDEX_NONE;
	P.ActionStage = INDEX_NONE;
	P.Fairing = NewConfig;
}

void UCosmVabSubsystem::AttachPending(ECosmVabAttach Side)
{
	if (PendingPartId == NAME_None)
	{
		Notify(TEXT("Pick a part in the catalog first."), true);
		return;
	}
	UPartDefinition* Child = CreateCatalogPart(PendingPartId);
	if (!Child)
	{
		return;
	}

	PushUndo();

	if (Parts.Num() == 0)
	{
		const FTransform T(
			FRotator::ZeroRotator,
			FVector(0.0, 0.0, Child->Physics.SizeM.Z * 50.0),
			Child->GetVisualScaleM());
		AddPart(Child, T, ActiveStage, INDEX_NONE,
			ECosmVabAttach::Root, INDEX_NONE, 0, 1);
		SelectedIndex = Parts.Num() - 1;
	}
	else
	{
		if (!Parts.IsValidIndex(SelectedIndex))
		{
			Notify(TEXT("Select a parent part in the 3D view first."), true);
			RedoStack.Reset();
			return;
		}
		const int32 ParentIndex = SelectedIndex;
		const FCosmVabPart& Parent = Parts[ParentIndex];
		int32 Stage = Parent.Stage;
		if (Side == ECosmVabAttach::Top && Parent.Part
			&& Parent.Part->bDecoupler)
		{
			Stage = FMath::Min(Stage + 1, 7);
		}

		const FVector Dir = Parent.Transform.TransformVectorNoScale(
			FVector(1.0, 0.0, 0.0));
		AddSymmetricParts(Child, ParentIndex, Side, Dir, Stage);
		SelectedIndex = Parts.Num() - 1;
	}

	PendingPartId = NAME_None;
	ActiveStage = Parts.IsValidIndex(SelectedIndex) ? Parts[SelectedIndex].Stage : 0;
	RefreshCraft();
}

void UCosmVabSubsystem::AttachToPart(
	int32 ParentIndex, ECosmVabAttach Side, const FVector& HitWorld)
{
	if (!Parts.IsValidIndex(ParentIndex))
	{
		return;
	}
	SelectedIndex = ParentIndex;
	UPartDefinition* Child = CreateCatalogPart(PendingPartId);
	if (!Child)
	{
		return;
	}

	const FTransform CraftToWorld = Hangar && Hangar->GetCraftRoot()
		? Hangar->GetCraftRoot()->GetComponentTransform() : FTransform::Identity;
	FVector Dir = CraftToWorld.InverseTransformPosition(HitWorld) - Parts[ParentIndex].Transform.GetLocation();
	const FVector Up = Parts[ParentIndex].Transform.TransformVectorNoScale(
		FVector(0.0, 0.0, 1.0));
	Dir -= Up * FVector::DotProduct(Dir, Up);
	if (!Dir.Normalize())
	{
		Dir = Parts[ParentIndex].Transform.TransformVectorNoScale(
			FVector(1.0, 0.0, 0.0));
	}

	PushUndo();
	const FCosmVabPart& Parent = Parts[ParentIndex];
	int32 Stage = Parent.Stage;
	if (Side == ECosmVabAttach::Top && Parent.Part && Parent.Part->bDecoupler)
	{
		Stage = FMath::Min(Stage + 1, 7);
	}

	AddSymmetricParts(Child, ParentIndex, Side, Dir, Stage);
	SelectedIndex = Parts.Num() - 1;
	PendingPartId = NAME_None;
	ActiveStage = Parts.IsValidIndex(SelectedIndex) ? Parts[SelectedIndex].Stage : 0;
	RefreshCraft();
}

void UCosmVabSubsystem::DeleteSelected()
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return;
	}
	PushUndo();

	TArray<int32> Subtree;
	TArray<int32> Roots;
	Roots.Add(SelectedIndex);
	const int32 Group = Parts[SelectedIndex].SymmetryGroup;
	if (bLinkSymmetryEdits && Group != INDEX_NONE)
	{
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			if (I != SelectedIndex && Parts[I].SymmetryGroup == Group)
			{
				Roots.Add(I);
			}
		}
	}
	TSet<int32> Seen;
	for (const int32 Root : Roots)
	{
		TArray<int32> RootSubtree;
		CosmVabGraph::CollectSubtree(Parts, Root, RootSubtree);
		for (const int32 Index : RootSubtree)
		{
			if (!Seen.Contains(Index))
			{
				Seen.Add(Index);
				Subtree.Add(Index);
			}
		}
	}
	TBitArray<> Remove(false, Parts.Num());
	for (const int32 Index : Subtree)
	{
		Remove[Index] = true;
	}

	TArray<int32> Remap;
	Remap.Init(INDEX_NONE, Parts.Num());
	TArray<FCosmVabPart> Kept;
	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		if (Remove[I])
		{
			continue;
		}
		Remap[I] = Kept.Num();
		Kept.Add(Parts[I]);
	}
	for (FCosmVabPart& P : Kept)
	{
		P.Parent = P.Parent >= 0 && Remap.IsValidIndex(P.Parent)
			? Remap[P.Parent] : INDEX_NONE;
	}
	Parts = MoveTemp(Kept);
	TSet<FGuid> Present;
	for (const auto& P : Parts) { Present.Add(P.Links.InstanceId); }
	for (auto& P : Parts) { P.Links.Braces.RemoveAll([&](FGuid Id) { return !Present.Contains(Id); }); }
	SelectedIndex = INDEX_NONE;
	RefreshCraft();
}

bool UCosmVabSubsystem::ToggleSelectedBrace(int32 TargetIndex)
{
	if (!bInVab || !Parts.IsValidIndex(SelectedIndex) || !Parts.IsValidIndex(TargetIndex)
		|| SelectedIndex == TargetIndex || !Parts[SelectedIndex].Part || !Parts[SelectedIndex].Part->bStrut)
	{
		Notify(TEXT("Select a strut and specify another part index."), true);
		return false;
	}
	auto& Source = Parts[SelectedIndex];
	auto& Target = Parts[TargetIndex];
	const bool bRemove = Source.Links.Braces.Contains(Target.Links.InstanceId)
		|| Target.Links.Braces.Contains(Source.Links.InstanceId);
	if (!bRemove && (!Source.Links.Braces.IsEmpty() || Source.Parent == TargetIndex
		|| !PartConnected[SelectedIndex] || !PartConnected[TargetIndex]))
	{
		Notify(TEXT("Use a free strut on the connected craft and a different target."), true);
		return false;
	}
	PushUndo();
	if (bRemove)
	{
		Source.Links.Braces.Remove(Target.Links.InstanceId);
		Target.Links.Braces.Remove(Source.Links.InstanceId);
	}
	else { Source.Links.Braces.Add(Target.Links.InstanceId); }
	RefreshCraft();
	Notify(bRemove ? TEXT("Brace removed") : TEXT("Brace attached"));
	return true;
}

static FAutoConsoleCommandWithWorldAndArgs GCosmVabBrace(
	TEXT("CosmVabBrace"), TEXT("Toggle the selected strut's second endpoint by zero-based VAB part index."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		int32 Index = INDEX_NONE;
		if (World && Args.Num() == 1 && LexTryParseString(Index, *Args[0]))
		{
			if (auto* Vab = World->GetSubsystem<UCosmVabSubsystem>()) { Vab->ToggleSelectedBrace(Index); }
		}
	}));

void UCosmVabSubsystem::DuplicateSelected()
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return;
	}
	PushUndo();
	FCosmVabPart Copy = Parts[SelectedIndex];
	Copy.Links = {};
	Copy.Links.InstanceId = FGuid::NewGuid();
	Copy.Transform.AddToTranslation(FVector(200.0, 0.0, 0.0));
	Parts.Add(Copy);
	SelectedIndex = Parts.Num() - 1;
	RefreshCraft();
}

void UCosmVabSubsystem::MoveSelectedStage(int32 Delta)
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return;
	}
	PushUndo();
	const int32 Group = Parts[SelectedIndex].SymmetryGroup;
	const bool bGroup = bLinkSymmetryEdits && Group != INDEX_NONE;
	int32 NewStage = Parts[SelectedIndex].Stage;
	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		if (I != SelectedIndex
			&& (!bGroup || Parts[I].SymmetryGroup != Group))
		{
			continue;
		}
		Parts[I].Stage = FMath::Clamp(Parts[I].Stage + Delta, 0, 7);
		if (I == SelectedIndex)
		{
			NewStage = Parts[I].Stage;
		}
	}
	ActiveStage = NewStage;
	RefreshCraft();
}

void UCosmVabSubsystem::RotateSelected(bool bYaw)
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return;
	}
	FRotator Delta(0.0, 0.0, 0.0);
	if (bYaw)
	{
		Delta.Yaw = 90.0;
	}
	else
	{
		Delta.Pitch = 180.0;
	}
	ApplySelectedTransformDelta(FVector::ZeroVector, Delta);
}

void UCosmVabSubsystem::CollectEditSubtree(
	int32 PrimaryIndex, TArray<int32>& OutIndices) const
{
	OutIndices.Reset();
	if (!Parts.IsValidIndex(PrimaryIndex))
	{
		return;
	}
	TSet<int32> Seen;
	auto AddSubtree = [&](int32 Root)
	{
		TArray<int32> Subtree;
		CosmVabGraph::CollectSubtree(Parts, Root, Subtree);
		for (const int32 Index : Subtree)
		{
			if (Parts.IsValidIndex(Index) && !Seen.Contains(Index))
			{
				Seen.Add(Index);
				OutIndices.Add(Index);
			}
		}
	};
	AddSubtree(PrimaryIndex);
	const int32 Group = Parts[PrimaryIndex].SymmetryGroup;
	if (bLinkSymmetryEdits && Group != INDEX_NONE)
	{
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			if (I != PrimaryIndex && Parts[I].SymmetryGroup == Group)
			{
				AddSubtree(I);
			}
		}
	}
}

FVector UCosmVabSubsystem::MapSymmetryDeltaLocation(
	int32 PrimaryIndex, int32 PeerIndex, const FVector& CraftDelta) const
{
	if (!Parts.IsValidIndex(PrimaryIndex) || !Parts.IsValidIndex(PeerIndex))
	{
		return CraftDelta;
	}
	const FCosmVabPart& Primary = Parts[PrimaryIndex];
	const FCosmVabPart& Peer = Parts[PeerIndex];
	if (Primary.SymmetryGroup == INDEX_NONE
		|| Primary.SymmetryGroup != Peer.SymmetryGroup
		|| Primary.Parent != Peer.Parent)
	{
		return CraftDelta;
	}
	const FQuat ParentQ = Parts.IsValidIndex(Primary.Parent)
		? Parts[Primary.Parent].Transform.GetRotation() : FQuat::Identity;
	FVector LocalDelta = ParentQ.UnrotateVector(CraftDelta);
	if (Primary.SymmetryMode == ECosmVabSymmetryMode::Radial)
	{
		const int32 Count = FMath::Max(Primary.SymmetryCount, 2);
		const float Angle = static_cast<float>(
			2.0 * UE_DOUBLE_PI * (Peer.SymmetryIndex - Primary.SymmetryIndex) / Count);
		LocalDelta = FQuat(FVector::UpVector, Angle).RotateVector(LocalDelta);
	}
	else
	{
		if (Primary.SymmetryMode == ECosmVabSymmetryMode::MirrorX)
		{
			LocalDelta.X = -LocalDelta.X;
		}
		else
		{
			LocalDelta.Y = -LocalDelta.Y;
		}
	}
	return ParentQ.RotateVector(LocalDelta);
}

FQuat UCosmVabSubsystem::MapSymmetryDeltaRotation(
	int32 PrimaryIndex, int32 PeerIndex, const FQuat& CraftDelta) const
{
	if (!Parts.IsValidIndex(PrimaryIndex) || !Parts.IsValidIndex(PeerIndex))
	{
		return CraftDelta;
	}
	const FCosmVabPart& Primary = Parts[PrimaryIndex];
	const FCosmVabPart& Peer = Parts[PeerIndex];
	if (Primary.SymmetryGroup == INDEX_NONE
		|| Primary.SymmetryGroup != Peer.SymmetryGroup
		|| Primary.Parent != Peer.Parent)
	{
		return CraftDelta;
	}
	const FQuat ParentQ = Parts.IsValidIndex(Primary.Parent)
		? Parts[Primary.Parent].Transform.GetRotation() : FQuat::Identity;
	const FQuat LocalDelta = ParentQ.Inverse() * CraftDelta * ParentQ;
	FQuat LocalPeerDelta = LocalDelta;
	if (Primary.SymmetryMode == ECosmVabSymmetryMode::Radial)
	{
		const int32 Count = FMath::Max(Primary.SymmetryCount, 2);
		const float Angle = static_cast<float>(
			2.0 * UE_DOUBLE_PI * (Peer.SymmetryIndex - Primary.SymmetryIndex) / Count);
		const FQuat S(FVector::UpVector, Angle);
		LocalPeerDelta = (S * LocalDelta * S.Inverse()).GetNormalized();
	}
	else
	{
		const float Sx = Primary.SymmetryMode == ECosmVabSymmetryMode::MirrorX ? -1.0f : 1.0f;
		const float Sy = Primary.SymmetryMode == ECosmVabSymmetryMode::MirrorY ? -1.0f : 1.0f;
		FMatrix S = FMatrix::Identity;
		S.M[0][0] = Sx;
		S.M[1][1] = Sy;
		LocalPeerDelta = FQuat(S * LocalDelta.ToMatrix() * S).GetNormalized();
	}
	return (ParentQ * LocalPeerDelta * ParentQ.Inverse()).GetNormalized();
}

void UCosmVabSubsystem::ApplyEditTransforms(
	int32 PrimaryIndex,
	const TArray<int32>& EditSet,
	const TArray<FTransform>& StartTransforms,
	const FVector& DeltaLocationCm,
	const FQuat& DeltaRotationCraft)
{
	if (!Parts.IsValidIndex(PrimaryIndex) || EditSet.IsEmpty()
		|| EditSet.Num() != StartTransforms.Num())
	{
		return;
	}
	TMap<int32, FTransform> StartByIndex;
	StartByIndex.Reserve(EditSet.Num());
	for (int32 I = 0; I < EditSet.Num(); ++I)
	{
		if (Parts.IsValidIndex(EditSet[I]))
		{
			StartByIndex.Add(EditSet[I], StartTransforms[I]);
		}
	}
	TArray<int32> Members;
	Members.Add(PrimaryIndex);
	const int32 Group = Parts[PrimaryIndex].SymmetryGroup;
	if (bLinkSymmetryEdits && Group != INDEX_NONE)
	{
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			if (I != PrimaryIndex && Parts[I].SymmetryGroup == Group
				&& StartByIndex.Contains(I))
			{
				Members.Add(I);
			}
		}
	}
	for (const int32 Member : Members)
	{
		const FTransform* MemberStart = StartByIndex.Find(Member);
		if (!MemberStart)
		{
			continue;
		}
		const FVector MemberDelta = Member == PrimaryIndex
			? DeltaLocationCm
			: MapSymmetryDeltaLocation(PrimaryIndex, Member, DeltaLocationCm);
		const FQuat MemberRot = Member == PrimaryIndex
			? DeltaRotationCraft
			: MapSymmetryDeltaRotation(PrimaryIndex, Member, DeltaRotationCraft);
		const FVector Pivot = MemberStart->GetLocation();
		TArray<int32> Subtree;
		CosmVabGraph::CollectSubtree(Parts, Member, Subtree);
		for (const int32 Index : Subtree)
		{
			const FTransform* Start = StartByIndex.Find(Index);
			if (!Start)
			{
				continue;
			}
			FTransform NewTransform = *Start;
			NewTransform.SetLocation(Pivot + MemberDelta
				+ MemberRot.RotateVector(Start->GetLocation() - Pivot));
			NewTransform.SetRotation(
				(MemberRot * Start->GetRotation()).GetNormalized());
			Parts[Index].Transform = NewTransform;
		}
	}
}

bool UCosmVabSubsystem::ApplySelectedTransformDelta(
	const FVector& DeltaLocationCm, const FRotator& DeltaRotationDeg)
{
	if (!Parts.IsValidIndex(SelectedIndex) || bLaunching
		|| DeltaLocationCm.ContainsNaN()
		|| !FMath::IsFinite(DeltaRotationDeg.Pitch)
		|| !FMath::IsFinite(DeltaRotationDeg.Yaw)
		|| !FMath::IsFinite(DeltaRotationDeg.Roll))
	{
		return false;
	}
	const bool bNoLoc = DeltaLocationCm.IsNearlyZero(1.0e-6);
	const bool bNoRot = FMath::Abs(DeltaRotationDeg.Pitch) < 1.0e-6
		&& FMath::Abs(DeltaRotationDeg.Yaw) < 1.0e-6
		&& FMath::Abs(DeltaRotationDeg.Roll) < 1.0e-6;
	if (bNoLoc && bNoRot)
	{
		return true;
	}
	TArray<int32> EditSet;
	CollectEditSubtree(SelectedIndex, EditSet);
	if (EditSet.IsEmpty())
	{
		return false;
	}
	TArray<FTransform> Starts;
	Starts.Reserve(EditSet.Num());
	for (const int32 Index : EditSet)
	{
		Starts.Add(Parts[Index].Transform);
	}
	PushUndoForEdit();
	ApplyEditTransforms(SelectedIndex, EditSet, Starts,
		DeltaLocationCm, DeltaRotationDeg.Quaternion());
	RefreshCraft();
	return true;
}

double UCosmVabSubsystem::GetSelectedTransformField(ECosmVabTransformField Field) const
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return 0.0;
	}
	const FTransform& Transform = Parts[SelectedIndex].Transform;
	const FVector Loc = Transform.GetLocation();
	const FRotator Rot = Transform.Rotator();
	switch (Field)
	{
	case ECosmVabTransformField::LocationX: return Loc.X;
	case ECosmVabTransformField::LocationY: return Loc.Y;
	case ECosmVabTransformField::LocationZ: return Loc.Z;
	case ECosmVabTransformField::Pitch: return FRotator::NormalizeAxis(Rot.Pitch);
	case ECosmVabTransformField::Yaw: return FRotator::NormalizeAxis(Rot.Yaw);
	case ECosmVabTransformField::Roll: return FRotator::NormalizeAxis(Rot.Roll);
	default: return 0.0;
	}
}

FString UCosmVabSubsystem::GetTransformFieldText(ECosmVabTransformField Field) const
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return TEXT("-");
	}
	const double Value = GetSelectedTransformField(Field);
	const bool bLocation = Field == ECosmVabTransformField::LocationX
		|| Field == ECosmVabTransformField::LocationY
		|| Field == ECosmVabTransformField::LocationZ;
	return bLocation
		? FString::Printf(TEXT("%.2f"), Value)
		: FString::Printf(TEXT("%.1f"), Value);
}

bool UCosmVabSubsystem::SetSelectedTransformField(
	ECosmVabTransformField Field, double Value)
{
	if (!Parts.IsValidIndex(SelectedIndex) || bLaunching)
	{
		Notify(TEXT("Select a placed part before editing Transform."), true);
		return false;
	}
	if (!FMath::IsFinite(Value))
	{
		Notify(TEXT("Transform value must be finite."), true);
		return false;
	}
	const bool bLocation = Field == ECosmVabTransformField::LocationX
		|| Field == ECosmVabTransformField::LocationY
		|| Field == ECosmVabTransformField::LocationZ;
	if (bLocation && FMath::Abs(Value) > 50000.0)
	{
		Notify(TEXT("Location must stay within +/-500 m of the craft origin."), true);
		return false;
	}
	if (!bLocation && FMath::Abs(Value) > 3600.0)
	{
		Notify(TEXT("Rotation must stay within +/-3600 degrees."), true);
		return false;
	}
	const FVector OldLoc = Parts[SelectedIndex].Transform.GetLocation();
	FRotator DeltaRot(0.0, 0.0, 0.0);
	FVector DeltaLoc = FVector::ZeroVector;
	if (bLocation)
	{
		FVector NewLoc = OldLoc;
		if (Field == ECosmVabTransformField::LocationX) { NewLoc.X = Value; }
		else if (Field == ECosmVabTransformField::LocationY) { NewLoc.Y = Value; }
		else { NewLoc.Z = Value; }
		DeltaLoc = NewLoc - OldLoc;
	}
	else
	{
		const double Current = GetSelectedTransformField(Field);
		const double Delta = Value - Current;
		if (Field == ECosmVabTransformField::Pitch) { DeltaRot.Pitch = Delta; }
		else if (Field == ECosmVabTransformField::Yaw) { DeltaRot.Yaw = Delta; }
		else { DeltaRot.Roll = Delta; }
	}
	return ApplySelectedTransformDelta(DeltaLoc, DeltaRot);
}

FString UCosmVabSubsystem::GetTransformLinkSummary() const
{
	if (!bLinkSymmetryEdits)
	{
		return TEXT("LINK OFF: numeric edits touch the selected part only");
	}
	if (Parts.IsValidIndex(SelectedIndex)
		&& Parts[SelectedIndex].SymmetryGroup != INDEX_NONE)
	{
		return TEXT("LINK ON: symmetry group moves/rotates together");
	}
	return TEXT("LINK ON: select a symmetry member to edit its group");
}

void UCosmVabSubsystem::AutoStage()
{
	if (Parts.Num() == 0)
	{
		return;
	}
	PushUndo();
	CosmVabGraph::ApplyReleaseOrder(Parts, &PartConnected);
	RecomputeStats();
	Notify(TEXT("Auto-stage applied from the release sequence."));
}

bool UCosmVabSubsystem::WantSnap() const
{
	return bSnapEnabled && !(FSlateApplication::IsInitialized()
		&& FSlateApplication::Get().GetModifierKeys().IsControlDown());
}

FVector2D UCosmVabSubsystem::AccumulateDrag(const FVector2D& Cursor)
{
	// Integrate only the latest cursor increment so switching precision never teleports the part.
	const bool bFine = FSlateApplication::IsInitialized() && FSlateApplication::Get().GetModifierKeys().IsShiftDown();
	DragOffset += (Cursor - DragCursor) * (bFine ? 0.2 : 1.0);
	DragCursor = Cursor;
	if (bDragSnapActive != WantSnap())
	{
		bDragSnapActive = WantSnap();
		bDragTransformCurrent = false;
	}
	return DragOffset;
}

void UCosmVabSubsystem::SaveDragUndo(const TArray<FTransform>& Original)
{
	// Commit one undo entry only on release. Parent and stage are still unchanged.
	PushUndo();
	for (int32 I = 0; I < GizmoSubtree.Num() && I < Original.Num(); ++I)
	{
		if (Parts.IsValidIndex(GizmoSubtree[I])) { UndoStack.Last()[GizmoSubtree[I]].Transform = Original[I]; }
	}
}

bool UCosmVabSubsystem::CancelActiveEdit()
{
	if (!bInVab || IsAeroLabOpen()) { return false; }
	// RMB (CancelPlacement) is also the orbit button while drawing a fairing;
	// it must stay a pure view action. ESC is routed through PlayMenu::Pause().
	if (Interaction == ECosmVabInteraction::Idle && PendingPartId.IsNone()) { return false; }
	if (Interaction == ECosmVabInteraction::CatalogPress || Interaction == ECosmVabInteraction::CatalogDrag)
	{
		bSuppressCatalogClick = true;
		CancelCatalogDrag();
	}
	else if (Interaction == ECosmVabInteraction::PartDrag || bGizmoDragging)
	{
		const auto& Original = bGizmoDragging ? GizmoStartTransforms : PartDragStartTransforms;
		for (int32 I = 0; I < GizmoSubtree.Num() && I < Original.Num(); ++I)
		{
			if (Parts.IsValidIndex(GizmoSubtree[I])) { Parts[GizmoSubtree[I]].Transform = Original[I]; }
		}
		bGizmoDragging = bGizmoDetached = bGizmoSnapped = bPartDragSnapped = false;
		GizmoMode = ECosmVabGizmoMode::None;
		GizmoSubtree.Reset();
		GizmoStartTransforms.Reset();
		PartDragStartTransforms.Reset();
		RefreshCraft();
	}
	PendingPartId = NAME_None;
	Interaction = ECosmVabInteraction::Idle;
	InteractionHint.Reset();
	Notify(TEXT("Edit cancelled"));
	return true;
}

void UCosmVabSubsystem::CancelPending()
{
	CancelActiveEdit();
}

void UCosmVabSubsystem::NotifyCatalogPressed(FName PartId)
{
	PendingPartId = NAME_None;
	PressPartId = PartId;
	PressPartIndex = INDEX_NONE;
	bSuppressCatalogClick = false;
	Interaction = ECosmVabInteraction::CatalogPress;
	// Slate's cursor position stays live even while a catalog button owns the
	// mouse capture; PlayerController::GetMousePosition does not.
	if (!GetViewportCursorPosition(LastMouse) && PC)
	{
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		if (PC->GetMousePosition(MouseX, MouseY))
		{
			LastMouse = FVector2D(MouseX, MouseY);
		}
	}
	PressStartMouse = LastMouse;
	InteractionHint = TEXT("Move into the bay to drag this part");
	UE_LOG(LogTemp, Display, TEXT("CosmVabDrag: press part=%s"), *PartId.ToString());
}

bool UCosmVabSubsystem::ConsumeCatalogClick()
{
	const bool bSuppress = bSuppressCatalogClick;
	bSuppressCatalogClick = false;
	return bSuppress;
}

FString UCosmVabSubsystem::GetInteractionHint() const
{
	if (!InteractionHint.IsEmpty())
	{
		return InteractionHint;
	}
	switch (Interaction)
	{
	case ECosmVabInteraction::CatalogPress:
		return TEXT("Move the mouse into the bay to start dragging");
	case ECosmVabInteraction::CatalogDrag:
		return TEXT("Release to place: surface contact snaps to the nearest free node");
	case ECosmVabInteraction::PartPress:
		return TEXT("Drag to move this part; release near a node to attach");
	case ECosmVabInteraction::PartDrag:
		return TEXT("Part follows the mouse - release near a node to snap");
	case ECosmVabInteraction::GizmoDrag:
		return TEXT("Axis move / yaw ring active");
	case ECosmVabInteraction::Idle:
	default:
		return TEXT("Drag a catalog part into the bay, or drag a placed part to move it");
	}
}

bool UCosmVabSubsystem::IsScreenInBuildArea(const FVector2D& ScreenPos) const
{
	FVector2D ViewportSize(1600.0, 900.0);
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->GetViewportSize(ViewportSize);
	}
	// ScreenPos is measured in viewport pixels, panel sizes in Slate units.
	FVector2D Canvas = ScreenWidget ? FVector2D(ScreenWidget->GetCachedGeometry().GetLocalSize()) : ViewportSize;
	if (Canvas.X < 1.0 || Canvas.Y < 1.0) { Canvas = ViewportSize; }
	if (ViewportSize.X <= 0.0 || ViewportSize.Y <= 0.0) { return false; }
	const FVector2D Local = ScreenPos * Canvas / ViewportSize;
	return Local.X >= 370.0 && Local.X <= Canvas.X - 392.0
		&& Local.Y >= 58.0 && Local.Y <= Canvas.Y - 170.0;
}

bool UCosmVabSubsystem::GetViewportCursorPosition(FVector2D& OutScreenPos) const
{
	if (!GEngine || !GEngine->GameViewport || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	const TSharedPtr<SViewport> ViewportWidget =
		GEngine->GameViewport->GetGameViewportWidget();
	if (!ViewportWidget.IsValid())
	{
		return false;
	}
	const FGeometry Geometry = ViewportWidget->GetCachedGeometry();
	if (Geometry.GetLocalSize().SizeSquared() < 1.0)
	{
		return false;
	}
	const FVector2D Local = Geometry.AbsoluteToLocal(
		FSlateApplication::Get().GetCursorPos());
	FVector2D ViewportSize(1600.0, 900.0);
	GEngine->GameViewport->GetViewportSize(ViewportSize);
	OutScreenPos = Local * ViewportSize / FVector2D(Geometry.GetLocalSize());
	return OutScreenPos.X >= -1.0 && OutScreenPos.Y >= -1.0
		&& OutScreenPos.X <= ViewportSize.X + 1.0
		&& OutScreenPos.Y <= ViewportSize.Y + 1.0;
}

bool UCosmVabSubsystem::GetMouseRay(
	const FVector2D& ScreenPos, FVector& OutOrigin, FVector& OutDir) const
{
	if (!PC)
	{
		return false;
	}
	return PC->DeprojectScreenPositionToWorld(
		ScreenPos.X, ScreenPos.Y, OutOrigin, OutDir);
}

void UCosmVabSubsystem::BeginCatalogDrag()
{
	if (Interaction != ECosmVabInteraction::CatalogPress)
	{
		return;
	}
	DragPart = CreateCatalogPart(PressPartId);
	if (!DragPart || !Hangar)
	{
		Interaction = ECosmVabInteraction::Idle;
		return;
	}
	Interaction = ECosmVabInteraction::CatalogDrag;
	bSuppressCatalogClick = true;
	CurrentDropTarget = FCosmVabDropTarget();
	InteractionHint = TEXT("Release to place: contact point snaps to a free node");
	DestroyGhostPreview();
	UE_LOG(LogTemp, Display, TEXT("CosmVabDrag: ghost start part=%s"),
		*PressPartId.ToString());

	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	UStaticMesh* Mesh = CosmVesselVisuals::GetPartBaseMesh(*DragPart, nullptr);
	if (!CraftRoot || !Mesh)
	{
		return;
	}
	const int32 GhostCount = SymmetryMode == ECosmVabSymmetryMode::Radial
		? FMath::Clamp(SymmetryCount, 1, MaxAxisCount) : 2;
	for (int32 Index = 0; Index < GhostCount; ++Index)
	{
		UStaticMeshComponent* Ghost = NewObject<UStaticMeshComponent>(
			Hangar, *FString::Printf(TEXT("VabGhost_%d"), Index));
		Ghost->SetMobility(EComponentMobility::Movable);
		Ghost->SetStaticMesh(Mesh);
		Ghost->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Ghost->SetGenerateOverlapEvents(false);
		Ghost->SetCanEverAffectNavigation(false);
		Ghost->SetCastShadow(false);
		Ghost->RegisterComponent();
		Ghost->AttachToComponent(
			CraftRoot, FAttachmentTransformRules::KeepRelativeTransform);
		Ghost->SetVisibility(false);
		UMaterialInstanceDynamic* MID = CosmVesselVisuals::CreateStyleMaterial(
			Ghost, CosmVesselVisuals::EStyle::Emissive,
			CosmVesselVisuals::GetArtColorToken(TEXT("Signal.GhostAttach")));
		if (MID)
		{
			Ghost->SetMaterial(0, MID);
		}
		GhostMeshes.Add(Ghost);
		GhostMaterials.Add(MID);
	}
}

void UCosmVabSubsystem::DestroyGhostPreview()
{
	for (TObjectPtr<UStaticMeshComponent>& Ghost : GhostMeshes)
	{
		if (IsValid(Ghost))
		{
			Ghost->DestroyComponent();
		}
	}
	GhostMeshes.Reset();
	GhostMaterials.Reset();
	LastGhostColor = FLinearColor::Transparent;
	GhostState.Reset();
}

void UCosmVabSubsystem::UpdateGhostPreview(const FCosmVabDropTarget& Target)
{
	if (!DragPart || !Hangar || GhostMeshes.IsEmpty())
	{
		return;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		return;
	}
	TArray<FTransform> Transforms;
	if (Target.bAttach && Parts.IsValidIndex(Target.Parent))
	{
		Transforms = MakeSymmetryTransforms(
			Target.Parent, Target.Side, Target.RadialDir, *DragPart);
	}
	else if (Target.bValid)
	{
		Transforms.Add(Target.Transform);
	}
	FLinearColor Color;
	if (Target.bAttach)
	{
		Color = CosmVesselVisuals::GetArtColorToken(TEXT("Signal.GhostAttach"));
		GhostState = TEXT("attach");
	}
	else if (Target.bValid)
	{
		Color = CosmVesselVisuals::GetArtColorToken(TEXT("Signal.GhostFree"));
		GhostState = TEXT("free");
	}
	else
	{
		Color = CosmVesselVisuals::GetArtColorToken(TEXT("Signal.GhostInvalid"));
		GhostState = TEXT("invalid");
	}
	LastGhostColor = Color;
	for (int32 Index = 0; Index < GhostMeshes.Num(); ++Index)
	{
		UStaticMeshComponent* Ghost = GhostMeshes[Index];
		if (!IsValid(Ghost))
		{
			continue;
		}
		const bool bShow = Transforms.IsValidIndex(Index);
		Ghost->SetVisibility(bShow);
		if (bShow)
		{
			Ghost->SetRelativeTransform(
				CosmVesselVisuals::GetBaseTransform(*DragPart, Transforms[Index]));
			if (GhostMaterials.IsValidIndex(Index) && GhostMaterials[Index])
			{
				GhostMaterials[Index]->SetVectorParameterValue(TEXT("Color"), Color);
			}
		}
	}
	UpdateNodeMarkers();
}

void UCosmVabSubsystem::UpdateInteraction()
{
	if (!PC)
	{
		return;
	}
	const bool bLmbDown = PC->IsInputKeyDown(EKeys::LeftMouseButton)
		|| (FSlateApplication::IsInitialized()
			&& FSlateApplication::Get().GetPressedMouseButtons()
				.Contains(EKeys::LeftMouseButton));
	FVector2D Cursor;
	if (!GetViewportCursorPosition(Cursor))
	{
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		if (!PC->GetMousePosition(MouseX, MouseY))
		{
			if (!bLmbDown && Interaction != ECosmVabInteraction::Idle) { CancelActiveEdit(); }
			return;
		}
		Cursor = FVector2D(MouseX, MouseY);
	}
	LastMouse = Cursor;

	if (Interaction == ECosmVabInteraction::CatalogPress && bLmbDown)
	{
		const double Travel = FVector2D::Distance(LastMouse, PressStartMouse);
		if (Travel > 7.0 && IsScreenInBuildArea(LastMouse))
		{
			BeginCatalogDrag();
		}
	}

	if (Interaction == ECosmVabInteraction::CatalogDrag)
	{
		UpdateCatalogDrag();
		if (!bLmbDown)
		{
			CommitCatalogDrop();
			return;
		}
		return;
	}

	if (Interaction == ECosmVabInteraction::PartPress && bLmbDown)
	{
		if (FVector2D::Distance(LastMouse, PressStartMouse) > 4.0)
		{
			BeginPartDrag();
		}
	}

	if (Interaction == ECosmVabInteraction::PartDrag)
	{
		UpdatePartDrag();
		if (!bLmbDown)
		{
			if (!IsScreenInBuildArea(LastMouse)) { CancelActiveEdit(); return; }
			EndPartDrag();
			return;
		}
		return;
	}

	if (Interaction == ECosmVabInteraction::CatalogPress && !bLmbDown)
	{
		Interaction = ECosmVabInteraction::Idle;
		InteractionHint.Reset();
	}
	if (Interaction == ECosmVabInteraction::PartPress && !bLmbDown)
	{
		Interaction = ECosmVabInteraction::Idle;
		InteractionHint.Reset();
		// Selecting a fairing part keeps the viewport usable: the floating
		// part-options window appears with the "Fairing design / vertical
		// profile" button instead of immediately opening the modal designer.
	}
}

void UCosmVabSubsystem::BeginPartDrag()
{
	if (Interaction != ECosmVabInteraction::PartPress
		|| !Parts.IsValidIndex(PressPartIndex) || !PC || !Hangar)
	{
		Interaction = ECosmVabInteraction::Idle;
		return;
	}
	SelectedIndex = PressPartIndex;
	DragCursor = PressStartMouse;
	DragOffset = FVector2D::ZeroVector;
	bDragSnapActive = WantSnap();
	GizmoSubtree.Reset();
	CollectEditSubtree(SelectedIndex, GizmoSubtree);
	PartDragStartTransforms.Reset();
	for (const int32 Index : GizmoSubtree)
	{
		PartDragStartTransforms.Add(Parts[Index].Transform);
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		Interaction = ECosmVabInteraction::Idle;
		return;
	}
	const FTransform RootTransform = CraftRoot->GetComponentTransform();
	const FVector PartCenter = RootTransform.TransformPosition(
		Parts[SelectedIndex].Transform.GetLocation());
	PartDragPlanePoint = PartCenter;
	PartDragPlaneNormal = PC->PlayerCameraManager
		? PC->PlayerCameraManager->GetCameraRotation().Vector()
		: RootTransform.GetUnitAxis(EAxis::X);
	FVector RayOrigin;
	FVector RayDir;
	if (!GetMouseRay(PressStartMouse, RayOrigin, RayDir))
	{
		Interaction = ECosmVabInteraction::Idle;
		return;
	}
	PartDragStartWorld = FMath::LinePlaneIntersection(
		RayOrigin, RayOrigin + RayDir * 500000.0,
		PartCenter, PartDragPlaneNormal);
	if (PartDragStartWorld.ContainsNaN())
	{
		PartDragStartWorld = PartCenter;
	}
	PartDragSnapParent = INDEX_NONE;
	PartDragSnapAttach = ECosmVabAttach::Root;
	bPartDragMoved = false;
	bDragTransformCurrent = false;
	bPartDragSnapped = false;
	Interaction = ECosmVabInteraction::PartDrag;
	InteractionHint = TEXT("Part follows the mouse - release near a node to snap");
	UE_LOG(LogTemp, Display, TEXT("CosmVabDrag: part-drag index=%d"), SelectedIndex);
}

void UCosmVabSubsystem::UpdatePartDrag()
{
	if (!Parts.IsValidIndex(SelectedIndex) || !Hangar)
	{
		return;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		return;
	}
	const FTransform RootTransform = CraftRoot->GetComponentTransform();
	FVector RayOrigin;
	FVector RayDir;
	if (!GetMouseRay(PressStartMouse + AccumulateDrag(LastMouse), RayOrigin, RayDir))
	{
		return;
	}
	const FVector CurrentWorld = FMath::LinePlaneIntersection(
		RayOrigin, RayOrigin + RayDir * 500000.0,
		PartDragPlanePoint, PartDragPlaneNormal);
	if (CurrentWorld.ContainsNaN())
	{
		return;
	}
	const FVector DeltaWorld = CurrentWorld - PartDragStartWorld;
	const FVector DeltaLocal = RootTransform.InverseTransformVectorNoScale(DeltaWorld);
	if ((!bPartDragMoved && DeltaWorld.SizeSquared() < 0.01)
		|| (bDragTransformCurrent && LastPartDragDelta.Equals(DeltaLocal, 0.0)))
	{
		return;
	}
	bPartDragMoved = true;
	bDragTransformCurrent = true;
	LastPartDragDelta = DeltaLocal;
	ApplyEditTransforms(SelectedIndex, GizmoSubtree, PartDragStartTransforms, DeltaLocal, FQuat::Identity);
	bPartDragSnapped = false;
	PartDragSnapParent = INDEX_NONE;
	if (bDragSnapActive)
	{
		FVector Adjustment;
		int32 ParentIndex = INDEX_NONE;
		ECosmVabAttach Attach = ECosmVabAttach::Root;
		// Keep the capture radius roughly constant on screen as the camera zooms.
		const double Distance = FVector::Dist(RayOrigin, CurrentWorld);
		int32 Width = 0, Height = 0;
		PC->GetViewportSize(Width, Height);
		const double HalfFov = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetFOVAngle() * 0.5 : 45.0;
		const double CmPerPixel = 2.0 * Distance * FMath::Tan(FMath::DegreesToRadians(HalfFov)) / FMath::Max(1, Width);
		const double RadiusCm = FMath::Clamp(32.0 * CmPerPixel, 18.0, 180.0);
		if (FindGizmoSnap(Adjustment, ParentIndex, Attach, GizmoSubtree, RadiusCm))
		{
			ApplyEditTransforms(SelectedIndex, GizmoSubtree, PartDragStartTransforms,
				DeltaLocal + Adjustment, FQuat::Identity);
			PartDragSnapParent = ParentIndex;
			PartDragSnapAttach = Attach;
			bPartDragSnapped = true;
			GizmoSnapPoint = Attach == ECosmVabAttach::Radial ? GetPartCenterLocal(SelectedIndex)
				: GetPartNodeLocal(SelectedIndex, Attach == ECosmVabAttach::Bottom);
		}
	}
	InteractionHint = bPartDragSnapped
		? FString::Printf(TEXT("Attach to %s  |  Ctrl free  |  Esc cancel"), *Parts[PartDragSnapParent].Part->DisplayName.ToString())
		: TEXT("Move  |  Shift fine  |  Ctrl free  |  Esc cancel");
	UpdatePreviewTransforms();
}

void UCosmVabSubsystem::CommitMovedBranch(int32 ParentIndex, ECosmVabAttach Attach)
{
	if (!Parts.IsValidIndex(SelectedIndex)) { return; }
	const bool bAttach = Parts.IsValidIndex(ParentIndex) && Parts[ParentIndex].Part;
	const int32 Group = Parts[SelectedIndex].SymmetryGroup;
	const int32 PreviousParent = Parts[SelectedIndex].Parent;
	for (int32 Index : GizmoSubtree)
	{
		if (!Parts.IsValidIndex(Index)) { continue; }
		auto& Member = Parts[Index];
		if (Index != SelectedIndex && (!bLinkSymmetryEdits || Group == INDEX_NONE
			|| Member.SymmetryGroup != Group || Member.Parent != PreviousParent)) { continue; }
		Member.Parent = bAttach ? ParentIndex : INDEX_NONE;
		Member.ParentAttach = bAttach ? Attach : ECosmVabAttach::Root;
		if (bAttach)
		{
			const auto& Parent = Parts[ParentIndex];
			Member.Stage = Attach == ECosmVabAttach::Top && Parent.Part->bDecoupler
				? FMath::Min(Parent.Stage + 1, 7) : Parent.Stage;
		}
	}
	ActiveStage = Parts[SelectedIndex].Stage;
	if (bAttach)
	{
		Notify(FString::Printf(TEXT("Snapped %s to %s"), *Parts[SelectedIndex].Part->DisplayName.ToString(),
			*Parts[ParentIndex].Part->DisplayName.ToString()));
	}
	else { Notify(TEXT("Moved freely. Use FIT to attach.")); }
}

void UCosmVabSubsystem::EndPartDrag()
{
	if (Interaction != ECosmVabInteraction::PartDrag)
	{
		return;
	}
	if (Parts.IsValidIndex(SelectedIndex) && bPartDragMoved)
	{
		SaveDragUndo(PartDragStartTransforms);
		CommitMovedBranch(PartDragSnapParent, PartDragSnapAttach);
	}
	GizmoSubtree.Reset();
	PartDragStartTransforms.Reset();
	UE_LOG(LogTemp, Display,
		TEXT("CosmVabDrag: part-drag end moved=%d snapped=%d parent=%d"),
		bPartDragMoved ? 1 : 0, bPartDragSnapped ? 1 : 0, PartDragSnapParent);
	bPartDragSnapped = false;
	Interaction = ECosmVabInteraction::Idle;
	InteractionHint.Reset();
	RefreshCraft();
}

void UCosmVabSubsystem::UpdateCatalogDrag()
{
	if (!DragPart)
	{
		CancelCatalogDrag();
		return;
	}
	CurrentDropTarget = FCosmVabDropTarget();
	if (!IsScreenInBuildArea(LastMouse))
	{
		UpdateGhostPreview(CurrentDropTarget);
		InteractionHint = TEXT("Move back into the bay to place the part");
		return;
	}
	if (!ComputeDropTarget(PressPartId, LastMouse, CurrentDropTarget))
	{
		UpdateGhostPreview(CurrentDropTarget);
		InteractionHint = TEXT("No valid placement under the cursor");
		return;
	}
	UpdateGhostPreview(CurrentDropTarget);
	if (CurrentDropTarget.bAttach && Parts.IsValidIndex(CurrentDropTarget.Parent))
	{
		InteractionHint = FString::Printf(
			TEXT("Snap to %s (%s) - release to attach"),
			*Parts[CurrentDropTarget.Parent].Part->DisplayName.ToString(),
			CurrentDropTarget.Side == ECosmVabAttach::Top ? TEXT("top") :
			(CurrentDropTarget.Side == ECosmVabAttach::Bottom
				? TEXT("bottom") : TEXT("radial")));
	}
	else
	{
		InteractionHint = TEXT("Free placement  |  Release to place  |  Esc cancel");
	}
}

void UCosmVabSubsystem::CancelCatalogDrag()
{
	UE_LOG(LogTemp, Display, TEXT("CosmVabDrag: cancelled"));
	DestroyGhostPreview();
	DragPart = nullptr;
	PressPartId = NAME_None;
	CurrentDropTarget = FCosmVabDropTarget();
	Interaction = ECosmVabInteraction::Idle;
	InteractionHint.Reset();
	UpdateVisualHighlights();
}

void UCosmVabSubsystem::CommitDropTarget(const FCosmVabDropTarget& Target)
{
	if (!Target.bValid || !DragPart)
	{
		UE_LOG(LogTemp, Warning, TEXT("CosmVabDrag: commit rejected (invalid target)"));
		return;
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmVabDrag: commit part=%s attach=%d parent=%d side=%d"),
		*PressPartId.ToString(), Target.bAttach ? 1 : 0, Target.Parent,
		static_cast<int32>(Target.Side));
	PushUndo();
	if (Target.bAttach && Parts.IsValidIndex(Target.Parent))
	{
		const int32 NewIndex = AddSymmetricParts(
			DragPart, Target.Parent, Target.Side,
			Target.RadialDir, Target.Stage);
		// Select the last placed copy so the floating panel and the status line
		// describe the part that was actually attached (including axis copies).
		if (Parts.IsValidIndex(NewIndex))
		{
			SelectedIndex = NewIndex;
		}
	}
	else
	{
		PlacePartFree(DragPart, Target.FreeLocalLocation);
	}
	ActiveStage = Parts.IsValidIndex(SelectedIndex)
		? Parts[SelectedIndex].Stage : 0;
	DestroyGhostPreview();
	DragPart = nullptr;
	RefreshCraft();
	if (Target.bAttach && Parts.IsValidIndex(Target.Parent)
		&& Parts.IsValidIndex(SelectedIndex) && Parts[SelectedIndex].Part)
	{
		Notify(FString::Printf(TEXT("Attached %s to %s"),
			*Parts[SelectedIndex].Part->DisplayName.ToString(),
			*Parts[Target.Parent].Part->DisplayName.ToString()));
	}
	else
	{
		Notify(TEXT("Part dropped free (red). Drag it onto a node or press FIT."));
	}
}

void UCosmVabSubsystem::CommitCatalogDrop()
{
	if (CurrentDropTarget.bValid)
	{
		CommitDropTarget(CurrentDropTarget);
	}
	else
	{
		CancelCatalogDrag();
		Notify(TEXT("Drop cancelled: no valid placement."), true);
	}
	PressPartId = NAME_None;
	CurrentDropTarget = FCosmVabDropTarget();
	Interaction = ECosmVabInteraction::Idle;
	InteractionHint.Reset();
}

int32 UCosmVabSubsystem::FindNearestFreeNodeOnPart(
	int32 PartIndex, const FVector& ContactWorld, const UPartDefinition& Child,
	ECosmVabAttach& OutSide, FVector& OutRadialDir,
	FVector& OutNodeWorld, int32 IgnoreGroup) const
{
	OutSide = ECosmVabAttach::Root;
	OutRadialDir = FVector::ZeroVector;
	OutNodeWorld = FVector::ZeroVector;
	if (!Parts.IsValidIndex(PartIndex) || !Parts[PartIndex].Part || !Hangar)
	{
		return INDEX_NONE;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		return INDEX_NONE;
	}
	const FCosmVabPart& Part = Parts[PartIndex];
	const FTransform RootTransform = CraftRoot->GetComponentTransform();
	const FVector LocalContact = RootTransform.InverseTransformPosition(ContactWorld);
	const FVector Center = Part.Transform.GetLocation();
	const FVector Up = Part.Transform.TransformVectorNoScale(FVector(0.0, 0.0, 1.0)).GetSafeNormal();
	const double ParentRadius = GetPartRadiusCm(PartIndex);
	double BestDistance = TNumericLimits<double>::Max();
	ECosmVabAttach BestSide = ECosmVabAttach::Root;
	FVector BestDir = FVector::ZeroVector;
	FVector BestNodeLocal = FVector::ZeroVector;

	auto ConsiderLocal = [&](ECosmVabAttach Side, const FVector& Dir, const FVector& NodeLocal)
	{
		const double Distance = FVector::Dist(NodeLocal, LocalContact);
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			BestSide = Side;
			BestDir = Dir.GetSafeNormal();
			BestNodeLocal = NodeLocal;
		}
	};
	const FVector AxisX = Part.Transform.TransformVectorNoScale(FVector(1.0, 0.0, 0.0));
	if (!IsNodeOccupied(PartIndex, ECosmVabAttach::Top))
	{
		ConsiderLocal(ECosmVabAttach::Top, AxisX, GetPartNodeLocal(PartIndex, true));
	}
	if (!IsNodeOccupied(PartIndex, ECosmVabAttach::Bottom))
	{
		ConsiderLocal(ECosmVabAttach::Bottom, AxisX, GetPartNodeLocal(PartIndex, false));
	}

	// Free-angle side socket: use the actual surface hit direction around the
	// parent axis instead of snapping to four cardinal points.
	const FVector Rel = LocalContact - Center;
	const FVector Radial = Rel - Up * (Rel | Up);
	const FVector Desired = Radial.SizeSquared() > 1.0 ? Radial.GetSafeNormal() : AxisX;
	const bool bCheckAxisCopies = IgnoreGroup == INDEX_NONE;
	const FVector Dir = ResolveFreeRadialDirection(PartIndex, Desired, &Child,
		IgnoreGroup, INDEX_NONE, bCheckAxisCopies);
	if (RadialDirectionFreeForChild(PartIndex, Dir, &Child, IgnoreGroup, INDEX_NONE, bCheckAxisCopies))
	{
		ConsiderLocal(ECosmVabAttach::Radial, Dir, Center + Dir * ParentRadius);
	}
	OutSide = BestSide;
	OutRadialDir = BestDir;
	OutNodeWorld = RootTransform.TransformPosition(BestNodeLocal);
	return BestSide == ECosmVabAttach::Root ? INDEX_NONE : PartIndex;
}

bool UCosmVabSubsystem::ComputeDropTarget(
	FName PartId, const FVector2D& ScreenPos,
	FCosmVabDropTarget& OutTarget)
{
	OutTarget = FCosmVabDropTarget();
	if (!IsScreenInBuildArea(ScreenPos) || !Hangar || !PC)
	{
		return false;
	}
	UPartDefinition* Child = DragPart && DragPart->PartId == PartId ? DragPart.Get() : CreateCatalogPart(PartId);
	if (!Child)
	{
		return false;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		return false;
	}
	const FTransform RootTransform = CraftRoot->GetComponentTransform();
	FVector HitWorld;
	const bool bSnap = WantSnap();
	const int32 HitIndex = bSnap ? FindDropPartIndex(ScreenPos, HitWorld) : INDEX_NONE;
	if (Parts.IsValidIndex(HitIndex))
	{
		ECosmVabAttach Side = ECosmVabAttach::Root;
		FVector Dir = FVector::ZeroVector;
		FVector NodeWorld = FVector::ZeroVector;
		const int32 Parent = FindNearestFreeNodeOnPart(
			HitIndex, HitWorld, *Child, Side, Dir, NodeWorld);
		if (Parts.IsValidIndex(Parent) && Side != ECosmVabAttach::Root)
		{
			OutTarget.bValid = true;
			OutTarget.bAttach = true;
			OutTarget.Parent = Parent;
			OutTarget.Side = Side;
			OutTarget.RadialDir = Dir;
			OutTarget.ContactPoint = NodeWorld;
			OutTarget.Transform = MakeAttachTransform(Parent, Side, Dir, *Child);
			const FCosmVabPart& ParentPart = Parts[Parent];
			OutTarget.Stage = Side == ECosmVabAttach::Top
				&& ParentPart.Part && ParentPart.Part->bDecoupler
				? FMath::Min(ParentPart.Stage + 1, 7) : ParentPart.Stage;
			return true;
		}
	}

	// Fallback: snap to the nearest free node in screen space.
	int32 ParentIndex = INDEX_NONE;
	ECosmVabAttach Side = ECosmVabAttach::Root;
	FVector RadialDir = FVector::ZeroVector;
	if (bSnap && FindNearestFreeNodeForChild(
		ScreenPos, *Child, ParentIndex, Side, RadialDir, VabSnapPixels)
		&& Parts.IsValidIndex(ParentIndex))
	{
		OutTarget.bValid = true;
		OutTarget.bAttach = true;
		OutTarget.Parent = ParentIndex;
		OutTarget.Side = Side;
		OutTarget.RadialDir = RadialDir;
		OutTarget.Transform = MakeAttachTransform(
			ParentIndex, Side, RadialDir, *Child);
		const FVector LocalNode = Side == ECosmVabAttach::Radial
			? GetPartCenterLocal(ParentIndex) + RadialDir * GetPartRadiusCm(ParentIndex)
			: GetPartNodeLocal(ParentIndex, Side == ECosmVabAttach::Top);
		OutTarget.ContactPoint = RootTransform.TransformPosition(LocalNode);
		const FCosmVabPart& ParentPart = Parts[ParentIndex];
		OutTarget.Stage = Side == ECosmVabAttach::Top
			&& ParentPart.Part && ParentPart.Part->bDecoupler
			? FMath::Min(ParentPart.Stage + 1, 7) : ParentPart.Stage;
		return true;
	}

	// Keep the model under the pointer at the depth of the active assembly.
	// A horizontal platform ray can otherwise send a part far behind the stack.
	FVector RayOrigin;
	FVector RayDir;
	if (!GetMouseRay(ScreenPos, RayOrigin, RayDir)) { return false; }
	const FVector PlanePoint = RootTransform.TransformPosition(GetPartCenterLocal(SelectedIndex));
	const FVector PlaneNormal = PC->PlayerCameraManager
		? PC->PlayerCameraManager->GetCameraRotation().Vector() : RayDir;
	const double Denominator = RayDir | PlaneNormal;
	if (FMath::Abs(Denominator) < 1.e-6) { return false; }
	const double Depth = ((PlanePoint - RayOrigin) | PlaneNormal) / Denominator;
	if (!FMath::IsFinite(Depth) || Depth <= 0.0) { return false; }
	const FVector DropWorld = RayOrigin + RayDir * Depth;
	FVector Local = RootTransform.InverseTransformPosition(DropWorld);
	const double Floor = Child->Physics.SizeM.Z * 50.0;
	Local.Z = Parts.IsEmpty() ? Floor : FMath::Clamp(Local.Z, Floor, FMath::Max(Floor, 50000.0));
	Local.X = FMath::Clamp(Local.X, -15000.0, 15000.0);
	Local.Y = FMath::Clamp(Local.Y, -12000.0, 12000.0);
	if (bSnap && FMath::Abs(Local.X) < 25.0) { Local.X = 0.0; }
	if (bSnap && FMath::Abs(Local.Y) < 25.0) { Local.Y = 0.0; }
	OutTarget.bValid = true;
	OutTarget.bAttach = false;
	OutTarget.FreeLocalLocation = Local;
	OutTarget.Transform = FTransform(
		FRotator::ZeroRotator, Local, Child->GetVisualScaleM());
	OutTarget.Stage = ActiveStage;
	return true;
}

bool UCosmVabSubsystem::DropPartAtScreen(
	FName PartId, const FVector2D& ScreenPos)
{
	FCosmVabDropTarget Target;
	if (!ComputeDropTarget(PartId, ScreenPos, Target))
	{
		return false;
	}
	UPartDefinition* Child = CreateCatalogPart(PartId);
	if (!Child)
	{
		return false;
	}
	PushUndo();
	if (Target.bAttach && Parts.IsValidIndex(Target.Parent))
	{
		const int32 NewIndex = AddSymmetricParts(Child, Target.Parent, Target.Side,
			Target.RadialDir, Target.Stage);
		if (Parts.IsValidIndex(NewIndex))
		{
			SelectedIndex = NewIndex;
		}
	}
	else
	{
		PlacePartFree(Child, Target.FreeLocalLocation);
	}
	ActiveStage = Parts.IsValidIndex(SelectedIndex)
		? Parts[SelectedIndex].Stage : 0;
	RefreshCraft();
	Notify(Target.bAttach
		? TEXT("Part attached by drop")
		: TEXT("Part dropped free (red). Drag it onto a node or press FIT."));
	return true;
}

int32 UCosmVabSubsystem::FindDropPartIndex(
	const FVector2D& ScreenPos, FVector& OutHitWorld) const
{
	OutHitWorld = FVector::ZeroVector;
	UWorld* World = GetWorld();
	if (!World || !PC)
	{
		return INDEX_NONE;
	}
	FVector RayOrigin;
	FVector RayDirection;
	if (!PC->DeprojectScreenPositionToWorld(
		ScreenPos.X, ScreenPos.Y, RayOrigin, RayDirection))
	{
		return INDEX_NONE;
	}
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("CosmVabDrop"), false);
	Params.AddIgnoredActor(SourceVessel.Get());
	if (World->LineTraceSingleByChannel(
		Hit, RayOrigin, RayOrigin + RayDirection * 500000.0,
		ECC_Visibility, Params) && Hit.bBlockingHit)
	{
		const int32 Index = GetHitPartIndex(Hit);
		if (Parts.IsValidIndex(Index))
		{
			OutHitWorld = Hit.ImpactPoint;
			return Index;
		}
	}
	return INDEX_NONE;
}

bool UCosmVabSubsystem::FindNearestFreeNode(
	const FVector2D& ScreenPos, int32& OutParent, ECosmVabAttach& OutSide,
	FVector& OutRadialDir, double MaxPixels)
{
	return FindNearestFreeNodeCore(ScreenPos, nullptr, OutParent, OutSide, OutRadialDir, MaxPixels);
}

bool UCosmVabSubsystem::FindNearestFreeNodeForChild(
	const FVector2D& ScreenPos, const UPartDefinition& Child,
	int32& OutParent, ECosmVabAttach& OutSide, FVector& OutRadialDir,
	double MaxPixels)
{
	return FindNearestFreeNodeCore(ScreenPos, &Child, OutParent, OutSide, OutRadialDir, MaxPixels);
}

bool UCosmVabSubsystem::FindNearestFreeNodeCore(
	const FVector2D& ScreenPos, const UPartDefinition* Child,
	int32& OutParent, ECosmVabAttach& OutSide, FVector& OutRadialDir,
	double MaxPixels)
{
	OutParent = INDEX_NONE;
	OutSide = ECosmVabAttach::Root;
	OutRadialDir = FVector::ZeroVector;
	if (!PC || !Hangar || Parts.IsEmpty())
	{
		return false;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		return false;
	}
	const FTransform RootTransform = CraftRoot->GetComponentTransform();
	const ULocalPlayer* Player = PC->GetLocalPlayer();
	FSceneViewProjectionData Projection;
	if (!Player || !Player->ViewportClient
		|| !Player->GetProjectionData(Player->ViewportClient->Viewport, Projection))
	{
		return false;
	}
	const FIntRect ViewRect = Projection.GetConstrainedViewRect();
	const FMatrix ViewProjection = Projection.ComputeViewProjectionMatrix();
	FVector RayOrigin, RayDir;
	if (!GetMouseRay(ScreenPos, RayOrigin, RayDir))
	{
		return false;
	}
	const FVector LocalRayOrigin = RootTransform.InverseTransformPosition(RayOrigin);
	const FVector LocalRayDir = RootTransform.InverseTransformVectorNoScale(RayDir).GetSafeNormal();

	double BestDistanceSquared = FMath::Square(MaxPixels);
	int32 BestParent = INDEX_NONE;
	ECosmVabAttach BestSide = ECosmVabAttach::Root;
	FVector BestDir = FVector::ZeroVector;
	auto Consider = [&](const FVector& LocalNode, int32 ParentIndex,
		ECosmVabAttach Side, const FVector& Dir)
	{
		const FVector World = RootTransform.TransformPosition(LocalNode);
		FVector2D Screen;
		if (!FSceneView::ProjectWorldToScreen(World, ViewRect, ViewProjection, Screen))
		{
			return;
		}
		Screen -= FVector2D(ViewRect.Min);
		if (!PC->PostProcessWorldToScreen(World, Screen, true))
		{
			return;
		}
		const double DistanceSquared = FVector2D::DistSquared(ScreenPos, Screen);
		if (DistanceSquared < BestDistanceSquared)
		{
			BestDistanceSquared = DistanceSquared;
			BestParent = ParentIndex;
			BestSide = Side;
			BestDir = Dir;
		}
	};

	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const FCosmVabPart& Part = Parts[Index];
		if (!Part.Part)
		{
			continue;
		}
		if (!IsNodeOccupied(Index, ECosmVabAttach::Top))
		{
			Consider(CosmVabGraph::GetNodeLocal(Part, true), Index, ECosmVabAttach::Top, FVector::ZeroVector);
		}
		if (!IsNodeOccupied(Index, ECosmVabAttach::Bottom))
		{
			Consider(CosmVabGraph::GetNodeLocal(Part, false), Index, ECosmVabAttach::Bottom, FVector::ZeroVector);
		}
		// Free-angle ring: intersect the cursor ray with the plane through the
		// part centre perpendicular to its stack axis; the radial direction gives
		// a continuous side socket around the whole circumference.
		const FVector Center = Part.Transform.GetLocation();
		const FVector Up = Part.Transform.TransformVectorNoScale(FVector(0.0, 0.0, 1.0)).GetSafeNormal();
		FVector Desired = Part.Transform.TransformVectorNoScale(FVector(1.0, 0.0, 0.0));
		bool bHaveDesired = false;
		const double Denom = LocalRayDir | Up;
		if (FMath::Abs(Denom) > 0.2)
		{
			const double T = ((Center - LocalRayOrigin) | Up) / Denom;
			if (T > 0.0)
			{
				const FVector Hit = LocalRayOrigin + LocalRayDir * T;
				const FVector Radial = (Hit - Center) - Up * ((Hit - Center) | Up);
				if (Radial.SizeSquared() > 1.0)
				{
					Desired = Radial.GetSafeNormal();
					bHaveDesired = true;
				}
			}
		}
		if (!bHaveDesired)
		{
			// Looking almost along the ring plane: the ray/plane intersection is
			// unstable, so aim radially toward the point on the cursor ray
			// closest to the part centre (camera-facing side socket).
			const double AlongRay = (Center - LocalRayOrigin) | LocalRayDir;
			const FVector Closest = LocalRayOrigin + LocalRayDir * AlongRay;
			const FVector Radial = (Closest - Center) - Up * ((Closest - Center) | Up);
			if (Radial.SizeSquared() > 1.0)
			{
				Desired = Radial.GetSafeNormal();
			}
		}
		const FVector Dir = ResolveFreeRadialDirection(Index, Desired, Child,
			INDEX_NONE, INDEX_NONE, true);
		if (RadialDirectionFreeForChild(Index, Dir, Child, INDEX_NONE, INDEX_NONE, true))
		{
			Consider(Center + Dir * GetPartRadiusCm(Index), Index, ECosmVabAttach::Radial, Dir);
		}
	}
	if (BestParent == INDEX_NONE)
	{
		return false;
	}
	OutParent = BestParent;
	OutSide = BestSide;
	OutRadialDir = BestDir;
	return true;
}

bool UCosmVabSubsystem::PlacePartFree(
	UPartDefinition* Child, const FVector& CraftLocalLocation)
{
	if (!Child)
	{
		return false;
	}
	AddPart(Child,
		FTransform(FRotator::ZeroRotator, CraftLocalLocation, Child->GetVisualScaleM()),
		ActiveStage, INDEX_NONE, ECosmVabAttach::Root, INDEX_NONE, 0, 1);
	SelectedIndex = Parts.Num() - 1;
	return true;
}


TArray<FTransform> UCosmVabSubsystem::MakeSymmetryTransforms(
	int32 ParentIndex, ECosmVabAttach Side, const FVector& RadialDir,
	const UPartDefinition& Child) const
{
	TArray<FTransform> Transforms;
	if (!Parts.IsValidIndex(ParentIndex))
	{
		return Transforms;
	}
	const FTransform ParentTransform = Parts[ParentIndex].Transform;
	const FTransform Base = MakeAttachTransform(
		ParentIndex, Side, RadialDir, Child);
	Transforms.Add(Base);

	if (SymmetryCount <= 1 && SymmetryMode == ECosmVabSymmetryMode::Radial)
	{
		return Transforms;
	}

	auto AddUnique = [&Transforms](const FTransform& Transform)
	{
		for (const FTransform& Existing : Transforms)
		{
			if (Existing.GetLocation().Equals(Transform.GetLocation(), 1.0)
				&& Existing.GetRotation().Equals(
					Transform.GetRotation(), 0.001f))
			{
				return;
			}
		}
		Transforms.Add(Transform);
	};

	if (SymmetryMode == ECosmVabSymmetryMode::Radial)
	{
		const int32 Count = FMath::Clamp(SymmetryCount, 1, MaxAxisCount);
		const bool bOnAxis =
			FVector(Base.GetLocation().X - ParentTransform.GetLocation().X,
				Base.GetLocation().Y - ParentTransform.GetLocation().Y, 0.0)
			.SizeSquared() < 1.0;
		if (Side != ECosmVabAttach::Radial && bOnAxis)
		{
			// Axis-symmetric copies of a centered stack part would overlap.
			return Transforms;
		}
		for (int32 Index = 1; Index < Count; ++Index)
		{
			const double Angle = 2.0 * UE_DOUBLE_PI * Index / Count;
			if (Side == ECosmVabAttach::Radial)
			{
				const FVector LocalDir =
					ParentTransform.GetRotation().Inverse().RotateVector(RadialDir);
				const FVector Rotated = FVector(
					FMath::Cos(Angle) * LocalDir.X
						- FMath::Sin(Angle) * LocalDir.Y,
					FMath::Sin(Angle) * LocalDir.X
						+ FMath::Cos(Angle) * LocalDir.Y,
					LocalDir.Z);
				const FVector Dir = ParentTransform.GetRotation().RotateVector(
					Rotated);
				AddUnique(MakeAttachTransform(ParentIndex, Side, Dir, Child));
			}
			else
			{
				AddUnique(RotateTransformAroundParent(
					Base, ParentTransform, Angle));
			}
		}
		return Transforms;
	}

	const bool bMirrorX = SymmetryMode == ECosmVabSymmetryMode::MirrorX;
	const bool bMirrorY = SymmetryMode == ECosmVabSymmetryMode::MirrorY;
	FTransform Mirrored = MirrorTransformAroundParent(Base, ParentTransform, bMirrorX, bMirrorY);
	if (Side == ECosmVabAttach::Radial && Child.Category == EPartCategory::Wing)
	{
		// The generic mirror preserves X and Z, reversing the wing span.
		Mirrored.SetRotation(Mirrored.GetRotation() * FQuat(FVector::UpVector, UE_DOUBLE_PI));
	}
	AddUnique(Mirrored);
	return Transforms;
}

FTransform UCosmVabSubsystem::MirrorTransformAroundParent(
	const FTransform& ChildTransform, const FTransform& ParentTransform,
	bool bMirrorX, bool bMirrorY) const
{
	FVector LocalLocation =
		ParentTransform.InverseTransformPositionNoScale(ChildTransform.GetLocation());
	if (bMirrorX)
	{
		LocalLocation.X = -LocalLocation.X;
	}
	if (bMirrorY)
	{
		LocalLocation.Y = -LocalLocation.Y;
	}

	const FQuat LocalRotation = ParentTransform.GetRotation().Inverse()
		* ChildTransform.GetRotation();
	FVector Forward = LocalRotation.GetForwardVector();
	FVector Up = LocalRotation.GetUpVector();
	if (bMirrorX)
	{
		Forward.X = -Forward.X;
		Up.X = -Up.X;
	}
	if (bMirrorY)
	{
		Forward.Y = -Forward.Y;
		Up.Y = -Up.Y;
	}
	const FQuat MirroredRotation =
		FRotationMatrix::MakeFromXZ(Forward, Up).ToQuat();
	return FTransform(ParentTransform.GetRotation() * MirroredRotation,
		ParentTransform.TransformPositionNoScale(LocalLocation), ChildTransform.GetScale3D());
}

FTransform UCosmVabSubsystem::RotateTransformAroundParent(
	const FTransform& ChildTransform, const FTransform& ParentTransform,
	double AngleRad) const
{
	FVector LocalLocation =
		ParentTransform.InverseTransformPositionNoScale(ChildTransform.GetLocation());
	const FQuat Rotation(FVector::UpVector, AngleRad);
	LocalLocation = Rotation.RotateVector(LocalLocation);
	const FQuat LocalRotation = Rotation
		* (ParentTransform.GetRotation().Inverse()
			* ChildTransform.GetRotation());
	return FTransform(ParentTransform.GetRotation() * LocalRotation,
		ParentTransform.TransformPositionNoScale(LocalLocation), ChildTransform.GetScale3D());
}

int32 UCosmVabSubsystem::AddSymmetricParts(
	UPartDefinition* Child, int32 ParentIndex, ECosmVabAttach Side,
	const FVector& RadialDir, int32 Stage)
{
	if (!Child || !Parts.IsValidIndex(ParentIndex))
	{
		return INDEX_NONE;
	}
	const TArray<FTransform> Transforms = MakeSymmetryTransforms(
		ParentIndex, Side, RadialDir, *Child);
	const int32 Group = Transforms.Num() > 1 ? NextSymmetryGroup++ : INDEX_NONE;
	for (int32 Index = 0; Index < Transforms.Num(); ++Index)
	{
		AddPart(Child, Transforms[Index], Stage, ParentIndex, Side,
			Group, Index, Transforms.Num(), SymmetryMode);
	}
	return Parts.Num() - 1;
}

void UCosmVabSubsystem::SetSymmetryMode(ECosmVabSymmetryMode Mode)
{
	SymmetryMode = Mode;
	if (Mode == ECosmVabSymmetryMode::Radial && SymmetryCount > 1)
	{
		LastAxisCount = SymmetryCount;
	}
	const TCHAR* Label = Mode == ECosmVabSymmetryMode::MirrorX
		? TEXT("MIRROR X")
		: (Mode == ECosmVabSymmetryMode::MirrorY
			? TEXT("MIRROR Y") : TEXT("RADIAL"));
	Notify(FString::Printf(TEXT("Symmetry: %s x%d"), Label, SymmetryCount));
}

void UCosmVabSubsystem::SetAxisEditEnabled(bool bEnabled)
{
	if (bEnabled)
	{
		SymmetryMode = ECosmVabSymmetryMode::Radial;
		SymmetryCount = FMath::Clamp(FMath::Max(LastAxisCount, 2), 2, MaxAxisCount);
		LastAxisCount = SymmetryCount;
		Notify(FString::Printf(TEXT("Axis edit ON: placing x%d symmetric parts around the stack axis"), SymmetryCount));
		return;
	}
	if (SymmetryMode == ECosmVabSymmetryMode::Radial && SymmetryCount > 1)
	{
		LastAxisCount = SymmetryCount;
	}
	SymmetryCount = 1;
	Notify(TEXT("Axis edit OFF: single-part placement"));
}

void UCosmVabSubsystem::SetAxisCount(int32 Count)
{
	SymmetryMode = ECosmVabSymmetryMode::Radial;
	SymmetryCount = FMath::Clamp(Count, 2, MaxAxisCount);
	LastAxisCount = SymmetryCount;
	Notify(FString::Printf(TEXT("Axis edit: x%d symmetric parts around the stack axis"), SymmetryCount));
}

void UCosmVabSubsystem::FitSelectedToNearest()
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		Notify(TEXT("Select a part to fit first."), true);
		return;
	}
	FVector Adjustment;
	int32 ParentIndex = INDEX_NONE;
	ECosmVabAttach Attach = ECosmVabAttach::Root;
	TArray<int32> Subtree;
	CosmVabGraph::CollectSubtree(Parts, SelectedIndex, Subtree);
	if (FindGizmoSnap(Adjustment, ParentIndex, Attach, Subtree, VabFitDistanceCm))
	{
		PushUndo();
		for (const int32 Index : Subtree)
		{
			if (Parts.IsValidIndex(Index))
			{
				Parts[Index].Transform.SetLocation(
					Parts[Index].Transform.GetLocation() + Adjustment);
			}
		}
		Parts[SelectedIndex].Parent = ParentIndex;
		Parts[SelectedIndex].ParentAttach = Attach;
		if (Parts.IsValidIndex(ParentIndex))
		{
			const FCosmVabPart& Parent = Parts[ParentIndex];
			Parts[SelectedIndex].Stage = Attach == ECosmVabAttach::Top
				&& Parent.Part && Parent.Part->bDecoupler
				? FMath::Min(Parent.Stage + 1, 7) : Parent.Stage;
		}
		RefreshCraft();
		Notify(FString::Printf(TEXT("Fitted %s to %s"),
			*Parts[SelectedIndex].Part->DisplayName.ToString(),
			*Parts[ParentIndex].Part->DisplayName.ToString()));
		return;
	}

	// No node in range: at least put the part back on the craft centerline.
	FVector Center = Parts[SelectedIndex].Transform.GetLocation();
	FVector Fitted = Center;
	if (FMath::Abs(Fitted.X) < 80.0) { Fitted.X = 0.0; }
	if (FMath::Abs(Fitted.Y) < 80.0) { Fitted.Y = 0.0; }
	Fitted.Z = FMath::RoundToDouble(Fitted.Z / 10.0) * 10.0;
	if (!Fitted.Equals(Center, 0.5))
	{
		PushUndo();
		const FVector Delta = Fitted - Center;
		for (const int32 Index : Subtree)
		{
			if (Parts.IsValidIndex(Index))
			{
				Parts[Index].Transform.SetLocation(
					Parts[Index].Transform.GetLocation() + Delta);
			}
		}
		RefreshCraft();
		Notify(TEXT("Aligned part to the craft centerline."));
	}
	else
	{
		Notify(TEXT("No attach node within 6 m; move the part closer."), true);
	}
}

bool UCosmVabSubsystem::MoveReleaseToIndex(int32 SourcePart, int32 TargetSlot)
{
	if (!CosmVabGraph::MoveReleaseEvent(
		Parts, SourcePart, TargetSlot, &PartConnected))
	{
		return false;
	}
	SelectedIndex = SourcePart;
	RecomputeStats();
	Notify(FString::Printf(TEXT("Release sequence updated (%d events)"),
		ReleaseEvents.Num()));
	return true;
}

void UCosmVabSubsystem::PushUndo()
{
	UndoStack.Add(Parts);
	if (UndoStack.Num() > 40)
	{
		UndoStack.RemoveAt(0);
	}
	RedoStack.Reset();
}

void UCosmVabSubsystem::PushUndoForEdit()
{
	if (!bFineEditActive)
	{
		PushUndo();
		return;
	}
	if (!bFineEditUndoPushed)
	{
		PushUndo();
		bFineEditUndoPushed = true;
	}
}

void UCosmVabSubsystem::BeginFineEdit()
{
	bFineEditActive = true;
	bFineEditUndoPushed = false;
}

void UCosmVabSubsystem::EndFineEdit()
{
	bFineEditActive = false;
	bFineEditUndoPushed = false;
}

void UCosmVabSubsystem::Undo()
{
	if (UndoStack.Num() == 0)
	{
		return;
	}
	RedoStack.Add(Parts);
	Parts = UndoStack.Pop();
	CloseFairingDesigner();
	SelectedIndex = INDEX_NONE;
	RefreshCraft();
	Notify(TEXT("Undo"));
}

void UCosmVabSubsystem::Redo()
{
	if (RedoStack.Num() == 0)
	{
		return;
	}
	UndoStack.Add(Parts);
	Parts = RedoStack.Pop();
	CloseFairingDesigner();
	SelectedIndex = INDEX_NONE;
	RefreshCraft();
	Notify(TEXT("Redo"));
}

void UCosmVabSubsystem::RefreshCraft()
{
	NormalizeFairingAssemblies();
	UpdateConnectivity();
	RebuildPreview();
	RebuildDetailPreview();
	RecomputeStats();
	UpdateVisualHighlights();
}

void UCosmVabSubsystem::CollectFairingAssembly(int32 StartIndex, TArray<int32>& OutIndices) const
{
	OutIndices.Reset();
	if (!Parts.IsValidIndex(StartIndex) || !CosmFairing::IsFairingPart(Parts[StartIndex].Part))
	{
		return;
	}
	TArray<int32> Queue;
	TSet<int32> Seen;
	Queue.Add(StartIndex);
	Seen.Add(StartIndex);
	for (int32 Head = 0; Head < Queue.Num(); ++Head)
	{
		const int32 Current = Queue[Head];
		OutIndices.Add(Current);
		auto TryAdd = [&](int32 Next)
		{
			if (Parts.IsValidIndex(Next) && !Seen.Contains(Next)
				&& CosmFairing::IsFairingPart(Parts[Next].Part))
			{
				Seen.Add(Next);
				Queue.Add(Next);
			}
		};
		if (Parts[Current].Parent != INDEX_NONE)
		{
			TryAdd(Parts[Current].Parent);
		}
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			if (Parts[I].Parent == Current)
			{
				TryAdd(I);
			}
		}
	}
}

void UCosmVabSubsystem::NormalizeFairingAssemblies()
{
	TArray<bool> Done;
	Done.Init(false, Parts.Num());
	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		if (Done[I] || !CosmFairing::IsFairingPart(Parts[I].Part))
		{
			continue;
		}
		TArray<int32> Assembly;
		CollectFairingAssembly(I, Assembly);
		int32 Canonical = INDEX_NONE;
		bool bHasSection = false;
		for (const int32 Index : Assembly)
		{
			Done[Index] = true;
			if (Canonical == INDEX_NONE && CosmFairing::IsRing(Parts[Index].Part))
			{
				Canonical = Index;
			}
			if (CosmFairing::IsSection(Parts[Index].Part))
			{
				bHasSection = true;
			}
		}
		if (Canonical == INDEX_NONE && !Assembly.IsEmpty())
		{
			Canonical = Assembly[0];
		}
		if (!Parts.IsValidIndex(Canonical))
		{
			continue;
		}
		const int32 Petals = CosmFairing::NormalizePetals(Parts[Canonical].Fairing.Petals);
		for (const int32 Index : Assembly)
		{
			FCosmFairingConfig& Config = Parts[Index].Fairing;
			const bool bWasUnversioned = Config.Version == 0;
			Config.Version = 1;
			Config.Petals = Petals;
			if (CosmFairing::IsRing(Parts[Index].Part))
			{
				if (Config.Profile.Num() >= 2)
				{
					Config.bLegacyShroud = false;
				}
				else if (bHasSection)
				{
					Config.bLegacyShroud = false;
				}
				else if (bWasUnversioned || Config.bLegacyShroud)
				{
					Config.bLegacyShroud = true;
				}
			}
			else
			{
				Config.bLegacyShroud = false;
			}
		}
	}
}

bool UCosmVabSubsystem::IsSelectedFairing() const
{
	return Parts.IsValidIndex(SelectedIndex) && Parts[SelectedIndex].Part
		&& CosmFairing::IsFairingPart(Parts[SelectedIndex].Part);
}

void UCosmVabSubsystem::OpenFairingDesignerForSelected()
{
	OpenFairingDesigner(SelectedIndex);
}

void UCosmVabSubsystem::OpenFairingDesigner(int32 PartIndex)
{
	if (!Parts.IsValidIndex(PartIndex) || !Parts[PartIndex].Part
		|| !CosmFairing::IsFairingPart(Parts[PartIndex].Part))
	{
		return;
	}
	SelectedIndex = PartIndex;
	FairingDesignerPartIndex = PartIndex;
	bFairingDesignerOpen = true;
	if (bFairingDrawActive)
	{
		bFairingDrawActive = false;
		bPrevDrawLmb = false;
		bPrevDrawRmb = false;
		bFairingDrawPlaneValid = false;
		bFairingNavAbsorb = false;
	}
}

void UCosmVabSubsystem::CloseFairingDesigner()
{
	bFairingDesignerOpen = false;
	bFairingDrawActive = false;
	bPrevDrawLmb = false;
	bPrevDrawRmb = false;
	bFairingDrawPlaneValid = false;
	bFairingNavAbsorb = false;
	FairingDesignerPartIndex = INDEX_NONE;
}

int32 UCosmVabSubsystem::GetFairingDesignerPetals() const
{
	int32 Index = FairingDesignerPartIndex;
	if (!Parts.IsValidIndex(Index) || !Parts[Index].Part)
	{
		Index = SelectedIndex;
	}
	if (!Parts.IsValidIndex(Index) || !Parts[Index].Part
		|| !CosmFairing::IsFairingPart(Parts[Index].Part))
	{
		return 2;
	}
	return CosmFairing::NormalizePetals(Parts[Index].Fairing.Petals);
}

bool UCosmVabSubsystem::SetFairingDesignerPetals(int32 Petals)
{
	int32 FairingIndex = FairingDesignerPartIndex;
	if (!Parts.IsValidIndex(FairingIndex) || !Parts[FairingIndex].Part
		|| !CosmFairing::IsFairingPart(Parts[FairingIndex].Part))
	{
		FairingIndex = SelectedIndex;
	}
	if (!Parts.IsValidIndex(FairingIndex) || !CosmFairing::IsFairingPart(Parts[FairingIndex].Part))
	{
		return false;
	}
	FairingDesignerPartIndex = FairingIndex;
	const int32 NewPetals = CosmFairing::NormalizePetals(Petals);
	TArray<int32> Assembly;
	CollectFairingAssembly(FairingIndex, Assembly);
	if (Assembly.IsEmpty())
	{
		return false;
	}
	bool bHasSection = false;
	bool bChanged = false;
	for (const int32 Index : Assembly)
	{
		bHasSection |= CosmFairing::IsSection(Parts[Index].Part);
		bChanged |= Parts[Index].Fairing.Petals != NewPetals;
	}
	if (!bChanged)
	{
		return true;
	}
	PushUndoForEdit();
	for (const int32 Index : Assembly)
	{
		FCosmFairingConfig& Config = Parts[Index].Fairing;
		Config.Version = 1;
		Config.Petals = NewPetals;
		if (CosmFairing::IsRing(Parts[Index].Part))
		{
			if (bHasSection)
			{
				Config.bLegacyShroud = false;
			}
		}
		else
		{
			Config.bLegacyShroud = false;
		}
	}
	RefreshCraft();
	Notify(FString::Printf(TEXT("Fairing stack set to %d petals"), NewPetals));
	return true;
}

FString UCosmVabSubsystem::GetFairingDesignerTitle() const
{
	int32 DesignerIndex = FairingDesignerPartIndex;
	if (!Parts.IsValidIndex(DesignerIndex) || !Parts[DesignerIndex].Part)
	{
		DesignerIndex = SelectedIndex;
	}
	if (!Parts.IsValidIndex(DesignerIndex) || !Parts[DesignerIndex].Part)
	{
		return TEXT("Fairing part is no longer available.");
	}
	TArray<int32> Assembly;
	CollectFairingAssembly(DesignerIndex, Assembly);
	int32 RingIndex = INDEX_NONE;
	for (const int32 Index : Assembly)
	{
		if (CosmFairing::IsRing(Parts[Index].Part)) { RingIndex = Index; break; }
	}
	const FCosmVabPart& Ref = Parts[RingIndex != INDEX_NONE ? RingIndex : DesignerIndex];
	return FString::Printf(TEXT("%s  /  %s"),
		*Ref.Part->DisplayName.ToString(),
		RingIndex != INDEX_NONE ? TEXT("interface ring + stacked shroud") : TEXT("shroud section"));
}

FString UCosmVabSubsystem::GetFairingDesignerSummary() const
{
	int32 DesignerIndex = FairingDesignerPartIndex;
	if (!Parts.IsValidIndex(DesignerIndex) || !Parts[DesignerIndex].Part)
	{
		DesignerIndex = SelectedIndex;
	}
	if (!Parts.IsValidIndex(DesignerIndex) || !Parts[DesignerIndex].Part)
	{
		return TEXT("Fairing part is no longer available.");
	}
	if (const int32 RingPart = FairingProfilePartIndex();
		Parts.IsValidIndex(RingPart) && CosmFairing::HasCustomProfile(Parts[RingPart].Fairing))
	{
		const FCosmFairingConfig& ProfileConfig = Parts[RingPart].Fairing;
		if (const int32 Cursor = ProfileConfig.ProfileCursor; ProfileConfig.Profile.IsValidIndex(Cursor))
		{
			return FString::Printf(
				TEXT("CUSTOM VERTICAL PROFILE  /  %d rings%s\n%s\nSelected ring %d: height %.2f m, radius %.2f m"),
				ProfileConfig.Profile.Num(), ProfileConfig.bProfileClosed ? TEXT(" (closed)") : TEXT(""),
				*GetFairingProfileSummary(), Cursor + 1,
				ProfileConfig.Profile[Cursor].HeightM, ProfileConfig.Profile[Cursor].RadiusM);
		}
		return GetFairingProfileSummary();
	}
	TArray<int32> Assembly;
	CollectFairingAssembly(DesignerIndex, Assembly);
	int32 RingIndex = INDEX_NONE;
	int32 Barrels = 0;
	int32 Noses = 0;
	double RingHeightM = 0.0;
	double RingMassKg = 0.0;
	double BarrelHeightM = 0.0;
	double NoseHeightM = 0.0;
	double SectionMassKg = 0.0;
	double FirstDiameterM = 0.0;
	bool bMixedDiameters = false;
	bool bLegacy = false;
	for (const int32 Index : Assembly)
	{
		const FCosmVabPart& P = Parts[Index];
		if (!P.Part) { continue; }
		const double DiameterM = P.Part->Physics.SizeM.X;
		if (FirstDiameterM <= 0.0) { FirstDiameterM = DiameterM; }
		else if (FMath::Abs(DiameterM - FirstDiameterM) > 0.01) { bMixedDiameters = true; }
		if (CosmFairing::IsRing(P.Part))
		{
			if (RingIndex == INDEX_NONE) { RingIndex = Index; }
			RingHeightM += P.Part->Physics.SizeM.Z;
			RingMassKg += P.Part->Physics.DryMassKg;
			bLegacy |= CosmFairing::IsLegacyShroudActive(P.Part, P.Fairing);
		}
		else if (CosmFairing::IsBarrel(P.Part))
		{
			++Barrels;
			BarrelHeightM += P.Part->Physics.SizeM.Z;
			SectionMassKg += P.Part->Physics.DryMassKg;
		}
		else if (CosmFairing::IsNose(P.Part))
		{
			++Noses;
			NoseHeightM += P.Part->Physics.SizeM.Z;
			SectionMassKg += P.Part->Physics.DryMassKg;
		}
	}
	const int32 Sections = Barrels + Noses;
	const int32 Petals = CosmFairing::NormalizePetals(
		Parts[DesignerIndex].Fairing.Petals);
	FString Text;
	if (Sections > 0)
	{
		const double SectionHeightM = BarrelHeightM + NoseHeightM;
		Text = FString::Printf(
			TEXT("Stacked above the ring: %d barrel, %d nose cone\n")
			TEXT("Shroud height %.2f m  (ring %.2f m + sections %.2f m)\n")
			TEXT("Shroud mass %.0f kg  (sections %.0f kg + ring %.0f kg)\n")
			TEXT("Jettison: %d section(s) x %d petals = %d debris pieces; the interface ring stays"),
			Barrels, Noses, RingHeightM + SectionHeightM, RingHeightM, SectionHeightM,
			SectionMassKg + RingMassKg, SectionMassKg, RingMassKg,
			Sections, Petals, Sections * Petals);
		if (RingIndex == INDEX_NONE)
		{
			Text = FString::Printf(
				TEXT("No interface ring below this stack: add one to trigger jettison.\n%s"), *Text);
		}
	}
	else if (bLegacy && RingIndex != INDEX_NONE)
	{
		float DefaultBarrelM = 0.0f;
		float DefaultNoseM = 0.0f;
		CosmFairing::GetLegacyShroudSectionHeightsM(
			*Parts[RingIndex].Part, DefaultBarrelM, DefaultNoseM);
		Text = FString::Printf(
			TEXT("Legacy default shroud (old craft/save): 1 barrel + 1 nose cone\n")
			TEXT("Shroud height %.2f m  (ring %.2f m + default %.2f m)\n")
			TEXT("Jettison: 2 x %d petals = %d debris pieces; the interface ring stays\n")
			TEXT("Attach a Barrel or Nose Cone to the ring's TOP node to replace the default shroud."),
			RingHeightM + DefaultBarrelM + DefaultNoseM, RingHeightM,
			DefaultBarrelM + DefaultNoseM, Petals, 2 * Petals);
	}
	else
	{
		Text = FString::Printf(
			TEXT("No shroud sections stacked yet.\n")
			TEXT("Ring diameter %.2f m, ring height %.2f m, ring mass %.0f kg\n")
			TEXT("Pick a matching Barrel or Nose Cone in the catalog and attach it to the ring's TOP node (+Z).\n")
			TEXT("New sections inherit the ring's %d-petal design."),
			FirstDiameterM, RingHeightM, RingMassKg, Petals);
	}
	if (bMixedDiameters)
	{
		Text += TEXT("\nWARNING: this stack mixes section diameters; match the ring's diameter.");
	}
	return Text;
}

// ---- per-part editable options / custom vertical fairing profile -----------

int32 UCosmVabSubsystem::FairingProfilePartIndex() const
{
	auto PreferRing = [this](int32 Index) -> int32
	{
		if (!Parts.IsValidIndex(Index) || !Parts[Index].Part || !CosmFairing::IsFairingPart(Parts[Index].Part))
		{
			return INDEX_NONE;
		}
		TArray<int32> Assembly;
		CollectFairingAssembly(Index, Assembly);
		for (const int32 A : Assembly)
		{
			if (CosmFairing::IsRing(Parts[A].Part)) { return A; }
		}
		return Index;
	};
	if (bFairingDesignerOpen)
	{
		if (const int32 Ring = PreferRing(FairingDesignerPartIndex); Ring != INDEX_NONE) { return Ring; }
	}
	return PreferRing(SelectedIndex);
}

bool UCosmVabSubsystem::SelectedHasPartOptions() const
{
	// Every selected part opens the draggable floating editor; type-specific
	// controls appear in addition to the common transform/stage content.
	return Parts.IsValidIndex(SelectedIndex) && Parts[SelectedIndex].Part != nullptr;
}

bool UCosmVabSubsystem::SelectedIsLandingLeg() const
{
	return Parts.IsValidIndex(SelectedIndex) && Parts[SelectedIndex].Part && Parts[SelectedIndex].Part->bLandingLeg;
}

bool UCosmVabSubsystem::SelectedIsEngine() const
{
	return Parts.IsValidIndex(SelectedIndex) && Parts[SelectedIndex].Part && Parts[SelectedIndex].Part->HasEngine();
}

double UCosmVabSubsystem::GetSelectedLegAngleDeg() const
{
	if (!SelectedIsLandingLeg()) { return 0.0; }
	const double Angle = Parts[SelectedIndex].Customization.LegDeployAngleDeg;
	return Angle >= 0.0 ? FMath::Clamp(Angle, 0.0, 75.0) : 0.0;
}

bool UCosmVabSubsystem::SetSelectedLegAngleDeg(double AngleDeg)
{
	if (!SelectedIsLandingLeg()) { return false; }
	const double Clamped = FMath::Clamp(AngleDeg, 0.0, 75.0);
	const double Stored = Clamped <= 0.01 ? -1.0 : Clamped;
	if (Parts[SelectedIndex].Customization.LegDeployAngleDeg == Stored) { return true; }
	PushUndoForEdit();
	Parts[SelectedIndex].Customization.LegDeployAngleDeg = Stored;
	RefreshCraft();
	Notify(FString::Printf(TEXT("Landing leg deploy angle set to %.0f deg"), Clamped));
	return true;
}

bool UCosmVabSubsystem::GetSelectedClosureShroud() const
{
	return SelectedIsEngine() && Parts[SelectedIndex].Customization.bClosureShroud;
}

bool UCosmVabSubsystem::SetSelectedClosureShroud(bool bEnabled)
{
	if (!SelectedIsEngine()) { return false; }
	if (Parts[SelectedIndex].Customization.bClosureShroud == bEnabled) { return true; }
	PushUndoForEdit();
	Parts[SelectedIndex].Customization.bClosureShroud = bEnabled;
	RefreshCraft();
	Notify(bEnabled ? TEXT("Engine closure shroud enabled") : TEXT("Engine closure shroud disabled"));
	return true;
}

double UCosmVabSubsystem::GetSelectedClosureShroudLengthM() const
{
	return SelectedIsEngine() ? FMath::Max(0.0, Parts[SelectedIndex].Customization.ClosureShroudLengthM) : 0.0;
}

bool UCosmVabSubsystem::SetSelectedClosureShroudLengthM(double LengthM)
{
	if (!SelectedIsEngine()) { return false; }
	const double MaxLength = Parts[SelectedIndex].Part ? Parts[SelectedIndex].Part->Physics.SizeM.Z : 10.0;
	// 0 keeps the automatic length derived from the engine size.
	const double Clamped = FMath::Clamp(LengthM, 0.0, MaxLength);
	if (FMath::IsNearlyEqual(Parts[SelectedIndex].Customization.ClosureShroudLengthM, Clamped, 0.001))
	{
		return true;
	}
	PushUndoForEdit();
	Parts[SelectedIndex].Customization.ClosureShroudLengthM = Clamped;
	if (!Parts[SelectedIndex].Customization.bClosureShroud)
	{
		Parts[SelectedIndex].Customization.bClosureShroud = true;
	}
	RefreshCraft();
	Notify(FString::Printf(TEXT("Closure shroud length %.2f m%s"), Clamped,
		Clamped <= 0.01 ? TEXT(" (auto)") : TEXT("")));
	return true;
}

double UCosmVabSubsystem::GetSelectedClosureShroudMaxLengthM() const
{
	return SelectedIsEngine() && Parts.IsValidIndex(SelectedIndex) && Parts[SelectedIndex].Part
		? FMath::Max(Parts[SelectedIndex].Part->Physics.SizeM.Z, 0.05) : 1.0;
}

int32 UCosmVabSubsystem::GetFairingProfileCount() const
{
	const int32 Ring = FairingProfilePartIndex();
	return Parts.IsValidIndex(Ring) ? Parts[Ring].Fairing.Profile.Num() : 0;
}

int32 UCosmVabSubsystem::GetFairingProfileCursor() const
{
	const int32 Ring = FairingProfilePartIndex();
	return Parts.IsValidIndex(Ring) ? Parts[Ring].Fairing.ProfileCursor : -1;
}

bool UCosmVabSubsystem::IsFairingProfileClosed() const
{
	const int32 Ring = FairingProfilePartIndex();
	return Parts.IsValidIndex(Ring) && Parts[Ring].Fairing.bProfileClosed;
}

double UCosmVabSubsystem::GetFairingProfileBaseRadiusM() const
{
	const int32 Ring = FairingProfilePartIndex();
	return Parts.IsValidIndex(Ring) && Parts[Ring].Part ? Parts[Ring].Part->Physics.SizeM.X * 0.5 : 0.0;
}

double UCosmVabSubsystem::GetFairingProfileBaseHeightM() const
{
	const int32 Ring = FairingProfilePartIndex();
	return Parts.IsValidIndex(Ring) && Parts[Ring].Part ? Parts[Ring].Part->Physics.SizeM.Z : 0.0;
}

FString UCosmVabSubsystem::GetFairingProfileSummary() const
{
	const int32 Ring = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(Ring) || !Parts[Ring].Part)
	{
		return TEXT("Vertical profile: select an interface ring to start.");
	}
	const FCosmFairingConfig& Config = Parts[Ring].Fairing;
	if (Config.Profile.Num() < 2)
	{
		return FString::Printf(
			TEXT("Vertical profile: not started.  Ring diameter %.2f m, ring height %.2f m.\n")
			TEXT("Drag in the profile view: vertical = ring height, horizontal = ring radius; drag radius to the axis to close the top."),
			Parts[Ring].Part->Physics.SizeM.X, Parts[Ring].Part->Physics.SizeM.Z);
	}
	return FString::Printf(
		TEXT("Vertical profile: %d rings, %s\nHeight above ring base %.2f m, base radius %.2f m, enclosed volume %.2f m3\nPetals %d (shell splits into %d petals)"),
		Config.Profile.Num(), Config.bProfileClosed ? TEXT("closed on the axis") : TEXT("open"),
		CosmFairing::ProfileTopHeightM(Config), GetFairingProfileBaseRadiusM(),
		CosmFairing::ProfileVolumeM3(Config),
		CosmFairing::NormalizePetals(Config.Petals), CosmFairing::NormalizePetals(Config.Petals));
}

bool UCosmVabSubsystem::SetFairingProfileNode(int32 NodeIndex, double HeightM, double RadiusM, bool bPushUndo)
{
	const int32 Ring = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(Ring) || !Parts[Ring].Part) { return false; }
	FCosmFairingConfig& Config = Parts[Ring].Fairing;
	if (!Config.Profile.IsValidIndex(NodeIndex)) { return false; }
	if (bPushUndo) { PushUndoForEdit(); }
	Config.Profile[NodeIndex].HeightM = HeightM;
	Config.Profile[NodeIndex].RadiusM = RadiusM;
	Config.ProfileCursor = NodeIndex;
	CosmFairing::NormalizeProfile(Config, Parts[Ring].Part->Physics.SizeM.Z, GetFairingProfileBaseRadiusM());
	Config.ProfileCursor = FMath::Clamp(NodeIndex, 0, Config.Profile.Num() - 1);
	RefreshCraft();
	return true;
}

int32 UCosmVabSubsystem::AddFairingProfileNode(double HeightM, double RadiusM)
{
	const int32 Ring = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(Ring) || !Parts[Ring].Part) { return INDEX_NONE; }
	PushUndo();
	FCosmFairingConfig& Config = Parts[Ring].Fairing;
	const double BaseH = GetFairingProfileBaseHeightM();
	const double BaseR = GetFairingProfileBaseRadiusM();
	CosmFairing::StartProfile(Config, BaseH, BaseR);
	FCosmFairingProfileRing Node;
	Node.HeightM = HeightM;
	Node.RadiusM = RadiusM;
	Config.Profile.Add(Node);
	Config.ProfileCursor = Config.Profile.Num() - 1;
	Config.bLegacyShroud = false;
	CosmFairing::NormalizeProfile(Config, BaseH, BaseR);
	// Normalize sorts, so the newly added ring is the one with matching height.
	int32 NewIndex = Config.ProfileCursor;
	for (int32 I = 0; I < Config.Profile.Num(); ++I)
	{
		if (FMath::IsNearlyEqual(Config.Profile[I].HeightM, Node.HeightM, 0.005)) { NewIndex = I; break; }
	}
	Config.ProfileCursor = NewIndex;
	RefreshCraft();
	return NewIndex;
}

bool UCosmVabSubsystem::CloseFairingProfile(bool bPushUndo)
{
	const int32 Ring = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(Ring) || !Parts[Ring].Part) { return false; }
	if (bPushUndo) { PushUndoForEdit(); }
	FCosmFairingConfig& Config = Parts[Ring].Fairing;
	const double BaseH = GetFairingProfileBaseHeightM();
	const double BaseR = GetFairingProfileBaseRadiusM();
	CosmFairing::StartProfile(Config, BaseH, BaseR);
	if (Config.Profile.Num() < 2)
	{
		FCosmFairingProfileRing Top;
		Top.HeightM = Config.Profile[0].HeightM + FMath::Max(0.4, BaseR);
		Top.RadiusM = 0.0;
		Config.Profile.Add(Top);
	}
	Config.bProfileClosed = true;
	Config.Profile.Last().RadiusM = 0.0;
	Config.ProfileCursor = Config.Profile.Num() - 1;
	Config.bLegacyShroud = false;
	CosmFairing::NormalizeProfile(Config, BaseH, BaseR);
	RefreshCraft();
	Notify(FString::Printf(TEXT("Fairing profile closed at %.2f m"), CosmFairing::ProfileTopHeightM(Config)));
	return true;
}

bool UCosmVabSubsystem::ClearFairingProfile()
{
	const int32 Ring = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(Ring) || !Parts[Ring].Part) { return false; }
	if (Parts[Ring].Fairing.Profile.IsEmpty() && !Parts[Ring].Fairing.bProfileClosed) { return true; }
	PushUndoForEdit();
	Parts[Ring].Fairing.Profile.Reset();
	Parts[Ring].Fairing.bProfileClosed = false;
	Parts[Ring].Fairing.ProfileCursor = -1;
	RefreshCraft();
	Notify(TEXT("Fairing profile cleared"));
	return true;
}

const TArray<FCosmFairingProfileRing>& UCosmVabSubsystem::GetFairingProfileRings() const
{
	static const TArray<FCosmFairingProfileRing> Empty;
	const int32 Ring = FairingProfilePartIndex();
	return Parts.IsValidIndex(Ring) ? Parts[Ring].Fairing.Profile : Empty;
}

void UCosmVabSubsystem::SelectFairingProfileNode(int32 NodeIndex)
{
	const int32 Ring = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(Ring)) { return; }
	FCosmFairingConfig& Config = Parts[Ring].Fairing;
	if (Config.Profile.IsEmpty()) { Config.ProfileCursor = -1; return; }
	Config.ProfileCursor = FMath::Clamp(NodeIndex, 0, Config.Profile.Num() - 1);
}

void UCosmVabSubsystem::StepFairingProfileSelection(int32 Delta)
{
	const int32 Ring = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(Ring)) { return; }
	FCosmFairingConfig& Config = Parts[Ring].Fairing;
	if (Config.Profile.IsEmpty()) { Config.ProfileCursor = -1; return; }
	const int32 Count = Config.Profile.Num();
	const int32 Current = FMath::Clamp(Config.ProfileCursor < 0 ? 0 : Config.ProfileCursor, 0, Count - 1);
	Config.ProfileCursor = ((Current + Delta) % Count + Count) % Count;
}

double UCosmVabSubsystem::GetFairingProfileCursorHeightM() const
{
	const int32 Ring = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(Ring)) { return 0.0; }
	const FCosmFairingConfig& Config = Parts[Ring].Fairing;
	return Config.Profile.IsValidIndex(Config.ProfileCursor)
		? Config.Profile[Config.ProfileCursor].HeightM : 0.0;
}

double UCosmVabSubsystem::GetFairingProfileCursorRadiusM() const
{
	const int32 Ring = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(Ring)) { return 0.0; }
	const FCosmFairingConfig& Config = Parts[Ring].Fairing;
	return Config.Profile.IsValidIndex(Config.ProfileCursor)
		? Config.Profile[Config.ProfileCursor].RadiusM : 0.0;
}

bool UCosmVabSubsystem::BeginFairingDrawing()
{
	if (!Parts.IsValidIndex(SelectedIndex) || !Parts[SelectedIndex].Part
		|| !CosmFairing::IsFairingPart(Parts[SelectedIndex].Part))
	{
		Notify(TEXT("Select a fairing part before drawing."), true);
		return false;
	}
	OpenFairingDesigner(SelectedIndex);
	const int32 RingIdx = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(RingIdx) || !Parts[RingIdx].Part)
	{
		return false;
	}
	FCosmFairingConfig& Config = Parts[RingIdx].Fairing;
	const double BaseH = Parts[RingIdx].Part->Physics.SizeM.Z;
	const double BaseR = Parts[RingIdx].Part->Physics.SizeM.X * 0.5;
	PushUndo();
	if (Config.Profile.IsEmpty())
	{
		CosmFairing::StartProfile(Config, BaseH, BaseR);
		FCosmFairingProfileRing Working;
		Working.HeightM = FMath::Max(BaseH, 0.02) + 0.5;
		Working.RadiusM = BaseR;
		Config.Profile.Add(Working);
	}
	else
	{
		FCosmFairingProfileRing Working;
		Working.HeightM = CosmFairing::ProfileTopHeightM(Config) + 0.5;
		const double TopR = Config.Profile.Last().RadiusM;
		Working.RadiusM = TopR > 0.05 ? TopR * 0.9 : BaseR;
		Config.Profile.Add(Working);
	}
	Config.Version = 1;
	Config.bLegacyShroud = false;
	Config.bProfileClosed = false;
	Config.ProfileCursor = Config.Profile.Num() - 1;
	CosmFairing::NormalizeProfile(Config, BaseH, BaseR);
	Config.ProfileCursor = Config.Profile.Num() - 1;
	// Freeze the construction plane once, at the view the user starts from.
	// Camera orbit/pan/zoom afterwards changes only the view, never the shell.
	const FTransform RootT = (Hangar && Hangar->GetCraftRoot())
		? Hangar->GetCraftRoot()->GetComponentTransform() : FTransform::Identity;
	const FTransform PartT = Parts[RingIdx].Transform;
	const FQuat PartWorldRot = RootT.GetRotation() * PartT.GetRotation();
	FairingDrawBottomWorld = RootT.TransformPosition(
		PartT.GetLocation() + PartT.GetRotation().RotateVector(FVector(0.0, 0.0, -BaseH * 50.0)));
	FairingDrawAxisWorld = PartWorldRot.RotateVector(FVector(0.0, 0.0, 1.0)).GetSafeNormal();
	FVector PlaneNormal = PartWorldRot.RotateVector(FVector(0.0, 1.0, 0.0));
	if (PC && PC->PlayerCameraManager)
	{
		PlaneNormal = PC->PlayerCameraManager->GetCameraLocation() - FairingDrawBottomWorld;
		PlaneNormal -= FairingDrawAxisWorld * (PlaneNormal | FairingDrawAxisWorld);
	}
	if (!PlaneNormal.Normalize())
	{
		PlaneNormal = PartWorldRot.RotateVector(FVector(0.0, 1.0, 0.0));
		PlaneNormal -= FairingDrawAxisWorld * (PlaneNormal | FairingDrawAxisWorld);
		if (!PlaneNormal.Normalize())
		{
			PlaneNormal = FVector::CrossProduct(FairingDrawAxisWorld, FVector::ForwardVector).GetSafeNormal();
		}
	}
	FairingDrawPlaneNormalWorld = PlaneNormal;
	bFairingDrawPlaneValid = true;
	bFairingNavAbsorb = false;
	bFairingDrawActive = true;
	bPrevDrawLmb = true; // ignore the mouse-up edge that started the button
	bPrevDrawRmb = true;
	LastDrawCursor = FVector2D(-1.0e6, -1.0e6);
	RefreshCraft();
	Notify(TEXT("Drawing fairing: move pointer = height/radius, LMB = confirm ring, ESC/STOP = finish. Camera stays free (RMB orbit / MMB pan) and never edits the shell."));
	return true;
}

bool UCosmVabSubsystem::ComputeFairingDrawPoint(
	const FVector& RayOrigin, const FVector& RayDir,
	double& OutHeightM, double& OutRadiusM) const
{
	if (!bFairingDrawPlaneValid)
	{
		return false;
	}
	const double Denom = FVector::DotProduct(RayDir, FairingDrawPlaneNormalWorld);
	if (FMath::Abs(Denom) < 1.0e-5)
	{
		return false;
	}
	const double T = FVector::DotProduct(
		FairingDrawBottomWorld - RayOrigin, FairingDrawPlaneNormalWorld) / Denom;
	if (!FMath::IsFinite(T) || T <= 0.0)
	{
		return false;
	}
	const FVector Hit = RayOrigin + RayDir * T;
	const FVector Rel = Hit - FairingDrawBottomWorld;
	const double AlongAxis = FVector::DotProduct(Rel, FairingDrawAxisWorld);
	OutHeightM = AlongAxis * 0.01;
	OutRadiusM = (Rel - FairingDrawAxisWorld * AlongAxis).Size() * 0.01;
	return true;
}

void UCosmVabSubsystem::EndFairingDrawing()
{
	if (!bFairingDrawActive)
	{
		return;
	}
	bFairingDrawActive = false;
	bPrevDrawLmb = false;
	bPrevDrawRmb = false;
	bFairingDrawPlaneValid = false;
	bFairingNavAbsorb = false;
	Notify(TEXT("Fairing drawing finished"));
}

bool UCosmVabSubsystem::ConfirmFairingDrawingRing()
{
	if (!bFairingDrawActive)
	{
		return false;
	}
	const int32 RingIdx = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(RingIdx) || !Parts[RingIdx].Part)
	{
		EndFairingDrawing();
		return false;
	}
	FCosmFairingConfig& Config = Parts[RingIdx].Fairing;
	if (Config.Profile.IsEmpty())
	{
		EndFairingDrawing();
		return false;
	}
	if (Config.bProfileClosed || Config.Profile.Last().RadiusM <= 0.04)
	{
		EndFairingDrawing();
		return true;
	}
	const double BaseH = Parts[RingIdx].Part->Physics.SizeM.Z;
	const double BaseR = Parts[RingIdx].Part->Physics.SizeM.X * 0.5;
	FCosmFairingProfileRing Next;
	Next.HeightM = Config.Profile.Last().HeightM + 0.5;
	Next.RadiusM = FMath::Max(BaseR * 0.15, Config.Profile.Last().RadiusM * 0.9);
	Config.Profile.Add(Next);
	Config.bProfileClosed = false;
	Config.ProfileCursor = Config.Profile.Num() - 1;
	CosmFairing::NormalizeProfile(Config, BaseH, BaseR);
	Config.ProfileCursor = Config.Profile.Num() - 1;
	bPrevDrawLmb = true;
	RefreshCraft();
	Notify(FString::Printf(TEXT("Confirmed fairing ring %d; draw the next ring"), Config.Profile.Num() - 1));
	return true;
}

bool UCosmVabSubsystem::RemoveLastFairingProfileRing()
{
	const int32 RingIdx = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(RingIdx) || !Parts[RingIdx].Part)
	{
		return false;
	}
	FCosmFairingConfig& Config = Parts[RingIdx].Fairing;
	if (Config.Profile.IsEmpty())
	{
		return false;
	}
	PushUndoForEdit();
	Config.Profile.Pop();
	Config.bProfileClosed = false;
	Config.ProfileCursor = Config.Profile.Num() - 1;
	if (Config.Profile.Num() < 2)
	{
		Config.Profile.Reset();
		Config.ProfileCursor = -1;
		if (bFairingDrawActive) { EndFairingDrawing(); }
	}
	RefreshCraft();
	Notify(TEXT("Removed last fairing profile ring"));
	return true;
}

FString UCosmVabSubsystem::GetFairingDrawingHint() const
{
	if (!bFairingDrawActive)
	{
		return TEXT("START DRAWING FAIRING then move the pointer in 3D: vertical = ring height, sideways = radius, axis = close. The construction plane is frozen at start; RMB orbit / MMB pan / wheel zoom keep the camera free and never edit the shell.");
	}
	return TEXT("DRAWING: pointer = height/radius (axis = close) | LMB confirm ring / finish when closed | RMB orbit + MMB pan free (never edits) | ESC or STOP finishes");
}

void UCosmVabSubsystem::UpdateFairingDrawing(float DeltaTime)
{
	(void)DeltaTime;
	if (!bFairingDrawActive)
	{
		return;
	}
	const int32 RingIdx = FairingProfilePartIndex();
	if (!Parts.IsValidIndex(RingIdx) || !Parts[RingIdx].Part || !Hangar || !Hangar->GetCraftRoot() || !PC)
	{
		EndFairingDrawing();
		return;
	}
	FCosmFairingConfig& Config = Parts[RingIdx].Fairing;
	if (Config.Profile.Num() < 2)
	{
		EndFairingDrawing();
		return;
	}
	const double BaseH = Parts[RingIdx].Part->Physics.SizeM.Z;
	const double BaseR = Parts[RingIdx].Part->Physics.SizeM.X * 0.5;
	const int32 WorkIdx = Config.Profile.Num() - 1;
	FVector2D Cursor;
	const bool bCursorValid = GetViewportCursorPosition(Cursor)
		&& IsScreenInBuildArea(Cursor) && !bPointerOverFloatingPanel;
	const bool bLmbDown = PC->IsInputKeyDown(EKeys::LeftMouseButton)
		|| (FSlateApplication::IsInitialized()
			&& FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton));
	const bool bRmbDown = PC->IsInputKeyDown(EKeys::RightMouseButton)
		|| (FSlateApplication::IsInitialized()
			&& FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::RightMouseButton));
	const bool bMmbDown = PC->IsInputKeyDown(EKeys::MiddleMouseButton)
		|| (FSlateApplication::IsInitialized()
			&& FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::MiddleMouseButton));
	const bool bCameraNav = bRmbDown || bMmbDown
		|| (VabPawn && (VabPawn->IsCameraOrbiting() || VabPawn->IsCameraPanning()));
	if (bCameraNav)
	{
		// Orbiting or panning is view-only: absorb the cursor delta so releasing
		// the mouse cannot deform the shell or confirm a ring.
		if (bCursorValid) { LastDrawCursor = Cursor; }
		bPrevDrawLmb = bLmbDown;
		bPrevDrawRmb = bRmbDown;
		bFairingNavAbsorb = true;
		return;
	}
	if (bFairingNavAbsorb)
	{
		// One frame after orbit/pan ends can still carry residual cursor motion;
		// absorb it as well so moving the view never edits the shell.
		if (bCursorValid) { LastDrawCursor = Cursor; }
		bPrevDrawLmb = bLmbDown;
		bPrevDrawRmb = bRmbDown;
		bFairingNavAbsorb = false;
		return;
	}
	// Only reshape when the pointer actually moved. The plane and origin were
	// frozen at BeginFairingDrawing, so camera changes cannot move the shell.
	if (bCursorValid && FVector2D::DistSquared(Cursor, LastDrawCursor) > 0.25)
	{
		LastDrawCursor = Cursor;
		FVector RayOrigin, RayDir;
		double H = 0.0, R = 0.0;
		if (GetMouseRay(Cursor, RayOrigin, RayDir)
			&& ComputeFairingDrawPoint(RayOrigin, RayDir, H, R))
		{
			const double PrevH = Config.Profile.Num() >= 2
				? Config.Profile[Config.Profile.Num() - 2].HeightM : BaseH;
			const double NewH = FMath::Clamp(H, PrevH + 0.04, 60.0);
			R = FMath::Clamp(R, 0.0, BaseR * 4.0);
			const bool bNearAxis = R <= FMath::Max(0.04 * BaseR, 0.03);
			const double NewR = bNearAxis ? 0.0 : R;
			FCosmFairingProfileRing& Work = Config.Profile.Last();
			if (FMath::Abs(Work.HeightM - NewH) > 0.004
				|| FMath::Abs(Work.RadiusM - NewR) > 0.004
				|| Config.bProfileClosed != bNearAxis
				|| Config.ProfileCursor != WorkIdx)
			{
				Work.HeightM = NewH;
				Work.RadiusM = NewR;
				Config.bProfileClosed = bNearAxis;
				Config.ProfileCursor = WorkIdx;
				CosmFairing::NormalizeProfile(Config, BaseH, BaseR);
				Config.ProfileCursor = Config.Profile.Num() - 1;
				RefreshCraft();
			}
		}
	}
	const bool bLmbEdge = bLmbDown && !bPrevDrawLmb;
	bPrevDrawLmb = bLmbDown;
	bPrevDrawRmb = bRmbDown;
	if (bCursorValid && bLmbEdge && !bPointerOverFloatingPanel)
	{
		if (Config.bProfileClosed || Config.Profile.Last().RadiusM <= 0.04)
		{
			EndFairingDrawing();
		}
		else
		{
			ConfirmFairingDrawingRing();
		}
	}
}

FString UCosmVabSubsystem::GetSelectedPartName() const
{
	if (!Parts.IsValidIndex(SelectedIndex) || !Parts[SelectedIndex].Part)
	{
		return FString();
	}
	return Parts[SelectedIndex].Part->DisplayName.ToString();
}

FString UCosmVabSubsystem::GetPartOptionsSummary() const
{
	if (!Parts.IsValidIndex(SelectedIndex) || !Parts[SelectedIndex].Part)
	{
		return FString();
	}
	const UPartDefinition* Part = Parts[SelectedIndex].Part;
	if (CosmFairing::IsFairingPart(Part))
	{
		return GetFairingProfileSummary();
	}
	if (Part->bLandingLeg)
	{
		return FString::Printf(TEXT("Landing leg deploy angle: %.0f deg from -Z (0 = straight).\nThe foot contact and leg visual follow the angle."),
			GetSelectedLegAngleDeg());
	}
	if (Part->HasEngine())
	{
		const double Length = GetSelectedClosureShroudLengthM();
		return FString::Printf(
			TEXT("Engine closure shroud: %s.  Length: %s.\nAdds a procedural boattail collar around the engine top where it joins the stack above."),
			GetSelectedClosureShroud() ? TEXT("ON") : TEXT("OFF"),
			Length > 0.01 ? *FString::Printf(TEXT("%.2f m"), Length) : TEXT("auto"));
	}
	const FCosmVabPart& P = Parts[SelectedIndex];
	const bool bConnected = PartConnected.IsValidIndex(SelectedIndex) ? PartConnected[SelectedIndex] : false;
	return FString::Printf(
		TEXT("%s  |  Stage %d  |  %s\nDry %.2f t  |  %.2f x %.2f x %.2f m\nUse the transform sliders below or drag the part / gizmo in the 3D bay."),
		*Part->DisplayName.ToString(), P.Stage, bConnected ? TEXT("CONNECTED") : TEXT("DETACHED"),
		Part->Physics.DryMassKg / 1000.0,
		Part->Physics.SizeM.X, Part->Physics.SizeM.Y, Part->Physics.SizeM.Z);
}

void UCosmVabSubsystem::ClearPreview()
{
	for (FCosmVabPreviewBatch& Batch : PreviewBatches)
	{
		if (IsValid(Batch.Mesh))
		{
			Batch.Mesh->DestroyComponent();
		}
	}
	PreviewBatches.Reset();
	for (TObjectPtr<UInstancedStaticMeshComponent>& Detail : DetailMeshComponents)
	{
		if (IsValid(Detail))
		{
			Detail->DestroyComponent();
		}
	}
	DetailMeshComponents.Reset();
	PartDetails.Reset();
	DetailPreviewInstanceCount = 0;
	DestroyHighlightComponents();
	PartPreviewInstances.Reset();
	ProjectedNodes.Empty();
	bProjectedNodesValid = false;
}

int32 UCosmVabSubsystem::GetHitPartIndex(const FHitResult& Hit) const
{
	const int32 BatchIndex = PreviewBatches.IndexOfByPredicate([&Hit](const FCosmVabPreviewBatch& Batch)
	{
		return Batch.Mesh.Get() == Hit.GetComponent();
	});
	if (!PreviewBatches.IsValidIndex(BatchIndex))
	{
		return INDEX_NONE;
	}
	const TArray<int32>& Indices = PreviewBatches[BatchIndex].PartIndices;
	return Indices.IsValidIndex(Hit.Item) ? Indices[Hit.Item] : INDEX_NONE;
}

void UCosmVabSubsystem::RebuildPreview()
{
	USceneComponent* CraftRoot = IsValid(Hangar) ? Hangar->GetCraftRoot() : nullptr;
	if (!CraftRoot)
	{
		ClearPreview();
		return;
	}

	using FBatchKey = TTuple<UStaticMesh*, uint8, FLinearColor, UMaterialInterface*>;
	TMap<FBatchKey, int32> Existing;
	TArray<FCosmVabPreviewBatch> Previous = MoveTemp(PreviewBatches);
	for (int32 I = 0; I < Previous.Num(); ++I)
	{
		Existing.Add(FBatchKey(
			Previous[I].Mesh->GetStaticMesh(), Previous[I].Style, Previous[I].Color,
			Previous[I].MaterialOverride.Get()), I);
	}
	TMap<FBatchKey, int32> Current;
	PartPreviewInstances.Reset(Parts.Num());
	PartPreviewInstances.SetNum(Parts.Num());
	for (int32 PartIndex = 0; PartIndex < Parts.Num(); ++PartIndex)
	{
		const FCosmVabPart& P = Parts[PartIndex];
		if (!P.Part)
		{
			continue;
		}
		UStaticMesh* Mesh = CosmVesselVisuals::GetPartBaseMesh(*P.Part, &P.Fairing);
		if (!Mesh)
		{
			continue;
		}

		const bool bConnected = PartConnected.IsValidIndex(PartIndex) && PartConnected[PartIndex];
		const FLinearColor Color = bConnected
			? CosmVesselVisuals::ResolveBaseColor(*P.Part)
			: FLinearColor(0.95f, 0.13f, 0.07f);
		const CosmVesselVisuals::EStyle Style = bConnected
			? CosmVesselVisuals::ResolveBaseStyle(*P.Part)
			: CosmVesselVisuals::EStyle::Painted;
		const uint8 StyleKey = static_cast<uint8>(Style);
		// Authored multi-material hero meshes keep their imported slot-0 material;
		// disconnected parts still turn red through the generated style material.
		UMaterialInterface* MaterialOverride = bConnected
			? P.Part->Visual.Material.LoadSynchronous() : nullptr;
		const FBatchKey Key(Mesh, StyleKey, Color, MaterialOverride);
		int32* BatchIndex = Current.Find(Key);
		if (!BatchIndex)
		{
			BatchIndex = &Current.Add(Key, PreviewBatches.Num());
			FCosmVabPreviewBatch& Batch = PreviewBatches.AddDefaulted_GetRef();
			Batch.Color = Color;
			Batch.Style = StyleKey;
			Batch.MaterialOverride = MaterialOverride;
			if (const int32* Old = Existing.Find(Key))
			{
				Batch.Mesh = Previous[*Old].Mesh;
				Previous[*Old].Mesh = nullptr;
				Batch.Transforms = MoveTemp(Previous[*Old].Transforms);
			}
			else
			{
				Batch.Mesh = NewObject<UInstancedStaticMeshComponent>(Hangar);
				Batch.Mesh->SetMobility(EComponentMobility::Movable);
				Batch.Mesh->SetStaticMesh(Mesh);
				Batch.Mesh->SetCanEverAffectNavigation(false);
				Batch.Mesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
				Batch.Mesh->SetCollisionResponseToAllChannels(ECR_Ignore);
				Batch.Mesh->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
				Batch.Mesh->SetGenerateOverlapEvents(false);
				Batch.Mesh->SetupAttachment(CraftRoot);
				if (MaterialOverride)
				{
					Batch.Mesh->SetMaterial(0, MaterialOverride);
				}
				else if (UMaterialInstanceDynamic* MID = CosmVesselVisuals::CreateStyleMaterial(
					Batch.Mesh, static_cast<CosmVesselVisuals::EStyle>(Style), Color, true))
				{
					Batch.Mesh->SetMaterial(0, MID);
				}
			}
		}
		FCosmVabPreviewBatch& Batch = PreviewBatches[*BatchIndex];
		PartPreviewInstances[PartIndex] = { *BatchIndex, Batch.PartIndices.Add(PartIndex) };
	}

	for (FCosmVabPreviewBatch& Old : Previous)
	{
		if (Old.Mesh)
		{
			Old.Mesh->DestroyComponent();
		}
	}
	for (FCosmVabPreviewBatch& Batch : PreviewBatches)
	{
		const int32 OldCount = Batch.Transforms.Num();
		const int32 Count = Batch.PartIndices.Num();
		if (OldCount > Count)
		{
			TArray<int32> Removed;
			Removed.Reserve(OldCount - Count);
			for (int32 I = OldCount - 1; I >= Count; --I)
			{
				Removed.Add(I);
			}
			Batch.Mesh->RemoveInstances(Removed, true);
		}
		Batch.Transforms.SetNum(Count);
		bool bUpdated = false;
		for (int32 I = 0; I < Count; ++I)
		{
			const FCosmVabPart& P = Parts[Batch.PartIndices[I]];
			const FTransform Transform = CosmVesselVisuals::GetCustomizedBaseTransform(*P.Part, P.Transform, &P.Customization);
			if (I < OldCount && !Batch.Transforms[I].Equals(Transform, 0.0))
			{
				Batch.Mesh->UpdateInstanceTransform(I, Transform, false, false, true);
				bUpdated = true;
			}
			Batch.Transforms[I] = Transform;
		}
		if (Count > OldCount)
		{
			TArray<FTransform> Added(Batch.Transforms.GetData() + OldCount, Count - OldCount);
			Batch.Mesh->AddInstances(Added, false, false, false);
		}
		if (bUpdated)
		{
			Batch.Mesh->MarkRenderStateDirty();
		}
		if (!Batch.Mesh->IsRegistered())
		{
			Batch.Mesh->RegisterComponent();
		}
	}
}

void UCosmVabSubsystem::RebuildDetailPreview()
{
	for (TObjectPtr<UInstancedStaticMeshComponent>& Detail : DetailMeshComponents)
	{
		if (IsValid(Detail))
		{
			Detail->DestroyComponent();
		}
	}
	DetailMeshComponents.Reset();
	DetailPreviewInstanceCount = 0;
	USceneComponent* CraftRoot = IsValid(Hangar) ? Hangar->GetCraftRoot() : nullptr;
	PartDetails.Reset();
	if (!CraftRoot)
	{
		return;
	}

	struct FDetailBatch
	{
		UStaticMesh* Mesh = nullptr;
		CosmVesselVisuals::EStyle Style = CosmVesselVisuals::EStyle::Painted;
		FLinearColor Color = FLinearColor::White;
		TArray<FTransform> Transforms;
	};
	TArray<FDetailBatch> Batches;
	TMap<TTuple<UStaticMesh*, uint8, FLinearColor>, int32> BatchIndexByKey;
	TArray<CosmVesselVisuals::FLayer> Layers;
	for (int32 PartIndex = 0; PartIndex < Parts.Num(); ++PartIndex)
	{
		const FCosmVabPart& P = Parts[PartIndex];
		if (!P.Part || !PartConnected.IsValidIndex(PartIndex) || !PartConnected[PartIndex])
		{
			continue;
		}
		CosmVesselVisuals::ComposePartLayers(*P.Part, P.Transform, Layers, &P.Fairing, &P.Customization);
		for (int32 LayerIndex = 1; LayerIndex < Layers.Num(); ++LayerIndex)
		{
			const CosmVesselVisuals::FLayer& Layer = Layers[LayerIndex];
			if (!Layer.Mesh)
			{
				continue;
			}
			const TTuple<UStaticMesh*, uint8, FLinearColor> Key(
				Layer.Mesh, static_cast<uint8>(Layer.Style), Layer.Color);
			int32* BatchIndex = BatchIndexByKey.Find(Key);
			if (!BatchIndex)
			{
				BatchIndex = &BatchIndexByKey.Add(Key, Batches.Num());
				FDetailBatch& Batch = Batches.AddDefaulted_GetRef();
				Batch.Mesh = Layer.Mesh;
				Batch.Style = Layer.Style;
				Batch.Color = Layer.Color;
			}
			const int32 Instance = Batches[*BatchIndex].Transforms.Add(Layer.Transform);
			const FTransform Pose(P.Transform.GetRotation(), P.Transform.GetLocation());
			PartDetails.Add(PartIndex, FDetailRef{*BatchIndex, Instance, Layer.Transform.GetRelativeTransform(Pose)});
		}
	}
	for (const FDetailBatch& Batch : Batches)
	{
		if (Batch.Transforms.IsEmpty())
		{
			continue;
		}
		UInstancedStaticMeshComponent* Component =
			NewObject<UInstancedStaticMeshComponent>(Hangar);
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetStaticMesh(Batch.Mesh);
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetGenerateOverlapEvents(false);
		Component->SetCanEverAffectNavigation(false);
		Component->SetCastShadow(false);
		Component->SetupAttachment(CraftRoot);
		if (UMaterialInstanceDynamic* MID = CosmVesselVisuals::CreateStyleMaterial(
			Component, Batch.Style, Batch.Color, true))
		{
			Component->SetMaterial(0, MID);
		}
		Component->AddInstances(Batch.Transforms, false, false, false);
		Component->RegisterComponent();
		DetailMeshComponents.Add(Component);
		DetailPreviewInstanceCount += Batch.Transforms.Num();
	}
}

UStaticMeshComponent* UCosmVabSubsystem::EnsureOverlayComponent(
	TArray<TObjectPtr<UStaticMeshComponent>>& Pool, int32 Index,
	const FLinearColor& Color)
{
	if (!IsValid(Hangar) || !Hangar->GetCraftRoot())
	{
		return nullptr;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	while (Pool.Num() <= Index)
	{
		Pool.Add(nullptr);
	}
	UStaticMeshComponent* Component = Pool[Index];
	if (!IsValid(Component) || Component->GetAttachParent() != CraftRoot)
	{
		if (IsValid(Component))
		{
			Component->DestroyComponent();
		}
		Component = NewObject<UStaticMeshComponent>(Hangar);
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetGenerateOverlapEvents(false);
		Component->SetCanEverAffectNavigation(false);
		Component->SetCastShadow(false);
		Component->SetupAttachment(CraftRoot);
		if (UMaterialInstanceDynamic* MID = CosmVesselVisuals::CreateStyleMaterial(
			Component, CosmVesselVisuals::EStyle::Emissive, Color))
		{
			Component->SetMaterial(0, MID);
		}
		Component->RegisterComponent();
		Component->SetVisibility(false);
		Pool[Index] = Component;
	}
	return Component;
}

void UCosmVabSubsystem::EnsureHighlightComponents()
{
	if (!IsValid(Hangar))
	{
		return;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		return;
	}
	auto IsOnRoot = [CraftRoot](const UStaticMeshComponent* Component)
	{
		return IsValid(Component) && Component->GetAttachParent() == CraftRoot;
	};
	auto Configure = [this, CraftRoot](UStaticMeshComponent* Component, const FLinearColor& Color)
	{
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetGenerateOverlapEvents(false);
		Component->SetCanEverAffectNavigation(false);
		Component->SetCastShadow(false);
		Component->SetupAttachment(CraftRoot);
		if (UMaterialInstanceDynamic* MID = CosmVesselVisuals::CreateStyleMaterial(
			Component, CosmVesselVisuals::EStyle::Emissive, Color))
		{
			Component->SetMaterial(0, MID);
		}
		Component->RegisterComponent();
		Component->SetVisibility(false);
	};

	if (!IsOnRoot(SelectionHighlightMesh))
	{
		if (IsValid(SelectionHighlightMesh)) { SelectionHighlightMesh->DestroyComponent(); }
		SelectionHighlightMesh = NewObject<UStaticMeshComponent>(Hangar);
		Configure(SelectionHighlightMesh, CosmVesselVisuals::GetArtColorToken(TEXT("Signal.Select")));
	}
	if (!IsOnRoot(HoverHighlightMesh))
	{
		if (IsValid(HoverHighlightMesh)) { HoverHighlightMesh->DestroyComponent(); }
		HoverHighlightMesh = NewObject<UStaticMeshComponent>(Hangar);
		Configure(HoverHighlightMesh, CosmVesselVisuals::GetArtColorToken(TEXT("Signal.Hover")));
	}
}

void UCosmVabSubsystem::DestroyHighlightComponents()
{
	auto Destroy = [](auto& Component)
	{
		if (IsValid(Component))
		{
			Component->DestroyComponent();
		}
		Component = nullptr;
	};
	Destroy(SelectionHighlightMesh);
	Destroy(HoverHighlightMesh);
	auto DestroyPool = [&Destroy](auto& Pool)
	{
		for (auto& Component : Pool)
		{
			Destroy(Component);
		}
		Pool.Reset();
	};
	DestroyPool(SymmetryHighlightMeshes);
	DestroyPool(NodeMarkerMeshes);
}

void UCosmVabSubsystem::HideVisualHighlights()
{
	if (IsValid(SelectionHighlightMesh)) { SelectionHighlightMesh->SetVisibility(false); }
	if (IsValid(HoverHighlightMesh)) { HoverHighlightMesh->SetVisibility(false); }
	for (TObjectPtr<UStaticMeshComponent>& Component : SymmetryHighlightMeshes)
	{
		if (IsValid(Component)) { Component->SetVisibility(false); }
	}
	for (TObjectPtr<UStaticMeshComponent>& Component : NodeMarkerMeshes)
	{
		if (IsValid(Component)) { Component->SetVisibility(false); }
	}
}

void UCosmVabSubsystem::UpdateVisualHighlights()
{
	if (!IsValid(Hangar) || !Hangar->GetCraftRoot() || Parts.IsEmpty())
	{
		HideVisualHighlights();
		return;
	}
	EnsureHighlightComponents();
	if (!IsValid(SelectionHighlightMesh) || !IsValid(HoverHighlightMesh))
	{
		return;
	}
	auto GetBase = [this](int32 Index, UStaticMesh*& OutMesh, FTransform& OutTransform) -> bool
	{
		if (!Parts.IsValidIndex(Index) || !Parts[Index].Part)
		{
			return false;
		}
		const UPartDefinition& Part = *Parts[Index].Part;
		OutMesh = CosmVesselVisuals::GetPartBaseMesh(Part, &Parts[Index].Fairing);
		if (!OutMesh)
		{
			return false;
		}
		OutTransform = CosmVesselVisuals::GetBaseTransform(Part, Parts[Index].Transform);
		return true;
	};

	UStaticMesh* SelectedMesh = nullptr;
	FTransform SelectedTransform = FTransform::Identity;
	const bool bSelected = GetBase(SelectedIndex, SelectedMesh, SelectedTransform);
	if (bSelected)
	{
		SelectedTransform.SetScale3D(SelectedTransform.GetScale3D() * 1.035);
		SelectionHighlightMesh->SetStaticMesh(SelectedMesh);
		SelectionHighlightMesh->SetRelativeTransform(SelectedTransform);
		SelectionHighlightMesh->SetVisibility(true);
	}
	else
	{
		SelectionHighlightMesh->SetVisibility(false);
	}

	UStaticMesh* HoverMesh = nullptr;
	FTransform HoverTransform = FTransform::Identity;
	if (HoveredIndex != SelectedIndex && GetBase(HoveredIndex, HoverMesh, HoverTransform))
	{
		HoverTransform.SetScale3D(HoverTransform.GetScale3D() * 1.025);
		HoverHighlightMesh->SetStaticMesh(HoverMesh);
		HoverHighlightMesh->SetRelativeTransform(HoverTransform);
		HoverHighlightMesh->SetVisibility(true);
	}
	else
	{
		HoverHighlightMesh->SetVisibility(false);
	}

	int32 UsedSymmetry = 0;
	if (bSelected && Parts.IsValidIndex(SelectedIndex)
		&& Parts[SelectedIndex].SymmetryGroup != INDEX_NONE)
	{
		const int32 Group = Parts[SelectedIndex].SymmetryGroup;
		UStaticMesh* GroupMesh = nullptr;
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			if (Index == SelectedIndex || Parts[Index].SymmetryGroup != Group)
			{
				continue;
			}
			UStaticMesh* Mesh = nullptr;
			FTransform Transform = FTransform::Identity;
			if (!GetBase(Index, Mesh, Transform))
			{
				continue;
			}
			if (!GroupMesh)
			{
				GroupMesh = Mesh;
			}
			if (Mesh != GroupMesh)
			{
				continue;
			}
			Transform.SetScale3D(Transform.GetScale3D() * 1.02);
			UStaticMeshComponent* Component = EnsureOverlayComponent(
				SymmetryHighlightMeshes, UsedSymmetry++,
				CosmVesselVisuals::GetArtColorToken(TEXT("Signal.Symmetry")));
			if (!Component)
			{
				break;
			}
			Component->SetStaticMesh(GroupMesh);
			Component->SetRelativeTransform(Transform);
			Component->SetVisibility(true);
		}
	}
	for (int32 Index = UsedSymmetry; Index < SymmetryHighlightMeshes.Num(); ++Index)
	{
		if (IsValid(SymmetryHighlightMeshes[Index]))
		{
			SymmetryHighlightMeshes[Index]->SetVisibility(false);
		}
	}
	UpdateNodeMarkers();
}

void UCosmVabSubsystem::UpdateNodeMarkers()
{
	if (!IsValid(Hangar) || !Hangar->GetCraftRoot() || Parts.IsEmpty())
	{
		for (TObjectPtr<UStaticMeshComponent>& Component : NodeMarkerMeshes)
		{
			if (IsValid(Component)) { Component->SetVisibility(false); }
		}
		return;
	}
	EnsureHighlightComponents();
	UStaticMesh* SphereMesh = CosmVesselVisuals::LoadShapeMesh(ECosmPartShape::Sphere);
	TArray<FTransform> Markers;
	auto AddFreeNodes = [this, &Markers](int32 Index)
	{
		if (!Parts.IsValidIndex(Index) || !Parts[Index].Part)
		{
			return;
		}
		if (!IsNodeOccupied(Index, ECosmVabAttach::Top))
		{
			Markers.Add(FTransform(FRotator::ZeroRotator,
				GetPartNodeLocal(Index, true), FVector(0.14)));
		}
		if (!IsNodeOccupied(Index, ECosmVabAttach::Bottom))
		{
			Markers.Add(FTransform(FRotator::ZeroRotator,
				GetPartNodeLocal(Index, false), FVector(0.14)));
		}
		// A visible ring of side-attachment markers: lateral snapping is free
		// angle, not restricted to four cardinal points.
		const FVector Center = GetPartCenterLocal(Index);
		const double Radius = GetPartRadiusCm(Index);
		const FQuat Rot = Parts[Index].Transform.GetRotation();
		constexpr int32 RingMarkers = 8;
		for (int32 Step = 0; Step < RingMarkers; ++Step)
		{
			const double Angle = 2.0 * UE_DOUBLE_PI * Step / RingMarkers;
			const FVector Dir = Rot.RotateVector(FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0));
			if (RadialSlotTaken(Index, Dir)) { continue; }
			Markers.Add(FTransform(FRotator::ZeroRotator,
				Center + Dir * Radius, FVector(0.075)));
		}
	};
	if (Parts.IsValidIndex(SelectedIndex))
	{
		AddFreeNodes(SelectedIndex);
	}
	if (Parts.IsValidIndex(HoveredIndex) && HoveredIndex != SelectedIndex)
	{
		AddFreeNodes(HoveredIndex);
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (CurrentDropTarget.bAttach && !CurrentDropTarget.ContactPoint.IsNearlyZero() && CraftRoot)
	{
		const FVector Local = CraftRoot->GetComponentTransform().InverseTransformPosition(
			CurrentDropTarget.ContactPoint);
		Markers.Add(FTransform(FRotator::ZeroRotator, Local, FVector(0.20)));
	}
	int32 UsedMarkers = 0;
	for (const FTransform& Marker : Markers)
	{
		UStaticMeshComponent* Component = EnsureOverlayComponent(
			NodeMarkerMeshes, UsedMarkers++,
			CosmVesselVisuals::GetArtColorToken(TEXT("Signal.Node")));
		if (!Component)
		{
			break;
		}
		Component->SetStaticMesh(SphereMesh);
		Component->SetRelativeTransform(Marker);
		Component->SetVisibility(true);
	}
	for (int32 Index = UsedMarkers; Index < NodeMarkerMeshes.Num(); ++Index)
	{
		if (IsValid(NodeMarkerMeshes[Index]))
		{
			NodeMarkerMeshes[Index]->SetVisibility(false);
		}
	}
}

bool UCosmVabSubsystem::IsSelectionHighlightVisible() const
{
	return IsValid(SelectionHighlightMesh) && SelectionHighlightMesh->IsVisible();
}

bool UCosmVabSubsystem::IsHoverHighlightVisible() const
{
	return IsValid(HoverHighlightMesh) && HoverHighlightMesh->IsVisible();
}

int32 UCosmVabSubsystem::GetNodeMarkerCount() const
{
	int32 Count = 0;
	for (const TObjectPtr<UStaticMeshComponent>& Component : NodeMarkerMeshes)
	{
		if (IsValid(Component) && Component->IsVisible())
		{
			++Count;
		}
	}
	return Count;
}

bool UCosmVabSubsystem::IsGhostPreviewVisible() const
{
	for (const TObjectPtr<UStaticMeshComponent>& Ghost : GhostMeshes)
	{
		if (IsValid(Ghost) && Ghost->IsVisible())
		{
			return true;
		}
	}
	return false;
}

void UCosmVabSubsystem::UpdateConnectivity()
{
	// Fixed targets remain in these cells while a subtree moves. The dragged
	// subtree is excluded from snap queries until the edit is committed.
	bProjectedNodesValid = false;
	SnapGrid.Build(Parts, VabFitDistanceCm);
	TopOccupied.Init(false, Parts.Num());
	BottomOccupied.Init(false, Parts.Num());
	RadialChildren.Reset();
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const auto& Part = Parts[Index];
		if (Parts.IsValidIndex(Part.Parent))
		{
			if (Part.ParentAttach == ECosmVabAttach::Top)
			{
				TopOccupied[Part.Parent] = true;
			}
			else if (Part.ParentAttach == ECosmVabAttach::Bottom)
			{
				BottomOccupied[Part.Parent] = true;
			}
			else if (Part.ParentAttach == ECosmVabAttach::Radial)
			{
				RadialChildren.Add(Part.Parent, Index);
			}
		}
	}
	int32 RootIndex = INDEX_NONE;
	PartConnected = CosmVabGraph::ComputeConnectedParts(Parts, RootIndex);
	ConnectedPartCount = 0;
	for (const bool bConnected : PartConnected)
	{
		ConnectedPartCount += bConnected ? 1 : 0;
	}
}

bool UCosmVabSubsystem::IsPartConnected(int32 Index) const
{
	return PartConnected.IsValidIndex(Index) && PartConnected[Index];
}

void UCosmVabSubsystem::RefreshReleaseEvents()
{
	CosmVabGraph::NormalizeReleaseOrders(Parts, &PartConnected);
	ReleaseEvents = CosmVabGraph::BuildReleaseEvents(Parts, &PartConnected);
	for (const FCosmVabReleaseEvent& Event : ReleaseEvents)
	{
		if (Parts.IsValidIndex(Event.PartIndex))
		{
			Parts[Event.PartIndex].ActionStage = Event.Stage;
		}
	}
}

void UCosmVabSubsystem::RecomputeStats()
{
	RefreshReleaseEvents();
	ValidationErrors.Reset();
	ValidationWarnings.Reset();
	StageInfos.Reset();
	MaxStage = 0;

	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const FCosmVabPart& P = Parts[Index];
		if (!PartConnected[Index])
		{
			continue;
		}
		MaxStage = FMath::Max(MaxStage, P.Stage);
		if (P.Parent < INDEX_NONE || P.Parent >= Parts.Num())
		{
			ValidationErrors.Add(TEXT("A part has an invalid parent link."));
		}
	}

	UVesselDefinition* Def = BuildDefinition(this);
	PreviewDefinition = Def;
	PreviewCost.Reset();
	PreviewDesign.Reset();
	const auto* Game = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	const auto* Career = Game ? Game->GetSubsystem<UCosmCareerSubsystem>() : nullptr;
	if (Def && Career && Career->HasIndustrialLaunch())
	{
		PreviewCost = UCosmCareerSubsystem::ManufacturingCost(*Def);
		PreviewDesign = UCosmCareerSubsystem::DesignKey(*Def);
	}
	Stats = Def ? CosmVesselAssembler::ComputeStats(*Def, 0)
		: FCosmVesselStats();
	AeroPreview = Def ? CosmVesselAero::Preview(*Def) : FCosmStaticStability();

	const int32 StageCount = FMath::Max(
		Stats.StageCount, ConnectedPartCount > 0 ? MaxStage + 1 : 0);
	TArray<int32> StagePartCounts;
	StagePartCounts.Init(0, StageCount);
	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		if (PartConnected[I] && StagePartCounts.IsValidIndex(Parts[I].Stage))
		{
			++StagePartCounts[Parts[I].Stage];
		}
	}
	double Mass = Stats.WetMassKg;
	for (int32 S = 0; S < StageCount; ++S)
	{
		FCosmVabStageInfo Info;
		Info.Stage = S;
		Info.FuelKg = Stats.StageFuelCapacityKg.IsValidIndex(S)
			? Stats.StageFuelCapacityKg[S] : 0.0;
		Info.DryMassKg = Stats.StageDryMassKg.IsValidIndex(S)
			? Stats.StageDryMassKg[S] : 0.0;
		Info.ThrustN = Stats.StageThrustN.IsValidIndex(S)
			? Stats.StageThrustN[S] : 0.0;
		Info.IspSec = Stats.StageIspSec.IsValidIndex(S)
			? Stats.StageIspSec[S] : 0.0;
		Info.PartCount = StagePartCounts[S];
		Info.WetMassKg = Mass;
		Info.TWR = Mass > 0.0
			? Info.ThrustN / (Mass * VabG0) : 0.0;
		const double M1 = FMath::Max(Mass - Info.FuelKg, 1.0);
		Info.DeltaVMps = Info.IspSec > 0.0 && Mass > M1
			? Info.IspSec * VabG0 * FMath::Loge(Mass / M1) : 0.0;
		Mass = FMath::Max(M1 - Info.DryMassKg, 1.0);
		StageInfos.Add(Info);
	}

	if (Parts.Num() == 0)
	{
		ValidationErrors.Add(TEXT("The craft is empty."));
		return;
	}

	int32 CommandParts = 0;
	int32 Engines = 0;
	int32 Decouplers = 0;
	int32 DetachedParts = 0;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const FCosmVabPart& P = Parts[Index];
		if (!P.Part)
		{
			continue;
		}
		if (!PartConnected[Index])
		{
			++DetachedParts;
			continue;
		}
		CommandParts += P.Part->bIsCommand ? 1 : 0;
		Engines += P.Part->HasEngine() ? 1 : 0;
		Decouplers += (P.Part->bDecoupler || P.Part->bFairing) ? 1 : 0;
	}
	if (DetachedParts > 0)
	{
		ValidationWarnings.Add(FString::Printf(
			TEXT("%d detached part(s) are not connected and will not launch. Snap or FIT them to the craft."),
			DetachedParts));
	}
	if (ConnectedPartCount == 0)
	{
		ValidationErrors.Add(TEXT("No connected rocket parts: drag a part onto a node."));
		return;
	}
	if (CommandParts == 0)
	{
		ValidationErrors.Add(TEXT("No command pod or probe core."));
	}
	if (Engines == 0)
	{
		ValidationErrors.Add(TEXT("No engine."));
	}
	if (StageInfos.Num() > 0 && StageInfos[0].TWR < 1.0)
	{
		ValidationErrors.Add(FString::Printf(
			TEXT("Stage 0 TWR %.2f is below 1.0."), StageInfos[0].TWR));
	}
	if (Stats.DeltaVMps > 0.0 && Stats.DeltaVMps < 4230.0)
	{
		ValidationWarnings.Add(FString::Printf(
			TEXT("Total dV %.0f m/s is below the 200 km orbit requirement (~4,230 m/s)."),
			Stats.DeltaVMps));
	}
	if (MaxStage > 0 && Decouplers == 0)
	{
		ValidationWarnings.Add(TEXT("Multiple stages but no decoupler."));
	}
	if (ConnectedPartCount > 0 && MaxStage == 0 && Decouplers == 0)
	{
		ValidationWarnings.Add(TEXT("Single-stage craft; no separation."));
	}
}

UVesselDefinition* UCosmVabSubsystem::BuildDefinition(UObject* Outer) const
{
	if (!Outer)
	{
		return nullptr;
	}
	UVesselDefinition* Def = NewObject<UVesselDefinition>(Outer);
	if (!Def)
	{
		return nullptr;
	}
	Def->Parts.Reserve(ConnectedPartCount);
	TMap<FName, UPartDefinition*> StockDefinitions;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const FCosmVabPart& P = Parts[Index];
		if (!P.Part || !PartConnected[Index])
		{
			continue;
		}
		// Fuel, staging and transforms are instance state. Repeated stock parts
		// can share the same immutable definition under this vessel recipe.
		UPartDefinition** StockPart = StockDefinitions.Find(P.PartId);
		if (!StockPart)
		{
			StockPart = &StockDefinitions.Add(P.PartId, CosmPartCatalog::CreatePart(Def, P.PartId));
		}
		FCosmVesselPartInstance& Inst = Def->Parts.AddDefaulted_GetRef();
		Inst.Part = *StockPart ? *StockPart : P.Part.Get();
		Inst.Stage = P.Stage;
		Inst.RelTransform = P.Transform;
		Inst.Fairing = P.Fairing;
		Inst.Customization = P.Customization;
		Inst.Links = P.Links;
		Inst.Links.ParentId = Parts.IsValidIndex(P.Parent) ? Parts[P.Parent].Links.InstanceId : FGuid();
		Inst.Links.ParentAttach = static_cast<uint8>(P.ParentAttach);
	}
	CosmStructure::PruneLinks(*Def);
	return Def;
}

void UCosmVabSubsystem::ApplyCraftToVessel()
{
	COSM_ARCH_SCOPE_CAT(TEXT("ApplyCraftToVessel"), TEXT("VAB"));
	if (!SourceVessel)
	{
		return;
	}
	UpdateConnectivity();
	UVesselDefinition* Def = BuildDefinition(SourceVessel);
	if (Def)
	{
		SourceVessel->ApplyCraftDefinition(Def);
	}
}

bool UCosmVabSubsystem::ProjectAeroMarker(bool bPressure, FVector2D& UV) const
{
	if (!PC || !Hangar || !Hangar->GetCraftRoot() || ConnectedPartCount <= 0
		|| (bPressure && !AeroPreview.bHasPressure)) { return false; }
	const FVector LocalM = bPressure ? AeroPreview.PressureM : AeroPreview.CenterM;
	const FVector WorldCm = Hangar->GetCraftRoot()->GetComponentTransform().TransformPosition(LocalM * 100.0);
	int32 W = 0, H = 0;
	PC->GetViewportSize(W, H);
	if (W <= 0 || H <= 0 || !PC->ProjectWorldLocationToScreen(WorldCm, UV)) { return false; }
	UV /= FVector2D(W, H);
	return true;
}

FString UCosmVabSubsystem::GetSummary() const
{
	if (Parts.Num() == 0)
	{
		return TEXT("No craft\nPick a part from the catalog.");
	}
	const int32 Detached = Parts.Num() - ConnectedPartCount;
	FString DetachedLine;
	if (Detached > 0)
	{
		DetachedLine = FString::Printf(
			TEXT("\n%d DETACHED (not counted)"), Detached);
	}
	return FString::Printf(
		TEXT("%s\n%d parts   %d stages\nwet %.0f kg   dry %.0f kg\nthrust %.0f kN   TWR %.2f\ndV %.0f m/s%s"),
		*CraftName, ConnectedPartCount,
		FMath::Max(Stats.StageCount, MaxStage + 1),
		Stats.WetMassKg, Stats.DryMassKg,
		Stats.MaxThrustN / 1000.0, Stats.LaunchTWR, Stats.DeltaVMps,
		*DetachedLine);
}

FString UCosmVabSubsystem::GetSelectedText() const
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return TEXT("No part selected.\nClick a part in the 3D view,\nor pick one in the catalog.");
	}
	const FCosmVabPart& P = Parts[SelectedIndex];
	if (!P.Part)
	{
		return TEXT("Invalid part.");
	}
	FString ParentText = P.Parent == INDEX_NONE
		? TEXT("root") : FString::Printf(TEXT("#%d"), P.Parent);
	FString SymText = P.SymmetryGroup == INDEX_NONE
		? TEXT("-") : FString::Printf(TEXT("%d/%d"),
			P.SymmetryIndex + 1, P.SymmetryCount);
	const bool bConnected = IsPartConnected(SelectedIndex);
	FString LinkText = bConnected
		? TEXT("CONNECTED")
		: TEXT("DETACHED - not counted");
	if (P.Part->bStrut)
	{
		const int32 Target = Parts.IndexOfByPredicate([&P](const FCosmVabPart& Candidate)
		{
			return P.Links.Braces.Contains(Candidate.Links.InstanceId)
				|| Candidate.Links.Braces.Contains(P.Links.InstanceId);
		});
		LinkText += Target == INDEX_NONE ? TEXT("   CosmVabBrace <index>")
			: FString::Printf(TEXT("   brace to #%d"), Target);
	}
	if (CosmVabGraph::IsReleaseEvent(P))
	{
		LinkText += FString::Printf(TEXT("   release %d (action stage %d)"),
			P.ReleaseOrder, P.ActionStage);
	}
	if (CosmFairing::IsFairingPart(P.Part))
	{
		if (CosmFairing::IsRing(P.Part))
		{
			LinkText += FString::Printf(TEXT("\nFairing ring: %d petals%s"),
				CosmFairing::NormalizePetals(P.Fairing.Petals),
				CosmFairing::IsLegacyShroudActive(P.Part, P.Fairing)
					? TEXT("   legacy default shroud") : TEXT(""));
		}
		else
		{
			LinkText += FString::Printf(TEXT("\nFairing %s: %d petals (click to design)"),
				CosmFairing::IsNose(P.Part) ? TEXT("nose") : TEXT("barrel"),
				CosmFairing::NormalizePetals(P.Fairing.Petals));
		}
	}
	return FString::Printf(
		TEXT("#%d %s\n%s\n%.2f t dry   %.0f kg fuel\n%.0f kN   Isp %.0f s\n%.2f x %.2f x %.2f m\nstage %d   sym %s   parent %s\n%s"),
		SelectedIndex, *P.Part->DisplayName.ToString(),
		*CategoryName(P.Part->Category),
		P.Part->DryMassKg / 1000.0,
		P.Part->Tank.CapacityKg,
		P.Part->Engine.MaxThrustN / 1000.0,
		P.Part->Engine.IspSec,
		P.Part->Physics.SizeM.X, P.Part->Physics.SizeM.Y, P.Part->Physics.SizeM.Z,
		P.Stage, *SymText, *ParentText, *LinkText);
}

FString UCosmVabSubsystem::GetStageSummary(int32 Stage) const
{
	if (!StageInfos.IsValidIndex(Stage))
	{
		return FString();
	}
	const FCosmVabStageInfo& S = StageInfos[Stage];
	return FString::Printf(
		TEXT("STAGE %d\n%d parts   %.1f t\n%.0f kN   TWR %.2f\ndV %.0f m/s"),
		S.Stage, S.PartCount, S.WetMassKg / 1000.0,
		S.ThrustN / 1000.0, S.TWR, S.DeltaVMps);
}

FString UCosmVabSubsystem::GetValidation() const
{
	if (ValidationErrors.Num() == 0 && ValidationWarnings.Num() == 0)
	{
		return TEXT("READY TO LAUNCH");
	}
	FString Out;
	for (const FString& E : ValidationErrors)
	{
		Out += TEXT("ERROR: ") + E + TEXT("\n");
	}
	for (const FString& W : ValidationWarnings)
	{
		Out += TEXT("WARN:  ") + W + TEXT("\n");
	}
	return Out.TrimEnd();
}

FString UCosmVabSubsystem::GetStatusMessage() const
{
	const UWorld* World = GetWorld();
	if (!World || World->GetTimeSeconds() > StatusUntil)
	{
		return FString();
	}
	return StatusMessage;
}

void UCosmVabSubsystem::Notify(const FString& Message, bool bError)
{
	StatusMessage = Message;
	bStatusError = bError;
	if (const UWorld* World = GetWorld())
	{
		StatusUntil = World->GetTimeSeconds() + 5.0;
	}
	// The inspector already displays this message. Debug text otherwise covers the catalog.
	if (GEngine && !ScreenWidget.IsValid())
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 4.0f, bError ? FColor::Orange : FColor::Cyan, Message);
	}
}

void UCosmVabSubsystem::SetCraftName(const FString& Name)
{
	CraftName = Name.IsEmpty() ? TEXT("Player Craft") : Name;
}

FString UCosmVabSubsystem::CraftFilePath() const
{
	return FPaths::ProjectSavedDir() / TEXT("Crafts")
		/ (SanitizeCraftName(CraftName) + TEXT(".json"));
}

void UCosmVabSubsystem::SaveCraft()
{
	COSM_ARCH_SCOPE_CAT(TEXT("SaveCraft"), TEXT("VAB"));
	FString Json;
	if (!EncodeCraft(Json))
	{
		Notify(TEXT("Failed to serialize craft."), true);
		return;
	}
	const FString Path = CraftFilePath();
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	if (FFileHelper::SaveStringToFile(Json, *Path))
	{
		Notify(FString::Printf(TEXT("Saved %s"), *Path));
	}
	else
	{
		Notify(TEXT("Failed to write craft file."), true);
	}
}

bool UCosmVabSubsystem::EncodeCraft(FString& Json) const
{
	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("format"), TEXT("cosmfoundry.vab.craft"));
	Root->SetNumberField(TEXT("schema"), 1);
	Root->SetStringField(TEXT("game_version"), TEXT("0.1.0"));
	Root->SetStringField(TEXT("name"), CraftName);
	Root->SetNumberField(TEXT("sym_mode"), static_cast<int32>(SymmetryMode));
	Root->SetNumberField(TEXT("sym_count"), SymmetryCount);
	Root->SetNumberField(TEXT("axis_count"), LastAxisCount);

	TArray<TSharedPtr<FJsonValue>> PartArray;
	for (const FCosmVabPart& P : Parts)
	{
		if (!P.Part)
		{
			continue;
		}
		TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("part_id"), P.PartId.ToString());
		O->SetStringField(TEXT("instance_id"), P.Links.InstanceId.ToString());
		TArray<TSharedPtr<FJsonValue>> Supports;
		for (const FGuid Id : P.Links.Braces) { Supports.Add(MakeShared<FJsonValueString>(Id.ToString())); }
		O->SetArrayField(TEXT("braces"), Supports);
		O->SetNumberField(TEXT("stage"), P.Stage);
		O->SetNumberField(TEXT("parent"), P.Parent);
		O->SetNumberField(TEXT("attach"), static_cast<int32>(P.ParentAttach));
		O->SetNumberField(TEXT("sym_group"), P.SymmetryGroup);
		O->SetNumberField(TEXT("sym_index"), P.SymmetryIndex);
		O->SetNumberField(TEXT("sym_count"), P.SymmetryCount);
		O->SetNumberField(TEXT("sym_mode"), static_cast<int32>(P.SymmetryMode));
		O->SetNumberField(TEXT("release_order"), P.ReleaseOrder);
		O->SetNumberField(TEXT("action_stage"), P.ActionStage);
		if (CosmFairing::IsFairingPart(P.Part))
		{
			TSharedPtr<FJsonObject> FairingObj = MakeShared<FJsonObject>();
			FairingObj->SetNumberField(TEXT("version"), P.Fairing.Version);
			FairingObj->SetNumberField(TEXT("petals"), P.Fairing.Petals);
			FairingObj->SetBoolField(TEXT("legacy_shroud"), P.Fairing.bLegacyShroud);
			FairingObj->SetBoolField(TEXT("profile_closed"), P.Fairing.bProfileClosed);
			FairingObj->SetNumberField(TEXT("profile_cursor"), P.Fairing.ProfileCursor);
			if (!P.Fairing.Profile.IsEmpty())
			{
				TArray<TSharedPtr<FJsonValue>> ProfileArray;
				for (const FCosmFairingProfileRing& R : P.Fairing.Profile)
				{
					TSharedPtr<FJsonObject> RingObj = MakeShared<FJsonObject>();
					RingObj->SetNumberField(TEXT("h"), R.HeightM);
					RingObj->SetNumberField(TEXT("r"), R.RadiusM);
					ProfileArray.Add(MakeShared<FJsonValueObject>(RingObj));
				}
				FairingObj->SetArrayField(TEXT("profile"), ProfileArray);
			}
			O->SetObjectField(TEXT("fairing"), FairingObj);
		}
		{
			TSharedPtr<FJsonObject> CustObj = MakeShared<FJsonObject>();
			CustObj->SetNumberField(TEXT("leg_angle_deg"), P.Customization.LegDeployAngleDeg);
			CustObj->SetBoolField(TEXT("closure_shroud"), P.Customization.bClosureShroud);
			CustObj->SetNumberField(TEXT("shroud_length_m"), P.Customization.ClosureShroudLengthM);
			O->SetObjectField(TEXT("customization"), CustObj);
		}

		const FVector LocM = P.Transform.GetLocation() / 100.0;
		const FRotator Rot = P.Transform.Rotator();
		const FVector Scale = P.Transform.GetScale3D();
		O->SetArrayField(TEXT("loc_m"), {
			MakeShared<FJsonValueNumber>(LocM.X),
			MakeShared<FJsonValueNumber>(LocM.Y),
			MakeShared<FJsonValueNumber>(LocM.Z) });
		O->SetArrayField(TEXT("rot_deg"), {
			MakeShared<FJsonValueNumber>(Rot.Pitch),
			MakeShared<FJsonValueNumber>(Rot.Yaw),
			MakeShared<FJsonValueNumber>(Rot.Roll) });
		O->SetArrayField(TEXT("scale_m"), {
			MakeShared<FJsonValueNumber>(Scale.X),
			MakeShared<FJsonValueNumber>(Scale.Y),
			MakeShared<FJsonValueNumber>(Scale.Z) });
		PartArray.Add(MakeShared<FJsonValueObject>(O));
	}
	Root->SetArrayField(TEXT("parts"), PartArray);

	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	return FJsonSerializer::Serialize(Root.ToSharedRef(), Writer);
}

void UCosmVabSubsystem::LoadCraft()
{
	LoadCraftFile(CraftFilePath(), false);
}

bool UCosmVabSubsystem::LoadCatalogCraft(FName DefinitionId)
{
	const UCosmContentCatalog* Content = UCosmContentCatalog::Get(*this);
	const FString* Path = Content ? Content->ResolveCraft(DefinitionId) : nullptr;
	if (!Path)
	{
		Notify(FString::Printf(TEXT("Unknown craft '%s'"), *DefinitionId.ToString()), true);
		return false;
	}
	return LoadCraftFile(*Path, true);
}

bool UCosmVabSubsystem::LoadCraftFile(const FString& Path, bool bUseSavedName)
{
	COSM_ARCH_SCOPE_CAT(TEXT("LoadCraft"), TEXT("VAB"));
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *Path))
	{
		Notify(FString::Printf(TEXT("No craft at %s"), *Path), true);
		return false;
	}

	return DecodeCraft(Json, Path, bUseSavedName);
}

bool UCosmVabSubsystem::DecodeCraft(const FString& Json, const FString& Path, bool bUseSavedName)
{
	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		Notify(TEXT("Craft JSON is invalid."), true);
		return false;
	}

	const int32 SchemaVersion = Root->HasField(TEXT("schema"))
		? static_cast<int32>(Root->GetNumberField(TEXT("schema"))) : 1;
	if (SchemaVersion > 1)
	{
		Notify(FString::Printf(
			TEXT("Craft schema %d is newer than this build (max 1)."),
			SchemaVersion), true);
		return false;
	}
	FString Format;
	if (Root->TryGetStringField(TEXT("format"), Format)
		&& !Format.Equals(TEXT("cosmfoundry.vab.craft")))
	{
		Notify(FString::Printf(TEXT("Unknown craft format: %s"), *Format), true);
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* PartArray = nullptr;
	if (!Root->TryGetArrayField(TEXT("parts"), PartArray) || !PartArray)
	{
		Notify(TEXT("Craft has no parts."), true);
		return false;
	}

	TArray<FCosmVabPart> Loaded;
	for (const TSharedPtr<FJsonValue>& Value : *PartArray)
	{
		const TSharedPtr<FJsonObject>* ObjPtr = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(ObjPtr) || !ObjPtr)
		{
			Notify(TEXT("Craft contains an invalid part record."), true);
			return false;
		}
		const TSharedPtr<FJsonObject>& O = *ObjPtr;
		FString PartId;
		if (!O->TryGetStringField(TEXT("part_id"), PartId))
		{
			Notify(TEXT("Craft part is missing its definition ID."), true);
			return false;
		}
		UPartDefinition* Part = CreateCatalogPart(FName(*PartId));
		if (!Part)
		{
			Notify(FString::Printf(TEXT("Craft requires unknown part '%s'"), *PartId), true);
			return false;
		}

		FVector LocM = FVector::ZeroVector;
		FRotator Rot = FRotator::ZeroRotator;
		FVector Scale = Part->GetVisualScaleM();
		const TArray<TSharedPtr<FJsonValue>>* LocArray = nullptr;
		if (O->TryGetArrayField(TEXT("loc_m"), LocArray) && LocArray
			&& LocArray->Num() >= 3)
		{
			LocM = FVector(
				(*LocArray)[0]->AsNumber(),
				(*LocArray)[1]->AsNumber(),
				(*LocArray)[2]->AsNumber());
		}
		const TArray<TSharedPtr<FJsonValue>>* RotArray = nullptr;
		if (O->TryGetArrayField(TEXT("rot_deg"), RotArray) && RotArray
			&& RotArray->Num() >= 3)
		{
			Rot = FRotator(
				(*RotArray)[0]->AsNumber(),
				(*RotArray)[1]->AsNumber(),
				(*RotArray)[2]->AsNumber());
		}
		const TArray<TSharedPtr<FJsonValue>>* ScaleArray = nullptr;
		if (O->TryGetArrayField(TEXT("scale_m"), ScaleArray) && ScaleArray
			&& ScaleArray->Num() >= 3)
		{
			Scale = FVector(
				(*ScaleArray)[0]->AsNumber(),
				(*ScaleArray)[1]->AsNumber(),
				(*ScaleArray)[2]->AsNumber());
		}

		FCosmVabPart& P = Loaded.AddDefaulted_GetRef();
		if (O->HasField(TEXT("instance_id")))
		{
			FString Id;
			if (!O->TryGetStringField(TEXT("instance_id"), Id) || !FGuid::Parse(Id, P.Links.InstanceId)
				|| !P.Links.InstanceId.IsValid()) { return false; }
		}
		if (O->HasField(TEXT("braces")))
		{
			const TArray<TSharedPtr<FJsonValue>>* Supports = nullptr;
			if (!O->TryGetArrayField(TEXT("braces"), Supports)) { return false; }
			for (const auto& SupportValue : *Supports)
			{
				FString Id;
				FGuid TargetId;
				if (!SupportValue->TryGetString(Id) || !FGuid::Parse(Id, TargetId)) { return false; }
				P.Links.Braces.Add(TargetId);
			}
		}
		P.PartId = Part->PartId;
		P.Part = Part;
		P.Transform = FTransform(Rot, LocM * 100.0, Scale);
		P.Stage = FMath::Clamp(
			static_cast<int32>(O->GetNumberField(TEXT("stage"))), 0, 7);
		P.Parent = static_cast<int32>(O->GetNumberField(TEXT("parent")));
		P.ParentAttach = static_cast<ECosmVabAttach>(
			static_cast<int32>(O->GetNumberField(TEXT("attach"))));
		P.SymmetryGroup = static_cast<int32>(
			O->GetNumberField(TEXT("sym_group")));
		P.SymmetryIndex = static_cast<int32>(
			O->GetNumberField(TEXT("sym_index")));
		P.SymmetryCount = FMath::Max(
			static_cast<int32>(O->GetNumberField(TEXT("sym_count"))), 1);
		P.SymmetryMode = O->HasField(TEXT("sym_mode"))
			? static_cast<ECosmVabSymmetryMode>(FMath::Clamp(
				static_cast<int32>(O->GetNumberField(TEXT("sym_mode"))), 0, 2))
			: ECosmVabSymmetryMode::Radial;
		P.ReleaseOrder = O->HasField(TEXT("release_order"))
			? static_cast<int32>(O->GetNumberField(TEXT("release_order")))
			: INDEX_NONE;
		P.ActionStage = O->HasField(TEXT("action_stage"))
			? static_cast<int32>(O->GetNumberField(TEXT("action_stage")))
			: INDEX_NONE;
		if (CosmFairing::IsFairingPart(P.Part))
		{
			const TSharedPtr<FJsonObject>* FairingObject = nullptr;
			if (O->TryGetObjectField(TEXT("fairing"), FairingObject)
				&& FairingObject && FairingObject->IsValid())
			{
				P.Fairing.Version = static_cast<int32>(
					(*FairingObject)->GetNumberField(TEXT("version")));
				P.Fairing.Petals = CosmFairing::NormalizePetals(static_cast<int32>(
					(*FairingObject)->GetNumberField(TEXT("petals"))));
				P.Fairing.bLegacyShroud = (*FairingObject)->GetBoolField(TEXT("legacy_shroud"));
				P.Fairing.bProfileClosed = (*FairingObject)->HasField(TEXT("profile_closed"))
					&& (*FairingObject)->GetBoolField(TEXT("profile_closed"));
				P.Fairing.ProfileCursor = (*FairingObject)->HasField(TEXT("profile_cursor"))
					? static_cast<int32>((*FairingObject)->GetNumberField(TEXT("profile_cursor"))) : -1;
				const TArray<TSharedPtr<FJsonValue>>* ProfileArray = nullptr;
				if ((*FairingObject)->TryGetArrayField(TEXT("profile"), ProfileArray) && ProfileArray)
				{
					for (const TSharedPtr<FJsonValue>& ProfileValue : *ProfileArray)
					{
						const TSharedPtr<FJsonObject>* RingObj = nullptr;
						if (ProfileValue.IsValid() && ProfileValue->TryGetObject(RingObj) && RingObj && RingObj->IsValid())
						{
							FCosmFairingProfileRing Ring;
							Ring.HeightM = (*RingObj)->GetNumberField(TEXT("h"));
							Ring.RadiusM = (*RingObj)->GetNumberField(TEXT("r"));
							P.Fairing.Profile.Add(Ring);
						}
					}
				}
			}
			// Old craft files stored the fairing at full shroud scale.
			CosmFairing::MigrateLegacyRing(P.Fairing, *P.Part, P.Transform);
		}
		{
			const TSharedPtr<FJsonObject>* CustObject = nullptr;
			if (O->TryGetObjectField(TEXT("customization"), CustObject) && CustObject && CustObject->IsValid())
			{
				P.Customization.LegDeployAngleDeg = (*CustObject)->HasField(TEXT("leg_angle_deg"))
					? (*CustObject)->GetNumberField(TEXT("leg_angle_deg")) : -1.0;
				P.Customization.bClosureShroud = (*CustObject)->HasField(TEXT("closure_shroud"))
					&& (*CustObject)->GetBoolField(TEXT("closure_shroud"));
				P.Customization.ClosureShroudLengthM = (*CustObject)->HasField(TEXT("shroud_length_m"))
					? (*CustObject)->GetNumberField(TEXT("shroud_length_m")) : 0.0;
			}
		}
	}

	if (Loaded.Num() == 0)
	{
		Notify(TEXT("Craft file had no resolvable parts."), true);
		return false;
	}

	const int32 InvalidPart = CosmVabGraph::FindInvalidParentChain(Loaded);
	if (InvalidPart != INDEX_NONE)
	{
		Notify(FString::Printf(TEXT("Craft part %d has an invalid attachment chain."), InvalidPart), true);
		return false;
	}

	const bool bLegacy = !Loaded.ContainsByPredicate([](const FCosmVabPart& P)
	{
		return P.Links.InstanceId.IsValid() || !P.Links.Braces.IsEmpty();
	});
	if (bLegacy)
	{
		for (auto& P : Loaded) { P.Links.InstanceId = FGuid::NewGuid(); }
	}
	else
	{
		auto* Check = NewObject<UVesselDefinition>(this);
		for (const auto& P : Loaded)
		{
			auto& Links = Check->Parts.AddDefaulted_GetRef().Links;
			Links = P.Links;
			Links.ParentId = Loaded.IsValidIndex(P.Parent) ? Loaded[P.Parent].Links.InstanceId : FGuid();
			Links.ParentAttach = static_cast<uint8>(P.ParentAttach);
		}
		if (!CosmStructure::ValidateLinks(*Check)) { Notify(TEXT("Invalid part identities or braces."), true); return false; }
	}
	PushUndo();
	Parts = MoveTemp(Loaded);
	bool bHasParentLink = false;
	for (const FCosmVabPart& Part : Parts)
	{
		bHasParentLink |= Part.Parent != INDEX_NONE;
	}
	if (bLegacy && !bHasParentLink)
	{
		CosmVabGraph::InferParentLinks(Parts);
	}
	if (Root->HasField(TEXT("sym_mode")))
	{
		const int32 Mode = static_cast<int32>(
			Root->GetNumberField(TEXT("sym_mode")));
		SymmetryMode = Mode == 1 ? ECosmVabSymmetryMode::MirrorX
			: (Mode == 2 ? ECosmVabSymmetryMode::MirrorY
				: ECosmVabSymmetryMode::Radial);
	}
	if (Root->HasField(TEXT("axis_count")))
	{
		LastAxisCount = FMath::Clamp(static_cast<int32>(
			Root->GetNumberField(TEXT("axis_count"))), 2, MaxAxisCount);
	}
	SymmetryCount = Root->HasField(TEXT("sym_count"))
		? FMath::Clamp(static_cast<int32>(
			Root->GetNumberField(TEXT("sym_count"))), 1, MaxAxisCount)
		: 1;
	if (bUseSavedName)
	{
		FString Name;
		if (Root->TryGetStringField(TEXT("name"), Name) && !Name.IsEmpty())
		{
			SetCraftName(Name);
		}
	}
	CloseFairingDesigner();
	SelectedIndex = INDEX_NONE;
	PendingPartId = NAME_None;
	RefreshCraft();
	Notify(FString::Printf(TEXT("Loaded %s (%d parts)"), *Path, Parts.Num()));
	return true;
}

double UCosmVabSubsystem::ComputeLaunchPartsCost() const
{
	return Parts.IsEmpty() ? 0.0 : FMath::Max(1, ConnectedPartCount) * 10.0;
}

bool UCosmVabSubsystem::GetLaunchPadPartsStatus(
	double& OutRequired, double& OutAvailable, FString& OutError) const
{
	OutRequired = ComputeLaunchPartsCost();
	OutAvailable = 0.0;
	OutError.Reset();

	UWorld* World = GetWorld();
	const UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	FCosmBodyInfo Info;
	if (!Orbit || !Origin || !Orbit->GetBodyInfo(HomeBodyHandle, Info))
	{
		OutError = TEXT("Launch Parts: home body unavailable.");
		return false;
	}

	FVector PadWorldCm;
	FVector PadUp;
	FVector PadForward;
	if (!GetBasePadWorld(PadWorldCm, PadUp, PadForward))
	{
		OutError = TEXT("Launch Parts: launch pad unavailable.");
		return false;
	}

	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	ACosmPlanetActor* Planet = nullptr;
	FCosmTileId PadTileId;
	const FVector PadRelM = Origin->ToUniverseM(PadWorldCm) - Info.UniPosM;
	const auto* Program = World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>() : nullptr;
	if (Program && Program->IsIndustrial())
	{
		if (Colony && (Planet = Colony->FindPlanet(HomeBodyHandle)))
		{
			PadTileId = Program->GetState().Home;
			if (Program->HasIndustrialLaunch() && PreviewDefinition)
			{
				const auto& Costs = PreviewCost;
				const auto& Project = Program->GetState().Project;
				const auto* Pad = Colony->GetTileState(Planet, PadTileId.CellIndex);
				const bool bOwn = Pad && Project.Id.IsValid() && Project.Design == PreviewDesign;
				OutRequired = Costs.FindRef(TEXT("Parts"));
				auto Stock = [&](FName Id)
				{
					return Colony->GetTileAvailableStock(Colony->GetBodyName(Planet), PadTileId, Id)
						+ (bOwn ? Pad->ProjectStock.FindRef(Id) : 0.0);
				};
				OutAvailable = Stock(TEXT("Parts"));
				for (const auto& Item : Costs)
				{
					if (Stock(Item.Key) + 1.e-7 < Item.Value)
					{
						OutError = FString::Printf(TEXT("Short %.2f %s"), Item.Value - Stock(Item.Key), *Item.Key.ToString());
						return false;
					}
				}
				return true;
			}
		}
		else { OutError = TEXT("Launch district unavailable"); return false; }
	}
	else if (!ResolveLaunchPadDistrict(Colony, HomeBodyHandle, PadRelM, Planet, PadTileId, OutError))
	{
		return false;
	}
	OutAvailable = Colony->GetTileAvailableStock(Colony->GetBodyName(Planet), PadTileId, TEXT("Parts"));
	if (OutAvailable < OutRequired)
	{
		OutError = FString::Printf(TEXT("Launch Parts: %.2f required, %.2f available."), OutRequired, OutAvailable);
		return false;
	}
	return true;
}

void UCosmVabSubsystem::StartLaunch()
{
	COSM_ARCH_SCOPE_CAT(TEXT("StartLaunch"), TEXT("VAB"));
	if (bLaunching || IsAeroLabOpen())
	{
		return;
	}
	UpdateConnectivity();
	RecomputeStats();
	if (!ValidationErrors.IsEmpty())
	{
		Notify(FString::Printf(
			TEXT("Cannot launch: %s"), *ValidationErrors[0]), true);
		return;
	}
	// The LAUNCH button now only rolls the craft out to the pad. It does not
	// insert into orbit; the player throttles and stages manually.
	FinishLaunch();
}

FString UCosmVabSubsystem::GetLaunchStatus() const
{
	if (!bLaunching)
	{
		return FString();
	}
	const int32 Count = FMath::Max(0, 3 - FMath::FloorToInt(LaunchTimer));
	return FString::Printf(TEXT("LAUNCH\nT-%d\n%s\nFROM %s"),
		Count, *CraftName, *GetSelectedSiteText());
}

void UCosmVabSubsystem::FinishLaunch()
{
	bLaunching = false;

	if (!HomeBodyHandle.IsValid())
	{
		LocateHomeBody();
	}
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!World || !Hangar || !Origin || !Orbit)
	{
		Notify(TEXT("Launch failed: hangar/world unavailable."), true);
		return;
	}

	// StartLaunch validated this snapshot, including its connected-part mask.
	UVesselDefinition* Definition = PreviewDefinition;
	if (!Definition || Definition->Parts.Num() == 0)
	{
		Notify(TEXT("Launch failed: the craft has no parts."), true);
		return;
	}

	// Release the hangar preview before the launched vessel builds its own
	// visuals. A single-piece F/A-18D instantiates 111 articulated static-mesh
	// components; keeping the preview batches, highlight overlays and ghost
	// meshes alive across that load pushed the editor-game process over the
	// system commit limit on low-memory machines.
	ClearPreview();
	DestroyGhostPreview();
	if (GEngine)
	{
		// Full purge + RHI flush + registered memory-trim delegates.
		GEngine->TrimMemory();
	}

	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(HomeBodyHandle, Info))
	{
		Notify(TEXT("Launch failed: home body unavailable."), true);
		return;
	}

	FVector PadLoc;
	FVector PadUp;
	FVector PadForward;
	Hangar->GetLaunchPadWorld(PadLoc, PadUp, PadForward);

	// The legacy stock check uses the visible hangar, even while VAB freezes rotation.
	const FVector HangarRelM = Origin->ToUniverseM(PadLoc) - Info.UniPosM;
	FVector RelPosM = HangarRelM;
	FCosmBodyInfo PadInfo;
	FVector PadRelM;
	FVector PadBodyUp;
	FVector PadBodyForward;
	const bool bResolvedPadAtEpoch = ResolveVabPadAtEpoch(PadInfo, PadRelM, PadBodyUp, PadBodyForward);
	if (bResolvedPadAtEpoch)
	{
		// Use the body-fixed pad resolved at the true current universe epoch.
		// The visible VAB planet rotation is intentionally frozen, so the
		// frozen hangar transform is not the physical body-fixed pad location
		// once the editor has been open for a while.
		Info = PadInfo;
		RelPosM = PadRelM;
		PadUp = PadBodyUp;
		PadForward = PadBodyForward;
		PadLoc = Origin->ToWorldCm(PadInfo.UniPosM + RelPosM);
	}
	UCosmColonySubsystem* LaunchColony = nullptr;
	FName BodyName;
	FGuid LaunchRequestId;
	FCosmTileId PadTileId;
	UCosmCareerSubsystem* Career = World->GetGameInstance()
		? World->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>() : nullptr;
	const bool bProgram = Career && Career->IsEnabled();
	FCosmCareerLaunch Manifest;
	if (bProgram || bEnforceColonyLaunchParts)
	{
		LaunchColony = World->GetSubsystem<UCosmColonySubsystem>();
		ACosmPlanetActor* Planet = nullptr;
		FString ReserveError;
		// Colony coordinates are body-fixed. Retain the legacy lookup for pre-industrial saves.
		FVector DistrictDir = HangarRelM;
		if (bProgram && Career->IsIndustrial())
		{
			if (const auto* Site = LaunchColony ? LaunchColony->FindPlanet(HomeBodyHandle) : nullptr)
			{
				if (const auto* Def = Site->GetPlanetDefinition())
				{
					DistrictDir = ACosmPlanetActor::RotationAt(*Def, Info.UniverseTimeSec).UnrotateVector(RelPosM);
				}
			}
		}
		if (!ResolveLaunchPadDistrict(LaunchColony, HomeBodyHandle, DistrictDir, Planet, PadTileId, ReserveError))
		{
			Notify(ReserveError, true);
			return;
		}

		BodyName = LaunchColony->GetBodyName(Planet);
		LaunchRequestId = FGuid::NewGuid();
		const double RequiredParts = ComputeLaunchPartsCost();
		if (bProgram)
		{
			if (!Career->PrepareLaunch(*Definition, PadTileId, RequiredParts, Manifest, ReserveError))
			{
				Notify(ReserveError, true);
				return;
			}
		}
		else
		{
			Manifest.Supplies.Add(TEXT("Parts"), RequiredParts);
		}
		const bool bReserved = Manifest.ProjectId.IsValid()
			? FCosmProjectLedger::Rollout(*LaunchColony, BodyName, PadTileId, Manifest.ProjectId,
				LaunchRequestId, Manifest.Supplies, ReserveError)
			: LaunchColony->ReserveStock(Planet, PadTileId.CellIndex, LaunchRequestId,
				TEXT("VabLaunch"), Manifest.Supplies, ReserveError);
		if (!bReserved)
		{
			Notify(ReserveError, true);
			return;
		}
	}

	AVessel* NewVessel = World->SpawnActorDeferred<AVessel>(
		AVessel::StaticClass(), FTransform::Identity,
		nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!NewVessel)
	{
		if (LaunchColony)
		{
			FCosmProjectLedger::Finish(*LaunchColony, BodyName, PadTileId, Manifest.ProjectId, LaunchRequestId, false);
		}
		Notify(TEXT("Launch failed: could not create the vessel."), true);
		return;
	}
	NewVessel->SetVesselDefinition(Definition);
	NewVessel->FinishSpawning(FTransform::Identity);
	if (LaunchColony)
	{
		FString CommitError;
		if (!IsValid(NewVessel) || !LaunchColony->CommitReservation(BodyName, LaunchRequestId, CommitError, Manifest.Crew))
		{
			FCosmProjectLedger::Finish(*LaunchColony, BodyName, PadTileId, Manifest.ProjectId, LaunchRequestId, false);
			if (IsValid(NewVessel))
			{
				NewVessel->Destroy();
			}
			Notify(CommitError.IsEmpty() ? TEXT("Launch failed: could not finish spawning the vessel.") : CommitError, true);
			return;
		}
		FCosmProjectLedger::Finish(*LaunchColony, BodyName, PadTileId, Manifest.ProjectId, LaunchRequestId, true);
	}

	// FinishSpawning runs BeginPlay in the live world and builds the fresh,
	// fully fuelled stage-zero assembly from the deferred definition.
	if (!NewVessel->HasActorBegunPlay())
	{
		NewVessel->ApplyCraftDefinition(Definition);
	}

	// Park the vehicle: wheeled aircraft roll out horizontally onto the runway;
	// everything else keeps the vertical launch pad with its 1.02g clamp.
	bool bAircraftLaunch = false;
	for (const FCosmVesselPartInstance& Instance : Definition->Parts)
	{
		if (Instance.Part && Instance.Part->Physics.IsAircraft())
		{
			bAircraftLaunch = NewVessel->HasAircraftGear();
			break;
		}
	}
	const FVector PadUpUnit = PadUp.GetSafeNormal();
	FVector OnPadRelM = RelPosM;
	if (bAircraftLaunch)
	{
		// Pinned epoch resolution returns PadForward = local +X (away from the
		// hangar); the frozen fallback returns -X, so flip it there.
		const FVector RunwayHeading = (bResolvedPadAtEpoch ? PadForward : -PadForward).GetSafeNormal();
		const double Dx = ACosmVabHangar::RunwaySpawnXM - 280.0;
		const double Dz = ACosmVabHangar::RunwayTopZM - 1.0;
		const FVector DeckRelM = RelPosM + RunwayHeading * Dx + PadUpUnit * Dz;
		const FQuat RunwayAttitude = NewVessel->MakeAircraftRunwayAttitude(PadUpUnit, RunwayHeading);
		const double SeatLiftM = NewVessel->GetAircraftGearSeatLiftM(RunwayAttitude, PadUpUnit);
		const FVector SpawnRelM = DeckRelM + PadUpUnit * SeatLiftM;
		NewVessel->SetBodyRelativeState(HomeBodyHandle, SpawnRelM, FVector::ZeroVector);
		NewVessel->AlignToRunway(PadUpUnit, RunwayHeading);
		NewVessel->SetActorLocation(Origin->ToWorldCm(Info.UniPosM + SpawnRelM));
		NewVessel->SetActorRotation(RunwayAttitude);
		NewVessel->SetGroundContact(Info.Handle, DeckRelM.Size(), NewVessel->GetGroundContactClearanceM());
		NewVessel->SetLandedSleep(true);
		OnPadRelM = SpawnRelM;
		LaunchViewRotation = FRotationMatrix::MakeFromXZ(RunwayHeading, PadUpUnit).Rotator();
	}
	else
	{
		// The analytic contact clearance carries a 0.5 m solver margin; use the
		// exact seat reach here so a compound rigid body never starts embedded.
		const FVector SeatRelPosM = RelPosM
			+ PadUpUnit * NewVessel->GetGroundContactSeatReachM();
		NewVessel->SetBodyRelativeState(
			HomeBodyHandle, SeatRelPosM, FVector::ZeroVector);
		NewVessel->AlignToLaunchPad(PadUp, PadForward);
		NewVessel->SetActorLocation(Origin->ToWorldCm(Info.UniPosM + SeatRelPosM));
		NewVessel->SetActorRotation(
			FRotationMatrix::MakeFromXZ(PadForward, PadUp).Rotator());
		NewVessel->SetLaunchPadContact(Info.Handle, SeatRelPosM.Size());
		NewVessel->SetLandedSleep(true);
		OnPadRelM = SeatRelPosM;
		LaunchViewRotation =
			FRotationMatrix::MakeFromXZ(PadForward, PadUp).Rotator();
	}
	if (bProgram) { Career->RecordLaunch(*NewVessel, Manifest); }
	NewVessel->SetCameraWorldClamp(
		Origin->ToWorldCm(Info.UniPosM),
		(Info.SurfaceRadiusM + 5.0) * 100.0);
	// Pull the chase camera back for the full stack on the pad.
	NewVessel->AddCameraZoom(bAircraftLaunch ? -3.0f : -4.0f);

	bHasLaunchView = true;
	LaunchVessel = NewVessel;
	bKeepHangarOnLaunch = true;
	if (PC)
	{
		PC->OnDemoVabLaunched(NewVessel);
	}

	if (GEngine)
	{
		if (bAircraftLaunch)
		{
			GEngine->AddOnScreenDebugMessage(
				-1, 10.0f, FColor::Green,
				FString::Printf(
					TEXT("RUNWAY ROLLOUT: %s - W throttle, Up arrow to rotate near 70 m/s, Space stage"),
					*CraftName));
		}
		else
		{
			GEngine->AddOnScreenDebugMessage(
				-1, 8.0f, FColor::Green,
				FString::Printf(
					TEXT("NEW VESSEL ON PAD: %s - source vessel remains in place, W throttle, Space stage"),
					*CraftName));
		}
	}
	if (bAircraftLaunch)
	{
		UE_LOG(LogTemp, Display,
			TEXT("CosmVab: rolled out aircraft '%s' onto runway rel %s (source '%s' kept)"),
			*NewVessel->GetName(), *OnPadRelM.ToCompactString(),
			SourceVessel ? *SourceVessel->GetName() : TEXT("none"));
	}
	else
	{
		UE_LOG(LogTemp, Display,
			TEXT("CosmVab: launched new vessel '%s' at pad %s (source '%s' kept)"),
			*NewVessel->GetName(), *PadLoc.ToCompactString(),
			SourceVessel ? *SourceVessel->GetName() : TEXT("none"));
	}
	ExitVab(false);
}

bool UCosmVabSubsystem::IsAircraftCraft() const
{
	if (!PreviewDefinition) { return false; }
	for (const FCosmVesselPartInstance& Instance : PreviewDefinition->Parts)
	{
		if (Instance.Part && Instance.Part->Physics.IsAircraft()) { return true; }
	}
	return false;
}

void UCosmVabSubsystem::Zoom(float Steps)
{
	if (VabPawn)
	{
		VabPawn->Zoom(Steps);
	}
}

void UCosmVabSubsystem::ToggleFreeCamera()
{
	if (!VabPawn)
	{
		return;
	}
	VabPawn->SetFreeCamera(!VabPawn->IsFreeCamera());
	const bool bFree = VabPawn->IsFreeCamera();


	// The VAB raises exposure a little for the interior. Outside, that same
	// boost blows out the day-side terrain, so drop it while the free camera
	// is inspecting the real ground.
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<APostProcessVolume> It(World); It; ++It)
		{
			if (It->ActorHasTag(TEXT("CosmOwned")) && It->bUnbound)
			{
				It->Settings.bOverride_AutoExposureBias = true;
				It->Settings.AutoExposureBias = bFree ? -1.0f : 0.0f;
				break;
			}
		}
	}

	Notify(bFree
		? TEXT("Free camera ON - wheel out to inspect the exterior ground")
		: TEXT("Free camera OFF - camera clamped inside the hangar"));
}

bool UCosmVabSubsystem::IsFreeCamera() const
{
	return VabPawn && VabPawn->IsFreeCamera();
}

void UCosmVabSubsystem::ToggleSnap()
{
	bSnapEnabled = !bSnapEnabled;
	bDragTransformCurrent = false;
	Notify(bSnapEnabled
		? TEXT("Snap ON: grid + attach nodes")
		: TEXT("Snap OFF: free placement"), false);
}

FString UCosmVabSubsystem::GetGizmoHint() const
{
	return FString::Printf(
		TEXT("%s\nLMB axis: move  ring: yaw\nFIT: snap to nearest node"),
		bSnapEnabled ? TEXT("SNAP ON") : TEXT("SNAP OFF"));
}

FVector UCosmVabSubsystem::GetPartCenterLocal(int32 Index) const
{
	return Parts.IsValidIndex(Index)
		? Parts[Index].Transform.GetLocation() : FVector::ZeroVector;
}

FVector UCosmVabSubsystem::GetPartNodeLocal(int32 Index, bool bTop) const
{
	if (!Parts.IsValidIndex(Index))
	{
		return FVector::ZeroVector;
	}
	const FCosmVabPart& Part = Parts[Index];
	const double HalfZ = Part.Part ? Part.Part->Physics.SizeM.Z * 50.0 : 0.0;
	const FVector Axis = Part.Transform.GetRotation().RotateVector(
		FVector(0.0, 0.0, bTop ? HalfZ : -HalfZ));
	return Part.Transform.GetLocation() + Axis;
}

double UCosmVabSubsystem::GetPartRadiusCm(int32 Index) const
{
	if (!Parts.IsValidIndex(Index) || !Parts[Index].Part)
	{
		return 0.0;
	}
	return CosmVabGraph::GetPartRadiusCm(Parts[Index]);
}

double UCosmVabSubsystem::GetGizmoAxisLengthCm() const
{
	const double Radius = GetPartRadiusCm(SelectedIndex);
	return FMath::Clamp(Radius * 1.6, 90.0, 360.0);
}

bool UCosmVabSubsystem::FindGizmoSnap(
	FVector& OutAdjustment, int32& OutParent,
	ECosmVabAttach& OutAttach, const TArray<int32>& Subtree, double MaxDistanceCm) const
{
	OutAdjustment = FVector::ZeroVector;
	OutParent = INDEX_NONE;
	OutAttach = ECosmVabAttach::Root;
	if (!Parts.IsValidIndex(SelectedIndex) || Subtree.Num() == Parts.Num())
	{
		return false;
	}

	const double SnapDistanceCm = MaxDistanceCm;
	const FVector SelectedTop = GetPartNodeLocal(SelectedIndex, true);
	const FVector SelectedBottom = GetPartNodeLocal(SelectedIndex, false);
	const FVector SelectedCenter = GetPartCenterLocal(SelectedIndex);
	const double SelectedRadius = GetPartRadiusCm(SelectedIndex);
	const UPartDefinition* SelectedDef = Parts[SelectedIndex].Part;
	const int32 SelectedGroup = Parts[SelectedIndex].SymmetryGroup;
	double BestDist = SnapDistanceCm;
	TBitArray<> Excluded(false, Parts.Num());
	for (const int32 Index : Subtree)
	{
		if (Excluded.IsValidIndex(Index))
		{
			Excluded[Index] = true;
		}
	}

	// Scan all fixed parts directly. The old grid-cell window could miss a valid
	// socket while the selected branch moved across cell boundaries; VAB craft
	// sizes are small enough that a direct scan is cheap and always current.
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		if (Excluded[Index] || Index == SelectedIndex || !Parts[Index].Part)
		{
			continue;
		}
		const FVector OtherTop = GetPartNodeLocal(Index, true);
		const FVector OtherBottom = GetPartNodeLocal(Index, false);
		const FVector OtherCenter = GetPartCenterLocal(Index);
		const double OtherRadius = GetPartRadiusCm(Index);
		auto Allowed = [&](const FVector& Offset)
		{
			return !bGizmoDragging || (Offset - GizmoAxisLocal * (Offset | GizmoAxisLocal)).IsNearlyZero(0.01);
		};
		auto Free = [&](ECosmVabAttach Socket)
		{
			const auto& Moving = Parts[SelectedIndex];
			const auto& Fixed = Parts[Index];
			const auto Opposite = Socket == ECosmVabAttach::Top ? ECosmVabAttach::Bottom : ECosmVabAttach::Top;
			if (IsNodeOccupied(SelectedIndex, Opposite)) { return false; }
			// The moving branch can return to its own socket. A parent's end
			// used by its own attachment is also unavailable.
			if (Fixed.Parent != INDEX_NONE && Fixed.ParentAttach == Opposite) { return false; }
			return !IsNodeOccupied(Index, Socket) || (Moving.Parent == Index && Moving.ParentAttach == Socket);
		};

		// Stack the selected part's bottom onto another part's top.
		double Dist = FVector::Dist(SelectedBottom, OtherTop);
		if (Dist < BestDist && Free(ECosmVabAttach::Top) && Allowed(OtherTop - SelectedBottom))
		{
			BestDist = Dist;
			OutAdjustment = OtherTop - SelectedBottom;
			OutParent = Index;
			OutAttach = ECosmVabAttach::Top;
		}
		// ...or its top onto another part's bottom.
		Dist = FVector::Dist(SelectedTop, OtherBottom);
		if (Dist < BestDist && Free(ECosmVabAttach::Bottom) && Allowed(OtherBottom - SelectedTop))
		{
			BestDist = Dist;
			OutAdjustment = OtherBottom - SelectedTop;
			OutParent = Index;
			OutAttach = ECosmVabAttach::Bottom;
		}
		// Free-angle radial snap: align the selected part on the parent's side
		// at whatever angle it currently approaches from around the stack axis.
		if (!SelectedDef)
		{
			continue;
		}
		const FVector Up = Parts[Index].Transform.TransformVectorNoScale(FVector(0.0, 0.0, 1.0)).GetSafeNormal();
		FVector Rel = SelectedCenter - OtherCenter;
		FVector Desired = Rel - Up * (Rel | Up);
		if (Desired.SizeSquared() < 1.0)
		{
			Desired = Parts[Index].Transform.TransformVectorNoScale(FVector(1.0, 0.0, 0.0));
		}
		const FVector Dir = ResolveFreeRadialDirection(Index, Desired, SelectedDef,
			SelectedGroup, SelectedIndex, false);
		if (!RadialDirectionFreeForChild(Index, Dir, SelectedDef, SelectedGroup, SelectedIndex, false))
		{
			continue;
		}
		const FVector Node = OtherCenter + Dir * (OtherRadius + SelectedRadius);
		Dist = FVector::Dist(SelectedCenter, Node);
		if (Dist < BestDist && Allowed(Node - SelectedCenter))
		{
			BestDist = Dist;
			OutAdjustment = Node - SelectedCenter;
			OutParent = Index;
			OutAttach = ECosmVabAttach::Radial;
		}
	}
	return OutParent != INDEX_NONE;
}

ECosmVabGizmoMode UCosmVabSubsystem::HitTestGizmo(const FVector2D& Mouse) const
{
	if (!PC || !Hangar || !Parts.IsValidIndex(SelectedIndex) || !Parts[SelectedIndex].Part)
	{
		return ECosmVabGizmoMode::None;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		return ECosmVabGizmoMode::None;
	}
	const FTransform RootTransform = CraftRoot->GetComponentTransform();
	const FVector Center = GetPartCenterLocal(SelectedIndex);
	const FVector WorldCenter = RootTransform.TransformPosition(Center);
	const double AxisLength = GetGizmoAxisLengthCm();
	const FVector WorldAxes[3] = {
		RootTransform.TransformVectorNoScale(FVector(1.0, 0.0, 0.0)),
		RootTransform.TransformVectorNoScale(FVector(0.0, 1.0, 0.0)),
		RootTransform.TransformVectorNoScale(FVector(0.0, 0.0, 1.0))
	};

	FVector2D CenterScreen;
	if (!UGameplayStatics::ProjectWorldToScreen(
		PC, WorldCenter, CenterScreen, true))
	{
		return ECosmVabGizmoMode::None;
	}
	// The part centre belongs to free part dragging: no gizmo handle may start
	// there, otherwise clicking the part would always grab an axis.
	if (FVector2D::DistSquared(Mouse, CenterScreen)
		<= FMath::Square(VabGizmoCenterDeadZonePx))
	{
		return ECosmVabGizmoMode::None;
	}

	auto DistToSegment = [](const FVector2D& Point,
		const FVector2D& A, const FVector2D& B)
	{
		const FVector2D AB = B - A;
		const double Denom = FMath::Max(AB.SizeSquared(), 1.0);
		const double T = FMath::Clamp(
			FVector2D::DotProduct(Point - A, AB) / Denom, 0.0, 1.0);
		return (Point - (A + AB * T)).Size();
	};

	ECosmVabGizmoMode BestMode = ECosmVabGizmoMode::None;
	double BestDist = VabGizmoAxisPickRadiusPx;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		FVector2D EndScreen;
		if (!UGameplayStatics::ProjectWorldToScreen(
			PC, WorldCenter + WorldAxes[Axis] * AxisLength,
			EndScreen, true))
		{
			continue;
		}
		const FVector2D ScreenAxis = EndScreen - CenterScreen;
		const double AxisPixels = ScreenAxis.Size();
		// An axis pointing almost straight at the camera has no usable screen
		// handle; do not inflate its hit area around the part centre.
		if (AxisPixels < 12.0)
		{
			continue;
		}
		const FVector2D Direction = ScreenAxis / AxisPixels;
		// Keep the part centre clear for free dragging: the axis handle starts
		// beyond a small dead zone and uses a tight pick radius.
		const FVector2D StartScreen = CenterScreen + Direction * (AxisPixels * VabGizmoStartFraction);
		const double Dist = FMath::Min(
			DistToSegment(Mouse, StartScreen, EndScreen),
			FVector2D::Distance(Mouse, EndScreen));
		if (Dist <= VabGizmoAxisPickRadiusPx && Dist < BestDist)
		{
			BestDist = Dist;
			BestMode = Axis == 0 ? ECosmVabGizmoMode::AxisX
				: (Axis == 1 ? ECosmVabGizmoMode::AxisY
					: ECosmVabGizmoMode::AxisZ);
		}
	}

	// Yaw ring in the craft XY plane.
	const double RingRadius = AxisLength * 0.80;
	constexpr int32 RingSegments = 48;
	FVector2D PrevScreen;
	bool bHavePrev = false;
	for (int32 Index = 0; Index <= RingSegments; ++Index)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI
			* static_cast<double>(Index % RingSegments) / RingSegments;
		const FVector Local = Center + FVector(
			FMath::Cos(Angle) * RingRadius,
			FMath::Sin(Angle) * RingRadius, 0.0);
		FVector2D Screen;
		if (!UGameplayStatics::ProjectWorldToScreen(
			PC, RootTransform.TransformPosition(Local), Screen, true))
		{
			bHavePrev = false;
			continue;
		}
		if (bHavePrev)
		{
			const double Dist = DistToSegment(Mouse, PrevScreen, Screen);
			if (Dist <= VabGizmoRingPickRadiusPx && Dist < BestDist)
			{
				BestDist = Dist;
				BestMode = ECosmVabGizmoMode::Yaw;
			}
		}
		PrevScreen = Screen;
		bHavePrev = true;
	}
	return BestMode;
}

bool UCosmVabSubsystem::TryBeginGizmoDrag()
{
	if (!bInVab || bLaunching || !PC || !Hangar
		|| !Parts.IsValidIndex(SelectedIndex)
		|| PendingPartId != NAME_None)
	{
		return false;
	}
	FVector2D Mouse;
	if (!GetViewportCursorPosition(Mouse))
	{
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		if (!PC->GetMousePosition(MouseX, MouseY))
		{
			return false;
		}
		Mouse = FVector2D(MouseX, MouseY);
	}
	const ECosmVabGizmoMode BestMode = HitTestGizmo(Mouse);
	if (BestMode == ECosmVabGizmoMode::None)
	{
		return false;
	}
	const FVector Center = GetPartCenterLocal(SelectedIndex);
	GizmoMode = BestMode;
	GizmoStartCenter = Center;
	GizmoAxisLocal = BestMode == ECosmVabGizmoMode::AxisX
		? FVector(1.0, 0.0, 0.0)
		: (BestMode == ECosmVabGizmoMode::AxisY
			? FVector(0.0, 1.0, 0.0) : FVector(0.0, 0.0, 1.0));
	GizmoAppliedCm = 0.0;
	GizmoAppliedYawDeg = 0.0;
	GizmoSnapParent = INDEX_NONE;
	GizmoSnapAttach = ECosmVabAttach::Root;
	bGizmoSnapped = false;
	bGizmoDetached = false;
	DragCursor = Mouse;
	DragOffset = FVector2D::ZeroVector;
	bDragSnapActive = WantSnap();
	GizmoSubtree.Reset();
	CollectEditSubtree(SelectedIndex, GizmoSubtree);
	GizmoStartTransforms.Reset();
	for (const int32 Index : GizmoSubtree)
	{
		GizmoStartTransforms.Add(Parts[Index].Transform);
	}
	bGizmoDragging = true;
	bDragTransformCurrent = false;
	Interaction = ECosmVabInteraction::GizmoDrag;
	InteractionHint = TEXT("Shift fine  |  Ctrl free  |  Esc cancel");
	return true;
}

void UCosmVabSubsystem::ApplyGizmoTranslation(double Cm)
{
	if (bDragTransformCurrent && GizmoAppliedCm == Cm)
	{
		return;
	}
	bDragTransformCurrent = true;
	const FVector Delta = GizmoAxisLocal * Cm;
	ApplyEditTransforms(SelectedIndex, GizmoSubtree, GizmoStartTransforms,
		Delta, FQuat::Identity);

	bGizmoSnapped = false;
	GizmoSnapParent = INDEX_NONE;
	if (bDragSnapActive)
	{
		FVector Adjustment;
		int32 ParentIndex = INDEX_NONE;
		ECosmVabAttach Attach = ECosmVabAttach::Root;
		if (FindGizmoSnap(Adjustment, ParentIndex, Attach, GizmoSubtree))
		{
			ApplyEditTransforms(SelectedIndex, GizmoSubtree, GizmoStartTransforms,
				Delta + Adjustment, FQuat::Identity);
			GizmoSnapParent = ParentIndex;
			GizmoSnapAttach = Attach;
			bGizmoSnapped = true;
			GizmoSnapPoint = Attach == ECosmVabAttach::Top
				? GetPartNodeLocal(SelectedIndex, false)
				: (Attach == ECosmVabAttach::Bottom
					? GetPartNodeLocal(SelectedIndex, true)
					: GetPartCenterLocal(SelectedIndex));
		}
		else
		{
			// Only the active coordinate is allowed to change.
			const FVector Center = GetPartCenterLocal(SelectedIndex);
			const double Coordinate = Center | GizmoAxisLocal;
			const FVector Snapped = Center + GizmoAxisLocal * (FMath::GridSnap(Coordinate, 10.0) - Coordinate);
			const FVector GridAdjustment = Snapped - Center;
			if (!GridAdjustment.IsNearlyZero(0.1))
			{
				ApplyEditTransforms(SelectedIndex, GizmoSubtree, GizmoStartTransforms,
					Delta + GridAdjustment, FQuat::Identity);
			}
			GizmoSnapPoint = Snapped;
		}
	}
	GizmoAppliedCm = Cm;
	InteractionHint = bGizmoSnapped
		? FString::Printf(TEXT("Attach to %s  |  Ctrl free"), *Parts[GizmoSnapParent].Part->DisplayName.ToString())
		: FString::Printf(TEXT("Move %+.1f cm  |  Shift fine  |  Ctrl free  |  Esc cancel"),
			(GetPartCenterLocal(SelectedIndex) - GizmoStartCenter) | GizmoAxisLocal);
	UpdatePreviewTransforms();
}

void UCosmVabSubsystem::ApplyGizmoYaw(double DeltaDeg)
{
	if (bDragTransformCurrent && GizmoAppliedYawDeg == DeltaDeg)
	{
		return;
	}
	bDragTransformCurrent = true;
	const FQuat Rotation(FVector::UpVector, FMath::DegreesToRadians(DeltaDeg));
	ApplyEditTransforms(SelectedIndex, GizmoSubtree, GizmoStartTransforms,
		FVector::ZeroVector, Rotation);
	GizmoAppliedYawDeg = DeltaDeg;
	InteractionHint = FString::Printf(TEXT("Yaw %+.1f deg  |  Shift fine  |  Ctrl free  |  Esc cancel"), DeltaDeg);
	bGizmoSnapped = false;
	UpdatePreviewTransforms();
}

void UCosmVabSubsystem::UpdateGizmoDrag()
{
	if (!bGizmoDragging || !PC || !Hangar)
	{
		return;
	}
	const bool bLmbDown = PC->IsInputKeyDown(EKeys::LeftMouseButton)
		|| (FSlateApplication::IsInitialized()
			&& FSlateApplication::Get().GetPressedMouseButtons()
				.Contains(EKeys::LeftMouseButton));
	FVector2D Mouse;
	if (!GetViewportCursorPosition(Mouse))
	{
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		if (!PC->GetMousePosition(MouseX, MouseY))
		{
			if (!bLmbDown) { CancelActiveEdit(); }
			return;
		}
		Mouse = FVector2D(MouseX, MouseY);
	}
	if (!bLmbDown && !IsScreenInBuildArea(Mouse)) { CancelActiveEdit(); return; }
	const FVector2D MouseDelta = AccumulateDrag(Mouse);
	ON_SCOPE_EXIT { if (!bLmbDown) { EndGizmoDrag(); } };

	if (GizmoMode == ECosmVabGizmoMode::Yaw)
	{
		double DeltaDeg = MouseDelta.X * 0.6;
		if (bDragSnapActive)
		{
			DeltaDeg = FMath::RoundToDouble(DeltaDeg / 15.0) * 15.0;
		}
		DeltaDeg = FMath::Clamp(DeltaDeg, -180.0, 180.0);
		ApplyGizmoYaw(DeltaDeg);
		return;
	}

	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		return;
	}
	const FTransform RootTransform = CraftRoot->GetComponentTransform();
	const FVector WorldCenter =
		RootTransform.TransformPosition(GizmoStartCenter);
	const FVector WorldAxis =
		RootTransform.TransformVectorNoScale(GizmoAxisLocal);
	const double AxisLength = GetGizmoAxisLengthCm();
	FVector2D StartScreen;
	FVector2D EndScreen;
	if (!UGameplayStatics::ProjectWorldToScreen(
			PC, WorldCenter, StartScreen, true)
		|| !UGameplayStatics::ProjectWorldToScreen(
			PC, WorldCenter + WorldAxis * AxisLength, EndScreen, true))
	{
		return;
	}
	const FVector2D ScreenAxis = EndScreen - StartScreen;
	const double PixelsPerCm = ScreenAxis.Size() / FMath::Max(AxisLength, 1.0);
	if (PixelsPerCm < 1.0e-4)
	{
		return;
	}
	const double Cm = FVector2D::DotProduct(
		MouseDelta, ScreenAxis.GetSafeNormal()) / PixelsPerCm;
	if (!bGizmoDetached && FMath::Abs(Cm) <= 0.5) { return; }
	bGizmoDetached = true;
	ApplyGizmoTranslation(Cm);
}

void UCosmVabSubsystem::EndGizmoDrag()
{
	if (!bGizmoDragging)
	{
		return;
	}
	if (bGizmoDetached || (GizmoMode == ECosmVabGizmoMode::Yaw && !FMath::IsNearlyZero(GizmoAppliedYawDeg)))
	{
		SaveDragUndo(GizmoStartTransforms);
	}
	if (GizmoMode != ECosmVabGizmoMode::Yaw && bGizmoDetached)
	{
		CommitMovedBranch(GizmoSnapParent, GizmoSnapAttach);
	}
	bGizmoDragging = false;
	GizmoMode = ECosmVabGizmoMode::None;
	bGizmoSnapped = false;
	bGizmoDetached = false;
	GizmoSubtree.Reset();
	GizmoStartTransforms.Reset();
	Interaction = ECosmVabInteraction::Idle;
	InteractionHint.Reset();
	RefreshCraft();
}

void UCosmVabSubsystem::UpdatePreviewTransforms()
{
	TSet<int32> Updated;
	TSet<int32> UpdatedDetails;
	for (const int32 Index : GizmoSubtree)
	{
		if (!PartPreviewInstances.IsValidIndex(Index))
		{
			continue;
		}
		const FPreviewInstance& Ref = PartPreviewInstances[Index];
		if (PreviewBatches.IsValidIndex(Ref.Batch))
		{
			FCosmVabPreviewBatch& Batch = PreviewBatches[Ref.Batch];
			const auto& Part = Parts[Index];
			const auto Base = CosmVesselVisuals::GetBaseTransform(*Part.Part, Part.Transform);
			if (Batch.Transforms[Ref.Instance].Equals(Base, 0.0))
			{
				continue;
			}
			Batch.Transforms[Ref.Instance] = Base;
			Batch.Mesh->UpdateInstanceTransform(Ref.Instance, Base, false, false, true);
			const FTransform Pose(Part.Transform.GetRotation(), Part.Transform.GetLocation());
			for (auto It = PartDetails.CreateConstKeyIterator(Index); It; ++It)
			{
				const auto& DetailRef = It.Value();
				if (DetailMeshComponents.IsValidIndex(DetailRef.Batch))
				{
					DetailMeshComponents[DetailRef.Batch]->UpdateInstanceTransform(
						DetailRef.Instance, DetailRef.Relative * Pose, false, false, true);
					UpdatedDetails.Add(DetailRef.Batch);
				}
			}
			Updated.Add(Ref.Batch);
		}
	}
	for (const int32 Batch : Updated)
	{
		PreviewBatches[Batch].Mesh->MarkRenderStateDirty();
	}
	for (int32 Batch : UpdatedDetails) { DetailMeshComponents[Batch]->MarkRenderStateDirty(); }
	UpdateVisualHighlights();
}

void UCosmVabSubsystem::DrawGizmo()
{
	UWorld* World = GetWorld();
	if (!World || !Hangar || PendingPartId != NAME_None
		|| !Parts.IsValidIndex(SelectedIndex))
	{
		return;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		return;
	}
	const FTransform RootTransform = CraftRoot->GetComponentTransform();
	const FVector Center =
		RootTransform.TransformPosition(GetPartCenterLocal(SelectedIndex));
	const double AxisLength = GetGizmoAxisLengthCm();
	const FVector Axes[3] = {
		RootTransform.TransformVectorNoScale(FVector(1.0, 0.0, 0.0)),
		RootTransform.TransformVectorNoScale(FVector(0.0, 1.0, 0.0)),
		RootTransform.TransformVectorNoScale(FVector(0.0, 0.0, 1.0))
	};
		const FColor Colors[3] = {
			FColor(235, 80, 70), FColor(80, 220, 110), FColor(80, 140, 255)
		};
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const bool bActive =
				(Axis == 0 && GizmoMode == ECosmVabGizmoMode::AxisX)
				|| (Axis == 1 && GizmoMode == ECosmVabGizmoMode::AxisY)
				|| (Axis == 2 && GizmoMode == ECosmVabGizmoMode::AxisZ);
			const FColor Color = bActive ? FColor::Yellow : Colors[Axis];
			const FVector Start = Center + Axes[Axis] * (AxisLength * VabGizmoStartFraction);
			const FVector End = Center + Axes[Axis] * AxisLength;
			DrawDebugLine(World, Start, End, Color, false, 0.0f,
				SDPG_Foreground, 2.5f);
			DrawDebugSphere(World, End, 6.0f, 8, Color, false, 0.0f,
				SDPG_Foreground, 1.2f);
		}
		DrawDebugSphere(World, Center, 7.0f, 12, FColor::White, false,
			0.0f, SDPG_Foreground, 1.2f);

		// Yaw ring in the craft XY plane.
		const double RingRadius = AxisLength * 0.80;
	const bool bRingActive = GizmoMode == ECosmVabGizmoMode::Yaw;
	const FColor RingColor = bRingActive ? FColor::Yellow : FColor(80, 215, 255);
	constexpr int32 RingSegments = 48;
	FVector Prev;
	bool bHavePrev = false;
	for (int32 Index = 0; Index <= RingSegments; ++Index)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI
			* static_cast<double>(Index % RingSegments) / RingSegments;
		const FVector Point = RootTransform.TransformPosition(
			GetPartCenterLocal(SelectedIndex) + FVector(
				FMath::Cos(Angle) * RingRadius,
				FMath::Sin(Angle) * RingRadius, 0.0));
		if (bHavePrev)
		{
			DrawDebugLine(World, Prev, Point, RingColor, false, 0.0f,
				SDPG_Foreground, 2.0f);
		}
		Prev = Point;
		bHavePrev = true;
	}

	if (bGizmoSnapped || bPartDragSnapped)
	{
		DrawDebugSphere(World,
			RootTransform.TransformPosition(GizmoSnapPoint),
			10.0f, 10, FColor::Green, false, 0.0f,
			SDPG_Foreground, 2.0f);
	}
}

void UCosmVabSubsystem::UpdateHover()
{
	const int32 NewHovered = [this]() -> int32
	{
		if (!PC || !bInVab || bLaunching || IsAeroLabOpen())
		{
			return INDEX_NONE;
		}
		FHitResult Hit;
		if (PC->GetHitResultUnderCursor(ECC_Visibility, false, Hit))
		{
			return GetHitPartIndex(Hit);
		}
		return INDEX_NONE;
	}();
	if (NewHovered != HoveredIndex)
	{
		HoveredIndex = NewHovered;
		UpdateVisualHighlights();
	}
}

void UCosmVabSubsystem::HandleClick()
{
	if (!bInVab || bLaunching || !PC || IsAeroLabOpen() || bFairingDrawActive
		|| bPointerOverFloatingPanel)
	{
		// During fairing drawing the LMB press confirms a ring; clicks over the
		// floating part editor must never select or drag the part behind it.
		return;
	}
	if (Interaction != ECosmVabInteraction::Idle)
	{
		return;
	}
	FVector2D Cursor;
	if (!GetViewportCursorPosition(Cursor))
	{
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		if (!PC->GetMousePosition(MouseX, MouseY))
		{
			return;
		}
		Cursor = FVector2D(MouseX, MouseY);
	}
	if (!IsScreenInBuildArea(Cursor))
	{
		return;
	}
	if (!PendingPartId.IsNone())
	{
		if (DropPartAtScreen(PendingPartId, Cursor)) { PendingPartId = NAME_None; }
		return;
	}
	if (TryBeginGizmoDrag())
	{
		return;
	}
	FHitResult Hit;
	if (!PC->GetHitResultUnderCursor(ECC_Visibility, false, Hit))
	{
		return;
	}
	const int32 Index = GetHitPartIndex(Hit);
	if (!Parts.IsValidIndex(Index))
	{
		return;
	}

	SetSelectedIndex(Index);
	PressPartIndex = Index;
	PressStartMouse = Cursor;
	LastMouse = PressStartMouse;
	Interaction = ECosmVabInteraction::PartPress;
	InteractionHint = TEXT("Drag to move  |  Shift fine  |  Ctrl free  |  Esc cancel");
	Notify(FString::Printf(TEXT("Selected %s"), *Parts[Index].Part->DisplayName.ToString()));
}

void UCosmVabSubsystem::DrawVabDebug()
{
	UWorld* World = GetWorld();
	if (!World || !Parts.IsValidIndex(SelectedIndex)
		|| !PartPreviewInstances.IsValidIndex(SelectedIndex))
	{
		return;
	}
	const FPreviewInstance& Ref = PartPreviewInstances[SelectedIndex];
	if (PreviewBatches.IsValidIndex(Ref.Batch))
	{
		const UInstancedStaticMeshComponent* Mesh = PreviewBatches[Ref.Batch].Mesh;
		const FBoxSphereBounds Bounds = Mesh->GetStaticMesh()->GetBounds().TransformBy(
			Parts[SelectedIndex].Transform * Mesh->GetComponentTransform());
		DrawDebugBox(World, Bounds.Origin, Bounds.BoxExtent,
			FQuat::Identity, FColor::Yellow, false, 0.0f, 0, 2.0f);
	}
	DrawGizmo();

	if (PendingPartId == NAME_None)
	{
		return;
	}

	const FCosmVabPart& P = Parts[SelectedIndex];
	if (!P.Part)
	{
		return;
	}
	const double HalfZ = P.Part->Physics.SizeM.Z * 50.0;
	const double Radius =
		FMath::Max(P.Part->Physics.SizeM.X, P.Part->Physics.SizeM.Y) * 50.0;
	const FVector Center = P.Transform.GetLocation();
	const FVector Up = P.Transform.TransformVectorNoScale(FVector(0, 0, 1));
	const FTransform CraftToWorld = Hangar->GetCraftRoot()->GetComponentTransform();

	auto DrawNode = [&](const FVector& Pos, ECosmVabAttach Side)
	{
		const bool bFree = !IsNodeOccupied(SelectedIndex, Side);
		DrawDebugSphere(World, CraftToWorld.TransformPosition(Pos), 18.0f, 10,
			bFree ? FColor::Green : FColor::Red, false, 0.0f, 0, 2.0f);
	};
	DrawNode(Center + Up * HalfZ, ECosmVabAttach::Top);
	DrawNode(Center - Up * HalfZ, ECosmVabAttach::Bottom);
	for (int32 I = 0; I < 4; ++I)
	{
		const double Angle = UE_DOUBLE_PI * 0.5 * I;
		const FVector Dir = P.Transform.TransformVectorNoScale(
			FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0));
		DrawDebugSphere(World, CraftToWorld.TransformPosition(Center + Dir * Radius), 14.0f, 8,
			FColor::Cyan, false, 0.0f, 0, 2.0f);
	}
}

void UCosmVabSubsystem::CreateUI()
{
	if (ScreenWidget.IsValid() || !GEngine || !GEngine->GameViewport || !PC)
	{
		return;
	}
	ScreenWidget = SNew(SCosmVabScreen).Subsystem(this);
	GEngine->GameViewport->AddViewportWidgetContent(
		ScreenWidget.ToSharedRef(), 200);

	PC->SetShowMouseCursor(true);
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	if (GEngine && GEngine->GameViewport)
	{
		InputMode.SetWidgetToFocus(
			GEngine->GameViewport->GetGameViewportWidget());
	}
	PC->SetInputMode(InputMode);
}

bool UCosmVabSubsystem::OpenAeroLab()
{
	if (!bInVab || bLaunching || !PreviewDefinition || PreviewDefinition->Parts.IsEmpty()
		|| !GEngine || !GEngine->GameViewport || !ScreenWidget || AeroLabWidget) { return false; }
	if (!AeroLabBaseline) { AeroLabBaseline = MakeShared<CosmAeroLab::FBaseline>(); }
	AeroLabWidget = CosmAeroLab::Create(*this, *PreviewDefinition, AeroLabBaseline.ToSharedRef());
	// Engine messages paint above Slate. Preserve the display preference and queued messages.
	bDebugBeforeLab = GEngine->bEnableOnScreenDebugMessagesDisplay;
	GEngine->bEnableOnScreenDebugMessagesDisplay = false;
	ScreenWidget->SetEnabled(false);
	GEngine->GameViewport->AddViewportWidgetContent(AeroLabWidget.ToSharedRef(), 210);
	return true;
}

void UCosmVabSubsystem::CloseAeroLab()
{
	if (!AeroLabWidget) { return; }
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(AeroLabWidget.ToSharedRef());
	}
	if (GEngine) { GEngine->bEnableOnScreenDebugMessagesDisplay = bDebugBeforeLab; }
	AeroLabWidget.Reset();
	if (ScreenWidget) { ScreenWidget->SetEnabled(true); }
}

void UCosmVabSubsystem::RemoveUI()
{
	CloseAeroLab();
	AeroLabBaseline.Reset();
	if (ScreenWidget.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(
			ScreenWidget.ToSharedRef());
	}
	ScreenWidget.Reset();
}
