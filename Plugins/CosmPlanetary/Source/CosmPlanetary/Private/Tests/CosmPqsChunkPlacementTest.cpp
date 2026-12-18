#include "CosmTerrainLODComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmPlanetActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPqsChunkPlacementTest,
	"CosmFoundry.Planetary.ChunkPlacementWhilePlanetMoves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPqsChunkPlacementTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	ACosmPlanetActor* Planet = World->SpawnActor<ACosmPlanetActor>();
	if (!TestNotNull(TEXT("Planet actor"), Planet))
	{
		return false;
	}
	UCosmTerrainLODComponent& Terrain = *Planet->Terrain;
	constexpr int32 GridRes = 8;
	Terrain.GridRes = GridRes;
	Terrain.CollisionGridRes = 0;
	Planet->FarShell = nullptr; // Only the PQS needs to be initialized.
	UPlanetDefinition* Definition = NewObject<UPlanetDefinition>(Planet);
	Definition->RadiusMeters = 2000000.0;
	Definition->bHasOcean = false;
	Planet->InitWithDefinition(Definition);

	// East edge of +X and north edge of +Y cover the same cube edge interval.
	const FCosmQuadId EastEdge(0, 4, 15, 8);
	const FCosmQuadId NorthEdge(2, 4, 8, 15);
	FCosmChunkNeighborLevels EastNeighbors;
	EastNeighbors.EastA = EastNeighbors.EastB = NorthEdge.Level;
	FCosmChunkNeighborLevels NorthNeighbors;
	NorthNeighbors.NorthA = NorthNeighbors.NorthB = EastEdge.Level;
	const FVector StartUniM(10000.0, 20000.0, -15000.0);
	Planet->SetUniversePosMeters(StartUniM);

	auto BuildAndUpload = [&](const FCosmQuadId& Quad, const FCosmChunkNeighborLevels& Neighbors,
		const FVector& UploadPlanetUniM, bool bRebuild)
	{
		Terrain.StartChunkBuild(Quad, Neighbors, bRebuild);
		const TSharedPtr<FCosmPendingChunkBuild>* Pending = Terrain.PendingBuilds.Find(Quad.Key());
		if (!TestTrue(TEXT("Chunk queued for async build"), Pending && Pending->IsValid()))
		{
			return false;
		}
		Planet->SetUniversePosMeters(UploadPlanetUniM);
		Planet->SetUniverseRotation(FQuat(FVector::UpVector, bRebuild ? 1.1 : (Quad.Face == EastEdge.Face ? 0.3 : 0.8)));
		(*Pending)->Future.Wait();
		const int32 UpdatesBeforeUpload = Terrain.MeshUpdatesTotal;
		Terrain.ProcessBuildQueue(1);
		return TestTrue(TEXT("Chunk uploaded"),
			Terrain.IsChunkBuilt(Quad) && Terrain.MeshUpdatesTotal == UpdatesBeforeUpload + 1);
	};

	if (!BuildAndUpload(EastEdge, EastNeighbors, StartUniM, false)
		|| !BuildAndUpload(NorthEdge, NorthNeighbors, StartUniM + FVector(100.0, -80.0, 30.0), false))
	{
		return false;
	}

	const FCosmChunkEntry& East = Terrain.Chunks.FindChecked(static_cast<int64>(EastEdge.Key()));
	FCosmChunkEntry& North = Terrain.Chunks.FindChecked(static_cast<int64>(NorthEdge.Key()));
	Terrain.ShowEntry(North);
	Terrain.BuildCollisionChunk(NorthEdge, North);
	if (!TestNotNull(TEXT("Collision twin"), North.CollisionMesh.Get()))
	{
		return false;
	}

	auto CheckPlacement = [&]()
	{
		constexpr double ToleranceCm = 5.0;
		const FVector EastCenterRelCm = East.Mesh->GetRelativeLocation();
		const FVector NorthCenterRelCm = North.Mesh->GetRelativeLocation();
		TestTrue(TEXT("Visual and collision centers coincide"),
			NorthCenterRelCm.Equals(North.CollisionMesh->GetRelativeLocation(), ToleranceCm));

		// Rebuilt chunks keep their geometry in the section they last wrote, so read the
		// active one instead of assuming index zero.
		const int32 EastIdx = FMath::Max(0, Terrain.GetChunkActiveSection(EastEdge.Key()));
		const int32 NorthIdx = FMath::Max(0, Terrain.GetChunkActiveSection(NorthEdge.Key()));
		const FProcMeshSection& EastSection = *East.Mesh->GetProcMeshSection(EastIdx);
		const FProcMeshSection& NorthSection = *North.Mesh->GetProcMeshSection(NorthIdx);
		TestTrue(TEXT("Collision inherits the rotating surface"),
			North.CollisionMesh->GetComponentQuat().Equals(Planet->GetActorQuat(), 1.e-7));
		double MaxSeamErrorCm = 0.0;
		for (int32 I = 0; I <= GridRes; ++I)
		{
			const FVector EastVertexRelCm = EastCenterRelCm
				+ EastSection.ProcVertexBuffer[I * (GridRes + 1) + GridRes].Position;
			const FVector NorthVertexRelCm = NorthCenterRelCm
				+ NorthSection.ProcVertexBuffer[GridRes * (GridRes + 1) + I].Position;
			MaxSeamErrorCm = FMath::Max(MaxSeamErrorCm,
				FVector::Dist(East.Mesh->GetComponentTransform().TransformPosition(EastVertexRelCm - EastCenterRelCm),
					North.Mesh->GetComponentTransform().TransformPosition(NorthVertexRelCm - NorthCenterRelCm)));
		}
		TestTrue(FString::Printf(TEXT("Cross-face seam error %.3f cm < %.1f cm"),
			MaxSeamErrorCm, ToleranceCm), MaxSeamErrorCm < ToleranceCm);
	};

	CheckPlacement();
	if (!BuildAndUpload(NorthEdge, NorthNeighbors, StartUniM + FVector(240.0, 30.0, -60.0), true))
	{
		return false;
	}
	CheckPlacement();
	// At high FPS the angular increment is smaller than the engine's usual
	// rotator tolerance, but moves a vertex by tens of centimetres.
	for (int32 Frame = 1; Frame <= 24; ++Frame)
	{
		const FQuat Spin(FVector::UpVector, 1.1 + Frame * 7.27e-5 / 240.0);
		Planet->SetUniverseRotation(Spin);
		const FVector Expected = Planet->GetActorLocation() + Spin.RotateVector(North.Mesh->GetRelativeLocation());
		TestTrue(TEXT("A 240 Hz spin step moves the patch to its absolute target"),
			North.Mesh->GetComponentLocation().Equals(Expected, 0.1));
	}
	return true;
}

#endif
