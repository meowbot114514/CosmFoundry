#include "CosmFoundryGameMode.h"
#include "CosmWorldScale.h"

#include "CosmPlanetSceneSubsystem.h"
#include "CosmContentCatalog.h"

#include "CosmArchTrace.h"
#include "Lab/CosmRigidBodyLab.h"
#include "Lab/CosmPlanetLab.h"
#include "Lab/CosmPlanetPainter.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "CosmosLightingRig.h"
#include "CosmosLightingSubsystem.h"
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
#include "CosmFlightSurface.h"
#include "CosmNoise.h"
#include "CosmObserverPawn.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOrbitalTypes.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetTypes.h"
#include "CosmPlayerController.h"
#include "CosmPlayMenuSubsystem.h"
#include "CosmAeroLabWindow.h"
#include "CosmSessionStart.h"
#include "CosmSaveGame.h"
#include "CosmSaveSubsystem.h"
#include "CosmSessionSubsystem.h"
#include "CosmSpaceSky.h"
#include "CosmSurfaceFlyer.h"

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

	DefaultPawnClass = ACosmSurveyPawn::StaticClass();
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("CosmPlanetLab"))
		|| FParse::Param(FCommandLine::Get(), TEXT("CosmPlanetPainter"))
		|| FParse::Param(FCommandLine::Get(), TEXT("CosmAeroLab")))
	{
		DefaultPawnClass = nullptr;
		HUDClass = nullptr;
		PlayerControllerClass = APlayerController::StaticClass();
		return;
	}
#endif
	if (UCosmSessionSubsystem* Session = GetSessionSubsystem()) { Session->bSurfaceMode = false; }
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

#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("CosmPlanetLab")))
	{
		CosmPlanetLab::Start(*GetWorld(), FPaths::ProjectConfigDir() / SystemDefinitionFile);
		return;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("CosmPlanetPainter")))
	{
		CosmPlanetPainter::Start(*GetWorld(), FPaths::ProjectConfigDir() / SystemDefinitionFile);
		return;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("CosmAeroLab")))
	{
		CosmAeroLab::StartStandalone(*GetWorld(), FPaths::ProjectConfigDir() / SystemDefinitionFile);
		return;
	}
#endif
	// Authoritative focus universe position for origin anchor selection/rebasing.
	// At high warp the vessel actor transform still holds the previous frame's
	// pose, so the origin would recenter a stale point and leave the current
	// frame's displacement as a huge world coordinate. Rails vessels are solved
	// exactly at the requested epoch; manual/Chaos vessels extrapolate their
	// body-relative state over the short frame gap.
	if (UWorld* SetupWorld = GetWorld())
	{
		if (UCosmOriginSubsystem* Origin = SetupWorld->GetSubsystem<UCosmOriginSubsystem>())
		{
			Origin->SetFocusUniverseProvider([](const AActor* Focus, double EpochSec, FVector& OutUniM)
			{
				if (const ACosmObserverPawn* Observer = Cast<ACosmObserverPawn>(Focus))
				{
					return Observer->GetUniversePositionAt(EpochSec, OutUniM);
				}
				const AVessel* Vessel = Cast<AVessel>(Focus);
				const UWorld* World = Vessel ? Vessel->GetWorld() : nullptr;
				const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
				if (!Vessel || !Orbit || EpochSec < 0.0)
				{
					return false;
				}
				const AVessel* StateVessel = Vessel->GetDockHost() ? Vessel->GetDockHost() : Vessel;
				if (StateVessel->IsOnRails())
				{
					FOrbitalElements Elements;
					FCosmBodyHandle Parent;
					if (!StateVessel->GetOrbitElements(Elements, Parent) || !Parent.IsValid())
					{
						return false;
					}
					FCosmBodyInfo ParentInfo;
					if (!Orbit->GetBodyInfoAtTime(Parent, EpochSec, ParentInfo) || ParentInfo.GM <= 0.0)
					{
						return false;
					}
					CosmKepler::FOrbitalState State;
					if (!CosmKepler::SolveState(Elements, ParentInfo.GM, EpochSec, State))
					{
						return false;
					}
					OutUniM = ParentInfo.UniPosM + State.PosM;
					return true;
				}
				const FCosmBodyHandle Body = StateVessel->GetVelocityReferenceBody();
				FVector RelPosM, RelVelMps;
				if (!Body.IsValid() || !StateVessel->GetBodyRelativeState(Body, RelPosM, RelVelMps))
				{
					return false;
				}
				FCosmBodyInfo BodyInfo;
				if (!Orbit->GetBodyInfoAtTime(Body, EpochSec, BodyInfo))
				{
					return false;
				}
				const double StateSec = StateVessel->GetStateUniverseTimeSec();
				const double Dt = StateSec >= 0.0 ? FMath::Clamp(EpochSec - StateSec, 0.0, 2.0) : 0.0;
				OutUniM = BodyInfo.UniPosM + RelPosM + RelVelMps * Dt;
				return true;
			});
		}
	}
	SetupSpaceWorld();

	if (UWorld* World = GetWorld())
	{
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			PlacePlayerPawn(PC);
			FString StartupSlot;
			if (DemoVessel && HomePlanetActor && CosmSessionStart::ShouldOpenTestSurface(
					UCosmPlayMenuSubsystem::IsNewBaseSession(*World), false, FCommandLine::Get())
				&& !FParse::Param(FCommandLine::Get(), TEXT("CosmDemoBase"))
				&& !FParse::Value(FCommandLine::Get(), TEXT("CosmLoadSlot="), StartupSlot)
				&& !FParse::Param(FCommandLine::Get(), TEXT("CosmCareer")))
			{
				const FVector Up = FVector(-0.843, 0.347, 0.411).GetSafeNormal();
				FCosmSurfaceSample Ground;
				if (CosmFlightSurface::SampleContact(*HomePlanetActor, PlanetHandle, DemoVessel->GetStateUniverseTimeSec(),
					Up * PlanetDef->RadiusMeters, Ground))
				{
					if (DemoVessel->IsOnRails()) { DemoVessel->ToggleManual(); }
					const double R = Ground.DatumRadiusM + Ground.GetSurfaceHeightM();
					const double Offset = DemoVessel->GetGroundContactClearanceM();
					DemoVessel->SetBodyRelativeState(PlanetHandle, Up * (R + Offset), FVector::ZeroVector);
					DemoVessel->SetActorRotation(FRotationMatrix::MakeFromZ(Up).ToQuat());
					DemoVessel->SetGroundContact(PlanetHandle, R, Offset);
					DemoVessel->SetLandedSleep(true);
					PC->Possess(DemoVessel);
					auto* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
					Origin->SetFocusActor(DemoVessel);
					Origin->InitializeOriginAt(DemoVessel->GetUniversePosMeters());
				}
			}
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("CosmRigidBodyLab")))
		{
			FString Station;
			FParse::Value(FCommandLine::Get(), TEXT("CosmRigidBodyLabStation="), Station);
			ACosmRigidBodyLab::FindOrSpawn(World, Station);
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
				Spec.AtmosphereTopM = Definition->Atmosphere.bHasAtmosphere ? Definition->Atmosphere.TopAltitudeMeters : 0.0;
				const double SeaLevelAirTemperatureC = Definition->Atmosphere.bOverrideSeaLevelTemperature
					? Definition->Atmosphere.SeaLevelTemperatureC : Definition->BaseTemperatureC;
				Spec.SeaTemperatureK = SeaLevelAirTemperatureC + 273.15;
				Spec.SeaLevelM = Definition->SeaLevelMeters;
				Spec.AtmosphereDensityKgM3 = Definition->Atmosphere.SeaLevelDensity;
				Spec.AtmosphereScaleHeightM = Definition->Atmosphere.ScaleHeightMeters;
				Spec.MaxSettledGroundWarpRate = Definition->MaxSettledGroundWarpRate;
				Spec.MaxAtmosphereWarpRate = Definition->MaxAtmosphereWarpRate;
				Spec.MaxSpaceWarpRate = Definition->MaxSpaceWarpRate;
				Spec.SafeWarpAltitudeM = Definition->SafeWarpAltitudeM;
				// Rotation must reach the orbit registry: the equator-frame
				// option and surface co-rotation both read it from FCosmBodyInfo.
				Spec.RotationPeriodSec = Definition->RotationPeriodSec;
				Spec.AxialTiltDeg = Definition->AxialTiltDeg;
			}
			// Named world-scale profile (A/B): saves record which one produced
			// them, so a mismatched load is refused instead of silently moving
			// every body.
			CosmWorldScale::ApplyToBody(!Spec.Parent.IsValid(), Spec.GM,
				Spec.Elements.SemiMajorAxisM, Spec.SOIRadiusOverrideM);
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
			const UCosmPlanetGeography* Geography = HomePlanetActor->GetGeography();
			if (Geography && Geography->IsInitialized())
			{
				Geography->EvalClimate(Dir, FMath::Max(HeightAboveSea, 0.0), TempC, Moisture);
			}
			else
			{
				PlanetDef->EvalClimate(Dir, FMath::Max(HeightAboveSea, 0.0), TempC, Moisture);
			}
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
	if (ACosmosLightingRig* Rig = World->SpawnActor<ACosmosLightingRig>(
		ACosmosLightingRig::StaticClass(), FTransform::Identity))
	{
		Rig->Tags.Add(TEXT("CosmOwned"));
		Rig->InitializeRig(SunDir, SunColor, StarIntensity);
		Rig->SetActorLocation(Origin->ToWorldCm(PlanetUniPosM));
		if (PlanetDef && PlanetDef->Atmosphere.bHasAtmosphere)
		{
			Rig->ConfigurePlanetAtmosphere(
				PlanetDef->RadiusMeters / 1000.0,
				(PlanetDef->RadiusMeters + FMath::Max(PlanetDef->Atmosphere.TopAltitudeMeters, 10000.0)) / 1000.0);
		}
		if (UCosmosLightingSubsystem* Lighting = World->GetSubsystem<UCosmosLightingSubsystem>())
		{
			Lighting->SetEnabled(true);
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
		// Demo/QA signal link: a visible, non-structural X-band antenna so the
		// default ship can exercise the signal graph without editing the craft.
		DemoVessel->AttachSignalTestAntenna();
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

	// A single atmosphere follows the camera SOI, including surface and EVA.
	World->SetMapNeedsLightingFullyRebuilt(0, 0);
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
