#include "CosmTerrainQuad.h"

#include "CosmPlanetVisual.h"

namespace
{
	struct FCosmFaceBasis
	{
		FVector Normal;
		FVector TangentU;
		FVector TangentV;
	};

	// Orthonormal basis per cube face. Any consistent basis works: per-triangle
	// winding is auto-corrected against the radial direction below.
	const FCosmFaceBasis GFaceBasis[6] =
	{
		{ FVector(1.0, 0.0, 0.0),  FVector(0.0, 1.0, 0.0), FVector(0.0, 0.0, 1.0) },  // +X
		{ FVector(-1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0), FVector(0.0, 0.0, 1.0) },  // -X
		{ FVector(0.0, 1.0, 0.0),  FVector(0.0, 0.0, 1.0), FVector(1.0, 0.0, 0.0) },  // +Y
		{ FVector(0.0, -1.0, 0.0), FVector(0.0, 0.0, 1.0), FVector(1.0, 0.0, 0.0) },  // -Y
		{ FVector(0.0, 0.0, 1.0),  FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0) },  // +Z
		{ FVector(0.0, 0.0, -1.0), FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0) }   // -Z
	};
}

FVector CosmQuadDir(uint8 Face, double U01, double V01)
{
	const FCosmFaceBasis& B = GFaceBasis[Face & 0x07];
	const FVector CubePoint = B.Normal + (2.0 * U01 - 1.0) * B.TangentU + (2.0 * V01 - 1.0) * B.TangentV;
	return CubePoint.GetSafeNormal();
}

namespace CosmSurfaceTiles
{
	FCosmQuadId FindQuadForDir(const FVector& UnitDir, int32 Level)
	{
		const FVector Dir = UnitDir.GetSafeNormal();
		Level = FMath::Clamp(Level, 0, 30);
		const uint32 Side = 1u << Level;
		if (Dir.IsNearlyZero())
		{
			return FCosmQuadId(0, static_cast<uint8>(Level), 0, 0);
		}

		uint8 BestFace = 0;
		double BestDenom = -1.0;
		double BestU = 0.5;
		double BestV = 0.5;
		for (uint8 Face = 0; Face < 6; ++Face)
		{
			const FCosmFaceBasis& B = GFaceBasis[Face];
			const double Denom = FVector::DotProduct(Dir, B.Normal);
			if (Denom <= BestDenom)
			{
				continue;
			}
			BestDenom = Denom;
			BestFace = Face;
			BestU = (FVector::DotProduct(Dir, B.TangentU) / Denom + 1.0) * 0.5;
			BestV = (FVector::DotProduct(Dir, B.TangentV) / Denom + 1.0) * 0.5;
		}

		const uint32 X = FMath::Clamp(
			static_cast<uint32>(FMath::FloorToInt(BestU * static_cast<double>(Side))),
			0u, Side - 1u);
		const uint32 Y = FMath::Clamp(
			static_cast<uint32>(FMath::FloorToInt(BestV * static_cast<double>(Side))),
			0u, Side - 1u);
		return FCosmQuadId(BestFace, static_cast<uint8>(Level), X, Y);
	}

	bool ProjectDirToFace(
		uint8 Face, const FVector& UnitDir, double& OutU, double& OutV)
	{
		if (Face >= 6)
		{
			return false;
		}
		const FVector Dir = UnitDir.GetSafeNormal();
		const FCosmFaceBasis& B = GFaceBasis[Face];
		const double Denom = FVector::DotProduct(Dir, B.Normal);
		if (FMath::Abs(Denom) < 1.0e-12)
		{
			return false;
		}
		OutU = (FVector::DotProduct(Dir, B.TangentU) / Denom + 1.0) * 0.5;
		OutV = (FVector::DotProduct(Dir, B.TangentV) / Denom + 1.0) * 0.5;
		return true;
	}

	FVector QuadCenterDir(const FCosmQuadId& Quad)
	{
		const double Side = static_cast<double>(1ULL << Quad.Level);
		const double U = (static_cast<double>(Quad.X) + 0.5) / Side;
		const double V = (static_cast<double>(Quad.Y) + 0.5) / Side;
		return CosmQuadDir(Quad.Face, U, V);
	}

	void QuadFrame(
		const FCosmQuadId& Quad,
		FVector& OutUp,
		FVector& OutEast,
		FVector& OutNorth)
	{
		const double Side = static_cast<double>(1ULL << Quad.Level);
		const double U = (static_cast<double>(Quad.X) + 0.5) / Side;
		const double V = (static_cast<double>(Quad.Y) + 0.5) / Side;
		const double Eps = 1.0e-4;

		OutUp = CosmQuadDir(Quad.Face, U, V);
		FVector TangentU = CosmQuadDir(
			Quad.Face, FMath::Min(U + Eps, 1.0), V)
			- CosmQuadDir(Quad.Face, FMath::Max(U - Eps, 0.0), V);
		OutEast = (TangentU - OutUp * FVector::DotProduct(TangentU, OutUp))
			.GetSafeNormal();
		if (OutEast.IsNearlyZero())
		{
			const FVector Reference = FMath::Abs(OutUp.Z) > 0.9
				? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
			OutEast = FVector::CrossProduct(Reference, OutUp).GetSafeNormal();
		}
		OutNorth = FVector::CrossProduct(OutUp, OutEast).GetSafeNormal();
	}

	double QuadArcMeters(const FCosmQuadId& Quad, double PlanetRadiusM)
	{
		const double Sides = static_cast<double>(1ULL << Quad.Level);
		return (UE_DOUBLE_PI * 0.5) * FMath::Max(PlanetRadiusM, 1.0) / Sides;
	}

	FVector2D QuadLocalOffsetMeters(
		const FCosmQuadId& Quad,
		const FVector& UnitDir,
		double PlanetRadiusM)
	{
		FVector Up;
		FVector East;
		FVector North;
		QuadFrame(Quad, Up, East, North);
		const double Denom = FVector::DotProduct(UnitDir.GetSafeNormal(), Up);
		if (Denom <= 1.0e-6)
		{
			return FVector2D::ZeroVector;
		}
		return FVector2D(
			PlanetRadiusM * FVector::DotProduct(UnitDir, East) / Denom,
			PlanetRadiusM * FVector::DotProduct(UnitDir, North) / Denom);
	}

	FString QuadName(const FCosmQuadId& Quad)
	{
		return FString::Printf(
			TEXT("F%d/%u/%u L%d"), Quad.Face, Quad.X, Quad.Y, Quad.Level);
	}
}

bool CosmBuildChunkMesh(
	const UCosmTerrainSampler& Sampler,
	const UPlanetDefinition& Planet,
	const FVector& PlanetUniM,
	const FCosmQuadId& Quad,
	int32 GridRes,
	FCosmChunkMeshData& OutMesh,
	FVector& OutCenterUniM,
	double& OutCenterHeightM,
	bool bMaterialTwoSided,
	const FCosmChunkNeighborLevels& NeighborLevels,
	bool bFanEdges,
	bool bAddSkirts)
{
	if (GridRes < 1)
	{
		return false;
	}

	const double R = Sampler.GetDatumRadiusMeters();
	const double Inv = 1.0 / static_cast<double>(1ULL << Quad.Level);
	const int32 N = GridRes;
	const int32 VC = N + 1;
	const int32 VertexCount = VC * VC;

	// --- chunk center (universe, double precision) ---
	const double CenterU = (Quad.X + 0.5) / static_cast<double>(1ULL << Quad.Level);
	const double CenterV = (Quad.Y + 0.5) / static_cast<double>(1ULL << Quad.Level);
	const FVector CenterDir = CosmQuadDir(Quad.Face, CenterU, CenterV);
	const double CenterH = Sampler.GetHeightMeters(CenterDir);
	OutCenterUniM = PlanetUniM + CenterDir * (R + CenterH);
	OutCenterHeightM = CenterH;

	OutMesh.Vertices.SetNumUninitialized(VertexCount);
	OutMesh.Normals.SetNumZeroed(VertexCount);
	OutMesh.UVs.SetNumUninitialized(VertexCount);
	OutMesh.Colors.SetNumUninitialized(VertexCount);
	OutMesh.Weights.SetNumUninitialized(VertexCount);
	OutMesh.Triangles.Reserve((N * N * 2 + N * 8) * 3);
	const int32 SurfaceVertexCount = VertexCount;

	// Radial direction per vertex: winding reference + normal fallback.
	TArray<FVector> RadialDir;
	RadialDir.SetNumUninitialized(VertexCount);
	TArray<double> HeightCache;
	HeightCache.SetNumUninitialized(VertexCount);
	TArray<uint8> WaterFlags;
	WaterFlags.SetNumUninitialized(VertexCount);
	// Vertices collapsed by edge fanning: their attributes are lerped from the
	// coarse-owned endpoints after those endpoints have been finalized. This
	// makes normal/color/weight values match the coarse neighbour's edge
	// instead of being re-sampled at a slightly different chord position.
	TArray<int32> FanA;
	TArray<int32> FanB;
	TArray<double> FanT;
	FanA.Init(-1, VertexCount);
	FanB.Init(-1, VertexCount);
	FanT.Init(0.0, VertexCount);

	for (int32 IY = 0; IY <= N; ++IY)
	{
		for (int32 IX = 0; IX <= N; ++IX)
		{
			const int32 Idx = IY * VC + IX;
			const double U = (Quad.X + static_cast<double>(IX) / N) * Inv;
			const double V = (Quad.Y + static_cast<double>(IY) / N) * Inv;
			const FVector Dir = CosmQuadDir(Quad.Face, U, V);
			const double H = Sampler.GetHeightMeters(Dir);

			// Ocean: flatten everything below sea level into a water surface.
			// Ocean sphere mode keeps the underlying terrain un-flattened; the
			// separate smooth sea sphere covers it. Legacy worlds keep the
			// per-vertex sea-level clamp.
			//
			// Classification is intentionally PER VERTEX, not per chunk center.
			// A chunk-center test would turn a whole chunk into water/land,
			// producing large rectangular jumps at coastlines. At low LOD the
			// per-vertex boundary can still look polygonal because the land/
			// water color is interpolated over chunk-sized triangles.
			const bool bWater = Planet.bHasOcean && H < Planet.SeaLevelMeters;
			const bool bFlattenWater = Planet.bHasOcean
				&& !Planet.SurfaceProfile.bUseOceanSphere;
			const double RenderH = (bWater && bFlattenWater)
				? Planet.SeaLevelMeters : H;

			RadialDir[Idx] = Dir;
			HeightCache[Idx] = H;
			WaterFlags[Idx] = bWater ? 1 : 0;

			// Universe -> chunk-relative (cm, float). The subtraction happens in
			// double before the cast: this line is what kills z-fighting/jitter
			// at planetary scales.
			const FVector UniM = PlanetUniM + Dir * (R + RenderH);
			OutMesh.Vertices[Idx] = (UniM - OutCenterUniM) * 100.0;
			// Face-global UV, not per-chunk 0..1. Shared edges between different
			// LODs then carry identical UVs, so an optional textured/weight
			// material cannot show a tonal seam where geometry is stitched.
			OutMesh.UVs[Idx] = FVector2D(U, V);

			// Final color is resolved after normals (slope-based rock/snow).
			OutMesh.Colors[Idx] = FLinearColor::White;
		}
	}

	/**
	 * Quad fanning (KSP PQS): for an edge shared with a coarser neighbour,
	 * collapse the intermediate edge vertices onto the polyline the coarse
	 * chunk actually owns. Each edge is processed in two halves so a coarse
	 * neighbour covering only one half does not force the other (same-level)
	 * half to fan, and a same-level half still matches its sibling exactly.
	 * Skirts remain as a cross-face / streaming fallback.
	 */
	auto FanEdge = [&](uint8 NeighborLevelA, uint8 NeighborLevelB, int32 EdgeIndex)
	{
		TArray<int32> EdgeIdx;
		EdgeIdx.Reserve(VC);
		switch (EdgeIndex)
		{
		case 0: // south, V=0
			for (int32 IX = 0; IX <= N; ++IX) { EdgeIdx.Add(IX); }
			break;
		case 1: // north, V=N
			for (int32 IX = 0; IX <= N; ++IX) { EdgeIdx.Add(N * VC + IX); }
			break;
		case 2: // west, U=0
			for (int32 IY = 0; IY <= N; ++IY) { EdgeIdx.Add(IY * VC); }
			break;
		default: // east, U=N
			for (int32 IY = 0; IY <= N; ++IY) { EdgeIdx.Add(IY * VC + N); }
			break;
		}

		const int32 Half = N / 2;
		if (Half <= 0)
		{
			return;
		}
		const int32 HalfStart[2] = { 0, Half };
		const int32 HalfEnd[2] = { Half, N };
		const uint8 HalfLevel[2] = { NeighborLevelA, NeighborLevelB };

		for (int32 H = 0; H < 2; ++H)
		{
			const uint8 NeighborLevel = HalfLevel[H];
			if (NeighborLevel == CosmNoNeighborLevel || NeighborLevel >= Quad.Level)
			{
				continue;
			}

			const int32 Diff = FMath::Min<int32>(Quad.Level - NeighborLevel, 8);
			const int32 Step = 1 << Diff;
			if (Step <= 1 || Step > HalfEnd[H] - HalfStart[H])
			{
				continue;
			}

			for (int32 Block = HalfStart[H]; Block + Step <= HalfEnd[H]; Block += Step)
			{
				const int32 A = EdgeIdx[Block];
				const int32 B = EdgeIdx[Block + Step];
				// Fanning must match the coarse neighbour's *rendered* edge, not its
				// raw height. Otherwise a land/water mixed edge produces intermediate
				// land vertices below sea level, which show up as thin green slivers
				// along the water surface at LOD boundaries.
				const double RenderHA = WaterFlags[A] != 0
					? Planet.SeaLevelMeters : HeightCache[A];
				const double RenderHB = WaterFlags[B] != 0
					? Planet.SeaLevelMeters : HeightCache[B];
				for (int32 J = 1; J < Step; ++J)
				{
					const int32 V = EdgeIdx[Block + J];
					const double T = static_cast<double>(J) / static_cast<double>(Step);
					OutMesh.Vertices[V] = FMath::Lerp(OutMesh.Vertices[A], OutMesh.Vertices[B], T);
					RadialDir[V] = FMath::Lerp(RadialDir[A], RadialDir[B], T).GetSafeNormal();
					const double RenderHV = FMath::Lerp(RenderHA, RenderHB, T);
					const bool bWaterV = Planet.bHasOcean
						&& RenderHV <= Planet.SeaLevelMeters;
					WaterFlags[V] = bWaterV ? 1 : 0;
					HeightCache[V] = bWaterV ? Planet.SeaLevelMeters : RenderHV;
					OutMesh.UVs[V] = FMath::Lerp(OutMesh.UVs[A], OutMesh.UVs[B], T);
					FanA[V] = A;
					FanB[V] = B;
					FanT[V] = T;
				}
			}
		}
	};

	if (bFanEdges)
	{
		FanEdge(NeighborLevels.SouthA, NeighborLevels.SouthB, 0);
		FanEdge(NeighborLevels.NorthA, NeighborLevels.NorthB, 1);
		FanEdge(NeighborLevels.WestA, NeighborLevels.WestB, 2);
		FanEdge(NeighborLevels.EastA, NeighborLevels.EastB, 3);
	}

	/**
	 * Push one triangle, auto-correcting winding so the face normal points
	 * outward (radial). If terrain ever renders inside-out (backface culling
	 * inverted), flip the comparison below - it is the single winding switch.
	 */
	auto PushTri = [&OutMesh, &RadialDir](int32 A, int32 B, int32 C)
	{
		const FVector E1 = OutMesh.Vertices[B] - OutMesh.Vertices[A];
		const FVector E2 = OutMesh.Vertices[C] - OutMesh.Vertices[A];
		FVector N = FVector::CrossProduct(E1, E2);
		if (N.SquaredLength() < 1e-12)
		{
			return;
		}

		const double RadialDot = FVector::DotProduct(N, RadialDir[A]);
		if (RadialDot < -1e-9)
		{
			Swap(B, C);
			N = -N;
		}
		// Near-tangential faces (skirts) keep their winding as given.

		OutMesh.Triangles.Add(A);
		OutMesh.Triangles.Add(B);
		OutMesh.Triangles.Add(C);

		OutMesh.Normals[A] += N;
		OutMesh.Normals[B] += N;
		OutMesh.Normals[C] += N;
	};

	for (int32 IY = 0; IY < N; ++IY)
	{
		for (int32 IX = 0; IX < N; ++IX)
		{
			const int32 V00 = IY * VC + IX;
			const int32 V10 = V00 + 1;
			const int32 V01 = V00 + VC;
			const int32 V11 = V00 + VC + 1;
			PushTri(V00, V10, V01);
			PushTri(V10, V11, V01);
		}
	}

	// --- crack flanges: hide tiny T-junction gaps without vertical walls ---
	// A 0.5-1 m horizontal overlap along an unknown edge covers the gap while
	// staying nearly coplanar with the surface. Vertical skirts produced
	// bright diagonal walls at grazing angles even when only 1 m deep.
	constexpr double FlangeOverlapM = 0.75;
	TArray<int32> SkirtTopIndex;

	auto AddSkirtStrip = [&OutMesh, &RadialDir, &HeightCache, &WaterFlags, &PushTri, &SkirtTopIndex](const TArray<int32>& TopIdx, const FVector& Outward)
	{
		const int32 Count = TopIdx.Num();
		TArray<int32> FlangeIdx;
		FlangeIdx.Reserve(Count);

		for (int32 I = 0; I < Count; ++I)
		{
			const int32 Top = TopIdx[I];
			const FVector FlangeCm = OutMesh.Vertices[Top]
				+ Outward * (FlangeOverlapM * 100.0)
				+ RadialDir[Top] * 2.0; // 2 cm above the crack, avoids z-fighting

			const int32 FlangeVertex = OutMesh.Vertices.Add(FlangeCm);
			OutMesh.Normals.Add(FVector::ZeroVector);

			// Copy by value BEFORE Add: passing a reference to an element of the
			// same array into a reallocating Add is a dangling reference.
			const FVector2D TopUV = OutMesh.UVs[Top];
			const FVector TopDir = RadialDir[Top];
			const double TopHeight = HeightCache[Top];
			const uint8 TopWater = WaterFlags[Top];
			OutMesh.UVs.Add(TopUV);
			OutMesh.Colors.Add(FLinearColor::White);
			RadialDir.Add(TopDir);
			HeightCache.Add(TopHeight);
			WaterFlags.Add(TopWater);
			FlangeIdx.Add(FlangeVertex);
			SkirtTopIndex.Add(Top);
		}

		for (int32 I = 0; I < Count - 1; ++I)
		{
			const int32 T0 = TopIdx[I];
			const int32 T1 = TopIdx[I + 1];
			const int32 S0 = FlangeIdx[I];
			const int32 S1 = FlangeIdx[I + 1];
			PushTri(T0, T1, S0);
			PushTri(T1, S1, S0);
		}
	};

	TArray<int32> Edge;
	Edge.Reserve(VC);

	if (bAddSkirts)
	{
		// Only edges whose half faces a coarser (or unknown/cross-face)
		// neighbour need a skirt. Same-level and finer edges are sealed by
		// shared vertices/fanning; adding skirts there makes bright vertical
		// strips visible on an otherwise flat surface.
		auto BuildEdgeSkirt = [&](int32 EdgeIndex, uint8 LevelA, uint8 LevelB)
		{
			Edge.Reset();
			switch (EdgeIndex)
			{
			case 0: // south, V=0
				for (int32 IX = 0; IX <= N; ++IX) { Edge.Add(IX); }
				break;
			case 1: // north, V=N
				for (int32 IX = 0; IX <= N; ++IX) { Edge.Add(N * VC + IX); }
				break;
			case 2: // west, U=0
				for (int32 IY = 0; IY <= N; ++IY) { Edge.Add(IY * VC); }
				break;
			default: // east, U=N
				for (int32 IY = 0; IY <= N; ++IY) { Edge.Add(IY * VC + N); }
				break;
			}

			const int32 Half = N / 2;
			const uint8 Level[2] = { LevelA, LevelB };
			for (int32 H = 0; H < 2; ++H)
			{
				const uint8 NeighborLevel = Level[H];
				// Only unknown/cross-face edges need the horizontal flange.
				// Known LOD transitions are sealed by FanEdge; adding an
				// overlap on both sides of every seam z-fights into a visible
				// band at ground level.
				const bool bNeedsSkirt = NeighborLevel == CosmNoNeighborLevel;
				if (!bNeedsSkirt)
				{
					continue;
				}
				const int32 Start = H * Half;
				const int32 End = H == 0 ? Half : N;
				TArray<int32> HalfEdge;
				HalfEdge.Reserve(End - Start + 1);
				for (int32 I = Start; I <= End; ++I)
				{
					HalfEdge.Add(Edge[I]);
				}
				const FVector Up = RadialDir[HalfEdge[HalfEdge.Num() / 2]];
				const FVector Ref = FMath::Abs(Up.Z) > 0.9
					? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
				const FVector East = FVector::CrossProduct(Ref, Up).GetSafeNormal();
				const FVector North = FVector::CrossProduct(Up, East).GetSafeNormal();
				const FVector Outward = EdgeIndex == 0 ? -North
					: EdgeIndex == 1 ? North
					: EdgeIndex == 2 ? -East : East;
				AddSkirtStrip(HalfEdge, Outward);
			}
		};

		BuildEdgeSkirt(0, NeighborLevels.SouthA, NeighborLevels.SouthB);
		BuildEdgeSkirt(1, NeighborLevels.NorthA, NeighborLevels.NorthB);
		BuildEdgeSkirt(2, NeighborLevels.WestA, NeighborLevels.WestB);
		BuildEdgeSkirt(3, NeighborLevels.EastA, NeighborLevels.EastB);
	}

	// Skirts append vertices to the other arrays; grow the weight array too
	// before resolving the per-vertex surface data.
	OutMesh.Weights.SetNum(OutMesh.Vertices.Num());

	// --- finalize normals + resolve surface colors ---
	for (int32 I = 0; I < OutMesh.Vertices.Num(); ++I)
	{
		const bool bWater = WaterFlags[I] != 0;
		FVector VertNormal = OutMesh.Normals[I];
		if (!bWater && I < SurfaceVertexCount)
		{
			// Sample the height field with a fixed world-space step. Neighboring
			// chunks (including different LODs) then produce identical normals
			// at shared vertices, instead of per-chunk triangle normals that
			// shimmer as a square grid when the camera moves.
			const FVector Up = RadialDir[I];
			const FVector Ref = FMath::Abs(Up.Z) > 0.9
				? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
			const FVector East = FVector::CrossProduct(Ref, Up).GetSafeNormal();
			const FVector North = FVector::CrossProduct(Up, East).GetSafeNormal();
			constexpr double StepM = 8.0;
			const double Ang = StepM / FMath::Max(R, 1.0);
			auto SampleH = [&Sampler](const FVector& Dir)
			{
				return Sampler.GetHeightMeters(Dir.GetSafeNormal());
			};
			const double Hx1 = SampleH(Up + East * Ang);
			const double Hx0 = SampleH(Up - East * Ang);
			const double Hy1 = SampleH(Up + North * Ang);
			const double Hy0 = SampleH(Up - North * Ang);
			VertNormal = (Up
				- East * ((Hx1 - Hx0) / (2.0 * StepM))
				- North * ((Hy1 - Hy0) / (2.0 * StepM))).GetSafeNormal();
		}
		else
		{
			if (VertNormal.SquaredLength() < 1e-10)
			{
				VertNormal = RadialDir[I];
			}
			else if (FVector::DotProduct(VertNormal, RadialDir[I]) < 0.0)
			{
				VertNormal = -VertNormal;
			}
			VertNormal = VertNormal.GetSafeNormal();
		}
		if (bWater)
		{
			VertNormal = RadialDir[I];
		}

		const double Slope = bWater ? 0.0 : 1.0 - FVector::DotProduct(VertNormal, RadialDir[I]);
		const CosmPlanetVisual::FCosmSurfaceColor Surface = CosmPlanetVisual::ResolveSurfaceColor(
			Planet, RadialDir[I], HeightCache[I] - Planet.SeaLevelMeters, Slope);

		FLinearColor FinalColor = Surface.Color;
		if (bWater && Surface.bWater)
		{
			// PQS ocean is one flat water surface. Per-vertex depth/shelf
			// shading at 16x16 per chunk turns the sea into a visible block
			// grid, so keep the ocean uniform and only allow bright polar ice
			// to override it. The local tile still has shelf/coast detail.
			const bool bIce = Surface.Color.GetLuminance() > 0.45f;
			FinalColor = bIce ? Surface.Color : Planet.OceanColor;
		}

		OutMesh.Normals[I] = VertNormal;
		OutMesh.Colors[I] = FinalColor;
		const FLinearColor Weights(
			Surface.GrassWeight, Surface.RockWeight,
			Surface.SnowWeight, Surface.WaterWeight);
		OutMesh.Weights[I] = Weights;
		if (!Planet.WeightMaterial.IsNull())
		{
			// Opt-in weight material: vertex color carries the blend weights
			// instead of the already-composited tint.
			OutMesh.Colors[I] = Weights;
		}
	}

	// Edge-stitch attributes after both endpoints are final. Position/UV already
	// lie on the coarse chord; these assignments remove the remaining normal,
	// color and biome-weight seam caused by re-sampling at the chord position.
	for (int32 I = 0; I < SurfaceVertexCount; ++I)
	{
		const int32 A = FanA[I];
		const int32 B = FanB[I];
		if (A < 0 || B < 0)
		{
			continue;
		}
		const double T = FanT[I];
		OutMesh.Normals[I] = FMath::Lerp(
			OutMesh.Normals[A], OutMesh.Normals[B], T).GetSafeNormal();
		OutMesh.Colors[I] = FLinearColor(
			FMath::Lerp(OutMesh.Colors[A].R, OutMesh.Colors[B].R, T),
			FMath::Lerp(OutMesh.Colors[A].G, OutMesh.Colors[B].G, T),
			FMath::Lerp(OutMesh.Colors[A].B, OutMesh.Colors[B].B, T),
			FMath::Lerp(OutMesh.Colors[A].A, OutMesh.Colors[B].A, T));
		OutMesh.Weights[I] = FLinearColor(
			FMath::Lerp(OutMesh.Weights[A].R, OutMesh.Weights[B].R, T),
			FMath::Lerp(OutMesh.Weights[A].G, OutMesh.Weights[B].G, T),
			FMath::Lerp(OutMesh.Weights[A].B, OutMesh.Weights[B].B, T),
			FMath::Lerp(OutMesh.Weights[A].A, OutMesh.Weights[B].A, T));
	}

	// Skirt vertices inherit their top edge's final normal/color/weights. A
	// radial normal made the shallow wall catch the light differently and
	// still read as a bright seam.
	for (int32 S = 0; S < SkirtTopIndex.Num(); ++S)
	{
		const int32 V = SurfaceVertexCount + S;
		const int32 Top = SkirtTopIndex[S];
		if (!OutMesh.Normals.IsValidIndex(V) || !OutMesh.Normals.IsValidIndex(Top))
		{
			continue;
		}
		OutMesh.Normals[V] = OutMesh.Normals[Top];
		OutMesh.Colors[V] = OutMesh.Colors[Top];
		OutMesh.Weights[V] = OutMesh.Weights[Top];
	}

	// Two-sided safety only for single-sided materials: duplicate every
	// triangle with reversed winding. For two-sided materials this would create
	// coplanar z-fighting, so it is skipped there.
	if (!bMaterialTwoSided)
	{
		const int32 FrontTriangleCount = OutMesh.Triangles.Num();
		OutMesh.Triangles.Reserve(FrontTriangleCount * 2);
		for (int32 T = 0; T < FrontTriangleCount; T += 3)
		{
			const int32 A = OutMesh.Triangles[T];
			const int32 B = OutMesh.Triangles[T + 1];
			const int32 C = OutMesh.Triangles[T + 2];
			OutMesh.Triangles.Add(A);
			OutMesh.Triangles.Add(C);
			OutMesh.Triangles.Add(B);
		}
	}

	return true;
}

bool CosmBuildChunkCollisionMesh(
	const UCosmTerrainSampler& Sampler,
	const UPlanetDefinition& Planet,
	const FVector& PlanetUniM,
	const FCosmQuadId& Quad,
	int32 GridRes,
	FCosmChunkMeshData& OutMesh,
	FVector& OutCenterUniM,
	double& OutCenterHeightM,
	const FCosmChunkNeighborLevels& NeighborLevels)
{
	// bMaterialTwoSided=true suppresses the duplicate back-face triangles.
	// bAddSkirts=false keeps the vertical crack hiders out of collision.
	return CosmBuildChunkMesh(
		Sampler, Planet, PlanetUniM, Quad, GridRes, OutMesh,
		OutCenterUniM, OutCenterHeightM,
		/*bMaterialTwoSided=*/true, NeighborLevels,
		/*bFanEdges=*/true, /*bAddSkirts=*/false);
}
