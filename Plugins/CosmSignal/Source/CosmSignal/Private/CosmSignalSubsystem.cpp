#include "CosmSignalSubsystem.h"
#include "Performance/CosmLive.h"
#include "CosmVesselSimulationSubsystem.h"

#include "CosmSignal.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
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
	BodyRainRates.Reset();
	TrafficFlows.Reset();
	TrafficAllocations.Reset();
	Super::Deinitialize();
}

TArray<FCosmAntennaSpec> UCosmSignalSubsystem::MakeDefaultGroundAntennas(bool bIncludeUhf)
{
	TArray<FCosmAntennaSpec> Antennas;
	if (bIncludeUhf)
	{
		Antennas.Add(CosmSignal::MakeAntenna(
			TEXT("UHF"), 437.0e6, 100.0, 18.0, 18.0, 1.0e5, 3.0, true, 1.0e7));
	}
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
	const TArray<FCosmAntennaSpec>& Antennas,
	double PowerDemandUnits, int32 PowerPriority)
{
	FCosmSignalTerminal Station;
	Station.Id = Id;
	Station.PositionM = UniversePosM;
	Station.Antennas = Antennas;
	Station.bGroundStation = true;
	Station.bRelay = true;
	Station.PowerDemandUnits = FMath::IsFinite(PowerDemandUnits)
		? FMath::Max(0.0, PowerDemandUnits) : 1.0;
	Station.PowerPriority = PowerPriority;
	GroundStations.Add(MoveTemp(Station));
	GroundStationBodies.Add(FCosmBodyHandle());
	GroundStationLocalOffsets.Add(FVector::ZeroVector);
	bAutoStationsInitialized = true;
	InvalidateRouteCache();
	Recalculate();
}

void UCosmSignalSubsystem::RegisterGroundStationOnBody(
	FName Id, FCosmBodyHandle Body, const FVector& BodyLocalOffsetM,
	const TArray<FCosmAntennaSpec>& Antennas,
	double PowerDemandUnits, int32 PowerPriority)
{
	FCosmSignalTerminal Station;
	Station.Id = Id;
	Station.Antennas = Antennas;
	Station.bGroundStation = true;
	Station.bRelay = true;
	Station.PowerDemandUnits = FMath::IsFinite(PowerDemandUnits)
		? FMath::Max(0.0, PowerDemandUnits) : 1.0;
	Station.PowerPriority = PowerPriority;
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
	InvalidateRouteCache();
	Recalculate();
}

void UCosmSignalSubsystem::ClearGroundStations()
{
	GroundStations.Reset();
	GroundStationBodies.Reset();
	GroundStationLocalOffsets.Reset();
	bAutoStationsInitialized = false;
	Terminals.Reset();
	RoutedTerminals.Reset();
	InvalidateRouteCache();
}

FCosmSignalNetworkState UCosmSignalSubsystem::CaptureNetworkState() const
{
	FCosmSignalNetworkState State;
	State.bValid = true;
	State.bAutoGroundStations = bAutoGroundStations;
	State.BodyRainRates = BodyRainRates;
	State.bAutoWeather = bAutoWeather;
	State.Model = ModelOptions;
	UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	State.GroundStations.Reserve(GroundStations.Num());
	for (int32 Index = 0; Index < GroundStations.Num(); ++Index)
	{
		const FCosmSignalTerminal& Station = GroundStations[Index];
		if (Station.Id.IsNone() || !Station.bGroundStation)
		{
			continue;
		}
		FCosmSignalStationRecord Record;
		Record.Id = Station.Id;
		Record.Antennas = Station.Antennas;
		Record.bRelay = Station.bRelay;
		Record.PowerDemandUnits = Station.PowerDemandUnits;
		Record.PowerPriority = Station.PowerPriority;
		FCosmBodyInfo Body;
		if (Orbit
			&& GroundStationBodies.IsValidIndex(Index)
			&& GroundStationBodies[Index].IsValid()
			&& GroundStationLocalOffsets.IsValidIndex(Index)
			&& Orbit->GetBodyInfo(GroundStationBodies[Index], Body))
		{
			Record.BodyName = Body.Name;
			Record.PositionM = GroundStationLocalOffsets[Index];
		}
		else
		{
			Record.BodyName = NAME_None;
			Record.PositionM = Station.PositionM;
		}
		State.GroundStations.Add(MoveTemp(Record));
	}
	return State;
}

void UCosmSignalSubsystem::RestoreNetworkState(const FCosmSignalNetworkState& State)
{
	if (!State.bValid)
	{
		return;
	}
	ClearGroundStations();
	bAutoGroundStations = State.bAutoGroundStations;
	bAutoWeather = State.bAutoWeather;
	ModelOptions = State.Model;
	ModelOptions.ProtocolOverhead = FMath::IsFinite(ModelOptions.ProtocolOverhead)
		? FMath::Clamp(ModelOptions.ProtocolOverhead, 0.0, 0.9) : 0.0;
	BodyRainRates.Reset();
	for (const TPair<FName, double>& Pair : State.BodyRainRates)
	{
		if (!Pair.Key.IsNone() && FMath::IsFinite(Pair.Value) && Pair.Value > 0.0)
		{
			BodyRainRates.Add(Pair.Key, FMath::Clamp(Pair.Value, 0.0, 500.0));
		}
	}
	UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	TMap<FName, FCosmBodyHandle> BodyByName;
	if (Orbit)
	{
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		for (const FCosmBodyInfo& Body : Bodies)
		{
			BodyByName.Add(Body.Name, Body.Handle);
		}
	}
	TSet<FName> SeenIds;
	for (const FCosmSignalStationRecord& Record : State.GroundStations)
	{
		if (Record.Id.IsNone() || SeenIds.Contains(Record.Id))
		{
			UE_LOG(LogTemp, Warning,
				TEXT("CosmSignal: skipped invalid or duplicate saved station '%s'"),
				*Record.Id.ToString());
			continue;
		}
		if (!FMath::IsFinite(Record.PositionM.X)
			|| !FMath::IsFinite(Record.PositionM.Y)
			|| !FMath::IsFinite(Record.PositionM.Z))
		{
			UE_LOG(LogTemp, Warning,
				TEXT("CosmSignal: skipped saved station '%s' with a non-finite position"),
				*Record.Id.ToString());
			continue;
		}
		FCosmBodyHandle BodyHandle;
		FVector LocalOffset = FVector::ZeroVector;
		FVector PositionM = Record.PositionM;
		if (!Record.BodyName.IsNone())
		{
			const FCosmBodyHandle* Found = BodyByName.Find(Record.BodyName);
			if (!Found || !Found->IsValid())
			{
				UE_LOG(LogTemp, Warning,
					TEXT("CosmSignal: skipped saved station '%s' on missing body '%s'"),
					*Record.Id.ToString(), *Record.BodyName.ToString());
				continue;
			}
			BodyHandle = *Found;
			LocalOffset = Record.PositionM;
			FCosmBodyInfo Body;
			if (Orbit && Orbit->GetBodyInfo(BodyHandle, Body))
			{
				PositionM = Body.UniPosM + LocalOffset;
			}
		}
		FCosmSignalTerminal Station;
		Station.Id = Record.Id;
		Station.PositionM = PositionM;
		Station.Antennas = Record.Antennas;
		Station.bGroundStation = true;
		Station.bRelay = Record.bRelay;
		Station.PowerDemandUnits = FMath::IsFinite(Record.PowerDemandUnits)
			? FMath::Max(0.0, Record.PowerDemandUnits) : 1.0;
		Station.PowerPriority = Record.PowerPriority;
		GroundStations.Add(MoveTemp(Station));
		GroundStationBodies.Add(BodyHandle);
		GroundStationLocalOffsets.Add(LocalOffset);
		SeenIds.Add(Record.Id);
	}
	bAutoStationsInitialized = GroundStations.Num() > 0;
	InvalidateRouteCache();
	Recalculate();
}

bool UCosmSignalSubsystem::GetGroundStationBodyAnchor(
	FName Id, FName& OutBodyName, FVector& OutLocalOffsetM) const
{
	OutBodyName = NAME_None;
	OutLocalOffsetM = FVector::ZeroVector;
	for (int32 Index = 0; Index < GroundStations.Num(); ++Index)
	{
		if (GroundStations[Index].Id != Id)
		{
			continue;
		}
		if (!GroundStationBodies.IsValidIndex(Index)
			|| !GroundStationBodies[Index].IsValid()
			|| !GroundStationLocalOffsets.IsValidIndex(Index))
		{
			return false;
		}
		UWorld* World = GetWorld();
		const UCosmOrbitSubsystem* Orbit = World
			? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		FCosmBodyInfo Body;
		if (!Orbit || !Orbit->GetBodyInfo(GroundStationBodies[Index], Body))
		{
			return false;
		}
		OutBodyName = Body.Name;
		OutLocalOffsetM = GroundStationLocalOffsets[Index];
		return true;
	}
	return false;
}

void UCosmSignalSubsystem::SetGroundStationPower(FName Id, bool bPowered)
{
	bool bChanged = false;
	for (FCosmSignalTerminal& Station : GroundStations)
	{
		if (Station.Id == Id && Station.bGroundStation && Station.bPowered != bPowered)
		{
			Station.bPowered = bPowered;
			bChanged = true;
		}
	}
	if (bChanged)
	{
		InvalidateRouteCache();
		Recalculate();
	}
}

void UCosmSignalSubsystem::SetBodyRainRate(FName BodyName, double RainRateMmPerHour)
{
	if (BodyName.IsNone())
	{
		return;
	}
	const double Clamped = FMath::IsFinite(RainRateMmPerHour)
		? FMath::Clamp(RainRateMmPerHour, 0.0, 500.0) : 0.0;
	const double Previous = BodyRainRates.FindRef(BodyName);
	if (Clamped <= 0.0)
	{
		if (Previous <= 0.0)
		{
			return;
		}
		BodyRainRates.Remove(BodyName);
	}
	else
	{
		if (FMath::IsNearlyEqual(Previous, Clamped, 1.0e-9))
		{
			return;
		}
		BodyRainRates.Add(BodyName, Clamped);
	}
	InvalidateRouteCache();
	Recalculate();
}

void UCosmSignalSubsystem::SetGroundStationPowerBudget(
	FName Id, double DemandUnits, int32 Priority)
{
	const double Demand = FMath::IsFinite(DemandUnits)
		? FMath::Max(0.0, DemandUnits) : 1.0;
	bool bChanged = false;
	for (FCosmSignalTerminal& Station : GroundStations)
	{
		if (Station.Id == Id && Station.bGroundStation)
		{
			if (!FMath::IsNearlyEqual(Station.PowerDemandUnits, Demand, 1.0e-9)
				|| Station.PowerPriority != Priority)
			{
				Station.PowerDemandUnits = Demand;
				Station.PowerPriority = Priority;
				bChanged = true;
			}
		}
	}
	if (bChanged)
	{
		// The bridge recomputes supply on its next refresh; rebuild now so the
		// saved snapshot and the runtime station agree immediately.
		InvalidateRouteCache();
		Recalculate();
	}
}

void UCosmSignalSubsystem::SetAutoWeather(bool bEnable)
{
	if (bAutoWeather == bEnable)
	{
		return;
	}
	bAutoWeather = bEnable;
	InvalidateRouteCache();
	Recalculate();
}

void UCosmSignalSubsystem::SetModelOptions(const FCosmSignalModelOptions& Options)
{
	FCosmSignalModelOptions Clean = Options;
	Clean.ProtocolOverhead = FMath::IsFinite(Clean.ProtocolOverhead)
		? FMath::Clamp(Clean.ProtocolOverhead, 0.0, 0.9) : 0.0;
	const bool bChanged = ModelOptions.bHalfDuplexRelays != Clean.bHalfDuplexRelays
		|| ModelOptions.bRetransmission != Clean.bRetransmission
		|| !FMath::IsNearlyEqual(ModelOptions.ProtocolOverhead, Clean.ProtocolOverhead, 1.0e-12);
	ModelOptions = Clean;
	if (bChanged)
	{
		InvalidateRouteCache();
		Recalculate();
	}
}

void UCosmSignalSubsystem::ReportTrafficFlows(const TArray<FCosmSignalFlow>& Flows)
{
	TrafficFlows = Flows;
	CosmSignal::AllocateSharedBandwidth(TrafficFlows, TrafficAllocations);
}

void UCosmSignalSubsystem::ClearTrafficFlows()
{
	TrafficFlows.Reset();
	TrafficAllocations.Reset();
}

void UCosmSignalSubsystem::SetCareerMode(bool bEnable)
{
	if (bCareerMode == bEnable)
	{
		return;
	}
	bCareerMode = bEnable;
	bAutoGroundStations = !bCareerMode;
	ClearGroundStations();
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
		Terminal.Attitude = Vessel->GetActorQuat();
		Terminal.bPowered = !bCareerMode || Vessel->HasElectricalPower();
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
		if (!bCareerMode && Terminal.Antennas.IsEmpty() && Vessel->HasSignalTestAntenna())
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
			Terminal.bPowered = !bCareerMode || !Record.RuntimeState.Systems.bPowerUnavailable;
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
			Status.Summary = VesselTerminal.bPowered ? TEXT("NO ANTENNA") : TEXT("NO POWER");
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
		if (Connected[Index] && Terminals[Index].CanRelay())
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
		if (Terminals[TerminalIndex].CanRelay())
		{
			AddRelay(TerminalIndex, Position);
		}
	}
	return Statuses;
}

void UCosmSignalSubsystem::DiscardTrace()
{
	CosmLive::Consume(SparseTrace,TEXT("Discarded"));
	SparseTrace = 0;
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
		CosmLive::Consume(SparseTrace,TEXT("Applied"));
		SparseTrace = 0;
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
		CosmLive::Consume(SparseTrace,TEXT("Applied"));
		SparseTrace = 0;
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
			Body.bStar = !Info.ParentHandle.IsValid();
			if (bAutoWeather && !BodyRainRates.Contains(Info.Name))
			{
				const UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
				Body.RainRateMmPerHour = CosmSignal::WeatherRainRateMmPerHour(
					Info.Name, Time ? Time->GetUniverseTime() : 0.0);
			}
			else
			{
				Body.RainRateMmPerHour = BodyRainRates.FindRef(Info.Name);
			}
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
		SparseTrace = CosmLive::Submit(GetWorld()->GetUniqueID(),TEXT("Signal"));
		SparseFuture = Async(EAsyncExecution::ThreadPool,
			[TraceId = SparseTrace, Terms = MoveTemp(TermsCopy), Bodies = MoveTemp(BodiesCopy),
			GroundCount]() mutable
			{
				CosmLive::StartJob(TraceId);
				auto Routes = BuildSparseStatuses(Terms, Bodies, GroundCount);
				CosmLive::FinishJob(TraceId);
				return Routes;
			});
		UE_LOG(LogTemp, Display,
			TEXT("CosmSignal: sparse async build started vessels=%d"),
			VesselCount);
		return;
	}

	// The sparse branch always returns. Only the small graph needs an
	// all-pairs link matrix, and every collected endpoint participates.
	Statuses.Reset();
	RoutedTerminals = Terminals;
	TArray<int32> RouteSources;
	RouteSources.Reserve(VesselCount);
	for (int32 Index = GroundCount; Index < RoutedTerminals.Num(); ++Index)
	{
		RouteSources.Add(Index);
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
			Status.Summary = VesselTerminal.bPowered ? TEXT("NO ANTENNA") : TEXT("NO POWER");
			Statuses.Add(MoveTemp(Status));
			continue;
		}
		if (Routes.IsValidIndex(RouteIndex))
		{
			Status.Route = Routes[RouteIndex];
			CosmSignal::ApplyModelToRoute(Status.Route, ModelOptions);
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
			FString BottleneckText;
			int32 BottleneckIndex = INDEX_NONE;
			if (CosmSignal::FindBottleneckLink(Status.Route, BottleneckIndex)
				&& Status.Route.Path.IsValidIndex(BottleneckIndex)
				&& Status.Route.Path.IsValidIndex(BottleneckIndex + 1))
			{
				BottleneckText = FString::Printf(TEXT("  |  bottleneck %s > %s"),
					*Status.Route.Path[BottleneckIndex].ToString(),
					*Status.Route.Path[BottleneckIndex + 1].ToString());
			}
			Status.Summary = FString::Printf(
				TEXT("%s  |  %d hop(s)  |  min margin %.1f dB  |  %.1f kbps  |  %.1f s%s"),
				*FString::Join(Names, TEXT(" > ")),
				Status.Hops, Status.Route.MinMarginDb,
				Status.Route.DataRateBps / 1000.0,
				Status.Route.TotalLatencySec, *BottleneckText);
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
}

void UCosmSignalSubsystem::Tick(float DeltaTime)
{
	COSM_LIVE(Signal);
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

const FCosmSignalStatus* UCosmSignalSubsystem::FindVesselStatus(FName VesselId) const
{
	return Statuses.FindByPredicate([VesselId](const FCosmSignalStatus& Status)
	{
		return Status.TerminalId == VesselId;
	});
}

FCosmSignalStatus UCosmSignalSubsystem::GetVesselStatus(FName VesselId) const
{
	const FCosmSignalStatus* Status = FindVesselStatus(VesselId);
	return Status ? *Status : FCosmSignalStatus();
}

bool UCosmSignalSubsystem::CanCommand(const AVessel& Vessel, bool bHasCrew) const
{
	if (!bCareerMode || bHasCrew)
	{
		return true;
	}
	const FCosmSignalStatus* Status = FindVesselStatus(Vessel.GetFName());
	return Vessel.HasElectricalPower() && Status && Status->bConnected
		&& CosmSignal::HasCommandChannel(Status->Route, Terminals, LastBodies);
}

FString UCosmSignalSubsystem::DescribeConnection(const AVessel& Vessel) const
{
	if (bCareerMode && !Vessel.HasElectricalPower())
	{
		return TEXT("NO POWER");
	}
	const FCosmSignalStatus* Status = FindVesselStatus(Vessel.GetFName());
	if (!Status)
	{
		return TEXT("ACQUIRING SIGNAL");
	}
	if (bCareerMode && Status->bConnected
		&& !CosmSignal::HasCommandChannel(Status->Route, Terminals, LastBodies))
	{
		return TEXT("TELEMETRY ONLY  |  no command uplink");
	}
	return Status->Summary;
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
