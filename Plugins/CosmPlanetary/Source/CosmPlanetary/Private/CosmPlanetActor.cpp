#include "CosmPlanetActor.h"
#include "CosmBodyFrame.h"
#include "CosmBodyRotation.h"

#include "CosmArchTrace.h"

#include "CosmTerrainLODComponent.h"
#include "CosmGlobalSurfaceMap.h"
#include "CosmHexGrid.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetShellComponent.h"
#include "CosmPlanetVisual.h"
#include "CosmOriginSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "Components/SceneComponent.h"
#include "ProceduralMeshComponent.h"
#include "Misc/Crc.h"

static TAutoConsoleVariable<int32> CVarSurfaceShellMode(
	TEXT("cosm.SurfaceShellMode"), 2,
	TEXT("High resolution shell at world creation: 0 original cube, 1 near cube, 2 near adaptive hex where available."));

static TAutoConsoleVariable<int32> CVarPlanetRotation(
	TEXT("cosm.PlanetRotation"), 1,
	TEXT("Rotate planet actors with their spin/tilt. Moon orbital elements are defined relative to the planet equator, so this is on by default; set 0 to freeze rotation."),
	ECVF_Default);

bool ACosmPlanetActor::IsRotationEnabled()
{
	return CVarPlanetRotation.GetValueOnGameThread() != 0;
}

FQuat ACosmPlanetActor::RotationAt(const UPlanetDefinition& Definition, double EpochSec)
{
	return IsRotationEnabled() ? FCosmBodyRotation::Evaluate(Definition.RotationPeriodSec,
		Definition.AxialTiltDeg, EpochSec) : FQuat::Identity;
}

ACosmPlanetActor::ACosmPlanetActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.10f;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	SceneRoot->SetMobility(EComponentMobility::Movable);

	Terrain = CreateDefaultSubobject<UCosmTerrainLODComponent>(TEXT("TerrainLOD"));

	FarShell = CreateDefaultSubobject<UCosmPlanetShellComponent>(TEXT("FarShell"));
	FarShell->SetupAttachment(SceneRoot);

	OceanSphere = CreateDefaultSubobject<UProceduralMeshComponent>(
		TEXT("OceanSphere"));
	OceanSphere->SetupAttachment(SceneRoot);
	OceanSphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	OceanSphere->SetGenerateOverlapEvents(false);
	OceanSphere->SetCastShadow(false);
	OceanSphere->bUseAsyncCooking = false;
	WeatherShell = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("CloudDeck"));
	PlantPatch = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Habitat"));
	for (UProceduralMeshComponent* Layer : {WeatherShell.Get(), PlantPatch.Get()})
	{
		Layer->SetupAttachment(SceneRoot);
		Layer->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Layer->SetGenerateOverlapEvents(false);
		Layer->SetCanEverAffectNavigation(false);
		Layer->SetCastShadow(false);
	}
}

void ACosmPlanetActor::BeginPlay()
{
	Super::BeginPlay();

	if (PlanetDefinition)
	{
		InitWithDefinition(PlanetDefinition);
	}
}

void ACosmPlanetActor::SetShellResolution(int32 Resolution)
{
	if (FarShell)
	{
		FarShell->FaceResolution = FMath::Clamp(Resolution, 4, 512);
	}
}

void ACosmPlanetActor::InitWithDefinition(UPlanetDefinition* InDef)
{
	COSM_ARCH_SCOPE_CAT(TEXT("InitWithDefinition"), TEXT("Planet"));
	if (InDef && PlanetDefinition == InDef && Sampler)
	{
		return;
	}

	PlanetDefinition = InDef;
	if (!PlanetDefinition)
	{
		return;
	}

	const FString PlanetName = PlanetDefinition->DisplayName.ToString();
	const int32 GeographySeed = PlanetDefinition->Shape
		? static_cast<int32>(PlanetDefinition->Shape->BaseSeed)
		: static_cast<int32>(FCrc::StrCrc32(*PlanetName) & 0x7fffffff);
	UE_LOG(LogTemp, Display,
		TEXT("CosmPlanet: %s ocean=%d frac=%.2f seed=%d biomes=%d layers=%d"),
		*PlanetName, PlanetDefinition->bHasOcean ? 1 : 0,
		PlanetDefinition->OceanFraction, GeographySeed,
		PlanetDefinition->Biomes.Num(),
		PlanetDefinition->Shape ? PlanetDefinition->Shape->Layers.Num() : 0);

	UCosmPlanetGeography* PlanetGeography = NewObject<UCosmPlanetGeography>(this);
	PlanetGeography->InitializeForPlanet(*PlanetDefinition);
	Geography = PlanetGeography;
	// Bake the coarse climate/hydrology/vegetation field once on the game thread
	// so PQS parallel chunk builders only ever sample an immutable field.
	PlanetGeography->EnsureEcologyField();
	BuildWeather();

	// Radius-scaled SurfaceProfile + detail stack. Shared with the separate
	// EVA surface world so its tile samples exactly the same planet height.
	Sampler = CreateNoiseTerrainSamplerForPlanet(
		this, PlanetDefinition, PlanetGeography);

	if (Terrain)
	{
		Terrain->InitPlanet(this);
	}
	if (FarShell)
	{
		// Confirmed pipeline: coarse hex cells for the whole planet -> landform
		// subdivision -> orbit exterior from the finished terrain.
		SurfaceMap = NewObject<UCosmGlobalSurfaceMap>(this);
		// Colony districts and the visual map share one frequency so cell IDs
		// stay aligned across map, HUD and gameplay.
		const int32 HexFrequency = PlanetDefinition->ColonyTileSpanM > 0.0
			? UCosmHexGrid::ComputeFrequency(
				PlanetDefinition->RadiusMeters, PlanetDefinition->ColonyTileSpanM)
			: (FarShell->FaceResolution >= 256 ? 64 : 16);
		// Asset-backed pipeline: load the pre-baked, aligned ground/orbit planet
		// asset when available; generate+save only on first run or with
		// -CosmRebakePlanets.
		bool bMapReady = SurfaceMap->BuildHexCached(this, HexFrequency);
		if (!bMapReady)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("CosmPlanet: hex map failed for %s; falling back to cube map"),
				*PlanetName);
			bMapReady = SurfaceMap->Build(this, FarShell->FaceResolution);
		}
		if (!bMapReady)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("CosmPlanet: complete surface map failed for %s; shell uses sampler fallback"),
				*PlanetName);
		}

		// Reuse the adaptive shoreline mesh when the colony grid is dense enough.
		// Keep the cube path for coarse grids and comparison captures.
		const int32 ShellMode = CVarSurfaceShellMode.GetValueOnGameThread();
		const bool bDetailedHex = SurfaceMap->HasHexMesh() && SurfaceMap->GetHexFrequency() >= 64;
		UCosmGlobalSurfaceMap* ShellMap = SurfaceMap;
		if (bMapReady && FarShell->FaceResolution >= 256 && (ShellMode < 2 || !bDetailedHex))
		{
			SmoothSurfaceMap = NewObject<UCosmGlobalSurfaceMap>(this);
			if (SmoothSurfaceMap->Build(this, FarShell->FaceResolution))
			{
				ShellMap = SmoothSurfaceMap;
			}
			else
			{
				SmoothSurfaceMap = nullptr;
			}
		}
		// At 110 km a 30 km inset visibly shrinks every landmark. Keep the
		// deeper backdrop only for coarse meshes lacking detailed relief.
		if (ShellMode > 0 && FarShell->FaceResolution >= 256 && (ShellMap == SmoothSurfaceMap.Get() || bDetailedHex))
		{
			FarShell->ShellInsetMeters = FMath::Min(FarShell->ShellInsetMeters, 1500.0);
		}
		FarShell->BuildShell(this, ShellMap);
	}

	BuildOceanSphere();
	UpdateVisualState();
}

void ACosmPlanetActor::BuildOceanSphere()
{
	if (!OceanSphere || !PlanetDefinition || !PlanetDefinition->bHasOcean
		|| !PlanetDefinition->SurfaceProfile.bUseOceanSphere || CosmPlanetVisual::UsesPqsWater(*PlanetDefinition))
	{
		return;
	}

	// Smooth enough that the sea silhouette does not read as a polygon at the
	// 60 km PQS handoff; built once and hidden again when the local tile owns
	// the near surface.
	const int32 LonSteps = 256;
	const int32 LatSteps = 128;
	const double RadiusCm =
		(PlanetDefinition->RadiusMeters + PlanetDefinition->SeaLevelMeters + 1.0) * 100.0;
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Colors;
	Vertices.Reserve((LatSteps + 1) * (LonSteps + 1));
	Normals.Reserve((LatSteps + 1) * (LonSteps + 1));
	UVs.Reserve((LatSteps + 1) * (LonSteps + 1));
	Colors.Reserve((LatSteps + 1) * (LonSteps + 1));
	Triangles.Reserve(LatSteps * LonSteps * 6);

	for (int32 Lat = 0; Lat <= LatSteps; ++Lat)
	{
		const double Theta = UE_DOUBLE_PI * Lat / LatSteps;
		const double SinT = FMath::Sin(Theta);
		const double CosT = FMath::Cos(Theta);
		for (int32 Lon = 0; Lon <= LonSteps; ++Lon)
		{
			const double Phi = 2.0 * UE_DOUBLE_PI * Lon / LonSteps;
			const FVector Dir(
				SinT * FMath::Cos(Phi),
				SinT * FMath::Sin(Phi),
				CosT);
			Vertices.Add(Dir * RadiusCm);
			Normals.Add(Dir);
			UVs.Add(FVector2D(
				static_cast<double>(Lon) / LonSteps,
				static_cast<double>(Lat) / LatSteps));
			// Sample the actual seabed so shelves/deep basins differ, and the
			// polar ice blend still comes from the climate function. Clamp to
			// water so land never leaks onto the ocean sphere.
			const double RawHeightM = Sampler
				? Sampler->GetHeightMeters(Dir)
				: PlanetDefinition->SeaLevelMeters - 1.0;
			const double DepthAltitudeM = FMath::Min(
				RawHeightM - PlanetDefinition->SeaLevelMeters, -1.0);
			const CosmPlanetVisual::FCosmSurfaceColor Ocean =
				CosmPlanetVisual::ResolveSurfaceColor(
					*PlanetDefinition, Dir, DepthAltitudeM, 0.0, Geography);
			FLinearColor Color = Ocean.Color;
			Color.A = 1.0f;
			Colors.Add(Color);
		}
	}

	for (int32 Lat = 0; Lat < LatSteps; ++Lat)
	{
		for (int32 Lon = 0; Lon < LonSteps; ++Lon)
		{
			const int32 A = Lat * (LonSteps + 1) + Lon;
			const int32 B = A + 1;
			const int32 C = A + LonSteps + 1;
			const int32 D = C + 1;
			Triangles.Add(A); Triangles.Add(C); Triangles.Add(B);
			Triangles.Add(B); Triangles.Add(C); Triangles.Add(D);
		}
	}
	// Ensure the single-sided PBR ocean is outward-wound on every latitude
	// (Unreal front faces are clockwise, so the cross product faces inward).
	for (int32 T = 0; T + 2 < Triangles.Num(); T += 3)
	{
		const int32 A = Triangles[T];
		const int32 B = Triangles[T + 1];
		const int32 C = Triangles[T + 2];
		const FVector Normal = FVector::CrossProduct(Vertices[B] - Vertices[A], Vertices[C] - Vertices[A]);
		if (FVector::DotProduct(Normal, Vertices[A]) > 0.0)
		{
			Swap(Triangles[T + 1], Triangles[T + 2]);
		}
	}

	bool bWeights = false;
	// Outward winding only: from above the ocean is the outer face; backfaces
	// are hidden below the sea floor and must not veil the sky from inside.
	UMaterialInterface* OceanMaterial = CosmPlanetVisual::ResolveOceanMaterial(PlanetDefinition, &bWeights);
	if (bWeights) { Colors.Init(FLinearColor(0, 0, 0, 1), Vertices.Num()); }
	OceanSphere->ClearAllMeshSections();
	OceanSphere->CreateMeshSection_LinearColor(
		0, Vertices, Triangles, Normals, UVs, Colors,
		TArray<FProcMeshTangent>(), false);
	if (OceanMaterial) { OceanSphere->SetMaterial(0, OceanMaterial); }
	OceanSphere->SetVisibility(false, true);
	UE_LOG(LogTemp, Verbose,
		TEXT("CosmOceanSphere: %s radius=%.1f km verts=%d color0=(%.3f,%.3f,%.3f) colorMid=(%.3f,%.3f,%.3f)"),
		*PlanetDefinition->DisplayName.ToString(), RadiusCm / 100000.0,
		Vertices.Num(), Colors[0].R, Colors[0].G, Colors[0].B,
		Colors[Colors.Num() / 2].R, Colors[Colors.Num() / 2].G,
		Colors[Colors.Num() / 2].B);
}

void ACosmPlanetActor::SetFarShellOnly(bool bInFarShellOnly)
{
	COSM_ARCH_SCOPE_CAT(TEXT("SetFarShellOnly"), TEXT("Planet"));
	if (bFarShellOnly == bInFarShellOnly)
	{
		return;
	}
	bFarShellOnly = bInFarShellOnly;
	UpdateVisualState();
}

double ACosmPlanetActor::GetRadiusMeters() const
{
	return PlanetDefinition ? PlanetDefinition->RadiusMeters : 2000000.0;
}

double ACosmPlanetActor::GetHeightAtDirMeters(const FVector& LocalUnitDir) const
{
	return Sampler ? Sampler->GetHeightMeters(LocalUnitDir) : 0.0;
}

bool ACosmPlanetActor::SampleSurface(FCosmBodyHandle Body, double UniverseTimeSec,
	const FVector& BodyRelativeM, FCosmSurfaceSample& OutSample) const
{
	if (!PlanetDefinition || !Sampler || !FMath::IsFinite(UniverseTimeSec)
		|| BodyRelativeM.ContainsNaN() || BodyRelativeM.SizeSquared() < 1.0) { return false; }
	const FQuat Frame = RotationAt(*PlanetDefinition, UniverseTimeSec);
	const FVector Fixed = Frame.UnrotateVector(BodyRelativeM.GetSafeNormal());
	const double Height = GetHeightAtDirMeters(Fixed);
	if (!FMath::IsFinite(Height)) { return false; }
	OutSample = {};
	OutSample.Body = Body;
	OutSample.UniverseTimeSec = UniverseTimeSec;
	OutSample.BodyRelativeM = BodyRelativeM;
	OutSample.BodyToInertial = Frame;
	OutSample.BodyFixedDir = Fixed;
	OutSample.DatumRadiusM = GetRadiusMeters();
	OutSample.TerrainHeightM = Height;
	OutSample.SeaLevelM = PlanetDefinition->SeaLevelMeters;
	OutSample.bHasOcean = PlanetDefinition->bHasOcean;
	if (IsRotationEnabled())
	{
		OutSample.AngularVelocityRad = FCosmBodyFrame::AngularVelocityRadPerSec(
			PlanetDefinition->RotationPeriodSec, PlanetDefinition->AxialTiltDeg);
	}
	return true;
}

bool ACosmPlanetActor::SampleFixedSurface(FCosmBodyHandle Body, double EpochSec,
	const FVector& BodyFixedM, FCosmSurfaceSample& Out) const
{
	if (!PlanetDefinition || !FMath::IsFinite(EpochSec)) { return false; }
	return SampleSurface(Body, EpochSec, RotationAt(*PlanetDefinition, EpochSec).RotateVector(BodyFixedM), Out);
}

FVector ACosmPlanetActor::NaturalNormal(const FCosmSurfaceSample& Sample, double SpacingM) const
{
	const FVector Up = Sample.BodyFixedDir;
	if (!Up.IsNormalized() || !FMath::IsFinite(SpacingM) || SpacingM <= 0.0
		|| (Sample.bHasOcean && Sample.TerrainHeightM <= Sample.SeaLevelM)) { return Sample.GetRadialUp(); }
	FVector X, Y;
	Up.FindBestAxisVectors(X, Y);
	auto Point = [&](const FVector& Axis)
	{
		const FVector Dir = (Up + Axis * (SpacingM / Sample.DatumRadiusM)).GetSafeNormal();
		const double Height = GetHeightAtDirMeters(Dir);
		return Dir * (Sample.DatumRadiusM + (Sample.bHasOcean ? FMath::Max(Height, Sample.SeaLevelM) : Height));
	};
	FVector N = FVector::CrossProduct(Point(X) - Point(-X), Point(Y) - Point(-Y)).GetSafeNormal();
	if (N.IsNearlyZero()) { return Sample.GetRadialUp(); }
	return Sample.BodyToInertial.RotateVector((N | Up) < 0.0 ? -N : N);
}

void ACosmPlanetActor::SetUniversePosMeters(const FVector& InUniM, bool bSyncCollision)
{
	UniversePosM = InUniM;
	if (bMapPreviewActive)
	{
		// The map pawn owns the actor transform while the shell is shown at
		// map scale; the real universe position is still kept authoritative.
		return;
	}

	if (UWorld* World = GetWorld())
	{
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			const FVector NewWorld = Origin->ToWorldCm(UniversePosM);
			if (!GetActorLocation().Equals(NewWorld, 1.0e-3))
			{
				SetActorLocation(NewWorld);
			}
		}
	}

	UpdateVisualState();
	if (bSyncCollision && Terrain)
	{
		Terrain->SyncCollisionTransforms();
	}
}

void ACosmPlanetActor::SetMapPreview(bool bEnabled, const FVector& InLocationCm, double InScale)
{
	if (!bEnabled)
	{
		if (!bMapPreviewActive)
		{
			return;
		}
		bMapPreviewActive = false;
		SetActorScale3D(FVector(1.0));
		if (UWorld* World = GetWorld())
		{
			if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
			{
				SetActorLocation(Origin->ToWorldCm(UniversePosM), false, nullptr, ETeleportType::TeleportPhysics);
			}
		}
		bFarShellOnly = bMapPreviewWasFarShellOnly;
		UpdateVisualState();
		if (Terrain)
		{
			Terrain->SyncCollisionTransforms();
		}
		return;
	}

	if (!(InScale > 0.0) || !FMath::IsFinite(InScale))
	{
		return;
	}
	const bool bFirstPreview = !bMapPreviewActive;
	if (bFirstPreview)
	{
		bMapPreviewActive = true;
		PlantPatch->SetVisibility(false, true);
		bMapPreviewWasFarShellOnly = bFarShellOnly;
		bFarShellOnly = true;
		SetActorHiddenInGame(false);
		if (SceneRoot)
		{
			SceneRoot->SetVisibility(true, true);
			PlantPatch->SetVisibility(false, true);
		}
		if (Terrain)
		{
			Terrain->SetSuppressed(true);
		}
		UpdateVisualState();
	}
	// The map shell is the real whole-planet mesh; scale it so the visible
	// radius matches the map's body-sphere radius (true scale up close, the
	// same minimum screen size at system zoom).
	SetActorScale3D(FVector(InScale));
	const FRotator Rotation = SceneRoot ? SceneRoot->GetRelativeRotation() : GetActorRotation();
	SetActorLocationAndRotation(InLocationCm, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
	if (FarShell)
	{
		FarShell->SetVisibility(true, true);
	}
	if (OceanSphere)
	{
		OceanSphere->SetVisibility(false, true);
	}
	if (Terrain && !Terrain->IsSuppressed())
	{
		Terrain->SetSuppressed(true);
	}
}

void ACosmPlanetActor::SetUniverseRotation(const FQuat& Rotation, bool bSyncCollision)
{
	// MoveComponent compares rotators at 1e-4 degrees. At 2000 km radius
	// this can hold the surface still for 3.5 m, then jump an entire frame.
	// The planet root is unparented. Publish even sub-tolerance rotations to
	// the world transform and all its children before anyone samples the frame.
	const FRotator Target = Rotation.GetNormalized().Rotator();
	if (!SceneRoot->GetRelativeRotation().Equals(Target, 1.e-10))
	{
		SceneRoot->SetRelativeRotationExact(Target, false, nullptr, ETeleportType::TeleportPhysics);
		SceneRoot->UpdateComponentToWorld(EUpdateTransformFlags::None, ETeleportType::TeleportPhysics);
		// Visual chunks follow the teleported root, but terrain collision twins
		// are detached and receive kinematic targets so contacts see the surface
		// velocity instead of a stationary wall.
		if (bSyncCollision && Terrain)
		{
			Terrain->SyncCollisionTransforms();
		}
	}
}

void ACosmPlanetActor::SetVisualRotationFrozen(bool bFrozen, const FQuat& InFrozenRotation)
{
	bVisualRotationFrozen = bFrozen;
	FrozenVisualRotation = bFrozen ? InFrozenRotation.GetNormalized() : FQuat::Identity;
	if (bFrozen)
	{
		SetUniverseRotation(FrozenVisualRotation);
	}
}

FQuat ACosmPlanetActor::GetUniverseRotation() const
{
	return GetActorRotation().Quaternion();
}

void ACosmPlanetActor::UpdateVisualState()
{
	const double RadiusM = GetRadiusMeters();

	double DistanceM = TNumericLimits<double>::Max();
	FVector FocusUniM = FVector::ZeroVector;
	bool bFocusResolved = false;
	if (UWorld* World = GetWorld())
	{
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			// Resolve the focus at the current epoch when an authoritative provider
			// exists: actor transforms can lag by a physics step, and handoff
			// decisions made from them can toggle shell/PQS late at speed.
			const UCosmTimeSubsystem* Clock = World->GetSubsystem<UCosmTimeSubsystem>();
			const double EpochSec = Clock ? Clock->GetUniverseTime() : -1.0;
			if (Origin->GetFocusActor() && Origin->ResolveFocusUniverseAt(EpochSec, FocusUniM))
			{
				DistanceM = FVector::Dist(FocusUniM, GetUniversePosMeters());
				bFocusResolved = true;
			}
		}
	}

	const double NearTerrainMaxAltitudeM = FMath::Max(RadiusM * 5.0, 250000.0);
	const FCosmLayerTransitionSettings& Trans =
		PlanetDefinition ? PlanetDefinition->LayerTransitions
			: FCosmLayerTransitionSettings();
	const double PqsPreheatStartM = Trans.GetPqsPreheatAltitudeM();
	// The distance above is measured in world space, and a freshly created world
	// (headless tests, a level that has not rebased yet) can put the focus actor
	// next to the planet actor while the body is millions of metres across. That
	// is not an altitude: the focus is simply not placed yet. Treat it as
	// unknown instead of reporting a negative altitude and letting the PQS
	// decisions believe the ship is underground.
	const bool bFocusPlaced = DistanceM <= TNumericLimits<double>::Max() * 0.5
		&& DistanceM > RadiusM * 0.5;
	const double AltitudeM = bFocusPlaced ? DistanceM - RadiusM : 0.0;
	const bool bWasPqsStreaming = Terrain && !Terrain->IsSuppressed();
	const bool bAbovePqsRange = bFocusPlaced && Trans.IsAbovePqsRange(AltitudeM, bWasPqsStreaming);
	const bool bPqsAllowed = bFocusPlaced && Terrain && PlanetDefinition && !bFarShellOnly && !bNearTerrainSuppressed
		&& bArbiterDetailAllowed && !bAbovePqsRange
		&& AltitudeM < NearTerrainMaxAltitudeM;
	const bool bHasPqsCoverage = bPqsAllowed && Terrain->HasCompleteVisibleCoverage();
	const bool bWasPqsOnly = bPqsOnly;

	// Coverage can drop for a single streaming frame. Keep the previous
	// shell/PQS handoff for a short grace window instead of toggling the whole
	// planet between two differently lit surfaces.
	double CoverageDeltaSec = 0.0;
	if (UWorld* VisualWorld = GetWorld())
	{
		const double NowSec = VisualWorld->GetTimeSeconds();
		if (LastVisualStateTime >= 0.0)
		{
			CoverageDeltaSec = FMath::Clamp(NowSec - LastVisualStateTime, 0.0, 0.25);
		}
		LastVisualStateTime = NowSec;
	}
	if (bHasPqsCoverage)
	{
		PqsCoverageStableSec += CoverageDeltaSec;
		PqsCoverageLossSec = 0.0;
	}
	else
	{
		PqsCoverageStableSec = 0.0;
		PqsCoverageLossSec += CoverageDeltaSec;
	}
	const bool bCoverageForHandoff = bHasPqsCoverage
		? (PqsCoverageStableSec >= 0.35 || bWasPqsOnly)
		: (bWasPqsOnly && PqsCoverageLossSec < 0.50);
	bPqsOnly = Trans.ShouldUsePqsOnly(
		AltitudeM, bCoverageForHandoff, bWasPqsOnly);
	// The inset shell fills gaps while near terrain streams in and remains
	// behind the PQS during the overlap. Cache size does not measure coverage.
	const bool bNoShell = FParse::Param(
		FCommandLine::Get(), TEXT("CosmNoShell"));
	const bool bShowShell = !bNoShell && !bNearTerrainSuppressed && !bPqsOnly;

	if (FarShell && FarShell->IsVisible() != bShowShell)
	{
		FarShell->SetVisibility(bShowShell, true);
	}
	if (OceanSphere && PlanetDefinition)
	{
		// The shell already includes water. Wait until PQS covers its visible
		// land before drawing an ocean sphere above the inset shell.
		const bool bShowOcean = !CosmPlanetVisual::UsesPqsWater(*PlanetDefinition) && PlanetDefinition->SurfaceProfile.bUseOceanSphere
			&& PlanetDefinition->bHasOcean && bPqsAllowed && (bHasPqsCoverage || bNoShell)
			&& !FParse::Param(FCommandLine::Get(), TEXT("CosmNoOcean"));
		if (OceanSphere->IsVisible() != bShowOcean)
		{
			OceanSphere->SetVisibility(bShowOcean, true);
		}
	}
	if (Terrain)
	{
		Terrain->SetSuppressed(!bPqsAllowed);
	}

	if (UWorld* World = GetWorld())
	{
		const double Now = World->GetTimeSeconds();
		if (Now - LastVisualLogTime > 5.0 || bPqsOnly != bWasPqsOnly || bPqsAllowed != bWasPqsStreaming)
		{
			LastVisualLogTime = Now;
			// An unplaced focus has no meaningful distance or altitude; say so
			// rather than printing a negative altitude that looks like a bug.
			const FString DistText = bFocusPlaced
				? FString::Printf(TEXT("%.0f"), DistanceM) : FString(TEXT("--"));
			const FString AltText = bFocusPlaced
				? FString::Printf(TEXT("%.0f"), AltitudeM) : FString(TEXT("--"));
			// Physics ground radius under the focus (what contact uses) next to the
			// focus radius (what the camera follows). A gap between them that moves is
			// the visual surface disagreeing with the collision surface.
			const double FocusRadiusM = bFocusPlaced ? DistanceM : 0.0;
			double SampleRadiusM = 0.0;
			if (bFocusPlaced && PlanetDefinition && GetSampler() && bFocusResolved)
			{
				// GetHeightMeters expects a body-fixed direction. Feeding it the
				// un-rotated world direction sampled a different longitude, which
				// is why the reported gap moved with the body spin instead of
				// with the ground under the craft.
				const FVector Dir = GetActorQuat().UnrotateVector(
					(FocusUniM - GetUniversePosMeters()).GetSafeNormal());
				if (!Dir.IsNearlyZero())
				{
					SampleRadiusM = PlanetDefinition->RadiusMeters + GetSampler()->GetHeightMeters(Dir);
				}
			}
			UE_LOG(LogTemp, Warning,
				TEXT("CosmVis %s dist=%s alt=%s shellOnly=%d pqs=%d chunks=%d vis=%d desired=%d building=%d updates=%d sampleR=%.1f focusR=%.1f shell=%d suppressed=%d nearSuppressed=%d arbiter=%d above=%d pqsStart=%.0f coverage=%d holes=%d"),
				PlanetDefinition ? *PlanetDefinition->DisplayName.ToString() : TEXT("?"),
				*DistText, *AltText, bFarShellOnly ? 1 : 0,
				bPqsAllowed ? 1 : 0,
				Terrain ? Terrain->GetBuiltChunkCount() : -1,
				Terrain ? Terrain->GetVisibleChunkCount() : -1,
				Terrain ? Terrain->GetDisplayLeafCount() : -1,
				Terrain ? Terrain->GetPendingBuildCount() : -1,
				Terrain ? Terrain->GetMeshUpdatesThisFrame() : -1,
				SampleRadiusM, FocusRadiusM,
				FarShell ? (FarShell->IsVisible() ? 1 : 0) : -1,
				Terrain ? (Terrain->IsSuppressed() ? 1 : 0) : -1,
				bNearTerrainSuppressed ? 1 : 0,
				bArbiterDetailAllowed ? 1 : 0,
				bAbovePqsRange ? 1 : 0,
				PqsPreheatStartM, bHasPqsCoverage ? 1 : 0,
				Terrain ? Terrain->GetVisibleHoleLeafCount() : -1);
		}
	}
}

void ACosmPlanetActor::SetNearTerrainSuppressed(bool bInSuppressed)
{
	if (bNearTerrainSuppressed == bInSuppressed)
	{
		return;
	}
	bNearTerrainSuppressed = bInSuppressed;
	UpdateVisualState();
}

void ACosmPlanetActor::SetArbiterDetailAllowed(bool bAllowed)
{
	if (bArbiterDetailAllowed == bAllowed)
	{
		return;
	}
	bArbiterDetailAllowed = bAllowed;
	UpdateVisualState();
}
