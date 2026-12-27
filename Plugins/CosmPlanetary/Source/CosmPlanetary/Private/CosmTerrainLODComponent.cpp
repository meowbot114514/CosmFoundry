#include "CosmTerrainLODComponent.h"
#include "Performance/CosmLive.h"

#include "Async/Async.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Math/Float16.h"
#include "PhysicsEngine/BodyInstance.h"
#include "ProceduralMeshComponent.h"
#include "CosmOriginSubsystem.h"
#include "CosmBodyFrame.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetVisual.h"
#include "Performance/CosmPerf.h"

namespace
{
	struct FPqsPerfMetrics
	{
		CosmPerf::FCosmPerfMetricHandle TickMs = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.tick_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle TickCount = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.tick_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle QuadtreeMs = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.quadtree_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle BuildQueueMs = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.build_queue_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle ChunkBuildCount = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.chunk_build_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle ChunkBuildMs = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.chunk_build_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle ChunkUploadMs = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.chunk_upload_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle CollisionBuildCount = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.collision_build_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle CollisionBuildMs = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.collision_build_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle NeighborCheckCount = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.neighbor_check_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle NeighborRebuildCount = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.neighbor_rebuild_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle NeighborRebuildMs = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.neighbor_rebuild_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle EvictCount = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.evict_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle VisibleChunks = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.visible_chunks"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle DisplayLeaves = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.display_leaves"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle PendingBuilds = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.pending_builds"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle BuildQueueLength = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.build_queue"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Planetary.PQS"));
		CosmPerf::FCosmPerfMetricHandle FixedLodCount = CosmPerf::RegisterMetric(
			TEXT("cosm.planetary.pqs.fixed_lod_change_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Planetary.PQS"));
	};

	FPqsPerfMetrics& GetPqsPerfMetrics()
	{
		static FPqsPerfMetrics Metrics;
		return Metrics;
	}

	UMaterialInterface* ResolveWireframeMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cache;
		if (!Cache.IsValid())
		{
			Cache = LoadObject<UMaterialInterface>(
				nullptr,
				TEXT("/Engine/EngineDebugMaterials/WireframeMaterial.WireframeMaterial"));
		}
		return Cache.Get();
	}

	bool ValidateChunkMeshData(
		const FCosmChunkMeshData& Mesh, int32 GridRes, FString& OutReason)
	{
		const int32 MinVertices = (GridRes + 1) * (GridRes + 1);
		if (Mesh.Vertices.Num() < MinVertices)
		{
			OutReason = FString::Printf(
				TEXT("vertices=%d < surface=%d"), Mesh.Vertices.Num(), MinVertices);
			return false;
		}
		if (Mesh.Triangles.Num() == 0 || (Mesh.Triangles.Num() % 3) != 0)
		{
			OutReason = FString::Printf(
				TEXT("triangles=%d is not a non-empty multiple of 3"),
				Mesh.Triangles.Num());
			return false;
		}
		const int32 MinIndices = 6 * GridRes * GridRes;
		if (Mesh.Triangles.Num() < MinIndices)
		{
			OutReason = FString::Printf(
				TEXT("indices=%d < expected=%d"), Mesh.Triangles.Num(), MinIndices);
			return false;
		}
		if (Mesh.Normals.Num() != Mesh.Vertices.Num()
			|| Mesh.UVs.Num() != Mesh.Vertices.Num()
			|| Mesh.Colors.Num() != Mesh.Vertices.Num()
			|| Mesh.Weights.Num() != Mesh.Vertices.Num())
		{
			OutReason = FString::Printf(
				TEXT("attribute counts v=%d n=%d uv=%d c=%d w=%d"),
				Mesh.Vertices.Num(), Mesh.Normals.Num(), Mesh.UVs.Num(),
				Mesh.Colors.Num(), Mesh.Weights.Num());
			return false;
		}

		for (int32 I = 0; I < Mesh.Vertices.Num(); ++I)
		{
			const FVector& V = Mesh.Vertices[I];
			if (V.ContainsNaN()
				|| !FMath::IsFinite(V.X)
				|| !FMath::IsFinite(V.Y)
				|| !FMath::IsFinite(V.Z))
			{
				OutReason = FString::Printf(TEXT("vertex[%d] is not finite"), I);
				return false;
			}
		}
		for (int32 I = 0; I < Mesh.Triangles.Num(); ++I)
		{
			const int32 Index = Mesh.Triangles[I];
			if (Index < 0 || Index >= Mesh.Vertices.Num())
			{
				OutReason = FString::Printf(
					TEXT("index[%d]=%d outside [0,%d)"),
					I, Index, Mesh.Vertices.Num());
				return false;
			}
		}
		return true;
	}
}

UCosmTerrainLODComponent::UCosmTerrainLODComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	// The orbit and floating-origin subsystems tick in TickObjects, after the
	// normal actor tick groups. Running the quadtree in PostUpdateWork means
	// the planet actor and focus actor are seen in the same frame/frame-drag
	// state, instead of differencing a current focus against last frame's
	// planet position (which made close LOD splits flip with frame rate).
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UCosmTerrainLODComponent::InitPlanet(ACosmPlanetActor* InPlanet)
{
	if (InPlanet)
	{
		// Cross-face fanning relies on the coarse edge midpoint being a real
		// vertex: a fine (level+1) edge spans half of the coarse edge, so its
		// even vertices land on coarse vertices only for an even GridRes.
		GridRes = FMath::Clamp(GridRes & ~1, 4, 64);
		PlanetActor = InPlanet;
		QuadCenterHeightCache.Reset();
		bInitialized = true;

		int32 Level = FixedLODLevel;
		const bool bFixedRequested = FParse::Value(
			FCommandLine::Get(), TEXT("CosmFixedLOD="), Level)
			|| FParse::Param(FCommandLine::Get(), TEXT("CosmFixedLOD"));
		if (bFixedRequested)
		{
			SetFixedLOD(true, Level);
			UE_LOG(LogTemp, Display,
				TEXT("CosmTerrainLOD: fixed LOD enabled at level %d (%d chunks/face)"),
				FixedLODLevel, 1 << FixedLODLevel);
		}
		bUnlitTerrain = FParse::Param(
			FCommandLine::Get(), TEXT("CosmUnlitTerrain"));
		if (bUnlitTerrain)
		{
			UE_LOG(LogTemp, Display,
				TEXT("CosmTerrainLOD: unlit vertex-color material enabled"));
		}
		bFlatColor = FParse::Param(
			FCommandLine::Get(), TEXT("CosmFlatColor"));
		if (bFlatColor)
		{
			UE_LOG(LogTemp, Display,
				TEXT("CosmTerrainLOD: flat white vertex color enabled"));
		}
		bWireframe = FParse::Param(
			FCommandLine::Get(), TEXT("CosmWireframe"));
		if (bWireframe)
		{
			UE_LOG(LogTemp, Display,
				TEXT("CosmTerrainLOD: wireframe material enabled"));
		}
		bNoSkirts = FParse::Param(
			FCommandLine::Get(), TEXT("CosmNoSkirts"));
		if (bNoSkirts)
		{
			UE_LOG(LogTemp, Display,
				TEXT("CosmTerrainLOD: crack flanges disabled"));
		}
	}
}

void UCosmTerrainLODComponent::SetFixedLOD(bool bEnabled, int32 Level)
{
	CosmPerf::AddCounter(GetPqsPerfMetrics().FixedLodCount);
	bFixedLOD = bEnabled;
	if (bFixedLOD)
	{
		FixedLODLevel = FMath::Clamp(Level, 0, FMath::Max(MaxLODLevel, 0));
	}
	// Drop transient walk/build state; cached chunks remain valid.
	BuildQueue.Reset();
	QueuedSet.Reset();
	FrameLeaves.Reset();
	DisplayLeaves.Reset();
	SplitNodes.Reset();
	PrevSplitNodes.Reset();
}

FVector UCosmTerrainLODComponent::ComputeQuadCenterUniM(const FCosmQuadId& Quad, double& OutChunkArcM)
{
	OutChunkArcM = 0.0;

	const ACosmPlanetActor* Planet = PlanetActor.Get();
	if (!Planet || !Planet->GetSampler() || !Planet->GetPlanetDefinition())
	{
		return FVector::ZeroVector;
	}

	const double RadiusM = Planet->GetPlanetDefinition()->RadiusMeters;
	OutChunkArcM = CosmQuadArcMeters(Quad.Level, RadiusM);

	const double Inv = 1.0 / static_cast<double>(1ULL << Quad.Level);
	const FVector Dir = CosmQuadDir(
		Quad.Face, (Quad.X + 0.5) * Inv, (Quad.Y + 0.5) * Inv);

	// The quadtree visits nodes every frame, so sample the noise stack only
	// once per quad. Using the datum sphere here would lose high-altitude
	// detail (a 4.9 km-high landing site would stop at L12 instead of L15),
	// so keep the real center height but cache it.
	const uint64 Key = Quad.Key();
	double HeightM = 0.0;
	if (const double* Cached = QuadCenterHeightCache.Find(Key))
	{
		HeightM = *Cached;
	}
	else
	{
		HeightM = Planet->GetSampler()->GetHeightMeters(Dir);
		if (CosmPlanetVisual::UsesPqsWater(*Planet->GetPlanetDefinition()))
		{
			HeightM = FMath::Max(HeightM, Planet->GetPlanetDefinition()->SeaLevelMeters);
		}
		if (QuadCenterHeightCache.Num() > 200000)
		{
			QuadCenterHeightCache.Reset();
		}
		QuadCenterHeightCache.Add(Key, HeightM);
	}
	return Planet->GetUniversePosMeters() + Dir * (RadiusM + HeightM);
}

void UCosmTerrainLODComponent::UpdateQuadtree()
{
	FCosmPerfDurationScope PerfScope(GetPqsPerfMetrics().QuadtreeMs);
	const ACosmPlanetActor* Planet = PlanetActor.Get();
	UWorld* World = GetWorld();
	if (!Planet || !Planet->GetPlanetDefinition() || !World)
	{
		return;
	}

	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Origin)
	{
		return;
	}

	const AActor* Focus = Origin->GetFocusActor();
	if (!Focus)
	{
		return;
	}

	const FVector PlanetUniM = Planet->GetUniversePosMeters();

	// Quad directions, cached centers and collision ranges all use body-fixed axes.
	// Keep the translation anchor for distance calculations, undo the planet spin once.
	CurrentFocusRelM = Planet->GetActorQuat().UnrotateVector(
		Focus->GetActorLocation() - Planet->GetActorLocation()) / 100.0;
	const FVector FocusUniM = PlanetUniM + CurrentFocusRelM;
	const double PlanetRadiusM = Planet->GetPlanetDefinition()->RadiusMeters;
	const double CamAltM = FMath::Max(CurrentFocusRelM.Size() - PlanetRadiusM, 100.0);

	// Rebuild the work queue every frame from the current leaf set. A chunk
	// that stopped being a leaf must not keep consuming build budget, and the
	// nearest-first ShowLeaf order becomes the streaming priority.
	BuildQueue.Reset();
	QueuedSet.Reset();
	CollisionBuildsThisFrame = 0;
	NeighborChecksThisFrame = 0;

	// Hysteresis reads the PREVIOUS frame's split set. The current set is
	// rebuilt below and must not be consulted while deciding this frame's
	// splits (that made SplitHysteresis unreachable).
	PrevSplitNodes = MoveTemp(SplitNodes);
	SplitNodes.Reset();

	FrameLeaves.Reset();
	for (uint8 Face = 0; Face < 6; ++Face)
	{
		CollectLeaves(FCosmQuadId::RootOfFace(Face), FocusUniM, CamAltM, FrameLeaves);
	}

	// Strict KSP-style rule: adjacent leaves may differ by at most one LOD.
	// We enforce it by splitting the coarser side, never by dropping detail
	// under the camera.
	EnforceNeighborLodConstraint(FrameLeaves);

	// Build/show the nearest leaves first so the horizon fills in around the
	// player instead of streaming the far side of the planet.
	TArray<FCosmQuadId> Leaves;
	Leaves.Reserve(FrameLeaves.Num());
	for (const TPair<uint64, FCosmQuadId>& Pair : FrameLeaves)
	{
		Leaves.Add(Pair.Value);
	}
	const FVector FocusDir = CurrentFocusRelM.GetSafeNormal();
	Leaves.Sort([&FocusDir](const FCosmQuadId& A, const FCosmQuadId& B)
	{
		const double DotA = FVector::DotProduct(CosmSurfaceTiles::QuadCenterDir(A), FocusDir);
		const double DotB = FVector::DotProduct(CosmSurfaceTiles::QuadCenterDir(B), FocusDir);
		return DotA > DotB;
	});

	// While a split is still streaming, its built siblings must NOT render on
	// top of the parent fallback: overlapping coplanar chunks z-fight into the
	// dark rectangular seams seen during descent. Pick one nearest built
	// ancestor per unfinished leaf, then suppress every descendant of it.
	TSet<uint64> FallbackKeys;
	for (const FCosmQuadId& Quad : Leaves)
	{
		if (IsChunkBuilt(Quad))
		{
			continue;
		}
		for (int32 Level = Quad.Level - 1; Level >= 0; --Level)
		{
			const int32 Shift = Quad.Level - Level;
			const FCosmQuadId Ancestor(
				Quad.Face,
				static_cast<uint8>(Level),
				Quad.X >> Shift,
				Quad.Y >> Shift);
			if (IsChunkBuilt(Ancestor))
			{
				FallbackKeys.Add(Ancestor.Key());
				break;
			}
		}
	}

	auto IsUnderFallback = [&FallbackKeys](const FCosmQuadId& Quad)
	{
		for (int32 Level = Quad.Level - 1; Level >= 0; --Level)
		{
			const int32 Shift = Quad.Level - Level;
			const FCosmQuadId Ancestor(
				Quad.Face,
				static_cast<uint8>(Level),
				Quad.X >> Shift,
				Quad.Y >> Shift);
			if (FallbackKeys.Contains(Ancestor.Key()))
			{
				return true;
			}
		}
		return false;
	};

	// DisplayLeaves is the set that actually contributes pixels this frame:
	// built desired leaves plus fallback ancestors. This is the authoritative
	// neighbour set for fanning queries; using FrameLeaves here would fan to
	// neighbours that are still streaming and leave a visible crack at the
	// frontier.
	DisplayLeaves.Reset();
	for (const FCosmQuadId& Quad : Leaves)
	{
		if (IsUnderFallback(Quad))
		{
			continue;
		}
		if (IsChunkBuilt(Quad))
		{
			DisplayLeaves.Add(Quad.Key(), Quad);
		}
	}
	for (const uint64 FallbackKey : FallbackKeys)
	{
		if (const FCosmChunkEntry* Entry = Chunks.Find(static_cast<int64>(FallbackKey));
			Entry && !IsUnderFallback(Entry->Quad))
		{
			DisplayLeaves.Add(FallbackKey, Entry->Quad);
		}
	}

	HoleLeafCount = 0;
	VisibleHoleLeafCount = 0;
	for (const FCosmQuadId& Quad : Leaves)
	{
		if (!IsUnderFallback(Quad) && !IsChunkBuilt(Quad))
		{
			++HoleLeafCount;
			const double ChunkArcM = CosmQuadArcMeters(Quad.Level, PlanetRadiusM);
			if (bFixedLOD || !IsBeyondHorizon(CosmSurfaceTiles::QuadCenterDir(Quad),
				ChunkArcM, FocusDir, CamAltM, PlanetRadiusM))
			{
				++VisibleHoleLeafCount;
			}
		}
	}

	// All desired leaves stream in; the ones already built can render now.
	for (const FCosmQuadId& Quad : Leaves)
	{
		QueueChunk(Quad);
	}

	// Check fallback ancestors first: they sit at the streaming frontier and
	// are the most likely place for a visual crack to be on screen.
	for (const uint64 FallbackKey : FallbackKeys)
	{
		if (DisplayLeaves.Contains(FallbackKey))
		{
			ShowLeaf(DisplayLeaves.FindChecked(FallbackKey));
		}
	}

	for (const FCosmQuadId& Quad : Leaves)
	{
		if (DisplayLeaves.Contains(Quad.Key()))
		{
			ShowLeaf(Quad);
		}
	}
}

void UCosmTerrainLODComponent::CollectLeaves(
	const FCosmQuadId& Quad,
	const FVector& FocusUniM,
	double CamAltM,
	TMap<uint64, FCosmQuadId>& OutLeaves)
{
	// Fixed-LOD QA mode: no distance test, no horizon cull, no split/merge.
	// Every face is a complete same-level leaf set.
	if (bFixedLOD)
	{
		if (Quad.Level < FixedLODLevel)
		{
			for (int32 ChildIdx = 0; ChildIdx < 4; ++ChildIdx)
			{
				CollectLeaves(Quad.Child(ChildIdx), FocusUniM, CamAltM, OutLeaves);
			}
			return;
		}
		OutLeaves.Add(Quad.Key(), Quad);
		return;
	}

	double ChunkArcM = 0.0;
	const FVector ChunkCenterUniM = ComputeQuadCenterUniM(Quad, ChunkArcM);

	// Horizon culling (skipped near the ground where everything is close).
	if (CamAltM > HorizonCullMinAltitudeM)
	{
		const ACosmPlanetActor* Planet = PlanetActor.Get();
		if (Planet)
		{
			const FVector PlanetUniM = Planet->GetUniversePosMeters();
			const double PlanetRadiusM = Planet->GetRadiusMeters();
			const FVector CamDirUni = (FocusUniM - PlanetUniM).GetSafeNormal();
			const FVector ChunkDirUni = (ChunkCenterUniM - PlanetUniM).GetSafeNormal();
			if (IsBeyondHorizon(ChunkDirUni, ChunkArcM, CamDirUni, CamAltM, PlanetRadiusM))
			{
				// Culled: not touched this frame => the sweep hides any built chunk.
				return;
			}
		}
	}

	if (Quad.Level < MaxLODLevel && ShouldSplitQuad(Quad, ChunkCenterUniM, ChunkArcM, FocusUniM))
	{
		SplitNodes.Add(Quad.Key());
		for (int32 ChildIdx = 0; ChildIdx < 4; ++ChildIdx)
		{
			CollectLeaves(Quad.Child(ChildIdx), FocusUniM, CamAltM, OutLeaves);
		}
		return;
	}

	OutLeaves.Add(Quad.Key(), Quad);
}

void UCosmTerrainLODComponent::EnforceNeighborLodConstraint(TMap<uint64, FCosmQuadId>& Leaves)
{
	// Fixed-LOD leaves are all the same level by construction.
	if (bFixedLOD)
	{
		return;
	}

	// Splitting the coarse side can create a new coarse/fine pair one level
	// further out, so iterate until the whole visible set is consistent.
	constexpr int32 MaxPasses = 16;
	constexpr int32 MaxConstrainedLeaves = 6000;

	for (int32 Pass = 0; Pass < MaxPasses; ++Pass)
	{
		TArray<FCosmQuadId> ToSplit;
		ToSplit.Reserve(Leaves.Num() / 8 + 4);

		for (const TPair<uint64, FCosmQuadId>& Pair : Leaves)
		{
			const FCosmQuadId& Leaf = Pair.Value;
			if (Leaf.Level + 1 >= MaxLODLevel)
			{
				continue;
			}

			const FCosmChunkNeighborLevels Neighbors = QueryNeighborLevels(Leaf, Leaves, true);
			const bool bTooCoarse =
				(Neighbors.South != CosmNoNeighborLevel && Neighbors.South > Leaf.Level + 1)
				|| (Neighbors.North != CosmNoNeighborLevel && Neighbors.North > Leaf.Level + 1)
				|| (Neighbors.West != CosmNoNeighborLevel && Neighbors.West > Leaf.Level + 1)
				|| (Neighbors.East != CosmNoNeighborLevel && Neighbors.East > Leaf.Level + 1);
			if (bTooCoarse)
			{
				ToSplit.Add(Leaf);
			}
		}

		if (ToSplit.IsEmpty())
		{
			break;
		}
		if (Leaves.Num() + ToSplit.Num() * 3 > MaxConstrainedLeaves)
		{
			break;
		}

		for (const FCosmQuadId& Leaf : ToSplit)
		{
			if (Leaves.Remove(Leaf.Key()) == 0)
			{
				continue;
			}
			SplitNodes.Add(Leaf.Key());
			for (int32 ChildIdx = 0; ChildIdx < 4; ++ChildIdx)
			{
				const FCosmQuadId Child = Leaf.Child(ChildIdx);
				Leaves.Add(Child.Key(), Child);
			}
		}
	}
}

bool UCosmTerrainLODComponent::FindCoveringLeaf(
	const TMap<uint64, FCosmQuadId>& Leaves,
	uint8 Face,
	double U,
	double V,
	FCosmQuadId& OutLeaf) const
{
	if (U < 0.0 || U > 1.0 || V < 0.0 || V > 1.0)
	{
		return false;
	}

	for (int32 Level = 0; Level <= MaxLODLevel; ++Level)
	{
		const uint32 Side = 1u << Level;
		const uint32 QX = FMath::Clamp(
			static_cast<uint32>(FMath::FloorToInt(U * Side)), 0u, Side - 1u);
		const uint32 QY = FMath::Clamp(
			static_cast<uint32>(FMath::FloorToInt(V * Side)), 0u, Side - 1u);
		const FCosmQuadId Candidate(Face, static_cast<uint8>(Level), QX, QY);
		if (const FCosmQuadId* Found = Leaves.Find(Candidate.Key()))
		{
			OutLeaf = *Found;
			return true;
		}
	}
	return false;
}

FCosmChunkNeighborLevels UCosmTerrainLODComponent::QueryNeighborLevels(
	const FCosmQuadId& Quad,
	const TMap<uint64, FCosmQuadId>& Leaves,
	bool bAllowCrossFace) const
{
	FCosmChunkNeighborLevels Result;
	const double Inv = 1.0 / static_cast<double>(1ULL << Quad.Level);
	const double U0 = Quad.X * Inv;
	const double U1 = (Quad.X + 1) * Inv;
	const double V0 = Quad.Y * Inv;
	const double V1 = (Quad.Y + 1) * Inv;
	// Probe just across the edge. A quarter of a coarse chunk can skip
	// the very fine neighbour that should trigger a balancing split.
	const double Eps = 0.25 / static_cast<double>(1ULL << MaxLODLevel);

	auto Lookup = [&](uint8 Face, double U, double V, FCosmQuadId& OutLeaf)
	{
		// Prefer the visible ancestor at streaming frontiers. Where there
		// is no visible mesh yet, prepare the edge for its queued neighbour
		// instead of adding a temporary flange and rebuilding both chunks.
		return FindCoveringLeaf(Leaves, Face, U, V, OutLeaf)
			|| (&Leaves == &DisplayLeaves && FindCoveringLeaf(FrameLeaves, Face, U, V, OutLeaf));
	};

	auto QueryPoint = [&](double U, double V, FCosmQuadId& OutLeaf) -> bool
	{
		if (U >= 0.0 && U <= 1.0 && V >= 0.0 && V <= 1.0)
		{
			return Lookup(Quad.Face, U, V, OutLeaf);
		}
		if (!bAllowCrossFace)
		{
			return false;
		}
		// Outside this face's UV square: project the point through the cube to
		// find the neighbouring face, then query that face's leaf set using the
		// exact direction UV. Using the containing max-LOD cell center (the old
		// code) frequently landed just outside the actual leaf and reported
		// Unknown, forcing a skirt on every cube-face seam.
		const FVector Dir = CosmQuadDir(Quad.Face, U, V);
		const FCosmQuadId Sample = CosmSurfaceTiles::FindQuadForDir(Dir, MaxLODLevel);
		double FaceU = 0.5;
		double FaceV = 0.5;
		if (!CosmSurfaceTiles::ProjectDirToFace(Sample.Face, Dir, FaceU, FaceV))
		{
			return false;
		}
		// Exact cube-edge directions can land a few ulps outside [0,1].
		// FindCoveringLeaf rejects those, which made every face seam look
		// Unknown and forced a skirt.
		FaceU = FMath::Clamp(FaceU, 0.0, 1.0);
		FaceV = FMath::Clamp(FaceV, 0.0, 1.0);
		return Lookup(Sample.Face, FaceU, FaceV, OutLeaf);
	};

	// Sample three points along each edge: one fine neighbour can cover only
	// half of a coarse edge (with its sibling covering the other half), so a
	// single midpoint probe would miss the worst LOD jump.
	auto QueryEdgeMax = [&](double UStart, double VStart, double UDelta, double VDelta) -> uint8
	{
		uint8 MaxLevel = CosmNoNeighborLevel;
		for (int32 Sample = 1; Sample <= 3; ++Sample)
		{
			const double T = static_cast<double>(Sample) * 0.25;
			FCosmQuadId Neighbor;
			if (QueryPoint(UStart + UDelta * T, VStart + VDelta * T, Neighbor))
			{
				// Unknown is 255 and would win every unsigned max.
				MaxLevel = MaxLevel == CosmNoNeighborLevel ? Neighbor.Level : FMath::Max(MaxLevel, Neighbor.Level);
			}
		}
		return MaxLevel;
	};

	// Shared cube edges have the same subdivisions, even when the
	// neighbouring face swaps or reverses its U and V axes.
	const double DU = U1 - U0;
	const double DV = V1 - V0;
	const double HU = DU * 0.5;
	const double HV = DV * 0.5;

	auto MaxLevel = [](uint8 A, uint8 B) -> uint8
	{
		if (A == CosmNoNeighborLevel) { return B; }
		if (B == CosmNoNeighborLevel) { return A; }
		return FMath::Max(A, B);
	};

	Result.SouthA = QueryEdgeMax(U0, V0 - Eps, HU, 0.0);
	Result.SouthB = QueryEdgeMax(U0 + HU, V0 - Eps, HU, 0.0);
	Result.NorthA = QueryEdgeMax(U0, V1 + Eps, HU, 0.0);
	Result.NorthB = QueryEdgeMax(U0 + HU, V1 + Eps, HU, 0.0);
	Result.WestA = QueryEdgeMax(U0 - Eps, V0, 0.0, HV);
	Result.WestB = QueryEdgeMax(U0 - Eps, V0 + HV, 0.0, HV);
	Result.EastA = QueryEdgeMax(U1 + Eps, V0, 0.0, HV);
	Result.EastB = QueryEdgeMax(U1 + Eps, V0 + HV, 0.0, HV);
	Result.South = MaxLevel(Result.SouthA, Result.SouthB);
	Result.North = MaxLevel(Result.NorthA, Result.NorthB);
	Result.West = MaxLevel(Result.WestA, Result.WestB);
	Result.East = MaxLevel(Result.EastA, Result.EastB);
	return Result;
}

void UCosmTerrainLODComponent::ShowLeaf(const FCosmQuadId& Quad)
{
	if (FCosmChunkEntry* Entry = Chunks.Find(static_cast<int64>(Quad.Key())))
	{
		if (Entry->bBuilt)
		{
			// Edge fanning is baked at build time. If the displayed neighbour
			// topology changed since then, the old edge is no longer watertight
			// (a coarse neighbour merged away, or a cross-face seam appeared).
			// Rebuild conservatively, with a per-frame budget, instead of
			// relying on the skirt to hide a topology mismatch.
			ShowEntry(*Entry);
			MaybeRebuildNeighborEdges(*Entry);
			MaybeBuildCollision(*Entry);
		}
	}
}

bool UCosmTerrainLODComponent::ShouldSplitQuad(
	const FCosmQuadId& Quad,
	const FVector& ChunkCenterUniM,
	double ChunkArcM,
	const FVector& FocusUniM) const
{
	// Keep fine refinement local. Small bodies already reach metre samples
	// at L15. Use the same tree for rendering and cooked collision.
	if (Quad.Level >= 15 && ChunkArcM <= GridRes * 1.0) { return false; }
	const double Factor = Quad.Level >= 15 ? FMath::Min<double>(SplitDistanceFactor, 2.1) : SplitDistanceFactor;
	return CosmShouldSplitQuad(
		ChunkArcM, Factor, SplitHysteresis,
		PrevSplitNodes.Contains(Quad.Key()),
		FVector::Dist(FocusUniM, ChunkCenterUniM));
}

bool UCosmTerrainLODComponent::IsBeyondHorizon(const FVector& ChunkDirUni, double ChunkArcM, const FVector& CamDirUni, double CamAltM, double PlanetRadiusM) const
{
	const double CosHorizon = PlanetRadiusM / (PlanetRadiusM + FMath::Max(CamAltM, 1.0));
	const double HorizonAngle = FMath::Acos(FMath::Clamp(CosHorizon, -1.0, 1.0));
	// The full nominal arc bounds the center-to-corner angle, including at
	// cube-face edges where a half-edge angle can cull visible corners.
	const double ChunkCornerAngle = ChunkArcM / FMath::Max(PlanetRadiusM, 1.0);
	const double VisibleAngle = HorizonAngle + ChunkCornerAngle + 0.05;
	return FVector::DotProduct(ChunkDirUni, CamDirUni) < FMath::Cos(VisibleAngle);
}

void UCosmTerrainLODComponent::QueueChunk(const FCosmQuadId& Quad)
{
	const uint64 Key = Quad.Key();
	if (Chunks.Contains(static_cast<int64>(Key)) || QueuedSet.Contains(Key))
	{
		return;
	}
	BuildQueue.Add(Quad);
	QueuedSet.Add(Key);
}

bool UCosmTerrainLODComponent::IsChunkBuilt(const FCosmQuadId& Quad) const
{
	const FCosmChunkEntry* Entry = Chunks.Find(static_cast<int64>(Quad.Key()));
	return Entry && Entry->bBuilt && Entry->bHasSection && Entry->Mesh;
}

void UCosmTerrainLODComponent::ProcessBuildQueue(int32 Budget)
{
	FCosmPerfDurationScope PerfScope(GetPqsPerfMetrics().BuildQueueMs);
	ACosmPlanetActor* Planet = PlanetActor.Get();
	UWorld* World = GetWorld();
	if (!Planet || !World || !Planet->GetSampler() || !Planet->GetPlanetDefinition())
	{
		return;
	}

	// 1) Upload completed worker results on the game thread. Uploading a mesh
	// section is milliseconds of game-thread work, and six of them in one frame is a
	// visible hitch whenever the streaming catches up, so bound the pass by time as
	// well as by count and let the rest spill into the next frames.
	const double UploadStartSec = FPlatformTime::Seconds();
	constexpr double UploadBudgetSec = 0.0025;
	int32 Uploaded = 0;
	for (auto It = PendingBuilds.CreateIterator(); It; ++It)
	{
		if (!It.Value().IsValid() || !It.Value()->Future.IsReady())
		{
			continue;
		}
		if (Uploaded >= Budget
			|| (Uploaded > 0 && FPlatformTime::Seconds() - UploadStartSec > UploadBudgetSec))
		{
			break;
		}

		TSharedPtr<FCosmChunkBuildResult> Result = It.Value()->Future.Get();
		const uint64 TraceId = It.Value()->TraceId;
		It.RemoveCurrent();
		const TCHAR* Outcome = TEXT("Failed");
		if (Result.IsValid() && Result->bSuccess)
		{
			const bool bAlreadyBuilt =
				Chunks.Contains(static_cast<int64>(Result->Quad.Key()));
			// A normal build must not overwrite an existing chunk; a rebuild
			// exists precisely to replace one.
			if (Result->bRebuild || !bAlreadyBuilt)
			{
				UploadChunk(*Result);
				Outcome = TEXT("Uploaded");
				++Uploaded;
			}
			else { Outcome = TEXT("Skipped"); }
		}
		CosmLive::Consume(TraceId,Outcome);
	}

	// 2) Start new worker builds. This is intentionally separate from the
	// upload budget: the pool keeps the game thread free while geometry is
	// generated on worker threads.
	int32 Started = 0;
	while (Started < Budget
		&& PendingBuilds.Num() < FMath::Max(MaxAsyncChunkBuilds, 1)
		&& !BuildQueue.IsEmpty())
	{
		const FCosmQuadId Quad = BuildQueue[0];
		BuildQueue.RemoveAt(0, EAllowShrinking::No);
		QueuedSet.Remove(Quad.Key());
		if (!Chunks.Contains(static_cast<int64>(Quad.Key()))
			&& !PendingBuilds.Contains(Quad.Key()))
		{
			const TMap<uint64, FCosmQuadId>& NeighborSet =
				DisplayLeaves.IsEmpty() ? FrameLeaves : DisplayLeaves;
			// Cross-face levels are safe to fan: the shared cube edge has a
			// linear parameter mapping, and a level+1 chunk spans exactly half
			// of its coarse neighbour's edge. The fine chunk's even vertices
			// therefore land on the coarse vertices; fanning its odd vertices
			// to its own even chord reproduces the coarse edge exactly.
			StartChunkBuild(Quad, QueryNeighborLevels(Quad, NeighborSet, true));
			++Started;
		}
	}
}

void UCosmTerrainLODComponent::StartChunkBuild(
	const FCosmQuadId& Quad,
	const FCosmChunkNeighborLevels& Neighbors,
	bool bRebuild)
{
	ACosmPlanetActor* Planet = PlanetActor.Get();
	if (!Planet || !Planet->GetSampler() || !Planet->GetPlanetDefinition())
	{
		return;
	}

	const int64 Key = static_cast<int64>(Quad.Key());
	if (PendingBuilds.Contains(Quad.Key()))
	{
		return;
	}
	if (!bRebuild && Chunks.Contains(Key))
	{
		return;
	}

	UMaterialInterface* SurfaceMaterial = bWireframe
		? ResolveWireframeMaterial()
		: CosmPlanetVisual::ResolveSurfaceMaterial(Planet->GetPlanetDefinition());
	const bool bTwoSidedMaterial = SurfaceMaterial && SurfaceMaterial->IsTwoSided();

	TSharedPtr<FCosmChunkBuildResult> Result = MakeShared<FCosmChunkBuildResult>();
	Result->Quad = Quad;
	Result->Neighbors = Neighbors;
	Result->bRebuild = bRebuild;

	TSharedPtr<TPromise<TSharedPtr<FCosmChunkBuildResult>>> Promise =
		MakeShared<TPromise<TSharedPtr<FCosmChunkBuildResult>>>();
	TSharedPtr<FCosmPendingChunkBuild> Pending = MakeShared<FCosmPendingChunkBuild>();
	Pending->Future = Promise->GetFuture();
	PendingBuilds.Add(Quad.Key(), Pending);

	const UCosmTerrainSampler* Sampler = Planet->GetSampler();
	const UPlanetDefinition* Definition = Planet->GetPlanetDefinition();
	const int32 Resolution = GridRes;
	const bool bAddSkirts = !bNoSkirts;

	CosmPerf::AddCounter(GetPqsPerfMetrics().ChunkBuildCount);
	if (CosmLive::Enabled()) { Pending->TraceId = CosmLive::Submit(GetWorld()->GetUniqueID(),FString::Printf(TEXT("PQS L%d"),Quad.Level)); }
	Async(EAsyncExecution::ThreadPool,
		[TraceId = Pending->TraceId, Result, Promise, Sampler, Definition, Resolution, Enqueued = FPlatformTime::Seconds(),
			bTwoSidedMaterial, Neighbors, bAddSkirts]()
		{
			// Use the planet center as the mesh build origin. The result stays
			// body-relative even if the planet moves before the upload.
			CosmLive::StartJob(TraceId);
			const double BuildStartSec = FPlatformTime::Seconds();
			Result->QueueMs = (BuildStartSec-Enqueued)*1000.;
			Result->bSuccess = CosmBuildChunkMesh(
				*Sampler, *Definition, FVector::ZeroVector, Result->Quad, Resolution,
				Result->MeshData, Result->CenterRelM, Result->CenterHeightM,
				bTwoSidedMaterial, Neighbors, /*bFanEdges=*/true,
				bAddSkirts);
			Result->BuildMs = (FPlatformTime::Seconds() - BuildStartSec) * 1000.0;
			CosmLive::FinishJob(TraceId);
			Promise->SetValue(Result);
		});
}

UProceduralMeshComponent* UCosmTerrainLODComponent::AcquireChunkMesh()
{
	ACosmPlanetActor* Planet = PlanetActor.Get();
	if (!Planet)
	{
		return nullptr;
	}

	UProceduralMeshComponent* MeshComp = nullptr;
	while (!ChunkMeshPool.IsEmpty())
	{
		MeshComp = ChunkMeshPool.Pop(EAllowShrinking::No).Get();
		if (IsValid(MeshComp))
		{
			break;
		}
		MeshComp = nullptr;
	}

	if (!MeshComp)
	{
		MeshComp = NewObject<UProceduralMeshComponent>(GetOwner());
		if (!MeshComp)
		{
			return nullptr;
		}
		MeshComp->SetMobility(EComponentMobility::Movable);
		MeshComp->bUseAsyncCooking = true;
		// Visual/physics split: this mesh is render-only. Its coarse twin owns
		// collision, so simplifying/streaming the visual LOD cannot poke
		// physics through the ground.
		MeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		MeshComp->SetCastShadow(false);
		GetOwner()->AddInstanceComponent(MeshComp);
		MeshComp->AttachToComponent(
			Planet->GetRootComponent(), FAttachmentTransformRules::KeepRelativeTransform);
		MeshComp->RegisterComponent();
	}

	MeshComp->SetVisibility(false, true);
	MeshComp->ClearAllMeshSections();
	return MeshComp;
}

void UCosmTerrainLODComponent::UploadChunk(const FCosmChunkBuildResult& Result)
{
	FCosmPerfDurationScope PerfScope(GetPqsPerfMetrics().ChunkUploadMs);
	LastQueueMs = Result.QueueMs;
	LastWorkerMs = Result.BuildMs;
	CosmPerf::RecordDuration(GetPqsPerfMetrics().ChunkBuildMs, Result.BuildMs);
	ACosmPlanetActor* Planet = PlanetActor.Get();
	if (!Planet)
	{
		return;
	}

	const FVector CenterRelCm = Result.CenterRelM * 100.0;

	const int64 Key = static_cast<int64>(Result.Quad.Key());
	FCosmChunkEntry* Existing = Chunks.Find(Key);

	if (bValidateChunkMesh)
	{
		FString Reason;
		if (!ValidateChunkMeshData(Result.MeshData, GridRes, Reason))
		{
			++FailedChunkBuilds;
			UE_LOG(LogTemp, Error,
				TEXT("CosmTerrain: invalid mesh rejected quad face=%u level=%u x=%u y=%u: %s"),
				Result.Quad.Face, Result.Quad.Level,
				Result.Quad.X, Result.Quad.Y, *Reason);
			// Keep the old section if this was a rebuild. Never replace a good
			// chunk with an empty/partial section.
			return;
		}
	}

	const int32 OldVertexCount = Existing ? Existing->VertexCount : 0;
	const int32 OldTriangleCount = Existing ? Existing->TriangleCount : 0;
	const bool bOldBoundsMismatch = Existing ? Existing->bBoundsMismatch : false;

	UProceduralMeshComponent* MeshComp = Existing ? Existing->Mesh.Get() : nullptr;
	const bool bReplacing = MeshComp != nullptr;
	if (!MeshComp)
	{
		MeshComp = AcquireChunkMesh();
	}
	if (!MeshComp)
	{
		return;
	}

	bool bWeights = false;
	bool bGeometryDetail = false;
	UMaterialInterface* SurfaceMaterial = bWireframe
		? ResolveWireframeMaterial()
		: (bUnlitTerrain
			? CosmPlanetVisual::ResolveUnlitVertexColorMaterial()
			: CosmPlanetVisual::ResolveSurfaceMaterial(Planet->GetPlanetDefinition(), &bWeights, &bGeometryDetail));
	TArray<FVector2D> DetailPlanar;
	TArray<FVector2D> DetailHeightMask;
	TArray<FVector2D> DetailRelief;
	if (bGeometryDetail && !bFlatColor && !bWireframe && !bUnlitTerrain)
	{
		const UPlanetDefinition* Def = Planet->GetPlanetDefinition();
		const FCosmChunkMeshData& Mesh = Result.MeshData;
		const int32 Count = Mesh.Vertices.Num();
		if (Def && Mesh.Weights.Num() == Count && Mesh.Normals.Num() == Count)
		{
			DetailPlanar.Reserve(Count);
			DetailHeightMask.Reserve(Count);
			DetailRelief.Reserve(Count);
			const bool bMoon = Def->SurfaceProfile.StyleId == TEXT("regolith");
			const FVector Phase = Result.CenterRelM.GridSnap(256.0);
			for (int32 I = 0; I < Count; ++I)
			{
				// Subtract one constant per chunk so adjacent chunks differ by
				// whole 256 m noise periods and stay seam-free in float precision.
				const FVector BodyM = Result.CenterRelM + Mesh.Vertices[I] * 0.01;
				const FVector P = BodyM - Phase;
				const double Radius = BodyM.Size();
				const double Radial = Radius > 1.0
					? (Mesh.Normals[I] | BodyM) / Radius : 1.0;
				DetailPlanar.Emplace(P.X, P.Y);
				DetailHeightMask.Emplace(P.Z, bMoon ? -1.0 : double(Mesh.Weights[I].A));
				DetailRelief.Emplace(1.0 - FMath::Clamp(Radial, -1.0, 1.0),
					Radius - Def->RadiusMeters - Def->SeaLevelMeters);
			}
		}
	}
	const UPlanetDefinition* Definition = Planet->GetPlanetDefinition();
	static const bool bSkipDetail = FParse::Param(FCommandLine::Get(), TEXT("CosmNoSurfaceDetail"));

	if (!bGeometryDetail && !bSkipDetail && !bFlatColor && !bUnlitTerrain && !bWireframe && Definition
		&& Definition->Recipe.Kind == FCosmPlanetRecipe::EKind::Earth
		&& Definition->TerrainMaterial.IsNull() && Definition->WeightMaterial.IsNull())
	{
		static TWeakObjectPtr<UMaterialInterface> Detail;
		if (!Detail.IsValid())
		{
			Detail = LoadObject<UMaterialInterface>(nullptr,
				TEXT("/Game/CosmTerrain/M_SurfaceDetail.M_SurfaceDetail"));
		}
		if (Detail.IsValid())
		{
			// Wrap only the centre, never individual vertices inside a triangle.
			// Split each metre coordinate into two half UVs so even a far-away
			// camera origin cannot quantize our centimetre-scale surface noise.
			auto Wrap = [](double M) { return M - 8192.0 * FMath::RoundToDouble(M / 8192.0); };
			auto Pack = [](double M)
			{
				const float High = static_cast<float>(FFloat16(static_cast<float>(M / 64.0)));
				return FVector2D(High, M - 64.0 * High);
			};
			const FVector& C = Result.CenterRelM;
			const FVector Offset(Wrap(C.X), Wrap(C.Y), Wrap(C.Z));
			DetailPlanar.Reserve(Result.MeshData.Vertices.Num());
			DetailHeightMask.Reserve(Result.MeshData.Vertices.Num());
			DetailRelief.Reserve(Result.MeshData.Vertices.Num());
			for (const FVector& VertexCm : Result.MeshData.Vertices)
			{
				const FVector M = Offset + VertexCm * 0.01;
				DetailPlanar.Add(Pack(M.X));
				DetailHeightMask.Add(Pack(M.Y));
				DetailRelief.Add(Pack(M.Z));
			}
			SurfaceMaterial = Detail.Get();
		}
	}
	TArray<FLinearColor> DebugColors;
	if (bFlatColor)
	{
		DebugColors.Init(FLinearColor::White, Result.MeshData.Vertices.Num());
	}
	const TArray<FLinearColor>& VertexColors = bFlatColor
		? DebugColors : (bWeights ? Result.MeshData.Weights : Result.MeshData.Colors);

	// Pooled chunks must inherit the same rotation as newly attached chunks.
	MeshComp->SetRelativeLocationAndRotation(CenterRelCm, FQuat::Identity);
	// Double buffer the section. A rebuild writes the inactive section and only then
	// clears the one that was on screen, so the render thread never sees a chunk with
	// no drawable section - the one-frame hole that reads as flicker while streaming.
	const int32 PreviousSection = Existing ? Existing->ActiveSection : 0;
	const int32 WriteSection = Existing ? (1 - PreviousSection) : 0;
	MeshComp->CreateMeshSection_LinearColor(
		WriteSection, Result.MeshData.Vertices, Result.MeshData.Triangles,
		Result.MeshData.Normals, Result.MeshData.UVs,
		DetailPlanar, DetailHeightMask, DetailRelief, VertexColors,
		TArray<FProcMeshTangent>(), false);

	if (SurfaceMaterial)
	{
		MeshComp->SetMaterial(WriteSection, SurfaceMaterial);
	}

	FBox ExpectedBounds(ForceInit);
	for (const FVector& Vertex : Result.MeshData.Vertices)
	{
		ExpectedBounds += Vertex;
	}
	const FBoxSphereBounds ActualBounds =
		MeshComp->CalcBounds(FTransform::Identity);
	const FBox ActualBox(
		ActualBounds.Origin - ActualBounds.BoxExtent,
		ActualBounds.Origin + ActualBounds.BoxExtent);
	const bool bBoundsMismatch = !ExpectedBounds.IsValid
		|| !ActualBox.IsValid
		|| !ActualBox.Min.Equals(ExpectedBounds.Min, 1.0)
		|| !ActualBox.Max.Equals(ExpectedBounds.Max, 1.0);
	const bool bHasSection = MeshComp->GetNumSections() > 0;

	FCosmChunkEntry& Entry = Chunks.FindOrAdd(Key);
	Entry.Quad = Result.Quad;
	Entry.Mesh = MeshComp;
	Entry.CenterRelM = Result.CenterRelM;
	Entry.CenterHeightM = Result.CenterHeightM;
	Entry.Neighbors = Result.Neighbors;
	Entry.bBuilt = true;
	Entry.bHasSection = bHasSection;
	Entry.ActiveSection = WriteSection;
	if (Existing && PreviousSection != WriteSection)
	{
		MeshComp->ClearMeshSection(PreviousSection);
	}
	Entry.bBoundsMismatch = bBoundsMismatch;
	if (!bReplacing)
	{
		Entry.bVisible = false;
	}
	Entry.LastAccessFrame = FrameCounter;
	Entry.LastNeighborCheckFrame = FrameCounter;

	TotalVertices -= OldVertexCount;
	TotalTriangles -= OldTriangleCount;
	Entry.VertexCount = Result.MeshData.Vertices.Num();
	Entry.TriangleCount = Result.MeshData.Triangles.Num() / 3;
	TotalVertices += Entry.VertexCount;
	TotalTriangles += Entry.TriangleCount;
	if (bOldBoundsMismatch)
	{
		--BoundsMismatchChunks;
	}
	if (bBoundsMismatch)
	{
		++BoundsMismatchChunks;
		UE_LOG(LogTemp, Warning,
			TEXT("CosmTerrain: bounds mismatch quad face=%u level=%u x=%u y=%u expected=(%s,%s) actual=(%s,%s)"),
			Result.Quad.Face, Result.Quad.Level, Result.Quad.X, Result.Quad.Y,
			*ExpectedBounds.Min.ToString(), *ExpectedBounds.Max.ToString(),
			*ActualBox.Min.ToString(), *ActualBox.Max.ToString());
	}
	if (!bHasSection)
	{
		UE_LOG(LogTemp, Error,
			TEXT("CosmTerrain: chunk has no mesh section quad face=%u level=%u x=%u y=%u"),
			Result.Quad.Face, Result.Quad.Level, Result.Quad.X, Result.Quad.Y);
	}
	++MeshUpdatesThisFrame;
	++MeshUpdatesTotal;

	// The collision twin is a separate component (so visual streaming can
	// never be blocked by physics cooking), but it must describe the exact
	// same surface. If the visual edge topology changed, rebuild it now.
	if (bReplacing && Entry.bCollisionBuilt)
	{
		BuildCollisionChunk(Result.Quad, Entry, /*bForce=*/true);
	}
}

void UCosmTerrainLODComponent::ReleaseChunkMesh(FCosmChunkEntry& Entry)
{
	TotalVertices -= Entry.VertexCount;
	TotalTriangles -= Entry.TriangleCount;
	if (Entry.bBoundsMismatch)
	{
		--BoundsMismatchChunks;
	}
	Entry.VertexCount = 0;
	Entry.TriangleCount = 0;
	Entry.bHasSection = false;
	Entry.bBoundsMismatch = false;

	ACosmPlanetActor* Planet = PlanetActor.Get();
	if (!Entry.Mesh)
	{
		return;
	}

	Entry.Mesh->SetVisibility(false, true);
	Entry.Mesh->ClearAllMeshSections();
	if (ChunkMeshPool.Num() < MaxPooledChunkMeshes)
	{
		ChunkMeshPool.Add(Entry.Mesh);
	}
	else if (AActor* Owner = GetOwner())
	{
		Owner->RemoveInstanceComponent(Entry.Mesh);
		Entry.Mesh->DestroyComponent();
	}
	Entry.Mesh = nullptr;
	(void)Planet;
}

void UCosmTerrainLODComponent::BuildCollisionChunk(
	const FCosmQuadId& Quad,
	FCosmChunkEntry& Entry,
	bool bForce)
{
	FCosmPerfDurationScope PerfScope(GetPqsPerfMetrics().CollisionBuildMs);
	ACosmPlanetActor* Planet = PlanetActor.Get();
	if (!Planet || (Entry.bCollisionBuilt && !bForce)
		|| !Planet->GetSampler() || !Planet->GetPlanetDefinition())
	{
		return;
	}
	CosmPerf::AddCounter(GetPqsPerfMetrics().CollisionBuildCount);

	FCosmChunkMeshData MeshData;
	FVector CenterRelM = FVector::ZeroVector;
	double CenterHeightM = 0.0;
	// CollisionGridRes=0 is the exact visual mesh. A nonzero value is an
	// explicitly experimental lower-resolution twin; it still shares the
	// height field and edge fanning, but its interior is a coarser chord.
	const int32 PhysRes = CollisionGridRes <= 0
		? GridRes : FMath::Clamp(CollisionGridRes, 2, GridRes);
	if (!CosmBuildChunkCollisionMesh(
		*Planet->GetSampler(), *Planet->GetPlanetDefinition(),
		FVector::ZeroVector, Quad, PhysRes, MeshData,
		CenterRelM, CenterHeightM, Entry.Neighbors))
	{
		return;
	}

	const FVector CenterRelCm = CenterRelM * 100.0;
	Entry.CenterRelM = CenterRelM;

	UProceduralMeshComponent* Collision = Entry.CollisionMesh.Get();
	if (!Collision)
	{
		Collision = NewObject<UProceduralMeshComponent>(GetOwner());
		if (!Collision)
		{
			return;
		}
		Collision->SetMobility(EComponentMobility::Movable);
		Collision->bUseAsyncCooking = false;
		// Kinematic collision twins follow the simulation pose so target updates
		// generate real surface velocity for contacts and queries.
		Collision->BodyInstance.SetUpdateKinematicFromSimulation(true);
		Collision->SetCollisionProfileName(TEXT("BlockAll"));
		Collision->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Collision->SetGenerateOverlapEvents(false);
		Collision->SetNotifyRigidBodyCollision(true);
		Collision->SetCastShadow(false);
		Collision->SetVisibility(false, true);

		GetOwner()->AddInstanceComponent(Collision);
		// Collision twins are positioned explicitly each frame so their Chaos
		// kinematic targets carry the planet's surface velocity. Parenting them
		// to the planet root would teleport the physics body with the visual
		// rotation and leave zero contact velocity.
		Collision->RegisterComponent();
		Collision->SetWorldLocationAndRotation(
			Planet->GetActorTransform().TransformPosition(CenterRelCm),
			Planet->GetActorQuat(), false, nullptr, ETeleportType::TeleportPhysics);
		Entry.CollisionMesh = Collision;
	}

	Collision->SetWorldLocationAndRotation(
		Planet->GetActorTransform().TransformPosition(CenterRelCm),
		Planet->GetActorQuat(), false, nullptr, ETeleportType::TeleportPhysics);
	// Replacing section 0 also replaces the cooked collision body. This keeps
	// physics and visuals on the same edge topology after a neighbour rebuild.
	TArray<int32> CollisionTriangles = MeshData.Triangles;
	for (int32 I = 0; I + 2 < CollisionTriangles.Num(); I += 3)
	{
		Swap(CollisionTriangles[I + 1], CollisionTriangles[I + 2]);
	}
	Collision->CreateMeshSection_LinearColor(
		0, MeshData.Vertices, CollisionTriangles, MeshData.Normals, MeshData.UVs,
		MeshData.Colors, TArray<FProcMeshTangent>(), true);
	Collision->SetCollisionEnabled(Entry.bVisible
		? ECollisionEnabled::QueryAndPhysics
		: ECollisionEnabled::NoCollision);

	// A freshly cooked triangle mesh starts at rest on the game thread. Seed the
	// kinematic body one physics frame behind its visual pose and target the
	// current pose so the very first step already carries planet surface velocity.
	if (UWorld* World = GetWorld())
	{
		if (FBodyInstance* Body = Collision->GetBodyInstance())
		{
			const FTransform PlanetTM = Planet->GetActorTransform();
			const FQuat PlanetRot = PlanetTM.GetRotation();
			const FVector WorldCenter = PlanetTM.TransformPosition(CenterRelCm);
			const UPlanetDefinition* Def = Planet->GetPlanetDefinition();
			const bool bSpins = ACosmPlanetActor::IsRotationEnabled() && Def
				&& FMath::Abs(Def->RotationPeriodSec) > UE_KINDA_SMALL_NUMBER;
			const FVector Spin = bSpins
				? FCosmBodyFrame::AngularVelocityRadPerSec(Def->RotationPeriodSec, Def->AxialTiltDeg)
				: FVector::ZeroVector;
			const FVector SurfaceVelCmS = FVector::CrossProduct(
				Spin, WorldCenter - Planet->GetActorLocation()) * 100.0;
			double Dt = World->GetDeltaSeconds();
			if (Dt < 1.0e-4)
			{
				Dt = 1.0 / 60.0;
			}
			Dt = FMath::Clamp(Dt, 1.0 / 120.0, 0.1);
			const FTransform CurTM(PlanetRot, WorldCenter);
			const FTransform PrevTM(PlanetRot, WorldCenter - SurfaceVelCmS * Dt);
			// Seed the first physics step with a real Prev->Cur sweep so a newly
			// cooked chunk already carries the planet's surface velocity.
			Body->SetBodyTransform(PrevTM, ETeleportType::TeleportPhysics);
			Body->SetBodyTransform(CurTM, ETeleportType::None);
		}
	}

	Entry.LastCollisionWorldCm = Planet->GetActorTransform().TransformPosition(CenterRelCm);
	Entry.bHasCollisionWorld = true;
	Entry.bCollisionBuilt = true;
}

void UCosmTerrainLODComponent::MaybeBuildCollision(FCosmChunkEntry& Entry)
{
	if (Entry.bCollisionBuilt || !Entry.Mesh || !Entry.bVisible
		|| CollisionBuildsThisFrame >= CollisionChunksPerFrame)
	{
		return;
	}

	// A fallback ancestor can be the visible surface while its high-detail
	// children stream. Level alone is not enough: build a twin for anything
	// displayed near the focus, not just chunks above CollisionLODLevel.
	const bool bHighDetail = Entry.Quad.Level >= CollisionLODLevel;
	const bool bNearFocus = CollisionMaxDistanceM > 0.0
		&& FVector::Dist(Entry.CenterRelM, CurrentFocusRelM)
			<= CollisionMaxDistanceM;
	if (!bHighDetail && !bNearFocus)
	{
		return;
	}

	BuildCollisionChunk(Entry.Quad, Entry);
	++CollisionBuildsThisFrame;
}

bool UCosmTerrainLODComponent::HasReadyCollisionNear(const FVector& FocusRelM, double RadiusM) const
{
	(void)RadiusM;
	for (const TPair<int64, FCosmChunkEntry>& Pair : Chunks)
	{
		const FCosmChunkEntry& Entry = Pair.Value;
		if (!Entry.bVisible || !Entry.bCollisionBuilt
			|| !Entry.CollisionMesh || !Entry.CollisionMesh->IsQueryCollisionEnabled())
		{
			continue;
		}
		const FBodyInstance* Body = Entry.CollisionMesh->GetBodyInstance();
		if (!Body || !Body->IsValidBodyInstance())
		{
			continue;
		}
		const double CenterRadius = Entry.CenterRelM.Size();
		if (CenterRadius <= 1.0)
		{
			continue;
		}
		const FVector Up = Entry.CenterRelM / CenterRadius;
		// Project the vessel root onto the chunk's tangent plane: the root sits
		// ~14 m above the surface and must not fail the chunk's thin radial bounds.
		const FVector FocusOnPlane = FocusRelM - Up * (FVector::DotProduct(FocusRelM, Up) - CenterRadius);
		const FBox LocalBox = Entry.CollisionMesh->CalcBounds(FTransform::Identity).GetBox();
		const FVector FocusChunkLocalCm = (FocusOnPlane - Entry.CenterRelM) * 100.0;
		// The focus must actually sit over this chunk's footprint, not merely a
		// neighbour whose collision finished first.
		if (!LocalBox.ExpandBy(250.0).IsInsideOrOn(FocusChunkLocalCm))
		{
			continue;
		}
		return true;
	}
	return false;
}

void UCosmTerrainLODComponent::SyncCollisionTransforms()
{
	ACosmPlanetActor* Planet = PlanetActor.Get();
	if (!Planet)
	{
		return;
	}
	const FTransform PlanetTM = Planet->GetActorTransform();
	const FQuat PlanetRot = PlanetTM.GetRotation();
	for (TPair<int64, FCosmChunkEntry>& Pair : Chunks)
	{
		FCosmChunkEntry& Entry = Pair.Value;
		UProceduralMeshComponent* Collision = Entry.CollisionMesh.Get();
		if (!Collision)
		{
			continue;
		}
		const FVector WorldLoc = PlanetTM.TransformPosition(Entry.CenterRelM * 100.0);
		// Normal surface spin is fed to Chaos as a kinematic target so contacts
		// see real ground velocity. A world-origin rebase or scripted mapping
		// change moves the target by kilometres; sending that through
		// SetKinematicTarget alone would turn it into a ~5000 km/s sweep and
		// launch any resting hull. Teleport the pose and target together on
		// discontinuities, and let the engine shift actor-owned bodies itself.
		// Compare against the last synced target (the component pose follows the
		// kinematic target immediately, even before the solver steps).
		const bool bJump = !Entry.bHasCollisionWorld
			|| FVector::DistSquared(WorldLoc, Entry.LastCollisionWorldCm) > FMath::Square(10000.0);
		Collision->SetWorldLocationAndRotation(
			WorldLoc, PlanetRot, false, nullptr,
			bJump ? ETeleportType::TeleportPhysics : ETeleportType::None);
		Entry.LastCollisionWorldCm = WorldLoc;
		Entry.bHasCollisionWorld = true;
	}
}

void UCosmTerrainLODComponent::ShowEntry(FCosmChunkEntry& Entry)
{
	if (!Entry.bVisible)
	{
		Entry.bVisible = true;
		if (Entry.Mesh)
		{
			Entry.Mesh->SetVisibility(true, true);
		}
	}
	if (Entry.bCollisionBuilt && Entry.CollisionMesh)
	{
		Entry.CollisionMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	}
	Entry.LastAccessFrame = FrameCounter;
}

bool UCosmTerrainLODComponent::NeedsEdgeRebuild(
	const FCosmChunkNeighborLevels& Baked,
	const FCosmChunkNeighborLevels& Current,
	uint8 QuadLevel)
{
	// The baked edge is correct for one of three states:
	//  - fanned down to a coarser neighbour (Baked < QuadLevel),
	//  - full resolution plus a skirt for an unknown/cross-face neighbour,
	//  - full resolution with no fan for a same/finer neighbour.
	// Any change that moves the required edge away from the baked one can
	// open a T-junction, so rebuild conservatively.
	auto HalfNeedsRebuild = [QuadLevel](uint8 BakedLevel, uint8 CurrentLevel)
	{
		if (CurrentLevel == CosmNoNeighborLevel)
		{
			// Cross-face/unknown: the current mesh needs a skirt. A baked
			// same/finer edge has none.
			return BakedLevel != CosmNoNeighborLevel;
		}
		if (CurrentLevel < QuadLevel)
		{
			// Neighbour is coarser: our edge must fan to exactly its level.
			return BakedLevel != CurrentLevel;
		}
		// Neighbour is same or finer: our edge must be full resolution.
		// Both an obsolete coarse fan and an overlapping temporary flange
		// must go. Changes between same and finer need no geometry update.
		return BakedLevel == CosmNoNeighborLevel || BakedLevel < QuadLevel;
	};

	return HalfNeedsRebuild(Baked.SouthA, Current.SouthA)
		|| HalfNeedsRebuild(Baked.SouthB, Current.SouthB)
		|| HalfNeedsRebuild(Baked.NorthA, Current.NorthA)
		|| HalfNeedsRebuild(Baked.NorthB, Current.NorthB)
		|| HalfNeedsRebuild(Baked.WestA, Current.WestA)
		|| HalfNeedsRebuild(Baked.WestB, Current.WestB)
		|| HalfNeedsRebuild(Baked.EastA, Current.EastA)
		|| HalfNeedsRebuild(Baked.EastB, Current.EastB);
}

void UCosmTerrainLODComponent::MaybeRebuildNeighborEdges(FCosmChunkEntry& Entry)
{
	// All fixed-LOD leaves are the same level; there is no coarse/fine fanning
	// to invalidate. Cross-face skirts are sufficient for streaming holes.
	if (bFixedLOD)
	{
		return;
	}
	if (!Entry.bVisible || !Entry.Mesh || PendingBuilds.Contains(Entry.Quad.Key()))
	{
		return;
	}
	// Rebuilds share the async pool with new chunks. Cap the in-flight count
	// here; otherwise a frontier with many stale edges can start one worker per
	// checked chunk in a single frame.
	if (PendingBuilds.Num() >= FMath::Max(MaxAsyncChunkBuilds, 1))
	{
		return;
	}
	// Checking every visible chunk every frame is wasteful. The displayed
	// topology only changes on split/merge events; a short stagger catches it
	// without turning neighbour queries into a per-frame cost.
	if (FrameCounter - Entry.LastNeighborCheckFrame < 5)
	{
		return;
	}
	if (NeighborChecksThisFrame >= 64)
	{
		return;
	}
	Entry.LastNeighborCheckFrame = FrameCounter;
	++NeighborChecksThisFrame;

	FCosmPerfDurationScope PerfScope(GetPqsPerfMetrics().NeighborRebuildMs);
	CosmPerf::AddCounter(GetPqsPerfMetrics().NeighborCheckCount);
	const FCosmChunkNeighborLevels Current =
		QueryNeighborLevels(Entry.Quad, DisplayLeaves, true);
	if (NeedsEdgeRebuild(Entry.Neighbors, Current, Entry.Quad.Level))
	{
		CosmPerf::AddCounter(GetPqsPerfMetrics().NeighborRebuildCount);
		StartChunkBuild(Entry.Quad, Current, /*bRebuild=*/true);
	}
}

void UCosmTerrainLODComponent::SweepHiddenChunks()
{
	// Anything not touched during this frame's walk gets hidden. This covers
	// horizon-culled, over-split, and stale deep chunks in one pass.
	for (TPair<int64, FCosmChunkEntry>& Pair : Chunks)
	{
		FCosmChunkEntry& Entry = Pair.Value;
		if (Entry.bVisible && Entry.LastAccessFrame != FrameCounter)
		{
			Entry.bVisible = false;
			if (Entry.Mesh)
			{
				Entry.Mesh->SetVisibility(false, true);
			}
			if (Entry.CollisionMesh)
			{
				Entry.CollisionMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
		}
	}
}

void UCosmTerrainLODComponent::ReleaseHiddenChunks()
{
	// Drop every chunk that is not on screen: used when the near terrain is
	// switched off entirely (orbit / shell-only), where keeping the cache costs
	// memory for geometry that will not be drawn again any time soon.
	for (auto It = Chunks.CreateIterator(); It; ++It)
	{
		FCosmChunkEntry& Entry = It.Value();
		if (Entry.bVisible)
		{
			continue;
		}
		ReleaseChunkMesh(Entry);
		if (Entry.CollisionMesh)
		{
			if (AActor* Owner = GetOwner())
			{
				Owner->RemoveInstanceComponent(Entry.CollisionMesh);
			}
			Entry.CollisionMesh->DestroyComponent();
		}
		It.RemoveCurrent();
		CosmPerf::AddCounter(GetPqsPerfMetrics().EvictCount);
	}
}

void UCosmTerrainLODComponent::EvictStaleChunks(int32 KeepAtMost)
{
	// Low-water mark that also respects what is on screen. A fixed fraction of the
	// ceiling ignored the visible set: at low altitude hundreds of chunks are
	// visible, so the margin between the low-water mark and the visible count
	// collapsed and chunks were released moments after they were needed again,
	// which reads as the terrain breaking apart under the craft.
	int32 VisibleChunks = 0;
	for (const TPair<int64, FCosmChunkEntry>& Pair : Chunks)
	{
		if (Pair.Value.bVisible) { ++VisibleChunks; }
	}
	// Keep twice what is on screen. A fixed margin smaller than the visible set put
	// the eviction line inside the working set: chunks were released and rebuilt
	// every pass, which is both a game-thread spike (each rebuild uploads a mesh
	// section) and a one-frame hole where the old section was already gone.
	const int32 KeepVisibleMargin = FMath::Max(VisibleChunks, 400);
	const int32 Target = KeepAtMost >= 0
		? KeepAtMost
		: FMath::Max(FMath::RoundToInt32(MaxCachedChunks * 0.8), VisibleChunks + KeepVisibleMargin);
	if (Chunks.Num() <= Target)
	{
		return;
	}

	struct FEvictCandidate
	{
		int64 Key;
		uint64 LastAccess;
	};

	TArray<FEvictCandidate> Candidates;
	Candidates.Reserve(Chunks.Num());
	for (const TPair<int64, FCosmChunkEntry>& Pair : Chunks)
	{
		// Grace period: a chunk that was visible within the last two seconds is
		// about to be needed again on a moving craft, so dropping it now only buys
		// a rebuild and a visible hole.
		constexpr uint64 EvictGraceFrames = 120;
		if (!Pair.Value.bVisible
			&& FrameCounter > Pair.Value.LastAccessFrame + EvictGraceFrames)
		{
			Candidates.Add({ Pair.Key, Pair.Value.LastAccessFrame });
		}
	}
	Candidates.Sort([](const FEvictCandidate& A, const FEvictCandidate& B) { return A.LastAccess < B.LastAccess; });

	AActor* Owner = GetOwner();
	int32 Excess = Chunks.Num() - Target;
	for (const FEvictCandidate& Candidate : Candidates)
	{
		if (Excess <= 0)
		{
			break;
		}
		if (FCosmChunkEntry* Entry = Chunks.Find(Candidate.Key))
		{
			ReleaseChunkMesh(*Entry);
			if (Entry->CollisionMesh)
			{
				if (Owner)
				{
					Owner->RemoveInstanceComponent(Entry->CollisionMesh);
				}
				Entry->CollisionMesh->DestroyComponent();
			}
			Chunks.Remove(Candidate.Key);
			CosmPerf::AddCounter(GetPqsPerfMetrics().EvictCount);
			--Excess;
		}
	}
}

void UCosmTerrainLODComponent::SetSuppressed(bool bInSuppressed)
{
	if (bSuppressed == bInSuppressed)
	{
		return;
	}
	bSuppressed = bInSuppressed;

	if (bSuppressed)
	{
		DisplayLeaves.Reset();
		// Switching the near terrain off (orbit / shell-only) is the moment to give
		// the surface geometry back instead of holding it until the cap is hit.
		ReleaseHiddenChunks();
		for (TPair<int64, FCosmChunkEntry>& Pair : Chunks)
		{
			FCosmChunkEntry& Entry = Pair.Value;
			if (Entry.bVisible)
			{
				Entry.bVisible = false;
				if (Entry.Mesh)
				{
					Entry.Mesh->SetVisibility(false, true);
				}
				if (Entry.CollisionMesh)
				{
					Entry.CollisionMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				}
			}
		}
	}
}

void UCosmTerrainLODComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Worker builds capture the sampler/planet definition pointers. Do not let
	// the component (and its planet) die while a worker is still sampling them.
	for (const TPair<uint64, TSharedPtr<FCosmPendingChunkBuild>>& Pair : PendingBuilds)
	{
		if (Pair.Value.IsValid() && Pair.Value->Future.IsValid())
		{
			Pair.Value->Future.Wait();
			CosmLive::Consume(Pair.Value->TraceId,TEXT("Discarded"));
		}
	}
	PendingBuilds.Empty();
	Super::EndPlay(EndPlayReason);
}

void UCosmTerrainLODComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	COSM_LIVE(Terrain);
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	FCosmPerfDurationScope PerfScope(GetPqsPerfMetrics().TickMs);
	CosmPerf::AddCounter(GetPqsPerfMetrics().TickCount);

	MeshUpdatesThisFrame = 0;
	if (!bInitialized || bSuppressed || bStreamingFrozen)
	{
		return;
	}
	++FrameCounter;

	UpdateQuadtree();
	ProcessBuildQueue(ChunksBuiltPerFrame);
	SweepHiddenChunks();

	{
		FPqsPerfMetrics& Metrics = GetPqsPerfMetrics();
		CosmPerf::SetGauge(Metrics.BuildQueueLength, BuildQueue.Num());
		CosmPerf::SetGauge(Metrics.PendingBuilds, PendingBuilds.Num());
		CosmPerf::SetGauge(Metrics.DisplayLeaves, DisplayLeaves.Num());
		if ((FrameCounter % 300u) == 0)
		{
			CosmPerf::SetGauge(Metrics.VisibleChunks, GetVisibleChunkCount());
		}
	}

	// Check often: at high warp the view crosses the surface fast, and trimming
	// only four times a second lets the cache overshoot between passes.
	if ((FrameCounter & 63u) == 0)
	{
		EvictStaleChunks();
	}

	if ((FrameCounter % 300u) == 0)
	{
		int32 MinVisibleLevel = 255;
		int32 MaxVisibleLevel = 0;
		int32 VisNoSection = 0;
		int32 VisBoundsBad = 0;
		TMap<uint8, int32> LevelCounts;
		for (const TPair<int64, FCosmChunkEntry>& Pair : Chunks)
		{
			if (!Pair.Value.bVisible)
			{
				continue;
			}
			if (!Pair.Value.bHasSection)
			{
				++VisNoSection;
			}
			if (Pair.Value.bBoundsMismatch)
			{
				++VisBoundsBad;
			}
			const int32 Level = Pair.Value.Quad.Level;
			MinVisibleLevel = FMath::Min(MinVisibleLevel, Level);
			MaxVisibleLevel = FMath::Max(MaxVisibleLevel, Level);
			LevelCounts.FindOrAdd(static_cast<uint8>(Level))++;
		}
		VisibleWithoutSection = VisNoSection;
		FString LevelSummary;
		for (const TPair<uint8, int32>& Pair : LevelCounts)
		{
			LevelSummary += FString::Printf(TEXT("L%d:%d "), Pair.Key, Pair.Value);
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmTerrainStats: chunks=%d vis=%d noSection=%d boundsBad=%d holes=%d queue=%d pending=%d failed=%d verts=%d tris=%d updates/frame=%d updates=%d fixed=%d level=%d minL=%d maxL=%d levels=%s"),
			Chunks.Num(), GetVisibleChunkCount(), VisNoSection, VisBoundsBad,
			HoleLeafCount,
			BuildQueue.Num(), PendingBuilds.Num(), FailedChunkBuilds,
			TotalVertices, TotalTriangles, MeshUpdatesThisFrame, MeshUpdatesTotal,
			bFixedLOD ? 1 : 0, FixedLODLevel,
			MinVisibleLevel == 255 ? -1 : MinVisibleLevel, MaxVisibleLevel,
			*LevelSummary);
	}
}

namespace
{
	// UE 5.8 GetTForSegmentPlaneIntersect returns float. On a planet-sized
	// segment that quantizes the measured height by several centimetres.
	bool IntersectPqsTriangle(const FVector& From, const FVector& To, const FVector& A,
		const FVector& B, const FVector& C, FVector& Point)
	{
		const FVector N = FVector::CrossProduct(B - A, C - A);
		const double Denominator = N | (To - From);
		if (FMath::Abs(Denominator) < UE_DOUBLE_SMALL_NUMBER) { return false; }
		const double T = (N | (A - From)) / Denominator;
		if (T < 0.0 || T > 1.0) { return false; }
		Point = From + (To - From) * T;
		FVector Weights;
		return FMath::ComputeBarycentricTri(Point, A, B, C, Weights) && Weights.GetMin() >= -1.e-8;
	}
}

FCosmRadialProbe UCosmTerrainLODComponent::ProbeSurface(const FVector& InertialUnitDir) const
{
	check(IsInGameThread());
	FCosmRadialProbe Result;
	const auto* Planet = PlanetActor.Get();
	if (!Planet || !InertialUnitDir.IsNormalized()) { return Result; }
	const FVector Origin = Planet->GetActorLocation();
	const double Radius = Planet->GetRadiusMeters();
	const FVector Start = Origin + InertialUnitDir * (Radius * 200.0);
	const FVector End = Origin;
	// The separate water sphere is deliberately collision-free. Measure its actual
	// triangles rather than assuming that the sea-level radius is drawn exactly.
	if (Planet->OceanSphere)
	{
		const auto* Water = Planet->OceanSphere->GetProcMeshSection(0);
		if (Water && Water->bSectionVisible)
		{
			const FTransform Pose = Planet->OceanSphere->GetComponentTransform();
			const FVector From = Pose.InverseTransformPosition(Start);
			const FVector To = Pose.InverseTransformPosition(End);
			const auto& Points = Water->ProcVertexBuffer;
			const auto& Triangles = Water->ProcIndexBuffer;
			for (int32 I = 0; I + 2 < Triangles.Num(); I += 3)
			{
				FVector Point;
				if (IntersectPqsTriangle(From, To, Points[Triangles[I]].Position,
					Points[Triangles[I+1]].Position, Points[Triangles[I+2]].Position, Point))
				{
					Result.OceanM = FVector::Dist(Pose.TransformPosition(Point), Origin) * 0.01 - Radius;
					break;
				}
			}
		}
	}
	for (const auto& Pair : Chunks)
	{
		const auto& Entry = Pair.Value;
		if (!Entry.bVisible || !Entry.Mesh || !Entry.bHasSection) { continue; }
		const auto* Section = Entry.Mesh->GetProcMeshSection(Entry.ActiveSection);
		if (!Section || !Section->bSectionVisible || !Entry.Mesh->IsVisible()) { continue; }
		const FTransform Transform = Entry.Mesh->GetComponentTransform();
		const FVector A = Transform.InverseTransformPosition(Start);
		const FVector B = Transform.InverseTransformPosition(End);
		if (!FMath::LineBoxIntersection(Section->SectionLocalBox.ExpandBy(1.0), A, B, B - A)) { continue; }
		const auto& Indices = Section->ProcIndexBuffer;
		const auto& Vertices = Section->ProcVertexBuffer;
		const uint32 SurfaceCount = (GridRes + 1) * (GridRes + 1);
		for (int32 I = 0; I + 2 < Indices.Num(); I += 3)
		{
			const uint32 X = Indices[I], Y = Indices[I+1], Z = Indices[I+2];
			if (X >= SurfaceCount || Y >= SurfaceCount || Z >= SurfaceCount) { continue; }
			FVector Point;
			if (IntersectPqsTriangle(A, B, Vertices[X].Position, Vertices[Y].Position,
				Vertices[Z].Position, Point))
			{
				const double Height = FVector::Dist(Transform.TransformPosition(Point), Origin) * 0.01 - Radius;
				if (!Result.VisualM || Height > Result.VisualM.GetValue())
				{
					Result.VisualM = Height;
					Result.VisualLevel = Entry.Quad.Level;
				}
			}
		}
		if (Entry.bCollisionBuilt && Entry.CollisionMesh && Entry.CollisionMesh->IsQueryCollisionEnabled())
		{
			FHitResult Hit;
			FCollisionQueryParams Params;
			Params.bTraceComplex = true;
			// Chaos uses float distances internally. Trace only across this
			// component's bounding sphere, avoiding million-metre ray roundoff.
			const auto& Bounds = Entry.CollisionMesh->Bounds;
			const double Along = (Bounds.Origin - Origin) | InertialUnitDir;
			const double Margin = Bounds.SphereRadius + 10.0;
			const FVector TraceStart = Origin + InertialUnitDir * (Along + Margin);
			const FVector TraceEnd = Origin + InertialUnitDir * (Along - Margin);
			if (Entry.CollisionMesh->LineTraceComponent(Hit, TraceStart, TraceEnd, Params))
			{
				const double Height = FVector::Dist(Hit.ImpactPoint, Origin) * 0.01 - Radius;
				if (!Result.CollisionM || Height > Result.CollisionM.GetValue()) { Result.CollisionM = Height; }
			}
		}
	}
	return Result;
}
