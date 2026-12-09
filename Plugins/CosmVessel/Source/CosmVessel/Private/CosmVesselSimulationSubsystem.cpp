#include "CosmVesselSimulationSubsystem.h"

#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselSwarmRenderer.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

void UCosmVesselSimulationSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Records.Reset();
	CachedBodies.Reset();
	NextId = 1;
	LastOrbitUpdateSec = -1.0;
	LastPromotionSec = -1.0;
}

void UCosmVesselSimulationSubsystem::Deinitialize()
{
	for (FCosmVesselRecord& Record : Records)
	{
		DeactivateRecord(Record);
	}
	Records.Reset();
	CachedBodies.Reset();
	if (ACosmVesselSwarmRenderer* Renderer = SwarmRenderer.Get())
	{
		Renderer->ClearInstances();
		Renderer->Destroy();
	}
	SwarmRenderer.Reset();
	Super::Deinitialize();
}

TStatId UCosmVesselSimulationSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(
		UCosmVesselSimulationSubsystem, STATGROUP_Tickables);
}

FName UCosmVesselSimulationSubsystem::AddRecord(
	UVesselDefinition* Definition,
	const FOrbitalElements& Elements,
	const FCosmBodyHandle& Body,
	const TArray<FCosmAntennaSpec>& Antennas,
	bool bStress,
	bool bDeepSpace)
{
	FCosmVesselRecord& Record = Records.AddDefaulted_GetRef();
	Record.Id = FName(*FString::Printf(TEXT("SAT_%06d"), NextId++));
	Record.Definition = Definition;
	Record.Elements = Elements;
	Record.Body = Body;
	Record.EpochSec = Elements.EpochTimeSec;
	Record.Antennas = Antennas;
	Record.bStress = bStress;
	Record.bDeepSpace = bDeepSpace;
	return Record.Id;
}

void UCosmVesselSimulationSubsystem::ClearStressRecords()
{
	for (int32 Index = Records.Num() - 1; Index >= 0; --Index)
	{
		if (!Records[Index].bStress)
		{
			continue;
		}
		DeactivateRecord(Records[Index]);
		Records.RemoveAtSwap(Index, 1, EAllowShrinking::No);
	}
	if (ACosmVesselSwarmRenderer* Renderer = SwarmRenderer.Get())
	{
		Renderer->ClearInstances();
	}
}

FCosmVesselRecord* UCosmVesselSimulationSubsystem::FindRecord(FName Id)
{
	return Records.FindByPredicate(
		[Id](const FCosmVesselRecord& Record) { return Record.Id == Id; });
}

void UCosmVesselSimulationSubsystem::UpdateOrbits(
	double UniverseTimeSec, bool bForce)
{
	if (!bForce && LastOrbitUpdateSec >= 0.0
		&& UniverseTimeSec - LastOrbitUpdateSec < OrbitUpdateIntervalSec)
	{
		return;
	}
	LastOrbitUpdateSec = UniverseTimeSec;

	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit)
	{
		return;
	}
	TArray<FCosmBodyInfo> BodyInfos;
	Orbit->GetAllBodies(BodyInfos);
	CachedBodies.Reset();
	for (const FCosmBodyInfo& Info : BodyInfos)
	{
		CachedBodies.Add(Info.Handle.Handle, Info);
	}

	for (FCosmVesselRecord& Record : Records)
	{
		if (AVessel* Actor = Record.ActiveActor.Get())
		{
			Record.PositionM = Actor->GetUniversePosMeters();
			Record.VelocityMps = Actor->GetUniverseVelMps();
			continue;
		}
		SolveRecord(Record, CachedBodies, UniverseTimeSec);
	}
}

void UCosmVesselSimulationSubsystem::SolveRecord(
	FCosmVesselRecord& Record,
	const TMap<uint32, FCosmBodyInfo>& Bodies,
	double UniverseTimeSec)
{
	if (!Record.Body.IsValid())
	{
		return;
	}
	const FCosmBodyInfo* Body = Bodies.Find(Record.Body.Handle);
	if (!Body || Body->GM <= 0.0)
	{
		return;
	}
	Record.EpochSec = UniverseTimeSec;
	CosmKepler::FOrbitalState State;
	if (!CosmKepler::SolveState(
		Record.Elements, Body->GM, UniverseTimeSec, State))
	{
		return;
	}
	Record.PositionM = Body->UniPosM + State.PosM;
	Record.VelocityMps = State.VelMps;
}

void UCosmVesselSimulationSubsystem::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	APawn* Viewer = PC ? PC->GetPawn() : nullptr;
	if (!Viewer)
	{
		return;
	}
	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	const double NowSec = Time ? Time->GetUniverseTime() : 0.0;
	UpdateOrbits(NowSec);

	UCosmOriginSubsystem* Origin =
		World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Origin)
	{
		return;
	}

	const double NowReal = FPlatformTime::Seconds();
	if (LastPromotionSec >= 0.0 && NowReal - LastPromotionSec < 0.25)
	{
		return;
	}
	LastPromotionSec = NowReal;
	const FVector ViewerUniM =
		Origin->ToUniverseM(Viewer->GetActorLocation());
	PromoteNearby(Viewer, 5000.0, 8);
	UpdateNearFieldRenderer(ViewerUniM, 50000.0);
}

void UCosmVesselSimulationSubsystem::UpdateNearFieldRenderer(
	const FVector& ViewerUniM, double RadiusM)
{
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!World || !Origin)
	{
		return;
	}
	ACosmVesselSwarmRenderer* Renderer = SwarmRenderer.Get();
	if (!Renderer)
	{
		Renderer = World->SpawnActor<ACosmVesselSwarmRenderer>();
		if (!Renderer)
		{
			return;
		}
		Renderer->Tags.Add(TEXT("CosmVesselSwarmRenderer"));
		SwarmRenderer = Renderer;
	}
	UStaticMesh* ProxyMesh = nullptr;
	FVector ProxyScale(1.0, 1.0, 1.0);
	for (const FCosmVesselRecord& Record : Records)
	{
		if (!IsValid(Record.Definition))
		{
			continue;
		}
		for (const FCosmVesselPartInstance& Instance : Record.Definition->Parts)
		{
			if (Instance.Part && !Instance.Part->Mesh.IsNull())
			{
				ProxyMesh = Instance.Part->Mesh.LoadSynchronous();
				if (ProxyMesh)
				{
					ProxyScale = Instance.Part->MeshScaleM;
					break;
				}
			}
		}
		if (ProxyMesh)
		{
			break;
		}
	}
	if (ProxyMesh)
	{
		Renderer->SetProxyMesh(ProxyMesh);
	}
	const double RadiusSq = RadiusM * RadiusM;
	TArray<FTransform> Transforms;
	constexpr int32 MaxNearInstances = 512;
	Transforms.Reserve(FMath::Min(Records.Num(), MaxNearInstances));
	for (const FCosmVesselRecord& Record : Records)
	{
		if (Transforms.Num() >= MaxNearInstances)
		{
			break;
		}
		if (Record.IsActive())
		{
			continue;
		}
		if (FVector::DistSquared(Record.PositionM, ViewerUniM) > RadiusSq)
		{
			continue;
		}
		const FVector WorldCm = Origin->ToWorldCm(Record.PositionM);
		Transforms.Emplace(FRotator::ZeroRotator, WorldCm, ProxyScale);
	}
	Renderer->UpdateInstances(Transforms);
}

void UCosmVesselSimulationSubsystem::PromoteNearby(
	APawn* Viewer, double RadiusM, int32 MaxActive)
{
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Viewer || !Origin)
	{
		return;
	}
	const FVector ViewerUniM = Origin->ToUniverseM(Viewer->GetActorLocation());
	const double RadiusSq = RadiusM * RadiusM;
	const double DemoteSq = RadiusSq * 2.25;

	int32 ActiveCount = 0;
	for (FCosmVesselRecord& Record : Records)
	{
		if (Record.ActiveActor.IsValid())
		{
			++ActiveCount;
			const double DistSq =
				FVector::DistSquared(Record.PositionM, ViewerUniM);
			if (DistSq > DemoteSq)
			{
				DeactivateRecord(Record);
				--ActiveCount;
			}
		}
	}
	if (ActiveCount >= MaxActive)
	{
		return;
	}
	for (FCosmVesselRecord& Record : Records)
	{
		if (ActiveCount >= MaxActive)
		{
			break;
		}
		if (Record.ActiveActor.IsValid())
		{
			continue;
		}
		if (FVector::DistSquared(Record.PositionM, ViewerUniM) > RadiusSq)
		{
			continue;
		}
		if (ActivateRecord(Record))
		{
			++ActiveCount;
		}
	}
}

AVessel* UCosmVesselSimulationSubsystem::ActivateRecord(FCosmVesselRecord& Record)
{
	UWorld* World = GetWorld();
	if (!World || !IsValid(Record.Definition))
	{
		return nullptr;
	}
	AVessel* Vessel = World->SpawnActorDeferred<AVessel>(
		AVessel::StaticClass(), FTransform::Identity, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Vessel)
	{
		return nullptr;
	}
	Vessel->SetVesselDefinition(Record.Definition);
	Vessel->FinishSpawning(FTransform::Identity);
	Vessel->Tags.Add(TEXT("CosmStressSatellite"));
	Vessel->Tags.Add(TEXT("CosmVesselRecordActor"));
	Vessel->InitializeInUniverse(Record.PositionM, Record.VelocityMps);
	if (!Vessel->ForceRailsStateAround(
		Record.Body, Record.PositionM, Record.VelocityMps))
	{
		Vessel->Destroy();
		return nullptr;
	}
	Record.ActiveActor = Vessel;
	return Vessel;
}

void UCosmVesselSimulationSubsystem::DeactivateRecord(FCosmVesselRecord& Record)
{
	AVessel* Vessel = Record.ActiveActor.Get();
	if (!Vessel)
	{
		return;
	}
	Record.PositionM = Vessel->GetUniversePosMeters();
	Record.VelocityMps = Vessel->GetUniverseVelMps();
	Record.ActiveActor.Reset();
	Vessel->Destroy();
}