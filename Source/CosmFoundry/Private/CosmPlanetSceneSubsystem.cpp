#include "CosmPlanetSceneSubsystem.h"
#include "CosmBodyFrame.h"
#include "CosmFlightSurface.h"
#include "CosmVesselActor.h"
#include "EngineUtils.h"

#include "CosmBuildManager.h"
#include "CosmColonySubsystem.h"
#include "CosmContentCatalog.h"
#include "CosmConstructionSite.h"
#include "CosmHexGrid.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmTerrainLODComponent.h"
#include "CosmBodyRotation.h"
#include "Engine/World.h"
#include "TimerManager.h"

void UCosmPlanetSceneSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UCosmOrbitSubsystem* Orbit = Collection.InitializeDependency<UCosmOrbitSubsystem>();
	// SyncPlanetPositions already pushes body spin at the end of its pass; binding
	// PushBodySpinToVessels here as well iterated every vessel twice per frame.
	Orbit->OnEphemerisUpdated().AddUObject(this, &UCosmPlanetSceneSubsystem::SyncPlanetPositions);
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(SpinTimer, this,
			&UCosmPlanetSceneSubsystem::PushBodySpinToVessels, 0.5f, true);
	}
}

void UCosmPlanetSceneSubsystem::Deinitialize()
{
	if (UCosmOrbitSubsystem* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>())
	{
		GetWorld()->GetTimerManager().ClearTimer(SpinTimer);
		Orbit->OnEphemerisUpdated().RemoveAll(this);
	}
	Planets.Reset();
	Super::Deinitialize();
}

void UCosmPlanetSceneSubsystem::BindPlanet(FCosmBodyHandle Body, ACosmPlanetActor& Planet)
{
	Planets.Add(Body.Handle, &Planet);
	LastProjectedColonyRevision = MAX_uint64;
	if (UCosmColonySubsystem* Colony = GetWorld()->GetSubsystem<UCosmColonySubsystem>())
	{
		Colony->RegisterPlanet(Body, Planet);
	}
}

ACosmPlanetActor* UCosmPlanetSceneSubsystem::FindPlanet(const UWorld* World, FCosmBodyHandle Body)
{
	const UCosmPlanetSceneSubsystem* Scene = World ? World->GetSubsystem<UCosmPlanetSceneSubsystem>() : nullptr;
	const TWeakObjectPtr<ACosmPlanetActor>* Planet = Scene ? Scene->Planets.Find(Body.Handle) : nullptr;
	return Planet ? Planet->Get() : nullptr;
}

bool UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(
	const UWorld& World, const FVector& PointWorldCm, FCosmSurfaceSample& OutSample)
{
	const UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
	const UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
	const FVector PointUniM = Origin->ToUniverseM(PointWorldCm);
	const FCosmBodyHandle Body = Orbit->FindSOIBody(PointUniM);
	const ACosmPlanetActor* Planet = FindPlanet(&World, Body);
	FCosmBodyInfo Info;
	return Planet && Orbit->GetBodyInfo(Body, Info)
		&& Planet->SampleSurface(Body, Info.UniverseTimeSec, PointUniM - Info.UniPosM, OutSample);
}

void UCosmPlanetSceneSubsystem::PushBodySpinToVessels()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	// Only promoted actors are visited; swarm records stay data-only. The spin
	// is pushed even when rotation is off (as zero) so toggling the CVar back
	// cannot leave a landed vessel riding a stale angular velocity.
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (AVessel* Vessel = *It)
		{
			FCosmBodyHandle Body = Vessel->GetVelocityReferenceBody();
			// A freshly assembled craft can be created before its SOI reference is
			// resolved, and then it never learns that its body spins: it will not
			// co-rotate, will not sleep on a body-fixed anchor and reports every
			// contact as an impact. Fall back to a direct SOI lookup.
			if (const UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>())
			{
				if (!FindPlanet(World, Body))
				{
					Body = Orbit->FindSOIBodyAtTime(Vessel->GetUniversePosMeters(), Vessel->GetStateUniverseTimeSec());
				}
			}
			const FVector Spin = GetEffectiveAngularVelocity(World, Body);

			Vessel->SetBodyAngularVelocityRadPerSec(Spin);
			Vessel->FootSampler = [](UWorld* InWorld, FCosmBodyHandle Handle, double EpochSec,
				const FVector& TipM, FCosmSurfaceSample& Floor, FVector& Normal)
			{
				const auto* PlanetActor = UCosmPlanetSceneSubsystem::FindPlanet(InWorld, Handle);
				return PlanetActor && CosmFlightSurface::SampleFloor(*PlanetActor, Handle, EpochSec, TipM, Floor, &Normal);
			};
			Vessel->CollisionReady = [](UWorld* InWorld, FCosmBodyHandle Handle,
				const FVector& RelPosM, double RadiusM)
			{
				const auto* PlanetActor = UCosmPlanetSceneSubsystem::FindPlanet(InWorld, Handle);
				const auto* Terrain = PlanetActor ? PlanetActor->GetTerrainLOD() : nullptr;
				if (!PlanetActor || !Terrain) { return false; }
				// Chunk centers are cached in body-fixed axes; RelPosM is inertial.
				const FVector BodyFixedFocusM = PlanetActor->GetActorQuat().UnrotateVector(RelPosM);
				return Terrain->HasReadyCollisionNear(BodyFixedFocusM, RadiusM);
			};
		}
	}
}

FVector UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(const UWorld* World, FCosmBodyHandle Body)
{
	if (!World || !ACosmPlanetActor::IsRotationEnabled())
	{
		return FVector::ZeroVector;
	}
	const ACosmPlanetActor* Planet = FindPlanet(World, Body);
	const UPlanetDefinition* Definition = Planet ? Planet->GetPlanetDefinition() : nullptr;
	if (!Definition)
	{
		return FVector::ZeroVector;
	}
	return FCosmBodyFrame::AngularVelocityRadPerSec(
		Definition->RotationPeriodSec, Definition->AxialTiltDeg);
}

FQuat UCosmPlanetSceneSubsystem::GetEffectiveRotation(const UPlanetDefinition& Definition, double UniverseTimeSec)
{
	return ACosmPlanetActor::RotationAt(Definition, UniverseTimeSec);
}

void UCosmPlanetSceneSubsystem::SyncPlanetPositions()
{
	SyncPlanetPositionsInternal(true);
}

void UCosmPlanetSceneSubsystem::SyncPlanetPositionsInternal(bool bPushBodySpin)
{
	UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit)
	{
		return;
	}
	for (const auto& Entry : Planets)
	{
		FVector Position;
		if (ACosmPlanetActor* Planet = Entry.Value.Get())
		{
			bool bPoseChanged = false;
			if (Orbit->GetBodyPosition(FCosmBodyHandle{Entry.Key}, Position))
			{
				bPoseChanged |= !Planet->GetUniversePosMeters().Equals(Position, 1.0e-3);
				Planet->SetUniversePosMeters(Position, /*bSyncCollision=*/false);
			}
			FCosmBodyInfo Info;
			if (const UPlanetDefinition* Def = Planet->GetPlanetDefinition())
			{
				FQuat AppliedRotation = FQuat::Identity;
				if (Planet->IsVisualRotationFrozen())
				{
					AppliedRotation = Planet->GetFrozenVisualRotation();
				}
				else if (Orbit->GetBodyInfo(FCosmBodyHandle{Entry.Key}, Info))
				{
					AppliedRotation = GetEffectiveRotation(*Def, Info.UniverseTimeSec);
				}
				bPoseChanged |= !Planet->GetActorQuat().Equals(AppliedRotation.GetNormalized(), 1.0e-12);
				Planet->SetUniverseRotation(AppliedRotation, /*bSyncCollision=*/false);
			}
			// Position and rotation used to each run their own collision sync,
			// walking every cached chunk twice per frame. One pass after both
			// transforms are applied is enough (and only for enabled twins).
			if (bPoseChanged)
			{
				if (UCosmTerrainLODComponent* Terrain = Planet->GetTerrainLOD())
				{
					Terrain->SyncCollisionTransforms();
				}
			}
		}
	}

	// The scene sync runs in every world that advances an ephemeris, which is the
	// one place guaranteed to be reached in a test world too. Pushing here is what
	// makes a vessel learn that its body spins; the world-scoped timer is only a
	// fallback for worlds that never sync.
	if (bPushBodySpin)
	{
		PushBodySpinToVessels();
	}

	UCosmColonySubsystem* Colony = World ? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;	if (Colony && Colony->GetStateRevision() != LastProjectedColonyRevision)
	{
		ProjectDelegatedBuildings();
	}

	const UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	const UCosmBuildManager* Build = World->GetSubsystem<UCosmBuildManager>();
	if (!Origin || !Build)
	{
		return;
	}
	for (ACosmConstructionSite* Site : Build->GetPlacedBuildings())
	{
		FVector BodyCentre;
		if (IsValid(Site) && Orbit->GetBodyPosition(Site->GetAnchorBody(), BodyCentre))
		{
			const ACosmPlanetActor* Planet = FindPlanet(World, Site->GetAnchorBody());
			const FQuat Frame = Planet ? Planet->GetActorQuat() : FQuat::Identity;
			Site->SetActorLocation(Origin->ToWorldCm(BodyCentre + Frame.RotateVector(Site->GetAnchorPositionM())));
		}
	}
}

void UCosmPlanetSceneSubsystem::ProjectDelegatedBuildings()
{
	UWorld* World = GetWorld();
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	UCosmBuildManager* Build = World->GetSubsystem<UCosmBuildManager>();
	const UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	const UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Colony || !Build || !Orbit || !Origin)
	{
		return;
	}

	TSet<FGuid> ExistingIds;
	ExistingIds.Reserve(Build->GetPlacedBuildings().Num());
	for (const ACosmConstructionSite* Site : Build->GetPlacedBuildings())
	{
		if (IsValid(Site))
		{
			ExistingIds.Add(Site->GetPersistentId());
		}
	}

	const UCosmContentCatalog* Content = UCosmContentCatalog::Get(*World);
	TArray<int32> BodyHandles;
	Planets.GetKeys(BodyHandles);
	BodyHandles.Sort();
	for (int32 Handle : BodyHandles)
	{
		const FCosmBodyHandle BodyHandle{Handle};
		ACosmPlanetActor* Planet = Planets.FindChecked(Handle).Get();
		FCosmBodyInfo Info;
		const FCosmBodyColonyState* Body = Planet ? Colony->FindBodyState(Colony->GetBodyName(Planet)) : nullptr;
		if (!Body || !Orbit->GetBodyInfo(BodyHandle, Info) || Info.SurfaceRadiusM <= 0.0)
		{
			continue;
		}
		const UCosmHexGrid* Grid = Colony->GetGrid(Planet);
		if (!Grid)
		{
			continue;
		}

		TArray<FCosmTileId> Tiles;
		for (const TPair<FCosmTileId, FCosmTileState>& Tile : Body->Tiles)
		{
			if (!Tile.Value.DelegatedBuildingDefinitions.IsEmpty() && Tile.Key.IsValid()
				&& Tile.Key.Frequency == Grid->GetFrequency() && Tile.Key.CellIndex < Grid->GetCellCount())
			{
				Tiles.Add(Tile.Key);
			}
		}
		Tiles.Sort([](const FCosmTileId& A, const FCosmTileId& B) { return A.CellIndex < B.CellIndex; });

		for (const FCosmTileId& TileId : Tiles)
		{
			const FCosmTileState& Tile = Body->Tiles.FindChecked(TileId);
			const FVector CenterDir = Grid->GetCenterDir(TileId.CellIndex);
			const FMatrix TangentFrame = FRotationMatrix::MakeFromZ(CenterDir);
			for (int32 Ordinal = 0; Ordinal < Tile.Buildings.Num(); ++Ordinal)
			{
				const FGuid& BuildingId = Tile.Buildings[Ordinal];
				const FName DefinitionId = Tile.DelegatedBuildingDefinitions.FindRef(BuildingId);
				if (DefinitionId.IsNone() || ExistingIds.Contains(BuildingId))
				{
					continue;
				}

				FCosmTileAttributes Attributes;
				if (!Colony->GetTileAttributes(Planet, TileId.CellIndex, Attributes))
				{
					break;
				}
				UBuildingDefinition* Def = Content ? Content->ResolveBuilding(DefinitionId) : nullptr;
				if (!Def)
				{
					Def = const_cast<UBuildingDefinition*>(Colony->GetBuildingDefinition(DefinitionId));
				}
				if (!Def)
				{
					Def = UCosmBuildManager::CreateStockBuilding(Build, DefinitionId);
				}
				if (!Def)
				{
					continue;
				}

				// The golden-angle spiral keeps earlier positions stable as the district grows.
				constexpr double SpacingM = 28.0;
				constexpr double GoldenAngleRad = 2.399963229728653;
				const double AngleRad = Ordinal * GoldenAngleRad;
				const double OffsetM = SpacingM * FMath::Sqrt(static_cast<double>(Ordinal));
				const FVector TangentOffsetM = OffsetM * (
					TangentFrame.GetUnitAxis(EAxis::X) * FMath::Cos(AngleRad)
					+ TangentFrame.GetUnitAxis(EAxis::Y) * FMath::Sin(AngleRad));
				const FVector CandidateDir = (CenterDir * Info.SurfaceRadiusM + TangentOffsetM).GetSafeNormal();
				FCosmSurfaceSample Sample;
				if (Planet->SampleSurface(BodyHandle, Info.UniverseTimeSec, Planet->GetActorQuat().RotateVector(CandidateDir) * Info.SurfaceRadiusM, Sample))
				{
					// Sampling reports the terrain height and preserves the query position.
					Sample.BodyRelativeM = CandidateDir * (Sample.DatumRadiusM + Sample.GetSurfaceHeightM());
				}
				else
				{
					Sample.BodyRelativeM = CenterDir * Info.SurfaceRadiusM;
				}

				ACosmConstructionSite* Site = World->SpawnActor<ACosmConstructionSite>();
				if (!Site)
				{
					continue;
				}
				Site->InitFromDefinition(Def, false);
				Site->RestoreProgress(BuildingId, Def->BuildTimeSec);
				Site->SetTile(TileId, Attributes);
				Site->SetSurfaceAnchor(BodyHandle, Sample.BodyRelativeM);
				Site->SetActorLocationAndRotation(Origin->ToWorldCm(Info.UniPosM + Planet->GetActorQuat().RotateVector(Sample.BodyRelativeM)),
					FRotationMatrix::MakeFromZ(Planet->GetActorQuat().RotateVector(Sample.GetRadialUp())).Rotator());
				Site->Tags.Add(TEXT("CosmColonyBuilding"));
				Build->RegisterBuilding(Site);
				ExistingIds.Add(BuildingId);
			}
		}
	}
	LastProjectedColonyRevision = Colony->GetStateRevision();
}
