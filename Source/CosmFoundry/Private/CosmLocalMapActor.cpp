#include "CosmLocalMapActor.h"

#include "CosmArchTrace.h"

#include "Async/ParallelFor.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "Templates/TypeHash.h"

#include "CosmNoise.h"
#include "CosmPlanetGeography.h"
#include "CosmTerrainSampler.h"
#include "CosmPlanetVisual.h"
#include "CosmSurfaceCharacter.h"
#include "CosmTerrainQuad.h"

namespace
{
	constexpr int32 MaxChunkTiles = 128;

	int64 PackChunkKey(const FIntPoint& Coord)
	{
		return (static_cast<int64>(static_cast<uint32>(Coord.X)) << 32)
			| static_cast<int64>(static_cast<uint32>(Coord.Y));
	}

	ECosmLocalBiomeKind ClassifyBiome(const FString& Name, double TempC, double Moisture)
	{
		const FString Lower = Name.ToLower();
		auto Has = [&Lower](const TCHAR* Token)
		{
			return Lower.Contains(Token);
		};

		if (Has(TEXT("ice")) || Has(TEXT("glacier")) || Has(TEXT("snow")) || Has(TEXT("frozen")))
		{
			return ECosmLocalBiomeKind::Ice;
		}
		if (Has(TEXT("volcan")) || Has(TEXT("ember")) || Has(TEXT("scorch")) ||
			Has(TEXT("ash")) || Has(TEXT("rift")))
		{
			return ECosmLocalBiomeKind::Volcanic;
		}
		if (Has(TEXT("regolith")) || Has(TEXT("highland")) || Has(TEXT("barren")) || Has(TEXT("rock")))
		{
			return ECosmLocalBiomeKind::Barren;
		}
		if (Has(TEXT("desert")) || Has(TEXT("dune")) || Has(TEXT("sand")))
		{
			return ECosmLocalBiomeKind::Desert;
		}
		if (Has(TEXT("forest")) || Has(TEXT("jungle")))
		{
			return ECosmLocalBiomeKind::Forest;
		}
		if (Has(TEXT("tundra")))
		{
			return ECosmLocalBiomeKind::Tundra;
		}
		if (Has(TEXT("alpine")) || Has(TEXT("mountain")))
		{
			return ECosmLocalBiomeKind::Alpine;
		}
		if (Has(TEXT("grass")) || Has(TEXT("plain")) || Has(TEXT("meadow")))
		{
			return ECosmLocalBiomeKind::Grassland;
		}

		if (TempC < -8.0)
		{
			return ECosmLocalBiomeKind::Ice;
		}
		if (TempC < 2.0)
		{
			return ECosmLocalBiomeKind::Tundra;
		}
		if (TempC > 55.0)
		{
			return ECosmLocalBiomeKind::Volcanic;
		}
		if (Moisture < 0.28)
		{
			return ECosmLocalBiomeKind::Desert;
		}
		if (Moisture > 0.58)
		{
			return ECosmLocalBiomeKind::Forest;
		}
		return ECosmLocalBiomeKind::Grassland;
	}

	ECosmLocalTerrain SelectTerrainType(
		ECosmLocalBiomeKind Kind,
		double HeightM,
		double Slope,
		double TempC,
		double Moisture,
		double WaterLevel,
		double ElevationAboveSeaM)
	{
		if (HeightM < WaterLevel)
		{
			return ECosmLocalTerrain::Water;
		}
		if (Kind == ECosmLocalBiomeKind::Ice)
		{
			return (Slope > 0.60 || ElevationAboveSeaM > 6000.0)
				? ECosmLocalTerrain::Rock : ECosmLocalTerrain::Snow;
		}
		if (Kind == ECosmLocalBiomeKind::Volcanic)
		{
			return (Slope > 0.55 || ElevationAboveSeaM > 6000.0)
				? ECosmLocalTerrain::Rock
				: ((TempC > 25.0 && HeightM < WaterLevel + 2.0)
					? ECosmLocalTerrain::Sand : ECosmLocalTerrain::Soil);
		}
		if (Kind == ECosmLocalBiomeKind::Barren)
		{
			return (Slope > 0.50 || ElevationAboveSeaM > 7000.0)
				? ECosmLocalTerrain::Rock : ECosmLocalTerrain::Soil;
		}
		if (Kind == ECosmLocalBiomeKind::Alpine)
		{
			if (Slope > 0.42 || ElevationAboveSeaM > 6500.0)
			{
				return ECosmLocalTerrain::Rock;
			}
			return TempC < 0.0 ? ECosmLocalTerrain::Snow : ECosmLocalTerrain::Grass;
		}
		if (TempC < -2.0)
		{
			return ECosmLocalTerrain::Snow;
		}
		if (HeightM < WaterLevel + 1.5)
		{
			return ECosmLocalTerrain::Sand;
		}
		if (Slope > 0.62)
		{
			return ECosmLocalTerrain::Rock;
		}

		switch (Kind)
		{
		case ECosmLocalBiomeKind::Desert:
			return (HeightM < WaterLevel + 2.5 || Moisture < 0.18)
				? ECosmLocalTerrain::Sand : ECosmLocalTerrain::Soil;
		case ECosmLocalBiomeKind::Forest:
			return (Moisture > 0.42) ? ECosmLocalTerrain::Forest : ECosmLocalTerrain::Grass;
		case ECosmLocalBiomeKind::Tundra:
			return (Moisture > 0.30) ? ECosmLocalTerrain::Grass : ECosmLocalTerrain::Soil;
		case ECosmLocalBiomeKind::Grassland:
		default:
			return (Moisture > 0.62)
				? ECosmLocalTerrain::Forest
				: (Moisture > 0.30 ? ECosmLocalTerrain::Grass : ECosmLocalTerrain::Soil);
		}
	}

	FLinearColor ClampColor(const FLinearColor& Color)
	{
		return FLinearColor(
			FMath::Clamp(Color.R, 0.0f, 1.0f),
			FMath::Clamp(Color.G, 0.0f, 1.0f),
			FMath::Clamp(Color.B, 0.0f, 1.0f),
			1.0f);
	}

	/**
	 * Vertical skirt around a terrain mesh. The ring is in centimeters relative
	 * to the chunk/local center. Both winding orders are emitted so the wall is
	 * visible from either side (the material may be one-sided).
	 */
	void AddVerticalSkirt(
		const TArray<FVector>& TopRingCm,
		double DepthCm,
		const FLinearColor& Color,
		TArray<FVector>& Vertices,
		TArray<int32>& Triangles,
		TArray<FVector>& Normals,
		TArray<FVector2D>& UVs,
		TArray<FLinearColor>& Colors)
	{
		const int32 Count = TopRingCm.Num();
		if (Count < 2 || DepthCm <= 0.0)
		{
			return;
		}

		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FVector& A = TopRingCm[Index];
			const FVector& B = TopRingCm[(Index + 1) % Count];
			const FVector BottomA = A - FVector(0.0, 0.0, DepthCm);
			const FVector BottomB = B - FVector(0.0, 0.0, DepthCm);
			const FVector Side = (B - A).GetSafeNormal();
			const FVector Normal = FVector::CrossProduct(Side, FVector(0.0, 0.0, -1.0)).GetSafeNormal();

			const int32 Base = Vertices.Num();
			Vertices.Add(A);
			Vertices.Add(B);
			Vertices.Add(BottomA);
			Vertices.Add(BottomB);

			Normals.Add(Normal);
			Normals.Add(Normal);
			Normals.Add(Normal);
			Normals.Add(Normal);

			UVs.Add(FVector2D(0.0, 0.0));
			UVs.Add(FVector2D(1.0, 0.0));
			UVs.Add(FVector2D(0.0, 1.0));
			UVs.Add(FVector2D(1.0, 1.0));

			Colors.Add(Color);
			Colors.Add(Color);
			Colors.Add(Color);
			Colors.Add(Color);

			Triangles.Add(Base + 0);
			Triangles.Add(Base + 1);
			Triangles.Add(Base + 2);

			Triangles.Add(Base + 1);
			Triangles.Add(Base + 3);
			Triangles.Add(Base + 2);

			Triangles.Add(Base + 0);
			Triangles.Add(Base + 2);
			Triangles.Add(Base + 1);

			Triangles.Add(Base + 1);
			Triangles.Add(Base + 2);
			Triangles.Add(Base + 3);
		}
	}
}

ACosmLocalMapActor::ACosmLocalMapActor()
{
	PrimaryActorTick.bCanEverTick = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	// Distant-Horizons-style LOD rings. Each ring is a flat-shaded square mesh
	// centered on a snapped focus point; finer rings are drawn on top of
	// coarser ones, with increasing downward bias.
	EvaLodRings.Reset();
	{
		FCosmLodRingConfig& Near = EvaLodRings.AddDefaulted_GetRef();
		Near.RadiusM = 1600.0;
		Near.CellM = 20.0;
		Near.SnapM = 160.0;
		Near.BiasM = 4.0;

		FCosmLodRingConfig& Mid = EvaLodRings.AddDefaulted_GetRef();
		Mid.RadiusM = 6400.0;
		Mid.CellM = 80.0;
		Mid.SnapM = 640.0;
		Mid.BiasM = 12.0;

		FCosmLodRingConfig& Far = EvaLodRings.AddDefaulted_GetRef();
		Far.RadiusM = 25600.0;
		Far.CellM = 160.0;
		Far.SnapM = 2560.0;
		Far.BiasM = 30.0;

		FCosmLodRingConfig& Horizon = EvaLodRings.AddDefaulted_GetRef();
		Horizon.RadiusM = 102400.0;
		Horizon.CellM = 640.0;
		Horizon.SnapM = 10240.0;
		Horizon.BiasM = 90.0;
	}

	VesselLodRings.Reset();
	{
		FCosmLodRingConfig& Near = VesselLodRings.AddDefaulted_GetRef();
		Near.RadiusM = 3200.0;
		Near.CellM = 40.0;
		Near.SnapM = 320.0;
		Near.BiasM = 8.0;

		FCosmLodRingConfig& Mid = VesselLodRings.AddDefaulted_GetRef();
		Mid.RadiusM = 12800.0;
		Mid.CellM = 160.0;
		Mid.SnapM = 1280.0;
		Mid.BiasM = 24.0;

		FCosmLodRingConfig& Far = VesselLodRings.AddDefaulted_GetRef();
		Far.RadiusM = 51200.0;
		Far.CellM = 320.0;
		Far.SnapM = 5120.0;
		Far.BiasM = 56.0;

		FCosmLodRingConfig& Horizon = VesselLodRings.AddDefaulted_GetRef();
		// 819.2 km covers the ~632 km horizon at the aircraft's 100 km ceiling;
		// the coarser 5.12 km cells keep the ring at the same triangle budget.
		Horizon.RadiusM = 409600.0;
		Horizon.CellM = 2048.0;
		Horizon.SnapM = 81920.0;
		Horizon.BiasM = 220.0;
	}

	WaterMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("WaterMesh"));
	WaterMesh->SetupAttachment(SceneRoot);
	WaterMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	WaterMesh->SetGenerateOverlapEvents(false);
	WaterMesh->bUseAsyncCooking = false;
}

void ACosmLocalMapActor::BuildMap(
	const FCosmLandingSite& Site,
	const FVector& InAnchorWorldCm,
	bool bDeferRings,
	bool bAlignToPlanetSeaLevel)
{
	COSM_ARCH_SCOPE_CAT(TEXT("BuildMap"), TEXT("Surface"));
	SetActorLocation(InAnchorWorldCm);
	bDebugHideRings = FParse::Param(FCommandLine::Get(), TEXT("CosmNoRings"));
	bDebugHideWater = FParse::Param(FCommandLine::Get(), TEXT("CosmNoWater"));

	TileSizeM = FMath::Max(TileSizeM, 1.0);
	ChunkSizeTiles = FMath::Clamp(ChunkSizeTiles, 8, MaxChunkTiles);
	MaxPooledChunks = FMath::Max(MaxPooledChunks, 0);

	PlanetName = Site.PlanetName.IsEmpty() ? FString(TEXT("Unknown")) : Site.PlanetName;
	BiomeName = Site.BiomeName.IsEmpty() ? FString(TEXT("unknown")) : Site.BiomeName;
	SurfaceGravity = Site.SurfaceGravity > 0.0 ? Site.SurfaceGravity : 9.81;
	PlanetRadiusM = Site.PlanetRadiusM > 0.0 ? Site.PlanetRadiusM : 2000000.0;
	AtmosphereTopM = Site.AtmosphereTopM;
	LocalTempC = Site.TempC;
	LocalMoisture = FMath::Clamp(Site.Moisture, 0.0, 1.0);
	LocalOceanColor = Site.PlanetOceanColor;
	// Ground-layer identity is the TILE, not the exact landing point inside it.
	// Using Site.Seed here produced a different erosion/river grid every time a
	// patch was rebuilt a few hundred metres away, so the "baked ground asset"
	// never hit and the orbit/ground layers could diverge visually.
	const int32 TileSeed = static_cast<int32>(
		FCrc::StrCrc32(*FString::Printf(TEXT("%s|%d|%d|%d|%d"),
			*PlanetName, Site.TileFace, Site.TileLevel, Site.TileX, Site.TileY))
		& 0x7fffffff);
	MapSeed = Site.PlanetSeed != 0
		? (Site.PlanetSeed ^ TileSeed) & 0x7fffffff
		: TileSeed;
	if (MapSeed == 0)
	{
		MapSeed = 1;
	}
	BiomeKind = ClassifyBiome(BiomeName, LocalTempC, LocalMoisture);

	// Airless/volcanic/desert worlds have no surface water table. A world
	// without oceans also gets no rivers/ponds even if a biome name sounds wet.
	const bool bDryBiome = !Site.bPlanetHasOcean
		|| BiomeKind == ECosmLocalBiomeKind::Barren
		|| BiomeKind == ECosmLocalBiomeKind::Volcanic
		|| BiomeKind == ECosmLocalBiomeKind::Desert;
	WaterLevelM = bDryBiome ? -1.0e9 : 0.0;

	FRandomStream Rng(MapSeed);
	RiverPhase = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
	RiverFreq = Rng.FRandRange(0.0015, 0.0030);
	RiverAmp = Rng.FRandRange(80.0, 220.0);
	RiverWidth = FMath::Clamp(8.0 + LocalMoisture * 10.0, 6.0, 18.0);

	const bool bWetBiome = Site.bPlanetHasOcean
		&& (BiomeKind == ECosmLocalBiomeKind::Grassland
			|| BiomeKind == ECosmLocalBiomeKind::Forest
			|| BiomeKind == ECosmLocalBiomeKind::Tundra
			|| BiomeKind == ECosmLocalBiomeKind::Alpine);
	bHasRiver = bWetBiome && LocalMoisture > 0.22;
	bHasPonds = bWetBiome && LocalMoisture > 0.30;

	// Reconstruct the exact planet-scale geography from the landing record.
	// The local patch is a tangent slice of that planet, not a separate noise map.
	GeographySampleRadiusM = 25600.0;
	BuildPlanetGeography(Site);

	// The separate surface world keeps its local water table at the lowest
	// point in the patch. The seamless space tile must instead use the global
	// sea level: otherwise a coastal patch is lifted and PQS ocean turns into
	// local land at the 8 km handoff.
	if (bAlignToPlanetSeaLevel)
	{
		LocalBaseElevationM = 0.0;
		LandingAboveLocalWaterM = LandingPlanetElevationM;
	}

	// Local water table: sea level when the patch reaches the ocean, otherwise
	// the lowest local point (inland lakes/valleys). Previously this was always
	// 0, which turned an ocean landing into a dry seabed.
	if (!bDryBiome)
	{
		WaterLevelM = FMath::Max(0.0, -LocalBaseElevationM);
	}

	// Local erosion/hydrology: thermal talus relaxation, priority-flood lakes,
	// D8 drainage and carved river channels. Built once here; chunk/LOD builders
	// only sample the read-only grid afterwards.
	Hydrology.Reset();
	if (bEnableHydrology && bWetBiome && PlanetGeography)
	{
		Hydrology = MakeShared<FCosmHydrologyGrid>();
		const int32 CacheSeed = MapSeed + 771;
		int32 ExpectedResolution = FMath::Clamp(HydrologyResolution, 33, 1025);
		if ((ExpectedResolution & 1) == 0)
		{
			++ExpectedResolution;
		}
		auto Sanitize = [](const FString& In)
		{
			FString Out;
			Out.Reserve(In.Len());
			for (const TCHAR Ch : In)
			{
				Out.AppendChar(FChar::IsAlnum(Ch) ? Ch : TEXT('_'));
			}
			return Out.IsEmpty() ? FString(TEXT("Tile")) : Out;
		};
		const uint32 CacheHash = FCrc::StrCrc32(*FString::Printf(
			TEXT("v2|detail=1|%s|%s|seed=%d|base=%.2f|water=%.2f|extent=%.1f|res=%d|dir=%.5f,%.5f,%.5f"),
			*PlanetName, *TileName, CacheSeed, LocalBaseElevationM, WaterLevelM,
			HydrologyExtentM, ExpectedResolution,
			FrameDir.X, FrameDir.Y, FrameDir.Z));
		const FString GroundAssetName = FString::Printf(
			TEXT("%s_%s_%08x.cosmhydro"),
			*Sanitize(PlanetName), *Sanitize(TileName), CacheHash);
		const FString GroundAssetPath = FPaths::Combine(
			FPaths::ProjectContentDir(), TEXT("CosmPlanetAssets"),
			TEXT("Ground"), GroundAssetName);
		const bool bForceRebake = FParse::Param(
			FCommandLine::Get(), TEXT("CosmRebakePlanets"));
		bool bLoadedHydrology = false;
		if (!bForceRebake)
		{
			bLoadedHydrology = Hydrology->LoadFromFile(
				GroundAssetPath, CacheSeed, FrameDir,
				HydrologyExtentM, ExpectedResolution, WaterLevelM);
			if (bLoadedHydrology)
			{
				UE_LOG(LogTemp, Display,
					TEXT("CosmSurface: loaded baked ground asset %s (%dx%d, %.1f km, rivers=%d lakes=%d)"),
					*GroundAssetName, Hydrology->GetResolution(),
					Hydrology->GetResolution(), Hydrology->GetExtentM() / 1000.0,
					Hydrology->GetRiverCellCount(), Hydrology->GetLakeCellCount());
			}
		}

		if (!bLoadedHydrology)
		{
			Hydrology->Build(
				PlanetGeography,
				FrameDir,
				FrameEast,
				FrameNorth,
				LocalBaseElevationM,
				PlanetRadiusM,
				HydrologyExtentM,
				HydrologyResolution,
				CacheSeed,
				WaterLevelM,
				[this](double LocalX, double LocalY)
				{
					return SampleBaseHeightNoHydro(LocalX, LocalY);
				});
			if (Hydrology->IsValid()
				&& Hydrology->SaveToFile(GroundAssetPath))
			{
				UE_LOG(LogTemp, Display,
					TEXT("CosmSurface: saved baked ground asset %s (%.1f MB)"),
					*GroundAssetName,
					static_cast<double>(Hydrology->GetResolution()
						* Hydrology->GetResolution()) * 25.0 / (1024.0 * 1024.0));
			}
		}

		UE_LOG(LogTemp, Display,
			TEXT("CosmSurface: hydrology %dx%d (%.0f m cells, %.1f km patch) build=%.0f ms rivers=%d lakes=%d"),
			Hydrology->GetResolution(), Hydrology->GetResolution(),
			Hydrology->GetCellSizeM(), Hydrology->GetExtentM() / 1000.0,
			Hydrology->GetBuildTimeMs(),
			Hydrology->GetRiverCellCount(), Hydrology->GetLakeCellCount());
	}

	// Reset any previous streamed state.
	TArray<int64> Keys;
	HighChunks.GetKeys(Keys);
	for (const int64 Key : Keys)
	{
		DestroyHighChunk(Key);
	}
	for (TObjectPtr<UProceduralMeshComponent>& Pooled : ChunkPool)
	{
		if (UProceduralMeshComponent* Mesh = Pooled.Get())
		{
			RemoveInstanceComponent(Mesh);
			Mesh->DestroyComponent();
		}
	}
	ChunkPool.Reset();
	InitializeLodRings();
	for (FCosmLodRing& Ring : LodRings)
	{
		if (Ring.Mesh)
		{
			Ring.Mesh->ClearAllMeshSections();
			Ring.Mesh->SetVisibility(false, true);
		}
		if (Ring.MeshSpare)
		{
			Ring.MeshSpare->ClearAllMeshSections();
			Ring.MeshSpare->SetVisibility(false, true);
		}
		Ring.bBuilt = false;
		Ring.TriangleCount = 0;
		Ring.BuiltCenter = FVector2D::ZeroVector;
		Ring.LastBuildTime = -1000.0;
	}
	WaterMesh->ClearAllMeshSections();
	bHasFocusChunk = false;
	FocusChunk = FIntPoint::ZeroValue;
	FocusLocalM = FVector2D::ZeroVector;
	StreamingFocus = nullptr;

	ObserverMode = ECosmSurfaceObserverMode::Eva;
	ResolveProfile();
	bMapActive = true;

	// Surface-world entry needs every ring immediately. The hidden seamless
	// prewarm defers them: Tick builds at most one ring per frame, so spawning
	// at 18 km cannot cause a single 0.5M-triangle hitch.
	if (!bDeferRings)
	{
		RebuildLodRings(true);
	}

	const FVector2D Spawn = FindSpawnLocal();
	UE_LOG(LogTemp, Display,
		TEXT("CosmSurface: seamless tile world '%s' biome=%s seed=%d tile=%s landLocal=(%.0f,%.0f) geoSeed=%d plates=%d landElev=%.0f localBase=%.0f aboveWater=%.0f mode=%s spawn=(%.0f,%.0f) lodTris=%d"),
		*PlanetName, *BiomeName, MapSeed, *TileName,
		LandingPointLocalM.X, LandingPointLocalM.Y,
		PlanetGeography ? PlanetGeography->GetSeed() : 0,
		PlanetGeography ? PlanetGeography->GetPlateCount() : 0,
		LandingPlanetElevationM, LocalBaseElevationM, LandingAboveLocalWaterM,
		*GetObserverModeName(), Spawn.X, Spawn.Y, GetLowTriangleCount());
	UE_LOG(LogTemp, Display,
		TEXT("CosmSurface: height samples (0,0)=%.1f (500,0)=%.1f (0,500)=%.1f (2000,0)=%.1f"),
		SampleHeightMeters(0.0, 0.0), SampleHeightMeters(500.0, 0.0),
		SampleHeightMeters(0.0, 500.0), SampleHeightMeters(2000.0, 0.0));
}

FVector ACosmLocalMapActor::LocalToPlanetDir(double LocalX, double LocalY) const
{
	const FVector Tangent = FrameEast * LocalX + FrameNorth * LocalY;
	return (FrameDir * PlanetRadiusM + Tangent).GetSafeNormal();
}

double ACosmLocalMapActor::GetPlanetElevationAboveSea(const FVector& Dir) const
{
	if (TerrainSampler && PlanetDefinition)
	{
		// New surface profiles own the authoritative height field; keep the
		// local tile aligned with PQS instead of the legacy geography.
		return TerrainSampler->GetHeightMeters(Dir)
			- PlanetDefinition->SeaLevelMeters;
	}
	if (!PlanetGeography || !PlanetGeography->IsInitialized())
	{
		return 0.0;
	}
	double Height = PlanetGeography->GetElevationMeters(Dir)
		- PlanetGeography->GetSeaLevelM();
	if (PlanetDefinition && PlanetDefinition->DetailNoiseStack)
	{
		Height += PlanetDefinition->DetailNoiseStack->EvalHeightMeters(Dir)
			* PlanetDefinition->DetailNoiseScale;
	}
	return Height;
}

ECosmLocalBiomeKind ACosmLocalMapActor::ClassifyLocalBiome(
	double TempC,
	double Moisture,
	double ElevationAboveSeaM) const
{
	// The landing biome anchors airless/ice/volcanic worlds. Temperate worlds
	// (Foundry-1 etc.) are free to vary across the local patch.
	if (BiomeKind == ECosmLocalBiomeKind::Volcanic)
	{
		return ECosmLocalBiomeKind::Volcanic;
	}
	if (BiomeKind == ECosmLocalBiomeKind::Barren)
	{
		return ECosmLocalBiomeKind::Barren;
	}
	if (BiomeKind == ECosmLocalBiomeKind::Ice)
	{
		return ECosmLocalBiomeKind::Ice;
	}

	if (ElevationAboveSeaM > 5000.0)
	{
		return ECosmLocalBiomeKind::Alpine;
	}
	if (TempC < -8.0)
	{
		return ECosmLocalBiomeKind::Ice;
	}
	if (TempC < 2.0)
	{
		return ECosmLocalBiomeKind::Tundra;
	}
	if (TempC > 55.0)
	{
		return ECosmLocalBiomeKind::Volcanic;
	}
	if (Moisture < 0.28)
	{
		return ECosmLocalBiomeKind::Desert;
	}
	if (Moisture > 0.58)
	{
		return ECosmLocalBiomeKind::Forest;
	}
	return ECosmLocalBiomeKind::Grassland;
}

void ACosmLocalMapActor::InitializeLodRings()
{
	constexpr int32 RingCount = 4;
	if (LodRings.Num() < RingCount)
	{
		LodRings.SetNum(RingCount);
	}

	auto CreateRingMesh = [this]() -> UProceduralMeshComponent*
	{
		UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(this);
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->bUseAsyncCooking = false;
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		// LOD rings are a backdrop: they are biased downward under the high
		// chunks, so letting them cast shadows paints giant triangular acne on
		// the detailed ground. Only the high chunks cast shadows.
		Mesh->SetCastShadow(false);
		Mesh->SetVisibility(false, true);

		AddInstanceComponent(Mesh);
		Mesh->AttachToComponent(SceneRoot, FAttachmentTransformRules::KeepRelativeTransform);
		Mesh->RegisterComponent();
		return Mesh;
	};

	for (int32 Index = 0; Index < RingCount; ++Index)
	{
		FCosmLodRing& Ring = LodRings[Index];
		if (!Ring.Mesh)
		{
			Ring.Mesh = CreateRingMesh();
		}
		if (!Ring.MeshSpare)
		{
			Ring.MeshSpare = CreateRingMesh();
		}
	}
}

void ACosmLocalMapActor::BuildPlanetGeography(const FCosmLandingSite& Site)
{
	PlanetGeography = NewObject<UCosmPlanetGeography>(this);

	int32 GeoSeed = Site.PlanetSeed;
	if (GeoSeed == 0)
	{
		GeoSeed = static_cast<int32>(FCrc::StrCrc32(*Site.PlanetName) & 0x7fffffff);
	}
	PlanetGeography->Initialize(
		GeoSeed,
		Site.TectonicPlateCount,
		Site.ContinentalPlateFraction,
		Site.PlanetRadiusM,
		Site.PlanetSeaLevelM,
		Site.PlanetBaseTemperatureC,
		Site.bPlanetHasOcean,
		Site.PlanetOceanFraction);

	// The EVA surface world does not have a space-world planet actor, so build
	// the same authoritative sampler from the definition. Profile worlds then
	// get the exact PQS/shell height, relief and detail stack in the local tile.
	if (!TerrainSampler && PlanetDefinition)
	{
		TerrainSampler = CreateNoiseTerrainSamplerForPlanet(
			this, PlanetDefinition, PlanetGeography);
	}

	LandingDir = Site.Direction.GetSafeNormal();
	if (LandingDir.IsNearlyZero())
	{
		LandingDir = FVector(0.0, 0.0, 1.0);
	}

	// The local map's origin is the center of a global cube-sphere large tile.
	// The landing point is stored as a local offset inside that tile, so the
	// ground and the orbit-view tile grid share one anchor.
	const bool bHasTile = Site.TileLevel > 0 && Site.TileSizeM > 0.0;
	if (bHasTile)
	{
		MapTileFace = Site.TileFace;
		MapTileLevel = Site.TileLevel;
		MapTileX = Site.TileX;
		MapTileY = Site.TileY;
		const FCosmQuadId Quad(
			static_cast<uint8>(MapTileFace), static_cast<uint8>(MapTileLevel),
			static_cast<uint32>(MapTileX), static_cast<uint32>(MapTileY));
		CosmSurfaceTiles::QuadFrame(Quad, FrameDir, FrameEast, FrameNorth);
		TileName = CosmSurfaceTiles::QuadName(Quad);

		// Recompute the offset from the stored tile + landing direction so old
		// records and hand-edited sites stay consistent.
		LandingPointLocalM = CosmSurfaceTiles::QuadLocalOffsetMeters(
			Quad, LandingDir, PlanetRadiusM);
	}
	else
	{
		// Legacy landing records: fall back to a tangent frame at the landing
		// point and treat it as the center of the map.
		FrameDir = LandingDir;
		const FVector ReferenceUp = FMath::Abs(FrameDir.Z) > 0.9
			? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
		FrameEast = FVector::CrossProduct(ReferenceUp, FrameDir).GetSafeNormal();
		FrameNorth = FVector::CrossProduct(FrameDir, FrameEast).GetSafeNormal();
		LandingPointLocalM = FVector2D::ZeroVector;
		TileName = TEXT("LOCAL");
	}

	LandingPlanetElevationM = GetPlanetElevationAboveSea(LandingDir);

	// Use the lowest elevation within the largest visible tile as the local
	// water table. This keeps a local ocean/lake without losing the planet-scale
	// continent/valley structure.
	const double RadiusM = FMath::Max(GeographySampleRadiusM, 1000.0);
	constexpr int32 SampleSteps = 8;
	double MinElevation = GetPlanetElevationAboveSea(FrameDir);
	for (int32 J = -SampleSteps; J <= SampleSteps; ++J)
	{
		for (int32 I = -SampleSteps; I <= SampleSteps; ++I)
		{
			const double X = RadiusM * static_cast<double>(I) / SampleSteps;
			const double Y = RadiusM * static_cast<double>(J) / SampleSteps;
			const FVector Dir = LocalToPlanetDir(X, Y);
			MinElevation = FMath::Min(MinElevation, GetPlanetElevationAboveSea(Dir));
		}
	}

	LocalBaseElevationM = MinElevation;
	LandingAboveLocalWaterM = LandingPlanetElevationM - LocalBaseElevationM;
}

double ACosmLocalMapActor::GetCurvatureDropM(double LocalX, double LocalY) const
{
	const double Radius = FMath::Max(PlanetRadiusM, 1.0);
	const double RadiusSq = Radius * Radius;
	const double D2 = LocalX * LocalX + LocalY * LocalY;
	const double Clamped = FMath::Min(D2, RadiusSq * 0.98);
	return Radius - FMath::Sqrt(FMath::Max(RadiusSq - Clamped, 0.0));
}

double ACosmLocalMapActor::SampleBaseHeightNoHydro(double LocalX, double LocalY) const
{
	if (!PlanetGeography || !PlanetGeography->IsInitialized())
	{
		return 0.0;
	}

	// Use the exact planet/PQS elevation field. The old extra FBM stack added
	// several metres of relief that existed only below 8 km, which made the
	// detailed tile visibly different from the global surface.
	const FVector Dir = LocalToPlanetDir(LocalX, LocalY);
	return GetPlanetElevationAboveSea(Dir) - LocalBaseElevationM;
}

double ACosmLocalMapActor::SampleHeightMeters(double LocalX, double LocalY) const
{
	double Height = SampleBaseHeightNoHydro(LocalX, LocalY);

	if (Hydrology.IsValid())
	{
		FCosmHydrologySample Sample;
		if (Hydrology->Sample(LocalX, LocalY, Sample))
		{
			Height = Sample.HeightM;
		}
	}

	// Planet curvature: the local tile world is a tangent patch of the sphere,
	// not an infinite plane. This makes the horizon natural and pushes the far
	// LOD edge below the visible horizon.
	return Height - GetCurvatureDropM(LocalX, LocalY);
}

bool ACosmLocalMapActor::SampleHydrology(
	double LocalX, double LocalY, FCosmHydrologySample& OutSample) const
{
	return Hydrology.IsValid() && Hydrology->Sample(LocalX, LocalY, OutSample);
}

double ACosmLocalMapActor::GetRiverCoverageAt(
	double LocalX, double LocalY, double SampleRadiusM) const
{
	if (!Hydrology.IsValid())
	{
		return 0.0;
	}

	// Five probes per coarse LOD cell: center + four diagonal offsets. A narrow
	// river that misses the center still tints the cell instead of popping in
	// and out as the LOD center snaps.
	const double Offset = FMath::Max(SampleRadiusM * 0.35, 2.0);
	static const double Offsets[5][2] = {
		{ 0.0, 0.0 }, { -1.0, -1.0 }, { 1.0, -1.0 }, { -1.0, 1.0 }, { 1.0, 1.0 }
	};

	int32 Hits = 0;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		FCosmHydrologySample Sample;
		if (Hydrology->Sample(
			LocalX + Offsets[Index][0] * Offset,
			LocalY + Offsets[Index][1] * Offset,
			Sample)
			&& Sample.bRiver)
		{
			++Hits;
		}
	}
	return static_cast<double>(Hits) / 5.0;
}

FIntPoint ACosmLocalMapActor::WorldToChunk(const FVector2D& LocalM) const
{
	const double ChunkSizeM = FMath::Max(ChunkSizeTiles * TileSizeM, 1.0);
	return FIntPoint(
		FMath::FloorToInt32(LocalM.X / ChunkSizeM),
		FMath::FloorToInt32(LocalM.Y / ChunkSizeM));
}

FIntPoint ACosmLocalMapActor::WorldToTile(const FVector2D& LocalM) const
{
	const double SafeTileSize = FMath::Max(TileSizeM, 1.0);
	return FIntPoint(
		FMath::FloorToInt32(LocalM.X / SafeTileSize),
		FMath::FloorToInt32(LocalM.Y / SafeTileSize));
}

void ACosmLocalMapActor::ResolveProfile()
{
	const double ChunkSizeM = FMath::Max(ChunkSizeTiles * TileSizeM, TileSizeM);
	ActiveHighRadiusM = ObserverMode == ECosmSurfaceObserverMode::Vessel
		? FMath::Max(HighRadiusVesselM, ChunkSizeM)
		: FMath::Max(HighRadiusEvaM, ChunkSizeM);

	if (LodRings.Num() < 4)
	{
		InitializeLodRings();
	}

	const TArray<FCosmLodRingConfig>& Configs = ObserverMode == ECosmSurfaceObserverMode::Vessel
		? VesselLodRings : EvaLodRings;

	for (int32 Index = 0; Index < LodRings.Num(); ++Index)
	{
		if (!Configs.IsValidIndex(Index))
		{
			continue;
		}

		const FCosmLodRingConfig& Config = Configs[Index];
		const double RadiusM = FMath::Max(Config.RadiusM, TileSizeM * 32.0);
		const double CellM = FMath::Clamp(Config.CellM, TileSizeM, 8192.0);
		const double SnapM = FMath::Max(Config.SnapM, CellM);
		const double BiasM = FMath::Max(Config.BiasM, 0.0);
		// Cut a hole under the next-finer representation. Otherwise a coarse
		// cell can bridge over a valley and sit ABOVE the high chunks, filling
		// the ground-level view with one giant green/dark triangle.
		const double InnerRadiusM = Index == 0
			? FMath::Max(0.0, ActiveHighRadiusM - CellM * 2.0)
			: FMath::Max(0.0, LodRings[Index - 1].RadiusM - CellM * 1.5);

		FCosmLodRing& Ring = LodRings[Index];
		if (!FMath::IsNearlyEqual(Ring.RadiusM, RadiusM) ||
			!FMath::IsNearlyEqual(Ring.CellM, CellM) ||
			!FMath::IsNearlyEqual(Ring.SnapM, SnapM) ||
			!FMath::IsNearlyEqual(Ring.BiasM, BiasM) ||
			!FMath::IsNearlyEqual(Ring.InnerRadiusM, InnerRadiusM))
		{
			Ring.RadiusM = RadiusM;
			Ring.CellM = CellM;
			Ring.SnapM = SnapM;
			Ring.BiasM = BiasM;
			Ring.InnerRadiusM = InnerRadiusM;
			Ring.bBuilt = false;
		}
	}

	const FCosmLodRing& FarRing = LodRings.Last();
	ActiveLowRadiusM = FarRing.RadiusM;
	ActiveLowCellM = FarRing.CellM;
	ActiveLowSnapM = FarRing.SnapM;
}

void ACosmLocalMapActor::SetObserverMode(ECosmSurfaceObserverMode NewMode)
{
	if (ObserverMode == NewMode)
	{
		return;
	}

	ObserverMode = NewMode;
	ResolveProfile();

	UE_LOG(LogTemp, Display,
		TEXT("CosmSurface: LOD mode %s - high %.0f m, low %.1f km, low cell %.0f m"),
		*GetObserverModeName(), ActiveHighRadiusM, ActiveLowRadiusM / 1000.0, ActiveLowCellM);
}

FString ACosmLocalMapActor::GetObserverModeName() const
{
	return ObserverMode == ECosmSurfaceObserverMode::Vessel ? FString(TEXT("VESSEL")) : FString(TEXT("EVA"));
}

void ACosmLocalMapActor::ResolveStreamingFocus()
{
	AActor* Focus = nullptr;
	if (UWorld* World = GetWorld())
	{
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			Focus = PC->GetPawn();
		}
	}
	if (!Focus)
	{
		Focus = StreamingFocus.Get();
	}
	if (!Focus)
	{
		return;
	}

	StreamingFocus = Focus;
	const ECosmSurfaceObserverMode NewMode = Focus->ActorHasTag(TEXT("CosmSurfaceVessel"))
		? ECosmSurfaceObserverMode::Vessel
		: ECosmSurfaceObserverMode::Eva;
	if (NewMode != ObserverMode)
	{
		SetObserverMode(NewMode);
	}
}

void ACosmLocalMapActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!bMapActive)
	{
		return;
	}

	ResolveStreamingFocus();
	AActor* Focus = StreamingFocus.Get();
	if (!Focus)
	{
		return;
	}

	const FVector FocusLocal = WorldCmToLocal(Focus->GetActorLocation());
	FocusLocalM = FVector2D(FocusLocal.X, FocusLocal.Y);
	FocusChunk = WorldToChunk(FocusLocalM);
	bHasFocusChunk = true;

	UpdateHighChunks();
	RebuildLodRings(false);

	if (const UWorld* World = GetWorld())
	{
		const double Now = World->GetTimeSeconds();
		if (Now - LastStatsLogTime > 10.0)
		{
			LastStatsLogTime = Now;
			bool bFirstChunkVisible = false;
			double FirstChunkZMin = 0.0;
			double FirstChunkZMax = 0.0;
			double FirstChunkLocalZ = 0.0;
			for (const TPair<int64, FCosmSurfaceChunkEntry>& Pair : HighChunks)
			{
				if (UProceduralMeshComponent* Mesh = Pair.Value.Mesh.Get())
				{
					bFirstChunkVisible = Mesh->IsVisible();
					const FBoxSphereBounds Bounds = Mesh->Bounds;
					const FVector MinWorld(
						Bounds.Origin.X, Bounds.Origin.Y,
						Bounds.Origin.Z - Bounds.BoxExtent.Z);
					const FVector MaxWorld(
						Bounds.Origin.X, Bounds.Origin.Y,
						Bounds.Origin.Z + Bounds.BoxExtent.Z);
					FirstChunkZMin = WorldCmToLocal(MinWorld).Z;
					FirstChunkZMax = WorldCmToLocal(MaxWorld).Z;
					FirstChunkLocalZ = WorldCmToLocal(Mesh->GetComponentLocation()).Z;
					break;
				}
			}
			UE_LOG(LogTemp, Display,
				TEXT("CosmSurface: stream %s focusChunk=(%d,%d) highChunks=%d pool=%d lodTris=%d firstChunkZ=[%.0f,%.0f] locZ=%.0f vis=%d waterVis=%d"),
				*GetObserverModeName(), FocusChunk.X, FocusChunk.Y,
				HighChunks.Num(), ChunkPool.Num(), GetLowTriangleCount(),
				FirstChunkZMin, FirstChunkZMax, FirstChunkLocalZ,
				bFirstChunkVisible ? 1 : 0,
				WaterMesh && WaterMesh->IsVisible() ? 1 : 0);
		}
	}
}

void ACosmLocalMapActor::UpdateHighChunks()
{
	const double ChunkSizeM = FMath::Max(ChunkSizeTiles * TileSizeM, 1.0);
	const int32 HalfRange = FMath::Max(1, FMath::CeilToInt32(ActiveHighRadiusM / ChunkSizeM));
	const int32 KeepRange = HalfRange + FMath::Max(HighChunkCacheMargin, 0);
	int32 Budget = FMath::Max(HighChunksPerFrame, 1);

	auto BuildNearest = [this, ChunkSizeM, &Budget](int32 Range)
	{
		while (Budget > 0)
		{
			FIntPoint Best = FIntPoint::ZeroValue;
			double BestDistSq = TNumericLimits<double>::Max();
			bool bFound = false;

			for (int32 DY = -Range; DY <= Range; ++DY)
			{
				for (int32 DX = -Range; DX <= Range; ++DX)
				{
					const FIntPoint Coord(FocusChunk.X + DX, FocusChunk.Y + DY);
					const int64 Key = PackChunkKey(Coord);
					if (HighChunks.Contains(Key))
					{
						continue;
					}

					const double CenterX = (Coord.X + 0.5) * ChunkSizeM;
					const double CenterY = (Coord.Y + 0.5) * ChunkSizeM;
					const double DistSq = FMath::Square(CenterX - FocusLocalM.X)
						+ FMath::Square(CenterY - FocusLocalM.Y);
					if (DistSq < BestDistSq)
					{
						BestDistSq = DistSq;
						Best = Coord;
						bFound = true;
					}
				}
			}

			if (!bFound)
			{
				return;
			}

			BuildHighChunk(Best);
			--Budget;
		}
	};

	// Recycle chunks that left the keep range BEFORE building new ones, so a
	// teleport/mode switch can reuse those components immediately.
	for (auto It = HighChunks.CreateIterator(); It; ++It)
	{
		const FIntPoint Coord = It.Value().Coord;
		if (FMath::Abs(Coord.X - FocusChunk.X) > KeepRange ||
			FMath::Abs(Coord.Y - FocusChunk.Y) > KeepRange)
		{
			if (UProceduralMeshComponent* Mesh = It.Value().Mesh.Get())
			{
				if (ChunkPool.Num() < MaxPooledChunks)
				{
					Mesh->SetVisibility(false, true);
					Mesh->ClearAllMeshSections();
					ChunkPool.Add(Mesh);
				}
				else
				{
					RemoveInstanceComponent(Mesh);
					Mesh->DestroyComponent();
				}
			}
			It.RemoveCurrent();
		}
	}

	// Desired high-detail square first; then a preload ring so the player can
	// cross into the next chunk without waiting.
	BuildNearest(HalfRange);
	if (Budget > 0)
	{
		BuildNearest(KeepRange);
	}
}

void ACosmLocalMapActor::BuildHighChunk(const FIntPoint& ChunkCoord)
{
	const int32 Key = FMath::Clamp(ChunkSizeTiles, 8, MaxChunkTiles);
	const int64 PackedKey = PackChunkKey(ChunkCoord);
	if (HighChunks.Contains(PackedKey))
	{
		return;
	}

	const int32 N = Key;
	const int32 VC = N + 1;
	const double ChunkSizeM = N * TileSizeM;
	const double ChunkMinX = ChunkCoord.X * ChunkSizeM;
	const double ChunkMinY = ChunkCoord.Y * ChunkSizeM;
	const double ChunkCenterX = ChunkMinX + 0.5 * ChunkSizeM;
	const double ChunkCenterY = ChunkMinY + 0.5 * ChunkSizeM;

	// Shared corner-height grid for the whole chunk. Adjacent chunks sample the
	// same global coordinates at their borders, so the surfaces connect exactly.
	// Noise is stateless and thread-safe, so the grid and tile data are built
	// with ParallelFor; only component creation stays on the game thread.
	const double TileSize = TileSizeM;
	TArray<double> Heights;
	Heights.SetNumUninitialized(VC * VC);
	ParallelFor(VC * VC, [this, &Heights, VC, ChunkMinX, ChunkMinY, TileSize](int32 Index)
	{
		const int32 J = Index / VC;
		const int32 I = Index - J * VC;
		Heights[Index] = SampleHeightMeters(
			ChunkMinX + I * TileSize, ChunkMinY + J * TileSize);
	});

	TArray<FVector> GridNormals;
	GridNormals.SetNumUninitialized(VC * VC);
	ParallelFor(VC * VC, [&Heights, &GridNormals, VC, N, TileSize](int32 Index)
	{
		const int32 J = Index / VC;
		const int32 I = Index - J * VC;
		const int32 I0 = FMath::Max(I - 1, 0);
		const int32 I1 = FMath::Min(I + 1, N);
		const int32 J0 = FMath::Max(J - 1, 0);
		const int32 J1 = FMath::Min(J + 1, N);
		const double GradX = (Heights[J * VC + I1] - Heights[J * VC + I0])
			/ FMath::Max((I1 - I0) * TileSize, TileSize);
		const double GradY = (Heights[J1 * VC + I] - Heights[J0 * VC + I])
			/ FMath::Max((J1 - J0) * TileSize, TileSize);
		GridNormals[Index] = FVector(-GradX, -GradY, 1.0).GetSafeNormal();
	});

	const int32 TileCount = N * N;
	const int32 TileVertexCount = TileCount * 4;
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Colors;
	Vertices.SetNumUninitialized(TileVertexCount);
	Normals.SetNumUninitialized(TileVertexCount);
	UVs.SetNumUninitialized(TileVertexCount);
	Colors.SetNumUninitialized(TileVertexCount);
	Triangles.SetNumUninitialized(TileCount * 6);

	ParallelFor(TileCount, [this, &Vertices, &Triangles, &Normals, &UVs, &Colors,
		&Heights, &GridNormals, VC, N, TileSize, ChunkMinX, ChunkMinY,
		ChunkCenterX, ChunkCenterY, ChunkCoord](int32 TileIndex)
	{
		const int32 J = TileIndex / N;
		const int32 I = TileIndex - J * N;
		const int32 V00 = J * VC + I;
		const int32 V10 = V00 + 1;
		const int32 V01 = V00 + VC;
		const int32 V11 = V01 + 1;
		const int32 GlobalTileX = ChunkCoord.X * N + I;
		const int32 GlobalTileY = ChunkCoord.Y * N + J;

		FCosmLocalTile TileData;
		ClassifyTileFromHeights(
			GlobalTileX, GlobalTileY,
			Heights[V00], Heights[V10], Heights[V01], Heights[V11], TileData);

		// Per-tile random shade made the 5 m grid visible as a checkerboard and
		// amplified the difference from PQS. Keep one smooth palette instead.
		const double TileShade = 1.0;
		FLinearColor BaseColor = GetTileRenderColor(TileData);

		// Match the global PQS palette exactly for land; inland water keeps its
		// local teal. This removes the 8 km color pop instead of merely blending
		// two different palettes.
		if (PlanetDefinition)
		{
			const double CenterLocalX = ChunkMinX + (I + 0.5) * TileSize;
			const double CenterLocalY = ChunkMinY + (J + 0.5) * TileSize;
			const FVector Dir = LocalToPlanetDir(CenterLocalX, CenterLocalY);
			const double ElevationM = GetPlanetElevationAboveSea(Dir);
			const double DX = ((Heights[V10] + Heights[V11])
				- (Heights[V00] + Heights[V01])) * 0.5 / TileSize;
			const double DY = ((Heights[V01] + Heights[V11])
				- (Heights[V00] + Heights[V10])) * 0.5 / TileSize;
			const double Slope = 1.0 - 1.0 / FMath::Sqrt(1.0 + DX * DX + DY * DY);
			const CosmPlanetVisual::FCosmSurfaceColor Pqs =
				CosmPlanetVisual::ResolveSurfaceColor(
					*PlanetDefinition, Dir, ElevationM, Slope,
					PlanetGeography.Get());
			if (!TileData.bWater && !Pqs.bWater)
			{
				BaseColor = Pqs.Color;
			}
		}

		const FLinearColor TileColor = ClampColor(FLinearColor(
			BaseColor.R * static_cast<float>(TileShade),
			BaseColor.G * static_cast<float>(TileShade),
			BaseColor.B * static_cast<float>(TileShade),
			1.0f));

		const int32 Base = TileIndex * 4;
		const int32 GridI[4] = { I, I + 1, I, I + 1 };
		const int32 GridJ[4] = { J, J, J + 1, J + 1 };
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			const int32 GI = GridI[Corner];
			const int32 GJ = GridJ[Corner];
			const double LocalX = ChunkMinX + GI * TileSize;
			const double LocalY = ChunkMinY + GJ * TileSize;
			Vertices[Base + Corner] = FVector(
				(LocalX - ChunkCenterX) * 100.0,
				(LocalY - ChunkCenterY) * 100.0,
				Heights[GJ * VC + GI] * 100.0);
			Normals[Base + Corner] = GridNormals[GJ * VC + GI];
			UVs[Base + Corner] = FVector2D(
				static_cast<double>(GI) / N,
				static_cast<double>(GJ) / N);
			Colors[Base + Corner] = TileColor;
		}

		// Inland lakes: lift the tile's render surface to the water level. Rivers
		// keep their carved bed and rely on the smooth river mask for the blue
		// channel, avoiding raised 100 m slabs.
		if (TileData.bLake)
		{
			const double CenterLocalX = ChunkMinX + (I + 0.5) * TileSize;
			const double CenterLocalY = ChunkMinY + (J + 0.5) * TileSize;
			FCosmHydrologySample HydroSample;
			if (SampleHydrology(CenterLocalX, CenterLocalY, HydroSample) &&
				HydroSample.bWater)
			{
				const double WaterZ = (HydroSample.WaterSurfaceM
					- GetCurvatureDropM(CenterLocalX, CenterLocalY)) * 100.0;
				for (int32 Corner = 0; Corner < 4; ++Corner)
				{
					Vertices[Base + Corner].Z = WaterZ;
					Normals[Base + Corner] = FVector::UpVector;
				}
			}
		}

		const int32 TriBase = TileIndex * 6;
		Triangles[TriBase + 0] = Base + 0;
		Triangles[TriBase + 1] = Base + 1;
		Triangles[TriBase + 2] = Base + 2;

		Triangles[TriBase + 3] = Base + 1;
		Triangles[TriBase + 4] = Base + 3;
		Triangles[TriBase + 5] = Base + 2;
	});

	// Perimeter skirt hides the step down to the low-detail mesh.
	TArray<FVector> PerimeterCm;
	PerimeterCm.Reserve(4 * N);
	const double Tile = TileSizeM;
	auto AddPerimeterVertex = [&PerimeterCm, &Heights, VC, N, ChunkMinX, ChunkMinY, ChunkCenterX, ChunkCenterY, Tile]
		(int32 I, int32 J)
	{
		const double LocalX = ChunkMinX + I * Tile;
		const double LocalY = ChunkMinY + J * Tile;
		PerimeterCm.Add(FVector(
			(LocalX - ChunkCenterX) * 100.0,
			(LocalY - ChunkCenterY) * 100.0,
			Heights[J * VC + I] * 100.0));
	};

	for (int32 I = 0; I < N; ++I)
	{
		AddPerimeterVertex(I, 0);
	}
	for (int32 J = 0; J < N; ++J)
	{
		AddPerimeterVertex(N, J);
	}
	for (int32 I = N; I > 0; --I)
	{
		AddPerimeterVertex(I, N);
	}
	for (int32 J = N; J > 0; --J)
	{
		AddPerimeterVertex(0, J);
	}

	AddVerticalSkirt(
		PerimeterCm,
		HighSkirtDepthM * 100.0,
		FLinearColor(0.26f, 0.25f, 0.23f, 1.0f),
		Vertices, Triangles, Normals, UVs, Colors);

	UProceduralMeshComponent* Mesh = nullptr;
	if (FCosmSurfaceChunkEntry* Existing = HighChunks.Find(PackedKey))
	{
		Mesh = Existing->Mesh.Get();
	}
	if (!Mesh)
	{
		if (ChunkPool.Num() > 0)
		{
			Mesh = ChunkPool.Pop(EAllowShrinking::No).Get();
		}
		if (!Mesh)
		{
			Mesh = NewObject<UProceduralMeshComponent>(this);
			Mesh->SetMobility(EComponentMobility::Movable);
			Mesh->bUseAsyncCooking = false;
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetGenerateOverlapEvents(false);
			// The high chunks are 20 m tiles. Letting them cast shadows onto
			// each other produced a dense grid of shadow-acne lines across the
			// EVA terrain. The star still lights the slopes; the low rings and
			// the fill light carry the large-scale shading.
			Mesh->SetCastShadow(false);

			AddInstanceComponent(Mesh);
			Mesh->AttachToComponent(SceneRoot, FAttachmentTransformRules::KeepRelativeTransform);
			Mesh->RegisterComponent();
		}

		FCosmSurfaceChunkEntry& Entry = HighChunks.Add(PackedKey);
		Entry.Coord = ChunkCoord;
		Entry.Mesh = Mesh;
		Entry.bBuilt = false;
	}

	Mesh->SetRelativeLocation(FVector(ChunkCenterX * 100.0, ChunkCenterY * 100.0, 0.0));
	Mesh->ClearAllMeshSections();
	Mesh->CreateMeshSection_LinearColor(
		0, Vertices, Triangles, Normals, UVs, Colors, TArray<FProcMeshTangent>(), false);

	if (UMaterialInterface* Material = CosmPlanetVisual::ResolveSurfaceMaterial(nullptr))
	{
		Mesh->SetMaterial(0, Material);
	}
	Mesh->SetVisibility(bSurfaceVisible, true);

	if (FCosmSurfaceChunkEntry* Entry = HighChunks.Find(PackedKey))
	{
		Entry->bBuilt = true;
	}
}

void ACosmLocalMapActor::DestroyHighChunk(int64 Key)
{
	if (FCosmSurfaceChunkEntry* Entry = HighChunks.Find(Key))
	{
		if (UProceduralMeshComponent* Mesh = Entry->Mesh.Get())
		{
			RemoveInstanceComponent(Mesh);
			Mesh->DestroyComponent();
		}
		HighChunks.Remove(Key);
	}
}

void ACosmLocalMapActor::RebuildLodRings(bool bForce)
{
	if (LodRings.Num() < 4)
	{
		InitializeLodRings();
	}

	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	bool bFarRingBuilt = false;
	bool bRebuiltOne = false;

	for (int32 Index = 0; Index < LodRings.Num(); ++Index)
	{
		FCosmLodRing& Ring = LodRings[Index];
		if (Ring.CellM <= 0.0 || Ring.RadiusM <= 0.0 || !Ring.Mesh)
		{
			continue;
		}

		const double Snap = FMath::Max(Ring.SnapM, 1.0);
		const FVector2D Center(
			static_cast<double>(FMath::RoundToInt32(FocusLocalM.X / Snap)) * Snap,
			static_cast<double>(FMath::RoundToInt32(FocusLocalM.Y / Snap)) * Snap);

		// Hysteresis: the old ring stays until the focus has moved most of a
		// snap cell away from the centre it was built around. Rebuilding on the
		// exact snap boundary made the coarse terrain shimmer while walking.
		const double MovedSq = FVector2D::DistSquared(FocusLocalM, Ring.BuiltCenter);
		const bool bMovedEnough = !Ring.bBuilt
			|| MovedSq > FMath::Square(Snap * 0.85);
		const bool bCenterChanged = !Ring.bBuilt
			|| !Ring.BuiltCenter.Equals(Center, 0.5);
		if (!bMovedEnough || !bCenterChanged)
		{
			if (Index == LodRings.Num() - 1 && bForce)
			{
				bFarRingBuilt = true;
			}
			continue;
		}
		if (!bForce && Ring.bBuilt
			&& Now - Ring.LastBuildTime < LowMeshRebuildIntervalSec)
		{
			continue;
		}
		// Time-slice: one coarse ring per frame. A full rebuild of all four
		// rings in one frame is the visible hitch when focus crosses a snap.
		if (!bForce && bRebuiltOne)
		{
			continue;
		}

		RebuildLodRing(Index, Center);
		bRebuiltOne = true;
		if (Index == LodRings.Num() - 1)
		{
			bFarRingBuilt = true;
		}
	}

	const FCosmLodRing& FarRing = LodRings.Last();
	if (bFarRingBuilt && FarRing.bBuilt)
	{
		RebuildWaterPlane(FarRing.BuiltCenter, FarRing.RadiusM);
	}
}

void ACosmLocalMapActor::RebuildLodRing(int32 RingIndex, const FVector2D& Center)
{
	if (!LodRings.IsValidIndex(RingIndex))
	{
		return;
	}

	FCosmLodRing& Ring = LodRings[RingIndex];
	UProceduralMeshComponent* Mesh = Ring.MeshSpare.Get();
	if (!Mesh)
	{
		Mesh = Ring.Mesh.Get();
	}
	if (!Mesh || Ring.CellM <= 0.0 || Ring.RadiusM <= 0.0)
	{
		return;
	}

	FVector2D FocusLocal = bHasFocusChunk ? FocusLocalM : FVector2D::ZeroVector;
	if (AActor* Focus = StreamingFocus.Get())
	{
		const FVector Local = WorldCmToLocal(Focus->GetActorLocation());
		FocusLocal = FVector2D(Local.X, Local.Y);
	}

	const double Cell = FMath::Clamp(Ring.CellM, TileSizeM, 8192.0);
	const int32 HalfCells = FMath::Clamp(
		FMath::RoundToInt32(Ring.RadiusM / Cell), 4, 400);
	const double RadiusM = HalfCells * Cell;
	const int32 VC = HalfCells * 2 + 1;
	const double LocalWaterLevel = WaterLevelM;
	const double RingBias = Ring.BiasM;
	const double InnerRadiusM = Ring.InnerRadiusM;
	const double FocusX = FocusLocal.X;
	const double FocusY = FocusLocal.Y;
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;

	TArray<double> Heights;
	Heights.SetNumUninitialized(VC * VC);
	ParallelFor(VC * VC, [this, &Heights, &Center, VC, HalfCells, Cell, LocalWaterLevel, RingBias](int32 Index)
	{
		const int32 J = Index / VC;
		const int32 I = Index - J * VC;
		const double LocalX = Center.X + (I - HalfCells) * Cell;
		const double LocalY = Center.Y + (J - HalfCells) * Cell;
		double Height = SampleHeightMeters(LocalX, LocalY);
		if (Height > LocalWaterLevel)
		{
			Height = FMath::Max(Height - RingBias, LocalWaterLevel + 0.02);
		}
		Heights[Index] = Height;
	});

	TArray<FVector> GridNormals;
	GridNormals.SetNumUninitialized(VC * VC);
	ParallelFor(VC * VC, [&Heights, &GridNormals, VC, HalfCells, Cell](int32 Index)
	{
		const int32 J = Index / VC;
		const int32 I = Index - J * VC;
		const int32 I0 = FMath::Max(I - 1, 0);
		const int32 I1 = FMath::Min(I + 1, HalfCells * 2);
		const int32 J0 = FMath::Max(J - 1, 0);
		const int32 J1 = FMath::Min(J + 1, HalfCells * 2);
		const double GradX = (Heights[J * VC + I1] - Heights[J * VC + I0])
			/ FMath::Max((I1 - I0) * Cell, Cell);
		const double GradY = (Heights[J1 * VC + I] - Heights[J0 * VC + I])
			/ FMath::Max((J1 - J0) * Cell, Cell);
		GridNormals[Index] = FVector(-GradX, -GradY, 1.0).GetSafeNormal();
	});

	const int32 CellCount = (VC - 1) * (VC - 1);
	const int32 VertexCount = CellCount * 4;
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Colors;
	Vertices.Init(FVector::ZeroVector, VertexCount);
	Normals.Init(FVector::UpVector, VertexCount);
	UVs.Init(FVector2D::ZeroVector, VertexCount);
	Colors.Init(FLinearColor::Black, VertexCount);
	Triangles.Init(0, CellCount * 6);

	ParallelFor(CellCount, [this, &Vertices, &Triangles, &Normals, &UVs, &Colors,
		&Heights, &GridNormals, &Center, VC, HalfCells, Cell, LocalWaterLevel,
		InnerRadiusM, FocusX, FocusY](int32 CellIndex)
	{
		const int32 J = CellIndex / (VC - 1);
		const int32 I = CellIndex - J * (VC - 1);
		const double CenterLocalX = Center.X + (I - HalfCells + 0.5) * Cell;
		const double CenterLocalY = Center.Y + (J - HalfCells + 0.5) * Cell;
		if (InnerRadiusM > 0.0
			&& FMath::Square(CenterLocalX - FocusX) + FMath::Square(CenterLocalY - FocusY)
				< InnerRadiusM * InnerRadiusM)
		{
			return;
		}

		const int32 V00 = J * VC + I;
		const int32 V10 = V00 + 1;
		const int32 V01 = V00 + VC;
		const int32 V11 = V01 + 1;

		const double H00 = Heights[V00];
		const double H10 = Heights[V10];
		const double H01 = Heights[V01];
		const double H11 = Heights[V11];
		const double Height = 0.25 * (H00 + H10 + H01 + H11);
		const double DX = ((H10 + H11) - (H00 + H01)) * 0.5 / Cell;
		const double DY = ((H01 + H11) - (H00 + H10)) * 0.5 / Cell;
		const double Slope = 1.0 - 1.0 / FMath::Sqrt(1.0 + DX * DX + DY * DY);

		const FVector Dir = LocalToPlanetDir(CenterLocalX, CenterLocalY);
		const double PlanetElevationAboveSeaM = GetPlanetElevationAboveSea(Dir);
		double TempC = LocalTempC;
		double Moisture = LocalMoisture;
		if (PlanetGeography && PlanetGeography->IsInitialized())
		{
			PlanetGeography->EvalClimate(
				Dir, PlanetElevationAboveSeaM, TempC, Moisture);
		}
		const ECosmLocalBiomeKind LocalBiome = ClassifyLocalBiome(
			TempC, Moisture, PlanetElevationAboveSeaM);

		FCosmHydrologySample Hydro;
		const bool bInlandWater = Cell <= 165.0
			&& SampleHydrology(CenterLocalX, CenterLocalY, Hydro)
			&& Hydro.bWater
			&& !Hydro.bRiver;
		const ECosmLocalTerrain Terrain = bInlandWater
			? ECosmLocalTerrain::Water
			: SelectTerrainType(
				LocalBiome, Height, Slope, TempC, Moisture, LocalWaterLevel,
				PlanetElevationAboveSeaM);

		FCosmLocalTile Tile;
		Tile.Terrain = Terrain;
		Tile.BiomeKind = LocalBiome;
		Tile.bWater = bInlandWater;
		Tile.bRiver = bInlandWater && Hydro.bRiver;
		Tile.bLake = bInlandWater && Hydro.bLake;
		const double Shade = 1.0;
		FLinearColor BaseColor = GetTileRenderColor(Tile);
		if (PlanetDefinition)
		{
			const CosmPlanetVisual::FCosmSurfaceColor Pqs =
				CosmPlanetVisual::ResolveSurfaceColor(
					*PlanetDefinition, Dir, PlanetElevationAboveSeaM, Slope,
					PlanetGeography.Get());
			if (!bInlandWater && !Pqs.bWater)
			{
				BaseColor = Pqs.Color;
			}
		}
		const FLinearColor Color = ClampColor(FLinearColor(
			BaseColor.R * static_cast<float>(Shade),
			BaseColor.G * static_cast<float>(Shade),
			BaseColor.B * static_cast<float>(Shade),
			1.0f));
		FLinearColor TileColor = Color;
		if (!bInlandWater)
		{
			const double RiverCoverage = GetRiverCoverageAt(
				CenterLocalX, CenterLocalY, Cell);
			if (RiverCoverage > 0.01)
			{
				const float Strength = static_cast<float>(RiverCoverage
					* (Cell <= 40.0 ? 0.85 : (Cell <= 160.0 ? 0.65 : 0.35)));
				TileColor = FMath::Lerp(
					TileColor, FLinearColor(0.02f, 0.28f, 0.40f, 1.0f), Strength);
			}
		}

		const double WaterZ = bInlandWater
			? (Hydro.WaterSurfaceM - GetCurvatureDropM(CenterLocalX, CenterLocalY)) * 100.0
			: 0.0;
		const int32 NormalIdx[4] = { V00, V10, V01, V11 };

		// Per-vertex palette for the high-detail chunk: the old per-cell color
		// made 5 m tiles read as flat blocks and popped against the smooth PQS
		// mesh. Sample the same PQS surface palette at each corner, keeping the
		// local river overlay, so the 28 km handoff changes resolution rather
		// than colour language.
		FLinearColor CornerColors[4] = { TileColor, TileColor, TileColor, TileColor };
		if (PlanetDefinition && !bInlandWater)
		{
			const int32 GridIC[4] = { I, I + 1, I, I + 1 };
			const int32 GridJC[4] = { J, J, J + 1, J + 1 };
			for (int32 Corner = 0; Corner < 4; ++Corner)
			{
				const double CornerX = Center.X
					+ (GridIC[Corner] - HalfCells) * Cell;
				const double CornerY = Center.Y
					+ (GridJC[Corner] - HalfCells) * Cell;
				const FVector CornerDir = LocalToPlanetDir(CornerX, CornerY);
				const double CornerElev = GetPlanetElevationAboveSea(CornerDir);
				const FVector CornerNormal = GridNormals[NormalIdx[Corner]].GetSafeNormal();
				const double CornerSlope = FMath::Clamp(
					1.0 - FVector::DotProduct(CornerNormal, FVector::UpVector), 0.0, 1.0);
				const CosmPlanetVisual::FCosmSurfaceColor PqsCorner =
					CosmPlanetVisual::ResolveSurfaceColor(
						*PlanetDefinition, CornerDir, CornerElev, CornerSlope,
						PlanetGeography.Get());
				FLinearColor C = PqsCorner.bWater ? TileColor : PqsCorner.Color;
				const double RiverCoverage = GetRiverCoverageAt(CornerX, CornerY, Cell);
				if (RiverCoverage > 0.01)
				{
					const float Strength = static_cast<float>(RiverCoverage
						* (Cell <= 40.0 ? 0.85 : (Cell <= 160.0 ? 0.65 : 0.35)));
					C = FMath::Lerp(C, FLinearColor(0.02f, 0.28f, 0.40f, 1.0f), Strength);
				}
				CornerColors[Corner] = ClampColor(C);
			}
		}

		const int32 Base = CellIndex * 4;
		const int32 GridI[4] = { I, I + 1, I, I + 1 };
		const int32 GridJ[4] = { J, J, J + 1, J + 1 };
		const double GridH[4] = { H00, H10, H01, H11 };
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			const int32 GI = GridI[Corner];
			const int32 GJ = GridJ[Corner];
			Vertices[Base + Corner] = FVector(
				(GI - HalfCells) * Cell * 100.0,
				(GJ - HalfCells) * Cell * 100.0,
				bInlandWater ? WaterZ : GridH[Corner] * 100.0);
			Normals[Base + Corner] = bInlandWater
				? FVector::UpVector : GridNormals[NormalIdx[Corner]];
			UVs[Base + Corner] = FVector2D(
				static_cast<double>(GI) / (VC - 1),
				static_cast<double>(GJ) / (VC - 1));
			Colors[Base + Corner] = CornerColors[Corner];
		}

		const int32 TriBase = CellIndex * 6;
		Triangles[TriBase + 0] = Base + 0;
		Triangles[TriBase + 1] = Base + 1;
		Triangles[TriBase + 2] = Base + 2;

		Triangles[TriBase + 3] = Base + 1;
		Triangles[TriBase + 4] = Base + 3;
		Triangles[TriBase + 5] = Base + 2;
	});

	// Far boundary skirt: prevents seeing under the ring's horizon patch.
	TArray<FVector> PerimeterCm;
	PerimeterCm.Reserve(8 * HalfCells);
	for (int32 I = 0; I < VC - 1; ++I)
	{
		PerimeterCm.Add(FVector(
			(I - HalfCells) * Cell * 100.0, -HalfCells * Cell * 100.0,
			Heights[0 * VC + I] * 100.0));
	}
	for (int32 J = 0; J < VC - 1; ++J)
	{
		PerimeterCm.Add(FVector(
			HalfCells * Cell * 100.0, (J - HalfCells) * Cell * 100.0,
			Heights[J * VC + (VC - 1)] * 100.0));
	}
	for (int32 I = VC - 1; I > 0; --I)
	{
		PerimeterCm.Add(FVector(
			(I - HalfCells) * Cell * 100.0, HalfCells * Cell * 100.0,
			Heights[(VC - 1) * VC + I] * 100.0));
	}
	for (int32 J = VC - 1; J > 0; --J)
	{
		PerimeterCm.Add(FVector(
			-HalfCells * Cell * 100.0, (J - HalfCells) * Cell * 100.0,
			Heights[J * VC + 0] * 100.0));
	}

	// The outermost ring is the visible horizon edge. Its skirt must drop all
	// the way to (and below) the water table so the highland is a solid cliff
	// instead of a floating plateau with a gap underneath.
	double SkirtDepthCm = LowMeshSkirtDepthM * 100.0;
	if (RingIndex == LodRings.Num() - 1)
	{
		double MaxPerimeterHeightCm = -1.0e9;
		double MinPerimeterWaterCm = 1.0e9;
		for (const FVector& PerimeterPoint : PerimeterCm)
		{
			MaxPerimeterHeightCm = FMath::Max(MaxPerimeterHeightCm, PerimeterPoint.Z);

			const double GlobalLocalX = Center.X + PerimeterPoint.X / 100.0;
			const double GlobalLocalY = Center.Y + PerimeterPoint.Y / 100.0;
			const double WaterZ = LocalWaterLevel
				- GetCurvatureDropM(GlobalLocalX, GlobalLocalY);
			MinPerimeterWaterCm = FMath::Min(MinPerimeterWaterCm, WaterZ * 100.0);
		}
		const double SkirtBottomCm = MinPerimeterWaterCm - 20000.0;   // 200 m below the lowest water
		SkirtDepthCm = FMath::Max(SkirtDepthCm, MaxPerimeterHeightCm - SkirtBottomCm);
	}

	AddVerticalSkirt(
		PerimeterCm,
		SkirtDepthCm,
		FLinearColor(0.20f, 0.20f, 0.19f, 1.0f),
		Vertices, Triangles, Normals, UVs, Colors);

	Mesh->ClearAllMeshSections();
	Mesh->SetRelativeLocation(FVector(Center.X * 100.0, Center.Y * 100.0, 0.0));
	Mesh->CreateMeshSection_LinearColor(
		0, Vertices, Triangles, Normals, UVs, Colors, TArray<FProcMeshTangent>(), false);
	if (UMaterialInterface* Material = CosmPlanetVisual::ResolveSurfaceMaterial(nullptr))
	{
		Mesh->SetMaterial(0, Material);
	}

	// Swap only after the replacement is complete. The previous ring stays
	// visible throughout the build, so there is no empty/partial frame.
	UProceduralMeshComponent* OldMesh = Ring.Mesh.Get();
	if (OldMesh != Mesh)
	{
		Ring.Mesh = Mesh;
		Ring.MeshSpare = OldMesh;
		if (OldMesh)
		{
			OldMesh->SetVisibility(false, true);
		}
	}
	Mesh->SetVisibility(bSurfaceVisible && !bDebugHideRings, true);

	Ring.BuiltCenter = Center;
	Ring.TriangleCount = Triangles.Num() / 3;
	Ring.bBuilt = true;
	Ring.LastBuildTime = Now;
	Ring.RadiusM = RadiusM;

	UE_LOG(LogTemp, Display,
		TEXT("CosmSurface: LOD%d %s center=(%.0f,%.0f) cell=%.0f m radius=%.1f km tris=%d"),
		RingIndex, *GetObserverModeName(), Center.X, Center.Y, Cell,
		RadiusM / 1000.0, Ring.TriangleCount);
}

void ACosmLocalMapActor::RebuildWaterPlane(const FVector2D& CenterM, double RadiusM)
{
	if (WaterLevelM < -1.0e8)
	{
		// Airless/regolith worlds have no water table at all.
		if (WaterMesh)
		{
			WaterMesh->ClearAllMeshSections();
			WaterMesh->SetVisibility(false, true);
		}
		return;
	}

	// The ocean follows the same spherical curvature as the terrain. A flat
	// quad would reappear as a hard water edge at the horizon.
	const double SafeRadiusM = FMath::Max(RadiusM, 1.0);
	constexpr int32 Steps = 64;
	const int32 VC = Steps + 1;
	const double StepM = (2.0 * SafeRadiusM) / Steps;
	const double BaseWaterZ = WaterLevelM + 0.02;

	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Colors;
	Vertices.Reserve(VC * VC);
	Normals.Reserve(VC * VC);
	UVs.Reserve(VC * VC);
	Colors.Reserve(VC * VC);
	Triangles.Reserve(Steps * Steps * 6);

	FLinearColor WaterColor = LocalOceanColor;
	if (BiomeKind == ECosmLocalBiomeKind::Ice)
	{
		WaterColor = FMath::Lerp(
			LocalOceanColor, FLinearColor(0.52f, 0.68f, 0.82f, 1.0f), 0.65f);
	}

	for (int32 J = 0; J <= Steps; ++J)
	{
		for (int32 I = 0; I <= Steps; ++I)
		{
			const double LocalX = CenterM.X - SafeRadiusM + I * StepM;
			const double LocalY = CenterM.Y - SafeRadiusM + J * StepM;
			const double Z = BaseWaterZ - GetCurvatureDropM(LocalX, LocalY);
			Vertices.Add(FVector(
				(LocalX - CenterM.X) * 100.0,
				(LocalY - CenterM.Y) * 100.0,
				Z * 100.0));
			Normals.Add(FVector::UpVector);
			UVs.Add(FVector2D(
				static_cast<double>(I) / Steps,
				static_cast<double>(J) / Steps));
			Colors.Add(WaterColor);
		}
	}

	for (int32 J = 0; J < Steps; ++J)
	{
		for (int32 I = 0; I < Steps; ++I)
		{
			const int32 V00 = J * VC + I;
			const int32 V10 = V00 + 1;
			const int32 V01 = V00 + VC;
			const int32 V11 = V01 + 1;

			Triangles.Add(V00);
			Triangles.Add(V10);
			Triangles.Add(V01);

			Triangles.Add(V10);
			Triangles.Add(V11);
			Triangles.Add(V01);
		}
	}

	WaterMesh->ClearAllMeshSections();
	WaterMesh->SetRelativeLocation(FVector(CenterM.X * 100.0, CenterM.Y * 100.0, 0.0));
	WaterMesh->CreateMeshSection_LinearColor(
		0, Vertices, Triangles, Normals, UVs, Colors, TArray<FProcMeshTangent>(), false);
	// Use the normal depth-tested lit vertex-color material. The engine's
	// "ColorOnly" view-mode material used previously can draw over the terrain
	// and vessel, turning the whole landing view into a flat ocean-coloured
	// wall.
	if (UMaterialInterface* Material = CosmPlanetVisual::ResolveSurfaceMaterial(nullptr))
	{
		WaterMesh->SetMaterial(0, Material);
	}
	WaterMesh->SetCastShadow(false);
	WaterMesh->SetVisibility(bSurfaceVisible && !bDebugHideWater, true);
}

void ACosmLocalMapActor::ClassifyTile(int32 TileX, int32 TileY, FCosmLocalTile& OutTile) const
{
	const double MinX = TileX * TileSizeM;
	const double MinY = TileY * TileSizeM;
	const double MaxX = MinX + TileSizeM;
	const double MaxY = MinY + TileSizeM;

	const double H00 = SampleHeightMeters(MinX, MinY);
	const double H10 = SampleHeightMeters(MaxX, MinY);
	const double H01 = SampleHeightMeters(MinX, MaxY);
	const double H11 = SampleHeightMeters(MaxX, MaxY);
	ClassifyTileFromHeights(TileX, TileY, H00, H10, H01, H11, OutTile);
}

void ACosmLocalMapActor::ClassifyTileFromHeights(
	int32 TileX,
	int32 TileY,
	double H00,
	double H10,
	double H01,
	double H11,
	FCosmLocalTile& OutTile) const
{
	const double Height = 0.25 * (H00 + H10 + H01 + H11);
	const double DX = ((H10 + H11) - (H00 + H01)) * 0.5 / TileSizeM;
	const double DY = ((H01 + H11) - (H00 + H10)) * 0.5 / TileSizeM;
	const double Slope = 1.0 - 1.0 / FMath::Sqrt(1.0 + DX * DX + DY * DY);

	const double LocalX = (TileX + 0.5) * TileSizeM;
	const double LocalY = (TileY + 0.5) * TileSizeM;
	const FVector Dir = LocalToPlanetDir(LocalX, LocalY);
	const double PlanetElevationAboveSeaM = GetPlanetElevationAboveSea(Dir);

	double TileTempC = LocalTempC;
	double TileMoisture = LocalMoisture;
	if (PlanetGeography && PlanetGeography->IsInitialized())
	{
		PlanetGeography->EvalClimate(
			Dir, PlanetElevationAboveSeaM, TileTempC, TileMoisture);
	}

	const ECosmLocalBiomeKind LocalBiome = ClassifyLocalBiome(
		TileTempC, TileMoisture, PlanetElevationAboveSeaM);

	OutTile.HeightM = Height;
	OutTile.BiomeKind = LocalBiome;
	OutTile.bWater = Height < WaterLevelM;
	OutTile.bRiver = false;
	OutTile.bLake = false;
	OutTile.Terrain = SelectTerrainType(
		LocalBiome, Height, Slope, TileTempC, TileMoisture, WaterLevelM,
		PlanetElevationAboveSeaM);

	// Erosion/hydrology: inland rivers and lakes override the terrain type and
	// report the water surface height (the geometry is lifted in the mesh pass).
	FCosmHydrologySample Hydro;
	if (SampleHydrology(LocalX, LocalY, Hydro) && Hydro.bWater)
	{
		OutTile.bWater = true;
		OutTile.bRiver = Hydro.bRiver;
		OutTile.bLake = Hydro.bLake;
		OutTile.HeightM = Hydro.WaterSurfaceM - GetCurvatureDropM(LocalX, LocalY);
		OutTile.Terrain = ECosmLocalTerrain::Water;
	}

	// Soil depth / exposed bedrock. Deep soil on gentle, wet, temperate lowland;
	// thin or absent on steep, cold, arid or high ground.
	const double SoilNoise = UCosmNoiseStackDef::FBM3(
		FVector(LocalX * 0.021, LocalY * 0.021, 7.7), 3, 2.0, 0.5, MapSeed + 913);
	const double TempFactor = FMath::Clamp(
		1.0 - FMath::Abs(TileTempC - 16.0) / 28.0, 0.0, 1.0);
	const double SlopeFactor = FMath::Clamp(1.0 - Slope / 0.48, 0.0, 1.0);
	const double WetFactor = FMath::Clamp(TileMoisture * 1.15, 0.0, 1.0);
	const double AltFactor = FMath::Clamp(
		1.0 - PlanetElevationAboveSeaM / 4800.0, 0.05, 1.0);
	double SoilDepth = (0.35 + 2.8 * SlopeFactor * WetFactor * TempFactor * AltFactor)
		* (0.80 + 0.40 * (SoilNoise * 0.5 + 0.5));
	if (OutTile.Terrain == ECosmLocalTerrain::Water)
	{
		SoilDepth = 0.0;
	}
	else if (OutTile.Terrain == ECosmLocalTerrain::Rock ||
		OutTile.Terrain == ECosmLocalTerrain::Snow)
	{
		SoilDepth *= 0.18;
	}
	OutTile.SoilDepthM = FMath::Clamp(SoilDepth, 0.0, 4.0);
	OutTile.Rockiness = FMath::Clamp(
		1.0 - OutTile.SoilDepthM / 1.1, 0.0, 1.0);

	const uint32 TileHash = HashCombine(
		GetTypeHash(MapSeed),
		HashCombine(
			GetTypeHash(static_cast<uint32>(TileX) * 73856093u),
			GetTypeHash(static_cast<uint32>(TileY) * 19349663u)));
	const double BedrockRoll = static_cast<double>(
		(TileHash >> 16) & 0xffffu) / 65535.0;
	if (OutTile.Terrain == ECosmLocalTerrain::Water)
	{
		OutTile.Bedrock = FName(TEXT("Seabed"));
	}
	else if (LocalBiome == ECosmLocalBiomeKind::Volcanic ||
		(PlanetElevationAboveSeaM > 6000.0 && BedrockRoll > 0.5))
	{
		OutTile.Bedrock = FName(TEXT("Basalt"));
	}
	else if (LocalBiome == ECosmLocalBiomeKind::Desert)
	{
		OutTile.Bedrock = BedrockRoll > 0.5
			? FName(TEXT("Sandstone")) : FName(TEXT("Limestone"));
	}
	else if (Slope > 0.45 || PlanetElevationAboveSeaM > 4200.0)
	{
		OutTile.Bedrock = BedrockRoll > 0.5
			? FName(TEXT("Granite")) : FName(TEXT("Basalt"));
	}
	else
	{
		OutTile.Bedrock = BedrockRoll > 0.66 ? FName(TEXT("Limestone"))
			: (BedrockRoll > 0.33 ? FName(TEXT("Sedimentary"))
				: FName(TEXT("Granite")));
	}

	double Fertility = 0.0;
	switch (OutTile.Terrain)
	{
	case ECosmLocalTerrain::Water: Fertility = 0.0; break;
	case ECosmLocalTerrain::Sand: Fertility = 0.08; break;
	case ECosmLocalTerrain::Soil: Fertility = 0.55; break;
	case ECosmLocalTerrain::Grass: Fertility = 0.78; break;
	case ECosmLocalTerrain::Forest: Fertility = 0.90; break;
	case ECosmLocalTerrain::Rock: Fertility = 0.05; break;
	case ECosmLocalTerrain::Snow: Fertility = 0.0; break;
	}
	const double SoilFertility = FMath::Clamp(0.35 + 0.65 * (OutTile.SoilDepthM / 1.5), 0.0, 1.0);
	OutTile.Fertility = FMath::Clamp(
		Fertility
		* (0.75 + 0.5 * TileMoisture)
		* SoilFertility
		* (1.0 - 0.60 * OutTile.Rockiness),
		0.0, 1.0);

	const double Roll = static_cast<double>(TileHash & 0xffffu) / 65535.0;
	OutTile.Resource = NAME_None;
	switch (OutTile.Terrain)
	{
	case ECosmLocalTerrain::Water:
		OutTile.Resource = OutTile.bLake
			? FName(TEXT("FreshWater")) : FName(TEXT("Water"));
		break;
	case ECosmLocalTerrain::Sand:
		break;
	case ECosmLocalTerrain::Soil:
	case ECosmLocalTerrain::Grass:
		if (Roll < 0.24 && OutTile.SoilDepthM > 0.7)
		{
			OutTile.Resource = FName(TEXT("FertileSoil"));
		}
		break;
	case ECosmLocalTerrain::Forest:
		OutTile.Resource = Roll < 0.68 ? FName(TEXT("Timber")) : FName(TEXT("FertileSoil"));
		break;
	case ECosmLocalTerrain::Rock:
		OutTile.Resource = Roll < 0.12
			&& (OutTile.Bedrock == FName(TEXT("Granite"))
				|| OutTile.Bedrock == FName(TEXT("Basalt")))
			? FName(TEXT("Ore")) : FName(TEXT("Stone"));
		break;
	case ECosmLocalTerrain::Snow:
		OutTile.Resource = FName(TEXT("Ice"));
		break;
	}
}

FLinearColor ACosmLocalMapActor::GetTerrainColor(ECosmLocalTerrain Terrain) const
{
	switch (Terrain)
	{
	case ECosmLocalTerrain::Water: return LocalOceanColor;
	case ECosmLocalTerrain::Sand: return FLinearColor(0.660f, 0.560f, 0.360f, 1.0f);
	case ECosmLocalTerrain::Soil: return FLinearColor(0.300f, 0.220f, 0.140f, 1.0f);
	case ECosmLocalTerrain::Grass: return FLinearColor(0.220f, 0.440f, 0.160f, 1.0f);
	case ECosmLocalTerrain::Forest: return FLinearColor(0.100f, 0.260f, 0.090f, 1.0f);
	case ECosmLocalTerrain::Rock: return FLinearColor(0.270f, 0.260f, 0.240f, 1.0f);
	case ECosmLocalTerrain::Snow: return FLinearColor(0.840f, 0.890f, 0.940f, 1.0f);
	default: return FLinearColor(0.500f, 0.500f, 0.500f, 1.0f);
	}
}

FLinearColor ACosmLocalMapActor::GetTileRenderColor(const FCosmLocalTile& Tile) const
{
	FLinearColor Color = GetTerrainColor(Tile.Terrain);

	// Inland water reads as fresh/teal; the ocean keeps the planet ocean color.
	if (Tile.Terrain == ECosmLocalTerrain::Water && (Tile.bRiver || Tile.bLake))
	{
		Color = FMath::Lerp(
			Color, FLinearColor(0.02f, 0.30f, 0.42f, 1.0f), 0.70f);
	}

	if (Tile.BiomeKind == ECosmLocalBiomeKind::Ice && Tile.Terrain != ECosmLocalTerrain::Water)
	{
		Color = FMath::Lerp(Color, FLinearColor(0.84f, 0.89f, 0.94f, 1.0f), 0.55f);
	}
	else if (Tile.BiomeKind == ECosmLocalBiomeKind::Barren && Tile.Terrain != ECosmLocalTerrain::Water)
	{
		Color = FMath::Lerp(Color, FLinearColor(0.27f, 0.26f, 0.24f, 1.0f), 0.30f);
	}
	else if (Tile.BiomeKind == ECosmLocalBiomeKind::Volcanic && Tile.Terrain != ECosmLocalTerrain::Water)
	{
		Color = FMath::Lerp(Color, FLinearColor(0.30f, 0.10f, 0.06f, 1.0f), 0.25f);
	}
	else if (Tile.BiomeKind == ECosmLocalBiomeKind::Alpine && Tile.Terrain != ECosmLocalTerrain::Water)
	{
		Color = FMath::Lerp(Color, FLinearColor(0.38f, 0.36f, 0.33f, 1.0f), 0.25f);
	}

	if (Tile.Terrain != ECosmLocalTerrain::Water)
	{
		// Soil/bedrock shading: exposed bedrock on steep/high/arid ground, with
		// a darker organic soil layer on gentle, fertile lowland.
		FLinearColor BedrockColor(0.35f, 0.34f, 0.32f, 1.0f);
		if (Tile.Bedrock == FName(TEXT("Basalt")))
		{
			BedrockColor = FLinearColor(0.18f, 0.17f, 0.16f, 1.0f);
		}
		else if (Tile.Bedrock == FName(TEXT("Granite")))
		{
			BedrockColor = FLinearColor(0.33f, 0.32f, 0.30f, 1.0f);
		}
		else if (Tile.Bedrock == FName(TEXT("Sandstone")))
		{
			BedrockColor = FLinearColor(0.52f, 0.40f, 0.27f, 1.0f);
		}
		else if (Tile.Bedrock == FName(TEXT("Limestone")))
		{
			BedrockColor = FLinearColor(0.58f, 0.56f, 0.49f, 1.0f);
		}
		else if (Tile.Bedrock == FName(TEXT("Sedimentary")))
		{
			BedrockColor = FLinearColor(0.40f, 0.34f, 0.27f, 1.0f);
		}

		const float BedrockBlend = static_cast<float>(FMath::Clamp(
			Tile.Rockiness * 0.65 + (Tile.SoilDepthM < 0.4 ? 0.25 : 0.0), 0.0, 1.0));
		Color = FMath::Lerp(Color, BedrockColor, BedrockBlend);
		Color = FMath::Lerp(
			Color,
			Color * FLinearColor(0.92f, 0.96f, 0.90f, 1.0f),
			static_cast<float>(FMath::Clamp(Tile.SoilDepthM / 2.0, 0.0, 1.0)));
	}

	return ClampColor(Color);
}

FVector ACosmLocalMapActor::LocalToWorldCm(double LocalX, double LocalY, double LocalZ) const
{
	return GetActorTransform().TransformPosition(
		FVector(LocalX, LocalY, LocalZ) * 100.0);
}

FVector ACosmLocalMapActor::WorldCmToLocal(const FVector& WorldCm) const
{
	return GetActorTransform().InverseTransformPosition(WorldCm) / 100.0;
}

FVector ACosmLocalMapActor::ToBodyVector(const FVector& LocalVector) const
{
	return FrameEast * LocalVector.X + FrameNorth * LocalVector.Y + FrameDir * LocalVector.Z;
}

FVector ACosmLocalMapActor::ToTileVector(const FVector& BodyVector) const
{
	return FVector(BodyVector | FrameEast, BodyVector | FrameNorth, BodyVector | FrameDir);
}

FVector ACosmLocalMapActor::ToBodyPositionM(const FVector& LocalPositionM) const
{
	return FrameDir * (PlanetRadiusM + LocalBaseElevationM) + ToBodyVector(LocalPositionM);
}

FVector ACosmLocalMapActor::ToTilePositionM(const FVector& BodyPositionM) const
{
	return ToTileVector(BodyPositionM - FrameDir * (PlanetRadiusM + LocalBaseElevationM));
}

double ACosmLocalMapActor::GetSurfaceHeightLocal(double LocalX, double LocalY) const
{
	const double SafeTileSize = FMath::Max(TileSizeM, 1.0);
	const double GridX = LocalX / SafeTileSize;
	const double GridY = LocalY / SafeTileSize;
	const int32 I0 = FMath::FloorToInt32(GridX);
	const int32 J0 = FMath::FloorToInt32(GridY);
	const double TX = FMath::Clamp(GridX - I0, 0.0, 1.0);
	const double TY = FMath::Clamp(GridY - J0, 0.0, 1.0);
	const double X0 = I0 * SafeTileSize;
	const double Y0 = J0 * SafeTileSize;
	const double X1 = X0 + SafeTileSize;
	const double Y1 = Y0 + SafeTileSize;

	const double H00 = SampleHeightMeters(X0, Y0);
	const double H10 = SampleHeightMeters(X1, Y0);
	const double H01 = SampleHeightMeters(X0, Y1);
	const double H11 = SampleHeightMeters(X1, Y1);

	const double H0 = FMath::Lerp(H00, H10, TX);
	const double H1 = FMath::Lerp(H01, H11, TX);
	return FMath::Lerp(H0, H1, TY);
}

void ACosmLocalMapActor::SetSurfaceVisible(bool bVisible)
{
	bSurfaceVisible = bVisible;
	for (FCosmLodRing& Ring : LodRings)
	{
		if (Ring.Mesh)
		{
			Ring.Mesh->SetVisibility(bVisible && !bDebugHideRings, true);
		}
		if (Ring.MeshSpare)
		{
			Ring.MeshSpare->SetVisibility(false, true);
		}
	}
	for (TPair<int64, FCosmSurfaceChunkEntry>& Pair : HighChunks)
	{
		if (Pair.Value.Mesh)
		{
			Pair.Value.Mesh->SetVisibility(bVisible, true);
		}
	}
	if (WaterMesh)
	{
		WaterMesh->SetVisibility(bVisible && !bDebugHideWater, true);
	}
}

bool ACosmLocalMapActor::IsHighDetailReady(const FVector2D& LocalM, int32 RingChunks) const
{
	for (const FCosmLodRing& Ring : LodRings)
	{
		if (Ring.CellM > 0.0 && Ring.RadiusM > 0.0 && !Ring.bBuilt)
		{
			return false;
		}
	}

	const FIntPoint Center = WorldToChunk(LocalM);
	const int32 Range = FMath::Max(0, RingChunks);
	for (int32 DY = -Range; DY <= Range; ++DY)
	{
		for (int32 DX = -Range; DX <= Range; ++DX)
		{
			const FIntPoint Coord(Center.X + DX, Center.Y + DY);
			const FCosmSurfaceChunkEntry* Entry =
				HighChunks.Find(PackChunkKey(Coord));
			if (!Entry || !Entry->bBuilt || !Entry->Mesh)
			{
				return false;
			}
		}
	}
	return true;
}

bool ACosmLocalMapActor::GetTileAtLocal(double LocalX, double LocalY, FCosmLocalTile& OutTile) const
{
	int32 TileX = 0;
	int32 TileY = 0;
	return GetTileAtLocal(LocalX, LocalY, TileX, TileY, OutTile);
}

bool ACosmLocalMapActor::GetTileAtLocal(
	double LocalX, double LocalY, int32& OutTileX, int32& OutTileY, FCosmLocalTile& OutTile) const
{
	if (!FMath::IsFinite(LocalX) || !FMath::IsFinite(LocalY) || TileSizeM <= 0.0)
	{
		return false;
	}

	const FIntPoint Tile = WorldToTile(FVector2D(LocalX, LocalY));
	OutTileX = Tile.X;
	OutTileY = Tile.Y;
	ClassifyTile(OutTileX, OutTileY, OutTile);
	return true;
}

FVector2D ACosmLocalMapActor::FindSpawnLocal() const
{
	// Spiral out from the landing point for a dry, walkable tile. The map is
	// centered on the large tile center, so start at the landing offset.
	const FIntPoint BaseTile = WorldToTile(LandingPointLocalM);
	for (int32 Ring = 0; Ring <= 128; ++Ring)
	{
		for (int32 DY = -Ring; DY <= Ring; ++DY)
		{
			for (int32 DX = -Ring; DX <= Ring; ++DX)
			{
				if (Ring > 0 && FMath::Abs(DX) != Ring && FMath::Abs(DY) != Ring)
				{
					continue;
				}

				const double LocalX = (BaseTile.X + DX + 0.5) * TileSizeM;
				const double LocalY = (BaseTile.Y + DY + 0.5) * TileSizeM;
				FCosmLocalTile Tile;
				if (GetTileAtLocal(LocalX, LocalY, Tile) &&
					!Tile.bWater &&
					Tile.HeightM > WaterLevelM + 0.4)
				{
					if (Tile.Terrain != ECosmLocalTerrain::Rock || Ring > 8)
					{
						return FVector2D(LocalX, LocalY);
					}
				}
			}
		}
	}

	return LandingPointLocalM;
}

void ACosmLocalMapActor::EnterMap(APlayerController* PC)
{
	COSM_ARCH_SCOPE_CAT(TEXT("EnterMap"), TEXT("Surface"));
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	ACosmSurfaceCharacter* Found = PC ? Cast<ACosmSurfaceCharacter>(PC->GetPawn()) : nullptr;
	if (!Found)
	{
		for (TActorIterator<ACosmSurfaceCharacter> It(World); It; ++It)
		{
			Found = *It;
			break;
		}
	}

	if (!Found)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Found = World->SpawnActor<ACosmSurfaceCharacter>(
			ACosmSurfaceCharacter::StaticClass(), FTransform::Identity, SpawnParams);
		if (Found && PC)
		{
			PC->Possess(Found);
		}
	}

	Character = Found;
	if (Character)
	{
		const FVector2D Spawn = FindSpawnLocal();
		const double Height = GetGroundZLocal(Spawn.X, Spawn.Y);
		Character->SetActorLocation(LocalToWorldCm(Spawn.X, Spawn.Y, Height + 1.0));
		StreamingFocus = Character;
		FocusLocalM = Spawn;
		FocusChunk = WorldToChunk(Spawn);
		bHasFocusChunk = true;

		// Prime the immediate 3x3 chunks synchronously so the first frame the
		// player sees is already full-detail; the rest streams in.
		for (int32 DY = -1; DY <= 1; ++DY)
		{
			for (int32 DX = -1; DX <= 1; ++DX)
			{
				BuildHighChunk(FocusChunk + FIntPoint(DX, DY));
			}
		}

		if (PC)
		{
			// Look along the local tangent frame, slightly downward. A fixed
			// world-space FRotator(-18,45,0) pointed at the sky on landing
			// sites whose local up was not world +Z.
			const FVector LocalUp = GetActorUpVector().GetSafeNormal();
			const FVector LocalForward = GetActorForwardVector().GetSafeNormal();
			const FVector LookDir = (LocalForward * 0.94
				- LocalUp * 0.34).GetSafeNormal();
			PC->SetControlRotation(
				FRotationMatrix::MakeFromXZ(LookDir, LocalUp).Rotator());
		}

		const FIntPoint SpawnTile = WorldToTile(Spawn);
		UE_LOG(LogTemp, Display,
			TEXT("CosmSurface: player entered seamless tile world at tile (%d,%d) local=(%.0f,%.0f) primedHigh=%d"),
			SpawnTile.X, SpawnTile.Y, Spawn.X, Spawn.Y, HighChunks.Num());
	}

	bMapActive = true;
}

void ACosmLocalMapActor::ExitMap()
{
	COSM_ARCH_SCOPE_CAT(TEXT("ExitMap"), TEXT("Surface"));
	bMapActive = false;
	Character = nullptr;
	StreamingFocus = nullptr;
}


