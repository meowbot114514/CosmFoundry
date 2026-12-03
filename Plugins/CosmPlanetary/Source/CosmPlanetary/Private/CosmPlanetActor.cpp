#include "CosmPlanetActor.h"

#include "CosmArchTrace.h"

#include "CosmTerrainLODComponent.h"
#include "CosmGlobalSurfaceMap.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetShellComponent.h"
#include "CosmPlanetVisual.h"
#include "CosmOriginSubsystem.h"
#include "Components/SceneComponent.h"
#include "ProceduralMeshComponent.h"
#include "Misc/Crc.h"

ACosmPlanetActor::ACosmPlanetActor()
{
	PrimaryActorTick.bCanEverTick = false;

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
	PlanetGeography->Initialize(
		GeographySeed,
		PlanetDefinition->TectonicPlateCount,
		PlanetDefinition->ContinentalPlateFraction,
		PlanetDefinition->RadiusMeters,
		PlanetDefinition->SeaLevelMeters,
		PlanetDefinition->BaseTemperatureC,
		PlanetDefinition->bHasOcean,
		PlanetDefinition->OceanFraction);
	Geography = PlanetGeography;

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
		const int32 HexFrequency = FarShell->FaceResolution >= 256 ? 64 : 16;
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

		// Hex cells are great for map data but only 64x64 on the home world,
		// which reads as flat polygons from a 400 km orbit. Build a second,
		// smooth cube-sphere map for the exterior shell at close orbit range.
		// The hex map remains authoritative for cell names and gameplay.
		UCosmGlobalSurfaceMap* ShellMap = SurfaceMap;
		if (bMapReady && FarShell->FaceResolution >= 256)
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
		FarShell->BuildShell(this, ShellMap);
	}

	BuildOceanSphere();
	UpdateVisualState();
}

void ACosmPlanetActor::BuildOceanSphere()
{
	if (!OceanSphere || !PlanetDefinition || !PlanetDefinition->bHasOcean
		|| !PlanetDefinition->SurfaceProfile.bUseOceanSphere)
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

	OceanSphere->ClearAllMeshSections();
	OceanSphere->CreateMeshSection_LinearColor(
		0, Vertices, Triangles, Normals, UVs, Colors,
		TArray<FProcMeshTangent>(), false);
	if (UMaterialInterface* Material =
		CosmPlanetVisual::ResolveSurfaceMaterial(PlanetDefinition))
	{
		OceanSphere->SetMaterial(0, Material);
	}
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
	if (!PlanetDefinition || BodyRelativeM.SizeSquared() < 1.0)
	{
		return false;
	}
	OutSample.Body = Body;
	OutSample.UniverseTimeSec = UniverseTimeSec;
	OutSample.BodyRelativeM = BodyRelativeM;
	OutSample.DatumRadiusM = GetRadiusMeters();
	OutSample.TerrainHeightM = GetHeightAtDirMeters(OutSample.GetRadialUp());
	OutSample.SeaLevelM = PlanetDefinition->SeaLevelMeters;
	OutSample.bHasOcean = PlanetDefinition->bHasOcean;
	return true;
}

void ACosmPlanetActor::SetUniversePosMeters(const FVector& InUniM)
{
	UniversePosM = InUniM;

	if (UWorld* World = GetWorld())
	{
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			SetActorLocation(Origin->ToWorldCm(UniversePosM));
		}
	}

	UpdateVisualState();
}

void ACosmPlanetActor::UpdateVisualState()
{
	const double RadiusM = GetRadiusMeters();

	double DistanceM = TNumericLimits<double>::Max();
	if (UWorld* World = GetWorld())
	{
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			if (const AActor* Focus = Origin->GetFocusActor())
			{
				// Both transforms share the current world origin, so their
				// difference is stable against the one-frame frame-drag lag.
				// ToUniverseM(FocusWorld) would add the SOI body's orbital
				// motion for this frame and can flip the shell/PQS visibility
				// threshold while the focus is stationary.
				DistanceM = FVector::Dist(
					Focus->GetActorLocation(), GetActorLocation()) / 100.0;
			}
		}
	}

	// Three layers, KSP-style:
	//   far   : baked/scaled whole-planet shell (always available, cheap)
	//   middle: 6-face cube-sphere PQS quadtree around the focus
	//   near  : ACosmLocalMapActor high-detail tile (hydrology/gameplay)
	// The shell stays visible until the PQS has enough chunks to cover the
	// horizon, avoiding a hole during the first frames of quadtree streaming.
	// PQS owns the visible surface all the way from deep orbit to the ground;
	// the baked shell is only a fallback until the quadtree is ready. This
	// removes the old 160 km shell/PQS pop.
	const double NearTerrainMaxAltitudeM = FMath::Max(RadiusM * 5.0, 250000.0);
	const double ShellOnlyAltitudeM = NearTerrainMaxAltitudeM;
	const FCosmLayerTransitionSettings& Trans =
		PlanetDefinition ? PlanetDefinition->LayerTransitions
			: FCosmLayerTransitionSettings();
	const double ShellPqsStartM = FMath::Max(Trans.ShellPqsFadeStartM, 1.0);
	const double ShellPqsEndM = FMath::Clamp(
		Trans.ShellPqsFadeEndM, 1.0, ShellPqsStartM);
	const double ShellPqsBufferM = FMath::Max(Trans.ShellPqsBufferM, 0.0);
	// Prewarm above the fade window and keep the shell as a depth backdrop
	// below it. This gives the quadtree a 10 km head start and a 10 km tail
	// instead of switching on a single altitude.
	const double PqsPreheatStartM = ShellPqsStartM + ShellPqsBufferM;
	const double ShellBackdropEndM = FMath::Max(
		ShellPqsEndM - ShellPqsBufferM, 1.0);
	const double AltitudeM = DistanceM - RadiusM;
	const bool bAbovePqsRange = AltitudeM > PqsPreheatStartM;
	const int32 VisibleChunks = Terrain ? Terrain->GetVisibleChunkCount() : 0;
	const int32 BuiltChunks = Terrain ? Terrain->GetBuiltChunkCount() : 0;
	const bool bPQSAllowed = !bFarShellOnly && !bNearTerrainSuppressed
		&& bArbiterDetailAllowed && !bAbovePqsRange
		&& AltitudeM < NearTerrainMaxAltitudeM;
	if (!bPQSAllowed)
	{
		bPQSReadyLatched = false;
	}
	else if (!bPQSReadyLatched && (BuiltChunks >= 16 || VisibleChunks >= 4))
	{
		bPQSReadyLatched = true;
	}
	const bool bPQSReady = bPQSAllowed && bPQSReadyLatched;
	const bool bSuppressTerrain = bFarShellOnly || bNearTerrainSuppressed
		|| !bArbiterDetailAllowed || bAbovePqsRange
		|| AltitudeM >= NearTerrainMaxAltitudeM;
	// The shell is the high layer. It remains through the start/end fade
	// window and until PQS is dense enough to cover the view; below the end
	// altitude it is hidden as soon as the near terrain is ready.
	//
	// A fixed 2000-chunk threshold only works for the 2000 km home world. On
	// Vesper (350 km) an 80 km orbit only needs a few hundred chunks, so the
	// shell never hid and its hex cells were visible as a giant low-res sphere.
	const int32 TerrainGridRes = Terrain ? FMath::Max(Terrain->GridRes, 4) : 16;
	const double CoverageScale = FMath::Square(
		FMath::Max(RadiusM, 1.0) / 2000000.0)
		* FMath::Square(16.0 / static_cast<double>(TerrainGridRes));
	const int32 CoverageChunkThreshold = FMath::Clamp(
		FMath::RoundToInt(2000.0 * CoverageScale), 32, 2000);
	// Below 30 km the shell is not a useful backdrop: it is inset 30 km and
	// its low-resolution surface shows through the PQS frontier as large
	// mismatched patches. It also used to hide only after ~500 chunks, which
	// happened around 8 km and produced a visible pop during final descent.
	// Once the local PQS has a basic ring, the shell can go away much earlier.
	const int32 LowAltitudeCoverageChunks = 64;
	const int32 EffectiveCoverageChunks = AltitudeM < 30000.0
		? FMath::Min(CoverageChunkThreshold, LowAltitudeCoverageChunks)
		: CoverageChunkThreshold;
	const bool bNoShell = FParse::Param(
		FCommandLine::Get(), TEXT("CosmNoShell"));
	bool bShowShell = !bNoShell && (bFarShellOnly || !bArbiterDetailAllowed
		|| bAbovePqsRange || AltitudeM > ShellBackdropEndM
		|| (bPQSAllowed && (!bPQSReady || BuiltChunks < EffectiveCoverageChunks)));
	if (bNearTerrainSuppressed)
	{
		// The local high-detail tile owns the view; the controller hides the
		// shell itself when it spawns/destroys the patch.
		bShowShell = false;
	}

	if (FarShell)
	{
		FarShell->SetVisibility(bShowShell, true);
	}
	if (OceanSphere && PlanetDefinition)
	{
		// The smooth ocean belongs to the mid PQS layer; the far shell already
		// bakes a flattened sea and the near tile owns its own water plane.
		const bool bShowOcean = PlanetDefinition->SurfaceProfile.bUseOceanSphere
			&& PlanetDefinition->bHasOcean && bPQSAllowed
			&& !bNearTerrainSuppressed && !bFarShellOnly
			&& !FParse::Param(FCommandLine::Get(), TEXT("CosmNoOcean"));
		OceanSphere->SetVisibility(bShowOcean, true);
	}
	if (Terrain)
	{
		Terrain->SetSuppressed(bSuppressTerrain);
	}

	if (UWorld* World = GetWorld())
	{
		const double Now = World->GetTimeSeconds();
		if (Now - LastVisualLogTime > 5.0)
		{
			LastVisualLogTime = Now;
			UE_LOG(LogTemp, Warning,
				TEXT("CosmVis %s dist=%.0f alt=%.0f shellOnly=%d pqs=%d chunks=%d vis=%d shell=%d suppressed=%d nearSuppressed=%d arbiter=%d above=%d pqsStart=%.0f"),
				PlanetDefinition ? *PlanetDefinition->DisplayName.ToString() : TEXT("?"),
				DistanceM, AltitudeM, bFarShellOnly ? 1 : 0,
				bPQSAllowed ? 1 : 0,
				Terrain ? Terrain->GetBuiltChunkCount() : -1,
				Terrain ? Terrain->GetVisibleChunkCount() : -1,
				FarShell ? (FarShell->IsVisible() ? 1 : 0) : -1,
				Terrain ? (Terrain->IsSuppressed() ? 1 : 0) : -1,
				bNearTerrainSuppressed ? 1 : 0,
				bArbiterDetailAllowed ? 1 : 0,
				bAbovePqsRange ? 1 : 0,
				PqsPreheatStartM);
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
