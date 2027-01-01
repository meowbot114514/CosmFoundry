#include "CosmSignalLinkActor.h"

#include "Components/LineBatchComponent.h"
#include "CosmColonySubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmSignal.h"
#include "CosmSignalSubsystem.h"
#include "Engine/World.h"
#include "SceneTypes.h"

namespace
{
	constexpr uint32 SignalLineBatchId = 0x5151u;

	FString MakeLinkKey(const FName& A, const FName& B)
	{
		return A.ToString() + TEXT("|") + B.ToString();
	}
}

ACosmSignalLinkActor::ACosmSignalLinkActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	Lines = CreateDefaultSubobject<ULineBatchComponent>(TEXT("SignalLines"));
	SetRootComponent(Lines);
	Lines->SetMobility(EComponentMobility::Movable);
	Lines->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Lines->SetGenerateOverlapEvents(false);
	Lines->SetCastShadow(false);
}

void ACosmSignalLinkActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bLinesVisible)
	{
		return;
	}
	RefreshTimer += DeltaSeconds;
	// Rebuild every frame: at 1000x warp a 0.25 s cache is minutes of motion,
	// which left radar/vessel endpoints visibly behind the planet.
	RefreshLines();
}

void ACosmSignalLinkActor::SetLinesVisible(bool bVisible)
{
	bLinesVisible = bVisible;
	if (Lines)
	{
		Lines->SetVisibility(bVisible);
		if (!bVisible)
		{
			Lines->ClearBatch(SignalLineBatchId);
		}
		else
		{
			RefreshTimer = 0.0f;
		}
	}
}

void ACosmSignalLinkActor::ToggleLines()
{
	SetLinesVisible(!bLinesVisible);
}

void ACosmSignalLinkActor::DrawDashedLine(
	const FVector& Start, const FVector& End,
	const FLinearColor& Color, float Thickness)
{
	if (!Lines)
	{
		return;
	}
	const double Length = FVector::Dist(Start, End);
	if (Length < 1.0)
	{
		return;
	}
	const int32 SegmentCount = FMath::Clamp(
		FMath::FloorToInt(Length / 20000.0), 8, 48);
	const FVector Direction = (End - Start) / Length;
	const double SegmentLength = Length / SegmentCount;
	for (int32 Index = 0; Index < SegmentCount; Index += 2)
	{
		const FVector A = Start + Direction * (Index * SegmentLength);
		const FVector B = Start + Direction * ((Index + 1) * SegmentLength);
		Lines->DrawLine(
			A, B, Color, SDPG_World, Thickness, 0.0f, SignalLineBatchId);
	}
}

void ACosmSignalLinkActor::RefreshLines()
{
	if (!Lines)
	{
		return;
	}
	Lines->ClearBatch(SignalLineBatchId);
	UWorld* World = GetWorld();
	UCosmSignalSubsystem* Signal = World
		? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Signal || !Origin)
	{
		return;
	}
	const TArray<FCosmSignalTerminal>& Terminals = Signal->GetTerminals();
	const TArray<FCosmSignalBody>& Bodies = Signal->GetBodies();
	if (Terminals.Num() < 2)
	{
		return;
	}

	TSet<FString> RouteEdges;
	int32 DrawnLines = 0;
	for (const FCosmSignalStatus& Status : Signal->GetStatuses())
	{
		if (!Status.bConnected)
		{
			continue;
		}
		for (int32 Index = 0; Index + 1 < Status.Route.Path.Num(); ++Index)
		{
			const FName& A = Status.Route.Path[Index];
			const FName& B = Status.Route.Path[Index + 1];
			RouteEdges.Add(MakeLinkKey(A, B));
			RouteEdges.Add(MakeLinkKey(B, A));
		}
	}

	for (int32 A = 0; A < Terminals.Num(); ++A)
	{
		for (int32 B = A + 1; B < Terminals.Num(); ++B)
		{
			const FCosmSignalLink Link =
				CosmSignal::EvaluateLink(Terminals[A], Terminals[B], Bodies);
			const FVector WorldA = Origin->ToWorldCm(Terminals[A].PositionM);
			const FVector WorldB = Origin->ToWorldCm(Terminals[B].PositionM);
			if (Link.bOccluded)
			{
				DrawDashedLine(WorldA, WorldB,
					FLinearColor(0.95f, 0.18f, 0.12f, 0.9f), 2.0f);
				++DrawnLines;
				continue;
			}
			if (!Link.bValid)
			{
				continue;
			}
			const bool bRoute = RouteEdges.Contains(
				MakeLinkKey(Terminals[A].Id, Terminals[B].Id));
			const FLinearColor Color = bRoute
				? FLinearColor(0.10f, 1.0f, 0.45f, 1.0f)
				: FLinearColor(0.12f, 0.52f, 0.90f, 0.65f);
			Lines->DrawLine(
				WorldA, WorldB, Color, SDPG_World,
				bRoute ? 6.0f : 2.0f, 0.0f, SignalLineBatchId);
			++DrawnLines;
		}
	}

	if (DrawnLines != LastLineCount)
	{
		LastLineCount = DrawnLines;
		UE_LOG(LogTemp, Display,
			TEXT("CosmSignalLines: %d terminal(s), %d link(s)"),
			Terminals.Num(), DrawnLines);
	}
}
bool UCosmSignalPowerSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game
		|| WorldType == EWorldType::PIE
		|| WorldType == EWorldType::GamePreview;
}

void UCosmSignalPowerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Evaluate on the first tick; later updates use a short real-time interval.
	RefreshAccumulator = 1.0f;
	PowerUpdateCount = 0;
	ManagedStationCount = 0;
}

void UCosmSignalPowerSubsystem::Deinitialize()
{
	ManagedStationCount = 0;
	Super::Deinitialize();
}

TStatId UCosmSignalPowerSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmSignalPowerSubsystem, STATGROUP_Tickables);
}

void UCosmSignalPowerSubsystem::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	RefreshAccumulator += DeltaSeconds;
	if (RefreshAccumulator < 0.25f)
	{
		return;
	}
	RefreshAccumulator = 0.0f;
	UpdateGroundStationPower();
}

void UCosmSignalPowerSubsystem::RefreshPower()
{
	UpdateGroundStationPower();
}

void UCosmSignalPowerSubsystem::UpdateGroundStationPower()
{
	UWorld* World = GetWorld();
	UCosmSignalSubsystem* Signal = World ? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	if (!World || !Signal)
	{
		return;
	}
	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	struct FColonyStation
	{
		FName Id;
		FName BodyName;
		FCosmTileId Tile;
		double Demand = 1.0;
		int32 Priority = 0;
	};
	// Snapshot the station list: SetGroundStationPower rebuilds the cached graph
	// but keeps the ground-station array valid.
	TArray<FCosmSignalTerminal> Stations = Signal->GetGroundStations();
	TArray<FColonyStation> Budgeted;
	for (const FCosmSignalTerminal& Station : Stations)
	{
		if (Station.Id.IsNone())
		{
			continue;
		}
		bool bManaged = false;
		FName BodyName;
		FVector LocalOffsetM = FVector::ZeroVector;
		if (Colony && Signal->GetGroundStationBodyAnchor(Station.Id, BodyName, LocalOffsetM))
		{
			ACosmPlanetActor* Planet = Colony->FindPlanetByName(BodyName);
			if (Planet && !LocalOffsetM.IsNearlyZero())
			{
				const FVector DirInertial = LocalOffsetM.GetSafeNormal();
				FCosmTileId Tile;
				bool bResolved = Colony->GetTileIdAtDir(
					Planet, Planet->GetActorQuat().UnrotateVector(DirInertial), Tile);
				FCosmTileState* TileState = bResolved
					? Colony->GetTileState(Planet, Tile.CellIndex) : nullptr;
				if (!TileState || TileState->ColonyId.IsNone())
				{
					// Legacy radar stations were registered with a grid-local
					// direction as if it were an inertial offset. Retry raw.
					FCosmTileId RawTile;
					if (Colony->GetTileIdAtDir(Planet, DirInertial, RawTile))
					{
						FCosmTileState* RawState = Colony->GetTileState(Planet, RawTile.CellIndex);
						if (RawState && !RawState->ColonyId.IsNone())
						{
							Tile = RawTile;
							TileState = RawState;
						}
					}
				}
				if (TileState && !TileState->ColonyId.IsNone())
				{
					FColonyStation& Entry = Budgeted.AddDefaulted_GetRef();
					Entry.Id = Station.Id;
					Entry.BodyName = BodyName;
					Entry.Tile = Tile;
					Entry.Demand = FMath::IsFinite(Station.PowerDemandUnits)
						? FMath::Max(0.0, Station.PowerDemandUnits) : 1.0;
					Entry.Priority = Station.PowerPriority;
					bManaged = true;
				}
			}
		}
		if (!bManaged)
		{
			// Fixed stations, automatic DSN on unclaimed terrain and stations
			// outside any colony district stay on external power.
			Signal->SetGroundStationPower(Station.Id, true);
		}
	}

	// Within one colony district serve stations by descending priority while
	// the available Power stock covers the cumulative demand; the rest shed.
	TArray<bool> Handled;
	Handled.Init(false, Budgeted.Num());
	for (int32 Index = 0; Index < Budgeted.Num(); ++Index)
	{
		if (Handled[Index])
		{
			continue;
		}
		const FColonyStation& Anchor = Budgeted[Index];
		TArray<int32> Group;
		for (int32 Other = Index; Other < Budgeted.Num(); ++Other)
		{
			if (!Handled[Other] && Budgeted[Other].BodyName == Anchor.BodyName
				&& Budgeted[Other].Tile == Anchor.Tile)
			{
				Group.Add(Other);
			}
		}
		Group.Sort([&Budgeted](const int32 A, const int32 B)
		{
			if (Budgeted[A].Priority != Budgeted[B].Priority)
			{
				return Budgeted[A].Priority > Budgeted[B].Priority;
			}
			return Budgeted[A].Id.ToString() < Budgeted[B].Id.ToString();
		});
		const double Available = Colony
			? Colony->GetTileAvailableStock(Anchor.BodyName, Anchor.Tile, TEXT("Power")) : 0.0;
		double Used = 0.0;
		for (const int32 Item : Group)
		{
			Handled[Item] = true;
			const FColonyStation& Candidate = Budgeted[Item];
			const bool bPowered = Candidate.Demand <= 0.0
				|| Used + Candidate.Demand <= Available + 1.0e-6;
			if (bPowered && Candidate.Demand > 0.0)
			{
				Used += Candidate.Demand;
			}
			Signal->SetGroundStationPower(Candidate.Id, bPowered);
		}
	}
	ManagedStationCount = Budgeted.Num();
	++PowerUpdateCount;
}
