#pragma once

#include "CoreMinimal.h"
#include "CosmPlanetTypes.h"
#include "CosmTerrainSampler.h"

/**
 * Cube-sphere quadtree building blocks.
 *
 * A planet's surface = 6 cube faces, each the root of a quadtree projected
 * onto the sphere (normalize(cube point)). This avoids UV-sphere pole
 * distortion and gives uniform quad sizes per level.
 *
 * All math here is double (universe/planet-local meters); only the final
 * vertex buffer drops to float centimeters RELATIVE to the chunk center,
 * which is what makes 2000 km-scale terrain jitter-free.
 */

/** Identifies one quad of the cube-sphere quadtree. */
struct FCosmQuadId
{
	uint8 Face = 0;   // 0..5
	uint8 Level = 0;  // 0 = whole face
	uint32 X = 0;     // 0..2^Level-1
	uint32 Y = 0;

	FCosmQuadId() = default;

	FCosmQuadId(uint8 InFace, uint8 InLevel, uint32 InX, uint32 InY)
		: Face(InFace), Level(InLevel), X(InX), Y(InY)
	{
	}

	uint64 Key() const
	{
		return (static_cast<uint64>(Face) << 56)
			| (static_cast<uint64>(Level) << 48)
			| (static_cast<uint64>(X) << 24)
			| static_cast<uint64>(Y);
	}

	/** Child 0..3: (0,0) (1,0) (0,1) (1,1). */
	FCosmQuadId Child(int32 ChildIndex) const
	{
		return FCosmQuadId(Face, Level + 1, X * 2 + (ChildIndex & 1), Y * 2 + ((ChildIndex >> 1) & 1));
	}

	static FCosmQuadId RootOfFace(uint8 InFace)
	{
		return FCosmQuadId(InFace, 0, 0, 0);
	}
};

/** Unit direction (planet-local space) for a face + face coords in [0,1]^2. */
COSMPLANETARY_API FVector CosmQuadDir(uint8 Face, double U01, double V01);

/** Approximate arc length (m) of one quad at the given level. */
inline double CosmQuadArcMeters(uint8 Level, double PlanetRadiusM)
{
	return (UE_DOUBLE_PI / 2.0) * PlanetRadiusM / static_cast<double>(1ULL << Level);
}

/**
 * Split/merge predicate with hysteresis.
 *
 * bWasSplit must be true when this quad was split on the previous frame, not
 * when it is about to split on this frame. Using the current frame's split set
 * makes the hysteresis branch unreachable (the set is reset before the walk),
 * which is exactly what caused LOD flip-flop at the threshold.
 */
inline bool CosmShouldSplitQuad(
	double ChunkArcM,
	double SplitDistanceFactor,
	double Hysteresis,
	bool bWasSplit,
	double FocusDistanceM)
{
	const double Threshold = ChunkArcM * SplitDistanceFactor
		* (bWasSplit ? FMath::Max(Hysteresis, 1.0) : 1.0);
	return FocusDistanceM < Threshold;
}

/** One chunk's render-ready mesh data, relative to the chunk center (cm). */
struct FCosmChunkMeshData
{
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Colors;

	/** R=Grass G=Rock B=Snow A=Water. Kept CPU-side for a future weight
	 *  material; the default vertex-color material still uses Colors. */
	TArray<FLinearColor> Weights;
};

/** Sentinel for "neighbor is on another cube face / unknown". */
constexpr uint8 CosmNoNeighborLevel = 255;

/**
 * LOD level of the adjacent leaf across each chunk edge, in cube-face UV
 * terms: South = -V, North = +V, West = -U, East = +U. A coarser neighbor
 * (level < chunk level) makes the chunk fan its edge down to the coarser
 * neighbour's vertices, KSP-style, instead of relying only on a skirt.
 *
 * Each edge is split into two halves because a level+1 chunk can border a
 * coarse neighbour on one half and a same-level sibling on the other. A and B
 * are the low/high U (south/north) or V (west/east) halves. South/North/West/
 * East keep the max level for the restricted-quadtree constraint.
 */
struct FCosmChunkNeighborLevels
{
	uint8 South = CosmNoNeighborLevel;
	uint8 North = CosmNoNeighborLevel;
	uint8 West = CosmNoNeighborLevel;
	uint8 East = CosmNoNeighborLevel;
	uint8 SouthA = CosmNoNeighborLevel;
	uint8 SouthB = CosmNoNeighborLevel;
	uint8 NorthA = CosmNoNeighborLevel;
	uint8 NorthB = CosmNoNeighborLevel;
	uint8 WestA = CosmNoNeighborLevel;
	uint8 WestB = CosmNoNeighborLevel;
	uint8 EastA = CosmNoNeighborLevel;
	uint8 EastB = CosmNoNeighborLevel;

	bool operator==(const FCosmChunkNeighborLevels& Other) const
	{
		return South == Other.South && North == Other.North
			&& West == Other.West && East == Other.East
			&& SouthA == Other.SouthA && SouthB == Other.SouthB
			&& NorthA == Other.NorthA && NorthB == Other.NorthB
			&& WestA == Other.WestA && WestB == Other.WestB
			&& EastA == Other.EastA && EastB == Other.EastB;
	}

	bool operator!=(const FCosmChunkNeighborLevels& Other) const
	{
		return !(*this == Other);
	}
};

/**
 * Whole-planet large-tile coordinates.
 *
 * A "large tile" is one quad of the cube-sphere at a fixed level. At level 6
 * on a 2000 km planet each tile is about 49 km across, which is the natural
 * unit for the ground map: one tile is streamed at high detail, while the
 * whole planet is covered by the same deterministic grid. The ground HUD and
 * the orbit view can therefore agree on a stable tile ID.
 */
namespace CosmSurfaceTiles
{
	constexpr int32 DefaultLevel = 6;

	/** Cube-sphere quad containing a planet-local unit direction. */
	COSMPLANETARY_API FCosmQuadId FindQuadForDir(const FVector& UnitDir, int32 Level = DefaultLevel);

	/** Exact face-space UV of a direction on the given cube face. */
	COSMPLANETARY_API bool ProjectDirToFace(
		uint8 Face, const FVector& UnitDir, double& OutU, double& OutV);

	/** Center direction, and a local East/North frame at that center. */
	COSMPLANETARY_API FVector QuadCenterDir(const FCosmQuadId& Quad);
	COSMPLANETARY_API void QuadFrame(
		const FCosmQuadId& Quad,
		FVector& OutUp,
		FVector& OutEast,
		FVector& OutNorth);

	/** Approximate edge length (m) at the tile center. */
	COSMPLANETARY_API double QuadArcMeters(const FCosmQuadId& Quad, double PlanetRadiusM);

	/**
	 * Gnomonic offset (m) of a direction from the tile center, expressed in
	 * the tile's local East/North frame. This is the same tangent mapping the
	 * local surface map uses, so the ground and orbit views share one origin.
	 */
	COSMPLANETARY_API FVector2D QuadLocalOffsetMeters(
		const FCosmQuadId& Quad,
		const FVector& UnitDir,
		double PlanetRadiusM);

	/** Stable short label, e.g. "F4/32/17". */
	COSMPLANETARY_API FString QuadName(const FCosmQuadId& Quad);
}


/**
 * Build one chunk. Pure + synchronous + thread-safe (noise and climate
 * sampling only). ~0.3 ms per chunk at GridRes=16 in development builds.
 *
 * Neighbour-aware stitching: when the adjacent leaf is one LOD coarser, the
 * shared edge is "fanned" down to the coarser chord (the odd edge vertices are
 * collapsed onto the line between the even vertices). Cross-face neighbours
 * report CosmNoNeighborLevel and rely on the downward skirts, which are still
 * emitted on every edge as a safety net.
 */
COSMPLANETARY_API bool CosmBuildChunkMesh(
	const UCosmTerrainSampler& Sampler,
	const UPlanetDefinition& Planet,
	const FVector& PlanetUniM,
	const FCosmQuadId& Quad,
	int32 GridRes,
	FCosmChunkMeshData& OutMesh,
	FVector& OutCenterUniM,
	double& OutCenterHeightM,
	bool bMaterialTwoSided = false,
	const FCosmChunkNeighborLevels& NeighborLevels = FCosmChunkNeighborLevels(),
	bool bFanEdges = true,
	bool bAddSkirts = true);

/**
 * Exact collision twin of a visual chunk.
 *
 * This is deliberately NOT a lower-resolution resample. It uses the same
 * GridRes, the same neighbour levels and the same edge fanning as the visual
 * mesh, so the collision surface is bit-identical on every shared edge and
 * every T-junction. Skirts are omitted (vertical walls must not collide) and
 * back faces are not duplicated.
 *
 * Physics may live on a separate component for streaming/authority reasons,
 * but its geometry is the visual geometry, not an approximation.
 */
COSMPLANETARY_API bool CosmBuildChunkCollisionMesh(
	const UCosmTerrainSampler& Sampler,
	const UPlanetDefinition& Planet,
	const FVector& PlanetUniM,
	const FCosmQuadId& Quad,
	int32 GridRes,
	FCosmChunkMeshData& OutMesh,
	FVector& OutCenterUniM,
	double& OutCenterHeightM,
	const FCosmChunkNeighborLevels& NeighborLevels);
