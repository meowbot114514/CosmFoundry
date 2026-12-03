#include "CosmFoundryGameMode.h"

#include "CosmPlanetSceneSubsystem.h"
#include "CosmContentCatalog.h"

#include "CosmArchTrace.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/GameInstance.h"
#include "Engine/Light.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/Scene.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Math/RotationMatrix.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "TimerManager.h"

#include "CosmBodyVisualActor.h"
#include "CosmGlobalSurfaceMap.h"
#include "CosmKepler.h"
#include "CosmLocalMapActor.h"
#include "CosmNoise.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOrbitalTypes.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "CosmPlayerController.h"
#include "CosmSessionSubsystem.h"
#include "CosmSpaceSky.h"
#include "CosmSurfaceCharacter.h"
#include "CosmSurfaceRocket.h"
#include "CosmSurveyPawn.h"
#include "CosmSystemLoader.h"
#include "CosmSystemMapHUD.h"
#include "CosmTerrainQuad.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"

namespace
{
	// Code-default fallback content. Only used when Config/CosmSystem.json is
	// missing or invalid; the shipped JSON is the real system definition.

	UPlanetDefinition* MakeFallbackHomeWorld(UObject* Outer, TObjectPtr<UCosmNoiseStackDef>& OutShape)
	{
		UCosmNoiseStackDef* Shape = NewObject<UCosmNoiseStackDef>(Outer);
		Shape->BaseSeed = 20261122;

		auto AddLayer = [Shape](ECosmNoiseType Type, double Frequency, double Amplitude, int32 Octaves, double Warp)
		{
			FCosmNoiseLayer& Layer = Shape->Layers.AddDefaulted_GetRef();
			Layer.Type = Type;
			Layer.Frequency = Frequency;
			Layer.Amplitude = Amplitude;
			Layer.Octaves = Octaves;
			Layer.WarpAmount = Warp;
		};
		AddLayer(ECosmNoiseType::FBM, 2.2, 12000.0, 5, 0.0);
		AddLayer(ECosmNoiseType::Ridged, 9.0, 5200.0, 6, 0.30);
		AddLayer(ECosmNoiseType::FBM, 45.0, 420.0, 4, 0.0);
		AddLayer(ECosmNoiseType::FBM, 140.0, 60.0, 3, 0.0);
		OutShape = Shape;

		UPlanetDefinition* Planet = NewObject<UPlanetDefinition>(Outer);
		Planet->DisplayName = FText::FromString(TEXT("Foundry-1"));
		Planet->RadiusMeters = 2000000.0;
		Planet->SurfaceGravity = 9.81;
		Planet->BaseTemperatureC = 26.0;
		Planet->bHasOcean = true;
		Planet->OceanFraction = 0.68;
		Planet->Atmosphere.bHasAtmosphere = true;
		Planet->Atmosphere.TopAltitudeMeters = 140000.0;
		Planet->MaxSettledGroundWarpRate = 1000.0;
		Planet->MaxAtmosphereWarpRate = 4.0;
		Planet->MaxSpaceWarpRate = 1000.0;
		Planet->SafeWarpAltitudeM = 150000.0;
		Planet->Shape = Shape;

		auto AddBiome = [Planet, Outer](const TCHAR* Id, const FColor& Tint,
			double TempMin, double TempMax, double MoistMin, double MoistMax,
			double AltMin = -1.0e7, double AltMax = 1.0e7)
		{
			UBiomeDefinition* Biome = NewObject<UBiomeDefinition>(Outer);
			Biome->BiomeId = Id;
			Biome->TerrainTint = FLinearColor(Tint);
			Biome->ClimateWindow.TempMinC = TempMin;
			Biome->ClimateWindow.TempMaxC = TempMax;
			Biome->ClimateWindow.MoistureMin = MoistMin;
			Biome->ClimateWindow.MoistureMax = MoistMax;
			Biome->ClimateWindow.AltitudeMinM = AltMin;
			Biome->ClimateWindow.AltitudeMaxM = AltMax;
			Planet->Biomes.Add(Biome);
		};

		AddBiome(TEXT("ice"), FColor(235, 240, 245), -1000.0, -12.0, 0.0, 1.0);
		AddBiome(TEXT("alpine"), FColor(120, 118, 112), -1000.0, 1000.0, 0.0, 1.0, 7000.0);
		AddBiome(TEXT("tundra"), FColor(150, 160, 130), -12.0, 2.0, 0.0, 1.0);
		AddBiome(TEXT("desert"), FColor(205, 180, 120), 5.0, 60.0, 0.0, 0.30);
		AddBiome(TEXT("forest"), FColor(45, 90, 40), 2.0, 28.0, 0.55, 1.0);
		AddBiome(TEXT("grassland"), FColor(80, 140, 60), -5.0, 45.0, 0.30, 1.0);

		return Planet;
	}

	FCosmLandingSite MakeDefaultLandingSite()
	{
		FCosmLandingSite Site;
		Site.bValid = true;
		Site.PlanetName = TEXT("Foundry-1");
		Site.PlanetRadiusM = 2000000.0;
		Site.SurfaceGravity = 9.81;
		Site.AtmosphereTopM = 140000.0;
		Site.Direction = FVector(-0.843, 0.347, 0.411).GetSafeNormal();
		Site.Seed = 1030001400;
		Site.BiomeName = TEXT("grassland");
		Site.TempC = 7.5;
		Site.Moisture = 0.35;
		Site.PlanetSeed = 912731;
		Site.TectonicPlateCount = 26;
		Site.ContinentalPlateFraction = 0.36;
		Site.PlanetSeaLevelM = 0.0;
		Site.PlanetBaseTemperatureC = 23.0;
		Site.bPlanetHasOcean = true;
		Site.PlanetOceanFraction = 0.74;
		Site.PlanetOceanColor = FLinearColor(0.0045f, 0.0843f, 0.2158f, 1.0f);
		Site.LandingElevationM = 637.0;

		const FCosmQuadId Tile = CosmSurfaceTiles::FindQuadForDir(
			Site.Direction, CosmSurfaceTiles::DefaultLevel);
		FVector TileUp;
		FVector TileEast;
		FVector TileNorth;
		CosmSurfaceTiles::QuadFrame(Tile, TileUp, TileEast, TileNorth);
		const FVector2D TileOffsetM = CosmSurfaceTiles::QuadLocalOffsetMeters(
			Tile, Site.Direction, Site.PlanetRadiusM);
		Site.TileFace = Tile.Face;
		Site.TileLevel = Tile.Level;
		Site.TileX = static_cast<int32>(Tile.X);
		Site.TileY = static_cast<int32>(Tile.Y);
		Site.TileCenterDirection = TileUp;
		Site.TileSizeM = CosmSurfaceTiles::QuadArcMeters(Tile, Site.PlanetRadiusM);
		Site.TileName = CosmSurfaceTiles::QuadName(Tile);
		Site.TileLocalX = TileOffsetM.X;
		Site.TileLocalY = TileOffsetM.Y;
		return Site;
	}

	/** Approximate blackbody chromaticity (Tanner Helland fit, sRGB). */
	FLinearColor BlackbodyLinear(float Kelvin)
	{
		const float T = FMath::Clamp(Kelvin, 1000.0f, 40000.0f) / 100.0f;
		float R = 0.0f;
		float G = 0.0f;
		float B = 0.0f;
		if (T <= 66.0f)
		{
			R = 255.0f;
			G = 99.4708025861f * FMath::Loge(T) - 161.1195681661f;
			B = T <= 19.0f ? 0.0f
				: 138.5177312231f * FMath::Loge(T - 10.0f) - 305.0447927307f;
		}
		else
		{
			R = 329.698727446f * FMath::Pow(T - 60.0f, -0.1332047592f);
			G = 288.1221695283f * FMath::Pow(T - 60.0f, -0.0755148492f);
			B = 255.0f;
		}
		const FColor SRGB(
			static_cast<uint8>(FMath::Clamp(R, 0.0f, 255.0f)),
			static_cast<uint8>(FMath::Clamp(G, 0.0f, 255.0f)),
			static_cast<uint8>(FMath::Clamp(B, 0.0f, 255.0f)));
		return FLinearColor::FromSRGBColor(SRGB);
	}
}

ACosmFoundryGameMode::ACosmFoundryGameMode()
{
	DefaultPawnClass = ACosmSurveyPawn::StaticClass();
	PlayerControllerClass = ACosmPlayerController::StaticClass();
	HUDClass = ACosmSystemMapHUD::StaticClass();
}

UCosmSessionSubsystem* ACosmFoundryGameMode::GetSessionSubsystem() const
{
	const UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
}

void ACosmFoundryGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);

	bSurfaceWorld = false;

	UCosmSessionSubsystem* Session = GetSessionSubsystem();
	if (Session)
	{
		// Dev switch for smoke tests: boot straight into a default surface site.
		if (!Session->Landing.bValid && FParse::Param(FCommandLine::Get(), TEXT("CosmSurface")))
		{
			Session->Landing = MakeDefaultLandingSite();
			Session->bSurfaceMode = true;
		}
		bSurfaceWorld = Session->bSurfaceMode;
	}

	DefaultPawnClass = bSurfaceWorld
		? ACosmSurfaceCharacter::StaticClass()
		: ACosmSurveyPawn::StaticClass();

	UE_LOG(LogTemp, Display, TEXT("CosmSession: starting %s world"),
		bSurfaceWorld ? TEXT("SURFACE") : TEXT("SPACE"));
}

void ACosmFoundryGameMode::BeginPlay()
{
	Super::BeginPlay();

	// Fully runtime-generated worlds have nothing precomputed; hide the editor
	// "LIGHTING NEEDS TO BE REBUILT" banner.
	if (GEngine)
	{
		GEngine->bSuppressMapWarnings = true;
	}

	if (bSurfaceWorld)
	{
		SetupSurfaceWorld();
	}
	else
	{
		SetupSpaceWorld();
	}

	if (UWorld* World = GetWorld())
	{
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			PlacePlayerPawn(PC);
		}
	}
}

void ACosmFoundryGameMode::SetupCodeDefaultAssets()
{
	PlanetDef = MakeFallbackHomeWorld(this, ShapeDef);
}

void ACosmFoundryGameMode::StripForeignLevelActors()
{
	if (!bStripForeignLevelActors)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// PIE often starts from a template level (floor + sky + sun). Both Cosm
	// worlds build their own lighting, so remove foreign lights, template
	// meshes, player starts and fog. Our own actors are tagged CosmOwned.
	TArray<AActor*> Doomed;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!Actor || Actor == this)
		{
			continue;
		}
		if (Actor->ActorHasTag(TEXT("CosmOwned")))
		{
			continue;
		}
		if (Actor->IsA<APawn>() || Actor->IsA<APlayerController>() ||
			Actor->IsA<AHUD>() || Actor->IsA<AWorldSettings>())
		{
			continue;
		}

		if (Actor->IsA<ALight>() || Actor->IsA<AStaticMeshActor>())
		{
			Doomed.Add(Actor);
			continue;
		}

		const FString ClassName = Actor->GetClass()->GetName();
		if (ClassName.Contains(TEXT("Landscape")) || ClassName.Contains(TEXT("Brush")) ||
			ClassName.Contains(TEXT("PlayerStart")) || ClassName.Contains(TEXT("ExponentialHeightFog")) ||
			ClassName.Contains(TEXT("SkyAtmosphere")) || ClassName.Contains(TEXT("VolumetricCloud")) ||
			ClassName.Contains(TEXT("AtmosphericFog")) || ClassName.Contains(TEXT("SkyLight")))
		{
			Doomed.Add(Actor);
		}
	}

	for (AActor* Actor : Doomed)
	{
		if (IsValid(Actor))
		{
			Actor->Destroy();
		}
	}

	if (!Doomed.IsEmpty())
	{
		UE_LOG(LogTemp, Display, TEXT("CosmSystem: stripped %d foreign level actors"), Doomed.Num());
	}
}

void ACosmFoundryGameMode::StripForeignLevelActorsDelayed()
{
	StripForeignLevelActors();

	if (--ForeignStripPassesRemaining <= 0)
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(ForeignStripTimer);
		}
	}
}

void ACosmFoundryGameMode::SetupSpaceWorld()
{
	COSM_ARCH_SCOPE_CAT(TEXT("SetupSpaceWorld"), TEXT("World"));
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	if (!Origin || !Orbit)
	{
		return;
	}

	ObserverStartUniM = FVector::ZeroVector;

	// Restore the universe clock from the session before bodies are registered,
	// so returning from the surface resumes exactly where the space layer left.
	if (Time)
	{
		if (UCosmSessionSubsystem* Session = GetSessionSubsystem())
		{
			if (Session->SpaceTimeSec > 0.0)
			{
				Time->SetUniverseTime(Session->SpaceTimeSec);
			}
		}
	}

	if (AWorldSettings* WorldSettings = World->GetWorldSettings())
	{
		WorldSettings->bEnableWorldOriginRebasing = true;
	}

	StripForeignLevelActors();

	// World Partition/streaming can load the template landscape AFTER BeginPlay;
	// sweep repeatedly for a few seconds so it cannot occlude the procedural
	// planet. Our own actors are tagged CosmOwned and skipped.
	ForeignStripPassesRemaining = 20;
	World->GetTimerManager().SetTimer(
		ForeignStripTimer, this, &ACosmFoundryGameMode::StripForeignLevelActorsDelayed, 1.0f, true, 1.0f);

	// ---------------- system definition ----------------
	FString SystemPath = FPaths::Combine(FPaths::ProjectConfigDir(), SystemDefinitionFile);
	FName SystemId = UCosmContentCatalog::StockSystemId;
	UCosmContentCatalog* Content = UCosmContentCatalog::Get(*this);
	if (Content)
	{
		FString RequestedId;
		FParse::Value(FCommandLine::Get(), TEXT("CosmSystemId="), RequestedId);
		if (!RequestedId.IsEmpty())
		{
			if (const FString* Registered = Content->ResolveSystem(FName(*RequestedId)))
			{
				SystemId = FName(*RequestedId);
				SystemPath = *Registered;
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("CosmSystem: unknown system '%s', using the stock system"), *RequestedId);
			}
		}
		else if (SystemDefinitionFile == TEXT("CosmSystem.json"))
		{
			SystemPath = *Content->ResolveSystem(SystemId);
		}
	}

	TArray<FCosmSystemBodyDef> Bodies;
	FName HomeBodyName;
	FString LoadError;
	LoadedPlanets.Reset();

	if (CosmSystemLoader::LoadSystem(this, SystemPath, Bodies, HomeBodyName, LoadedPlanets, LoadError))
	{
		if (Content)
		{
			Content->SetActiveSystemId(SystemId);
		}
		UE_LOG(LogTemp, Display, TEXT("CosmSystem: loaded %d bodies from %s"), Bodies.Num(), *SystemPath);
	}
	else
	{
		if (Content)
		{
			Content->SetActiveSystemId(NAME_None);
		}
		UE_LOG(LogTemp, Warning, TEXT("CosmSystem: %s - using built-in two-body fallback"), *LoadError);

		LoadedPlanets.Reset();
		Bodies.Reset();
		SetupCodeDefaultAssets();

		FCosmSystemBodyDef Star;
		Star.Name = TEXT("Foundry");
		Star.GMOverride = 3.75e16;
		Star.SOIRadiusOverrideM = 1.0e10;
		Star.MapColor = FColor(255, 190, 40);
		Star.TemperatureK = 4500.0;
		Star.LuminositySolar = 1.0;
		Bodies.Add(Star);

		FCosmSystemBodyDef Home;
		Home.Name = TEXT("Foundry-1");
		Home.ParentName = TEXT("Foundry");
		Home.MapColor = FColor(80, 170, 255);
		Home.PlanetDefinition = PlanetDef;
		Home.Elements.SemiMajorAxisM = 2.5e8;
		Home.Elements.Eccentricity = 0.01;
		Home.Elements.InclinationDeg = 0.05;
		Bodies.Add(Home);

		HomeBodyName = Home.Name;
		LoadedPlanets.Add(PlanetDef);
	}

	// ---------------- register bodies (parents may be authored after children) ----------------
	UCosmPlanetSceneSubsystem* PlanetScene = World->GetSubsystem<UCosmPlanetSceneSubsystem>();
	TMap<FName, FCosmBodyHandle> Handles;
	TArray<bool> Registered;
	Registered.Init(false, Bodies.Num());
	int32 Remaining = Bodies.Num();

	for (int32 Pass = 0; Pass <= Bodies.Num() && Remaining > 0; ++Pass)
	{
		bool bProgress = false;

		for (int32 Index = 0; Index < Bodies.Num(); ++Index)
		{
			if (Registered[Index])
			{
				continue;
			}

			const FCosmSystemBodyDef& Body = Bodies[Index];

			FCosmBodyHandle ParentHandle;
			if (!Body.ParentName.IsNone())
			{
				const FCosmBodyHandle* FoundParent = Handles.Find(Body.ParentName);
				if (!FoundParent)
				{
					continue;
				}
				ParentHandle = *FoundParent;
			}

			FCosmBodySpec Spec;
			Spec.BodyName = Body.Name;
			Spec.Parent = ParentHandle;
			Spec.Elements = Body.Elements;
			Spec.GM = Body.GMOverride;
			Spec.SOIRadiusOverrideM = Body.SOIRadiusOverrideM;
			Spec.MapColor = Body.MapColor;
			Spec.VisualRadiusM = Body.VisualRadiusM;
			if (const UPlanetDefinition* Definition = Body.PlanetDefinition)
			{
				Spec.GM = Spec.GM > 0.0 ? Spec.GM : Definition->GetGM();
				Spec.bHasSurface = true;
				Spec.SurfaceRadiusM = Definition->RadiusMeters;
				Spec.AtmosphereTopM = Definition->Atmosphere.TopAltitudeMeters;
				Spec.AtmosphereDensityKgM3 = Definition->Atmosphere.SeaLevelDensity;
				Spec.AtmosphereScaleHeightM = Definition->Atmosphere.ScaleHeightMeters;
				Spec.MaxSettledGroundWarpRate = Definition->MaxSettledGroundWarpRate;
				Spec.MaxAtmosphereWarpRate = Definition->MaxAtmosphereWarpRate;
				Spec.MaxSpaceWarpRate = Definition->MaxSpaceWarpRate;
				Spec.SafeWarpAltitudeM = Definition->SafeWarpAltitudeM;
			}
			const FCosmBodyHandle BodyHandle = Orbit->RegisterBody(Spec);

			if (Body.PlanetDefinition)
			{
				ACosmPlanetActor* SurfaceActor = World->SpawnActor<ACosmPlanetActor>();
				if (SurfaceActor)
				{
					SurfaceActor->Tags.Add(TEXT("CosmOwned"));
					const bool bHomeSurface = Body.Name == HomeBodyName;
					// Home world gets the high-resolution orbit shell; the other
					// bodies keep a cheaper 64-per-face shell until approached.
					SurfaceActor->SetShellResolution(bHomeSurface ? 512 : 64);
					SurfaceActor->InitWithDefinition(Body.PlanetDefinition);
					// Three-layer planet: baked/scaled shell for far view, cube-sphere
					// PQS quadtree for every landable body, and the local
					// high-detail tile for the final descent. The quadtree pauses
					// itself whenever that body is more than 160 km away, so having
					// it enabled on all seven bodies costs nothing in deep space.
					const bool bDisablePQS = FParse::Param(
						FCommandLine::Get(), TEXT("CosmNoPQS"));
					SurfaceActor->SetFarShellOnly(bDisablePQS);
					PlanetScene->BindPlanet(BodyHandle, *SurfaceActor);
					if (bHomeSurface)
					{
						HomePlanetActor = SurfaceActor;
					}
				}
			}

			Handles.Add(Body.Name, BodyHandle);
			Registered[Index] = true;
			--Remaining;
			bProgress = true;
		}

		if (!bProgress)
		{
			break;
		}
	}

	if (Remaining > 0)
	{
		UE_LOG(LogTemp, Error, TEXT("CosmSystem: %d bodies could not be registered (missing parent)"), Remaining);
	}

	// ---------------- resolve the home world (observer + demo vessel) ----------------
	const FCosmSystemBodyDef* HomeBody = nullptr;
	for (const FCosmSystemBodyDef& Body : Bodies)
	{
		if (Body.Name == HomeBodyName && Body.PlanetDefinition)
		{
			HomeBody = &Body;
			break;
		}
	}
	if (!HomeBody)
	{
		for (const FCosmSystemBodyDef& Body : Bodies)
		{
			if (Body.PlanetDefinition)
			{
				HomeBody = &Body;
				break;
			}
		}
	}

	const FCosmBodyHandle* HomeHandle = HomeBody ? Handles.Find(HomeBody->Name) : nullptr;
	if (!HomeBody || !HomeHandle || !HomeHandle->IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("CosmSystem: no usable home body - world setup aborted"));
		return;
	}

	PlanetHandle = *HomeHandle;
	PlanetDef = HomeBody->PlanetDefinition;

	Orbit->UpdatePositionsNow();
	if (!Orbit->GetBodyPosition(PlanetHandle, PlanetUniPosM))
	{
		UE_LOG(LogTemp, Error, TEXT("CosmSystem: home body position unavailable"));
		return;
	}

	// ---------------- world frame anchor ----------------
	// The star sits at the universe origin, so the lit hemisphere faces away
	// from the planet position vector.
	FVector DayDir = -PlanetUniPosM.GetSafeNormal();
	if (DayDir.IsNearlyZero())
	{
		DayDir = FVector(-1.0, 0.0, 0.0);
	}

	// Default observer: 400 km above the day-side lowlands. When returning
	// from the surface, restore near orbit above the last landing direction
	// (the only point where the two worlds interact).
	FVector ObserverDir = (DayDir * 0.85 + FVector(0.0, 0.35, 0.40)).GetSafeNormal();
	UCosmSessionSubsystem* Session = GetSessionSubsystem();
	bool bUsingSessionLanding = false;
	if (Session && Session->Landing.bValid)
	{
		const FVector LandingDir = Session->Landing.Direction.GetSafeNormal();
		if (!LandingDir.IsNearlyZero())
		{
			ObserverDir = LandingDir;
			bUsingSessionLanding = true;
		}
	}

	// Map the known ground landmark onto the complete surface map before the
	// orbit marker uses its tile. The shell was already generated from this map.
	if (HomePlanetActor && HomePlanetActor->GetSurfaceMap()
		&& Session && Session->Landing.bValid)
	{
		HomePlanetActor->GetSurfaceMap()->AddLandmark(
			Session->Landing.PlanetName + TEXT(" landing site"),
			Session->Landing.Direction);
	}

	// On a fresh start, put the observer over a real continental lowland instead
	// of an arbitrary ocean point. This makes the orbit view show continents and
	// makes the first L landing immediate.
	if (!bUsingSessionLanding && HomePlanetActor && PlanetDef)
	{
		auto IsGoodLandingDir = [this, DayDir](const FVector& Dir)
		{
			const double SeaLevel = PlanetDef->SeaLevelMeters;
			const double HeightAboveSea = HomePlanetActor->GetHeightAtDirMeters(Dir) - SeaLevel;
			if (PlanetDef->bHasOcean && HeightAboveSea < 25.0)
			{
				return false;
			}
			if (HeightAboveSea > 3500.0)
			{
				return false;
			}
			if (FVector::DotProduct(Dir, DayDir) < 0.30)
			{
				return false;
			}
			double TempC = 0.0;
			double Moisture = 0.0;
			PlanetDef->EvalClimate(Dir, FMath::Max(HeightAboveSea, 0.0), TempC, Moisture);
			return !(PlanetDef->BaseTemperatureC > 5.0 && TempC < -2.0);
		};

		if (!IsGoodLandingDir(ObserverDir))
		{
			FVector AxisA = FVector::CrossProduct(ObserverDir, FVector(0.0, 0.0, 1.0));
			if (AxisA.IsNearlyZero())
			{
				AxisA = FVector::CrossProduct(ObserverDir, FVector(1.0, 0.0, 0.0));
			}
			AxisA = AxisA.GetSafeNormal();
			const FVector AxisB = FVector::CrossProduct(ObserverDir, AxisA).GetSafeNormal();

			bool bFound = false;
			for (int32 Ring = 1; Ring <= 30 && !bFound; ++Ring)
			{
				const double ConeDegrees = static_cast<double>(Ring);
				for (int32 Step = 0; Step < 24; ++Step)
				{
					const double Angle = 2.0 * UE_DOUBLE_PI * static_cast<double>(Step) / 24.0;
					FVector Candidate = ObserverDir.RotateAngleAxis(
						ConeDegrees * FMath::Cos(Angle), AxisA);
					Candidate = Candidate.RotateAngleAxis(
						ConeDegrees * FMath::Sin(Angle), AxisB).GetSafeNormal();
					if (IsGoodLandingDir(Candidate))
					{
						ObserverDir = Candidate;
						bFound = true;
						break;
					}
				}
			}
		}
	}

	const double ObserverSurfaceHeightM = HomePlanetActor
		? HomePlanetActor->GetHeightAtDirMeters(ObserverDir) : 0.0;
	const double ObserverAltitudeM = 400000.0;
	const double ObserverRadiusM = PlanetDef->RadiusMeters
		+ FMath::Max(ObserverSurfaceHeightM, PlanetDef->SeaLevelMeters) + ObserverAltitudeM;
	ObserverStartUniM = PlanetUniPosM + ObserverDir * ObserverRadiusM;
	Origin->InitializeOriginAt(ObserverStartUniM);
	Origin->SetFrameBodyUniM(PlanetUniPosM);

	UE_LOG(LogTemp, Display,
		TEXT("CosmSystem: space world ready - observer at %.1f km, shells only"),
		ObserverAltitudeM / 1000.0);

	// ---------------- sun light (star at universe origin) ----------------
	// Star light comes from authored temperature + luminosity. The map color
	// remains as an art-direction bias so the star still reads as its painted
	// color in the map and on the sky dome.
	float StarTemperatureK = 5800.0f;
	float StarLuminosity = 1.0f;
	FLinearColor StarTint(1.0f, 0.95f, 0.86f, 1.0f);
	for (const FCosmSystemBodyDef& Body : Bodies)
	{
		if (Body.ParentName.IsNone())
		{
			StarTint = FLinearColor::FromSRGBColor(Body.MapColor);
			if (Body.TemperatureK > 0.0)
			{
				StarTemperatureK = static_cast<float>(Body.TemperatureK);
			}
			StarLuminosity = static_cast<float>(Body.LuminositySolar);
			break;
		}
	}
	const FLinearColor Blackbody = BlackbodyLinear(StarTemperatureK);
	StarTint = FMath::Lerp(Blackbody, StarTint, 0.30f);
	const FLinearColor SunColor = FMath::Lerp(
		FLinearColor::White, StarTint, 0.55f);
	const float StarIntensity = 6.0f * FMath::Clamp(
		FMath::Sqrt(StarLuminosity), 0.4f, 2.5f);

	if (Session)
	{
		Session->StarLightColor = SunColor;
		Session->StarLightIntensity = StarIntensity;
		Session->StarTemperatureK = StarTemperatureK;
	}

	const FVector SunDir = PlanetUniPosM.GetSafeNormal();
	const FRotator SunRot = FRotationMatrix::MakeFromX(SunDir).Rotator();
	if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(
		ADirectionalLight::StaticClass(),
		FTransform(SunRot, FVector::ZeroVector, FVector::OneVector)))
	{
		Sun->Tags.Add(TEXT("CosmOwned"));
		if (ULightComponent* LightComp = Sun->GetLightComponent())
		{
			LightComp->SetIntensity(StarIntensity);
			LightComp->SetLightColor(SunColor);
			if (UDirectionalLightComponent* DirComp = Cast<UDirectionalLightComponent>(LightComp))
			{
				DirComp->SetAtmosphereSunLight(true);
				DirComp->SetAtmosphereSunLightIndex(0);
				// The renderer warns when two directional lights compete for
				// forward shading/translucency. The star is the authoritative
				// key light; the night fill is deferred-only.
				DirComp->SetForwardShadingPriority(1);
			}
		}
	}

	// Night-side fill: KSP keeps the dark side readable instead of pure black.
	// A shadowless, low-intensity directional light opposite the sun gives the
	// terrain a cool ambient without flattening the day side.
	const FRotator FillRot = FRotationMatrix::MakeFromX(-SunDir).Rotator();
	if (ADirectionalLight* Fill = World->SpawnActor<ADirectionalLight>(
		ADirectionalLight::StaticClass(),
		FTransform(FillRot, FVector::ZeroVector, FVector::OneVector)))
	{
		Fill->Tags.Add(TEXT("CosmOwned"));
		if (UDirectionalLightComponent* FillComp =
			Cast<UDirectionalLightComponent>(Fill->GetLightComponent()))
		{
			FillComp->SetMobility(EComponentMobility::Movable);
			FillComp->SetIntensity(0.35f);
			FillComp->SetLightColor(FLinearColor(0.55f, 0.68f, 1.0f));
			FillComp->SetCastShadows(false);
			FillComp->SetAtmosphereSunLight(false);
			FillComp->SetForwardShadingPriority(0);
		}
	}

	// ---------------- deep-space galaxy backdrop + starlight ----------------
	// The sky actor supplies: the procedural Milky Way dome, a very faint
	// captured-galaxy sky light and a cool directional "galactic core" fill.
	// It follows the active camera and is hidden below an atmosphere, where
	// SkyAtmosphere owns the sky.
	if (ACosmSpaceSky* SpaceSky = World->SpawnActor<ACosmSpaceSky>())
	{
		SpaceSky->Tags.Add(TEXT("CosmOwned"));
		SpaceSky->Tags.Add(TEXT("CosmSpaceSky"));
		SpaceSky->InitializeSky(StarTint);
	}

	// ---------------- demo vessel: 200 km circular orbit, on rails ----------------
	// Put the parking orbit in Dustmoon's orbital plane. The old arbitrary
	// Y-axis tangent produced a near-polar orbit, so every lunar transfer had
	// to pay a ~90 degree plane change at the departure node.
	FVector VesselPlaneNormal = FVector(0.0, 0.0, 1.0);
	{
		FCosmBodyInfo HomeInfo;
		FCosmBodyInfo MoonInfo;
		bool bHaveMoon = false;
		if (Orbit->GetBodyInfo(PlanetHandle, HomeInfo))
		{
			TArray<FCosmBodyInfo> AllBodies;
			Orbit->GetAllBodies(AllBodies);
			for (const FCosmBodyInfo& Body : AllBodies)
			{
				if (Body.Name.ToString().Equals(
					TEXT("Dustmoon"), ESearchCase::IgnoreCase))
				{
					MoonInfo = Body;
					bHaveMoon = true;
					break;
				}
			}
		}
		if (bHaveMoon)
		{
			const FVector MoonRel = MoonInfo.UniPosM - HomeInfo.UniPosM;
			const FVector MoonVel = MoonInfo.UniVelMps - HomeInfo.UniVelMps;
			const FVector Candidate = FVector::CrossProduct(MoonRel, MoonVel);
			if (Candidate.Size() > 1.0)
			{
				VesselPlaneNormal = Candidate.GetSafeNormal();
			}
		}
	}
	FVector VesselDir = (DayDir * 0.80 + FVector(0.10, 0.50, 0.60)).GetSafeNormal();
	VesselDir -= VesselPlaneNormal * FVector::DotProduct(VesselDir, VesselPlaneNormal);
	if (VesselDir.SizeSquared() < 1.0e-6)
	{
		VesselDir = FVector::CrossProduct(
			VesselPlaneNormal, FVector(1.0, 0.0, 0.0));
	}
	VesselDir = VesselDir.GetSafeNormal();
	const double VesselOrbitR = PlanetDef->RadiusMeters + 200000.0;
	const FVector VesselUniM = PlanetUniPosM + VesselDir * VesselOrbitR;
	const FVector Tangent = FVector::CrossProduct(
		VesselPlaneNormal, VesselDir).GetSafeNormal();
	const double OrbitSpeed = FMath::Sqrt(PlanetDef->GetGM() / VesselOrbitR);
	const FRotator ShipRot = FRotationMatrix::MakeFromZ(Tangent).Rotator();
	const FTransform VesselSpawnT(ShipRot, Origin->ToWorldCm(VesselUniM), FVector::OneVector);

	DemoVessel = World->SpawnActor<AVessel>(AVessel::StaticClass(), VesselSpawnT);
	if (DemoVessel)
	{
		DemoVessel->InitializeInUniverse(VesselUniM, Tangent * OrbitSpeed);
	}

	// ---------------- launch handoff: spawn the player's vessel ----------------
	if (Session && Session->HandoffMode == ECosmHandoffMode::LaunchToSpace)
	{
		// The surface rocket can launch from any landable body. Interpret the
		// planet-local handoff state at that body, not always at the home world.
		FCosmBodyHandle HandoffBodyHandle = PlanetHandle;
		FVector HandoffBodyPosM = PlanetUniPosM;
		double HandoffBodyGM = PlanetDef ? PlanetDef->GetGM() : 0.0;
		double HandoffBodyRadiusM = PlanetDef ? PlanetDef->RadiusMeters : 0.0;
		if (Session->Landing.bValid)
		{
			const FCosmBodyHandle* Found = Handles.Find(
				FName(Session->Landing.PlanetName));
			FCosmBodyInfo HandoffInfo;
			if (Found && Orbit->GetBodyInfo(*Found, HandoffInfo)
				&& HandoffInfo.GM > 0.0)
			{
				HandoffBodyHandle = *Found;
				HandoffBodyPosM = HandoffInfo.UniPosM;
				HandoffBodyGM = HandoffInfo.GM;
				HandoffBodyRadiusM = HandoffInfo.SurfaceRadiusM;
			}
		}

		const FVector Dir = Session->HandoffDirection.GetSafeNormal();
		if (PlanetDef && (Session->bHasHandoffFlightState || !Dir.IsNearlyZero()))
		{
			const bool bInheritFlightState = Session->bHasHandoffFlightState
				&& Session->HandoffLocalPositionM.SizeSquared() > 1.0;

			FVector HandoffPosition;
			FVector HandoffVel;
			FRotator HandoffRot;

			if (bInheritFlightState)
			{
				// Full inheritance: position above the datum, velocity relative
				// to the planet, and the actual rocket attitude in planet space.
				HandoffPosition = HandoffBodyPosM + Session->HandoffLocalPositionM;
				HandoffVel = Session->HandoffLocalVelocityMps;

				FVector Up = Session->HandoffAttitudeUp.GetSafeNormal();
				FVector Fwd = Session->HandoffAttitudeForward.GetSafeNormal();
				if (Up.IsNearlyZero())
				{
					Up = (HandoffPosition - HandoffBodyPosM).GetSafeNormal();
				}
				Fwd = (Fwd - Up * FVector::DotProduct(Fwd, Up)).GetSafeNormal();
				if (Fwd.IsNearlyZero())
				{
					const FVector Ref = FMath::Abs(Up.Z) > 0.9
						? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
					Fwd = FVector::CrossProduct(Ref, Up).GetSafeNormal();
				}
				HandoffRot = FRotationMatrix::MakeFromXZ(Fwd, Up).Rotator();
			}
			else
			{
				// Legacy fallback for old handoffs without a full state: the
				// previous 160 km parking-orbit insertion assist.
				const double InsertionAltitudeM = FMath::Max(
					Session->HandoffAltitudeM, 160000.0);
				const double HandoffR = HandoffBodyRadiusM + InsertionAltitudeM;
				HandoffPosition = HandoffBodyPosM + Dir * HandoffR;
				const FVector Ref = FMath::Abs(Dir.Z) > 0.9
					? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
				const FVector East = FVector::CrossProduct(Ref, Dir).GetSafeNormal();
				const double Vcirc = FMath::Sqrt(HandoffBodyGM / HandoffR);
				HandoffVel = East * Vcirc;
				HandoffRot = FRotationMatrix::MakeFromZ(
					HandoffVel.GetSafeNormal()).Rotator();
			}

			const FTransform HandoffT(
				HandoffRot, Origin->ToWorldCm(HandoffPosition), FVector::OneVector);
			LaunchVessel = World->SpawnActor<AVessel>(
				AVessel::StaticClass(), HandoffT);
			if (LaunchVessel)
			{
				LaunchVessel->Tags.Add(TEXT("CosmOwned"));
				// A VAB design authored on the surface follows the vehicle into
				// space; stage/fuel are restored afterwards from the handoff.
				if (Session->bHasVabConfig)
				{
					LaunchVessel->ApplyVabConfig(Session->VabConfig);
				}
				LaunchVessel->InitializeInUniverse(HandoffPosition, HandoffVel);
				LaunchVessel->SetActorRotation(HandoffRot);
				if (Session->bHasStageFuelState)
				{
					LaunchVessel->RestoreStageFuelState(
						Session->HandoffStage, Session->HandoffStageFuelKg);
				}
				else
				{
					LaunchVessel->RestoreFlightState(
						Session->HandoffStage, Session->HandoffFuelKg);
				}
				if (!bInheritFlightState)
				{
					LaunchVessel->ForceRailsState(HandoffPosition, HandoffVel);
				}
				LaunchHandoffPosition = HandoffPosition;
				LaunchHandoffVelocity = HandoffVel;
				bHasLaunchHandoffState = true;

				// The initial observer pawn may already have received the old
				// "look down at the planet" orbit rotation. Override it now so
				// the camera enters the trail view with the vessel.
				if (APlayerController* PC = World->GetFirstPlayerController())
				{
					const FVector Up = (HandoffPosition - HandoffBodyPosM).GetSafeNormal();
					FVector Forward = HandoffVel.GetSafeNormal();
					Forward = (Forward - Up * FVector::DotProduct(Forward, Up))
						.GetSafeNormal();
					if (!Up.IsNearlyZero() && !Forward.IsNearlyZero())
					{
						PC->SetControlRotation(
							FRotator(-15.0, Forward.Rotation().Yaw, 0.0));
					}
				}

				FCosmBodyInfo BodyInfo;
				if (Orbit->GetBodyInfo(HandoffBodyHandle, BodyInfo) && BodyInfo.GM > 0.0)
				{
					const FVector RelPos = HandoffPosition - BodyInfo.UniPosM;
					FOrbitalElements Elements;
					const double UT = Time ? Time->GetUniverseTime() : 0.0;
					if (CosmKepler::StateToElements(
						RelPos, HandoffVel, BodyInfo.GM, UT, Elements))
					{
						const double PeM = Elements.SemiMajorAxisM
							* (1.0 - Elements.Eccentricity) - BodyInfo.SurfaceRadiusM;
						const double ApM = Elements.SemiMajorAxisM
							* (1.0 + Elements.Eccentricity) - BodyInfo.SurfaceRadiusM;
						UE_LOG(LogTemp, Display,
							TEXT("CosmLaunch: inherited orbit Pe=%.1f km Ap=%.1f km e=%.3f, v=%.0f m/s, attitude=(%.2f,%.2f,%.2f)"),
							PeM / 1000.0, ApM / 1000.0, Elements.Eccentricity,
							HandoffVel.Size(), HandoffRot.Vector().X,
							HandoffRot.Vector().Y, HandoffRot.Vector().Z);
					}
					else
					{
						UE_LOG(LogTemp, Display,
							TEXT("CosmLaunch: inherited state is unbound/hyperbolic, v=%.0f m/s; manual flight"),
							HandoffVel.Size());
					}
				}
				UE_LOG(LogTemp, Display,
					TEXT("CosmLaunch: spawned launch vessel at %.1f km datum, stage=%d fuel=%.0f kg, inherited=%d"),
					(HandoffPosition - HandoffBodyPosM).Size() / 1000.0
						- HandoffBodyRadiusM / 1000.0,
					Session->HandoffStage, Session->HandoffFuelKg,
					bInheritFlightState ? 1 : 0);
			}
		}
		Session->HandoffMode = ECosmHandoffMode::None;
	}

	// ---------------- visible stars / special bodies ----------------
	for (const FCosmSystemBodyDef& Body : Bodies)
	{
		if (Body.VisualRadiusM <= 0.0)
		{
			continue;
		}

		const FCosmBodyHandle* Handle = Handles.Find(Body.Name);
		if (!Handle || !Handle->IsValid())
		{
			continue;
		}

		if (ACosmBodyVisualActor* Visual = World->SpawnActor<ACosmBodyVisualActor>())
		{
			Visual->Tags.Add(TEXT("CosmOwned"));
			Visual->InitVisual(
				*Handle, Body.VisualRadiusM, Body.MapColor, 1.0f,
				Body.ParentName.IsNone());
		}
	}

	// ---------------- atmosphere for the home world ----------------
	if (HomePlanetActor && PlanetDef && PlanetDef->Atmosphere.bHasAtmosphere)
	{
		if (ASkyAtmosphere* Sky = World->SpawnActor<ASkyAtmosphere>())
		{
			Sky->Tags.Add(TEXT("CosmOwned"));
			if (USkyAtmosphereComponent* Atmosphere = Sky->GetComponent())
			{
				Atmosphere->SetMobility(EComponentMobility::Movable);
			}
			Sky->AttachToActor(HomePlanetActor, FAttachmentTransformRules::KeepRelativeTransform);
			Sky->SetActorRelativeLocation(FVector::ZeroVector);
			Sky->SetActorRelativeRotation(FRotator::ZeroRotator);

			if (USkyAtmosphereComponent* Atmosphere = Sky->GetComponent())
			{
				Atmosphere->TransformMode = ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;
				Atmosphere->SetBottomRadius(static_cast<float>(PlanetDef->RadiusMeters / 1000.0));
				Atmosphere->SetAtmosphereHeight(
					static_cast<float>(FMath::Max(PlanetDef->Atmosphere.TopAltitudeMeters, 10000.0) / 1000.0));
				Atmosphere->SetGroundAlbedo(FColor(45, 65, 85));
			}
		}

		if (ASkyLight* SkyLight = World->SpawnActor<ASkyLight>())
		{
			SkyLight->Tags.Add(TEXT("CosmOwned"));
			if (USkyLightComponent* SkylightComp = SkyLight->GetLightComponent())
			{
				SkylightComp->SetMobility(EComponentMobility::Movable);
			}
			SkyLight->AttachToActor(HomePlanetActor, FAttachmentTransformRules::KeepRelativeTransform);
			SkyLight->SetActorRelativeLocation(DayDir * ((PlanetDef->RadiusMeters + 30000.0) * 100.0));
			SkyLight->SetActorRelativeRotation(FRotationMatrix::MakeFromZ(DayDir).Rotator());

			if (USkyLightComponent* SkyLightComp = SkyLight->GetLightComponent())
			{
				SkyLightComp->bRealTimeCapture = true;
				SkyLightComp->SetIntensity(0.5f);
				SkyLightComp->RecaptureSky();
			}
		}

		// Stable exposure/contrast for the compact system: keep the engine's
		// auto exposure and bias it slightly down.
		if (APostProcessVolume* PostProcess = World->SpawnActor<APostProcessVolume>())
		{
			PostProcess->Tags.Add(TEXT("CosmOwned"));
			PostProcess->bUnbound = true;
			PostProcess->BlendWeight = 1.0f;
			PostProcess->Priority = 1.0f;

			FPostProcessSettings& Settings = PostProcess->Settings;
			Settings.bOverride_AutoExposureBias = true;
			Settings.AutoExposureBias = -1.0f;

			// Lock adaptation: min == max disables eye adaptation. The old
			// histogram exposure changed the whole scene brightness as the
			// camera turned from a lit planet to empty space.
			Settings.bOverride_AutoExposureMinBrightness = true;
			Settings.bOverride_AutoExposureMaxBrightness = true;
			Settings.AutoExposureMinBrightness = 0.5f;
			Settings.AutoExposureMaxBrightness = 0.5f;

			Settings.bOverride_BloomIntensity = true;
			Settings.BloomIntensity = 0.15f;

			Settings.bOverride_ColorContrast = true;
			Settings.ColorContrast = FVector4(1.10f, 1.10f, 1.10f, 1.0f);

			Settings.bOverride_ColorSaturation = true;
			Settings.ColorSaturation = FVector4(1.15f, 1.15f, 1.15f, 1.0f);
		}
	}

	// Other atmosphere-bearing planets get their own sky shell. Keeping one
	// atmosphere per planet (rather than reusing the home world's component)
	// gives every terminator a planet-specific limb and keeps the far shell,
	// PQS and EVA layers under the same scattering model.
	for (const FCosmSystemBodyDef& Body : Bodies)
	{
		if (!Body.PlanetDefinition
			|| !Body.PlanetDefinition->Atmosphere.bHasAtmosphere)
		{
			continue;
		}
		const FCosmBodyHandle* Handle = Handles.Find(Body.Name);
		if (!Handle || !Handle->IsValid())
		{
			continue;
		}
		ACosmPlanetActor* PlanetActor = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), *Handle);
		if (!PlanetActor)
		{
			continue;
		}

		TArray<AActor*> ExistingChildren;
		PlanetActor->GetAttachedActors(ExistingChildren);
		bool bAlreadyHasAtmosphere = false;
		for (AActor* Child : ExistingChildren)
		{
			if (Child && Child->IsA<ASkyAtmosphere>())
			{
				bAlreadyHasAtmosphere = true;
				break;
			}
		}
		if (bAlreadyHasAtmosphere)
		{
			continue;
		}

		ASkyAtmosphere* Sky = World->SpawnActor<ASkyAtmosphere>();
		if (!Sky)
		{
			continue;
		}
		Sky->Tags.Add(TEXT("CosmOwned"));
		Sky->AttachToActor(PlanetActor, FAttachmentTransformRules::KeepRelativeTransform);
		Sky->SetActorRelativeLocation(FVector::ZeroVector);
		Sky->SetActorRelativeRotation(FRotator::ZeroRotator);
		USkyAtmosphereComponent* Atmosphere = Sky->GetComponent();
		if (!Atmosphere)
		{
			continue;
		}
		Atmosphere->SetMobility(EComponentMobility::Movable);
		Atmosphere->TransformMode =
			ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;
		Atmosphere->SetBottomRadius(
			static_cast<float>(Body.PlanetDefinition->RadiusMeters / 1000.0));
		Atmosphere->SetAtmosphereHeight(static_cast<float>(
			FMath::Max(Body.PlanetDefinition->Atmosphere.TopAltitudeMeters, 10000.0)
			/ 1000.0));

		const FLinearColor Tint = Body.PlanetDefinition->Atmosphere.TintColor;
		const FLinearColor Blue(0.055f, 0.16f, 0.42f, 1.0f);
		Atmosphere->SetRayleighScatteringScale(0.16f);
		Atmosphere->SetRayleighScattering(FMath::Lerp(Blue, Tint, 0.25f));
		Atmosphere->SetMieScatteringScale(0.010f);
		Atmosphere->SetMieScattering(
			FMath::Lerp(Blue * 0.10f, Tint * 0.55f, 0.30f));
		Atmosphere->SetMieAbsorptionScale(0.004f);
		Atmosphere->SetMieAnisotropy(0.68f);
		Atmosphere->SetMultiScatteringFactor(1.05f);
		Atmosphere->SetSkyLuminanceFactor(
			FLinearColor(0.92f, 0.94f, 0.97f, 1.0f));
		Atmosphere->SetGroundAlbedo(FColor(45, 65, 85));
	}

	World->SetMapNeedsLightingFullyRebuilt(0, 0);
}

void ACosmFoundryGameMode::SetupSurfaceWorld()
{
	COSM_ARCH_SCOPE_CAT(TEXT("SetupSurfaceWorld"), TEXT("World"));
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (AWorldSettings* WorldSettings = World->GetWorldSettings())
	{
		WorldSettings->bEnableWorldOriginRebasing = false;
	}

	StripForeignLevelActors();

	UCosmSessionSubsystem* Session = GetSessionSubsystem();
	FCosmLandingSite Site;
	if (Session && Session->Landing.bValid)
	{
		Site = Session->Landing;
	}
	else
	{
		Site = MakeDefaultLandingSite();
		if (Session)
		{
			Session->Landing = Site;
		}
	}

	// The surface world starts from a landing record, not from the space-world
	// actor graph. Load the same planet definition by name so the local tile
	// can build the authoritative Profile sampler instead of legacy geography.
	UPlanetDefinition* SurfacePlanetDef = PlanetDef.Get();
	if (!Site.PlanetName.IsEmpty())
	{
		TArray<FCosmSystemBodyDef> SurfaceBodies;
		FName SurfaceHome;
		FString SurfaceLoadError;
		LoadedPlanets.Reset();
		const FString SystemPath = FPaths::Combine(
			FPaths::ProjectConfigDir(), SystemDefinitionFile);
		if (CosmSystemLoader::LoadSystem(
			this, SystemPath, SurfaceBodies, SurfaceHome,
			LoadedPlanets, SurfaceLoadError))
		{
			for (const TObjectPtr<UPlanetDefinition>& Candidate : LoadedPlanets)
			{
				if (Candidate
					&& Candidate->DisplayName.ToString() == Site.PlanetName)
				{
					SurfacePlanetDef = Candidate.Get();
					break;
				}
			}
		}
		else
		{
			UE_LOG(LogTemp, Warning,
				TEXT("CosmSurface: planet definition load failed: %s"),
				*SurfaceLoadError);
		}
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	LocalMap = World->SpawnActor<ACosmLocalMapActor>(
		ACosmLocalMapActor::StaticClass(), FTransform::Identity, SpawnParams);
	if (LocalMap)
	{
		LocalMap->Tags.Add(TEXT("CosmOwned"));
		LocalMap->SetPlanetDefinition(SurfacePlanetDef);
		LocalMap->BuildMap(Site);
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("CosmSurface: failed to spawn local map"));
	}

	// ---------------- launch pad + surface rocket ----------------
	if (LocalMap)
	{
		const bool bEntry = Session
			&& Session->HandoffMode == ECosmHandoffMode::EntryToSurface;

		FVector2D PadLocal = LocalMap->GetLandingPointLocalM() + FVector2D(40.0, 40.0);
		if (bEntry)
		{
			PadLocal = LocalMap->GetLandingPointLocalM();
		}
		else
		{
			FCosmLocalTile PadTile;
			if (!LocalMap->GetTileAtLocal(PadLocal.X, PadLocal.Y, PadTile) ||
				PadTile.bWater)
			{
				PadLocal = LocalMap->GetLandingPointLocalM() + FVector2D(10.0, 10.0);
			}
		}

		const double PadGroundM = LocalMap->GetGroundZLocal(
			PadLocal.X, PadLocal.Y);
		if (AStaticMeshActor* Pad = World->SpawnActor<AStaticMeshActor>(
			AStaticMeshActor::StaticClass(),
			FTransform(
				FRotator::ZeroRotator,
				LocalMap->LocalToWorldCm(PadLocal.X, PadLocal.Y, PadGroundM + 0.25),
				FVector::OneVector),
			SpawnParams))
		{
			Pad->Tags.Add(TEXT("CosmOwned"));
			if (UStaticMeshComponent* PadMesh = Pad->GetStaticMeshComponent())
			{
				PadMesh->SetMobility(EComponentMobility::Movable);
				PadMesh->SetStaticMesh(LoadObject<UStaticMesh>(
					nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")));
				PadMesh->SetWorldScale3D(FVector(20.0, 20.0, 0.5));
				PadMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				PadMesh->SetGenerateOverlapEvents(false);
				PadMesh->SetCastShadow(false);
			}
		}

		SurfaceRocket = World->SpawnActor<ACosmSurfaceRocket>(
			ACosmSurfaceRocket::StaticClass(), FTransform::Identity, SpawnParams);
		if (SurfaceRocket)
		{
			SurfaceRocket->Tags.Add(TEXT("CosmOwned"));
			if (Session && Session->bHasVabConfig)
			{
				SurfaceRocket->ApplyVabConfig(Session->VabConfig);
			}
			if (bEntry)
			{
				// Full reentry state: radial descent plus the horizontal orbital
				// velocity mapped into the local tile frame. The old path only
				// carried HandoffVerticalSpeedMps, so a returning vessel fell
				// straight down.
				FVector LocalVelocity = Session->HandoffLocalVelocityMps;
				const FVector Radial = Session->HandoffDirection.GetSafeNormal();
				const FVector East = LocalMap->GetLandingEast().GetSafeNormal();
				const FVector North = LocalMap->GetLandingNorth().GetSafeNormal();
				const double VerticalMps = FVector::DotProduct(LocalVelocity, Radial);
				const FVector Horizontal = LocalVelocity - Radial * VerticalMps;
				const FVector2D LocalHorizontal(
					FVector::DotProduct(Horizontal, East),
					FVector::DotProduct(Horizontal, North));

				SurfaceRocket->InitializeEntry(
					LocalMap,
					Session->HandoffAltitudeM,
					VerticalMps,
					Session->HandoffStage,
					Session->HandoffFuelKg,
					LocalHorizontal,
					PadLocal,
					Session->bHasStageFuelState
						? Session->HandoffStageFuelKg : TArray<double>());
				Session->HandoffMode = ECosmHandoffMode::None;
				UE_LOG(LogTemp, Display,
					TEXT("CosmEntry: spawning surface entry vehicle at %.1f km, stage=%d fuel=%.0f kg, v=(%.0f,%.0f,%.0f) m/s"),
					Session->HandoffAltitudeM / 1000.0,
					Session->HandoffStage, Session->HandoffFuelKg,
					LocalVelocity.X, LocalVelocity.Y, LocalVelocity.Z);
			}
			else
			{
				SurfaceRocket->InitializeOnPad(LocalMap, PadLocal);

				// Dev hook: `-CosmRocketAlt=100` places the pad rocket at 100 km
				// and lets the normal launch handoff run without a 2-minute climb.
				float TestAltitudeKm = 0.0f;
				if (FParse::Value(
					FCommandLine::Get(), TEXT("CosmRocketAlt="), TestAltitudeKm) &&
					TestAltitudeKm > 0.0f)
				{
					SurfaceRocket->SetTestAltitude(TestAltitudeKm * 1000.0);
					UE_LOG(LogTemp, Display,
						TEXT("CosmLaunch: test altitude %.1f km on the pad rocket"),
						TestAltitudeKm);
				}
				else if (FParse::Param(
					FCommandLine::Get(), TEXT("CosmAutoLaunch")))
				{
					SurfaceRocket->SetThrottleFull();
					UE_LOG(LogTemp, Display,
						TEXT("CosmLaunch: auto-launch full throttle"));
				}
			}
		}
	}

	// ---------------- local sky / sun / exposure ----------------
	const bool bHasAtmosphere = Site.AtmosphereTopM > 0.0;

	const FTransform SunTransform(
		FRotator(-48.0, 35.0, 0.0), FVector::ZeroVector, FVector::OneVector);
	if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(
		ADirectionalLight::StaticClass(), SunTransform, SpawnParams))
	{
		Sun->Tags.Add(TEXT("CosmOwned"));
		if (ULightComponent* LightComp = Sun->GetLightComponent())
		{
			LightComp->SetMobility(EComponentMobility::Movable);
			// The surface map is a local patch and the fixed exposure needs
			// more key light than the space world to keep the daytime forest
			// readable.
			const float StarScale = Session
				? FMath::Clamp(Session->StarLightIntensity / 6.0f, 0.6f, 1.6f)
				: 1.0f;
			LightComp->SetIntensity(12.0f * StarScale);
			LightComp->SetLightColor(Session
				? FMath::Lerp(FLinearColor::White, Session->StarLightColor, 0.40f)
				: FLinearColor(1.0f, 0.96f, 0.88f));
			if (UDirectionalLightComponent* DirComp = Cast<UDirectionalLightComponent>(LightComp))
			{
				DirComp->SetAtmosphereSunLight(true);
				DirComp->SetAtmosphereSunLightIndex(0);
				DirComp->SetForwardShadingPriority(1);
			}
		}
	}

	if (bHasAtmosphere)
	{
		// Match the space atmosphere: same planet top altitude and curvature,
		// so the skyline does not change when switching display layers.
		const double LocalTopM = FMath::Max(Site.AtmosphereTopM, 60000.0);
		const FTransform SkyTransform(
			FRotator::ZeroRotator,
			FVector(0.0, 0.0, LocalTopM * 100.0),
			FVector::OneVector);
		if (ASkyAtmosphere* Sky = World->SpawnActor<ASkyAtmosphere>(
			ASkyAtmosphere::StaticClass(), SkyTransform, SpawnParams))
		{
			Sky->Tags.Add(TEXT("CosmOwned"));
			if (USkyAtmosphereComponent* Atmosphere = Sky->GetComponent())
			{
				Atmosphere->SetMobility(EComponentMobility::Movable);
				Atmosphere->TransformMode = ESkyAtmosphereTransformMode::PlanetTopAtComponentTransform;
				Atmosphere->SetBottomRadius(
					static_cast<float>(FMath::Max(Site.PlanetRadiusM / 1000.0, 1.0)));
				Atmosphere->SetAtmosphereHeight(
					static_cast<float>(LocalTopM / 1000.0));
				Atmosphere->SetGroundAlbedo(FColor(72, 92, 62));
			}
		}
	}

	const FTransform SkyLightTransform(
		FRotator::ZeroRotator, FVector(0.0, 0.0, 500.0), FVector::OneVector);
	if (ASkyLight* SkyLight = World->SpawnActor<ASkyLight>(
		ASkyLight::StaticClass(), SkyLightTransform, SpawnParams))
	{
		SkyLight->Tags.Add(TEXT("CosmOwned"));
		if (USkyLightComponent* SkyLightComp = SkyLight->GetLightComponent())
		{
			SkyLightComp->SetMobility(EComponentMobility::Movable);
			SkyLightComp->bRealTimeCapture = true;
			SkyLightComp->SetIntensity(bHasAtmosphere ? 1.2f : 0.25f);
			SkyLightComp->RecaptureSky();
		}
	}

	if (bHasAtmosphere)
	{
		// Gentle distance fog hides the far edge of the streamed low-LOD patch
		// and gives the seamless tile world a much deeper horizon. Airless
		// worlds skip it entirely: no haze, no fake atmosphere.
		if (AExponentialHeightFog* Fog = World->SpawnActor<AExponentialHeightFog>(
			AExponentialHeightFog::StaticClass(), FTransform::Identity, SpawnParams))
		{
			Fog->Tags.Add(TEXT("CosmOwned"));
			if (UExponentialHeightFogComponent* FogComp = Fog->GetComponent())
			{
				FogComp->SetMobility(EComponentMobility::Movable);
				// Thin enough to keep the foreground readable; the far LOD edge
				// still fades into haze.
				FogComp->SetFogDensity(0.0025f);
				FogComp->SetFogHeightFalloff(0.08f);
				FogComp->SetFogMaxOpacity(0.75f);
				FogComp->SetStartDistance(200000.0f);   // 2 km
				FogComp->SetFogInscatteringColor(
					FLinearColor(0.42f, 0.58f, 0.82f, 1.0f));
			}
		}
	}

	if (APostProcessVolume* PostProcess = World->SpawnActor<APostProcessVolume>(
		APostProcessVolume::StaticClass(), FTransform::Identity, SpawnParams))
	{
		PostProcess->Tags.Add(TEXT("CosmOwned"));
		PostProcess->bUnbound = true;
		PostProcess->BlendWeight = 1.0f;
		PostProcess->Priority = 1.0f;

		FPostProcessSettings& Settings = PostProcess->Settings;
		Settings.bOverride_AutoExposureBias = true;
		Settings.AutoExposureBias = -1.6f;

		// Fixed exposure in the local surface world as well. The local sky is
		// rebuilt between day and night, so adaptation would pump constantly.
		Settings.bOverride_AutoExposureMinBrightness = true;
		Settings.bOverride_AutoExposureMaxBrightness = true;
		Settings.AutoExposureMinBrightness = 0.5f;
		Settings.AutoExposureMaxBrightness = 0.5f;

		Settings.bOverride_BloomIntensity = true;
		Settings.BloomIntensity = 0.15f;

		Settings.bOverride_ColorContrast = true;
		Settings.ColorContrast = FVector4(1.08f, 1.08f, 1.08f, 1.0f);

		Settings.bOverride_ColorSaturation = true;
		Settings.ColorSaturation = FVector4(1.10f, 1.10f, 1.10f, 1.0f);
	}

	World->SetMapNeedsLightingFullyRebuilt(0, 0);

	UE_LOG(LogTemp, Display,
		TEXT("CosmSurface: separate surface world ready - map '%s', biome '%s', lodTris=%d highChunks=%d"),
		*Site.PlanetName, *Site.BiomeName,
		LocalMap ? LocalMap->GetLowTriangleCount() : 0,
		LocalMap ? LocalMap->GetHighChunkCount() : 0);

	if (APlayerController* PC = World->GetFirstPlayerController())
	{
		PlacePlayerPawn(PC);
	}
}

void ACosmFoundryGameMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);
	PlacePlayerPawn(NewPlayer);
}

void ACosmFoundryGameMode::PlacePlayerPawn(APlayerController* NewPlayer)
{
	COSM_ARCH_SCOPE_CAT(TEXT("PlacePlayerPawn"), TEXT("World"));
	if (!NewPlayer)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	APawn* Pawn = NewPlayer->GetPawn();
	if (!Pawn)
	{
		UClass* PawnClass = DefaultPawnClass ? DefaultPawnClass.Get() : nullptr;
		if (!PawnClass)
		{
			return;
		}

		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Pawn = World->SpawnActor<APawn>(PawnClass, FTransform::Identity, SpawnParams);
		if (!Pawn)
		{
			return;
		}
		NewPlayer->Possess(Pawn);
	}

	if (bSurfaceWorld)
	{
		if (SurfaceRocket && SurfaceRocket->IsEntrySpawn())
		{
			if (NewPlayer->GetPawn() != SurfaceRocket)
			{
				NewPlayer->Possess(SurfaceRocket);
			}
			if (LocalMap)
			{
				LocalMap->SetStreamingFocus(SurfaceRocket);
			}
			SurfaceRocket->NotifyPossessed();
			return;
		}
		if (LocalMap)
		{
			LocalMap->EnterMap(NewPlayer);
		}
		return;
	}

	if (LaunchVessel)
	{
		if (NewPlayer->GetPawn() != LaunchVessel)
		{
			NewPlayer->Possess(LaunchVessel);
		}
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			Origin->SetFocusActor(LaunchVessel);
		}
		FVector ViewUp;
		FVector ViewForward;
		if (bHasLaunchHandoffState)
		{
			// Re-apply the exact inherited state after the origin focus moved to
			// the vessel. Do not force a circular parking orbit; the HUD computes
			// the real osculating orbit from this state.
			LaunchVessel->SetUniverseState(
				LaunchHandoffPosition, LaunchHandoffVelocity);
			ViewUp = (LaunchHandoffPosition - PlanetUniPosM).GetSafeNormal();
			ViewForward = LaunchHandoffVelocity;
		}
		else
		{
			ViewUp = (LaunchVessel->GetUniversePosMeters() - PlanetUniPosM).GetSafeNormal();
			ViewForward = LaunchVessel->GetUniverseVelMps();
		}

		// Third-person trail view along the insertion direction. The old code
		// looked straight down at the planet, which left the camera stuck in an
		// "orbit view" all the way through launch and re-entry.
		if (!ViewUp.IsNearlyZero())
		{
			FVector Forward = ViewForward.GetSafeNormal();
			Forward = (Forward - ViewUp * FVector::DotProduct(Forward, ViewUp))
				.GetSafeNormal();
			if (Forward.IsNearlyZero())
			{
				const FVector Ref = FMath::Abs(ViewUp.Z) > 0.9
					? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
				Forward = FVector::CrossProduct(Ref, ViewUp).GetSafeNormal();
			}
			NewPlayer->SetControlRotation(
				FRotator(-15.0, Forward.Rotation().Yaw, 0.0));
		}
		return;
	}

	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Origin)
	{
		return;
	}

	Origin->SetFocusActor(Pawn);

	if (!ObserverStartUniM.IsNearlyZero())
	{
		Pawn->SetActorLocation(Origin->ToWorldCm(ObserverStartUniM));
	}

	if (PlanetHandle.IsValid())
	{
		// Orbit view: look along the local tangent with the planet below, so
		// the horizon and space are both visible instead of a nadir close-up.
		const FVector PawnUniM = Origin->ToUniverseM(Pawn->GetActorLocation());
		const FVector Up = (PawnUniM - PlanetUniPosM).GetSafeNormal();
		FVector Tangent = FVector::CrossProduct(Up, FVector(0.0, 0.0, 1.0));
		if (Tangent.IsNearlyZero())
		{
			Tangent = FVector::CrossProduct(Up, FVector(1.0, 0.0, 0.0));
		}
		Tangent = Tangent.GetSafeNormal();

		// Show the surface, not just the limb: the view center looks well below
		// the horizon, with a slice of space at the top of the frame.
		const FVector ViewDir = (Tangent - Up * 2.0).GetSafeNormal();
		if (!ViewDir.IsNearlyZero())
		{
			NewPlayer->SetControlRotation(ViewDir.Rotation());
		}
	}
}
