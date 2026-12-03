#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmSessionSubsystem.h"
#include "CosmHydrology.h"
#include "CosmLocalMapActor.generated.h"

class UProceduralMeshComponent;
class USceneComponent;
class UCosmPlanetGeography;
class UPlanetDefinition;
class UCosmTerrainSampler;
class ACosmSurfaceCharacter;
class APlayerController;

/** RimWorld-style local surface tile types. */
UENUM(BlueprintType)
enum class ECosmLocalTerrain : uint8
{
	Water,
	Sand,
	Soil,
	Grass,
	Forest,
	Rock,
	Snow
};

/** Internal palette family used by the local map generator. */
enum class ECosmLocalBiomeKind : uint8
{
	Grassland,
	Forest,
	Desert,
	Tundra,
	Ice,
	Alpine,
	Barren,
	Volcanic
};

/**
 * Streaming profile for the surface world.
 *
 * EVA is a tight on-foot profile (small high-detail square, low-LOD out to a
 * few km). Vessel is an atmospheric flight profile: a wider high-detail square
 * and a much farther low-LOD horizon. The active pawn type selects the profile.
 */
UENUM(BlueprintType)
enum class ECosmSurfaceObserverMode : uint8
{
	Eva,
	Vessel
};

/** One tile of the local surface map. */
USTRUCT(BlueprintType)
struct FCosmLocalTile
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "LocalMap")
	ECosmLocalTerrain Terrain = ECosmLocalTerrain::Grass;

	/** Biome family at this tile (from the planet-scale climate field). */
	ECosmLocalBiomeKind BiomeKind = ECosmLocalBiomeKind::Grassland;

	/** Tile height above the local water level (m). */
	UPROPERTY(BlueprintReadOnly, Category = "LocalMap")
	double HeightM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LocalMap")
	double Fertility = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "LocalMap")
	bool bWater = false;

	/** e.g. Ore, Stone, Timber, FertileSoil, Water. */
	UPROPERTY(BlueprintReadOnly, Category = "LocalMap")
	FName Resource;

	/** Inland drainage: a river channel (flow accumulation above threshold). */
	UPROPERTY(BlueprintReadOnly, Category = "LocalMap|Hydrology")
	bool bRiver = false;

	/** Inland drainage: a filled lake basin. */
	UPROPERTY(BlueprintReadOnly, Category = "LocalMap|Hydrology")
	bool bLake = false;

	/** Soil thickness (m) above bedrock. */
	UPROPERTY(BlueprintReadOnly, Category = "LocalMap|Soil")
	double SoilDepthM = 0.0;

	/** 0..1 exposed bedrock fraction (steep/high/arid terrain). */
	UPROPERTY(BlueprintReadOnly, Category = "LocalMap|Soil")
	double Rockiness = 0.0;

	/** Bedrock family, e.g. Granite/Basalt/Sandstone/Sedimentary/Limestone. */
	UPROPERTY(BlueprintReadOnly, Category = "LocalMap|Soil")
	FName Bedrock = NAME_None;
};

/** One streamed high-detail chunk (full per-tile mesh). */
USTRUCT()
struct FCosmSurfaceChunkEntry
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Mesh = nullptr;

	FIntPoint Coord = FIntPoint::ZeroValue;
	bool bBuilt = false;
};

/** One coarse LOD ring configuration (Distant-Horizons-style). */
USTRUCT(BlueprintType)
struct FCosmLodRingConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "LOD")
	double RadiusM = 0.0;

	UPROPERTY(EditAnywhere, Category = "LOD")
	double CellM = 0.0;

	UPROPERTY(EditAnywhere, Category = "LOD")
	double SnapM = 0.0;

	/** Push this ring below the next-finer ring to avoid z-fighting. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	double BiasM = 0.0;
};

/** Runtime state of one LOD ring mesh. */
USTRUCT()
struct FCosmLodRing
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Mesh = nullptr;

	/** Hidden staging mesh: the new ring is fully built here before the swap,
	 *  so the old ring never disappears mid-rebuild. */
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> MeshSpare = nullptr;

	double RadiusM = 0.0;
	double CellM = 0.0;
	double SnapM = 0.0;
	double BiasM = 0.0;
	/** Inner hole; the next-finer ring/high chunks own this area. */
	double InnerRadiusM = 0.0;
	FVector2D BuiltCenter = FVector2D::ZeroVector;
	double LastBuildTime = -1000.0;
	int32 TriangleCount = 0;
	bool bBuilt = false;
};

/**
 * Seamless RimWorld-style tile world for the separate surface layer.
 *
 * The map is no longer a fixed 96x96 island. It is an effectively infinite
 * heightfield generated from the landing record: every tile is a pure function
 * of (planet seed, landing direction seed, global tile X/Y). Chunks are streamed
 * around the active pawn, so the player can walk/fly across any distance with
 * no loading boundary or rock wall.
 *
 * Rendering has Distant-Horizons-style tiers:
 *  - High detail: per-tile quad chunks (5 m tiles) inside a state-dependent
 *    radius (EVA vs atmospheric vessel).
 *  - Three coarse LOD rings (near/mid/far), each a flat-shaded mesh rebuilt
 *    only when its snapped center moves. Each finer ring is drawn slightly
 *    above the next coarser one with skirts hiding the seams.
 *
 * Chunk heights are sampled from one global function, so chunk borders match
 * exactly. High chunks draw a downward skirt to hide the LOD transition; the
 * low mesh is biased slightly downward so it never z-fights the high chunks.
 */
UCLASS()
class COSMFOUNDRY_API ACosmLocalMapActor : public AActor
{
	GENERATED_BODY()

public:
	ACosmLocalMapActor();

	virtual void Tick(float DeltaSeconds) override;

	/** Generate world parameters from the cross-world landing record. */
	void BuildMap(
		const FCosmLandingSite& Site,
		const FVector& InAnchorWorldCm = FVector::ZeroVector,
		bool bDeferRings = false,
		bool bAlignToPlanetSeaLevel = false);

	/** Share the planet palette so the local tile matches the PQS/base world at the 8 km handoff. */
	void SetPlanetDefinition(const UPlanetDefinition* InDefinition)
	{
		PlanetDefinition = const_cast<UPlanetDefinition*>(InDefinition);
	}
	/** Optional authoritative height field (SurfaceProfile/ocean-sphere style).
	 *  When set, the local tile uses it instead of the legacy geography height. */
	void SetTerrainSampler(const UCosmTerrainSampler* InSampler)
	{
		TerrainSampler = const_cast<UCosmTerrainSampler*>(InSampler);
	}

	/** Possess the surface character and place it on a nearby land tile. */
	void EnterMap(APlayerController* PC);
	void ExitMap();

	bool IsMapActive() const { return bMapActive; }
	ACosmSurfaceCharacter* GetCharacter() const { return Character.Get(); }

	/** Explicit focus (usually the player pawn is picked automatically). */
	void SetStreamingFocus(AActor* InFocus) { StreamingFocus = InFocus; }
	AActor* GetStreamingFocus() const { return StreamingFocus.Get(); }

	void SetObserverMode(ECosmSurfaceObserverMode NewMode);
	ECosmSurfaceObserverMode GetObserverMode() const { return ObserverMode; }
	FString GetObserverModeName() const;

	const FString& GetPlanetName() const { return PlanetName; }
	const FString& GetBiomeName() const { return BiomeName; }
	const FString& GetTileName() const { return TileName; }
	double GetGravityMps2() const { return SurfaceGravity; }
	double GetWaterLevelM() const { return WaterLevelM; }
	int32 GetMapSeed() const { return MapSeed; }

	double GetLocalBaseElevationM() const { return LocalBaseElevationM; }
	double GetPlanetRadiusM() const { return PlanetRadiusM; }
	const FVector& GetLandingDirection() const { return LandingDir; }
	/** Planet-local direction for a point in the local tile coordinates. */
	FVector GetDirectionAtLocal(double LocalX, double LocalY) const
	{
		return LocalToPlanetDir(LocalX, LocalY);
	}
	const FVector& GetFrameCenterDirection() const { return FrameDir; }
	const FVector2D& GetLandingPointLocalM() const { return LandingPointLocalM; }
	const FVector& GetLandingEast() const { return FrameEast; }
	const FVector& GetLandingNorth() const { return FrameNorth; }

	double GetHighDetailRadiusM() const { return ActiveHighRadiusM; }

	/** Debug isolation: hide the backdrop LOD rings / water plane. */
	bool bDebugHideRings = false;
	bool bDebugHideWater = false;
	double GetLowDetailRadiusM() const { return ActiveLowRadiusM; }
	int32 GetHighChunkCount() const { return HighChunks.Num(); }
	int32 GetLowTriangleCount() const
	{
		int32 Sum = 0;
		for (const FCosmLodRing& Ring : LodRings)
		{
			Sum += Ring.TriangleCount;
		}
		return Sum;
	}
	FIntPoint GetFocusChunk() const { return FocusChunk; }

	FVector LocalToWorldCm(double LocalX, double LocalY, double LocalZ) const;
	FVector WorldCmToLocal(const FVector& WorldCm) const;

	/** Positions in metres and vectors in the same axes as the tile. */
	FVector ToBodyVector(const FVector& LocalVector) const;
	FVector ToTileVector(const FVector& BodyVector) const;
	FVector ToBodyPositionM(const FVector& LocalPositionM) const;
	FVector ToTilePositionM(const FVector& BodyPositionM) const;

	/** Local tangent plane drops below the sphere: R - sqrt(R^2 - d^2). */
	double GetCurvatureDropM(double LocalX, double LocalY) const;

	/** Global deterministic terrain height (m, local curved patch); water is NOT clamped. */
	double SampleHeightMeters(double LocalX, double LocalY) const;

	/** Analytic terrain before erosion/hydrology/curvature; used to build the grid. */
	double SampleBaseHeightNoHydro(double LocalX, double LocalY) const;

	/** Erosion/hydrology sample at local meters; false outside the grid / dry world. */
	bool SampleHydrology(double LocalX, double LocalY, FCosmHydrologySample& OutSample) const;

	/** Fraction of 5 sub-samples inside a river (for tinting coarse LOD cells). */
	double GetRiverCoverageAt(double LocalX, double LocalY, double SampleRadiusM) const;

	/** Bilinear terrain height (m, local plane); water is NOT clamped. */
	double GetSurfaceHeightLocal(double LocalX, double LocalY) const;

	/** Water surface height (m) at a local point, including sphere curvature. */
	double GetWaterSurfaceZLocal(double LocalX, double LocalY) const
	{
		return WaterLevelM - GetCurvatureDropM(LocalX, LocalY);
	}

	/** Terrain or water surface (curved local Z) used for physical placement. */
	double GetGroundZLocal(double LocalX, double LocalY) const
	{
		double WaterZ = GetWaterSurfaceZLocal(LocalX, LocalY);
		FCosmHydrologySample Hydro;
		if (SampleHydrology(LocalX, LocalY, Hydro) && Hydro.bWater && !Hydro.bRiver)
		{
			// Standalone lakes are rendered at their own water surface, not the
			// global sea table; physical placement must use the same surface or
			// the vessel sinks below the visible lake.
			WaterZ = FMath::Max(WaterZ,
				Hydro.WaterSurfaceM - GetCurvatureDropM(LocalX, LocalY));
		}
		return FMath::Max(GetSurfaceHeightLocal(LocalX, LocalY), WaterZ);
	}

	bool GetTileAtLocal(double LocalX, double LocalY, FCosmLocalTile& OutTile) const;
	bool GetTileAtLocal(double LocalX, double LocalY, int32& OutTileX, int32& OutTileY, FCosmLocalTile& OutTile) const;

	/** True when all LOD rings and the high-detail chunks within RingChunks of
	 *  LocalM have finished building. Used to prewarm a hidden tile before the
	 *  PQS -> local-tile handoff, so the swap cannot expose coarse holes. */
	bool IsHighDetailReady(const FVector2D& LocalM, int32 RingChunks = 1) const;

	/** Hide/show every current and future terrain component. SetActorHiddenInGame
	 *  does not affect components registered after the call, which let prewarm
	 *  chunks pop in before the 8 km handoff. */
	void SetSurfaceVisible(bool bVisible);

	UPROPERTY(EditAnywhere, Category = "LocalMap")
	double TileSizeM = 5.0;

	UPROPERTY(EditAnywhere, Category = "LocalMap")
	double WaterLevelM = 0.0;

	// ---------------- local erosion + hydrology ----------------

	UPROPERTY(EditAnywhere, Category = "LocalMap|Hydrology")
	bool bEnableHydrology = true;

	/** Full width of the local hydrology grid (m). Covers the near/mid LOD. */
	UPROPERTY(EditAnywhere, Category = "LocalMap|Hydrology")
	double HydrologyExtentM = 51200.0;

	/** Vertices per side; 513 -> 100 m cells over 51.2 km. */
	UPROPERTY(EditAnywhere, Category = "LocalMap|Hydrology")
	int32 HydrologyResolution = 513;

	// ---------------- streaming profile ----------------

	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	int32 ChunkSizeTiles = 64;

	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	double HighRadiusEvaM = 1200.0;

	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	double HighRadiusVesselM = 1600.0;

	/** 3 Distant-Horizons-style LOD rings for EVA (near/mid/far). */
	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	TArray<FCosmLodRingConfig> EvaLodRings;

	/** 3 Distant-Horizons-style LOD rings for the atmospheric vessel. */
	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	TArray<FCosmLodRingConfig> VesselLodRings;

	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	int32 HighChunksPerFrame = 2;

	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	int32 HighChunkCacheMargin = 1;

	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	double HighSkirtDepthM = 24.0;

	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	double LowMeshSkirtDepthM = 40.0;

	/** Fast flight throttle: the coarse horizon may lag behind a very fast
	 *  vessel for at most this long instead of rebuilding every frame. */
	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	double LowMeshRebuildIntervalSec = 1.0;

	/** Recycle high-chunk components instead of recreating them on every move. */
	UPROPERTY(EditAnywhere, Category = "LocalMap|Streaming")
	int32 MaxPooledChunks = 160;

protected:
	UPROPERTY(VisibleAnywhere, Category = "LocalMap")
	TObjectPtr<USceneComponent> SceneRoot;

	/** 3 Distant-Horizons-style annular/overlapping LOD meshes. */
	UPROPERTY(Transient)
	TArray<FCosmLodRing> LodRings;

	UPROPERTY(VisibleAnywhere, Category = "LocalMap")
	TObjectPtr<UProceduralMeshComponent> WaterMesh;

	UPROPERTY(Transient)
	TObjectPtr<ACosmSurfaceCharacter> Character;

	/** Full-detail chunks, keyed by packed FIntPoint. */
	UPROPERTY(Transient)
	TMap<int64, FCosmSurfaceChunkEntry> HighChunks;

	/** Recycled high-chunk components (kept registered/attached for fast reuse). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> ChunkPool;

	bool bSurfaceVisible = true;
	TWeakObjectPtr<AActor> StreamingFocus;

	FString PlanetName = TEXT("Unknown");
	FString BiomeName = TEXT("unknown");
	FString TileName = TEXT("L0");
	ECosmLocalBiomeKind BiomeKind = ECosmLocalBiomeKind::Grassland;

	/** Planet-scale continents/oceans/climate, reconstructed from the landing record. */
	UPROPERTY(Transient)
	TObjectPtr<UCosmPlanetGeography> PlanetGeography;

	/** Kept alive across level teardown; a raw pointer here could be GC'd
	 *  while the rocket/mesh still ticks during a return-to-space transition. */
	UPROPERTY(Transient)
	TObjectPtr<UPlanetDefinition> PlanetDefinition;

	UPROPERTY(Transient)
	TObjectPtr<UCosmTerrainSampler> TerrainSampler;

	/** Local high-resolution erosion + drainage (built once, read-only after). */
	TSharedPtr<FCosmHydrologyGrid> Hydrology;

	/** Actual landing point direction (inside the large tile). */
	FVector LandingDir = FVector(0.0, 0.0, 1.0);

	/** Tile-center frame; the local map's (0,0) is the tile center. */
	FVector FrameDir = FVector(0.0, 0.0, 1.0);
	FVector FrameEast = FVector(1.0, 0.0, 0.0);
	FVector FrameNorth = FVector(0.0, 1.0, 0.0);
	FVector2D LandingPointLocalM = FVector2D::ZeroVector;
	int32 MapTileFace = 0;
	int32 MapTileLevel = 0;
	int32 MapTileX = 0;
	int32 MapTileY = 0;

	/** Planet elevation at the landing point / local water datum. */
	double LocalBaseElevationM = 0.0;
	double LandingPlanetElevationM = 0.0;
	double LandingAboveLocalWaterM = 0.0;
	double GeographySampleRadiusM = 51200.0;

	FLinearColor LocalOceanColor = FLinearColor(0.055f, 0.18f, 0.32f, 1.0f);

	double LocalTempC = 20.0;
	double LocalMoisture = 0.5;
	double SurfaceGravity = 9.81;
	double PlanetRadiusM = 2000000.0;
	double AtmosphereTopM = 140000.0;

	int32 MapSeed = 0;
	bool bMapActive = false;

	// Global river/pond parameters (derived from MapSeed, stable across chunks).
	double RiverPhase = 0.0;
	double RiverFreq = 0.0;
	double RiverAmp = 0.0;
	double RiverWidth = 0.0;
	bool bHasRiver = false;
	bool bHasPonds = false;

	// Active LOD profile.
	ECosmSurfaceObserverMode ObserverMode = ECosmSurfaceObserverMode::Eva;
	double ActiveHighRadiusM = 640.0;
	double ActiveLowRadiusM = 4800.0;
	double ActiveLowCellM = 40.0;
	double ActiveLowSnapM = 320.0;

	FIntPoint FocusChunk = FIntPoint::ZeroValue;
	FVector2D FocusLocalM = FVector2D::ZeroVector;
	bool bHasFocusChunk = false;

	double LastStatsLogTime = -1000.0;

	void ResolveProfile();
	void InitializeLodRings();
	void ResolveStreamingFocus();
	FIntPoint WorldToChunk(const FVector2D& LocalM) const;
	FIntPoint WorldToTile(const FVector2D& LocalM) const;

	void UpdateHighChunks();
	void BuildHighChunk(const FIntPoint& ChunkCoord);
	void DestroyHighChunk(int64 Key);

	void RebuildLodRings(bool bForce);
	void RebuildLodRing(int32 RingIndex, const FVector2D& Center);
	void RebuildWaterPlane(const FVector2D& CenterM, double RadiusM);

	void BuildPlanetGeography(const FCosmLandingSite& Site);
	FVector LocalToPlanetDir(double LocalX, double LocalY) const;
	double GetPlanetElevationAboveSea(const FVector& Dir) const;
	ECosmLocalBiomeKind ClassifyLocalBiome(
		double TempC, double Moisture, double ElevationAboveSeaM) const;

	void ClassifyTile(int32 TileX, int32 TileY, FCosmLocalTile& OutTile) const;
	void ClassifyTileFromHeights(
		int32 TileX,
		int32 TileY,
		double H00,
		double H10,
		double H01,
		double H11,
		FCosmLocalTile& OutTile) const;

	FLinearColor GetTerrainColor(ECosmLocalTerrain Terrain) const;
	FLinearColor GetTileRenderColor(const FCosmLocalTile& Tile) const;

	FVector2D FindSpawnLocal() const;
};
