#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Components/ActorComponent.h"
#include "CosmTerrainQuad.h"
#include "CosmTerrainLODComponent.generated.h"

class UProceduralMeshComponent;
class UMaterialInterface;
class ACosmPlanetActor;

/** Completed worker-thread chunk build, uploaded on the game thread. */
struct FCosmChunkBuildResult
{
	FCosmQuadId Quad;
	FCosmChunkMeshData MeshData;
	FVector CenterRelM = FVector::ZeroVector;
	double CenterHeightM = 0.0;
	FCosmChunkNeighborLevels Neighbors;
	bool bSuccess = false;
	bool bRebuild = false;
	/** Worker-side mesh generation time, recorded on upload. */
	double BuildMs = 0.0;
	double QueueMs = 0.0;
};

/** Game-thread diagnostic. Unavailable intersections stay unset, never zero-filled. */
struct FCosmRadialProbe
{
	/** Active PQS patch (may be the seabed), independent ocean mesh, and cooked collision. */
	TOptional<double> VisualM;
	TOptional<double> OceanM;
	TOptional<double> CollisionM;
	int32 VisualLevel = INDEX_NONE;
};

struct FCosmPendingChunkBuild
{
	uint64 TraceId = 0;
	TFuture<TSharedPtr<FCosmChunkBuildResult>> Future;
};

/** Completed worker-thread collision twin build, cooked on the game thread. */
struct FCosmCollisionBuildResult
{
	FCosmQuadId Quad;
	FCosmChunkNeighborLevels Neighbors;
	FCosmChunkMeshData MeshData;
	FVector CenterRelM = FVector::ZeroVector;
	double CenterHeightM = 0.0;
	int32 PhysRes = 0;
	bool bSuccess = false;
};

struct FCosmPendingCollisionBuild
{
	TFuture<TSharedPtr<FCosmCollisionBuildResult>> Future;
};

/**
 * Cube-sphere quadtree terrain streaming.
 *
 * Six face roots; every frame each quad either renders itself or splits into
 * children based on focus distance; horizon culling skips quads the camera
 * cannot possibly see. Chunks are built under a per-frame budget and cached
 * (LRU eviction). Mesh vertices are RELATIVE to their chunk center (see
 * CosmTerrainQuad.cpp: the double-precision subtraction that kills jitter).
 *
 * STYLE SEAM: this component only produces DATA - positions, normals, UVs,
 * and per-vertex BIOME TINT as linear color. Visual style is entirely a
 * material decision (planet/biome TerrainMaterial assets). RVT-based
 * splatting later = change how Colors are filled + the material; no
 * component rewrite. A custom FPrimitiveSceneProxy renderer can replace
 * the ProceduralMeshComponent path behind the same data.
 */
USTRUCT()
struct FCosmChunkEntry
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Mesh = nullptr;

	/** Low-resolution, collision-only twin of Mesh (hidden in game). */
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> CollisionMesh = nullptr;

	UPROPERTY(Transient)
	FVector CenterRelM = FVector::ZeroVector;

	/** Last collision-twin world pose handed to Chaos (rebase discontinuity guard). */
	FVector LastCollisionWorldCm = FVector::ZeroVector;
	bool bHasCollisionWorld = false;

	UPROPERTY(Transient)
	double CenterHeightM = 0.0;

	FCosmQuadId Quad;
	FCosmChunkNeighborLevels Neighbors;
	/** Neighbour levels baked into the current collision twin. */
	FCosmChunkNeighborLevels CollisionNeighbors;

	bool bBuilt = false;
	bool bVisible = false;
	bool bHasSection = false;
	/** Section index that currently holds the live geometry (see the upload swap). */
	int32 ActiveSection = 0;
	bool bBoundsMismatch = false;
	bool bCollisionBuilt = false;
	/** Mirrors the collision component's current collision-enabled state. */
	bool bCollisionEnabled = false;
	uint64 LastAccessFrame = 0;
	uint64 LastNeighborCheckFrame = 0;
	/** Display topology version this chunk's edges were last checked against. */
	uint64 LastNeighborCheckVersion = 0;
	int32 VertexCount = 0;
	int32 TriangleCount = 0;
};

UCLASS(ClassGroup = (Cosm), meta = (BlueprintSpawnableComponent))
class COSMPLANETARY_API UCosmTerrainLODComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UCosmTerrainLODComponent();

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** Bind to its planet actor. Idempotent. */
	void InitPlanet(ACosmPlanetActor* InPlanet);

	/** Runtime QA switch: Level < 0 returns to dynamic LOD. */
	void SetFixedLOD(bool bEnabled, int32 Level);
	bool IsFixedLOD() const { return bFixedLOD; }
	int32 GetFixedLODLevel() const { return FixedLODLevel; }

	// --- streaming tunables (behavior, not style) ---

	/** Two extra levels at contact range on large bodies. */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "4", ClampMax = "24"))
	int32 MaxLODLevel = 17;

	/** QA/debug: bypass the distance quadtree and build every face down to
	 *  exactly FixedLODLevel. All visible chunks then have the same LOD, which
	 *  isolates seam/index/update bugs from LOD split/merge. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	bool bFixedLOD = false;

	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "0", ClampMax = "16"))
	int32 FixedLODLevel = 4;

	/** Reject empty/NaN/out-of-range chunk data before touching the render
	 *  mesh. A failed build must never replace a good chunk with an empty one. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	bool bValidateChunkMesh = true;

	/** QA: use the unlit vertex-color material to remove lighting/normals from
	 *  the diagnosis. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	bool bUnlitTerrain = false;

	/** QA: submit every vertex as white, removing biome/ocean color from the
	 *  diagnosis. If blocky patches remain, the problem is geometry/streaming,
	 *  not vertex color. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	bool bFlatColor = false;

	/** QA: override the terrain material with the engine wireframe material. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	bool bWireframe = false;

	/** Crack flanges default on: a shallow horizontal overlap on unknown
	 *  edges fills tiny seam gaps without the vertical wall of a skirt.
	 *  `-CosmNoSkirts` disables them for comparison. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	bool bNoSkirts = false;

	/** Grid cells per chunk side, shared with collision by default. */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "4", ClampMax = "64"))
	int32 GridRes = 32;

	/** Split distance is measured in chunk widths. Keep this paired with
	 *  GridRes/MaxLODLevel: 32-grid chunks are twice as wide, so 2.25 keeps
	 *  the same world-space detail radius as the old 16-grid/4.5 pair while
	 *  using 4x fewer chunk components. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	double SplitDistanceFactor = 2.25;

	/** A quad that is already split only merges when the focus is this much
	 *  farther than the split threshold. Stops LOD flip-flopping (flicker). */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "1.0", ClampMax = "3.0"))
	double SplitHysteresis = 1.8;

	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "1", ClampMax = "16"))
	// Uploading a mesh section is milliseconds of game thread. Six per frame showed
	// up as a PQS spike above ten milliseconds whenever streaming caught up, and the
	// section swap on that same frame is the visible flicker; two keeps the frame
	// inside budget and lets the fringe fill in a few frames later.
	int32 ChunksBuiltPerFrame = 2;

	/** Build at most this many (coarse) collision twins per frame. */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "0", ClampMax = "8"))
	int32 CollisionChunksPerFrame = 1;

	/**
	 * Physics twin resolution. 0 = exact visual geometry (recommended and the
	 * default): same GridRes, same neighbour fanning, same edges. A nonzero
	 * value is an experimental lower-resolution collision mesh and is NOT
	 * guaranteed to match the visual surface; use only for profiling.
	 */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "0", ClampMax = "32"))
	int32 CollisionGridRes = 0;

	/** Chunks at or above this LOD level generate (async-cooked) collision. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	int32 CollisionLODLevel = 14;

	/** Also build collision for displayed fallback ancestors this close to the
	 *  focus. Without this, a coarse ancestor can be the visible surface while
	 *  its high-detail children stream, but it has no physics twin. */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "0"))
	double CollisionMaxDistanceM = 50000.0;

	UPROPERTY(EditAnywhere, Category = "LOD")
	/**	 * Soft ceiling on cached chunks. Visible and streaming leaves are protected. Each entry owns a static mesh and a collision
	 * mesh, so this is a memory budget in disguise: 5000 let a ground session sit
	 * at thousands of chunks with only a few hundred visible and never evict.
	 */
	int32 MaxCachedChunks = 3000;

	/** In-flight worker-thread mesh builds (separate from upload budget). */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "1", ClampMax = "16"))
	int32 MaxAsyncChunkBuilds = 4;

	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "0", ClampMax = "1024"))
	int32 MaxPooledChunkMeshes = 256;

	/** Re-walk the quadtree only once the focus moved this fraction of the
	 *  finest active chunk arc (or the altitude changed by a matching amount).
	 *  Between walks the existing leaf set stays valid, so the full tree walk,
	 *  neighbour constraint pass and sort are skipped entirely. */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	double QuadtreeMoveFraction = 0.15;

	/** While the focus is moving, force a quadtree walk at least this often. */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "0.01", ClampMax = "2.0"))
	double QuadtreeMaxIntervalSec = 0.2;

	/** Visible-chunk neighbour edge checks per frame. Edge checks only run after
	 *  the displayed topology changed; steady flight costs nothing here. */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "1", ClampMax = "64"))
	int32 NeighborChecksPerFrame = 24;

	/** Altitude above which horizon culling discards back-of-planet leaves.
	 *  The quadtree resolves the focus and planet position at the current
	 *  epoch (PqsFocusProvider tests), so the one-frame-stale mapping that
	 *  once produced an empty terrain is gone; 0 keeps culling active from
	 *  ground level. The same IsBeyondHorizon margin is used for coverage
	 *  hole accounting, so the visible-set definition stays consistent. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	double HorizonCullMinAltitudeM = 0.0;

	UFUNCTION(BlueprintPure, Category = "LOD")
	int32 GetQueuedBuildCount() const { return FMath::Max(BuildQueue.Num() - BuildQueueHead, 0); }
	int32 GetPendingBuildCount() const { return PendingBuilds.Num(); }
	/** Last quadtree focus in body-fixed axes (metres from planet centre), diagnostics/tests. */
	const FVector& GetFocusBodyFixedM() const { return CurrentFocusRelM; }
	/** Leaves the current walk wants drawn, whether or not their mesh exists yet. */
	int32 GetDisplayLeafCount() const { return DisplayLeaves.Num(); }
	double GetLastWorkerMs() const { return LastWorkerMs; }
	double GetLastQueueMs() const { return LastQueueMs; }
	FCosmRadialProbe ProbeSurface(const FVector& InertialUnitDir) const;

	int32 GetBuiltChunkCount() const { return Chunks.Num(); }

	int32 GetFailedChunkCount() const { return FailedChunkBuilds; }
	/** Section index holding this chunk's live geometry, or -1 when unknown. */
	int32 GetChunkActiveSection(uint64 Key) const
	{
		const FCosmChunkEntry* Entry = Chunks.Find(static_cast<int64>(Key));
		return Entry ? Entry->ActiveSection : -1;
	}
	int32 GetMeshUpdatesThisFrame() const { return MeshUpdatesThisFrame; }
	int32 GetMeshUpdatesTotal() const { return MeshUpdatesTotal; }
	int32 GetTotalVertexCount() const { return TotalVertices; }
	int32 GetTotalTriangleCount() const { return TotalTriangles; }
	int32 GetVisibleWithoutSectionCount() const { return VisibleWithoutSection; }
	int32 GetBoundsMismatchCount() const { return BoundsMismatchChunks; }
	/** Test the radial segment from the body-fixed focus (metres) down by RadiusM against cooked terrain. */
	bool HasReadyCollisionNear(const FVector& FocusRelM, double RadiusM) const;
	/** Kinematic targets for the detached collision twins follow the planet transform. */
	void SyncCollisionTransforms();
	void SyncCollisionEntry(FCosmChunkEntry& Entry, const FTransform& PlanetTM, const FQuat& PlanetRot);
	int32 GetHoleLeafCount() const { return HoleLeafCount; }
	int32 GetVisibleHoleLeafCount() const { return VisibleHoleLeafCount; }
	bool HasCompleteVisibleCoverage() const
	{
		return !bSuppressed && !DisplayLeaves.IsEmpty() && VisibleHoleLeafCount == 0;
	}

	int32 GetVisibleChunkCount() const
	{
		int32 Visible = 0;
		for (const TPair<int64, FCosmChunkEntry>& Pair : Chunks)
		{
			if (Pair.Value.bVisible)
			{
				++Visible;
			}
		}
		return Visible;
	}

	bool IsSuppressed() const { return bSuppressed; }

	/**
	 * Whole-planet shell mode: hide all chunks and pause the quadtree (the
	 * planet is far away and the shell component renders instead).
	 */
	void SetSuppressed(bool bInSuppressed);

	/** Freeze quadtree/build/eviction while the vessel is resting on the ground. */
	void SetStreamingFrozen(bool bInFrozen)
	{
		if (bStreamingFrozen != bInFrozen) { bQuadtreeValid = false; bDisplayDirty = true; }
		bStreamingFrozen = bInFrozen;
	}
	bool IsStreamingFrozen() const { return bStreamingFrozen; }

private:
	friend class FCosmPqsChunkPlacementTest;
	friend class FCosmPqsCollisionReadinessTest;

	/** Rewind a freshly cooked twin by one physics frame about the current world-space planet centre. */
	static FTransform PreviousCollisionPose(const FTransform& CurrentWorldCm,
		const FVector& PlanetWorldCm, const FVector& SpinRadPerSec, double DeltaSec);

	bool ResolveQuadtreeFocus(FVector& OutFocusRelM, double& OutAltM) const;
	void UpdateQuadtree();
	void ApplyLeafSet(bool bQueueNewLeaves);
	void CollectLeaves(
		const FCosmQuadId& Quad,
		const FVector& FocusUniM,
		double CamAltM,
		TMap<uint64, FCosmQuadId>& OutLeaves);
	void EnforceNeighborLodConstraint(TMap<uint64, FCosmQuadId>& Leaves);
	bool FindCoveringLeaf(
		const TMap<uint64, FCosmQuadId>& Leaves,
		uint8 Face,
		double U,
		double V,
		FCosmQuadId& OutLeaf,
		int32 HintLevel = -1) const;
	FCosmChunkNeighborLevels QueryNeighborLevels(
		const FCosmQuadId& Quad,
		const TMap<uint64, FCosmQuadId>& Leaves,
		bool bAllowCrossFace = false) const;
	void ShowLeaf(const FCosmQuadId& Quad);
	void QueueChunk(const FCosmQuadId& Quad);
	void ProcessBuildQueue(int32 Budget);
	void StartChunkBuild(
		const FCosmQuadId& Quad,
		const FCosmChunkNeighborLevels& Neighbors,
		bool bRebuild = false);
	void UploadChunk(const FCosmChunkBuildResult& Result);
	UProceduralMeshComponent* AcquireChunkMesh();
	void ReleaseChunkMesh(FCosmChunkEntry& Entry);
	void BuildCollisionChunk(
		const FCosmQuadId& Quad,
		FCosmChunkEntry& Entry,
		bool bForce = false);
	void UploadCollisionMesh(
		const FCosmQuadId& Quad,
		FCosmChunkEntry& Entry,
		const FCosmChunkMeshData& MeshData,
		const FVector& CenterRelM,
		double CenterHeightM,
		const FCosmChunkNeighborLevels& Neighbors);
	void RequestCollisionBuild(const FCosmChunkEntry& Entry);
	void DrainCollisionBuilds();
	void TickCollisionSweep();
	void TickNeighborSweep(int32 Budget);
	void MaybeBuildCollision(FCosmChunkEntry& Entry);
	void ShowEntry(FCosmChunkEntry& Entry);
	void MaybeRebuildNeighborEdges(FCosmChunkEntry& Entry);
	static bool NeedsEdgeRebuild(
		const FCosmChunkNeighborLevels& Baked,
		const FCosmChunkNeighborLevels& Current,
		uint8 QuadLevel);
	void SweepHiddenChunks();
	void EvictStaleChunks();
	/** Budgeted, revalidated release of retired geometry. */
	void DrainRetiredChunks();
	TArray<int64> RetiredChunks;
	int32 TrimTarget = 0;
	double SuppressedAt = 0.;
	TSet<int64> ActiveCollisionKeys;
	uint64 LastCollisionVersion = MAX_uint64;
	FVector LastCollisionFocus = FVector::ZeroVector;
	double LastCollisionRadius = -1.;
	int32 LastCollisionLevel = -1;
	int32 UploadStreak = 0;
	bool IsChunkBuilt(const FCosmQuadId& Quad) const;
	bool ShouldSplitQuad(
		const FCosmQuadId& Quad,
		const FVector& ChunkCenterUniM,
		double ChunkArcM,
		const FVector& FocusUniM) const;
	bool IsBeyondHorizon(const FVector& ChunkDirUni, double ChunkArcM, const FVector& CamDirUni, double CamAltM, double PlanetRadiusM) const;
	FVector ComputeQuadCenterUniM(const FCosmQuadId& Quad, double& OutChunkArcM);

	TWeakObjectPtr<ACosmPlanetActor> PlanetActor;

	/** Built chunk cache, keyed by quad. UPROPERTY keeps PMC refs GC-visible. */
	UPROPERTY(Transient)
	TMap<int64, FCosmChunkEntry> Chunks;

	/** Leaves of the current walk; neighbour queries and build priorities read this. */
	TMap<uint64, FCosmQuadId> FrameLeaves;

	/** Quad -> sampled center height (m). The quadtree visits nodes every
	 *  frame; sampling the noise stack for each node was a large CPU cost.
	 *  Heights are deterministic for a given planet, so cache them once. */
	TMap<uint64, double> QuadCenterHeightCache;

	/**
	 * What is actually on screen this frame: built leaves plus the nearest
	 * built ancestors used as fallbacks for leaves still streaming. Neighbour
	 * queries must use this set, not FrameLeaves, otherwise a built chunk fans
	 * to a neighbour that is not rendered yet and a crack opens at the
	 * streaming frontier.
	 */
	TMap<uint64, FCosmQuadId> DisplayLeaves;

	double LastWorkerMs = -1;
	double LastQueueMs = -1;
	TArray<FCosmQuadId> BuildQueue;
	TSet<uint64> QueuedSet;
	/** Index of the next queue entry to pop; avoids O(n) RemoveAt(0) shifts. */
	int32 BuildQueueHead = 0;
	TMap<uint64, TSharedPtr<FCosmPendingChunkBuild>> PendingBuilds;
	TMap<uint64, TSharedPtr<FCosmPendingCollisionBuild>> PendingCollisionBuilds;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> ChunkMeshPool;

	/** Quads split by the current frame's walk. */
	TSet<uint64> SplitNodes;
	/** Previous frame's split set. This is what drives merge hysteresis. */
	TSet<uint64> PrevSplitNodes;
	FVector CurrentFocusRelM = FVector::ZeroVector;
	double CurrentCamAltM = 0.0;
	/** Sorted desired leaves from the last full walk; reused by display-only refreshes. */
	TArray<FCosmQuadId> SortedLeafQuads;
	/** Keys of DisplayLeaves in show order (fallback ancestors first), for time-sliced scans. */
	TArray<int64> DisplayKeyList;
	FVector CachedFocusDir = FVector::ZeroVector;
	double CachedCamAltM = 0.0;
	double CachedPlanetRadiusM = 0.0;
	FVector LastQuadtreeFocusRelM = FVector::ZeroVector;
	double LastQuadtreeAltM = -1.0;
	double LastWalkWallSec = 0.0;
	int32 LastQuadtreeMaxLevel = 0;
	/** Bumped whenever a chunk becomes built or is removed; drives display-only refreshes. */
	uint64 ChunksBuiltVersion = 0;
	uint64 LastDisplayVersion = 0;
	/** Bumped whenever the displayed leaf/collision topology is refreshed. */
	uint64 DisplayTopologyVersion = 0;
	uint64 NeighborCycleVersion = 0;
	int32 NeighborCycleVisited = 0;
	int32 CollisionScanCursor = 0;
	int32 NeighborScanCursor = 0;
	bool bQuadtreeValid = false;
	bool bDisplayDirty = false;
	int32 CollisionBuildsThisFrame = 0;
	int32 NeighborChecksThisFrame = 0;
	int32 FailedChunkBuilds = 0;
	int32 MeshUpdatesThisFrame = 0;
	int32 MeshUpdatesTotal = 0;
	int32 TotalVertices = 0;
	int32 TotalTriangles = 0;
	int32 VisibleWithoutSection = 0;
	int32 BoundsMismatchChunks = 0;
	int32 HoleLeafCount = 0;
	int32 VisibleHoleLeafCount = 0;

	uint64 FrameCounter = 0;
	bool bInitialized = false;
	bool bSuppressed = false;
	bool bStreamingFrozen = false;
};
