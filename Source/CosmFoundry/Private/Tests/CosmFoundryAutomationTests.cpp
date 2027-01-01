#include "CosmTimeSubsystem.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmArchTrace.h"
#include "CosmKepler.h"
#include "CosmNoise.h"
#include "CosmLambert.h"
#include "CosmMapOcclusion.h"
#include "CosmPartModule.h"
#include "CosmPlanetTypes.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "CosmSaveGame.h"
#include "CosmTerrainQuad.h"
#include "CosmTerrainSampler.h"
#include "CosmWarpPolicy.h"

#include "CosmVabGraph.h"
#include "CosmVabTypes.h"
#include "CosmVesselTypes.h"

#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace
{
	constexpr double TestMu = 3.986004418e14;
	constexpr double TestRadiusM = 7.0e6;

	bool NearlyEqual(double A, double B, double Tolerance)
	{
		return FMath::Abs(A - B) <= Tolerance;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmKeplerEllipticRoundTripTest,
	"CosmFoundry.Orbital.KeplerRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmKeplerEllipticRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const double CircularSpeed = FMath::Sqrt(TestMu / TestRadiusM);
	const FVector PositionM(TestRadiusM, 0.0, 0.0);
	const FVector VelocityMps(0.0, CircularSpeed, 0.0);
	const double EpochSec = 1200.0;

	FOrbitalElements Elements;
	if (!TestTrue(
		TEXT("StateToElements accepts a circular two-body state"),
		CosmKepler::StateToElements(
			PositionM, VelocityMps, TestMu, EpochSec, Elements)))
	{
		return false;
	}

	TestTrue(
		TEXT("Circular state produces a positive semi-major axis"),
		Elements.SemiMajorAxisM > 0.0);
	TestTrue(
		TEXT("Circular state produces near-zero eccentricity"),
		Elements.Eccentricity < 1.0e-3);
	TestTrue(
		TEXT("Circular state radius matches"),
		NearlyEqual(Elements.SemiMajorAxisM, TestRadiusM, 10.0));

	CosmKepler::FOrbitalState Solved;
	if (!TestTrue(
		TEXT("SolveState solves the circular conic"),
		CosmKepler::SolveState(Elements, TestMu, EpochSec + 600.0, Solved)))
	{
		return false;
	}

	TestTrue(
		TEXT("Solved radius stays on the circular orbit"),
		NearlyEqual(Solved.PosM.Size(), TestRadiusM, 1.0));
	TestTrue(
		TEXT("Solved speed stays circular"),
		NearlyEqual(Solved.VelMps.Size(), CircularSpeed, 1.0e-3));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmKeplerHyperbolicRoundTripTest,
	"CosmFoundry.Orbital.HyperbolicRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmKeplerHyperbolicRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const double EscapeSpeed = FMath::Sqrt(2.0 * TestMu / TestRadiusM);
	const FVector PositionM(TestRadiusM, 0.0, 0.0);
	const FVector VelocityMps(0.0, EscapeSpeed * 1.45, 0.0);
	const double EpochSec = 2400.0;

	FOrbitalElements Elements;
	if (!TestTrue(
		TEXT("StateToElements accepts a hyperbolic two-body state"),
		CosmKepler::StateToElements(
			PositionM, VelocityMps, TestMu, EpochSec, Elements)))
	{
		return false;
	}

	TestTrue(
		TEXT("Hyperbolic state has eccentricity above one"),
		Elements.Eccentricity > 1.0);
	TestTrue(
		TEXT("Hyperbolic state has negative semi-major axis"),
		Elements.SemiMajorAxisM < 0.0);

	CosmKepler::FOrbitalState Solved;
	if (!TestTrue(
		TEXT("SolveState solves the hyperbolic conic"),
		CosmKepler::SolveState(Elements, TestMu, EpochSec + 300.0, Solved)))
	{
		return false;
	}

	TestTrue(
		TEXT("Hyperbolic solved position is finite"),
		Solved.PosM.ContainsNaN() == false && Solved.PosM.Size() > 0.0);
	TestTrue(
		TEXT("Hyperbolic solved velocity is finite"),
		Solved.VelMps.ContainsNaN() == false);

	FOrbitalElements Rebuilt;
	TestTrue(
		TEXT("Hyperbolic state/elements round-trip remains hyperbolic"),
		CosmKepler::StateToElements(
			Solved.PosM, Solved.VelMps, TestMu,
			EpochSec + 300.0, Rebuilt)
		&& Rebuilt.Eccentricity > 1.0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmLambertTransferTest,
	"CosmFoundry.Orbital.LambertTransfer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmLambertTransferTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const FVector R1(TestRadiusM, 0.0, 0.0);
	const FVector R2(0.0, TestRadiusM, 0.0);
	const double TimeOfFlightSec = 3000.0;
	const double TransferAngleRad = UE_DOUBLE_PI * 0.5;

	FVector V1 = FVector::ZeroVector;
	FVector V2 = FVector::ZeroVector;
	if (!TestTrue(
		TEXT("Lambert solver returns velocities for a quarter-orbit arc"),
		CosmLambert::LambertVelocities(
			R1, R2, TimeOfFlightSec, TestMu,
			TransferAngleRad, V1, V2)))
	{
		return false;
	}

	FOrbitalElements Elements;
	if (!TestTrue(
		TEXT("Lambert departure state converts to elements"),
		CosmKepler::StateToElements(
			R1, V1, TestMu, 0.0, Elements)))
	{
		return false;
	}

	CosmKepler::FOrbitalState Arrival;
	if (!TestTrue(
		TEXT("Lambert transfer propagates to arrival"),
		CosmKepler::SolveState(
			Elements, TestMu, TimeOfFlightSec, Arrival)))
	{
		return false;
	}

	TestTrue(
		TEXT("Lambert arrives at the requested position"),
		FVector::Dist(Arrival.PosM, R2) < 1000.0);
	TestTrue(
		TEXT("Lambert arrival velocity matches the returned V2"),
		(Arrival.VelMps - V2).Size() < 1.0);

	FVector BadV1 = FVector::ZeroVector;
	FVector BadV2 = FVector::ZeroVector;
	TestFalse(
		TEXT("Lambert rejects collinear geometry"),
		CosmLambert::LambertVelocities(
			R1, R1 * 2.0, TimeOfFlightSec, TestMu, 0.0,
			BadV1, BadV2));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSoiRerootMathTest,
	"CosmFoundry.Orbital.SoiRerootMath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSoiRerootMathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// The absolute state must be converted through the parent chain before
	// building elements around the new SOI body. This mirrors the vessel's
	// SOI re-root math without requiring a UWorld.
	const FVector ParentPosM(1.5e11, 0.0, 0.0);
	const FVector ParentVelMps(0.0, 30000.0, 0.0);
	const FVector MoonRelM(3.84e8, 0.0, 0.0);
	const FVector MoonRelVelMps(0.0, 1022.0, 0.0);
	const FVector MoonPosM = ParentPosM + MoonRelM;
	const FVector MoonVelMps = ParentVelMps + MoonRelVelMps;

	const double MoonGM = 4.9048695e12;
	const FVector VesselRelPosM(1.0e7, 0.0, 0.0);
	const FVector VesselRelVelMps(0.0, 700.0, 0.0);
	const FVector VesselAbsPosM = MoonPosM + VesselRelPosM;
	const FVector VesselAbsVelMps = MoonVelMps + VesselRelVelMps;

	const FVector RerootedPosM = VesselAbsPosM - MoonPosM;
	const FVector RerootedVelMps = VesselAbsVelMps - MoonVelMps;

	FOrbitalElements BoundElements;
	TestTrue(
		TEXT("SOI re-root freezes a bound moon-relative state"),
		CosmKepler::StateToElements(
			RerootedPosM, RerootedVelMps, MoonGM, 1000.0,
			BoundElements));
	TestTrue(
		TEXT("Bound moon-relative state has e < 1"),
		BoundElements.Eccentricity >= 0.0
			&& BoundElements.Eccentricity < 1.0);
	TestTrue(
		TEXT("Bound moon-relative state has positive semi-major axis"),
		BoundElements.SemiMajorAxisM > 0.0);

	const FVector FastRelVelMps(0.0, 2000.0, 0.0);
	const FVector FastAbsVelMps = MoonVelMps + FastRelVelMps;
	const FVector FastRerootedVelMps = FastAbsVelMps - MoonVelMps;
	FOrbitalElements HyperbolicElements;
	TestTrue(
		TEXT("SOI re-root detects an unbound moon-relative state"),
		CosmKepler::StateToElements(
			RerootedPosM, FastRerootedVelMps, MoonGM, 1000.0,
			HyperbolicElements));
	TestTrue(
		TEXT("Unbound moon-relative state has e > 1"),
		HyperbolicElements.Eccentricity > 1.0);
	TestTrue(
		TEXT("Unbound moon-relative state has negative semi-major axis"),
		HyperbolicElements.SemiMajorAxisM < 0.0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmArchTraceCaptureTest,
	"CosmFoundry.Arch.TraceCapture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmArchTraceCaptureTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const bool bWasEnabled = CosmArchTrace::IsEnabled();
	CosmArchTrace::SetEnabled(false);
	CosmArchTrace::Clear();

	CosmArchTrace::SetEnabled(true);
	{
		FCosmArchScope RootScope(
			TEXT("CosmFoundry/TestRoot"), TEXT("Input"));
		{
			FCosmArchScope ChildScope(
				TEXT("CosmFoundry/TestChild"), TEXT("Node"));
		}
	}
	CosmArchTrace::SetEnabled(false);

	FCosmArchSnapshot Snapshot;
	CosmArchTrace::GetSnapshot(Snapshot);

	TestTrue(
		TEXT("Trace records at least one operation"),
		Snapshot.Operations.Num() >= 1);
	TestTrue(
		TEXT("Trace records the nested spans"),
		Snapshot.Stats.TotalSpans >= 2);

	bool bFoundRoot = false;
	for (const FCosmArchOperationSummary& Operation : Snapshot.Operations)
	{
		if (Operation.Name == FName(TEXT("CosmFoundry/TestRoot")))
		{
			bFoundRoot = true;
			TestEqual(
				TEXT("Root operation contains root and child spans"),
				Operation.SpanCount, 2);
			break;
		}
	}
	TestTrue(TEXT("Trace operation name is preserved"), bFoundRoot);

	CosmArchTrace::Clear();
	CosmArchTrace::SetEnabled(bWasEnabled);
	return true;
}

namespace
{
	struct FCosmTestTerrain
	{
		UPlanetDefinition* Planet = nullptr;
		UCosmNoiseStackDef* Shape = nullptr;
		UCosmNoiseTerrainSampler* Sampler = nullptr;
	};

	FCosmTestTerrain MakeTestTerrain()
	{
		FCosmTestTerrain Terrain;
		Terrain.Planet = NewObject<UPlanetDefinition>(GetTransientPackage());
		Terrain.Planet->RadiusMeters = 2000000.0;
		Terrain.Planet->SeaLevelMeters = 0.0;
		Terrain.Planet->bHasOcean = false;

		Terrain.Shape = NewObject<UCosmNoiseStackDef>(GetTransientPackage());
		FCosmNoiseLayer& Layer = Terrain.Shape->Layers.AddDefaulted_GetRef();
		Layer.Type = ECosmNoiseType::FBM;
		Layer.Frequency = 3.0;
		Layer.Amplitude = 450.0;
		Layer.Octaves = 3;
		Layer.Lacunarity = 2.0;
		Layer.Gain = 0.5;

		Terrain.Sampler = NewObject<UCosmNoiseTerrainSampler>(GetTransientPackage());
		Terrain.Sampler->ShapeStack = Terrain.Shape;
		Terrain.Sampler->DatumRadiusMeters = Terrain.Planet->RadiusMeters;
		Terrain.Sampler->SeaLevelMeters = Terrain.Planet->SeaLevelMeters;
		return Terrain;
	}

	bool BuildTestChunk(
		const FCosmTestTerrain& Terrain,
		const FCosmQuadId& Quad,
		int32 GridRes,
		const FCosmChunkNeighborLevels& Neighbors,
		bool bFanEdges,
		bool bAddSkirts,
		FCosmChunkMeshData& OutMesh,
		FVector& OutCenter)
	{
		double CenterHeightM = 0.0;
		return CosmBuildChunkMesh(
			*Terrain.Sampler, *Terrain.Planet, FVector::ZeroVector,
			Quad, GridRes, OutMesh, OutCenter, CenterHeightM, true,
			Neighbors, bFanEdges, bAddSkirts);
	}

	FVector ChunkVertexWorldM(const FCosmChunkMeshData& Mesh, const FVector& CenterM, int32 Index)
	{
		return CenterM + Mesh.Vertices[Index] / 100.0;
	}

	double DistPointSegment(
		const FVector& P, const FVector& A, const FVector& B)
	{
		const FVector AB = B - A;
		const double Denom = AB.SizeSquared();
		if (Denom < 1.0e-12)
		{
			return FVector::Dist(P, A);
		}
		const double T = FMath::Clamp(
			FVector::DotProduct(P - A, AB) / Denom, 0.0, 1.0);
		return FVector::Dist(P, A + AB * T);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmChunkSeamSameLodTest,
	"CosmFoundry.Planetary.ChunkSeamSameLod",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmChunkSeamSameLodTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FCosmTestTerrain Terrain = MakeTestTerrain();
	constexpr int32 N = 8;

	const FCosmQuadId A(0, 6, 20, 20);
	const FCosmQuadId B(0, 6, 21, 20);
	FCosmChunkMeshData MeshA;
	FCosmChunkMeshData MeshB;
	FVector CenterA;
	FVector CenterB;
	FCosmChunkNeighborLevels NoNeighbors;

	if (!TestTrue(TEXT("Build west chunk"),
		BuildTestChunk(Terrain, A, N, NoNeighbors, false, false, MeshA, CenterA)))
	{
		return false;
	}
	if (!TestTrue(TEXT("Build east chunk"),
		BuildTestChunk(Terrain, B, N, NoNeighbors, false, false, MeshB, CenterB)))
	{
		return false;
	}

	const int32 VC = N + 1;
	double MaxErrorM = 0.0;
	for (int32 IY = 0; IY <= N; ++IY)
	{
		const int32 East = IY * VC + N;
		const int32 West = IY * VC;
		MaxErrorM = FMath::Max(MaxErrorM, FVector::Dist(
			ChunkVertexWorldM(MeshA, CenterA, East),
			ChunkVertexWorldM(MeshB, CenterB, West)));
	}

	TestTrue(
		TEXT("Same-LOD shared edge vertices coincide in world space"),
		MaxErrorM < 0.05);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmChunkSeamCoarseFineTest,
	"CosmFoundry.Planetary.ChunkSeamCoarseFine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmChunkSeamCoarseFineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FCosmTestTerrain Terrain = MakeTestTerrain();
	constexpr int32 N = 8;

	// Coarse level 6 tile, with the fine level 7 tile on its east edge.
	const FCosmQuadId Coarse(0, 6, 20, 20);
	const FCosmQuadId Fine(0, 7, 42, 40);
	FCosmChunkMeshData CoarseMesh;
	FCosmChunkMeshData FineMesh;
	FVector CoarseCenter;
	FVector FineCenter;
	FCosmChunkNeighborLevels CoarseNeighbors;
	FCosmChunkNeighborLevels FineNeighbors;
	FineNeighbors.WestA = 6;
	FineNeighbors.WestB = 6;
	FineNeighbors.West = 6;

	if (!TestTrue(TEXT("Build coarse chunk"),
		BuildTestChunk(Terrain, Coarse, N, CoarseNeighbors, false, false,
			CoarseMesh, CoarseCenter)))
	{
		return false;
	}
	if (!TestTrue(TEXT("Build fine chunk with coarse west neighbour"),
		BuildTestChunk(Terrain, Fine, N, FineNeighbors, true, false,
			FineMesh, FineCenter)))
	{
		return false;
	}

	// Fine west edge spans the south half of the coarse east edge. Every fine
	// vertex must lie on the coarse polyline after fanning.
	const int32 VC = N + 1;
	double MaxErrorM = 0.0;
	for (int32 IY = 0; IY <= N; ++IY)
	{
		const FVector FineP = ChunkVertexWorldM(FineMesh, FineCenter, IY * VC);
		double Best = TNumericLimits<double>::Max();
		for (int32 K = 0; K + 1 <= N / 2; ++K)
		{
			const FVector A = ChunkVertexWorldM(
				CoarseMesh, CoarseCenter, K * VC + N);
			const FVector B = ChunkVertexWorldM(
				CoarseMesh, CoarseCenter, (K + 1) * VC + N);
			Best = FMath::Min(Best, DistPointSegment(FineP, A, B));
		}
		MaxErrorM = FMath::Max(MaxErrorM, Best);
	}

	TestTrue(
		TEXT("Fine edge fans exactly onto the coarse chord"),
		MaxErrorM < 0.05);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmCubeFaceSeamCoarseFineTest,
	"CosmFoundry.Planetary.CubeFaceSeamCoarseFine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmCubeFaceSeamCoarseFineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FCosmTestTerrain Terrain = MakeTestTerrain();
	constexpr int32 N = 8;

	// +X face east edge and +Y face north edge are the same cube edge.
	// Coarse: face 0, level 5, V in [0.5, 0.53125].
	// Fine:   face 2, level 6, U in [0.5, 0.515625] (lower half of coarse).
	const FCosmQuadId Coarse(0, 5, 31, 16);
	const FCosmQuadId Fine(2, 6, 32, 63);
	FCosmChunkMeshData CoarseMesh;
	FCosmChunkMeshData FineMesh;
	FVector CoarseCenter;
	FVector FineCenter;
	FCosmChunkNeighborLevels CoarseNeighbors;
	FCosmChunkNeighborLevels FineNeighbors;
	FineNeighbors.NorthA = 5;
	FineNeighbors.NorthB = 5;
	FineNeighbors.North = 5;

	if (!TestTrue(TEXT("Build coarse cross-face chunk"),
		BuildTestChunk(Terrain, Coarse, N, CoarseNeighbors, false, false,
			CoarseMesh, CoarseCenter)))
	{
		return false;
	}
	if (!TestTrue(TEXT("Build fine cross-face chunk"),
		BuildTestChunk(Terrain, Fine, N, FineNeighbors, true, false,
			FineMesh, FineCenter)))
	{
		return false;
	}

	// Fine north edge (v=1) lies on the same cube edge as coarse east edge
	// (u=1). Every fine vertex must lie on the coarse polyline.
	const int32 VC = N + 1;
	double MaxErrorM = 0.0;
	for (int32 IX = 0; IX <= N; ++IX)
	{
		const FVector FineP = ChunkVertexWorldM(
			FineMesh, FineCenter, N * VC + IX);
		double Best = TNumericLimits<double>::Max();
		for (int32 K = 0; K + 1 <= N / 2; ++K)
		{
			const FVector A = ChunkVertexWorldM(
				CoarseMesh, CoarseCenter, K * VC + N);
			const FVector B = ChunkVertexWorldM(
				CoarseMesh, CoarseCenter, (K + 1) * VC + N);
			Best = FMath::Min(Best, DistPointSegment(FineP, A, B));
		}
		MaxErrorM = FMath::Max(MaxErrorM, Best);
	}

	TestTrue(
		TEXT("Cross-face fine edge fans exactly onto the coarse chord"),
		MaxErrorM < 0.05);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmCubeFaceSeamSameLodTest,
	"CosmFoundry.Planetary.CubeFaceSeamSameLod",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmCubeFaceSeamSameLodTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FCosmTestTerrain Terrain = MakeTestTerrain();
	constexpr int32 N = 8;

	// Same cube edge, same level, opposite faces. This is the fixed-LOD case:
	// no fanning, no skirt, vertices must coincide directly.
	const FCosmQuadId A(0, 4, 15, 8);   // +X east edge, V in [0.5, 0.5625]
	const FCosmQuadId B(2, 4, 8, 15);   // +Y north edge, U in [0.5, 0.5625]
	FCosmChunkMeshData MeshA;
	FCosmChunkMeshData MeshB;
	FVector CenterA;
	FVector CenterB;
	FCosmChunkNeighborLevels NoNeighbors;

	if (!TestTrue(TEXT("Build +X same-level edge chunk"),
		BuildTestChunk(Terrain, A, N, NoNeighbors, false, false, MeshA, CenterA)))
	{
		return false;
	}
	if (!TestTrue(TEXT("Build +Y same-level edge chunk"),
		BuildTestChunk(Terrain, B, N, NoNeighbors, false, false, MeshB, CenterB)))
	{
		return false;
	}

	const int32 VC = N + 1;
	double MaxErrorM = 0.0;
	for (int32 I = 0; I <= N; ++I)
	{
		const FVector PA = ChunkVertexWorldM(MeshA, CenterA, I * VC + N);
		const FVector PB = ChunkVertexWorldM(MeshB, CenterB, N * VC + I);
		MaxErrorM = FMath::Max(MaxErrorM, FVector::Dist(PA, PB));
	}

	TestTrue(
		TEXT("Same-LOD cross-face edge vertices coincide"),
		MaxErrorM < 0.05);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmChunkSeamGrid2x2Test,
	"CosmFoundry.Planetary.ChunkSeamGrid2x2",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmChunkSeamGrid2x2Test::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FCosmTestTerrain Terrain = MakeTestTerrain();
	constexpr int32 N = 8;
	constexpr int32 VC = N + 1;

	FCosmChunkMeshData Meshes[4];
	FVector Centers[4];
	FCosmChunkNeighborLevels NoNeighbors;
	const FCosmQuadId Quads[4] =
	{
		FCosmQuadId(0, 5, 16, 16),
		FCosmQuadId(0, 5, 17, 16),
		FCosmQuadId(0, 5, 16, 17),
		FCosmQuadId(0, 5, 17, 17)
	};
	for (int32 I = 0; I < 4; ++I)
	{
		if (!TestTrue(
			*FString::Printf(TEXT("Build 2x2 chunk %d"), I),
			BuildTestChunk(Terrain, Quads[I], N, NoNeighbors,
				false, false, Meshes[I], Centers[I])))
		{
			return false;
		}
	}

	auto EdgeError = [&](int32 A, auto AIndexFn, int32 B, auto BIndexFn) -> double
	{
		double MaxError = 0.0;
		for (int32 I = 0; I <= N; ++I)
		{
			const int32 IA = AIndexFn(I);
			const int32 IB = BIndexFn(I);
			MaxError = FMath::Max(MaxError, FVector::Dist(
				ChunkVertexWorldM(Meshes[A], Centers[A], IA),
				ChunkVertexWorldM(Meshes[B], Centers[B], IB)));
		}
		return MaxError;
	};

	// South row: 0 east <-> 1 west; north row: 2 east <-> 3 west.
	const double EastWestSouth = EdgeError(
		0, [VC, N](int32 I) { return I * VC + N; },
		1, [VC](int32 I) { return I * VC; });
	const double EastWestNorth = EdgeError(
		2, [VC, N](int32 I) { return I * VC + N; },
		3, [VC](int32 I) { return I * VC; });
	// West column: 0 north <-> 2 south; east column: 1 north <-> 3 south.
	const double SouthNorthWest = EdgeError(
		0, [VC, N](int32 I) { return N * VC + I; },
		2, [VC](int32 I) { return I; });
	const double SouthNorthEast = EdgeError(
		1, [VC, N](int32 I) { return N * VC + I; },
		3, [VC](int32 I) { return I; });

	TestTrue(TEXT("2x2 south row seam"), EastWestSouth < 0.05);
	TestTrue(TEXT("2x2 north row seam"), EastWestNorth < 0.05);
	TestTrue(TEXT("2x2 west column seam"), SouthNorthWest < 0.05);
	TestTrue(TEXT("2x2 east column seam"), SouthNorthEast < 0.05);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmCubeFaceHeightContinuityTest,
	"CosmFoundry.Planetary.CubeFaceHeightContinuity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmCubeFaceHeightContinuityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FCosmTestTerrain Terrain = MakeTestTerrain();

	for (const double T : { 0.1, 0.5, 0.9 })
	{
		// +X face east edge and +Y face north edge are the same cube edge.
		const FVector DirA = CosmQuadDir(0, 1.0, T);
		const FVector DirB = CosmQuadDir(2, T, 1.0);
		TestTrue(
			TEXT("Cube-face shared edge directions agree"),
			FVector::Dist(DirA, DirB) < 1.0e-12);

		const double HA = Terrain.Sampler->GetHeightMeters(DirA);
		const double HB = Terrain.Sampler->GetHeightMeters(DirB);
		TestTrue(
			TEXT("Cube-face shared edge heights agree"),
			FMath::Abs(HA - HB) < 1.0e-6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSplitHysteresisTest,
	"CosmFoundry.Planetary.SplitHysteresis",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSplitHysteresisTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr double ArcM = 1000.0;
	constexpr double Factor = 4.5;
	constexpr double Hysteresis = 1.35;

	TestTrue(TEXT("Unsplitted quad splits below the split threshold"),
		CosmShouldSplitQuad(ArcM, Factor, Hysteresis, false, 4400.0));
	TestFalse(TEXT("Unsplitted quad stays whole above the split threshold"),
		CosmShouldSplitQuad(ArcM, Factor, Hysteresis, false, 4600.0));
	TestTrue(TEXT("Previously split quad holds inside the merge band"),
		CosmShouldSplitQuad(ArcM, Factor, Hysteresis, true, 6000.0));
	TestFalse(TEXT("Previously split quad merges past the hysteresis threshold"),
		CosmShouldSplitQuad(ArcM, Factor, Hysteresis, true, 6100.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmCollisionMatchesVisualTest,
	"CosmFoundry.Planetary.CollisionMatchesVisual",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmCollisionMatchesVisualTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FCosmTestTerrain Terrain = MakeTestTerrain();
	constexpr int32 N = 8;

	const FCosmQuadId Quad(0, 7, 42, 40);
	FCosmChunkNeighborLevels Neighbors;
	Neighbors.WestA = 6;
	Neighbors.WestB = 6;
	Neighbors.West = 6;

	FCosmChunkMeshData Visual;
	FCosmChunkMeshData Collision;
	FVector VisualCenter;
	FVector CollisionCenter;
	double VisualHeight = 0.0;
	double CollisionHeight = 0.0;

	if (!TestTrue(TEXT("Build visual surface"),
		CosmBuildChunkMesh(
			*Terrain.Sampler, *Terrain.Planet, FVector::ZeroVector,
			Quad, N, Visual, VisualCenter, VisualHeight,
			true, Neighbors, true, false)))
	{
		return false;
	}
	if (!TestTrue(TEXT("Build exact collision twin"),
		CosmBuildChunkCollisionMesh(
			*Terrain.Sampler, *Terrain.Planet, FVector::ZeroVector,
			Quad, N, Collision, CollisionCenter, CollisionHeight, Neighbors)))
	{
		return false;
	}

	TestEqual(TEXT("Collision has the visual surface vertex count"),
		Collision.Vertices.Num(), Visual.Vertices.Num());
	TestEqual(TEXT("Collision has the visual surface triangle count"),
		Collision.Triangles.Num(), Visual.Triangles.Num());
	TestTrue(TEXT("Collision and visual share a chunk center"),
		FVector::Dist(CollisionCenter, VisualCenter) < 1.0e-9);

	double MaxErrorM = 0.0;
	const int32 Count = FMath::Min(Collision.Vertices.Num(), Visual.Vertices.Num());
	for (int32 I = 0; I < Count; ++I)
	{
		MaxErrorM = FMath::Max(MaxErrorM, FVector::Dist(
			Collision.Vertices[I], Visual.Vertices[I]));
	}
	TestTrue(TEXT("Collision vertices are the visual vertices"),
		MaxErrorM < 1.0e-9);

	bool bTrianglesEqual = Collision.Triangles.Num() == Visual.Triangles.Num();
	if (bTrianglesEqual)
	{
		for (int32 I = 0; I < Collision.Triangles.Num(); ++I)
		{
			if (Collision.Triangles[I] != Visual.Triangles[I])
			{
				bTrianglesEqual = false;
				break;
			}
		}
	}
	TestTrue(TEXT("Collision triangles are the visual triangles"), bTrianglesEqual);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPartCatalogTest,
	"CosmFoundry.Part.Catalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPartCatalogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TArray<FName>& Ids = CosmPartCatalog::GetPartIds();
	TestTrue(TEXT("Catalog is non-empty"), Ids.Num() > 0);

	UPartDefinition* Tank = CosmPartCatalog::CreatePart(
		GetTransientPackage(), TEXT("tank_m"));
	TestNotNull(TEXT("Known tank id resolves"), Tank);
	if (Tank)
	{
		TestTrue(TEXT("Tank has capacity"), Tank->Tank.CapacityKg > 0.0);
		TestTrue(TEXT("Tank category"),
			Tank->Category == EPartCategory::FuelTank);
	}

	UPartDefinition* Engine = CosmPartCatalog::CreatePart(
		GetTransientPackage(), TEXT("engine_terrier"));
	TestNotNull(TEXT("Known engine id resolves"), Engine);
	if (Engine)
	{
		TestTrue(TEXT("Engine has thrust"), Engine->Engine.MaxThrustN > 0.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPartModuleStatsTest,
	"CosmFoundry.Part.ModuleStats",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPartModuleStatsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmVabConfig Config;
	Config.StageCount = 2;
	Config.BoosterCount = 2;
	UVesselDefinition* Definition = CosmVesselAssembler::CreateCatalogRocket(
		GetTransientPackage(), Config);
	if (!TestNotNull(TEXT("Catalog rocket created"), Definition))
	{
		return false;
	}
	const FCosmVesselStats Stats = CosmVesselAssembler::ComputeStats(*Definition, 0);
	const TArray<FCosmPartState> States = CosmPartModules::BuildStates(*Definition, 0);
	TestEqual(TEXT("Module count matches stats part count"),
		States.Num(), Stats.PartCount);

	double DryMass = 0.0;
	double Fuel = 0.0;
	double MaxStageThrust = 0.0;
	TMap<int32, double> ThrustByStage;
	int32 Engines = 0;
	int32 Tanks = 0;
	for (const FCosmPartState& State : States)
	{
		DryMass += State.DryMassKg;
		Fuel += State.FuelCapacityKg;
		ThrustByStage.FindOrAdd(State.Stage) += State.MaxThrustN;
		Engines += State.bEngine ? 1 : 0;
		Tanks += State.bTank ? 1 : 0;
	}
	for (const TPair<int32, double>& Pair : ThrustByStage)
	{
		MaxStageThrust = FMath::Max(MaxStageThrust, Pair.Value);
	}
	TestTrue(TEXT("Module dry mass matches stats"),
		FMath::IsNearlyEqual(DryMass, Stats.DryMassKg, 1.0e-6));
	TestTrue(TEXT("Module fuel capacity matches stats"),
		FMath::IsNearlyEqual(Fuel, Stats.FuelCapacityKg, 1.0e-6));
	TestTrue(TEXT("Module thrust matches stats"),
		FMath::IsNearlyEqual(MaxStageThrust, Stats.MaxThrustN, 1.0e-6));
	TestTrue(TEXT("Catalog has engines"), Engines > 0);
	TestTrue(TEXT("Catalog has tanks"), Tanks > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPartUnknownIdTest,
	"CosmFoundry.Part.UnknownId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPartUnknownIdTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UPartDefinition* Unknown = CosmPartCatalog::CreatePart(
		GetTransientPackage(), TEXT("does_not_exist"));
	TestNull(TEXT("Unknown id returns null"), Unknown);
	return Unknown == nullptr;
}

namespace
{
	UVesselDefinition* MakeDecouplerTestCraft(
		UObject* Outer, bool bTwoDecouplers = false)
	{
		UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
		UPartDefinition* Tank = CosmPartCatalog::CreatePart(
			Outer, TEXT("tank_m"));
		UPartDefinition* Decoupler = CosmPartCatalog::CreatePart(
			Outer, TEXT("decoupler_m"));
		UPartDefinition* Engine = CosmPartCatalog::CreatePart(
			Outer, TEXT("engine_terrier"));
		if (!Definition || !Tank || !Decoupler || !Engine)
		{
			return nullptr;
		}
		FCosmVesselPartInstance Lower;
		Lower.Part = Tank;
		Lower.Stage = 0;
		Lower.RelTransform.SetLocation(FVector(0.0, 0.0, -300.0));
		Definition->Parts.Add(Lower);

		FCosmVesselPartInstance Link;
		Link.Part = Decoupler;
		Link.Stage = 0;
		Link.RelTransform.SetLocation(FVector(0.0, 0.0, 0.0));
		Definition->Parts.Add(Link);

		FCosmVesselPartInstance Upper;
		Upper.Part = Engine;
		Upper.Stage = 1;
		Upper.RelTransform.SetLocation(FVector(0.0, 0.0, 300.0));
		Definition->Parts.Add(Upper);

		if (bTwoDecouplers)
		{
			FCosmVesselPartInstance LowerTwo = Lower;
			LowerTwo.RelTransform.SetLocation(FVector(150.0, 0.0, -300.0));
			Definition->Parts.Add(LowerTwo);
			FCosmVesselPartInstance LinkTwo = Link;
			LinkTwo.RelTransform.SetLocation(FVector(150.0, 0.0, 0.0));
			Definition->Parts.Add(LinkTwo);
		}
		return Definition;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSatelliteDefinitionTest,
	"CosmFoundry.Part.SatelliteDefinition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSatelliteDefinitionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UVesselDefinition* Definition =
		CosmVesselAssembler::CreateSignalSatellite(
			GetTransientPackage(), true);
	if (!TestNotNull(TEXT("Signal satellite definition created"), Definition))
	{
		return false;
	}
	TestTrue(TEXT("Satellite has a compact multi-part bus"),
		Definition->Parts.Num() >= 8);
	int32 AntennaCount = 0;
	bool bHasOptical = false;
	for (const FCosmVesselPartInstance& Part : Definition->Parts)
	{
		TestEqual(TEXT("Satellite stays a single stage"), Part.Stage, 0);
		if (Part.Part && Part.Part->HasAntenna())
		{
			++AntennaCount;
			bHasOptical |= Part.Part->Antenna.Band == FName(TEXT("OPT"));
		}
	}
	TestTrue(TEXT("Satellite carries relay + deep-space antennas"),
		AntennaCount >= 2);
	TestTrue(TEXT("Satellite carries an optical terminal"), bHasOptical);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmDecouplerAttachTest,
	"CosmFoundry.Part.DecouplerAttach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmDecouplerAttachTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UVesselDefinition* Definition = MakeDecouplerTestCraft(
		GetTransientPackage());
	if (!TestNotNull(TEXT("Decoupler craft created"), Definition))
	{
		return false;
	}
	const TArray<FCosmDecouplerLink> Links =
		CosmVesselAssembler::BuildDecouplerLinks(*Definition);
	TestEqual(TEXT("One decoupler link"), Links.Num(), 1);
	if (Links.Num() == 1)
	{
		TestEqual(TEXT("Link separates stage 0"), Links[0].DecouplerStage, 0);
		TestEqual(TEXT("Parent starts at stage 1"), Links[0].ParentStage, 1);
		TestEqual(TEXT("Decoupler + lower stage are the child"),
			Links[0].ChildPartIndices.Num(), 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmDecouplerStageIsolationTest,
	"CosmFoundry.Part.DecouplerStageIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmDecouplerStageIsolationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UVesselDefinition* Definition = MakeDecouplerTestCraft(
		GetTransientPackage());
	if (!TestNotNull(TEXT("Multi-stage craft created"), Definition))
	{
		return false;
	}
	UPartDefinition* Tank2 = CosmPartCatalog::CreatePart(
		GetTransientPackage(), TEXT("tank_m"));
	UPartDefinition* Decoupler2 = CosmPartCatalog::CreatePart(
		GetTransientPackage(), TEXT("decoupler_m"));
	UPartDefinition* Payload = CosmPartCatalog::CreatePart(
		GetTransientPackage(), TEXT("probe_octo"));
	if (!Tank2 || !Decoupler2 || !Payload)
	{
		return false;
	}
	FCosmVesselPartInstance StageOneTank;
	StageOneTank.Part = Tank2;
	StageOneTank.Stage = 1;
	StageOneTank.RelTransform.SetLocation(FVector(0.0, 0.0, 600.0));
	Definition->Parts.Add(StageOneTank);

	FCosmVesselPartInstance StageOneLink;
	StageOneLink.Part = Decoupler2;
	StageOneLink.Stage = 1;
	StageOneLink.RelTransform.SetLocation(FVector(0.0, 0.0, 900.0));
	Definition->Parts.Add(StageOneLink);

	FCosmVesselPartInstance StageTwoPayload;
	StageTwoPayload.Part = Payload;
	StageTwoPayload.Stage = 2;
	StageTwoPayload.RelTransform.SetLocation(FVector(0.0, 0.0, 1200.0));
	Definition->Parts.Add(StageTwoPayload);

	const TArray<FCosmDecouplerLink> Links =
		CosmVesselAssembler::BuildDecouplerLinks(*Definition);
	TestEqual(TEXT("Two decoupler links"), Links.Num(), 2);
	const FCosmDecouplerLink* UpperLink = Links.FindByPredicate(
		[](const FCosmDecouplerLink& Link)
		{
			return Link.DecouplerStage == 1;
		});
	if (TestNotNull(TEXT("Stage-1 decoupler link exists"), UpperLink))
	{
		TestEqual(TEXT("Stage-1 child contains only stage-1 hardware"),
			UpperLink->ChildPartIndices.Num(), 3);
		TestFalse(TEXT("Stage-1 child does not clone the already-jettisoned first stage"),
			UpperLink->ChildPartIndices.Contains(0)
			|| UpperLink->ChildPartIndices.Contains(1));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmDecouplerSymmetryTest,
	"CosmFoundry.Part.DecouplerSymmetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmDecouplerSymmetryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UVesselDefinition* Definition = MakeDecouplerTestCraft(
		GetTransientPackage(), true);
	if (!TestNotNull(TEXT("Symmetric decoupler craft created"), Definition))
	{
		return false;
	}
	const TArray<FCosmDecouplerLink> Links =
		CosmVesselAssembler::BuildDecouplerLinks(*Definition);
	TestEqual(TEXT("Two decoupler links"), Links.Num(), 2);
	if (Links.Num() == 2)
	{
		TestEqual(TEXT("Both links have the same child count"),
			Links[0].ChildPartIndices.Num(), Links[1].ChildPartIndices.Num());
		TestTrue(TEXT("Decoupler instances differ"),
			Links[0].DecouplerPartIndex != Links[1].DecouplerPartIndex);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmDecouplerAutoStageTest,
	"CosmFoundry.Part.DecouplerAutoStage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmDecouplerAutoStageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UVesselDefinition* Definition = MakeDecouplerTestCraft(
		GetTransientPackage(), true);
	if (!TestNotNull(TEXT("Auto-stage craft created"), Definition))
	{
		return false;
	}
	const TArray<FCosmDecouplerLink> Links =
		CosmVesselAssembler::BuildDecouplerLinks(*Definition);
	for (int32 Index = 1; Index < Links.Num(); ++Index)
	{
		TestTrue(TEXT("Links sorted by stage"),
			Links[Index - 1].DecouplerStage <= Links[Index].DecouplerStage);
	}
	const FCosmVesselStats Stage0 = CosmVesselAssembler::ComputeStats(*Definition, 0);
	const FCosmVesselStats Stage1 = CosmVesselAssembler::ComputeStats(*Definition, 1);
	TestTrue(TEXT("Parent stage is lighter"),
		Stage1.WetMassKg < Stage0.WetMassKg);
	TestTrue(TEXT("Parent keeps a valid stage"),
		Stage1.StageCount >= 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSaveRoundTripTest,
	"CosmFoundry.Core.SaveRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSaveRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UCosmSaveGame* Save = NewObject<UCosmSaveGame>(GetTransientPackage());
	if (!TestNotNull(TEXT("Create save object"), Save))
	{
		return false;
	}
	Save->Header.Schema = UCosmSaveGame::CurrentSchema;
	Save->Header.Format = TEXT("cosmfoundry.save");
	Save->Header.UniverseTimeSec = 123456.75;
	Save->Header.GameVersion = TEXT("test");
	Save->Header.EngineVersion = TEXT("test");
	Save->Header.CreatedAtUtc = TEXT("2026-12-01T00:00:00Z");

	FCosmBodySave Body;
	Body.Name = TEXT("Foundry-1");
	Body.Elements.SemiMajorAxisM = 2.5e8;
	Body.Elements.Eccentricity = 0.01;
	Body.Elements.InclinationDeg = 0.05;
	Body.Elements.MeanAnomalyAtEpoch = 0.25;
	Body.Elements.EpochTimeSec = 123000.0;
	Save->Bodies.Add(Body);

	Save->Player.bValid = true;
	Save->Player.VesselName = TEXT("SaveTestVessel");
	Save->Player.UniPosM = FVector(2.1e8, 3.0e7, -4.0e6);
	Save->Player.UniVelMps = FVector(10.0, -20.0, 30.0);
	Save->Player.CurrentStage = 1;
	Save->Player.bHasStageFuelState = true;
	Save->Player.StageFuelKg = { 100.0, 250.0 };
	FCosmPartState PartState;
	PartState.PartId = TEXT("tank_m");
	PartState.Stage = 1;
	PartState.bTank = true;
	PartState.FuelCapacityKg = 250.0;
	Save->Player.PartStates.Add(PartState);
	FCosmDecouplerLink LinkState;
	LinkState.DecouplerPartId = TEXT("decoupler_m");
	LinkState.DecouplerPartIndex = 2;
	LinkState.DecouplerStage = 1;
	LinkState.ParentStage = 1;
	LinkState.ChildPartIndices = { 0 };
	Save->Player.DecouplerLinks.Add(LinkState);
	Save->Player.bHasVabConfig = true;
	Save->Player.VabConfig.StageCount = 2;

	Save->Session.SpaceTimeSec = 123456.75;
	Save->Session.Landing.bValid = true;
	Save->Session.Landing.PlanetName = TEXT("Foundry-1");
	Save->Session.Landing.Direction = FVector(1.0, 0.0, 0.0);
	Save->Session.HandoffMode = ECosmHandoffMode::LaunchToSpace;
	Save->Session.HandoffStage = 1;
	Save->Session.HandoffStageFuelKg = { 100.0, 250.0 };

	Save->SignalNetwork.bValid = true;
	Save->SignalNetwork.bAutoGroundStations = false;
	FCosmSignalStationRecord BodyStation;
	BodyStation.Id = TEXT("RADAR_1");
	BodyStation.BodyName = TEXT("Foundry-1");
	BodyStation.PositionM = FVector(2000100.0, 250000.0, -125000.0);
	BodyStation.bRelay = true;
	BodyStation.PowerDemandUnits = 2.0;
	BodyStation.PowerPriority = 3;
	FCosmAntennaSpec RadarAntenna;
	RadarAntenna.Band = TEXT("X");
	RadarAntenna.FrequencyHz = 8.4e9;
	RadarAntenna.TxPowerW = 300.0;
	RadarAntenna.TxGainDbi = 45.0;
	RadarAntenna.RxGainDbi = 45.0;
	RadarAntenna.BandwidthHz = 5.0e6;
	RadarAntenna.RequiredSnrDb = 3.0;
	RadarAntenna.bCanRelay = true;
	RadarAntenna.MaxRangeM = 5.0e9;
	BodyStation.Antennas.Add(RadarAntenna);
	Save->SignalNetwork.GroundStations.Add(BodyStation);
	FCosmSignalStationRecord FixedStation;
	FixedStation.Id = TEXT("DEEP_FIXED");
	FixedStation.BodyName = NAME_None;
	FixedStation.PositionM = FVector(-3.0e8, 4.0e8, 5.0e7);
	FixedStation.bRelay = false;
	FixedStation.Antennas.Add(RadarAntenna);
	Save->SignalNetwork.GroundStations.Add(FixedStation);
	Save->SignalNetwork.BodyRainRates.Add(TEXT("Foundry-1"), 12.5);
	Save->SignalNetwork.bAutoWeather = true;
	Save->SignalNetwork.Model.bHalfDuplexRelays = true;
	Save->SignalNetwork.Model.bRetransmission = true;
	Save->SignalNetwork.Model.ProtocolOverhead = 0.15;

	FCosmVesselSave ChildSave;
	ChildSave.VesselName = TEXT("SaveTestChild");
	ChildSave.UniPosM = FVector(2.2e8, 3.1e7, -4.1e6);
	ChildSave.UniVelMps = FVector(11.0, -21.0, 31.0);
	ChildSave.Rotation = FRotator(1.0, 2.0, 3.0);
	ChildSave.bOnRails = true;
	ChildSave.CurrentStage = 0;
	ChildSave.bHasStageFuelState = true;
	ChildSave.StageFuelKg = { 50.0 };
	FCosmVesselPartSave ChildPart;
	ChildPart.PartId = TEXT("tank_s_long");
	ChildPart.Stage = 0;
	ChildPart.RelTransform.SetLocation(FVector(0.0, 0.0, -100.0));
	ChildSave.Parts.Add(ChildPart);
	Save->Vessels.Add(ChildSave);

	FString Error;
	TestTrue(TEXT("Header validates"), UCosmSaveGame::ValidateHeader(Save->Header, Error));

	FCosmSaveHeader Bad = Save->Header;
	Bad.Schema = UCosmSaveGame::CurrentSchema + 1;
	TestFalse(TEXT("Newer schema is rejected"), UCosmSaveGame::ValidateHeader(Bad, Error));

	const FString Slot = FString::Printf(
		TEXT("CosmSaveTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!TestTrue(TEXT("Write save slot"), UGameplayStatics::SaveGameToSlot(Save, Slot, 0)))
	{
		return false;
	}
	USaveGame* RawLoaded = UGameplayStatics::LoadGameFromSlot(Slot, 0);
	UCosmSaveGame* Loaded = Cast<UCosmSaveGame>(RawLoaded);
	const bool bLoaded = TestNotNull(TEXT("Load save slot"), Loaded);
	if (bLoaded)
	{
		TestEqual(TEXT("Universe time round-trips"),
			Loaded->Header.UniverseTimeSec, 123456.75);
		TestEqual(TEXT("Body count round-trips"), Loaded->Bodies.Num(), 1);
		TestTrue(TEXT("Vessel position round-trips"),
			Loaded->Player.UniPosM.Equals(Save->Player.UniPosM, 1.0e-6));
		TestEqual(TEXT("Stage fuel round-trips"),
			Loaded->Player.StageFuelKg.Num(), 2);
		TestEqual(TEXT("Part state count round-trips"),
			Loaded->Player.PartStates.Num(), 1);
		if (Loaded->Player.PartStates.Num() == 1)
		{
			TestEqual(TEXT("Part id round-trips"),
				Loaded->Player.PartStates[0].PartId, FName(TEXT("tank_m")));
		}
		TestEqual(TEXT("Decoupler link count round-trips"),
			Loaded->Player.DecouplerLinks.Num(), 1);
		if (Loaded->Player.DecouplerLinks.Num() == 1)
		{
			TestEqual(TEXT("Decoupler child count round-trips"),
				Loaded->Player.DecouplerLinks[0].ChildPartIndices.Num(), 1);
		}
		TestTrue(TEXT("Landing direction round-trips"),
			Loaded->Session.Landing.Direction.Equals(FVector(1.0, 0.0, 0.0), 1.0e-9));
		TestEqual(TEXT("Handoff stage round-trips"),
			Loaded->Session.HandoffStage, 1);
		TestTrue(TEXT("Signal network validity round-trips"),
			Loaded->SignalNetwork.bValid && !Loaded->SignalNetwork.bAutoGroundStations);
		TestEqual(TEXT("Signal station count round-trips"),
			Loaded->SignalNetwork.GroundStations.Num(), 2);
		if (Loaded->SignalNetwork.GroundStations.Num() == 2)
		{
			const FCosmSignalStationRecord& LoadedBody = Loaded->SignalNetwork.GroundStations[0];
			const FCosmSignalStationRecord& LoadedFixed = Loaded->SignalNetwork.GroundStations[1];
			TestTrue(TEXT("Body-anchored station keeps its body and offset"),
				LoadedBody.Id == FName(TEXT("RADAR_1"))
				&& LoadedBody.BodyName == FName(TEXT("Foundry-1"))
				&& LoadedBody.PositionM.Equals(BodyStation.PositionM, 1.0e-6)
				&& LoadedBody.bRelay);
			TestTrue(TEXT("Station power budget round-trips"),
				FMath::IsNearlyEqual(LoadedBody.PowerDemandUnits, 2.0, 1.0e-9)
				&& LoadedBody.PowerPriority == 3);
			TestTrue(TEXT("Fixed relay keeps its position and relay flag"),
				LoadedFixed.Id == FName(TEXT("DEEP_FIXED"))
				&& LoadedFixed.BodyName.IsNone()
				&& LoadedFixed.PositionM.Equals(FixedStation.PositionM, 1.0e-6)
				&& !LoadedFixed.bRelay);
			TestTrue(TEXT("Station antenna hardware round-trips"),
				LoadedBody.Antennas.Num() == 1
				&& LoadedBody.Antennas[0].Band == FName(TEXT("X"))
				&& FMath::IsNearlyEqual(LoadedBody.Antennas[0].FrequencyHz, 8.4e9, 1.0)
				&& FMath::IsNearlyEqual(LoadedBody.Antennas[0].MaxRangeM, 5.0e9, 1.0)
				&& LoadedBody.Antennas[0].bCanRelay);
		}
		TestTrue(TEXT("Body rain rate round-trips"),
			FMath::IsNearlyEqual(
				Loaded->SignalNetwork.BodyRainRates.FindRef(TEXT("Foundry-1")), 12.5, 1.0e-9));
		TestTrue(TEXT("Auto weather and high-fidelity model options round-trip"),
			Loaded->SignalNetwork.bAutoWeather
			&& Loaded->SignalNetwork.Model.bHalfDuplexRelays
			&& Loaded->SignalNetwork.Model.bRetransmission
			&& FMath::IsNearlyEqual(Loaded->SignalNetwork.Model.ProtocolOverhead, 0.15, 1.0e-9));
		TestEqual(TEXT("Multi-vessel count round-trips"),
			Loaded->Vessels.Num(), 1);
		if (Loaded->Vessels.Num() == 1)
		{
			TestEqual(TEXT("Saved child name round-trips"),
				Loaded->Vessels[0].VesselName, FString(TEXT("SaveTestChild")));
			TestTrue(TEXT("Saved child position round-trips"),
				Loaded->Vessels[0].UniPosM.Equals(
					Save->Vessels[0].UniPosM, 1.0e-6));
			TestEqual(TEXT("Saved child part count round-trips"),
				Loaded->Vessels[0].Parts.Num(), 1);
			if (Loaded->Vessels[0].Parts.Num() == 1)
			{
				TestEqual(TEXT("Saved child part id round-trips"),
					Loaded->Vessels[0].Parts[0].PartId,
					FName(TEXT("tank_s_long")));
			}
		}
	}
	UGameplayStatics::DeleteGameInSlot(Slot, 0);
	return bLoaded;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmWarpGroundSettledTest,
	"CosmFoundry.Warp.GroundSettled",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmWarpGroundSettledTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmVesselWarpState State;
	State.bSettledOnGround = true;
	State.bOnRails = false;
	State.AltitudeM = 0.0;
	State.bInAtmosphere = true;

	FCosmVesselWarpLimits Limits;
	Limits.MaxSettledGroundRate = 1000.0;
	Limits.MaxAtmosphereRate = 4.0;
	Limits.MaxSpaceRate = 1000.0;
	Limits.SafeAltitudeM = 120000.0;

	TestTrue(TEXT("Settled craft gets the ground cap"),
		NearlyEqual(CosmWarpPolicy::ComputeCap(State, Limits), 1000.0, 1.0e-9));

	State.bSettledOnGround = false;
	TestTrue(TEXT("Lifting off drops back to live physics"),
		NearlyEqual(CosmWarpPolicy::ComputeCap(State, Limits), 1.0, 1.0e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmWarpAtmosphereBandTest,
	"CosmFoundry.Warp.AtmosphereBand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmWarpAtmosphereBandTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmVesselWarpState State;
	State.bOnRails = true;
	State.AltitudeM = 30000.0;
	State.bInAtmosphere = true;
	State.PeriapsisAltitudeM = 30000.0;

	FCosmVesselWarpLimits Limits;
	Limits.MaxAtmosphereRate = 4.0;
	Limits.MaxSpaceRate = 1000.0;
	Limits.SafeAltitudeM = 110000.0;

	TestTrue(TEXT("Atmosphere band stays at live pace"),
		NearlyEqual(CosmWarpPolicy::ComputeCap(State, Limits), 4.0, 1.0e-9));

	State.bInAtmosphere = false;
	State.AltitudeM = 80000.0;
	State.PeriapsisAltitudeM = 80000.0;
	TestTrue(TEXT("Safety buffer below the safe altitude stays at live pace"),
		NearlyEqual(CosmWarpPolicy::ComputeCap(State, Limits), 4.0, 1.0e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmWarpSpaceBandTest,
	"CosmFoundry.Warp.SpaceBandPerBody",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmWarpSpaceBandTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmVesselWarpState State;
	State.bOnRails = true;
	State.AltitudeM = 220000.0;
	State.bInAtmosphere = false;
	State.PeriapsisAltitudeM = 160000.0;

	FCosmVesselWarpLimits Limits;
	Limits.MaxAtmosphereRate = 4.0;
	Limits.MaxSpaceRate = 1000.0;
	Limits.SafeAltitudeM = 120000.0;

	TestTrue(TEXT("Above the safe altitude reaches x1000"),
		NearlyEqual(CosmWarpPolicy::ComputeCap(State, Limits), 1000.0, 1.0e-9));

	// Per-planet override: a heavy-atmosphere world can expose a lower cap.
	Limits.MaxSpaceRate = 500.0;
	Limits.SafeAltitudeM = 0.0;
	Limits.AtmosphereTopM = 100000.0;
	TestTrue(TEXT("Auto safe altitude is atmosphere top + 10 km"),
		NearlyEqual(Limits.GetSafeAltitudeM(), 110000.0, 1.0e-9));
	TestTrue(TEXT("Per-body space cap is honoured"),
		NearlyEqual(CosmWarpPolicy::ComputeCap(State, Limits), 500.0, 1.0e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmWarpReentryGuardTest,
	"CosmFoundry.Warp.ReentryGuard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmWarpReentryGuardTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmVesselWarpState State;
	State.bOnRails = true;
	State.AltitudeM = 220000.0;
	State.bInAtmosphere = false;
	State.PeriapsisAltitudeM = 45000.0;

	FCosmVesselWarpLimits Limits;
	Limits.MaxAtmosphereRate = 4.0;
	Limits.MaxSpaceRate = 1000.0;
	Limits.SafeAltitudeM = 120000.0;

	TestTrue(TEXT("A periapsis inside the atmosphere blocks high warp"),
		NearlyEqual(CosmWarpPolicy::ComputeCap(State, Limits), 4.0, 1.0e-9));

	State.PeriapsisAltitudeM = 125000.0;
	TestTrue(TEXT("A periapsis above the safe altitude releases high warp"),
		NearlyEqual(CosmWarpPolicy::ComputeCap(State, Limits), 1000.0, 1.0e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmWarpManualHandoffTest,
	"CosmFoundry.Warp.ManualHandoffStaysBehindCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmWarpManualHandoffTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmVesselWarpState State;
	State.bOnRails = false;
	State.AltitudeM = 200000.0;
	State.bInAtmosphere = false;
	State.bUnderThrust = false;

	FCosmVesselWarpLimits Limits;
	Limits.MaxAtmosphereRate = 4.0;
	Limits.MaxSpaceRate = 1000.0;
	Limits.SafeAltitudeM = 120000.0;

	// Above the safe altitude the vessel hands itself to rails when a >4x
	// rate is requested, but the cap must stay at the fine rate until that
	// handoff has actually happened; otherwise the manual frame would get a
	// rail-sized universe delta.
	TestTrue(TEXT("Manual craft above the safe altitude stays at the fine cap"),
		NearlyEqual(CosmWarpPolicy::ComputeCap(State, Limits), 4.0, 1.0e-9));

	State.bOnRails = true;
	State.PeriapsisAltitudeM = 300000.0;
	TestTrue(TEXT("Once on rails the same state releases the space cap"),
		NearlyEqual(CosmWarpPolicy::ComputeCap(State, Limits), 1000.0, 1.0e-9));

	TestTrue(TEXT("Approach cap ramps linearly with time to boundary"),
		NearlyEqual(CosmWarpPolicy::ComputeApproachCap(100.0, 4.0, 1000.0), 200.0, 1.0e-9));
	TestTrue(TEXT("Approach cap respects the space ceiling"),
		NearlyEqual(CosmWarpPolicy::ComputeApproachCap(10000.0, 4.0, 1000.0), 1000.0, 1.0e-9));
	TestTrue(TEXT("Approach cap floors at the atmosphere band"),
		NearlyEqual(CosmWarpPolicy::ComputeApproachCap(0.2, 4.0, 1000.0), 4.0, 1.0e-9));
	TestTrue(TEXT("Negative/invalid time to boundary uses the floor"),
		NearlyEqual(CosmWarpPolicy::ComputeApproachCap(-5.0, 4.0, 1000.0), 4.0, 1.0e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmMapOcclusionBehindTest,
	"CosmFoundry.Map.OcclusionBehindSphere",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmMapOcclusionBehindTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FVector Camera(-1000.0, 0.0, 0.0);
	const FVector Center(0.0, 0.0, 0.0);
	const FVector Behind(500.0, 0.0, 0.0);
	TestTrue(TEXT("A point behind a solid body is occluded"),
		CosmMapOcclusion::IsPointOccludedBySphere(
			Camera, Behind, Center, 100.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmMapOcclusionFrontTest,
	"CosmFoundry.Map.OcclusionFrontOfSphere",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmMapOcclusionFrontTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FVector Camera(-1000.0, 0.0, 0.0);
	const FVector Center(0.0, 0.0, 0.0);
	const FVector Front(-200.0, 0.0, 0.0);
	TestFalse(TEXT("A point between camera and body is visible"),
		CosmMapOcclusion::IsPointOccludedBySphere(
			Camera, Front, Center, 100.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmMapOcclusionMissTest,
	"CosmFoundry.Map.OcclusionMiss",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmMapOcclusionMissTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FVector Camera(-1000.0, 0.0, 0.0);
	const FVector Center(0.0, 0.0, 0.0);
	const FVector OffAxis(500.0, 500.0, 0.0);
	TestFalse(TEXT("A point outside the body silhouette is visible"),
		CosmMapOcclusion::IsPointOccludedBySphere(
			Camera, OffAxis, Center, 100.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmMapOcclusionSegmentTest,
	"CosmFoundry.Map.OcclusionSegmentMidpoint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmMapOcclusionSegmentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FVector Camera(-1000.0, 0.0, 0.0);
	const FVector Center(0.0, 0.0, 0.0);
	const FVector A(500.0, 500.0, 0.0);
	const FVector B(500.0, -500.0, 0.0);
	TestTrue(TEXT("A chord whose midpoint passes behind a body is hidden"),
		CosmMapOcclusion::IsSegmentOccludedBySphere(
			Camera, A, B, Center, 100.0));
	return true;
}

namespace
{
	FCosmVabPart MakeVabGraphPart(
		FName Id, const FVector& ScaleM, const FVector& LocationM)
	{
		UPartDefinition* Definition = NewObject<UPartDefinition>(
			GetTransientPackage());
		Definition->PartId = Id;
		Definition->DisplayName = FText::FromName(Id);
		Definition->Physics.SizeM = ScaleM;
		Definition->Visual.MeshScaleM = ScaleM;
		Definition->bConfigMigrated = true;

		FCosmVabPart Part;
		Part.PartId = Id;
		Part.Part = Definition;
		Part.Transform = FTransform(
			FRotator::ZeroRotator, LocationM * 100.0, ScaleM);
		return Part;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVabGraphConnectivityTest,
	"CosmFoundry.Vab.GraphConnectivity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVabGraphConnectivityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TArray<FCosmVabPart> Parts;
	Parts.Add(MakeVabGraphPart(
		TEXT("tank"), FVector(1.25, 1.25, 1.8), FVector(0, 0, 2.5)));
	FCosmVabPart Engine = MakeVabGraphPart(
		TEXT("engine"), FVector(1.2, 1.2, 1.6), FVector(0, 0, 0.8));
	Engine.Transform.SetRotation(FRotator(180.0, 0.0, 0.0).Quaternion());
	Parts.Add(Engine);
	Parts.Add(MakeVabGraphPart(
		TEXT("free"), FVector(1.7, 1.7, 1.7), FVector(20, 0, 2.5)));

	TestTrue(TEXT("Tank and inverted engine touch"),
		CosmVabGraph::PartsTouch(Parts[0], Parts[1]));
	TestFalse(TEXT("A part 20 m away is not connected"),
		CosmVabGraph::PartsTouch(Parts[0], Parts[2]));

	int32 Root = INDEX_NONE;
	const TArray<bool> Connected = CosmVabGraph::ComputeConnectedParts(Parts, Root);
	TestEqual(TEXT("Three parts are evaluated"), Connected.Num(), 3);
	if (Connected.Num() == 3)
	{
		TestTrue(TEXT("Tank belongs to the assembly"), Connected[0]);
		TestTrue(TEXT("Engine belongs to the assembly"), Connected[1]);
		TestFalse(TEXT("Free part is detached"), Connected[2]);
	}
	TestTrue(TEXT("A component root was selected"), Parts.IsValidIndex(Root));

	TArray<FCosmVabPart> Inferred = Parts;
	CosmVabGraph::InferParentLinks(Inferred);
	TestEqual(TEXT("Stack inference points the engine at the tank"),
		Inferred[1].Parent, 0);
	TestEqual(TEXT("Detached part stays parentless"),
		Inferred[2].Parent, INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVabReleaseOrderTest,
	"CosmFoundry.Vab.ReleaseOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVabReleaseOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TArray<FCosmVabPart> Parts;
	Parts.Add(MakeVabGraphPart(
		TEXT("lower_tank"), FVector(1.25, 1.25, 2.0), FVector(0, 0, 0.0)));
	Parts.Add(MakeVabGraphPart(
		TEXT("lower_sep"), FVector(1.25, 1.25, 0.4), FVector(0, 0, 1.2)));
	Parts.Add(MakeVabGraphPart(
		TEXT("upper_tank"), FVector(1.25, 1.25, 2.0), FVector(0, 0, 2.5)));
	Parts.Add(MakeVabGraphPart(
		TEXT("upper_sep"), FVector(1.25, 1.25, 0.4), FVector(0, 0, 3.7)));
	Parts.Add(MakeVabGraphPart(
		TEXT("chute"), FVector(1.25, 1.25, 1.0), FVector(0, 0, 4.8)));
	Parts[1].Part->bDecoupler = true;
	Parts[3].Part->bDecoupler = true;
	Parts[4].Part->bParachute = true;
	Parts[0].Stage = 0;
	Parts[1].Stage = 0;
	Parts[2].Stage = 1;
	Parts[3].Stage = 1;
	Parts[4].Stage = 2;

	CosmVabGraph::NormalizeReleaseOrders(Parts);
	CosmVabGraph::ApplyReleaseOrder(Parts);
	TestEqual(TEXT("Lower decoupler fires first"), Parts[1].Stage, 0);
	TestEqual(TEXT("Upper decoupler fires second"), Parts[3].Stage, 1);
	TestEqual(TEXT("Lower tank follows the first separation"), Parts[0].Stage, 0);
	TestEqual(TEXT("Upper tank follows the second separation"), Parts[2].Stage, 1);
	TestEqual(TEXT("Chute stays with the surviving stack"), Parts[4].Stage, 2);
	TestEqual(TEXT("Chute action waits for both decouplers"),
		Parts[4].ActionStage, 2);

	TestTrue(TEXT("The upper decoupler can be moved to the first slot"),
		CosmVabGraph::MoveReleaseEvent(Parts, 3, 0));
	TestEqual(TEXT("The moved decoupler owns stage 0"), Parts[3].Stage, 0);
	TestEqual(TEXT("The other decoupler owns stage 1"), Parts[1].Stage, 1);
	TestEqual(TEXT("The upper tank now leaves with the first action"),
		Parts[2].Stage, 0);
	TestEqual(TEXT("The lower tank now leaves with the second action"),
		Parts[0].Stage, 1);
	TestEqual(TEXT("The chute still survives to the final stage"),
		Parts[4].Stage, 2);

	const TArray<FCosmVabReleaseEvent> Events =
		CosmVabGraph::BuildReleaseEvents(Parts);
	TestEqual(TEXT("Three release events are exposed"), Events.Num(), 3);
	if (Events.Num() == 3)
	{
		TestEqual(TEXT("Moved decoupler is first in the UI"), Events[0].PartIndex, 3);
		TestEqual(TEXT("Chute is last in the UI"), Events[2].PartIndex, 4);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmWarpTimeAccountingTest, "CosmFoundry.Warp.HighRateTimeAccounting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmWarpTimeAccountingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	struct FCase { double Rate; float Dt; int32 Frames; double Expected; };
	const FCase Cases[] = {
		{1000.0, 1.0f / 60.0f, 600, 10000.0},
		{10000.0, 1.0f / 60.0f, 600, 100000.0},
		{100000.0, 1.0f / 30.0f, 300, 1000000.0},
	};

	for (const FCase& Case : Cases)
	{
		UCosmTimeSubsystem* Time = NewObject<UCosmTimeSubsystem>(GetTransientPackage());
		if (!TestNotNull(TEXT("Time subsystem"), Time))
		{
			return true;
		}
		Time->SetWarpRate(Case.Rate);
		double Total = 0.0;
		for (int32 Frame = 0; Frame < Case.Frames; ++Frame)
		{
			Total += Time->AdvanceAndGetDelta(Case.Dt);
		}
		TestTrue(*FString::Printf(TEXT("Rate %.0f advances %.0f s (got %.3f)"),
			Case.Rate, Case.Expected, Total),
			FMath::IsNearlyEqual(Total, Case.Expected, Case.Expected * 1.0e-4));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmWarpBacklogCancelTest, "CosmFoundry.Warp.BacklogCancelledOnSlowdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmWarpBacklogCancelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UCosmTimeSubsystem* Time = NewObject<UCosmTimeSubsystem>(GetTransientPackage());
	if (!TestNotNull(TEXT("Time subsystem"), Time))
	{
		return true;
	}

	// One 0.1 s frame at 100000x requests 10000 s; the frame hands 8000 to the
	// simulation and carries 2000 s.
	Time->SetWarpRate(100000.0);
	const double First = Time->AdvanceAndGetDelta(0.1f);
	TestEqual(TEXT("Frame budget caps the advance"), First, 8000.0, 1.0e-6);
	TestTrue(TEXT("Remainder is carried"), Time->GetPendingUniverseSec() > 1000.0);

	// Dropping the rate (flight safety cap) must cancel the old backlog; the
	// next frame advances only the new rate's worth.
	Time->SetFlightWarpRateCap(1.0);
	const double Second = Time->AdvanceAndGetDelta(1.0f / 60.0f);
	TestTrue(TEXT("Slowdown frame advances about one 60 FPS step"), Second <= 0.02 + 1.0e-9);
	TestEqual(TEXT("Backlog cleared"), Time->GetPendingUniverseSec(), 0.0, 1.0e-9);
	TestTrue(TEXT("Cancellation is recorded"), Time->GetCancelledUniverseSec() > 1000.0);

	// Re-writing the same rate must not throw away a fresh backlog. Restore the
	// flight cap first: the slowdown above left it at 1x, so the old version of
	// this block compared two zero backlogs and proved nothing.
	Time->SetFlightWarpRateCap(100000.0);
	Time->SetWarpRate(100000.0);
	Time->AdvanceAndGetDelta(0.1f);
	const double Pending = Time->GetPendingUniverseSec();
	TestTrue(TEXT("Fresh backlog exists before the same-rate write"), Pending > 1000.0);
	const double CancelledBefore = Time->GetCancelledUniverseSec();
	Time->SetWarpRate(100000.0);
	TestEqual(TEXT("Same-rate write keeps the backlog"), Time->GetPendingUniverseSec(), Pending, 1.0e-6);
	TestEqual(TEXT("Same-rate write does not add to the cancelled total"),
		Time->GetCancelledUniverseSec(), CancelledBefore, 1.0e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmWarpEventTruncationTest, "CosmFoundry.Warp.EventTruncation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmWarpEventTruncationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UCosmTimeSubsystem* Time = NewObject<UCosmTimeSubsystem>(GetTransientPackage());
	if (!TestNotNull(TEXT("Time subsystem"), Time))
	{
		return true;
	}
	Time->SetWarpRate(1000.0);
	// The clock may not step past the registered ignition even though the
	// frame requested a full 1000 s.
	const uint64 EventHandle = Time->RegisterEvent(500.0);
	const double First = Time->AdvanceAndGetDelta(1.0f);
	TestEqual(TEXT("Step stops exactly at the event"), First, 500.0, 1.0e-6);
	TestEqual(TEXT("Universe time sits on the event"), Time->GetUniverseTime(), 500.0, 1.0e-6);

	// The tail is carried, not dropped: after the owner clears the event the
	// clock resumes at full rate.
	Time->UnregisterEvent(EventHandle);
	Time->AdvanceAndGetDelta(1.0f);
	TestEqual(TEXT("Clock resumes after the event"), Time->GetUniverseTime(), 2000.0, 1.0e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmWarpEventPrecisionTest, "CosmFoundry.Warp.EventExactTimeAndSanitizedDelta",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmWarpEventPrecisionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UCosmTimeSubsystem* Time = NewObject<UCosmTimeSubsystem>(GetTransientPackage());
	if (!TestNotNull(TEXT("Time subsystem"), Time))
	{
		return true;
	}
	Time->SetUniverseTime(10000.0);
	Time->SetWarpRate(10000.0);
	const double EventSec = 10000.0 + 1234.567890123;
	double ObservedEnd = -1.0;
	Time->OnStepAdvanced().AddLambda(
		[&ObservedEnd](const FCosmSimulationStep& Step) { ObservedEnd = Step.EndUniverseTimeSec; });
	Time->RegisterEvent(EventSec);
	const double First = Time->AdvanceAndGetDelta(0.5);
	TestTrue(TEXT("Step truncates at the event offset"),
		NearlyEqual(First, EventSec - 10000.0, 1.0e-9));
	TestTrue(TEXT("Clock lands exactly on the event time"),
		Time->GetUniverseTime() == EventSec);
	TestTrue(TEXT("Broadcast step ends exactly on the event time"),
		ObservedEnd == EventSec);
	TestTrue(TEXT("Remainder is carried after truncation"),
		Time->GetPendingUniverseSec() > 0.0);

	// Sanitised frame deltas: a paused/negative or NaN frame must not move
	// the clock or poison the carried backlog.
	UCosmTimeSubsystem* Clean = NewObject<UCosmTimeSubsystem>(GetTransientPackage());
	Clean->SetWarpRate(10.0);
	TestTrue(TEXT("Negative frame delta advances nothing"),
		NearlyEqual(Clean->AdvanceAndGetDelta(-0.25), 0.0, 1.0e-12));
	TestTrue(TEXT("NaN frame delta advances nothing"),
		NearlyEqual(Clean->AdvanceAndGetDelta(FMath::Sqrt(-1.0)), 0.0, 1.0e-12));
	TestTrue(TEXT("Backlog resumes cleanly after invalid frames"),
		NearlyEqual(Clean->AdvanceAndGetDelta(0.1), 1.0, 1.0e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmWarpMultiVesselEventsTest, "CosmFoundry.Warp.MultiVesselEvents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmWarpMultiVesselEventsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UCosmTimeSubsystem* Time = NewObject<UCosmTimeSubsystem>(GetTransientPackage());
	if (!TestNotNull(TEXT("Time subsystem"), Time))
	{
		return true;
	}
	Time->SetWarpRate(1000.0);

	// Registered out of order; the clock stops at the earliest each time.
	const uint64 A = Time->RegisterEvent(500.0);
	const uint64 B = Time->RegisterEvent(1200.0);
	const uint64 C = Time->RegisterEvent(3000.0);
	Time->AdvanceAndGetDelta(1.0f);
	TestEqual(TEXT("First stop is the earliest event"), Time->GetUniverseTime(), 500.0, 1.0e-6);

	Time->UnregisterEvent(A);
	Time->AdvanceAndGetDelta(1.0f);
	TestEqual(TEXT("Cancelling A leaves B as the next stop"), Time->GetUniverseTime(), 1200.0, 1.0e-6);

	Time->UnregisterEvent(B);
	Time->AdvanceAndGetDelta(1.0f);
	TestEqual(TEXT("Cancelling B leaves C"), Time->GetUniverseTime(), 3000.0, 1.0e-6);

	// Same-time events: both are per-owner registrations and coexist.
	UCosmTimeSubsystem* Time2 = NewObject<UCosmTimeSubsystem>(GetTransientPackage());
	Time2->SetWarpRate(1000.0);
	Time2->RegisterEvent(500.0);
	Time2->RegisterEvent(500.0);
	Time2->AdvanceAndGetDelta(1.0f);
	TestEqual(TEXT("Two events at the same instant stop the clock once"), Time2->GetUniverseTime(), 500.0, 1.0e-6);

	// Rescheduling moves only that owner's event.
	UCosmTimeSubsystem* Time3 = NewObject<UCosmTimeSubsystem>(GetTransientPackage());
	Time3->SetWarpRate(1000.0);
	const uint64 Move = Time3->RegisterEvent(3000.0);
	Time3->UpdateEvent(Move, 200.0);
	Time3->AdvanceAndGetDelta(1.0f);
	TestEqual(TEXT("Updated event replaces the original time"), Time3->GetUniverseTime(), 200.0, 1.0e-6);
	Time3->ClearAllEvents();
	Time3->AdvanceAndGetDelta(1.0f);
	// The 800 s carried from the truncated frame is spent first, then the new 1000 s.\n	TestEqual(TEXT("Cleared events no longer truncate"), Time3->GetUniverseTime(), 2000.0, 1.0e-6);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
