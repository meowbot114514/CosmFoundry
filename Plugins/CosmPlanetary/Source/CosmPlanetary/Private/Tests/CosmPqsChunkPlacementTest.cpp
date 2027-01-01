#include "CosmTerrainLODComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmPlanetActor.h"
#include "CosmBodyFrame.h"
#include "CosmBodyRotation.h"
#include "CosmOriginSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPqsCollisionReadinessTest, "CosmFoundry.Planetary.CollisionReadiness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPqsCollisionReadinessTest::RunTest(const FString& Parameters)
{
	// At a 2,000 km radius the first cook step must move a few metres,
	// including at frame rates above 120 Hz and away from the chunk centre.
	constexpr double ChunkSpinPeriodSec = 86400.0;
	constexpr double TiltDeg = 12.0;
	constexpr double NowSec = 12345.0;
	const FVector PlanetCm(-2.1e8, 7.4e7, 1200.0);
	const FVector CenterCm(2.e8, 0.0, 0.0);
	const FVector Spin = FCosmBodyFrame::AngularVelocityRadPerSec(ChunkSpinPeriodSec, TiltDeg);
	const FQuat Rotation = FCosmBodyRotation::Evaluate(ChunkSpinPeriodSec, TiltDeg, NowSec);
	const FTransform Target(Rotation, PlanetCm + Rotation.RotateVector(CenterCm));
	for (double DeltaSec : {1.0 / 60.0, 1.0 / 240.0})
	{
		const FTransform Prev = UCosmTerrainLODComponent::PreviousCollisionPose(Target, PlanetCm, Spin, DeltaSec);
		const FQuat Expected = FCosmBodyRotation::Evaluate(ChunkSpinPeriodSec, TiltDeg, NowSec - DeltaSec);
		TestTrue(TEXT("Cook seeds the previous orientation"), Prev.GetRotation().Equals(Expected, 1.e-10));
		const FVector CornerCm(11000.0, -6000.0, 3500.0);
		TestTrue(TEXT("Rotating off-centre support follows the exact surface arc in cm"),
			Prev.TransformPosition(CornerCm).Equals(PlanetCm + Expected.RotateVector(CenterCm + CornerCm), 1.e-4));
	}
	TestTrue(TEXT("A frozen surface gets no artificial sweep"),
		UCosmTerrainLODComponent::PreviousCollisionPose(Target, PlanetCm, FVector::ZeroVector, 1.0 / 60.0).Equals(Target));
	TestTrue(TEXT("An unadvanced world gets no artificial sweep"),
		UCosmTerrainLODComponent::PreviousCollisionPose(Target, PlanetCm, Spin, 0.0).Equals(Target));

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Planet = World->SpawnActor<ACosmPlanetActor>();
	if (!TestNotNull(TEXT("Planet"), Planet)) { return false; }
	UCosmTerrainLODComponent& Terrain = *Planet->Terrain;
	// Two sloping triangles share the same AABB. Only one is cooked at first.
	const FVector PatchM(0.0, 0.0, 2.e6);
	const TArray<FVector> Corners = {
		FVector(-100, -100, -40), FVector(100, -100, 40),
		FVector(-100, 100, -40), FVector(100, 100, 40)
	};
	auto AddTriangle = [&](int64 Id, const TArray<int32>& Indices)
	{
		UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(Planet);
		Mesh->bUseAsyncCooking = false;
		Mesh->SetCollisionProfileName(TEXT("BlockAll"));
		Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Planet->AddInstanceComponent(Mesh);
		Mesh->RegisterComponent();
		Mesh->SetWorldLocationAndRotation(FVector(13000, -800, 90), FQuat(FVector::UpVector, 0.7));
		Mesh->CreateMeshSection_LinearColor(0, Corners, Indices, TArray<FVector>(), TArray<FVector2D>(),
			TArray<FLinearColor>(), TArray<FProcMeshTangent>(), true);
		FCosmChunkEntry& Entry = Terrain.Chunks.Add(Id);
		Entry.bVisible = Entry.bCollisionBuilt = true;
		Entry.CollisionMesh = Mesh;
		Entry.CenterRelM = PatchM;
		return Mesh;
	};
	auto FocusAbove = [&PatchM](double X)
	{
		const FVector PointM = PatchM + FVector(X, X, X * 0.4);
		return PointM + PointM.GetSafeNormal() * 14.0;
	};
	AddTriangle(1, {0, 2, 1});
	TestTrue(TEXT("Slope directly below the focus"), Terrain.HasReadyCollisionNear(FocusAbove(-0.5), 4000.0));
	TestFalse(TEXT("Search stops before the slope"), Terrain.HasReadyCollisionNear(FocusAbove(-0.5), 13.0));
	TestFalse(TEXT("An empty AABB corner cannot trigger Chaos"), Terrain.HasReadyCollisionNear(FocusAbove(0.5), 4000.0));
	auto* Second = AddTriangle(2, {1, 2, 3});
	TestTrue(TEXT("Neighbour now covers the focus"), Terrain.HasReadyCollisionNear(FocusAbove(0.5), 15.0));
	TestTrue(TEXT("Shared edge has support"), Terrain.HasReadyCollisionNear(FocusAbove(0.0), 15.0));
	Second->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	TestFalse(TEXT("Query-only geometry offers no physical support"), Terrain.HasReadyCollisionNear(FocusAbove(0.5), 15.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSurfaceEpochTest, "CosmFoundry.Planetary.SurfaceEpoch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSurfaceEpochTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Planet = World->SpawnActor<ACosmPlanetActor>();
	if (!TestNotNull(TEXT("Planet"), Planet)) { return false; }
	Planet->FarShell = nullptr;
	auto* Def = NewObject<UPlanetDefinition>(Planet);
	Def->RadiusMeters = 2000000.0;
	Def->RotationPeriodSec = 86400.0;
	Def->AxialTiltDeg = 12.0;
	Def->bHasOcean = false;
	Planet->InitWithDefinition(Def);
	Planet->SetUniverseRotation(FQuat(FVector::RightVector, 0.73));
	const auto Pose = Planet->GetActorQuat();
	const FCosmBodyHandle Body{1};
	for (const FVector& Dir : {FVector::UpVector, -FVector::UpVector, FVector(1,1,0.2).GetSafeNormal(), FVector::ForwardVector})
	{
		for (double Epoch : {0.0, 21600.0, 86400.0, -21600.0})
		{
			const FQuat Rotation = Planet->IsRotationEnabled()
				? FCosmBodyRotation::Evaluate(86400.0, 12.0, Epoch) : FQuat::Identity;
			const FVector Local = Dir * Def->RadiusMeters;
			FCosmSurfaceSample Predicted, Fixed;
			Predicted.DeckHeightM = 999999.0;
			TestTrue(TEXT("Query at requested epoch"), Planet->SampleSurface(Body, Epoch, Rotation.RotateVector(Local), Predicted));
			TestTrue(TEXT("Direct body fixed query"), Planet->SampleFixedSurface(Body, Epoch, Local, Fixed));
			TestTrue(TEXT("Direction recovered independently of actor pose"), Predicted.BodyFixedDir.Equals(Dir, 1.e-9));
			TestEqual(TEXT("Same terrain as the mesh sampler"), Predicted.TerrainHeightM, Planet->GetHeightAtDirMeters(Dir), 0.001);
			TestTrue(TEXT("Fixed and inertial APIs agree"), Predicted.BodyRelativeM.Equals(Fixed.BodyRelativeM, 1.e-6));
			TestFalse(TEXT("No stale platform data"), Predicted.DeckHeightM.IsSet());
			TestTrue(TEXT("Finite outward surface normal"), (Planet->NaturalNormal(Predicted) | Predicted.GetRadialUp()) > 0);
			TestTrue(TEXT("Velocity tangent to surface"), FMath::Abs(Predicted.GetSurfaceVelocityMps() | Predicted.GetRadialUp()) < 1.e-6);
		}
	}
	TestTrue(TEXT("Prediction never rotates the rendered planet"), Planet->GetActorQuat().Equals(Pose));
	FCosmSurfaceSample Water;
	Water.bHasOcean = true;
	Water.TerrainHeightM = -100;
	Water.DeckHeightM = 3.0;
	Water.ClearanceGuardM = 8.0;
	TestEqual(TEXT("Sea surface"), Water.GetNaturalHeightM(), 0.0);
	TestEqual(TEXT("Deck"), Water.GetFloorHeightM(), 3.0);
	TestEqual(TEXT("Guard"), Water.GetSurfaceHeightM(), 8.0);
	TestEqual(TEXT("Seabed preserved"), Water.TerrainHeightM, -100.0);
	return true;
}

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
	// Exercise the real neighbour resolver, not just hand-authored fan
	// data. A 255 sentinel included in max() once put skirts on every edge.
	TMap<uint64, FCosmQuadId> Leaves;
	Leaves.Add(EastEdge.Key(), EastEdge);
	Leaves.Add(NorthEdge.Key(), NorthEdge);
	const FCosmQuadId West(0, 4, 14, 8);
	Leaves.Add(West.Key(), West);
	const auto Resolved = Terrain.QueryNeighborLevels(EastEdge, Leaves, true);
	TestEqual(TEXT("West edge is not a skirt"), Resolved.WestA, West.Level);
	TestEqual(TEXT("Both halves resolve"), Resolved.WestB, West.Level);
	TestEqual(TEXT("Across cube face"), Resolved.East, NorthEdge.Level);
	TestEqual(TEXT("Uncovered edge retains flange"), Resolved.South, CosmNoNeighborLevel);
	TestTrue(TEXT("Remove stale flange"), Terrain.NeedsEdgeRebuild({}, Resolved, EastEdge.Level));
	Leaves.Remove(West.Key());
	for (int32 I = 0; I < 4; ++I)
	{
		const FCosmQuadId Child = West.Child(I);
		Leaves.Add(Child.Key(), Child);
	}
	const auto Finer = Terrain.QueryNeighborLevels(EastEdge, Leaves, true);
	TestEqual(TEXT("Detect finer western neighbour"), int32(Finer.West), int32(West.Level) + 1);
	TestFalse(TEXT("No redundant rebuild on finer split"), Terrain.NeedsEdgeRebuild(Resolved, Finer, EastEdge.Level));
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
		const FVector NorthVisualWorldCm = Planet->GetActorTransform().TransformPosition(
			NorthCenterRelCm);
		// Collision twins are detached from the planet root so they can feed
		// kinematic surface velocity to Chaos; compare in world space.
		TestTrue(TEXT("Visual and collision centers coincide"),
			NorthVisualWorldCm.Equals(North.CollisionMesh->GetComponentLocation(), ToleranceCm));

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
	// This actor has no focus provider. Position changes above automatically
	// selected shell-only mode, even though the fixture showed its own twin.
	Terrain.SetSuppressed(false);
	TestTrue(TEXT("Only the visible collision twin needs frame sync"),
		Terrain.ActiveCollisionKeys.Contains(int64(NorthEdge.Key())));
	Terrain.SetSuppressed(true);
	TestTrue(TEXT("Suppression disables contacts before deferred release"),
		Terrain.ActiveCollisionKeys.IsEmpty() && !North.bCollisionEnabled && !North.CollisionMesh->IsQueryCollisionEnabled());
	TestTrue(TEXT("Short map visits retain reusable geometry"),Terrain.IsChunkBuilt(NorthEdge));
	Terrain.SetSuppressed(false);
	Terrain.DrainRetiredChunks();
	TestTrue(TEXT("Resumption cancels pending retirement"),Terrain.IsChunkBuilt(NorthEdge));
	Terrain.SetSuppressed(true);
	for (int32 I=0; I<4; ++I) { Terrain.DrainRetiredChunks(); }
	TestEqual(TEXT("Suppressed chunks drain over bounded passes"), Terrain.GetBuiltChunkCount(),0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPqsFocusProviderTest,
	"CosmFoundry.Planetary.PqsFocusProvider",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPqsFocusProviderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	auto* Planet = World->SpawnActor<ACosmPlanetActor>();
	if (!TestNotNull(TEXT("Planet actor"), Planet)) { return false; }
	Planet->FarShell = nullptr;
	auto* Definition = NewObject<UPlanetDefinition>(Planet);
	Definition->RadiusMeters = 2000000.0;
	Definition->RotationPeriodSec = 86400.0;
	Definition->AxialTiltDeg = 17.0;
	Definition->bHasOcean = false;
	Planet->InitWithDefinition(Definition);
	const FVector PlanetUniM(1.0e8, -2.0e8, 3.0e7);
	Planet->SetUniversePosMeters(PlanetUniM);
	Planet->SetUniverseRotation(FQuat(FVector::UpVector, 0.73));
	const FQuat PlanetRot = Planet->GetActorQuat();

	auto* Focus = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Focus actor"), Focus)) { return false; }
	USceneComponent* Root = NewObject<USceneComponent>(Focus, TEXT("Root"));
	Focus->SetRootComponent(Root);
	Root->RegisterComponent();

	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UCosmTimeSubsystem* Clock = World->GetSubsystem<UCosmTimeSubsystem>();
	if (!TestNotNull(TEXT("Origin subsystem"), Origin) || !TestNotNull(TEXT("Time subsystem"), Clock))
	{
		return false;
	}
	Origin->SetFocusActor(Focus);
	Origin->InitializeOriginAt(PlanetUniM);
	Clock->SetUniverseTime(123.5);
	UCosmTerrainLODComponent& Terrain = *Planet->Terrain;
	// InitWithDefinition had no focus yet, so visual state suppressed the PQS.
	Terrain.SetSuppressed(false);

	// The actor sits on the opposite side of the planet; the provider gives the
	// current-epoch focus near the north pole. The quadtree must use the provider.
	Focus->SetActorLocation(Origin->ToWorldCm(PlanetUniM + FVector(-500000.0, 0.0, 0.0)));
	const FVector ProviderRelM(120000.0, -340000.0, 510000.0);
	const FVector ProviderUniM = PlanetUniM + PlanetRot.RotateVector(ProviderRelM);
	double SeenEpoch = -1.0;
	Origin->SetFocusUniverseProvider(
		[ProviderUniM, &SeenEpoch](const AActor*, double EpochSec, FVector& OutUniM)
		{
			SeenEpoch = EpochSec;
			OutUniM = ProviderUniM;
			return true;
		});
	Terrain.TickComponent(0.016f, LEVELTICK_All, nullptr);
	const FVector ExpectedBodyFixedM = PlanetRot.UnrotateVector(ProviderUniM - PlanetUniM);
	TestEqual(TEXT("Quadtree resolves the current universe epoch"), SeenEpoch, 123.5);
	TestTrue(FString::Printf(TEXT("Quadtree focus uses the provider (err %.6f m)"),
		FVector::Dist(Terrain.GetFocusBodyFixedM(), ExpectedBodyFixedM)),
		FVector::Dist(Terrain.GetFocusBodyFixedM(), ExpectedBodyFixedM) < 1.0e-6);

	// Without a provider the actor transform remains the compatibility fallback.
	Origin->SetFocusUniverseProvider(nullptr);
	const FVector ActorRelM(-70000.0, 80000.0, -210000.0);
	Focus->SetActorLocation(Origin->ToWorldCm(PlanetUniM + PlanetRot.RotateVector(ActorRelM)));
	Terrain.TickComponent(0.016f, LEVELTICK_All, nullptr);
	TestTrue(FString::Printf(TEXT("Quadtree focus falls back to the actor (err %.6f m)"),
		FVector::Dist(Terrain.GetFocusBodyFixedM(), ActorRelM)),
		FVector::Dist(Terrain.GetFocusBodyFixedM(), ActorRelM) < 1.0e-6);
	return true;
}

#endif
