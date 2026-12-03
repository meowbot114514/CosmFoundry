#include "CosmVabSubsystem.h"

#include "CosmPlanetSceneSubsystem.h"
#include "CosmContentCatalog.h"

#include "CosmArchTrace.h"

#include "CosmVabHangar.h"
#include "CosmVabPawn.h"
#include "CosmVabScreen.h"
#include "CosmPlayerController.h"
#include "CosmLocalMapActor.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmSessionSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "CosmPlanetActor.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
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

namespace
{
	constexpr double VabG0 = 9.80665;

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
	RemoveUI();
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

	UpdateGizmoDrag();
	if (!bGizmoDragging)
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

bool UCosmVabSubsystem::EnterVab(ACosmPlayerController* InPC)
{
	COSM_ARCH_SCOPE_CAT(TEXT("EnterVab"), TEXT("VAB"));
	if (bInVab)
	{
		return true;
	}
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
	LoadCatalog();
	// A shed kept after a previous rollout is replaced by the new one.
	for (TActorIterator<ACosmVabHangar> It(World); It; ++It)
	{
		It->Destroy();
	}
	BuildDefaultCraft();

	FVector Up = FVector::UpVector;
	FVector HangarWorld = Vessel->GetActorLocation();
	FRotator HangarRot = Vessel->GetActorRotation();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();

	// The separate surface world uses a high-precision local tile. The same
	// local map is also spawned in the shared space world for seamless EVA;
	// use it whenever the vessel is standing on/near that tile, not only in
	// the dedicated surface level.
	LocalMap = nullptr;
	bLocalMapMode = false;
	for (TActorIterator<ACosmLocalMapActor> It(World); It; ++It)
	{
		ACosmLocalMapActor* Map = *It;
		if (!Map)
		{
			continue;
		}
		const FVector2D L = Map->GetLandingPointLocalM();
		const FVector MapGroundWorld = Map->LocalToWorldCm(
			L.X, L.Y, Map->GetGroundZLocal(L.X, L.Y));
		if (PC->IsSurfaceWorld()
			|| FVector::Dist(MapGroundWorld, Vessel->GetActorLocation())
				< 50000.0)
		{
			LocalMap = Map;
			break;
		}
	}
	if (LocalMap)
	{
		bLocalMapMode = true;
		const FVector2D Landing2D = LocalMap->GetLandingPointLocalM();
		const double GroundZ = LocalMap->GetGroundZLocal(
			Landing2D.X, Landing2D.Y);
		HangarWorld = LocalMap->LocalToWorldCm(
			Landing2D.X, Landing2D.Y, GroundZ + 0.02);
		Up = LocalMap->GetActorUpVector().GetSafeNormal();
		if (Up.IsNearlyZero())
		{
			Up = FVector::UpVector;
		}
		FVector East = LocalMap->GetLandingEast().GetSafeNormal();
		if (East.IsNearlyZero())
		{
			East = FVector::CrossProduct(
				FVector::RightVector, Up).GetSafeNormal();
		}
		HangarRot = FRotationMatrix::MakeFromXZ(East, Up).Rotator();
		LocalMapPrevFocus = LocalMap->GetStreamingFocus();
		bLocalMapTickWasEnabled = LocalMap->IsActorTickEnabled();
		UE_LOG(LogTemp, Display,
			TEXT("CosmVab: surface local map groundZ=%.2fm world=%s"),
			GroundZ, *HangarWorld.ToCompactString());
	}
	else
	{
		LocateHomeBody();
		if (!ComputeSiteTransform(SelectedSite, HangarWorld, HangarRot, Up))
		{
			// Fallback: keep the VAB near the vessel if the planet list is
			// not ready yet.
			HangarWorld = Vessel->GetActorLocation();
			Up = Vessel->GetActorUpVector();
			HangarRot = FRotationMatrix::MakeFromZ(Up).Rotator();
		}

		// Anchor the floating origin at the pad before spawning the bay.
		// This keeps the hangar and preview at local coordinates near zero.
		if (Origin)
		{
			const FVector SiteUniM = Origin->ToUniverseM(HangarWorld);
			Origin->SetRebaseEnabled(false);
			// Keep the SOI frame drag enabled: it moves the universe origin
			// with the planet, which is what keeps the ground fixed under
			// the static hangar.
			Origin->SetFrameDragEnabled(true);
			Origin->InitializeOriginAt(SiteUniM);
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
		return false;
	}
	VabPawn->SetBaseRotation(HangarRot);
	VabPawn->SetInteriorBounds(Hangar->GetActorLocation(), 6000.0f, 8000.0f);
	VabPawn->SetHangarYaw(135.0f);
	VabPawn->FocusOn(
		Hangar->GetCraftWorldLocation() + Up * 1300.0, 3500.0f);

	if (bLocalMapMode && LocalMap)
	{
		// Freeze the local tile once the bay is placed. Its chunks are
		// already built around the landing point; stopping the streaming
		// tick removes the remaining frame-to-frame ground regeneration.
		LocalMap->SetStreamingFocus(Hangar);
		LocalMap->SetActorTickEnabled(false);
	}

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

	RebuildPreview();
	RecomputeStats();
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
	if (bApplyCraft)
	{
		ApplyCraftToVessel();
	}

	RemoveUI();
	bInVab = false;
	bLaunching = false;
	LaunchTimer = 0.0f;

	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	const bool bKeepHangar = bKeepHangarOnLaunch && Hangar && Origin;
	FVector KeptHangarUniM = FVector::ZeroVector;
	if (bKeepHangar)
	{
		KeptHangarUniM = Origin->ToUniverseM(Hangar->GetActorLocation());
	}
	AVessel* ReturnVessel = LaunchVessel
		? LaunchVessel.Get() : SourceVessel.Get();
	if (Origin && ReturnVessel)
	{
		// Re-anchor the floating origin to the ship that will be controlled
		// after the VAB: the new pad vessel for a launch, otherwise the source.
		Origin->SetFrameDragEnabled(true);
		Origin->SetRebaseEnabled(true);
		Origin->InitializeOriginAt(ReturnVessel->GetUniversePosMeters());
		ReturnVessel->SetActorLocation(
			Origin->ToWorldCm(ReturnVessel->GetUniversePosMeters()));
	}
	if (bKeepHangar && Origin && Hangar)
	{
		// Keep the shed at the pad under the new origin mapping, then pin it
		// to the body so it stays on the base while the planet coasts.
		Hangar->SetActorLocation(Origin->ToWorldCm(KeptHangarUniM));
		AnchorHangarToBody(Hangar);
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

	if (LaunchVessel)
	{
		if (Origin)
		{
			LaunchVessel->SetActorLocation(
				Origin->ToWorldCm(LaunchVessel->GetUniversePosMeters()));
		}
		if (PC)
		{
			PC->Possess(LaunchVessel);
			if (bHasLaunchView)
			{
				PC->SetControlRotation(LaunchViewRotation);
			}
		}
		if (Origin)
		{
			Origin->SetFocusActor(LaunchVessel);
		}
	}
	else if (SourceVessel)
	{
		if (PC)
		{
			PC->Possess(SourceVessel);
			if (bHasLaunchView)
			{
				PC->SetControlRotation(LaunchViewRotation);
			}
		}
		if (Origin)
		{
			Origin->SetFocusActor(SourceVessel);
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
	for (TObjectPtr<UStaticMeshComponent>& Mesh : PreviewMeshes)
	{
		if (Mesh)
		{
			Mesh->DestroyComponent();
		}
	}
	PreviewMeshes.Reset();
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

	SelectedIndex = INDEX_NONE;
	HoveredIndex = INDEX_NONE;
	PendingPartId = NAME_None;
	if (LocalMap)
	{
		LocalMap->SetStreamingFocus(LocalMapPrevFocus.Get());
		LocalMap->SetActorTickEnabled(bLocalMapTickWasEnabled);
		LocalMap = nullptr;
	}
	bLocalMapMode = false;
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
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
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

	if (!StarLight.IsValid() || !StarFillLight.IsValid())
	{
		TArray<ADirectionalLight*> Found;
		for (TActorIterator<ADirectionalLight> It(World); It; ++It)
		{
			if (It->ActorHasTag(TEXT("CosmOwned")))
			{
				Found.Add(*It);
			}
		}
		ADirectionalLight* Sun = nullptr;
		ADirectionalLight* Fill = nullptr;
		for (ADirectionalLight* L : Found)
		{
			if (!L)
			{
				continue;
			}
			const UDirectionalLightComponent* C =
				Cast<UDirectionalLightComponent>(L->GetLightComponent());
			if (!C)
			{
				continue;
			}
			if (C->IsUsedAsAtmosphereSunLight())
			{
				Sun = L;
			}
			else if (!Fill && C->Intensity < 1.0f)
			{
				Fill = L;
			}
		}
		if (!Sun)
		{
			float Best = -1.0f;
			for (ADirectionalLight* L : Found)
			{
				const UDirectionalLightComponent* C =
					Cast<UDirectionalLightComponent>(L->GetLightComponent());
				if (C && C->Intensity > Best)
				{
					Best = C->Intensity;
					Sun = L;
				}
			}
		}
		if (!Fill && Found.Num() > 1)
		{
			float Best = TNumericLimits<float>::Max();
			for (ADirectionalLight* L : Found)
			{
				if (L == Sun)
				{
					continue;
				}
				const UDirectionalLightComponent* C =
					Cast<UDirectionalLightComponent>(L->GetLightComponent());
				if (C && C->Intensity < Best)
				{
					Best = C->Intensity;
					Fill = L;
				}
			}
		}
		StarLight = Sun;
		StarFillLight = Fill;
	}

	if (ADirectionalLight* Sun = StarLight.Get())
	{
		Sun->SetActorRotation(
			FRotationMatrix::MakeFromX(-ToStar).Rotator());
	}
	if (ADirectionalLight* Fill = StarFillLight.Get())
	{
		Fill->SetActorRotation(
			FRotationMatrix::MakeFromX(ToStar).Rotator());
	}

	// Day: bay lights dim and the star does the work. Night: bay lights ramp
	// up so the interior stays readable while the exterior goes dark.
	Hangar->SetInteriorLightScale(
		FMath::Lerp(1.0f, 0.55f, static_cast<float>(DayT)));

	const float Bias = IsFreeCamera()
		? -1.0f
		: FMath::Lerp(0.45f, -0.35f, static_cast<float>(DayT));
	for (TActorIterator<APostProcessVolume> It(World); It; ++It)
	{
		if (It->ActorHasTag(TEXT("CosmOwned")) && It->bUnbound)
		{
			It->Settings.bOverride_AutoExposureBias = true;
			It->Settings.AutoExposureBias = Bias;
			break;
		}
	}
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
	Catalog.Reset();
	if (const UCosmContentCatalog* Content = UCosmContentCatalog::Get(*this))
	{
		Catalog = Content->ListParts();
	}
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
		GroundHeightM = Planet->GetHeightAtDirMeters(LocalDir);
		WorldUp = Planet->GetActorQuat()
			.RotateVector(LocalDir).GetSafeNormal();
	}
	// Fixed pads sit at sea level if the mapped coordinate lands in water.
	GroundHeightM = FMath::Max(GroundHeightM, 0.0);

	const FVector PlanetUp = WorldUp;
	const FVector SurfaceUniM = Info.UniPosM + PlanetUp
		* (Info.SurfaceRadiusM + GroundHeightM);
	FVector FinalWorldPos = Origin->ToWorldCm(SurfaceUniM);
	FVector FinalUp = PlanetUp;

	// Prefer the actual rendered/collision surface at the mapped point. The
	// PQS tile is the authority; the geography sampler is only the fallback
	// when the near tile has no query collision.
	if (World)
	{
		const FVector TraceStart = Origin->ToWorldCm(
			SurfaceUniM + PlanetUp * 20000.0);
		const FVector TraceEnd = Origin->ToWorldCm(
			SurfaceUniM - PlanetUp * 20000.0);
		FHitResult Hit;
		FCollisionQueryParams Params(TEXT("CosmVabGround"), false);
		if (Hangar)
		{
			Params.AddIgnoredActor(Hangar.Get());
		}
		if (SourceVessel)
		{
			Params.AddIgnoredActor(SourceVessel.Get());
		}
		if (World->LineTraceSingleByChannel(
			Hit, TraceStart, TraceEnd, ECC_WorldStatic, Params)
			&& Hit.bBlockingHit)
		{
			FinalWorldPos = Hit.ImpactPoint;
			FVector Normal = Hit.ImpactNormal.GetSafeNormal();
			// A 400 m bay should not follow every local bump. Clamp the
			// slope alignment to 2 degrees, which removes the visible step
			// on gentle terrain without tilting the building dramatically.
			const double Dot = FMath::Clamp(
				FVector::DotProduct(PlanetUp, Normal), -1.0, 1.0);
			const double Angle = FMath::Acos(Dot);
			const double MaxAngle = FMath::DegreesToRadians(2.0);
			if (Angle > MaxAngle && Angle > 1.0e-4)
			{
				const FVector Axis = FVector::CrossProduct(
					PlanetUp, Normal).GetSafeNormal();
				if (!Axis.IsNearlyZero())
				{
					Normal = PlanetUp.RotateAngleAxis(
						FMath::RadiansToDegrees(MaxAngle), Axis);
				}
			}
			FinalUp = Normal.GetSafeNormal();
			UE_LOG(LogTemp, Display,
				TEXT("CosmVab: ground trace hit=%s normal=%s tileZ=%.1fm"),
				*Hit.ImpactPoint.ToCompactString(),
				*Hit.ImpactNormal.ToCompactString(),
				(Origin->ToUniverseM(Hit.ImpactPoint)
					- Info.UniPosM).Size() - Info.SurfaceRadiusM);
		}
		else
		{
			UE_LOG(LogTemp, Display,
				TEXT("CosmVab: ground trace missed; using geography height %.1fm"),
				GroundHeightM);
		}
	}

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
	if (!Orbit->GetBodyPosition(Orbit->GetRootBodyHandle(), StarUniM))
	{
		OutLog = TEXT("star position unavailable");
		return false;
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
	auto MatchesSite = [&](const FVector& Dir, double MaxHeightAboveSeaM,
		double& OutHeightM)
	{
		OutHeightM = Planet->GetHeightAtDirMeters(Dir);
		if (Definition->bHasOcean && OutHeightM < SeaLevelM + 25.0)
		{
			return false;
		}
		if (OutHeightM > SeaLevelM + MaxHeightAboveSeaM)
		{
			return false;
		}
		// Reject a footprint whose surrounding ring drops into water or climbs
		// a steep slope. ~500 m radius on a 2,000 km world.
		const FVector Ref = FMath::Abs(Dir.Z) > 0.9
			? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
		const FVector T1 = FVector::CrossProduct(Dir, Ref).GetSafeNormal();
		const FVector T2 = FVector::CrossProduct(Dir, T1).GetSafeNormal();
		constexpr double RingRad = 0.00025;
		double MinH = OutHeightM;
		double MaxH = OutHeightM;
		for (int32 Ring = 0; Ring < 8; ++Ring)
		{
			const double Angle = 2.0 * UE_DOUBLE_PI
				* static_cast<double>(Ring) / 8.0;
			const FVector Sample = (Dir
				+ T1 * (FMath::Cos(Angle) * RingRad)
				+ T2 * (FMath::Sin(Angle) * RingRad)).GetSafeNormal();
			const double H = Planet->GetHeightAtDirMeters(Sample);
			MinH = FMath::Min(MinH, H);
			MaxH = FMath::Max(MaxH, H);
		}
		if (Definition->bHasOcean && MinH < SeaLevelM + 5.0)
		{
			return false;
		}
		return MaxH - MinH < 350.0;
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
					const double HeightAboveSeaM =
						FMath::Max(HeightM - SeaLevelM, 0.0);
					const double Score = FMath::Abs(OffsetDeg) * 0.4
						+ FMath::Abs(LatDeg) * 1.5
						+ HeightAboveSeaM * 0.01;
					if (Score < Best.Score)
					{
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
	OutLog = FString::Printf(
		TEXT("sunlit equator base lat=%.3f lon=%.3f height=%.0f m (sea %.0f, sun zenith %.1f deg)"),
		OutLatDeg, OutLonDeg, FoundHeightM, SeaLevelM, ZenithDeg);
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
					PosUniM - Info.UniPosM,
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
		PosUniM - Info.UniPosM,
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
	const UCosmContentCatalog* Content = UCosmContentCatalog::Get(*this);
	return Content ? Content->ResolvePart(PartId) : nullptr;
}

void UCosmVabSubsystem::BuildDefaultCraft()
{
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
		CraftName = Config.CraftName;
		UndoStack.Reset();
		RedoStack.Reset();
		SelectedIndex = INDEX_NONE;
		ActiveStage = 0;
		RebuildPreview();
		RecomputeStats();
	}
}

void UCosmVabSubsystem::NewEmptyCraft()
{
	PushUndo();
	Parts.Reset();
	SelectedIndex = INDEX_NONE;
	HoveredIndex = INDEX_NONE;
	PendingPartId = NAME_None;
	CraftName = TEXT("Untitled Craft");
	RebuildPreview();
	RecomputeStats();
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
		P.PartId = Inst.Part->PartId;
		P.Part = Inst.Part;
		P.Transform = Inst.RelTransform;
		P.Stage = Inst.Stage;
		P.Parent = INDEX_NONE;
		P.ParentAttach = ECosmVabAttach::Root;
	}

	if (bSitOnPad && Parts.Num() > 0)
	{
		// The catalog recipe is authored around the pod. Shift the whole
		// stack so its lowest engine sits on the platform, without changing
		// any relative geometry.
		double MinZ = TNumericLimits<double>::Max();
		for (const FCosmVabPart& P : Parts)
		{
			const double HalfZ = P.Part ? P.Part->MeshScaleM.Z * 50.0 : 0.0;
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
	else
	{
		Extra = FString::Printf(TEXT("%.1f t"), Part->DryMassKg / 1000.0);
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
	const double ParentHalfZ = Parent.Part ? Parent.Part->MeshScaleM.Z * 50.0 : 0.0;
	const double ChildHalfZ = Child.MeshScaleM.Z * 50.0;
	const double ParentRadius = Parent.Part
		? FMath::Max(Parent.Part->MeshScaleM.X, Parent.Part->MeshScaleM.Y) * 50.0
		: 0.0;
	const double ChildRadius =
		FMath::Max(Child.MeshScaleM.X, Child.MeshScaleM.Y) * 50.0;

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
		if (Dir.SizeSquared() < 1.0)
		{
			Dir = PT.TransformVectorNoScale(FVector(1.0, 0.0, 0.0));
		}
		Dir.Normalize();
		Loc += Dir * (ParentRadius + ChildRadius);
		// Keep the child's long axis aligned with the parent; only the
		// radial yaw changes so fins point outward.
		Rot = FRotator(PT.Rotator().Pitch, Dir.Rotation().Yaw, PT.Rotator().Roll);
		break;
	}
	}

	return FTransform(Rot, Loc, Child.MeshScaleM);
}

bool UCosmVabSubsystem::IsNodeOccupied(int32 ParentIndex, ECosmVabAttach Side) const
{
	for (const FCosmVabPart& P : Parts)
	{
		if (P.Parent == ParentIndex && P.ParentAttach == Side)
		{
			return true;
		}
	}
	return false;
}

void UCosmVabSubsystem::AddPart(
	UPartDefinition* Part, const FTransform& Transform, int32 Stage,
	int32 Parent, ECosmVabAttach Attach, int32 SymmetryGroup,
	int32 SymmetryIndex, int32 InSymmetryCount)
{
	if (!Part)
	{
		return;
	}
	FCosmVabPart& P = Parts.AddDefaulted_GetRef();
	P.PartId = Part->PartId;
	P.Part = Part;
	P.Transform = Transform;
	P.Stage = FMath::Clamp(Stage, 0, 7);
	P.Parent = Parent;
	P.ParentAttach = Attach;
	P.SymmetryGroup = SymmetryGroup;
	P.SymmetryIndex = SymmetryIndex;
	P.SymmetryCount = InSymmetryCount;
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
			FVector(0.0, 0.0, Child->MeshScaleM.Z * 50.0),
			Child->MeshScaleM);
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

		if (Side == ECosmVabAttach::Radial && SymmetryCount > 1)
		{
			const FTransform& PT = Parent.Transform;
			const FVector X = PT.TransformVectorNoScale(FVector(1.0, 0.0, 0.0));
			const int32 Group = NextSymmetryGroup++;
			for (int32 I = 0; I < SymmetryCount; ++I)
			{
				const double Angle = 2.0 * UE_DOUBLE_PI * I / SymmetryCount;
				const FVector Dir =
					PT.TransformVectorNoScale(FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0));
				const FTransform T = MakeAttachTransform(ParentIndex, Side, Dir, *Child);
				AddPart(Child, T, Stage, ParentIndex, Side, Group, I, SymmetryCount);
			}
		}
		else
		{
			const FVector Dir = Parent.Transform.TransformVectorNoScale(
				FVector(1.0, 0.0, 0.0));
			const FTransform T = MakeAttachTransform(ParentIndex, Side, Dir, *Child);
			AddPart(Child, T, Stage, ParentIndex, Side, INDEX_NONE, 0, 1);
		}
		SelectedIndex = Parts.Num() - 1;
	}

	PendingPartId = NAME_None;
	ActiveStage = Parts.IsValidIndex(SelectedIndex) ? Parts[SelectedIndex].Stage : 0;
	RebuildPreview();
	RecomputeStats();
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

	const FVector ParentLoc = Parts[ParentIndex].Transform.GetLocation();
	FVector Dir = HitWorld - ParentLoc;
	const FVector Up = Parts[ParentIndex].Transform.TransformVectorNoScale(
		FVector(0.0, 0.0, 1.0));
	Dir -= Up * FVector::DotProduct(Dir, Up);
	if (Dir.SizeSquared() < 1.0)
	{
		Dir = Parts[ParentIndex].Transform.TransformVectorNoScale(
			FVector(1.0, 0.0, 0.0));
	}
	Dir.Normalize();

	PushUndo();
	const FCosmVabPart& Parent = Parts[ParentIndex];
	int32 Stage = Parent.Stage;
	if (Side == ECosmVabAttach::Top && Parent.Part && Parent.Part->bDecoupler)
	{
		Stage = FMath::Min(Stage + 1, 7);
	}

	if (Side == ECosmVabAttach::Radial && SymmetryCount > 1)
	{
		const int32 Group = NextSymmetryGroup++;
		for (int32 I = 0; I < SymmetryCount; ++I)
		{
			const double BaseAngle = FMath::Atan2(Dir.Y, Dir.X);
			const double Angle = BaseAngle
				+ 2.0 * UE_DOUBLE_PI * I / SymmetryCount;
			const FVector RotDir(
				FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
			const FTransform T = MakeAttachTransform(
				ParentIndex, Side, RotDir, *Child);
			AddPart(Child, T, Stage, ParentIndex, Side, Group, I, SymmetryCount);
		}
	}
	else
	{
		const FTransform T = MakeAttachTransform(ParentIndex, Side, Dir, *Child);
		AddPart(Child, T, Stage, ParentIndex, Side, INDEX_NONE, 0, 1);
	}

	SelectedIndex = Parts.Num() - 1;
	PendingPartId = NAME_None;
	ActiveStage = Parts.IsValidIndex(SelectedIndex) ? Parts[SelectedIndex].Stage : 0;
	RebuildPreview();
	RecomputeStats();
}

void UCosmVabSubsystem::DeleteSelected()
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return;
	}
	PushUndo();

	TSet<int32> Remove;
	Remove.Add(SelectedIndex);
	bool bChanged = true;
	while (bChanged)
	{
		bChanged = false;
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			if (Remove.Contains(I))
			{
				continue;
			}
			if (Remove.Contains(Parts[I].Parent))
			{
				Remove.Add(I);
				bChanged = true;
			}
		}
	}

	TArray<int32> Remap;
	Remap.Init(INDEX_NONE, Parts.Num());
	TArray<FCosmVabPart> Kept;
	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		if (Remove.Contains(I))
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
	SelectedIndex = INDEX_NONE;
	RebuildPreview();
	RecomputeStats();
}

void UCosmVabSubsystem::DuplicateSelected()
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return;
	}
	PushUndo();
	FCosmVabPart Copy = Parts[SelectedIndex];
	Copy.Transform.AddToTranslation(FVector(200.0, 0.0, 0.0));
	Parts.Add(Copy);
	SelectedIndex = Parts.Num() - 1;
	RebuildPreview();
	RecomputeStats();
}

void UCosmVabSubsystem::MoveSelectedStage(int32 Delta)
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return;
	}
	PushUndo();
	Parts[SelectedIndex].Stage = FMath::Clamp(
		Parts[SelectedIndex].Stage + Delta, 0, 7);
	ActiveStage = Parts[SelectedIndex].Stage;
	RebuildPreview();
	RecomputeStats();
}

void UCosmVabSubsystem::RotateSelected(bool bYaw)
{
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return;
	}
	PushUndo();
	FRotator Rot = Parts[SelectedIndex].Transform.Rotator();
	if (bYaw)
	{
		Rot.Yaw += 90.0;
	}
	else
	{
		Rot.Pitch += 180.0;
	}
	Parts[SelectedIndex].Transform.SetRotation(Rot.Quaternion());
	RebuildPreview();
	RecomputeStats();
}

void UCosmVabSubsystem::AutoStage()
{
	if (Parts.Num() == 0)
	{
		return;
	}
	PushUndo();
	TArray<int32> NewStages;
	NewStages.Init(INDEX_NONE, Parts.Num());

	TFunction<int32(int32)> Compute = [&](int32 Index) -> int32
	{
		if (!Parts.IsValidIndex(Index))
		{
			return 0;
		}
		if (NewStages[Index] != INDEX_NONE)
		{
			return NewStages[Index];
		}
		const FCosmVabPart& P = Parts[Index];
		int32 Stage = P.Stage;
		if (Parts.IsValidIndex(P.Parent))
		{
			const int32 ParentStage = Compute(P.Parent);
			Stage = ParentStage;
			if (P.ParentAttach == ECosmVabAttach::Top
				&& Parts[P.Parent].Part
				&& Parts[P.Parent].Part->bDecoupler)
			{
				Stage = ParentStage + 1;
			}
		}
		NewStages[Index] = FMath::Clamp(Stage, 0, 7);
		return NewStages[Index];
	};

	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		Parts[I].Stage = Compute(I);
	}
	RebuildPreview();
	RecomputeStats();
	Notify(TEXT("Auto-stage applied from decoupler boundaries."));
}

void UCosmVabSubsystem::CancelPending()
{
	if (PendingPartId != NAME_None)
	{
		PendingPartId = NAME_None;
		Notify(TEXT("Placement cancelled."));
	}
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

void UCosmVabSubsystem::Undo()
{
	if (UndoStack.Num() == 0)
	{
		return;
	}
	RedoStack.Add(Parts);
	Parts = UndoStack.Pop();
	SelectedIndex = INDEX_NONE;
	RebuildPreview();
	RecomputeStats();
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
	SelectedIndex = INDEX_NONE;
	RebuildPreview();
	RecomputeStats();
	Notify(TEXT("Redo"));
}

void UCosmVabSubsystem::RebuildPreview()
{
	for (TObjectPtr<UStaticMeshComponent>& Mesh : PreviewMeshes)
	{
		if (Mesh)
		{
			Mesh->DestroyComponent();
		}
	}
	PreviewMeshes.Reset();

	if (!Hangar)
	{
		return;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	if (!CraftRoot)
	{
		return;
	}

	static TWeakObjectPtr<UMaterialInterface> BaseMaterial;
	if (!BaseMaterial.IsValid())
	{
		BaseMaterial = LoadObject<UMaterialInterface>(
			nullptr,
			TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	}

	for (const FCosmVabPart& P : Parts)
	{
		if (!P.Part)
		{
			continue;
		}
		UStaticMesh* Mesh = P.Part->Mesh.LoadSynchronous();
		if (!Mesh)
		{
			Mesh = LoadVabShape(P.Part->Shape);
		}
		if (!Mesh)
		{
			continue;
		}

		UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(
			Hangar, *FString::Printf(TEXT("VabPart_%d"), PreviewMeshes.Num()));
		Comp->SetMobility(EComponentMobility::Movable);
		Comp->SetStaticMesh(Mesh);
		Comp->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Comp->SetCollisionResponseToAllChannels(ECR_Ignore);
		Comp->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
		Comp->SetGenerateOverlapEvents(false);
		Comp->SetCastShadow(true);
		Comp->RegisterComponent();
		Comp->AttachToComponent(
			CraftRoot, FAttachmentTransformRules::KeepRelativeTransform);
		Comp->SetRelativeTransform(P.Transform);

		if (UMaterialInterface* Base = BaseMaterial.Get())
		{
			if (UMaterialInstanceDynamic* MID =
				UMaterialInstanceDynamic::Create(Base, Comp))
			{
				MID->SetVectorParameterValue(TEXT("Color"), P.Part->Tint);
				Comp->SetMaterial(0, MID);
			}
		}

		PreviewMeshes.Add(Comp);
	}
}

void UCosmVabSubsystem::RecomputeStats()
{
	ValidationErrors.Reset();
	ValidationWarnings.Reset();
	StageInfos.Reset();
	MaxStage = 0;

	for (const FCosmVabPart& P : Parts)
	{
		MaxStage = FMath::Max(MaxStage, P.Stage);
		if (P.Parent < INDEX_NONE || P.Parent >= Parts.Num())
		{
			ValidationErrors.Add(TEXT("A part has an invalid parent link."));
		}
	}

	UVesselDefinition* Def = BuildDefinition(this);
	PreviewDefinition = Def;
	Stats = Def ? CosmVesselAssembler::ComputeStats(*Def, 0)
		: FCosmVesselStats();

	const int32 StageCount = FMath::Max(
		Stats.StageCount, Parts.Num() > 0 ? MaxStage + 1 : 0);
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
		for (const FCosmVabPart& P : Parts)
		{
			if (P.Stage == S)
			{
				++Info.PartCount;
			}
		}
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
	for (const FCosmVabPart& P : Parts)
	{
		if (!P.Part)
		{
			continue;
		}
		CommandParts += P.Part->bIsCommand ? 1 : 0;
		Engines += P.Part->HasEngine() ? 1 : 0;
		Decouplers += P.Part->bDecoupler ? 1 : 0;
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
	if (Parts.Num() > 0 && MaxStage == 0)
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
	for (const FCosmVabPart& P : Parts)
	{
		if (!P.Part)
		{
			continue;
		}
		// Each definition owns fresh part objects so the vessel never
		// references the editor's transient catalog instances.
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Def, P.PartId);
		if (!Part)
		{
			Part = P.Part;
		}
		FCosmVesselPartInstance& Inst = Def->Parts.AddDefaulted_GetRef();
		Inst.Part = Part;
		Inst.Stage = P.Stage;
		Inst.RelTransform = P.Transform;
	}
	return Def;
}

void UCosmVabSubsystem::ApplyCraftToVessel()
{
	COSM_ARCH_SCOPE_CAT(TEXT("ApplyCraftToVessel"), TEXT("VAB"));
	if (!SourceVessel)
	{
		return;
	}
	UVesselDefinition* Def = BuildDefinition(SourceVessel);
	if (Def)
	{
		SourceVessel->ApplyCraftDefinition(Def);
	}
}

FString UCosmVabSubsystem::GetSummary() const
{
	if (Parts.Num() == 0)
	{
		return TEXT("No craft\nPick a part from the catalog.");
	}
	return FString::Printf(
		TEXT("%s\n%d parts   %d stages\nwet %.0f kg   dry %.0f kg\nthrust %.0f kN   TWR %.2f\ndV %.0f m/s"),
		*CraftName, Stats.PartCount, FMath::Max(Stats.StageCount, MaxStage + 1),
		Stats.WetMassKg, Stats.DryMassKg,
		Stats.MaxThrustN / 1000.0, Stats.LaunchTWR, Stats.DeltaVMps);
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
	return FString::Printf(
		TEXT("%s\n%s\n%.2f t dry   %.0f kg fuel\n%.0f kN   Isp %.0f s\n%.2f x %.2f x %.2f m\nstage %d   sym %s   parent %s"),
		*P.Part->DisplayName.ToString(),
		*CategoryName(P.Part->Category),
		P.Part->DryMassKg / 1000.0,
		P.Part->Tank.CapacityKg,
		P.Part->Engine.MaxThrustN / 1000.0,
		P.Part->Engine.IspSec,
		P.Part->MeshScaleM.X, P.Part->MeshScaleM.Y, P.Part->MeshScaleM.Z,
		P.Stage, *SymText, *ParentText);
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
	if (GEngine)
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
	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("format"), TEXT("cosmfoundry.vab.craft"));
	Root->SetNumberField(TEXT("schema"), 1);
	Root->SetStringField(TEXT("game_version"), TEXT("0.1.0"));
	Root->SetStringField(TEXT("name"), CraftName);

	TArray<TSharedPtr<FJsonValue>> PartArray;
	for (const FCosmVabPart& P : Parts)
	{
		if (!P.Part)
		{
			continue;
		}
		TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("part_id"), P.PartId.ToString());
		O->SetNumberField(TEXT("stage"), P.Stage);
		O->SetNumberField(TEXT("parent"), P.Parent);
		O->SetNumberField(TEXT("attach"), static_cast<int32>(P.ParentAttach));
		O->SetNumberField(TEXT("sym_group"), P.SymmetryGroup);
		O->SetNumberField(TEXT("sym_index"), P.SymmetryIndex);
		O->SetNumberField(TEXT("sym_count"), P.SymmetryCount);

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

	FString Json;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	if (!FJsonSerializer::Serialize(Root.ToSharedRef(), Writer))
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
		FVector Scale = Part->MeshScaleM;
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
	}

	if (Loaded.Num() == 0)
	{
		Notify(TEXT("Craft file had no resolvable parts."), true);
		return false;
	}

	for (int32 Index = 0; Index < Loaded.Num(); ++Index)
	{
		int32 Parent = Loaded[Index].Parent;
		int32 Visited = 0;
		while (Parent != INDEX_NONE)
		{
			if (!Loaded.IsValidIndex(Parent) || Parent == Index || ++Visited >= Loaded.Num())
			{
				Notify(FString::Printf(TEXT("Craft part %d has an invalid attachment chain."), Index), true);
				return false;
			}
			Parent = Loaded[Parent].Parent;
		}
	}

	PushUndo();
	Parts = MoveTemp(Loaded);
	if (bUseSavedName)
	{
		FString Name;
		if (Root->TryGetStringField(TEXT("name"), Name) && !Name.IsEmpty())
		{
			SetCraftName(Name);
		}
	}
	SelectedIndex = INDEX_NONE;
	PendingPartId = NAME_None;
	RebuildPreview();
	RecomputeStats();
	Notify(FString::Printf(TEXT("Loaded %s (%d parts)"), *Path, Parts.Num()));
	return true;
}

void UCosmVabSubsystem::StartLaunch()
{
	COSM_ARCH_SCOPE_CAT(TEXT("StartLaunch"), TEXT("VAB"));
	if (bLaunching)
	{
		return;
	}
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

	UVesselDefinition* Definition = BuildDefinition(this);
	if (!Definition || Definition->Parts.Num() == 0)
	{
		Notify(TEXT("Launch failed: the craft has no parts."), true);
		return;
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

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride =
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AVessel* NewVessel = World->SpawnActorDeferred<AVessel>(
		AVessel::StaticClass(), FTransform::Identity,
		nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!NewVessel)
	{
		Notify(TEXT("Launch failed: could not create the vessel."), true);
		return;
	}
	NewVessel->SetVesselDefinition(Definition);
	NewVessel->FinishSpawning(FTransform::Identity);
	// Full propellant and stage 0 for a freshly rolled-out craft.
	NewVessel->ApplyCraftDefinition(Definition);

	const FVector PadUniM = Origin->ToUniverseM(PadLoc);
	const FVector RelPosM = PadUniM - Info.UniPosM;
	// Park with an explicitly zero body-relative velocity. Using the body's
	// absolute velocity here feeds the manual integrator a huge sideways
	// velocity and makes the rocket slide on the pad.
	NewVessel->SetBodyRelativeState(
		HomeBodyHandle, RelPosM, FVector::ZeroVector);
	NewVessel->AlignToLaunchPad(PadUp, PadForward);
	NewVessel->SetActorLocation(PadLoc);
	NewVessel->SetActorRotation(
		FRotationMatrix::MakeFromXZ(PadForward, PadUp).Rotator());
	NewVessel->SetGroundContact(Info.Handle, RelPosM.Size(), 0.0);
	NewVessel->SetLandedSleep(true);
	NewVessel->SetCameraWorldClamp(
		Origin->ToWorldCm(Info.UniPosM),
		(Info.SurfaceRadiusM + 5.0) * 100.0);
	// Pull the chase camera back for the full stack on the pad.
	NewVessel->AddCameraZoom(-4.0f);

	// Default post-rollout view: look from outside the pad toward the new
	// rocket and the open hangar behind it.
	LaunchViewRotation =
		FRotationMatrix::MakeFromXZ(PadForward, PadUp).Rotator();
	bHasLaunchView = true;
	LaunchVessel = NewVessel;
	bKeepHangarOnLaunch = true;
	if (PC)
	{
		PC->OnDemoVabLaunched(NewVessel);
	}

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 8.0f, FColor::Green,
			FString::Printf(
				TEXT("NEW VESSEL ON PAD: %s - source vessel remains in place, W throttle, Space stage"),
				*CraftName));
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmVab: launched new vessel '%s' at pad %s (source '%s' kept)"),
		*NewVessel->GetName(), *PadLoc.ToCompactString(),
		SourceVessel ? *SourceVessel->GetName() : TEXT("none"));
	ExitVab(false);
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

	// In the local-tile world, the normal VAB freezes streaming so the pad
	// never regenerates under the camera. Free-camera inspection needs the
	// tile around the camera, so unfreeze and follow the pawn only while the
	// diagnostic mode is active.
	if (LocalMap)
	{
		if (bFree)
		{
			LocalMap->SetActorTickEnabled(true);
			LocalMap->SetStreamingFocus(VabPawn);
		}
		else
		{
			LocalMap->SetStreamingFocus(Hangar);
			LocalMap->SetActorTickEnabled(false);
		}
	}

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
	Notify(bSnapEnabled
		? TEXT("Snap ON: grid + attach nodes")
		: TEXT("Snap OFF: free placement"), false);
}

FString UCosmVabSubsystem::GetGizmoHint() const
{
	return FString::Printf(
		TEXT("%s\nLMB drag axis: move   ring: rotate"),
		bSnapEnabled ? TEXT("SNAP ON") : TEXT("SNAP OFF"));
}

void UCosmVabSubsystem::CollectSubtree(int32 Root, TArray<int32>& Out) const
{
	if (!Parts.IsValidIndex(Root) || Out.Contains(Root))
	{
		return;
	}
	Out.Add(Root);
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		if (Parts[Index].Parent == Root)
		{
			CollectSubtree(Index, Out);
		}
	}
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
	const double HalfZ = Part.Part ? Part.Part->MeshScaleM.Z * 50.0 : 0.0;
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
	return FMath::Max(
		Parts[Index].Part->MeshScaleM.X,
		Parts[Index].Part->MeshScaleM.Y) * 50.0;
}

double UCosmVabSubsystem::GetGizmoAxisLengthCm() const
{
	const double Radius = GetPartRadiusCm(SelectedIndex);
	return FMath::Clamp(Radius * 2.5, 140.0, 700.0);
}

bool UCosmVabSubsystem::FindGizmoSnap(
	FVector& OutAdjustment, int32& OutParent,
	ECosmVabAttach& OutAttach) const
{
	OutAdjustment = FVector::ZeroVector;
	OutParent = INDEX_NONE;
	OutAttach = ECosmVabAttach::Root;
	if (!Parts.IsValidIndex(SelectedIndex))
	{
		return false;
	}

	constexpr double SnapDistanceCm = 45.0;
	const FVector SelectedTop = GetPartNodeLocal(SelectedIndex, true);
	const FVector SelectedBottom = GetPartNodeLocal(SelectedIndex, false);
	const FVector SelectedCenter = GetPartCenterLocal(SelectedIndex);
	const double SelectedRadius = GetPartRadiusCm(SelectedIndex);
	double BestDist = SnapDistanceCm;

	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		if (Index == SelectedIndex || GizmoSubtree.Contains(Index)
			|| !Parts[Index].Part)
		{
			continue;
		}
		const FVector OtherTop = GetPartNodeLocal(Index, true);
		const FVector OtherBottom = GetPartNodeLocal(Index, false);
		const FVector OtherCenter = GetPartCenterLocal(Index);
		const double OtherRadius = GetPartRadiusCm(Index);

		// Stack the selected part's bottom onto another part's top.
		double Dist = FVector::Dist(SelectedBottom, OtherTop);
		if (Dist < BestDist)
		{
			BestDist = Dist;
			OutAdjustment = OtherTop - SelectedBottom;
			OutParent = Index;
			OutAttach = ECosmVabAttach::Top;
		}
		// ...or its top onto another part's bottom.
		Dist = FVector::Dist(SelectedTop, OtherBottom);
		if (Dist < BestDist)
		{
			BestDist = Dist;
			OutAdjustment = OtherBottom - SelectedTop;
			OutParent = Index;
			OutAttach = ECosmVabAttach::Bottom;
		}
		// Radial snap: the selected part centre onto one of four side nodes.
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const double Angle = UE_DOUBLE_PI * 0.5 * Side;
			const FVector Dir = Parts[Index].Transform.GetRotation().RotateVector(
				FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0));
			const FVector Node = OtherCenter
				+ Dir * (OtherRadius + SelectedRadius);
			Dist = FVector::Dist(SelectedCenter, Node);
			if (Dist < BestDist)
			{
				BestDist = Dist;
				OutAdjustment = Node - SelectedCenter;
				OutParent = Index;
				OutAttach = ECosmVabAttach::Radial;
			}
		}
	}
	return OutParent != INDEX_NONE;
}

bool UCosmVabSubsystem::TryBeginGizmoDrag()
{
	if (!bInVab || bLaunching || !PC || !Hangar
		|| !Parts.IsValidIndex(SelectedIndex)
		|| PendingPartId != NAME_None)
	{
		return false;
	}
	USceneComponent* CraftRoot = Hangar->GetCraftRoot();
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!CraftRoot || !PC->GetMousePosition(MouseX, MouseY))
	{
		return false;
	}
	const FVector2D Mouse(MouseX, MouseY);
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
		return false;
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
	double BestDist = 18.0;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		FVector2D EndScreen;
		if (!UGameplayStatics::ProjectWorldToScreen(
			PC, WorldCenter + WorldAxes[Axis] * AxisLength,
			EndScreen, true))
		{
			continue;
		}
		FVector2D Direction = EndScreen - CenterScreen;
		if (Direction.Size() < 4.0)
		{
			continue;
		}
		if (Direction.Size() < 24.0)
		{
			EndScreen = CenterScreen + Direction.GetSafeNormal() * 90.0;
		}
		const double Dist = DistToSegment(Mouse, CenterScreen, EndScreen);
		if (Dist < BestDist)
		{
			BestDist = Dist;
			BestMode = Axis == 0 ? ECosmVabGizmoMode::AxisX
				: (Axis == 1 ? ECosmVabGizmoMode::AxisY
					: ECosmVabGizmoMode::AxisZ);
		}
	}

	// Yaw ring in the craft XY plane.
	const double RingRadius = AxisLength * 0.85;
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
			if (Dist < 14.0 && Dist < BestDist)
			{
				BestDist = Dist;
				BestMode = ECosmVabGizmoMode::Yaw;
			}
		}
		PrevScreen = Screen;
		bHavePrev = true;
	}

	if (BestMode == ECosmVabGizmoMode::None)
	{
		return false;
	}

	GizmoMode = BestMode;
	GizmoStartMouse = Mouse;
	GizmoStartCenter = Center;
	GizmoAxisLocal = BestMode == ECosmVabGizmoMode::AxisX
		? FVector(1.0, 0.0, 0.0)
		: (BestMode == ECosmVabGizmoMode::AxisY
			? FVector(0.0, 1.0, 0.0) : FVector(0.0, 0.0, 1.0));
	GizmoAppliedCm = 0.0;
	GizmoAppliedYawDeg = 0.0;
	GizmoStartParent = Parts[SelectedIndex].Parent;
	GizmoStartAttach = Parts[SelectedIndex].ParentAttach;
	GizmoSnapParent = INDEX_NONE;
	GizmoSnapAttach = ECosmVabAttach::Root;
	bGizmoSnapped = false;
	bGizmoDetached = false;
	bGizmoUndoPushed = false;
	GizmoSubtree.Reset();
	CollectSubtree(SelectedIndex, GizmoSubtree);
	GizmoStartTransforms.Reset();
	for (const int32 Index : GizmoSubtree)
	{
		GizmoStartTransforms.Add(Parts[Index].Transform);
	}
	bGizmoDragging = true;
	return true;
}

void UCosmVabSubsystem::ApplyGizmoTranslation(double Cm)
{
	const FVector Delta = GizmoAxisLocal * Cm;
	for (int32 Index = 0; Index < GizmoSubtree.Num(); ++Index)
	{
		const int32 PartIndex = GizmoSubtree[Index];
		if (!Parts.IsValidIndex(PartIndex)
			|| !GizmoStartTransforms.IsValidIndex(Index))
		{
			continue;
		}
		FTransform Transform = GizmoStartTransforms[Index];
		Transform.SetLocation(Transform.GetLocation() + Delta);
		Parts[PartIndex].Transform = Transform;
	}

	bGizmoSnapped = false;
	GizmoSnapParent = INDEX_NONE;
	if (bSnapEnabled)
	{
		FVector Adjustment;
		int32 ParentIndex = INDEX_NONE;
		ECosmVabAttach Attach = ECosmVabAttach::Root;
		if (FindGizmoSnap(Adjustment, ParentIndex, Attach))
		{
			for (const int32 PartIndex : GizmoSubtree)
			{
				if (Parts.IsValidIndex(PartIndex))
				{
					Parts[PartIndex].Transform.SetLocation(
						Parts[PartIndex].Transform.GetLocation() + Adjustment);
				}
			}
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
			// Grid fallback: keep stacks on the centreline and round Z.
			const FVector Center = GetPartCenterLocal(SelectedIndex);
			FVector Snapped = Center;
			if (FMath::Abs(Snapped.X) < 25.0) { Snapped.X = 0.0; }
			if (FMath::Abs(Snapped.Y) < 25.0) { Snapped.Y = 0.0; }
			Snapped.Z = FMath::RoundToDouble(Snapped.Z / 10.0) * 10.0;
			const FVector GridAdjustment = Snapped - Center;
			if (!GridAdjustment.IsNearlyZero(0.1))
			{
				for (const int32 PartIndex : GizmoSubtree)
				{
					if (Parts.IsValidIndex(PartIndex))
					{
						Parts[PartIndex].Transform.SetLocation(
							Parts[PartIndex].Transform.GetLocation()
							+ GridAdjustment);
					}
				}
			}
			GizmoSnapPoint = Snapped;
		}
	}
	GizmoAppliedCm = Cm;
	UpdatePreviewTransforms();
}

void UCosmVabSubsystem::ApplyGizmoYaw(double DeltaDeg)
{
	const FQuat Rotation(FVector::UpVector, FMath::DegreesToRadians(DeltaDeg));
	for (int32 Index = 0; Index < GizmoSubtree.Num(); ++Index)
	{
		const int32 PartIndex = GizmoSubtree[Index];
		if (!Parts.IsValidIndex(PartIndex)
			|| !GizmoStartTransforms.IsValidIndex(Index))
		{
			continue;
		}
		FTransform Transform = GizmoStartTransforms[Index];
		const FVector Relative =
			Transform.GetLocation() - GizmoStartCenter;
		Transform.SetLocation(
			GizmoStartCenter + Rotation.RotateVector(Relative));
		Transform.SetRotation(
			(Rotation * Transform.GetRotation()).GetNormalized());
		Parts[PartIndex].Transform = Transform;
	}
	GizmoAppliedYawDeg = DeltaDeg;
	bGizmoSnapped = false;
	UpdatePreviewTransforms();
}

void UCosmVabSubsystem::UpdateGizmoDrag()
{
	if (!bGizmoDragging || !PC || !Hangar)
	{
		return;
	}
	const bool bLmbDown = FSlateApplication::IsInitialized()
		&& FSlateApplication::Get().GetPressedMouseButtons()
			.Contains(EKeys::LeftMouseButton);
	if (!bLmbDown)
	{
		EndGizmoDrag();
		return;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!PC->GetMousePosition(MouseX, MouseY))
	{
		return;
	}
	const FVector2D Mouse(MouseX, MouseY);
	const FVector2D MouseDelta = Mouse - GizmoStartMouse;

	if (GizmoMode == ECosmVabGizmoMode::Yaw)
	{
		double DeltaDeg = MouseDelta.X * 0.6;
		if (bSnapEnabled)
		{
			DeltaDeg = FMath::RoundToDouble(DeltaDeg / 15.0) * 15.0;
		}
		DeltaDeg = FMath::Clamp(DeltaDeg, -180.0, 180.0);
		if (!bGizmoUndoPushed && FMath::Abs(DeltaDeg) > 0.5)
		{
			PushUndo();
			bGizmoUndoPushed = true;
		}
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
	if (!bGizmoUndoPushed && FMath::Abs(Cm) > 0.5)
	{
		PushUndo();
		bGizmoUndoPushed = true;
	}
	if (!bGizmoDetached && FMath::Abs(Cm) > 0.5
		&& Parts.IsValidIndex(SelectedIndex))
	{
		Parts[SelectedIndex].Parent = INDEX_NONE;
		Parts[SelectedIndex].ParentAttach = ECosmVabAttach::Root;
		bGizmoDetached = true;
	}
	ApplyGizmoTranslation(Cm);
}

void UCosmVabSubsystem::EndGizmoDrag()
{
	if (!bGizmoDragging)
	{
		return;
	}
	if (GizmoMode != ECosmVabGizmoMode::Yaw
		&& Parts.IsValidIndex(SelectedIndex))
	{
		if (bGizmoSnapped && Parts.IsValidIndex(GizmoSnapParent))
		{
			Parts[SelectedIndex].Parent = GizmoSnapParent;
			Parts[SelectedIndex].ParentAttach = GizmoSnapAttach;
			if (Parts[GizmoSnapParent].Part)
			{
				Notify(FString::Printf(
					TEXT("Snapped %s to %s"),
					*Parts[SelectedIndex].Part->DisplayName.ToString(),
					*Parts[GizmoSnapParent].Part->DisplayName.ToString()));
			}
		}
		else if (!bGizmoDetached)
		{
			Parts[SelectedIndex].Parent = GizmoStartParent;
			Parts[SelectedIndex].ParentAttach = GizmoStartAttach;
		}
	}
	bGizmoDragging = false;
	GizmoMode = ECosmVabGizmoMode::None;
	bGizmoSnapped = false;
	bGizmoDetached = false;
	GizmoSubtree.Reset();
	GizmoStartTransforms.Reset();
	RebuildPreview();
	RecomputeStats();
}

void UCosmVabSubsystem::UpdatePreviewTransforms()
{
	for (const int32 Index : GizmoSubtree)
	{
		if (PreviewMeshes.IsValidIndex(Index) && PreviewMeshes[Index])
		{
			PreviewMeshes[Index]->SetRelativeTransform(Parts[Index].Transform);
		}
	}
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
		const FVector End = Center + Axes[Axis] * AxisLength;
		DrawDebugLine(World, Center, End, Color, false, 0.0f,
			SDPG_Foreground, 3.0f);
		DrawDebugSphere(World, End, 8.0f, 8, Color, false, 0.0f,
			SDPG_Foreground, 1.5f);
	}
	DrawDebugSphere(World, Center, 10.0f, 12, FColor::White, false,
		0.0f, SDPG_Foreground, 1.5f);

	// Yaw ring in the craft XY plane.
	const double RingRadius = AxisLength * 0.85;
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

	if (bGizmoSnapped)
	{
		DrawDebugSphere(World,
			RootTransform.TransformPosition(GizmoSnapPoint),
			10.0f, 10, FColor::Green, false, 0.0f,
			SDPG_Foreground, 2.0f);
	}
}

void UCosmVabSubsystem::UpdateHover()
{
	HoveredIndex = INDEX_NONE;
	if (!PC || !bInVab || bLaunching)
	{
		return;
	}
	FHitResult Hit;
	if (PC->GetHitResultUnderCursor(ECC_Visibility, false, Hit))
	{
		if (UStaticMeshComponent* Comp =
			Cast<UStaticMeshComponent>(Hit.GetComponent()))
		{
			HoveredIndex = PreviewMeshes.IndexOfByKey(Comp);
		}
	}
}

void UCosmVabSubsystem::HandleClick()
{
	if (!bInVab || bLaunching || !PC)
	{
		return;
	}
	if (TryBeginGizmoDrag())
	{
		return;
	}
	FHitResult Hit;
	if (!PC->GetHitResultUnderCursor(ECC_Visibility, false, Hit))
	{
		if (PendingPartId != NAME_None)
		{
			CancelPending();
		}
		return;
	}
	UStaticMeshComponent* Comp = Cast<UStaticMeshComponent>(Hit.GetComponent());
	const int32 Index = PreviewMeshes.IndexOfByKey(Comp);
	if (!Parts.IsValidIndex(Index))
	{
		return;
	}

	if (PendingPartId == NAME_None)
	{
		SelectedIndex = Index;
		Notify(FString::Printf(TEXT("Selected %s"),
			*Parts[Index].Part->DisplayName.ToString()));
		return;
	}

	// Pick the nearest free node on the hit part.
	const FCosmVabPart& P = Parts[Index];
	const double HalfZ = P.Part ? P.Part->MeshScaleM.Z * 50.0 : 0.0;
	const FVector LocalHit = P.Transform.InverseTransformPosition(Hit.ImpactPoint);
	ECosmVabAttach Side = ECosmVabAttach::Radial;
	if (LocalHit.Z > HalfZ * 0.55 && !IsNodeOccupied(Index, ECosmVabAttach::Top))
	{
		Side = ECosmVabAttach::Top;
	}
	else if (LocalHit.Z < -HalfZ * 0.55
		&& !IsNodeOccupied(Index, ECosmVabAttach::Bottom))
	{
		Side = ECosmVabAttach::Bottom;
	}
	else if (IsNodeOccupied(Index, ECosmVabAttach::Top)
		&& !IsNodeOccupied(Index, ECosmVabAttach::Bottom))
	{
		Side = ECosmVabAttach::Bottom;
	}
	else if (IsNodeOccupied(Index, ECosmVabAttach::Bottom)
		&& !IsNodeOccupied(Index, ECosmVabAttach::Top))
	{
		Side = ECosmVabAttach::Top;
	}
	AttachToPart(Index, Side, Hit.ImpactPoint);
}

void UCosmVabSubsystem::DrawVabDebug()
{
	UWorld* World = GetWorld();
	if (!World || !Parts.IsValidIndex(SelectedIndex)
		|| !PreviewMeshes.IsValidIndex(SelectedIndex))
	{
		return;
	}
	if (UStaticMeshComponent* Selected = PreviewMeshes[SelectedIndex])
	{
		const FBoxSphereBounds Bounds = Selected->Bounds;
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
	const double HalfZ = P.Part->MeshScaleM.Z * 50.0;
	const double Radius =
		FMath::Max(P.Part->MeshScaleM.X, P.Part->MeshScaleM.Y) * 50.0;
	const FVector Center = P.Transform.GetLocation();
	const FVector Up = P.Transform.TransformVectorNoScale(FVector(0, 0, 1));

	auto DrawNode = [&](const FVector& Pos, ECosmVabAttach Side, const FColor& Color)
	{
		const bool bFree = !IsNodeOccupied(SelectedIndex, Side);
		DrawDebugSphere(World, Pos, 18.0f, 10,
			bFree ? FColor::Green : FColor::Red, false, 0.0f, 0, 2.0f);
	};
	DrawNode(Center + Up * HalfZ, ECosmVabAttach::Top, FColor::Green);
	DrawNode(Center - Up * HalfZ, ECosmVabAttach::Bottom, FColor::Green);
	for (int32 I = 0; I < 4; ++I)
	{
		const double Angle = UE_DOUBLE_PI * 0.5 * I;
		const FVector Dir = P.Transform.TransformVectorNoScale(
			FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0));
		DrawDebugSphere(World, Center + Dir * Radius, 14.0f, 8,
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

void UCosmVabSubsystem::RemoveUI()
{
	if (ScreenWidget.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(
			ScreenWidget.ToSharedRef());
	}
	ScreenWidget.Reset();
}
