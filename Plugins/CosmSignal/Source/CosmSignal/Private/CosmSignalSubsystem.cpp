#include "CosmSignalSubsystem.h"
#include "CosmVesselSimulationSubsystem.h"

#include "CosmSignal.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Async/Async.h"

#include <algorithm>

TStatId UCosmSignalSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmSignalSubsystem, STATGROUP_Tickables);
}

bool UCosmSignalSubsystem::DoesSupportWorldType(
	const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game
		|| WorldType == EWorldType::PIE
		|| WorldType == EWorldType::GamePreview;
}

void UCosmSignalSubsystem::Deinitialize()
{
	GroundStations.Reset();
	GroundStationBodies.Reset();
	GroundStationLocalOffsets.Reset();
	Terminals.Reset();
	Statuses.Reset();
	LastBodies.Reset();
	Super::Deinitialize();
}

TArray<FCosmAntennaSpec> UCosmSignalSubsystem::MakeDefaultGroundAntennas()
{
	TArray<FCosmAntennaSpec> Antennas;
	Antennas.Add(CosmSignal::MakeAntenna(
		TEXT("X"), 8.4e9, 1000.0, 60.0, 60.0, 5.0e6, 3.0, true, 5.0e9));
	Antennas.Add(CosmSignal::MakeAntenna(
		TEXT("S"), 2.2e9, 500.0, 45.0, 45.0, 2.0e6, 3.0, true, 5.0e7));
	Antennas.Add(CosmSignal::MakeAntenna(
		TEXT("OPT"), 1.934e14, 1000.0, 95.0, 95.0, 1000.0, 0.0, true, 1.0e13));
	return Antennas;
}

void UCosmSignalSubsystem::RegisterGroundStation(
	FName Id, const FVector& UniversePosM,
	const TArray<FCosmAntennaSpec>& Antennas)
{
	FCosmSignalTerminal Station;
	Station.Id = Id;
	Station.PositionM = UniversePosM;
	Station.Antennas = Antennas;
	Station.bGroundStation = true;
	Station.bRelay = true;
	GroundStations.Add(MoveTemp(Station));
	GroundStationBodies.Add(FCosmBodyHandle());
	GroundStationLocalOffsets.Add(FVector::ZeroVector);
	bAutoStationsInitialized = true;
	Recalculate();
}

void UCosmSignalSubsystem::RegisterGroundStationOnBody(
	FName Id, FCosmBodyHandle Body, const FVector& BodyLocalOffsetM,
	const TArray<FCosmAntennaSpec>& Antennas)
{
	FCosmSignalTerminal Station;
	Station.Id = Id;
	Station.Antennas = Antennas;
	Station.bGroundStation = true;
	Station.bRelay = true;
	UWorld* World = GetWorld();
	if (UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr)
	{
		FVector BodyPos;
		Station.PositionM = Orbit->GetBodyPosition(Body, BodyPos)
			? BodyPos + BodyLocalOffsetM : BodyLocalOffsetM;
	}
	else
	{
		Station.PositionM = BodyLocalOffsetM;
	}
	GroundStations.Add(MoveTemp(Station));
	GroundStationBodies.Add(Body);
	GroundStationLocalOffsets.Add(BodyLocalOffsetM);
	bAutoStationsInitialized = true;
	Recalculate();
}

void UCosmSignalSubsystem::ClearGroundStations()
{
	GroundStations.Reset();
	GroundStationBodies.Reset();
	GroundStationLocalOffsets.Reset();
	bAutoStationsInitialized = false;
	Statuses.Reset();
}

void UCosmSignalSubsystem::AddAutoGroundStations()
{
	if (!bAutoGroundStations || GroundStations.Num() > 0)
	{
		return;
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit)
	{
		return;
	}
	TArray<FCosmBodyInfo> Bodies;
	Orbit->GetAllBodies(Bodies);
	const TArray<FCosmAntennaSpec> Antennas = MakeDefaultGroundAntennas();
	for (const FCosmBodyInfo& Body : Bodies)
	{
		if (!Body.bHasSurface || Body.SurfaceRadiusM <= 0.0)
		{
			continue;
		}
		FCosmSignalTerminal Station;
		Station.Id = FName(*FString::Printf(
			TEXT("DSN_%s"), *Body.Name.ToString()));
		Station.PositionM = Body.UniPosM
			+ FVector(Body.SurfaceRadiusM + 1.0, 0.0, 0.0);
		Station.Antennas = Antennas;
		Station.bGroundStation = true;
		Station.bRelay = true;
		GroundStations.Add(MoveTemp(Station));
		GroundStationBodies.Add(FCosmBodyHandle{Body.Handle});
		GroundStationLocalOffsets.Add(
			FVector(Body.SurfaceRadiusM + 1.0, 0.0, 0.0));
	}
	if (GroundStations.Num() > 0)
	{
		bAutoStationsInitialized = true;
	}
}

void UCosmSignalSubsystem::CollectVessels(
	TArray<FCosmSignalTerminal>& OutTerminals) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		AVessel* Vessel = *It;
		if (!Vessel)
		{
			continue;
		}
		FCosmSignalTerminal Terminal;
		Terminal.Id = Vessel->GetFName();
		Terminal.PositionM = Vessel->GetUniversePosMeters();
		const UVesselDefinition* Definition = Vessel->GetVesselDefinition();
		if (Definition)
		{
			for (const FCosmVesselPartInstance& Instance : Definition->Parts)
			{
				if (!Instance.Part || !Instance.Part->HasAntenna()
					|| Instance.Stage < Vessel->GetCurrentStage())
				{
					continue;
				}
				Terminal.Antennas.Add(Instance.Part->Antenna);
				Terminal.bRelay |= Instance.Part->Antenna.bCanRelay;
			}
		}
		if (Terminal.Antennas.IsEmpty() && Vessel->HasSignalTestAntenna())
		{
			Terminal.Antennas.Add(Vessel->GetSignalTestAntennaSpec());
			Terminal.bRelay = true;
		}
		OutTerminals.Add(MoveTemp(Terminal));
	}
	if (const UCosmVesselSimulationSubsystem* Swarm =
		World->GetSubsystem<UCosmVesselSimulationSubsystem>())
	{
		for (const FCosmVesselRecord& Record : Swarm->GetRecords())
		{
			if (Record.ActiveActor.IsValid())
			{
				continue;
			}
			FCosmSignalTerminal Terminal;
			Terminal.Id = Record.Id;
			Terminal.PositionM = Record.PositionM;
			Terminal.Antennas = Record.Antennas;
			for (const FCosmAntennaSpec& Antenna : Record.Antennas)
			{
				Terminal.bRelay |= Antenna.bCanRelay;
			}
			OutTerminals.Add(MoveTemp(Terminal));
		}
	}
}

void UCosmSignalSubsystem::UpdateGroundStationPositions()
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit)
	{
		return;
	}
	for (int32 Index = 0; Index < GroundStations.Num(); ++Index)
	{
		if (!GroundStationBodies.IsValidIndex(Index)
			|| !GroundStationBodies[Index].IsValid()
			|| !GroundStationLocalOffsets.IsValidIndex(Index))
		{
			continue;
		}
		FVector BodyPos;
		if (Orbit->GetBodyPosition(GroundStationBodies[Index], BodyPos))
		{
			GroundStations[Index].PositionM =
				BodyPos + GroundStationLocalOffsets[Index];
		}
	}
}

void UCosmSignalSubsystem::SyncTerminalPositions()
{
	UpdateGroundStationPositions();
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	TMap<FName, FVector> GroundPositions;
	for (const FCosmSignalTerminal& Station : GroundStations)
	{
		GroundPositions.Add(Station.Id, Station.PositionM);
	}
	TMap<FName, FVector> VesselPositions;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (*It)
		{
			VesselPositions.Add(
				It->GetFName(), It->GetUniversePosMeters());
		}
	}
	if (const UCosmVesselSimulationSubsystem* Swarm =
		World->GetSubsystem<UCosmVesselSimulationSubsystem>())
	{
		for (const FCosmVesselRecord& Record : Swarm->GetRecords())
		{
			if (!Record.ActiveActor.IsValid())
			{
				VesselPositions.Add(Record.Id, Record.PositionM);
			}
		}
	}
	for (FCosmSignalTerminal& Terminal : Terminals)
	{
		if (Terminal.bGroundStation)
		{
			if (const FVector* Position = GroundPositions.Find(Terminal.Id))
			{
				Terminal.PositionM = *Position;
			}
		}
		else if (const FVector* Position = VesselPositions.Find(Terminal.Id))
		{
			Terminal.PositionM = *Position;
		}
	}
	TMap<FName, FVector> LivePositions;
	for (const FCosmSignalTerminal& Terminal : Terminals)
	{
		LivePositions.Add(Terminal.Id, Terminal.PositionM);
	}
	for (FCosmSignalTerminal& Terminal : RoutedTerminals)
	{
		if (const FVector* Position = LivePositions.Find(Terminal.Id))
		{
			Terminal.PositionM = *Position;
		}
	}
}

static TArray<FCosmSignalStatus> BuildSparseStatuses(
	const TArray<FCosmSignalTerminal>& Terminals,
	const TArray<FCosmSignalBody>& Bodies,
	int32 GroundCount)
{
	TArray<FCosmSignalStatus> Statuses;
	const int32 VesselCount = Terminals.Num() - GroundCount;
	Statuses.SetNum(VesselCount);
	TArray<bool> Connected;
	Connected.Init(false, Terminals.Num());
	for (int32 GroundIndex = 0; GroundIndex < GroundCount; ++GroundIndex)
	{
		Connected[GroundIndex] = true;
	}
	for (int32 VesselIndex = 0; VesselIndex < VesselCount; ++VesselIndex)
	{
		const int32 TerminalIndex = GroundCount + VesselIndex;
		const FCosmSignalTerminal& VesselTerminal = Terminals[TerminalIndex];
		FCosmSignalStatus& Status = Statuses[VesselIndex];
		Status.TerminalId = VesselTerminal.Id;
		if (!VesselTerminal.HasAnyAntenna())
		{
			Status.Summary = TEXT("NO ANTENNA");
			continue;
		}
		FCosmSignalLink BestLink;
		int32 BestGroundIndex = INDEX_NONE;
		for (int32 GroundIndex = 0; GroundIndex < GroundCount; ++GroundIndex)
		{
			const FCosmSignalLink Link = CosmSignal::EvaluateLink(
				VesselTerminal, Terminals[GroundIndex], Bodies);
			if (Link.bValid && (!BestLink.bValid
				|| Link.MarginDb > BestLink.MarginDb))
			{
				BestLink = Link;
				BestGroundIndex = GroundIndex;
			}
		}
		if (BestGroundIndex != INDEX_NONE)
		{
			Status.bConnected = true;
			Status.Hops = 1;
			Status.Route.bConnected = true;
			Status.Route.MinMarginDb = BestLink.MarginDb;
			Status.Route.Path.Add(VesselTerminal.Id);
			Status.Route.Path.Add(Terminals[BestGroundIndex].Id);
			Status.Route.Links.Add(BestLink);
			Status.Route.DataRateBps = BestLink.DataRateBps;
			Status.Route.TotalLatencySec = BestLink.LatencySec;
			Status.Summary = FString::Printf(
				TEXT("%s > %s  |  1 hop(s)  |  min margin %.1f dB"),
				*VesselTerminal.Id.ToString(),
				*Terminals[BestGroundIndex].Id.ToString(), BestLink.MarginDb);
			Connected[TerminalIndex] = true;
		}
	}

	constexpr double RelayCellM = 2.0e7;
	TMap<FIntVector, TArray<int32>> RelayGrid;
	auto CellOf = [](const FVector& Position)
	{
		return FIntVector(
			FMath::FloorToInt(Position.X / RelayCellM),
			FMath::FloorToInt(Position.Y / RelayCellM),
			FMath::FloorToInt(Position.Z / RelayCellM));
	};
	auto AddRelay = [&RelayGrid, &CellOf](int32 Index, const FVector& Position)
	{
		RelayGrid.FindOrAdd(CellOf(Position)).Add(Index);
	};
	for (int32 Index = 0; Index < Terminals.Num(); ++Index)
	{
		if (Connected[Index])
		{
			AddRelay(Index, Terminals[Index].PositionM);
		}
	}
	struct FRelayCandidate
	{
		int32 Index;
		double DistSq;
	};
	TArray<FRelayCandidate> Candidates;
	for (int32 VesselIndex = 0; VesselIndex < VesselCount; ++VesselIndex)
	{
		const int32 TerminalIndex = GroundCount + VesselIndex;
		if (Connected[TerminalIndex]
			|| !Terminals[TerminalIndex].HasAnyAntenna())
		{
			continue;
		}
		Candidates.Reset();
		const FVector Position = Terminals[TerminalIndex].PositionM;
		const FIntVector Center = CellOf(Position);
		for (int32 Radius = 1; Radius <= 5 && Candidates.Num() < 16; ++Radius)
		{
			for (int32 dx = -Radius; dx <= Radius; ++dx)
			{
				for (int32 dy = -Radius; dy <= Radius; ++dy)
				{
					for (int32 dz = -Radius; dz <= Radius; ++dz)
					{
						if (Radius > 1 && FMath::Max3(FMath::Abs(dx),
							FMath::Abs(dy), FMath::Abs(dz)) < Radius)
						{
							continue;
						}
						if (const TArray<int32>* Cell = RelayGrid.Find(
							Center + FIntVector(dx, dy, dz)))
						{
							for (int32 Index : *Cell)
							{
								Candidates.Add({Index, FVector::DistSquared(
									Position, Terminals[Index].PositionM)});
							}
						}
					}
				}
			}
		}
		if (Candidates.IsEmpty())
		{
			continue;
		}
		const int32 MaxCandidates = FMath::Min(Candidates.Num(), 48);
		std::partial_sort(Candidates.GetData(), Candidates.GetData() + MaxCandidates,
			Candidates.GetData() + Candidates.Num(),
			[](const FRelayCandidate& A, const FRelayCandidate& B)
			{
				return A.DistSq == B.DistSq ? A.Index < B.Index : A.DistSq < B.DistSq;
			});
		FCosmSignalLink BestLink;
		int32 BestRelay = INDEX_NONE;
		for (int32 CandidateIndex = 0; CandidateIndex < MaxCandidates; ++CandidateIndex)
		{
			const int32 RelayIndex = Candidates[CandidateIndex].Index;
			if (!Connected[RelayIndex] || RelayIndex == TerminalIndex)
			{
				continue;
			}
			const FCosmSignalLink Link = CosmSignal::EvaluateLink(
				Terminals[TerminalIndex], Terminals[RelayIndex], Bodies);
			if (Link.bValid && (!BestLink.bValid
				|| Link.MarginDb > BestLink.MarginDb))
			{
				BestLink = Link;
				BestRelay = RelayIndex;
			}
		}
		if (BestRelay == INDEX_NONE)
		{
			continue;
		}
		FCosmSignalStatus& Status = Statuses[VesselIndex];
		const int32 RelayVesselIndex = BestRelay - GroundCount;
		const FCosmSignalStatus* RelayStatus =
			RelayVesselIndex >= 0 ? &Statuses[RelayVesselIndex] : nullptr;
		Status.bConnected = true;
		Status.Hops = 1 + (RelayStatus ? RelayStatus->Hops : 0);
		Status.Route.bConnected = true;
		Status.Route.MinMarginDb = BestLink.MarginDb;
		Status.Route.Path.Add(Terminals[TerminalIndex].Id);
		if (RelayStatus && RelayStatus->bConnected)
		{
			Status.Route.Path.Append(RelayStatus->Route.Path);
			Status.Route.Links.Add(BestLink);
			Status.Route.Links.Append(RelayStatus->Route.Links);
			Status.Route.MinMarginDb = FMath::Min(
				Status.Route.MinMarginDb, RelayStatus->Route.MinMarginDb);
			Status.Route.DataRateBps = FMath::Min(
				BestLink.DataRateBps, RelayStatus->Route.DataRateBps);
			Status.Route.TotalLatencySec =
				BestLink.LatencySec + RelayStatus->Route.TotalLatencySec;
		}
		else
		{
			Status.Route.Path.Add(Terminals[BestRelay].Id);
			Status.Route.Links.Add(BestLink);
			Status.Route.DataRateBps = BestLink.DataRateBps;
			Status.Route.TotalLatencySec = BestLink.LatencySec;
		}
		Status.Summary = FString::Printf(
			TEXT("%s > relay %s  |  %d hop(s)  |  min margin %.1f dB"),
			*Terminals[TerminalIndex].Id.ToString(),
			*Terminals[BestRelay].Id.ToString(), Status.Hops,
			Status.Route.MinMarginDb);
		Connected[TerminalIndex] = true;
		AddRelay(TerminalIndex, Position);
	}
	return Statuses;
}

void UCosmSignalSubsystem::WaitForSparseRoutes()
{
	if (!SparseFuture.IsValid())
	{
		return;
	}
	SparseFuture.Wait();
	if (SparseFuture.IsReady())
	{
		Statuses = SparseFuture.Get();
		SparseFuture = TFuture<TArray<FCosmSignalStatus>>();
	}
}

void UCosmSignalSubsystem::Recalculate()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	// Sparse stress refreshes must not recopy 10k terminals every 0.25 s.
	// The future/timer gate is checked before CollectVessels; endpoints are
	// still refreshed independently by SyncTerminalPositions().
	if (SparseFuture.IsValid())
	{
		if (!SparseFuture.IsReady())
		{
			return;
		}
		Statuses = SparseFuture.Get();
		SparseFuture = TFuture<TArray<FCosmSignalStatus>>();
		LastSparseBuildRealSec = FPlatformTime::Seconds();
		int32 AsyncConnected = 0;
		for (const FCosmSignalStatus& Status : Statuses)
		{
			AsyncConnected += Status.bConnected ? 1 : 0;
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmSignal: sparse async ready connected=%d"),
			AsyncConnected);
		return;
	}
	if (LastSparseTerminalCount > 0
		&& LastSparseBuildRealSec >= 0.0
		&& FPlatformTime::Seconds() - LastSparseBuildRealSec < 1.0)
	{
		return;
	}
	AddAutoGroundStations();

	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UpdateGroundStationPositions();
	TArray<FCosmSignalBody> Bodies;
	if (Orbit)
	{
		TArray<FCosmBodyInfo> BodyInfos;
		Orbit->GetAllBodies(BodyInfos);
		for (const FCosmBodyInfo& Info : BodyInfos)
		{
			const double RadiusM = FMath::Max(
				Info.SurfaceRadiusM, Info.VisualRadiusM);
			if (RadiusM <= 0.0)
			{
				continue;
			}
			FCosmSignalBody& Body = Bodies.AddDefaulted_GetRef();
			Body.Name = Info.Name;
			Body.PositionM = Info.UniPosM;
			Body.RadiusM = RadiusM;
			Body.AtmosphereTopM = Info.AtmosphereTopM;
			Body.bOpaque = true;
		}
	}

	Terminals.Reset();
	Terminals.Append(GroundStations);
	const int32 GroundCount = Terminals.Num();
	CollectVessels(Terminals);
	LastBodies = Bodies;
	const int32 VesselCount = Terminals.Num() - GroundCount;
	constexpr int32 MaxSampledVessels = 96;
	if (VesselCount > MaxSampledVessels)
	{
		if (SparseFuture.IsValid())
		{
			if (!SparseFuture.IsReady())
			{
				return;
			}
			Statuses = SparseFuture.Get();
			SparseFuture = TFuture<TArray<FCosmSignalStatus>>();
			LastSparseBuildRealSec = FPlatformTime::Seconds();
			LastSparseTerminalCount = Terminals.Num();
			int32 AsyncConnected = 0;
			for (const FCosmSignalStatus& Status : Statuses)
			{
				AsyncConnected += Status.bConnected ? 1 : 0;
			}
			UE_LOG(LogTemp, Display,
				TEXT("CosmSignal: sparse async ready connected=%d/%d"),
				AsyncConnected, VesselCount);
			return;
		}
		if (LastSparseTerminalCount == Terminals.Num()
			&& LastSparseBuildRealSec >= 0.0
			&& FPlatformTime::Seconds() - LastSparseBuildRealSec < 1.0)
		{
			return;
		}
		RoutedTerminals.Reset();
		RoutedTerminals.Append(GroundStations);
		const int32 Step = FMath::Max(1, VesselCount / MaxSampledVessels);
		for (int32 Index = 0; Index < VesselCount; Index += Step)
		{
			RoutedTerminals.Add(Terminals[GroundCount + Index]);
		}
		LastSparseBuildRealSec = FPlatformTime::Seconds();
		LastSparseTerminalCount = Terminals.Num();
		if (Statuses.Num() != VesselCount)
		{
			// First stress build must be visible to the command immediately;
			// subsequent refreshes run on the thread pool.
			Statuses = BuildSparseStatuses(Terminals, Bodies, GroundCount);
			int32 FirstConnected = 0;
			for (const FCosmSignalStatus& Status : Statuses)
			{
				FirstConnected += Status.bConnected ? 1 : 0;
			}
			UE_LOG(LogTemp, Display,
				TEXT("CosmSignal: sparse first build connected=%d/%d"),
				FirstConnected, VesselCount);
			return;
		}
		TArray<FCosmSignalTerminal> TermsCopy = Terminals;
		TArray<FCosmSignalBody> BodiesCopy = Bodies;
		SparseFuture = Async(EAsyncExecution::ThreadPool,
			[Terms = MoveTemp(TermsCopy), Bodies = MoveTemp(BodiesCopy),
			GroundCount]() mutable
			{
				return BuildSparseStatuses(Terms, Bodies, GroundCount);
			});
		UE_LOG(LogTemp, Display,
			TEXT("CosmSignal: sparse async build started vessels=%d"),
			VesselCount);
		return;
	}

	Statuses.Reset();
	RoutedTerminals.Reset();
	RoutedTerminals.Append(GroundStations);
	if (VesselCount <= MaxSampledVessels)
	{
		for (int32 Index = GroundCount; Index < Terminals.Num(); ++Index)
		{
			RoutedTerminals.Add(Terminals[Index]);
		}
	}
	else
	{
		LastSparseBuildRealSec = FPlatformTime::Seconds();
		LastSparseTerminalCount = Terminals.Num();
		const int32 Step = FMath::Max(1, VesselCount / MaxSampledVessels);
		for (int32 Index = 0; Index < VesselCount; Index += Step)
		{
			RoutedTerminals.Add(Terminals[GroundCount + Index]);
		}
	}
	TArray<int32> RouteSources;
	for (int32 Index = GroundCount; Index < RoutedTerminals.Num(); ++Index)
	{
		RouteSources.Add(Index);
	}
	if (VesselCount > MaxSampledVessels)
	{
		// Swarm path: direct ground matching, then a sparse relay pass over
		// already connected nodes.  Complexity is O(vessels * ground + KNN
		// candidates), never the full N^2 matrix.
		Statuses.Reset();
		Statuses.SetNum(VesselCount);
		TArray<bool> Connected;
		Connected.Init(false, Terminals.Num());
		for (int32 GroundIndex = 0; GroundIndex < GroundCount; ++GroundIndex)
		{
			Connected[GroundIndex] = true;
		}
		int32 SparseConnected = 0;
		for (int32 VesselIndex = 0; VesselIndex < VesselCount; ++VesselIndex)
		{
			const int32 TerminalIndex = GroundCount + VesselIndex;
			const FCosmSignalTerminal& VesselTerminal = Terminals[TerminalIndex];
			FCosmSignalStatus& Status = Statuses[VesselIndex];
			Status.TerminalId = VesselTerminal.Id;
			if (!VesselTerminal.HasAnyAntenna())
			{
				Status.Summary = TEXT("NO ANTENNA");
				continue;
			}
			FCosmSignalLink BestLink;
			FName BestGround;
			int32 BestGroundIndex = INDEX_NONE;
			for (int32 GroundIndex = 0; GroundIndex < GroundCount; ++GroundIndex)
			{
				const FCosmSignalLink Link = CosmSignal::EvaluateLink(
					VesselTerminal, Terminals[GroundIndex], Bodies);
				if (Link.bValid && (!BestLink.bValid
					|| Link.MarginDb > BestLink.MarginDb))
				{
					BestLink = Link;
					BestGround = Terminals[GroundIndex].Id;
					BestGroundIndex = GroundIndex;
				}
			}
			if (BestGroundIndex != INDEX_NONE)
			{
				Status.bConnected = true;
				Status.Hops = 1;
				Status.Route.bConnected = true;
				Status.Route.MinMarginDb = BestLink.MarginDb;
				Status.Route.Path.Add(VesselTerminal.Id);
				Status.Route.Path.Add(BestGround);
				Status.Route.Links.Add(BestLink);
				Status.Route.DataRateBps = BestLink.DataRateBps;
				Status.Route.TotalLatencySec = BestLink.LatencySec;
				Status.Summary = FString::Printf(
					TEXT("%s > %s  |  1 hop(s)  |  min margin %.1f dB"),
					*VesselTerminal.Id.ToString(), *BestGround.ToString(),
					BestLink.MarginDb);
				Connected[TerminalIndex] = true;
				++SparseConnected;
			}
			else
			{
				Status.Summary = TEXT("NO SIGNAL  |  direct ground link");
			}
		}

		constexpr double RelayCellM = 2.0e7;
		TMap<FIntVector, TArray<int32>> RelayGrid;
		auto CellOf = [RelayCellM](const FVector& Position)
		{
			return FIntVector(
				FMath::FloorToInt(Position.X / RelayCellM),
				FMath::FloorToInt(Position.Y / RelayCellM),
				FMath::FloorToInt(Position.Z / RelayCellM));
		};
		auto AddRelay = [&RelayGrid, &CellOf](int32 Index, const FVector& Position)
		{
			RelayGrid.FindOrAdd(CellOf(Position)).Add(Index);
		};
		for (int32 Index = 0; Index < Terminals.Num(); ++Index)
		{
			if (Connected[Index])
			{
				AddRelay(Index, Terminals[Index].PositionM);
			}
		}
		int32 RelayConnected = 0;
		for (int32 VesselIndex = 0; VesselIndex < VesselCount; ++VesselIndex)
		{
			const int32 TerminalIndex = GroundCount + VesselIndex;
			if (Connected[TerminalIndex]
				|| !Terminals[TerminalIndex].HasAnyAntenna())
			{
				continue;
			}
			TArray<int32> Candidates;
			for (int32 Radius = 1; Radius <= 5 && Candidates.Num() < 16; ++Radius)
			{
				const FIntVector Center = CellOf(Terminals[TerminalIndex].PositionM);
				for (int32 dx = -Radius; dx <= Radius; ++dx)
				{
					for (int32 dy = -Radius; dy <= Radius; ++dy)
					{
						for (int32 dz = -Radius; dz <= Radius; ++dz)
						{
							if (const TArray<int32>* Cell = RelayGrid.Find(
								Center + FIntVector(dx, dy, dz)))
							{
								Candidates.Append(*Cell);
							}
						}
					}
				}
			}
			if (Candidates.IsEmpty())
			{
				continue;
			}
			Candidates.Sort([this, TerminalIndex](int32 A, int32 B)
			{
				return FVector::DistSquared(
					Terminals[TerminalIndex].PositionM, Terminals[A].PositionM)
					< FVector::DistSquared(
						Terminals[TerminalIndex].PositionM, Terminals[B].PositionM);
			});
			const int32 MaxCandidates = FMath::Min(Candidates.Num(), 96);
			FCosmSignalLink BestLink;
			int32 BestRelay = INDEX_NONE;
			for (int32 CandidateIndex = 0; CandidateIndex < MaxCandidates; ++CandidateIndex)
			{
				const int32 RelayIndex = Candidates[CandidateIndex];
				if (!Connected[RelayIndex] || RelayIndex == TerminalIndex)
				{
					continue;
				}
				const FCosmSignalLink Link = CosmSignal::EvaluateLink(
					Terminals[TerminalIndex], Terminals[RelayIndex], Bodies);
				if (Link.bValid && (!BestLink.bValid
					|| Link.MarginDb > BestLink.MarginDb))
				{
					BestLink = Link;
					BestRelay = RelayIndex;
				}
			}
			if (BestRelay == INDEX_NONE)
			{
				continue;
			}
			FCosmSignalStatus& Status = Statuses[VesselIndex];
			const int32 RelayVesselIndex = BestRelay - GroundCount;
			const FCosmSignalStatus* RelayStatus =
				RelayVesselIndex >= 0 ? &Statuses[RelayVesselIndex] : nullptr;
			Status.bConnected = true;
			Status.Hops = 1 + (RelayStatus ? RelayStatus->Hops : 0);
			Status.Route.bConnected = true;
			Status.Route.MinMarginDb = BestLink.MarginDb;
			Status.Route.Path.Add(Terminals[TerminalIndex].Id);
			if (RelayStatus && RelayStatus->bConnected)
			{
				Status.Route.Path.Append(RelayStatus->Route.Path);
				Status.Route.Links.Add(BestLink);
				Status.Route.Links.Append(RelayStatus->Route.Links);
				Status.Route.MinMarginDb = FMath::Min(
					Status.Route.MinMarginDb, RelayStatus->Route.MinMarginDb);
				Status.Route.DataRateBps = FMath::Min(
					BestLink.DataRateBps, RelayStatus->Route.DataRateBps);
				Status.Route.TotalLatencySec =
					BestLink.LatencySec + RelayStatus->Route.TotalLatencySec;
			}
			else
			{
				Status.Route.Path.Add(Terminals[BestRelay].Id);
				Status.Route.Links.Add(BestLink);
				Status.Route.DataRateBps = BestLink.DataRateBps;
				Status.Route.TotalLatencySec = BestLink.LatencySec;
			}
			Status.Summary = FString::Printf(
				TEXT("%s > relay %s  |  %d hop(s)  |  min margin %.1f dB"),
				*Terminals[TerminalIndex].Id.ToString(),
				*Terminals[BestRelay].Id.ToString(), Status.Hops,
				Status.Route.MinMarginDb);
			Connected[TerminalIndex] = true;
			AddRelay(TerminalIndex, Terminals[TerminalIndex].PositionM);
			++RelayConnected;
			++SparseConnected;
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmSignal: sparse grounded=%d direct=%d relay=%d terminals=%d"),
			SparseConnected, SparseConnected - RelayConnected,
			RelayConnected, Terminals.Num());
		return;
	}
	TArray<FCosmSignalRoute> Routes;
	CosmSignal::FindRoutesToGround(
		RouteSources, RoutedTerminals, Bodies, 8, Routes);
	for (int32 RouteIndex = 0; RouteIndex < RouteSources.Num(); ++RouteIndex)
	{
		const int32 Index = RouteSources[RouteIndex];
		const FCosmSignalTerminal& VesselTerminal = RoutedTerminals[Index];
		FCosmSignalStatus Status;
		Status.TerminalId = VesselTerminal.Id;
		if (!VesselTerminal.HasAnyAntenna())
		{
			Status.Summary = TEXT("NO ANTENNA");
			Statuses.Add(MoveTemp(Status));
			continue;
		}
		if (Routes.IsValidIndex(RouteIndex))
		{
			Status.Route = Routes[RouteIndex];
		}
		Status.bConnected = Status.Route.bConnected;
		Status.Hops = FMath::Max(0, Status.Route.Path.Num() - 1);
		if (Status.bConnected)
		{
			TArray<FString> Names;
			for (const FName& Hop : Status.Route.Path)
			{
				Names.Add(Hop.ToString());
			}
			Status.Summary = FString::Printf(
				TEXT("%s  |  %d hop(s)  |  min margin %.1f dB  |  %.1f kbps  |  %.1f s"),
				*FString::Join(Names, TEXT(" > ")),
				Status.Hops, Status.Route.MinMarginDb,
				Status.Route.DataRateBps / 1000.0,
				Status.Route.TotalLatencySec);
		}
		else if (!Status.Route.BlockedBy.IsNone())
		{
			Status.Summary = FString::Printf(
				TEXT("NO SIGNAL  |  blocked by %s"),
				*Status.Route.BlockedBy.ToString());
		}
		else
		{
			Status.Summary = TEXT("NO SIGNAL  |  link budget / range / relay");
		}
		Statuses.Add(MoveTemp(Status));
	}
	if (VesselCount > MaxSampledVessels)
	{
		UE_LOG(LogTemp, Display,
			TEXT("CosmSignal: routed sample=%d/%d terminals=%d"),
			RoutedTerminals.Num() - GroundCount, VesselCount, Terminals.Num());
	}
}

void UCosmSignalSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (RefreshIntervalSec <= 0.0f)
	{
		// High time warp moves every terminal between frames. Rebuild every
		// tick so line endpoints do not trail the planet/vessel by a second.
		Recalculate();
		return;
	}
	RefreshTimer += DeltaTime;
	if (RefreshTimer >= RefreshIntervalSec)
	{
		RefreshTimer = 0.0f;
		Recalculate();
	}
}

FCosmSignalStatus UCosmSignalSubsystem::GetVesselStatus(FName VesselId) const
{
	for (const FCosmSignalStatus& Status : Statuses)
	{
		if (Status.TerminalId == VesselId)
		{
			return Status;
		}
	}
	return FCosmSignalStatus();
}

FString UCosmSignalSubsystem::GetStatusText() const
{
	if (Statuses.IsEmpty())
	{
		return TEXT("SIGNAL  no vessels");
	}
	FString Text = FString::Printf(
		TEXT("SIGNAL  %d ground station(s)  |  %d tracked vessel(s)"),
		GroundStations.Num(), Statuses.Num());
	for (const FCosmSignalStatus& Status : Statuses)
	{
		Text += FString::Printf(TEXT("\n%s  %s"),
			*Status.TerminalId.ToString(), *Status.Summary);
	}
	return Text;
}
