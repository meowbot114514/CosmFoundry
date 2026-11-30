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
	FVector CenterUniM = FVector::ZeroVector;
	double CenterHeightM = 0.0;
	FCosmChunkNeighborLevels Neighbors;
	bool bSuccess = false;
};

struct FCosmPendingChunkBuild
{
	TFuture<TSharedPtr<FCosmChunkBuildResult>> Future;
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
	FVector CenterUniM = FVector::ZeroVector;

	UPROPERTY(Transient)
	double CenterHeightM = 0.0;

	FCosmChunkNeighborLevels Neighbors;

	bool bBuilt = false;
	bool bVisible = false;
	bool bCollisionBuilt = false;
	uint64 LastAccessFrame = 0;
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

	// --- streaming tunables (behavior, not style) ---

	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "4", ClampMax = "24"))
	int32 MaxLODLevel = 16;

	/** Grid cells per chunk side. 16 => 289 verts per chunk. */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "4", ClampMax = "64"))
	int32 GridRes = 16;

	UPROPERTY(EditAnywhere, Category = "LOD")
	double SplitDistanceFactor = 4.5;

	/** A quad that is already split only merges when the focus is this much
	 *  farther than the split threshold. Stops LOD flip-flopping (flicker). */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "1.0", ClampMax = "3.0"))
	double SplitHysteresis = 1.35;

	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "1", ClampMax = "16"))
	int32 ChunksBuiltPerFrame = 6;

	/** Build at most this many (coarse) collision twins per frame. */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "0", ClampMax = "8"))
	int32 CollisionChunksPerFrame = 1;

	/** Physics twin resolution. It samples the same height field as the visual
	 *  mesh but at a fraction of the vertex/collision cost. */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "2", ClampMax = "32"))
	int32 CollisionGridRes = 6;

	/** Chunks at or above this LOD level generate (async-cooked) collision. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	int32 CollisionLODLevel = 14;

	UPROPERTY(EditAnywhere, Category = "LOD")
	int32 MaxCachedChunks = 5000;

	/** In-flight worker-thread mesh builds (separate from upload budget). */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "1", ClampMax = "16"))
	int32 MaxAsyncChunkBuilds = 4;

	UPROPERTY(EditAnywhere, Category = "LOD", meta = (ClampMin = "0", ClampMax = "1024"))
	int32 MaxPooledChunkMeshes = 256;

	UPROPERTY(EditAnywhere, Category = "LOD")
	double HorizonCullMinAltitudeM = 30000.0;

	UFUNCTION(BlueprintPure, Category = "LOD")
	int32 GetBuiltChunkCount() const { return Chunks.Num(); }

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
	void SetStreamingFrozen(bool bInFrozen) { bStreamingFrozen = bInFrozen; }
	bool IsStreamingFrozen() const { return bStreamingFrozen; }

private:
	void UpdateQuadtree();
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
		FCosmQuadId& OutLeaf) const;
	FCosmChunkNeighborLevels QueryNeighborLevels(
		const FCosmQuadId& Quad,
		const TMap<uint64, FCosmQuadId>& Leaves,
		bool bAllowCrossFace = false) const;
	void ShowLeaf(const FCosmQuadId& Quad);
	void QueueChunk(const FCosmQuadId& Quad);
	void ProcessBuildQueue(int32 Budget);
	void StartChunkBuild(const FCosmQuadId& Quad, const FCosmChunkNeighborLevels& Neighbors);
	void UploadChunk(const FCosmChunkBuildResult& Result);
	UProceduralMeshComponent* AcquireChunkMesh();
	void ReleaseChunkMesh(FCosmChunkEntry& Entry);
	void BuildCollisionChunk(
		const FCosmQuadId& Quad,
		FCosmChunkEntry& Entry);
	void ShowEntry(FCosmChunkEntry& Entry);
	void SweepHiddenChunks();
	void EvictStaleChunks();
	bool IsChunkBuilt(const FCosmQuadId& Quad) const;
	bool ShouldSplitQuad(
		const FCosmQuadId& Quad,
		const FVector& ChunkCenterUniM,
		double ChunkArcM,
		const FVector& FocusUniM) const;
	bool IsBeyondHorizon(const FVector& ChunkDirUni, double ChunkHalfArcM, const FVector& CamDirUni, double CamAltM, double PlanetRadiusM) const;
	FVector ComputeQuadCenterUniM(const FCosmQuadId& Quad, double& OutChunkArcM) const;

	TWeakObjectPtr<ACosmPlanetActor> PlanetActor;

	/** Built chunk cache, keyed by quad. UPROPERTY keeps PMC refs GC-visible. */
	UPROPERTY(Transient)
	TMap<int64, FCosmChunkEntry> Chunks;

	/** Leaves of the current walk; neighbour queries and build priorities read this. */
	TMap<uint64, FCosmQuadId> FrameLeaves;

	TArray<FCosmQuadId> BuildQueue;
	TSet<uint64> QueuedSet;
	TMap<uint64, TSharedPtr<FCosmPendingChunkBuild>> PendingBuilds;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> ChunkMeshPool;

	/** Quads that were split on the previous frame, for merge hysteresis. */
	TSet<uint64> SplitNodes;
	int32 CollisionBuildsThisFrame = 0;

	uint64 FrameCounter = 0;
	bool bInitialized = false;
	bool bSuppressed = false;
	bool bStreamingFrozen = false;
};
