#include "CosmVesselSimulationSubsystem.h"
#include "Performance/CosmLive.h"

#include "CosmSun.h"
#include "CosmSolarBatch.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselSwarmRenderer.h"
#include "Engine/StaticMesh.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Performance/CosmPerf.h"

namespace
{
	struct FSwarmPerfMetrics
	{
		CosmPerf::FCosmPerfMetricHandle RecordCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.record_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Vessel.Swarm"));
		CosmPerf::FCosmPerfMetricHandle ActiveActorCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.active_actor_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Vessel.Swarm"));
		CosmPerf::FCosmPerfMetricHandle TotalCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.total_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle RailsCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.rails_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle ManualCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.manual_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle SleepingCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.sleeping_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle PartCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.part_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle UpdateOrbitsMs = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.swarm_update_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Vessel.Swarm"));
		CosmPerf::FCosmPerfMetricHandle UpdateOrbitsCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.swarm_update_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel.Swarm"));
		CosmPerf::FCosmPerfMetricHandle PromotionMs = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.promotion_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Vessel.Swarm"));
		CosmPerf::FCosmPerfMetricHandle PromotionCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.promotion_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel.Swarm"));
		CosmPerf::FCosmPerfMetricHandle TinyProxyCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.tiny_proxy_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Vessel.Swarm"));
		CosmPerf::FCosmPerfMetricHandle RecordStorageBytes = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.record_storage_bytes"),
			ECosmPerfMetricType::Gauge, TEXT("bytes"), TEXT("Vessel.Swarm"));
		CosmPerf::FCosmPerfMetricHandle RendererMs = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.swarm_renderer_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Vessel.Swarm"));
		CosmPerf::FCosmPerfMetricHandle AddRecordCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.add_record_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel.Swarm"));
		CosmPerf::FCosmPerfMetricHandle ClearStressCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.clear_stress_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel.Swarm"));
	};

	FSwarmPerfMetrics& GetSwarmPerfMetrics()
	{
		static FSwarmPerfMetrics Metrics;
		return Metrics;
	}
}

void UCosmVesselSimulationSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Records.Empty();
	RecordById.Empty();
	CachedBodies.Empty();
	NextId = 1;
	LastOrbitUpdateSec = -1.0;
	LastPromotionSec = -1.0;
	LastCountMetricsSec = -1.0;
}

void UCosmVesselSimulationSubsystem::Deinitialize()
{
	for (FCosmVesselRecord& Record : Records)
	{
		DeactivateRecord(Record);
	}
	Records.Empty();
	RecordById.Empty();
	CachedBodies.Empty();
	if (ACosmVesselSwarmRenderer* Renderer = SwarmRenderer.Get())
	{
		Renderer->ClearInstances();
		Renderer->Destroy();
	}
	SwarmRenderer.Reset();
	TinyProxyIds.Empty();
	DetailedTransforms.Empty();
	TinyTransforms.Empty();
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
	RecordById.Add(Record.Id, Records.Num() - 1);
	Record.Definition = Definition;
	if (Definition) { Record.ElectricalBus.Configure(*Definition, 0, 1.0); }
	Record.Elements = Elements;
	Record.Body = Body;
	Record.EpochSec = Elements.EpochTimeSec;
	Record.Antennas = Antennas;
	Record.bStress = bStress;
	Record.bDeepSpace = bDeepSpace;
	++OrbitRevision;
	CosmPerf::AddCounter(GetSwarmPerfMetrics().AddRecordCount);
	CosmPerf::SetGauge(GetSwarmPerfMetrics().RecordCount, Records.Num());
	return Record.Id;
}

void UCosmVesselSimulationSubsystem::ClearStressRecords()
{
	const int32 OldCount = Records.Num();
	for (int32 Index = Records.Num() - 1; Index >= 0; --Index)
	{
		if (!Records[Index].bStress)
		{
			continue;
		}
		DeactivateRecord(Records[Index]);
		RecordById.Remove(Records[Index].Id);
		Records.RemoveAtSwap(Index, 1, EAllowShrinking::No);
		if (Records.IsValidIndex(Index)) { RecordById.FindChecked(Records[Index].Id) = Index; }
	}
	if (OldCount != Records.Num())
	{
		// A completed stress run must not pin the capacity of a 10k satellite fleet.
		Records.Shrink();
		RecordById.Compact();
		RecordById.Shrink();
		++OrbitRevision;
	}
	if (ACosmVesselSwarmRenderer* Renderer = SwarmRenderer.Get())
	{
		Renderer->ClearInstances();
	}
	ProxyPart.Reset();
	ProxyRevision = MAX_uint64;
	TinyProxyIds.Empty();
	DetailedTransforms.Empty();
	TinyTransforms.Empty();
	if (auto* Renderer = SwarmRenderer.Get()) { Renderer->SetProxyMesh(nullptr); }
	CosmPerf::SetGauge(GetSwarmPerfMetrics().TinyProxyCount, 0);
	CosmPerf::AddCounter(GetSwarmPerfMetrics().ClearStressCount);
	CosmPerf::SetGauge(GetSwarmPerfMetrics().RecordCount, Records.Num());
}

FCosmVesselRecord* UCosmVesselSimulationSubsystem::FindRecord(FName Id)
{
	const int32* Index = RecordById.Find(Id);
	return Index ? &Records[*Index] : nullptr;
}

const FCosmVesselRecord* UCosmVesselSimulationSubsystem::FindRecord(FName Id) const
{
	const int32* Index = RecordById.Find(Id);
	return Index ? &Records[*Index] : nullptr;
}

AVessel* UCosmVesselSimulationSubsystem::PromoteRecord(FName Id)
{
	FCosmVesselRecord* Record = FindRecord(Id);
	if (!Record)
	{
		return nullptr;
	}
	if (AVessel* Existing = Record->ActiveActor.Get())
	{
		return Existing;
	}
	return ActivateRecord(*Record);
}

bool UCosmVesselSimulationSubsystem::CanDemote(AVessel& Vessel) const
{
	return !Vessel.IsDocked() && Vessel.GetRcsRemainingSec() <= 0.0
		&& (!ShouldRetainActor.IsBound() || !ShouldRetainActor.Execute(Vessel));
}

bool UCosmVesselSimulationSubsystem::DemoteRecord(FName Id)
{
	FCosmVesselRecord* Record = FindRecord(Id);
	if (!Record || !Record->ActiveActor.IsValid() || !CanDemote(*Record->ActiveActor.Get()))
	{
		return false;
	}
	DeactivateRecord(*Record);
	return true;
}

bool UCosmVesselSimulationSubsystem::DemoteVessel(AVessel* Vessel)
{
	if (!Vessel || !CanDemote(*Vessel))
	{
		return false;
	}
	for (FCosmVesselRecord& Record : Records)
	{
		if (Record.ActiveActor.Get() == Vessel)
		{
			DeactivateRecord(Record);
			return true;
		}
	}
	return false;
}

void UCosmVesselSimulationSubsystem::UpdateOrbits(
	double UniverseTimeSec, bool bForce)
{
	COSM_LIVE(Fleet);
	if (!bForce && LastOrbitUpdateSec >= 0.0 && UniverseTimeSec >= LastOrbitUpdateSec
		&& UniverseTimeSec - LastOrbitUpdateSec < OrbitUpdateIntervalSec)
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
	LastOrbitUpdateSec = UniverseTimeSec;
	FCosmPerfDurationScope PerfScope(GetSwarmPerfMetrics().UpdateOrbitsMs);
	CosmPerf::AddCounter(GetSwarmPerfMetrics().UpdateOrbitsCount);
	TArray<FCosmBodyInfo> BodyInfos;
	Orbit->GetAllBodies(BodyInfos);
	CachedBodies.Reset();
	for (FCosmBodyInfo& Info : BodyInfos)
	{
		if (Info.UniverseTimeSec != UniverseTimeSec)
		{
			Orbit->GetBodyInfoAtTime(Info.Handle, UniverseTimeSec, Info);
		}
		CachedBodies.Add(Info.Handle.Handle, Info);
	}

	FCosmSolarBatch Solar(*Orbit, BodyInfos);
	Orbit->BeginEphemerisCache();
	for (FCosmVesselRecord& Record : Records)
	{
		if (AVessel* Actor = Record.ActiveActor.Get())
		{
			Record.PositionM = Actor->GetUniversePosMeters();
			Record.VelocityMps = Actor->GetUniverseVelMps();
			continue;
		}
		if (const FCosmBodyInfo* Body = CachedBodies.Find(Record.Body.Handle))
		{
			const double StartEpochSec = Record.EpochSec;
			const double ElapsedSec = FMath::Max(0.0, UniverseTimeSec - StartEpochSec);
			const FVector StartPosM = Record.PositionM;
			const FOrbitalElements StartElements = Record.Elements;
			const FCosmBodyHandle StartBody = Record.Body;
			if (!SolveRecord(Record, *Body, UniverseTimeSec, *Orbit) || !Record.ElectricalBus.IsInstalled()) { continue; }
			// Sample the coast conic, not a straight tangent: a long step on a
			// tangent leaves the orbit and can miss the planet's shadow entirely.
			Solar.Settle(Record.ElectricalBus, StartEpochSec, ElapsedSec, Record.RuntimeState.SasMode != 0,
				[&](double MidSec) -> FVector
				{
					FCosmBodyInfo ParentInfo;
					CosmKepler::FOrbitalState State;
					if (Orbit->GetBodyInfoAtTime(StartBody, MidSec, ParentInfo)
						&& CosmKepler::SolveState(StartElements, ParentInfo.GM, MidSec, State))
					{
						return ParentInfo.UniPosM + State.PosM;
					}
					return StartPosM;
				});
			Record.RuntimeState.Systems.ChargeEC = Record.ElectricalBus.ChargeEC;
			Record.RuntimeState.Systems.bPowerUnavailable = !Record.ElectricalBus.IsPowered();
		}
	}
	Orbit->EndEphemerisCache();
}

bool UCosmVesselSimulationSubsystem::SolveRecord(
	FCosmVesselRecord& Record,
	const FCosmBodyInfo& Body,
	double UniverseTimeSec, const UCosmOrbitSubsystem& Orbit)
{
	CosmKepler::FOrbitalState State;
	if (!CosmKepler::SolveState(
		Record.Elements, Body.GM, UniverseTimeSec, State))
	{
		return false;
	}
	if (Record.Definition && !Record.RuntimeState.Systems.ThermalParts.IsEmpty())
	{
		const FQuat Attitude = Record.RuntimeState.ActorRotation.Quaternion();
		FCosmVesselThermal::Coast(Record.RuntimeState.Systems, *Record.Definition,
			Record.RuntimeState.CurrentStage, UniverseTimeSec - Record.EpochSec, Record.RuntimeState.StageFuelKg,
			[&Orbit, &Record, &Attitude](double OffsetSec)
			{
				return FCosmThermalEnvironment::SampleOrbit(Orbit, Record.Body,
					Record.Elements, Attitude, Record.EpochSec + OffsetSec);
			});
		Record.RuntimeState.HeatTempK = Record.RuntimeState.Systems.HullTemperatureK;
		Record.RuntimeState.HeatFluxWm2 = 0.0;
	}
	Record.PositionM = Body.UniPosM + State.PosM;
	Record.VelocityMps = State.VelMps;
	Record.EpochSec = UniverseTimeSec;
	return true;
}

void UCosmVesselSimulationSubsystem::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const double NowReal = FPlatformTime::Seconds();
	CollectCountMetrics(World, NowReal);
	if (Records.IsEmpty())
	{
		return;
	}
	APlayerController* PC = World->GetFirstPlayerController();
	APawn* Viewer = PC ? PC->GetPawn() : nullptr;
	if (!Viewer)
	{
		return;
	}
	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	const double NowSec = Time ? Time->GetUniverseTime() : 0.0;
	UpdateOrbits(NowSec);
	if (Viewer == MapViewer.Get())
	{
		return;
	}

	UCosmOriginSubsystem* Origin =
		World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Origin)
	{
		return;
	}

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

void UCosmVesselSimulationSubsystem::SetMapViewer(APawn* InMapViewer)
{
	MapViewer = InMapViewer;
}

void UCosmVesselSimulationSubsystem::CollectCountMetrics(
	UWorld* World, double NowReal)
{
	if (!World || !CosmPerf::IsCapturing() || (LastCountMetricsSec >= 0.0
		&& NowReal - LastCountMetricsSec < 1.0))
	{
		return;
	}
	LastCountMetricsSec = NowReal;
	int32 Total = 0;
	int32 Rails = 0;
	int32 Manual = 0;
	int32 Sleeping = 0;
	int32 Parts = 0;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		++Total;
		if (It->IsOnRails())
		{
			++Rails;
		}
		else
		{
			++Manual;
		}
		if (It->IsLandedSleeping())
		{
			++Sleeping;
		}
		Parts += It->GetStats().PartCount;
	}
	int32 Active = 0;
	for (const FCosmVesselRecord& Record : Records)
	{
		if (Record.ActiveActor.IsValid())
		{
			++Active;
		}
	}
	FSwarmPerfMetrics& Metrics = GetSwarmPerfMetrics();
	CosmPerf::SetGauge(Metrics.TotalCount, Total);
	CosmPerf::SetGauge(Metrics.RailsCount, Rails);
	CosmPerf::SetGauge(Metrics.ManualCount, Manual);
	CosmPerf::SetGauge(Metrics.SleepingCount, Sleeping);
	CosmPerf::SetGauge(Metrics.PartCount, Parts);
	CosmPerf::SetGauge(Metrics.ActiveActorCount, Active);
	CosmPerf::SetGauge(Metrics.RecordCount, Records.Num());
	CosmPerf::SetGauge(Metrics.RecordStorageBytes, Records.GetAllocatedSize() + RecordById.GetAllocatedSize());
}

void UCosmVesselSimulationSubsystem::UpdateNearFieldRenderer(
	const FVector& ViewerUniM, double RadiusM)
{
	FCosmPerfDurationScope PerfScope(GetSwarmPerfMetrics().RendererMs);
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!World || !Origin)
	{
		return;
	}
	ACosmVesselSwarmRenderer* Renderer = SwarmRenderer.Get();
	constexpr int32 MaxNearInstances = 512;
	const double RadiusSq = RadiusM * RadiusM;
	struct FNearProxy { FVector WorldCm; FName Id; };
	TArray<FNearProxy, TInlineAllocator<32>> NearWorldCm;
	for (const FCosmVesselRecord& Record : Records)
	{
		if (!Record.IsActive() && FVector::DistSquared(Record.PositionM, ViewerUniM) <= RadiusSq)
		{
			NearWorldCm.Add({Origin->ToWorldCm(Record.PositionM), Record.Id});
			if (NearWorldCm.Num() == MaxNearInstances)
			{
				break;
			}
		}
	}
	if (NearWorldCm.IsEmpty())
	{
		TinyProxyIds.Reset();
		CosmPerf::SetGauge(GetSwarmPerfMetrics().TinyProxyCount, 0);
		if (Renderer)
		{
			Renderer->ClearInstances();
		}
		return;
	}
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
	if (ProxyRevision != OrbitRevision)
	{
		ProxyRevision = OrbitRevision;
		ProxyPart.Reset();
		TSet<const UVesselDefinition*> Checked;
		for (const FCosmVesselRecord& Record : Records)
		{
			if (!IsValid(Record.Definition) || Checked.Contains(Record.Definition)) { continue; }
			Checked.Add(Record.Definition);
			for (const FCosmVesselPartInstance& Mount : Record.Definition->Parts)
			{
				if (Mount.Part && !Mount.Part->Visual.Mesh.IsNull())
				{
					ProxyPart = Mount.Part;
					break;
				}
			}
			if (ProxyPart.IsValid()) { break; }
		}
	}
	// Preserve the existing shared representative mesh. For a distant swarm
	// there is no need to load a full craft mesh from disk.
	UPartDefinition* Part = ProxyPart.Get();
	UStaticMesh* ProxyMesh = Part ? Part->Visual.Mesh.Get() : nullptr;
	const FVector Scale = Part ? Part->GetVisualScaleM() : FVector::OneVector;
	FVector CameraCm = FVector::ZeroVector, Forward = FVector::ZeroVector;
	double FocalPx = 0.0;
	if (APlayerController* PC = World->GetFirstPlayerController())
	{
		const auto* Manager = PC->PlayerCameraManager.Get();
		if (Manager && !Manager->IsOrthographic() && Manager->GetFOVAngle() > 0.0f)
		{
			int32 Width, Height;
			PC->GetViewportSize(Width, Height);
			CameraCm = Manager->GetCameraLocation();
			Forward = Manager->GetCameraRotation().Vector();
			FocalPx = Width * 0.5 / FMath::Tan(FMath::DegreesToRadians(Manager->GetFOVAngle() * 0.5));
		}
	}
	const auto BoundsFor = [Part, Scale](UStaticMesh* Mesh)
	{
		if (Mesh) { return Mesh->GetBounds().BoxExtent * Scale.GetAbs(); }
		const FVector Basic = Scale.GetAbs() * 50.0;
		return Part ? Basic.ComponentMax(Part->Physics.GetProxyExtentM() * 100.0) : Basic;
	};
	FVector ExtentCm = BoundsFor(ProxyMesh);
	DetailedTransforms.Reset();
	TinyTransforms.Reset();
	TSet<FName> NextTiny;
	for (const FNearProxy& Near : NearWorldCm)
	{
		const double DepthCm = FVector::DotProduct(Near.WorldCm - CameraCm, Forward);
		const bool bWasTiny = TinyProxyIds.Contains(Near.Id);
		if (ACosmVesselSwarmRenderer::UseTinyProxy(2.0 * ExtentCm.Size(), DepthCm, FocalPx, bWasTiny))
		{
			NextTiny.Add(Near.Id);
			TinyTransforms.Emplace(FRotator::ZeroRotator, Near.WorldCm, ExtentCm / 50.0);
		}
		else
		{
			if (!ProxyMesh && Part && DetailedTransforms.IsEmpty())
			{
				ProxyMesh = Part->Visual.Mesh.LoadSynchronous();
				ExtentCm = BoundsFor(ProxyMesh);
			}
			DetailedTransforms.Emplace(FRotator::ZeroRotator, Near.WorldCm, ProxyMesh ? Scale : FVector::OneVector);
		}
	}
	TinyProxyIds = MoveTemp(NextTiny);
	CosmPerf::SetGauge(GetSwarmPerfMetrics().TinyProxyCount, TinyProxyIds.Num());
	Renderer->SetProxyMesh(ProxyMesh);
	Renderer->UpdateInstances(DetailedTransforms, TinyTransforms);
}

void UCosmVesselSimulationSubsystem::PromoteNearby(
	APawn* Viewer, double RadiusM, int32 MaxActive)
{
	FCosmPerfDurationScope PerfScope(GetSwarmPerfMetrics().PromotionMs);
	CosmPerf::AddCounter(GetSwarmPerfMetrics().PromotionCount);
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
			// Never demote the currently possessed satellite just because the
			// controlled vessel is far from the viewer/LOD centre.
			if (Record.ActiveActor.Get() == Viewer)
			{
				continue;
			}
			const double DistSq =
				FVector::DistSquared(Record.PositionM, ViewerUniM);
			if (DistSq > DemoteSq && CanDemote(*Record.ActiveActor.Get()))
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
	const UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	const UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	FCosmBodyInfo Parent;
	if (!Time || !Orbit || !Orbit->GetBodyInfoAtTime(Record.Body, Time->GetUniverseTime(), Parent)
		|| !SolveRecord(Record, Parent, Time->GetUniverseTime(), *Orbit))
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
	if (Record.bStress)
	{
		Vessel->Tags.Add(TEXT("CosmStressSatellite"));
	}
	Vessel->Tags.Add(TEXT("CosmVesselRecordActor"));
	Vessel->InitializeInUniverse(Record.PositionM, Record.VelocityMps);
	if (!Vessel->ForceRailsStateAround(
		Record.Body, Record.PositionM, Record.VelocityMps))
	{
		Vessel->Destroy();
		return nullptr;
	}
	if (!Record.RuntimeState.StageFuelKg.IsEmpty())
	{
		Vessel->ApplyRuntimeState(Record.RuntimeState);
	}
	else
	{
		Vessel->RestoreSystemsState(Record.RuntimeState.Systems);
	}
	Record.ActiveActor = Vessel;
	++OrbitRevision;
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
	Record.RuntimeState = Vessel->CaptureRuntimeState();
	const bool bRebuildAntennas = Record.Definition != Vessel->VesselDefinition || Record.RuntimeState.CurrentStage > 0;
	Record.Definition = Vessel->VesselDefinition;
	Record.ElectricalBus = Vessel->GetElectricalBus();
	if (bRebuildAntennas && Record.Definition)
	{
		Record.Antennas.Reset();
		for (const auto& Mount : Record.Definition->Parts)
		{
			if (Mount.Stage >= Record.RuntimeState.CurrentStage && Mount.Part && Mount.Part->HasAntenna())
			{
				Record.Antennas.Add(Mount.Part->Antenna);
			}
		}
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (Orbit && Time)
	{
		const double NowSec = Time->GetUniverseTime();
		const FCosmBodyHandle Body = Vessel->GetVelocityReferenceBody();
		FCosmBodyInfo Info;
		if (Orbit->GetBodyInfoAtTime(Body, NowSec, Info) && Info.GM > 0.0)
		{
			FOrbitalElements Elements;
			if (CosmKepler::StateToElements(
				Record.PositionM - Info.UniPosM,
				Record.VelocityMps,
				Info.GM, NowSec, Elements))
			{
				Record.Elements = Elements;
				Record.Body = Body;
				Record.EpochSec = NowSec;
			}
		}
	}
	Record.ActiveActor.Reset();
	++OrbitRevision;
	Vessel->Destroy();
}
