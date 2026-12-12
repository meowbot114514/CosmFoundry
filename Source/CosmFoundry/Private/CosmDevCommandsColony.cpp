#include "CosmDevCommands.h"

#include "Cosm3DMapPawn.h"
#include "CosmBuildManager.h"
#include "CosmColonyState.h"
#include "CosmColonySubsystem.h"
#include "CosmColonyViewPawn.h"
#include "CosmConstructionSite.h"
#include "CosmContentCatalog.h"
#include "CosmHexGrid.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmPlanetTypes.h"
#include "CosmSignal.h"
#include "CosmSignalLinkActor.h"
#include "CosmSignalSubsystem.h"
#include "CosmVabSubsystem.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "CosmPlayerController.h"
#include "CosmPlayerDebugMessage.h"

namespace
{
	void SeedColonyStarterCrew(UCosmColonySubsystem& Colony, const ACosmPlanetActor& Planet, FName ColonyId)
	{
		const FCosmColony* Settlement = Colony.FindColony(&Planet, ColonyId);
		if (!Settlement || Settlement->Population.ResidentPop != 0)
		{
			return;
		}
		const FName BodyName = Colony.GetBodyName(&Planet);
		const int32 StarterCrew = FMath::Min(8, Colony.GetColonyHousingCapacity(BodyName, ColonyId));
		if (StarterCrew > 0)
		{
			FString Error;
			if (!Colony.SetColonyPopulation(BodyName, ColonyId, StarterCrew, StarterCrew, Error))
			{
				CosmShowMessage(Error, FColor::Orange);
			}
		}
	}
}

void UCosmDevCommands::CosmColonyDemo(int32 Radius)
{
	if (!GetController().AllowSandboxTools()) { return; }
	const ACosmPlayerController& Controller = GetController();
	UWorld* World = GetWorld();
	UCosmColonySubsystem* Colony = World ? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	if (!Colony || Controller.IsMapMode() || Controller.IsSurfaceWorld())
	{
		return;
	}

	FVector CamLoc;
	FRotator CamRot;
	Controller.GetPlayerViewPoint(CamLoc, CamRot);
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("CosmColonyDemo"), true);
	if (!World->LineTraceSingleByChannel(
		Hit, CamLoc, CamLoc + CamRot.Vector() * 1.0e7, ECC_Visibility, Params)
		|| !Hit.bBlockingHit)
	{
		CosmShowMessage(TEXT("No surface under cursor"), FColor::Orange);
		return;
	}

	FCosmSurfaceSample Surface;
	ACosmPlanetActor* Planet = nullptr;
	FCosmTileAttributes Attributes;
	if (!UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(*World, Hit.ImpactPoint, Surface)
		|| !(Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Surface.Body))
		|| !Colony->GetTileAttributesAtDir(Planet, Surface.BodyRelativeM, Attributes))
	{
		CosmShowMessage(TEXT("No colony district at this point"), FColor::Orange);
		return;
	}

	const FName BodyName = Colony->GetBodyName(Planet);
	FCosmBodyColonyState* Body = Colony->FindBodyState(BodyName);
	FName ColonyId;
	FString Error;
	if (!Body || Body->Colonies.IsEmpty())
	{
		if (!Colony->FoundColony(
			Planet, Attributes.Id.CellIndex, FGuid::NewGuid(), ColonyId, Error))
		{
			CosmShowMessage(Error, FColor::Orange);
			return;
		}
	}
	else
	{
		ColonyId = Body->Colonies[0].ColonyId;
	}

	UCosmHexGrid* Grid = Colony->GetGrid(Planet);
	const int32 EffectiveRadius = FMath::Clamp(Radius, 0, 4);
	TArray<TPair<int32, int32>> Queue;
	TSet<int32> Visited;
	Queue.Add(TPair<int32, int32>(Attributes.Id.CellIndex, 0));
	Visited.Add(Attributes.Id.CellIndex);
	int32 Claimed = 0;
	for (int32 Head = 0; Grid && Head < Queue.Num(); ++Head)
	{
		const int32 CellIndex = Queue[Head].Key;
		const int32 Depth = Queue[Head].Value;
		if (Depth > 0 && Colony->ClaimTile(Planet, CellIndex, ColonyId, Error))
		{
			++Claimed;
		}
		if (Depth >= EffectiveRadius)
		{
			continue;
		}
		for (int32 Slot = 0; Slot < Grid->GetNeighborCount(CellIndex); ++Slot)
		{
			const int32 Neighbor = Grid->GetNeighbor(CellIndex, Slot);
			if (Neighbor != INDEX_NONE && !Visited.Contains(Neighbor))
			{
				Visited.Add(Neighbor);
				Queue.Add(TPair<int32, int32>(Neighbor, Depth + 1));
			}
		}
	}

	CosmShowMessage(FString::Printf(
		TEXT("Colony %s: %d new district(s) around H%d"),
		*ColonyId.ToString(), Claimed, Attributes.Id.CellIndex),
		FColor::Green);

	// QA seed so the P2 HUD/panel can be exercised without a content pack.
	if (FCosmTileState* Tile = Colony->GetTileState(Planet, Attributes.Id.CellIndex))
	{
		if (Tile->Inventory.IsEmpty())
		{
			Tile->Inventory.Add(TEXT("Water"), 100.0);
			Tile->Inventory.Add(TEXT("Metal"), 200.0);
			Tile->Inventory.Add(TEXT("Concrete"), 200.0);
		}
	}
	SeedColonyStarterCrew(*Colony, *Planet, ColonyId);
}

void UCosmDevCommands::CosmColonyShowcase()
{
	if (!GetController().AllowSandboxTools()) { return; }
	const ACosmPlayerController& Controller = GetController();
	UWorld* World = GetWorld();
	UCosmColonySubsystem* Colony = World ? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	UCosmBuildManager* Build = World ? World->GetSubsystem<UCosmBuildManager>() : nullptr;
	const UCosmContentCatalog* Content = UCosmContentCatalog::Get(Controller);
	if (!Colony || !Build || !Content)
	{
		return;
	}

	FVector CamLoc;
	FRotator CamRot;
	Controller.GetPlayerViewPoint(CamLoc, CamRot);

	FCosmSurfaceSample Surface;
	ACosmPlanetActor* Planet = nullptr;
	int32 AimCell = INDEX_NONE;
	FCosmBodyHandle PreferredBody;
	FVector PreferredDir(0.0, 0.0, 1.0);
	bool bHavePreferred = false;

	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmVabSubsystem* Vab = World->GetSubsystem<UCosmVabSubsystem>();
	if (!Controller.IsVabMode() && !Controller.IsMapMode() && Origin && Orbit && Controller.GetPawn())
	{
		// Put the showcase under the controlled vessel / EVA character so the
		// buildings are around the rocket or astronaut when they spawn.
		const FVector PawnUniM = Origin->ToUniverseM(Controller.GetPawn()->GetActorLocation());
		const FCosmBodyHandle Body = Orbit->FindSOIBody(PawnUniM);
		if (Body.IsValid())
		{
			if (ACosmPlanetActor* Candidate =
				UCosmPlanetSceneSubsystem::FindPlanet(World, Body))
			{
				FCosmBodyInfo Info;
				if (Orbit->GetBodyInfo(Body, Info))
				{
					Planet = Candidate;
					PreferredBody = Body;
					PreferredDir = (PawnUniM - Info.UniPosM).GetSafeNormal();
					bHavePreferred = true;
				}
			}
		}
	}
	if (!bHavePreferred && Vab && Origin && Orbit
		&& Vab->GetHomeBodyHandle().IsValid())
	{
		FVector SiteDir;
		if (Vab->GetSelectedSiteLocalDir(SiteDir))
		{
			if (ACosmPlanetActor* Candidate = UCosmPlanetSceneSubsystem::FindPlanet(
				World, Vab->GetHomeBodyHandle()))
			{
				FCosmBodyInfo Info;
				if (Orbit->GetBodyInfo(Vab->GetHomeBodyHandle(), Info))
				{
					Planet = Candidate;
					PreferredBody = Vab->GetHomeBodyHandle();
					PreferredDir = SiteDir.GetSafeNormal();
					bHavePreferred = true;
				}
			}
		}
	}
	if (bHavePreferred)
	{
		Surface.Body = PreferredBody;
		Surface.BodyRelativeM =
			PreferredDir * FMath::Max(Planet->GetRadiusMeters(), 1.0);
	}

	if (!Planet)
	{
		FHitResult Hit;
		FCollisionQueryParams Params(TEXT("CosmColonyShowcase"), true);
		if (World->LineTraceSingleByChannel(
			Hit, CamLoc, CamLoc + CamRot.Vector() * 1.0e7,
			ECC_Visibility, Params)
			&& Hit.bBlockingHit
			&& UCosmPlanetSceneSubsystem::SampleSurfaceAtWorldPoint(
				*World, Hit.ImpactPoint, Surface))
		{
			Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Surface.Body);
			PreferredBody = Surface.Body;
			PreferredDir = Surface.BodyRelativeM.GetSafeNormal();
			bHavePreferred = Planet != nullptr;
		}
	}

	if (!Planet)
	{
		// Showcase also works from orbit/looking at space: use the body under
		// the camera and a district on its camera-facing side.
		if (Origin && Orbit)
		{
			const FVector CameraUniM = Origin->ToUniverseM(CamLoc);
			const FCosmBodyHandle Body = Orbit->FindSOIBody(CameraUniM);
			Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Body);
			if (Planet)
			{
				Surface.Body = Body;
				FCosmBodyInfo Info;
				if (Orbit->GetBodyInfo(Body, Info))
				{
					Surface.BodyRelativeM =
						(CameraUniM - Info.UniPosM).GetSafeNormal()
							* FMath::Max(Info.SurfaceRadiusM, 1.0);
				}
				PreferredBody = Body;
				PreferredDir = Surface.BodyRelativeM.GetSafeNormal();
				bHavePreferred = true;
			}
		}
	}
	if (!Planet)
	{
		CosmShowMessage(TEXT("Showcase needs a planet under the camera"), FColor::Orange);
		return;
	}
	UCosmHexGrid* Grid = Colony->GetGrid(Planet);
	if (!Grid)
	{
		CosmShowMessage(TEXT("No colony grid on this body"), FColor::Orange);
		return;
	}
	if (!Surface.Body.IsValid() && Surface.BodyRelativeM.IsNearlyZero())
	{
		Surface.Body = FCosmBodyHandle();
		Surface.BodyRelativeM = FVector(0.0, 0.0, 1.0);
	}
	AimCell = Colony->FindTileAtDir(Planet, Surface.BodyRelativeM);
	auto ReadAttrs = [&](int32 Cell, FCosmTileAttributes& Out)
	{
		return Colony->GetTileAttributes(Planet, Cell, Out);
	};
	auto IsBuildable = [&](int32 Cell)
	{
		FCosmTileAttributes Attrs;
		return ReadAttrs(Cell, Attrs)
			&& Attrs.Terrain != ECosmTileTerrain::Ocean
			&& Attrs.BuildableFraction > 0.08
			&& Attrs.MeanSlopeDeg < 28.0;
	};

	// Find a nearby flat land district, even when the cursor is over water.
	int32 BaseCell = INDEX_NONE;
	if (AimCell != INDEX_NONE && IsBuildable(AimCell))
	{
		BaseCell = AimCell;
	}
	else if (AimCell != INDEX_NONE)
	{
		TArray<TPair<int32, int32>> Queue;
		TSet<int32> Visited;
		Queue.Add(TPair<int32, int32>(AimCell, 0));
		Visited.Add(AimCell);
		for (int32 Head = 0; Head < Queue.Num() && BaseCell == INDEX_NONE; ++Head)
		{
			const int32 Cell = Queue[Head].Key;
			const int32 Depth = Queue[Head].Value;
			if (IsBuildable(Cell))
			{
				BaseCell = Cell;
				break;
			}
			if (Depth >= 4)
			{
				continue;
			}
			for (int32 Slot = 0; Slot < Grid->GetNeighborCount(Cell); ++Slot)
			{
				const int32 Neighbor = Grid->GetNeighbor(Cell, Slot);
				if (Neighbor != INDEX_NONE && !Visited.Contains(Neighbor))
				{
					Visited.Add(Neighbor);
					Queue.Add(TPair<int32, int32>(Neighbor, Depth + 1));
				}
			}
		}
	}
	if (BaseCell == INDEX_NONE)
	{
		CosmShowMessage(TEXT("No flat land district near the cursor"), FColor::Orange);
		return;
	}

	// Collect a contiguous buildable cluster. BFS never crosses water/slope.
	TArray<int32> Cells;
	TArray<int32> Queue;
	TSet<int32> Visited;
	Queue.Add(BaseCell);
	Visited.Add(BaseCell);
	for (int32 Head = 0; Head < Queue.Num() && Cells.Num() < 1; ++Head)
	{
		const int32 Cell = Queue[Head];
		if (!IsBuildable(Cell))
		{
			continue;
		}
		Cells.Add(Cell);
		if (Cells.Num() >= 1)
		{
			break;
		}
		for (int32 Slot = 0; Slot < Grid->GetNeighborCount(Cell); ++Slot)
		{
			const int32 Neighbor = Grid->GetNeighbor(Cell, Slot);
			if (Neighbor != INDEX_NONE && !Visited.Contains(Neighbor)
				&& IsBuildable(Neighbor))
			{
				Visited.Add(Neighbor);
				Queue.Add(Neighbor);
			}
		}
	}
	if (Cells.IsEmpty())
	{
		CosmShowMessage(TEXT("Not enough flat land for the showcase"), FColor::Orange);
		return;
	}

	FName ColonyId;
	int32 BuildingCount = 0;
	const double RadiusM = FMath::Max(Planet->GetRadiusMeters(), 1.0);
	const UPlanetDefinition* PlanetDefinition = Planet->GetPlanetDefinition();

	const FVector BlockOriginDir =
		(BaseCell == AimCell && !Surface.BodyRelativeM.IsNearlyZero())
			? Surface.BodyRelativeM.GetSafeNormal()
			: Grid->GetCenterDir(BaseCell).GetSafeNormal();

	auto SpawnBuilding = [&](
		FName DefinitionId, int32 CellIndex, int32 SlotIndex, int32 SlotCount) -> bool
	{
		UBuildingDefinition* Definition = Content->ResolveBuilding(DefinitionId);
		if (!Definition)
		{
			return false;
		}
		FCosmTileAttributes Attributes;
		if (!ReadAttrs(CellIndex, Attributes))
		{
			return false;
		}

		const FVector CentreDir = BlockOriginDir.GetSafeNormal();
		FVector Dir = CentreDir;
		if (SlotCount > 1)
		{
			// Single mixed-use block: pack the buildings into a compact 3x3
			// compound within the district, directly around the rocket/EVA.
			const FVector Ref = FMath::Abs(CentreDir.Z) > 0.9
				? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
			const FVector East = FVector::CrossProduct(CentreDir, Ref).GetSafeNormal();
			const FVector North = FVector::CrossProduct(CentreDir, East).GetSafeNormal();
			constexpr double SpacingM = 70.0;
			const double OffsetEastM = (SlotIndex % 3 - 1) * SpacingM;
			const double OffsetNorthM = (SlotIndex / 3 - 1) * SpacingM;
			Dir = (CentreDir
				+ (East * OffsetEastM + North * OffsetNorthM)
					/ RadiusM).GetSafeNormal();
		}

		double HeightM = Planet->GetHeightAtDirMeters(Dir);
		if (PlanetDefinition && PlanetDefinition->bHasOcean)
		{
			HeightM = FMath::Max(HeightM, PlanetDefinition->SeaLevelMeters);
		}
		const double CentreM = RadiusM + HeightM
			+ FMath::Max(Definition->FootprintM.Z * 0.5, 1.0);
		const FVector BodyRelative = Dir * CentreM;
		const FVector WorldUp =
			Planet->GetActorTransform().TransformVectorNoScale(Dir).GetSafeNormal();
		const FVector WorldPos =
			Planet->GetActorTransform().TransformPosition(BodyRelative * 100.0);

		ACosmConstructionSite* Site = World->SpawnActor<ACosmConstructionSite>();
		if (!Site)
		{
			return false;
		}
		Site->InitFromDefinition(Definition, false);
		Site->SetTile(Attributes.Id, Attributes);
		Site->SetSurfaceAnchor(Surface.Body, BodyRelative);
		Site->SetActorLocationAndRotation(
			WorldPos, FRotationMatrix::MakeFromZ(WorldUp).Rotator());
		Site->SetActorHiddenInGame(false);
		Site->SetActorEnableCollision(true);

		FName AssignedColony;
		FString Error;
		if (!Colony->PlaceBuilding(
			Planet, CellIndex, Site->GetPersistentId(), *Definition,
			AssignedColony, Error))
		{
			UE_LOG(LogTemp, Warning, TEXT("Showcase placement failed for %s: %s"),
				*DefinitionId.ToString(), *Error);
			Site->Destroy();
			return false;
		}
		ColonyId = AssignedColony;
		Build->RegisterBuilding(Site);
		++BuildingCount;
		return true;
	};

	// One mixed-use district containing every requested building.
	const TArray<TArray<FName>> DistrictTypes = {
		{ TEXT("CommandCenter"), TEXT("RadarStation"), TEXT("Mine"),
		  TEXT("TransportLauncher"), TEXT("ProductionZone"), TEXT("Hangar"),
		  TEXT("ResearchLab"), TEXT("LaunchPad") }
	};
	for (int32 Index = 0; Index < Cells.Num() && Index < DistrictTypes.Num(); ++Index)
	{
		const int32 CellIndex = Cells[Index];
		const TArray<FName>& BuildingIds = DistrictTypes[Index];
		for (int32 Slot = 0; Slot < BuildingIds.Num(); ++Slot)
		{
			SpawnBuilding(BuildingIds[Slot], CellIndex, Slot, BuildingIds.Num());
		}
		if (BuildingCount == 0)
		{
			CosmShowMessage(TEXT("Could not place the Command Center"), FColor::Orange);
			return;
		}
	}

	// Seed stock so production, storage and transport are immediately visible.
	for (int32 CellIndex : Cells)
	{
		if (FCosmTileState* Tile = Colony->GetTileState(Planet, CellIndex))
		{
			Tile->Inventory.FindOrAdd(TEXT("Power")) += 600.0;
			Tile->Inventory.FindOrAdd(TEXT("Water")) += 200.0;
			Tile->Inventory.FindOrAdd(TEXT("Metal")) += 300.0;
			Tile->Inventory.FindOrAdd(TEXT("Concrete")) += 200.0;
			Tile->Inventory.FindOrAdd(TEXT("Research")) += 50.0;
			Tile->Inventory.FindOrAdd(TEXT("Parts")) += 50.0;
		}
	}
	SeedColonyStarterCrew(*Colony, *Planet, ColonyId);

	const FString Message = FString::Printf(
		TEXT("Showcase: 1 mixed-use district, %d buildings  |  launch or EVA nearby to inspect"),
		BuildingCount);
	UE_LOG(LogTemp, Display, TEXT("CosmShowcase: %s"), *Message);
	CosmShowMessage(Message, FColor::Green);

	// Keep the current flight/surface view so the real building meshes are
	// visible during launch or EVA; Q opens the colony map on demand.
	if (ACosmColonyViewPawn* ColonyView = Controller.GetColonyViewPawn())
	{
		ColonyView->SetViewDirection(BlockOriginDir);
		ColonyView->SetViewDistance(180000.0);
		ColonyView->SetStatus(Message);
	}
}

void UCosmDevCommands::CosmSignalRadarDemo()
{
	if (!GetController().AllowSandboxTools()) { return; }
	const ACosmPlayerController& Controller = GetController();
	UWorld* World = GetWorld();
	UCosmSignalSubsystem* Signal = World
		? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	UCosmColonySubsystem* Colony = World
		? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	UCosmBuildManager* Build = World
		? World->GetSubsystem<UCosmBuildManager>() : nullptr;
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmVabSubsystem* Vab = World
		? World->GetSubsystem<UCosmVabSubsystem>() : nullptr;
	const UCosmContentCatalog* Content = UCosmContentCatalog::Get(Controller);
	if (!World || !Signal || !Colony || !Build || !Origin || !Orbit)
	{
		CosmShowMessage(TEXT("Signal radar demo needs the space world"), FColor::Orange);
		return;
	}

	FCosmBodyHandle Body;
	ACosmPlanetActor* Planet = nullptr;
	FCosmBodyInfo Info;
	if (Vab && Vab->GetHomeBodyHandle().IsValid())
	{
		Body = Vab->GetHomeBodyHandle();
		Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Body);
	}
	if (!Planet)
	{
		FVector CamLoc;
		FRotator CamRot;
		Controller.GetPlayerViewPoint(CamLoc, CamRot);
		const FVector CameraUniM = Origin->ToUniverseM(CamLoc);
		Body = Orbit->FindSOIBody(CameraUniM);
		Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Body);
	}
	if (!Planet || !Orbit->GetBodyInfo(Body, Info))
	{
		CosmShowMessage(TEXT("No planet for radar stations"), FColor::Orange);
		return;
	}

	const FVector RadiusDir = FVector(1.0, 0.0, 0.0);
	FVector BaseLocal = RadiusDir;
	if (Vab && Vab->GetSelectedSiteLocalDir(BaseLocal))
	{
		BaseLocal = BaseLocal.GetSafeNormal();
	}
	else if (const APawn* ControlledPawn = Controller.GetPawn())
	{
		const FVector PawnUniM = Origin->ToUniverseM(
			ControlledPawn->GetActorLocation());
		BaseLocal = Planet->GetActorQuat().UnrotateVector(
			(PawnUniM - Info.UniPosM).GetSafeNormal());
	}
	if (BaseLocal.IsNearlyZero())
	{
		BaseLocal = RadiusDir;
	}

	UCosmHexGrid* Grid = Colony->GetGrid(Planet);
	TSet<int32> UsedCells;
	auto IsBuildable = [&](int32 Cell)
	{
		FCosmTileAttributes Attributes;
		return Grid && Cell != INDEX_NONE && !UsedCells.Contains(Cell)
			&& Colony->GetTileAttributes(Planet, Cell, Attributes)
			&& Attributes.Terrain != ECosmTileTerrain::Ocean
			&& Attributes.BuildableFraction > 0.08
			&& Attributes.MeanSlopeDeg < 28.0;
	};
	auto FindCellNear = [&](const FVector& Dir) -> int32
	{
		if (!Grid)
		{
			return INDEX_NONE;
		}
		const int32 Start = Colony->FindTileAtDir(Planet, Dir);
		if (IsBuildable(Start))
		{
			return Start;
		}
		if (Start == INDEX_NONE)
		{
			return INDEX_NONE;
		}
		TArray<TPair<int32, int32>> Queue;
		TSet<int32> Visited;
		Queue.Add(TPair<int32, int32>(Start, 0));
		Visited.Add(Start);
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const int32 Cell = Queue[Head].Key;
			const int32 Depth = Queue[Head].Value;
			if (IsBuildable(Cell))
			{
				return Cell;
			}
			if (Depth >= 6)
			{
				continue;
			}
			for (int32 Slot = 0; Slot < Grid->GetNeighborCount(Cell); ++Slot)
			{
				const int32 Neighbor = Grid->GetNeighbor(Cell, Slot);
				if (Neighbor != INDEX_NONE && !Visited.Contains(Neighbor))
				{
					Visited.Add(Neighbor);
					Queue.Add(TPair<int32, int32>(Neighbor, Depth + 1));
				}
			}
		}
		// Last resort: nearest buildable district by direction dot product.
		int32 Best = INDEX_NONE;
		double BestDot = -2.0;
		for (int32 Cell = 0; Cell < Grid->GetCellCount(); ++Cell)
		{
			if (!IsBuildable(Cell))
			{
				continue;
			}
			const double Dot = FVector::DotProduct(Grid->GetCenterDir(Cell), Dir);
			if (Dot > BestDot)
			{
				BestDot = Dot;
				Best = Cell;
			}
		}
		return Best;
	};

	// Replace any previous demo radar sites and ground terminals.
	for (TActorIterator<ACosmConstructionSite> It(World); It; ++It)
	{
		if (It->ActorHasTag(TEXT("CosmSignalRadar")))
		{
			if (Colony && Planet && It->GetTileId().CellIndex != INDEX_NONE)
			{
				Colony->UnregisterBuilding(
					Planet, It->GetTileId().CellIndex,
					It->GetPersistentId());
			}
			It->Destroy();
		}
	}
	Signal->SetAutoGroundStations(false);
	Signal->ClearGroundStations();

	TArray<FCosmAntennaSpec> RadarAntennas;
	RadarAntennas.Add(CosmSignal::MakeAntenna(
		TEXT("S"), 2.2e9, 500.0, 40.0, 40.0, 2.0e6, 3.0, true, 5.0e7));
	RadarAntennas.Add(CosmSignal::MakeAntenna(
		TEXT("X"), 8.4e9, 300.0, 45.0, 45.0, 5.0e6, 3.0, true, 5.0e9));

	UBuildingDefinition* RadarDefinition = Content
		? Content->ResolveBuilding(TEXT("RadarStation")) : nullptr;
	const double PlanetRadiusM = FMath::Max(Planet->GetRadiusMeters(), 1.0);
	int32 Placed = 0;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI * Index / 3.0;
		const FVector Dir = FQuat(FVector::UpVector, Angle)
			.RotateVector(BaseLocal).GetSafeNormal();
		const int32 Cell = FindCellNear(Dir);
		FVector SiteDir = Dir;
		FCosmTileAttributes Attributes;
		if (IsBuildable(Cell) && Colony->GetTileAttributes(Planet, Cell, Attributes))
		{
			SiteDir = Grid->GetCenterDir(Cell).GetSafeNormal();
			UsedCells.Add(Cell);
		}
		double HeightM = Planet->GetHeightAtDirMeters(SiteDir);
		if (const UPlanetDefinition* Definition = Planet->GetPlanetDefinition())
		{
			if (Definition->bHasOcean)
			{
				HeightM = FMath::Max(HeightM, Definition->SeaLevelMeters);
			}
		}
		const double FootprintZ = RadarDefinition
			? FMath::Max(RadarDefinition->FootprintM.Z, 1.0) : 10.0;
		const FVector BodyRelative =
			SiteDir * (PlanetRadiusM + HeightM + FootprintZ * 0.5);
		const FVector WorldPos = Planet->GetActorTransform()
			.TransformPosition(BodyRelative * 100.0);
		const FVector WorldUp = Planet->GetActorTransform()
			.TransformVectorNoScale(SiteDir).GetSafeNormal();

		if (RadarDefinition)
		{
			ACosmConstructionSite* Site =
				World->SpawnActor<ACosmConstructionSite>();
			if (Site)
			{
				Site->InitFromDefinition(RadarDefinition, false);
				Site->SetSurfaceAnchor(Body, BodyRelative);
				if (Attributes.Id.CellIndex != INDEX_NONE)
				{
					Site->SetTile(Attributes.Id, Attributes);
				}
				Site->SetActorLocationAndRotation(
					WorldPos, FRotationMatrix::MakeFromZ(WorldUp).Rotator());
				Site->SetActorHiddenInGame(false);
				Site->SetActorEnableCollision(true);
				Site->Tags.Add(TEXT("CosmSignalRadar"));
				if (Cell != INDEX_NONE)
				{
					// Radar is not a founding building. Create a district first
					// (or reuse one already claimed at this cell), then register
					// the radar inside it so the colony view can select/zoom it.
					FName SiteColony;
					FString ColonyError;
					const FCosmTileState* ExistingTile =
						Colony->GetTileState(Planet, Cell);
					if (ExistingTile && !ExistingTile->ColonyId.IsNone())
					{
						SiteColony = ExistingTile->ColonyId;
					}
					else if (!Colony->FoundColony(
						Planet, Cell, Site->GetPersistentId(),
						SiteColony, ColonyError))
					{
						UE_LOG(LogTemp, Warning,
							TEXT("CosmSignal: radar colony failed on %s: %s"),
							*Info.Name.ToString(), *ColonyError);
					}
					FName AssignedColony;
					FString PlacementError;
					if (!SiteColony.IsNone()
						&& !Colony->PlaceBuilding(
							Planet, Cell, Site->GetPersistentId(),
							*RadarDefinition, AssignedColony, PlacementError))
					{
						UE_LOG(LogTemp, Warning,
							TEXT("CosmSignal: radar building registration failed on %s: %s"),
							*Info.Name.ToString(), *PlacementError);
					}
					else if (FCosmTileState* RadarTile =
						Colony->GetTileState(Planet, Cell))
					{
						// Demo seed stock so the district building catalog can
						// actually be exercised after CosmSignalRadarDemo.
						RadarTile->Inventory.FindOrAdd(TEXT("Metal")) += 2000.0;
						RadarTile->Inventory.FindOrAdd(TEXT("Concrete")) += 1000.0;
						RadarTile->Inventory.FindOrAdd(TEXT("Parts")) += 500.0;
						RadarTile->Inventory.FindOrAdd(TEXT("Water")) += 500.0;
						RadarTile->Inventory.FindOrAdd(TEXT("Power")) += 2000.0;
					}
				}
				Build->RegisterBuilding(Site);
			}
		}

		Signal->RegisterGroundStationOnBody(
			FName(*FString::Printf(TEXT("RADAR_%d"), Index + 1)),
			Body, BodyRelative, RadarAntennas);
		++Placed;
	}
	Signal->Recalculate();

	// Ensure the link visualizer exists and is visible for this test.
	UE_LOG(LogTemp, Display,
		TEXT("CosmSignal: radar demo placed %d stations on %s (colonies=%d districts=%d buildings=%d)"),
		Placed, *Info.Name.ToString(),
		Colony->GetBodySummary(Info.Name).ColonyCount,
		Colony->GetBodySummary(Info.Name).DistrictCount,
		Colony->GetBodySummary(Info.Name).BuildingCount);
	// Signal links are a map-only diagnostic; never leave a world-space line
	// actor in the flight view.
	for (TActorIterator<ACosmSignalLinkActor> It(World); It; ++It)
	{
		It->Destroy();
	}
	if (ACosm3DMapPawn* Map = Controller.GetMapPawn())
	{
		Map->SetSignalLinksVisible(true);
	}
	CosmShowMessage(FString::Printf(
		TEXT("Signal radar demo: %d radar stations on %s; open M for links"),
		Placed, *Info.Name.ToString()), FColor::Green);
	UE_LOG(LogTemp, Display,
		TEXT("CosmSignal: radar demo placed %d stations on %s"),
		Placed, *Info.Name.ToString());
}
