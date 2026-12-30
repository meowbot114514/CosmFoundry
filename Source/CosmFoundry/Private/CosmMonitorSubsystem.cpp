#include "CosmMonitorSubsystem.h"
#include "CosmDebris.h"
#include "CosmEvaCharacter.h"
#include "CosmOriginSubsystem.h"
#include "CosmCareerSubsystem.h"
#include "CosmTerrainLODComponent.h"
#include "CosmPlanetActor.h"
#include "Async/TaskGraphInterfaces.h"
#include "RenderTimer.h"
#include "Stats/StatsData.h"
#include "GPUProfiler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmosEventBus.h"
#include "CosmPlayerController.h"
#include "CosmSignalSubsystem.h"
#include "CosmTelemetrySubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselSimulationSubsystem.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"
#include "UObject/UObjectHash.h"
#include "SCosmMonitor.h"

bool UCosmMonitorSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{
	return Type == EWorldType::Game || Type == EWorldType::PIE;
}

TStatId UCosmMonitorSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmMonitorSubsystem, STATGROUP_Tickables);
}

void UCosmMonitorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UCosmosEventBusSubsystem>()->OnAnyEvent.AddDynamic(this, &UCosmMonitorSubsystem::Observe);
	Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Telemetry"));
	bStream = FParse::Param(FCommandLine::Get(), TEXT("CosmStream"));
	bGpuRequested = FParse::Param(FCommandLine::Get(), TEXT("CosmMonitorGPU"));
	bBenchmark = FParse::Param(FCommandLine::Get(),TEXT("CosmIsolatedPerf"));
	Runtime.Load(CosmObjectives::Examples(), Message);
	Reload();
}

void UCosmMonitorSubsystem::OnWorldEndPlay(UWorld& InWorld)
{
	if (auto* GI = InWorld.GetGameInstance())
	{
		GI->GetSubsystem<UCosmObjectiveTravel>()->Pending = Runtime.Snapshot(InWorld.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime());
	}
	Super::OnWorldEndPlay(InWorld);
}

void UCosmMonitorSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (auto* GI = InWorld.GetGameInstance())
	{
		auto& Saved = GI->GetSubsystem<UCosmObjectiveTravel>()->Pending;
		if (!Saved.IsEmpty()) { RestoreObjectives(Saved,InWorld.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime()); }
		Saved.Reset();
	}
}

void UCosmMonitorSubsystem::RestoreObjectives(const TArray<FCosmObjectiveProgress>& Saved, double Now)
{
	Runtime.Resume(Saved,Now);
	bRestored = true;
	Selected = 0;
	for (int32 I=0; I<Runtime.Tasks.Num(); ++I)
	{
		if (Runtime.Tasks[I].Status == CosmObjectives::EStatus::Running) { Selected = I; SetLive(true); break; }
	}
}

void UCosmMonitorSubsystem::Deinitialize()
{
	if (auto* Bus = GetWorld()->GetSubsystem<UCosmosEventBusSubsystem>()) { Bus->OnAnyEvent.RemoveAll(this); }
	Objects(false);
	if (Panel) { Toggle(); }
	if (IsRecording()) { Record(); }
	SetLive(false);
	if (Write.IsValid()) { Write.Wait(); CosmLive::Consume(WriteTrace,TEXT("Closed")); }
	Super::Deinitialize();
}

static TAutoConsoleVariable<int32> GMonitorTarget(TEXT("cosm.Monitor.TargetFPS"), 60,
	TEXT("Frame budget for monitoring only (10..360 FPS)."));
static TAutoConsoleVariable<int32> GMonitorHitch(TEXT("cosm.Monitor.HitchMs"), 50,
	TEXT("Stall threshold in ms, at least the frame budget."));

namespace
{
	/** Reset the S14 flight telemetry fields to safe defaults (no controller / no snapshot). */
	void ResetTelemetryFields(FCosmMonitorSample& V)
	{
		V.bTelemetryValid = false;
		V.TaskKind = TEXT("MANUAL");
		V.TaskPhase.Reset();
		V.NextEvent.Reset();
		V.NavTarget.Reset();
		V.AutopilotProgram = TEXT("MANUAL CONTROL");
		V.AutopilotPhase.Reset();
		V.bAutopilotOwns = false;
		V.bHasAttitude = false;
		V.AutopilotAttitudeErrorDeg = -1.0;
		V.AutopilotCommandThrottle = -1.0;
		V.AutopilotActualThrottle = 0.0;
		V.Alarms.Reset();
		V.RecentEvents.Reset();
		V.VizPanelsOpen = 0;
		V.bVizHubOpen = false;
		V.VizPanelsText.Reset();
		V.VizSnapshotMs = 0.0;
		V.VizPaintMs = 0.0;
		V.bTelemetryExportOn = true;
		V.ExportFile.Reset();
		V.ExportedSamples = 0;
		V.ExportedEvents = 0;
		V.TelemetryRotations = 0;
		V.TelemetryRingSamples = 0;
		V.TelemetryRingEvents = 0;
		V.ChargeEC = 0.0;
		V.ChargeCapacityEC = 0.0;
		V.NetPowerECPerSec = 0.0;
		V.HeatTempK = 300.0;
		V.HeatLimitK = 1500.0;
		V.HeatShieldCoverage = 0.0;
		V.CriticalPartId = NAME_None;
		V.AblatorRemaining01 = 0.0;
		V.CriticalShieldProtection01 = 0.0;
		V.MaxJointUtilization = 0.0;
		V.TotalDeltaVMps = 0.0;
		V.CurrentStageDeltaVMps = 0.0;
	}
}

void UCosmMonitorSubsystem::ResetWindow()
{
	Pending = {};
	Pending.BudgetMs = 1000.0 / FMath::Clamp(GMonitorTarget.GetValueOnGameThread(), 10, 360);
	Pending.HitchMs = FMath::Max(Pending.BudgetMs, double(FMath::Clamp(GMonitorHitch.GetValueOnGameThread(), 1, 60000)));
	FMemory::Memzero(WorstModules);
}

void UCosmMonitorSubsystem::SetLive(bool bActive)
{
	if (bActive == bLive) { return; }
	bLive = bActive;
	if (bLive)
	{
		UE_LOG(LogTemp, Display, TEXT("CosmMonitor: live pid=%u"), FPlatformProcess::GetCurrentProcessId());
		CosmLive::Attach();
		CosmLive::ReadTotals(Previous);
		FMemory::Memcpy(PriorTick, Previous, sizeof(Previous));
		ResetWindow();
		View = FCosmMonitorSample();
		MemoryHistory.Reset();
		LastWall = 0;
		BucketFrames = 0;
		History.Reset();
		Frames.Reset();
		NextPublish = 0;
	}
	else { CosmLive::Detach(); }
}

void UCosmMonitorSubsystem::Observe(const FCosmosEvent& Event)
{
	if (bLive) { Runtime.Event(Event.EventName.ToString()); }
}

void UCosmMonitorSubsystem::Reload()
{
	const FString Path = FPaths::ProjectSavedDir() / TEXT("Missions/missions.json");
	FString Data;
	if (FParse::Param(FCommandLine::Get(),TEXT("CosmStockMissions")) || !FPaths::FileExists(Path)) { Data = CosmObjectives::Examples(); }
	else if (IFileManager::Get().FileSize(*Path)>262144 || !FFileHelper::LoadFileToString(Data,*Path))
	{
		Message = TEXT("Mission file unreadable or exceeds 256 KiB");
		return;
	}
	if (Runtime.Load(Data, Message))
	{
		Selected = 0;
		Message = FString::Printf(TEXT("%d missions ready"),Runtime.Tasks.Num());
	}
	else { UE_LOG(LogTemp, Warning, TEXT("Monitor: %s"),*Message); }
}

void UCosmMonitorSubsystem::Run(int32 I)
{
	if (!Runtime.Tasks.IsValidIndex(I)) { return; }
	Selected = I;
	if (Runtime.Tasks[I].Status == CosmObjectives::EStatus::Running) { Runtime.Cancel(I); }
	else
	{
		const double Now = GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		if (Runtime.Tasks[I].bDockingPair)
		{
			if (!BindDockingPair(I, Now)) { return; }
		}
		else { Runtime.Start(I, Now); }
		SetLive(true);
	}
	Message = Runtime.Tasks[I].Detail();
}

bool UCosmMonitorSubsystem::IsRecording() const
{
	return !CaptureId.IsEmpty() && CosmPerf::IsRunning() && CosmPerf::GetRunId() == CaptureId;
}

void UCosmMonitorSubsystem::Record()
{
	if (IsRecording())
	{
		CosmPerf::EndRun();
		FString Error;
		Message = CosmPerf::Export(FString(),Error) ? TEXT("Exported / Live / ") + CaptureId : Error;
		CaptureId.Reset();
		return;
	}
	if (CosmPerf::IsRunning()) { Message = TEXT("Another benchmark owns the recorder"); return; }
	FCosmPerfRunMetadata Meta;
	Meta.ScenarioId = TEXT("Live");
	Meta.RunId = FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S-")) + FGuid::NewGuid().ToString().Left(6);
	Meta.MapOrWorld = GetWorld()->GetName();
	Meta.Mode = ECosmPerfMode::Trace;
	if (CosmPerf::BeginRun(Meta)) { CaptureId = Meta.RunId; Message = TEXT("Recording  /  Stop to export"); }
}

void UCosmMonitorSubsystem::FlushTelemetryExport()
{
	UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(this);
	if (!Telemetry)
	{
		Message = TEXT("Telemetry subsystem unavailable");
		return;
	}
	Telemetry->FlushExports();
	Message = FString::Printf(TEXT("Flushed telemetry export  %lld samples / %lld events"),
		Telemetry->GetExportedSampleRows(), Telemetry->GetExportedEventRows());
}

void UCosmMonitorSubsystem::ToggleVisualizationHub()
{
	if (UWorld* World = GetWorld())
	{
		if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
		{
			PC->ToggleVisualizationHub();
		}
	}
}

void UCosmMonitorSubsystem::FillTelemetryView(ACosmPlayerController& Controller, UWorld& World,
	FCosmMonitorSample& Sample, TMap<FString,double>& Metrics)
{
	ResetTelemetryFields(Sample);
	UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(&Controller);
	if (!Telemetry)
	{
		return;
	}
	const FCosmVisualizationSnapshot& Snap = Telemetry->GetSnapshot(Controller);
	Sample.bTelemetryValid = Snap.bValid;
	Sample.TaskKind = Snap.Nav.TaskKind.IsEmpty() ? FString(TEXT("MANUAL")) : Snap.Nav.TaskKind;
	Sample.TaskPhase = Snap.Nav.PhaseText;
	Sample.NextEvent = Snap.Nav.NextEventText;
	Sample.NavTarget = Snap.Nav.NavTargetText;
	Sample.AutopilotProgram = Snap.Autopilot.ProgramName.IsEmpty()
		? FString(TEXT("MANUAL CONTROL")) : Snap.Autopilot.ProgramName;
	Sample.AutopilotPhase = Snap.Autopilot.PhaseText;
	Sample.bAutopilotOwns = Snap.Autopilot.bOwnsControls;
	Sample.bHasAttitude = Snap.Autopilot.bHasAttitude;
	Sample.AutopilotAttitudeErrorDeg = Snap.Autopilot.bHasAttitude ? Snap.Autopilot.AttitudeErrorDeg : -1.0;
	Sample.AutopilotCommandThrottle = Snap.Autopilot.CommandThrottle;
	Sample.AutopilotActualThrottle = Snap.Autopilot.ActualThrottle;
	Sample.Alarms = Snap.Vessel.Alarms;
	Sample.ChargeEC = Snap.Vessel.ChargeEC;
	Sample.ChargeCapacityEC = Snap.Vessel.ChargeCapacityEC;
	Sample.NetPowerECPerSec = Snap.Vessel.NetPowerECPerSec;
	Sample.HeatTempK = Snap.Vessel.HeatTempK;
	Sample.HeatLimitK = Snap.Vessel.HeatLimitK;
	Sample.HeatShieldCoverage = Snap.Vessel.HeatShieldCoverage;
	Sample.CriticalPartId = Snap.Vessel.CriticalPartId;
	Sample.AblatorRemaining01 = Snap.Vessel.AblatorRemaining01;
	Sample.CriticalShieldProtection01 = Snap.Vessel.CriticalShieldProtection01;
	Sample.MaxJointUtilization = Snap.Vessel.MaxJointUtilization;
	Sample.TotalDeltaVMps = Snap.Vessel.TotalDeltaVMps;
	Sample.CurrentStageDeltaVMps = Snap.Vessel.CurrentStageDeltaVMps;

	if (Snap.Vessel.bValid)
	{
		Metrics.Add(TEXT("charge_cap_ec"), Snap.Vessel.ChargeCapacityEC);
		Metrics.Add(TEXT("net_ec_per_s"), Snap.Vessel.NetPowerECPerSec);
		Metrics.Add(TEXT("heat_k"), Snap.Vessel.HeatTempK);
		Metrics.Add(TEXT("heat_limit_k"), Snap.Vessel.HeatLimitK);
		Metrics.Add(TEXT("ablator_remaining_01"), Snap.Vessel.AblatorRemaining01);
		Metrics.Add(TEXT("critical_shield_protection_01"), Snap.Vessel.CriticalShieldProtection01);
		Metrics.Add(TEXT("joint_utilization"), Snap.Vessel.MaxJointUtilization);
		Metrics.Add(TEXT("total_dv_mps"), Snap.Vessel.TotalDeltaVMps);
		Metrics.Add(TEXT("current_stage_dv_mps"), Snap.Vessel.CurrentStageDeltaVMps);
	}
	if (Snap.Autopilot.bHasAttitude)
	{
		Metrics.Add(TEXT("attitude_error_deg"), Snap.Autopilot.AttitudeErrorDeg);
	}

	// Visualization windows state lives on the controller.
	Sample.VizPanelsOpen = Controller.GetOpenVisualizationPanelCount();
	Sample.bVizHubOpen = Controller.IsVisualizationHubOpen();
	TArray<FString> OpenNames;
	for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
	{
		const ECosmVizPanel VizPanel = static_cast<ECosmVizPanel>(I);
		if (Controller.IsVisualizationPanelOpen(VizPanel))
		{
			OpenNames.Add(CosmVizPanelShortName(VizPanel));
		}
	}
	Sample.VizPanelsText = OpenNames.IsEmpty() ? FString(TEXT("none")) : FString::Join(OpenNames, TEXT(" "));
	Sample.VizSnapshotMs = Telemetry->GetLastSnapshotMs();
	Sample.VizPaintMs = Telemetry->GetLastPaintMs();
	Sample.bTelemetryExportOn = Telemetry->IsAutoExportEnabled();
	Sample.ExportFile = FPaths::GetCleanFilename(Telemetry->GetSampleLogPath());
	Sample.ExportedSamples = Telemetry->GetExportedSampleRows();
	Sample.ExportedEvents = Telemetry->GetExportedEventRows();
	Sample.TelemetryRotations = Telemetry->GetRotationIndex();
	const TArray<FCosmTelemetryEvent>& Events = Telemetry->GetEvents();
	Sample.TelemetryRingEvents = Events.Num();
	if (const AVessel* Ship = Controller.GetVizVessel())
	{
		Sample.TelemetryRingSamples = Telemetry->GetSampleCount(Ship->GetPersistentId());
	}
	const int32 EventStart = FMath::Max(0, Events.Num() - 3);
	for (int32 I = EventStart; I < Events.Num(); ++I)
	{
		FCosmMonitorEvent Row;
		Row.EpochSec = Events[I].EpochSec;
		Row.Kind = Events[I].KindText;
		Row.Vessel = Events[I].VesselName;
		Row.Detail = Events[I].Detail;
		Row.bWarning = Events[I].bWarning;
		Sample.RecentEvents.Add(MoveTemp(Row));
	}

	Metrics.Add(TEXT("viz_panels_open"), Sample.VizPanelsOpen);
	Metrics.Add(TEXT("viz_hub_open"), Sample.bVizHubOpen ? 1.0 : 0.0);
	Metrics.Add(TEXT("viz_snapshot_ms"), Sample.VizSnapshotMs);
	Metrics.Add(TEXT("viz_paint_ms"), Sample.VizPaintMs);
	Metrics.Add(TEXT("auto_export"), Sample.bTelemetryExportOn ? 1.0 : 0.0);
	Metrics.Add(TEXT("telemetry_samples"), double(Sample.ExportedSamples));
	Metrics.Add(TEXT("telemetry_events"), double(Sample.ExportedEvents));
	Metrics.Add(TEXT("telemetry_rotations"), Sample.TelemetryRotations);
	Metrics.Add(TEXT("telemetry_ring_samples"), Sample.TelemetryRingSamples);
	Metrics.Add(TEXT("telemetry_ring_events"), Sample.TelemetryRingEvents);
}

void UCosmMonitorSubsystem::Toggle()
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (Panel)
	{
		if (Viewport) { Viewport->RemoveViewportWidgetContent(Panel.ToSharedRef()); }
		Panel.Reset();
		MonitorContent.Reset();
		bFrozen = false;
		return;
	}
	if (!Viewport) { return; }
	const TSharedRef<SCosmMonitor> MonitorWidget = SNew(SCosmMonitor).Monitor(this);
	MonitorContent = MonitorWidget;
	Panel = SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(FMargin(0,0,16,0))
		.Visibility(EVisibility::SelfHitTestInvisible)[ MonitorWidget ];
	Viewport->AddViewportWidgetContent(Panel.ToSharedRef(), 280);
	SetLive(true);
}

bool UCosmMonitorSubsystem::IsCursorOverPanel() const
{
	if (!MonitorContent.IsValid() || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	const FGeometry& Geometry = MonitorContent->GetCachedGeometry();
	return Geometry.GetAbsoluteSize().X > 0.0f
		&& Geometry.IsUnderLocation(FSlateApplication::Get().GetCursorPos());
}

void UCosmMonitorSubsystem::Tick(float DeltaSeconds)
{
	const double Wall = FPlatformTime::Seconds();
	UWorld* World = GetWorld();
	if (bInitial)
	{
		bInitial = false;
		if (FParse::Param(FCommandLine::Get(),TEXT("CosmMonitorObjects"))) { Objects(true); }
		if (FParse::Param(FCommandLine::Get(),TEXT("CosmMonitor"))) { bWantPanel = true; }
		if (FParse::Param(FCommandLine::Get(),TEXT("CosmMonitorRecord"))) { Record(); }
		if (!bRestored && FParse::Param(FCommandLine::Get(),TEXT("CosmMissions")))
		{
			for (int32 I=0; I<Runtime.Tasks.Num(); ++I) { if (!Runtime.Tasks[I].bDockingPair && Runtime.Tasks[I].RequiresId.IsEmpty()) { Run(I); } }
		}
	}
	// The panel needs a viewport, which does not exist on the first tick; a one-shot
	// toggle at startup therefore failed silently and the -CosmMonitor switch did
	// nothing. Keep trying until it takes.
	if (bWantPanel && !Panel.IsValid())
	{
		Toggle();
		if (Panel.IsValid()) { bWantPanel = false; }
	}
	if (bGpuRequested && Wall >= NextGpu && World->GetFirstPlayerController())
	{
		// GPU groups are registered after the first rendered frames.
		if (NextGpu == 0) { NextGpu = Wall + 2; }
		else
		{
			bGpuRequested = false;
			World->GetFirstPlayerController()->ConsoleCommand(TEXT("stat gpu"),true);
		}
	}
	if (!bBenchmark && Wall >= NextProbe)
	{
		NextProbe = Wall+1;
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*(Directory / TEXT("viewer.pulse")));
		bRemote = FMath::Abs((FDateTime::UtcNow()-Stamp).GetTotalSeconds()) < 5;
	}
	const bool bRunning = Runtime.Tasks.ContainsByPredicate([](const CosmObjectives::FTask& T)
		{ return T.Status == CosmObjectives::EStatus::Running; });
	SetLive(bObjects || Panel.IsValid() || bStream || bRemote || bRunning || IsRecording());
	if (!bLive) { return; }

	if (LastWall > 0 && Wall > LastWall)
	{
		const double Ms = (Wall-LastWall)*1000.;
		Frames.Add(Ms);
		LongFrames.Add(Ms);
		if (Ms > Pending.WorstMs)
		{
			double Totals[CosmLive::Count];
			CosmLive::ReadTotals(Totals);
			for (int32 I=0; I<CosmLive::Count; ++I) { WorstModules[I] = Totals[I]-PriorTick[I]; }
		}
		Pending.Add(Ms, GFrameCounter);
		if (CosmPerf::IsCapturing())
		{
			static const auto WallMetric = CosmPerf::RegisterMetric(TEXT("cosm.live.wall_ms"),
				ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Live"));
			static const auto HitchMetric = CosmPerf::RegisterMetric(TEXT("cosm.live.hitches"),
				ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Live"));
			CosmPerf::RecordDuration(WallMetric, Ms);
			if (Ms >= Pending.HitchMs) { CosmPerf::AddCounter(HitchMetric, 1); }
		}
	}
	CosmLive::ReadTotals(PriorTick);
	LastWall = Wall;
	++BucketFrames;
	const bool bRefresh = Wall >= NextPublish;
	if (!bRefresh && !bRunning) { return; }
	COSM_LIVE(Objectives);
	auto* Clock = World->GetSubsystem<UCosmTimeSubsystem>();
	auto* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController());
	// A missing clock or controller is not a reason to publish nothing: a title
	// screen, a loading world or a menu has neither, and returning here left the
	// monitor looking disconnected (no file, no epoch) exactly when a viewer
	// starts up. Everything below the guard is optional.
	const double Now = Clock ? Clock->GetUniverseTime() : 0.0;
	TMap<FString,double> M;
	if (!PC || !Clock)
	{
		M.Add(TEXT("warp"), 0.0);
		M.Add(TEXT("no_controller"), 1.0);
		View.Epoch = Now;
		View.Metrics = MoveTemp(M);
		View.Career = TEXT("Sandbox");
		View.Vessel = TEXT("Observer");
		View.Soi = TEXT("-");
		ResetTelemetryFields(View);
		NextPublish = Wall + 0.5;
		Publish();
		return;
	}
	M.Add(TEXT("map"),PC->IsMapMode());
	M.Add(TEXT("eva"),PC->GetEvaVessel()!=nullptr);
	M.Add(TEXT("warp"),Clock->GetEffectiveWarpRate());
	FString Craft = TEXT("Observer");
	FString Soi = TEXT("-");
	AVessel* Ship = Cast<AVessel>(PC->GetPawn());
	if (!Ship) { Ship = PC->GetEvaVessel(); }
	// On foot there is no vessel to take a reference body from, so read the body
	// the astronaut is standing on. Without this the SOI field is blank for most
	// of a surface session, which is exactly when it is most useful.
	if (!Ship)
	{
		if (const ACosmEvaCharacter* Walker = Cast<ACosmEvaCharacter>(PC->GetPawn()))
		{
			if (const ACosmPlanetActor* Planet = Walker->GetSurfacePlanet())
			{
				if (UCosmOrbitSubsystem* WalkOrbit = World->GetSubsystem<UCosmOrbitSubsystem>())
				{
					FCosmBodyInfo WalkInfo;
					if (WalkOrbit->GetBodyInfo(
						WalkOrbit->FindSOIBody(Planet->GetUniversePosMeters()), WalkInfo))
					{
						Soi = WalkInfo.Name.ToString();
						M.Add(TEXT("on_foot"), 1);
						M.Add(TEXT("soi_radius_m"), WalkInfo.SOIRadiusM);
						M.Add(TEXT("body_rotation_s"), WalkInfo.RotationPeriodSec);
					}
				}
			}
		}
	}
	// Any other pawn (map view, anchored camera, spectator) still has a position, and
	// the body it is closest to inside their SOIs is what the panel should name.
	if (Soi == TEXT("-"))
	{
		if (UCosmOrbitSubsystem* EyeballOrbit = World->GetSubsystem<UCosmOrbitSubsystem>())
		{
			if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
			{
				const AActor* Focus = Origin->GetFocusActor();
				const FVector EyeWorldCm = Focus
					? Focus->GetActorLocation()
					: (PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : FVector::ZeroVector);
				FCosmBodyInfo EyeInfo;
				if (EyeballOrbit->GetBodyInfo(
					EyeballOrbit->FindSOIBody(Origin->ToUniverseM(EyeWorldCm)), EyeInfo))
				{
					Soi = EyeInfo.Name.ToString();
					M.Add(TEXT("soi_radius_m"), EyeInfo.SOIRadiusM);
					M.Add(TEXT("body_rotation_s"), EyeInfo.RotationPeriodSec);
				}
			}
		}
	}
	if (Ship)
	{
		Craft = Ship->GetName();
		M.Add(TEXT("stage"), Ship->GetCurrentStage());
		M.Add(TEXT("charge_ec"), Ship->GetChargeEC());
		M.Add(TEXT("fuel_kg"), Ship->GetFuelKg());
		M.Add(TEXT("throttle"), Ship->GetThrottle());
		M.Add(TEXT("rails"), Ship->IsOnRails());
		M.Add(TEXT("landed"), Ship->IsLandedSleeping());
		const auto Body = Ship->GetVelocityReferenceBody();
		FCosmBodyInfo Info;
		FVector P,V;
		if (World->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Body,Info) && Ship->GetBodyRelativeState(Body,P,V))
		{
			Soi = Info.Name.ToString();
			// The conic parent is only re-rooted when the craft is put on rails, so
			// while it flies off rails (which is also when warp is capped at 4x) the
			// name above can lag behind the body that actually contains it. Report the
			// geometric SOI as well, so "inside Ceria but showing Foundry-1" is
			// visible instead of being inferred.
			if (UCosmOrbitSubsystem* GeoOrbit = World->GetSubsystem<UCosmOrbitSubsystem>())
			{
				const FCosmBodyHandle GeoBody = GeoOrbit->FindSOIBody(Ship->GetUniversePosMeters());
				FCosmBodyInfo GeoInfo;
				if (GeoOrbit->GetBodyInfo(GeoBody, GeoInfo))
				{
					M.Add(TEXT("soi_geometric"), GeoInfo.Name == Info.Name ? 1 : 0);
					if (GeoInfo.Name != Info.Name)
					{
						Soi = FString::Printf(TEXT("%s (conic %s)"),
							*GeoInfo.Name.ToString(), *Info.Name.ToString());
					}
				}
			}
			M.Add(TEXT("altitude_m"), P.Size()-Info.SurfaceRadiusM);
			M.Add(TEXT("speed_mps"), V.Size());
			// Surface-relative speed is what the ground actually sees; the
			// body-relative one carries omega x r on a rotating planet.
			const FVector Spin = Ship->GetBodyAngularVelocityRadPerSec();
			const FVector SurfaceVel = Spin.SizeSquared() > 0.0
				? FVector::CrossProduct(Spin, P) : FVector::ZeroVector;
			M.Add(TEXT("surface_speed_mps"), (V - SurfaceVel).Size());
			M.Add(TEXT("body_rotation_s"), Info.RotationPeriodSec);
			M.Add(TEXT("body_tilt_deg"), Info.AxialTiltDeg);
			M.Add(TEXT("soi_radius_m"), Info.SOIRadiusM);
			M.Add(TEXT("soi_parent"), Info.ParentHandle.Handle);
			FOrbitalElements Elements;
			FCosmBodyHandle Parent;
			if (Ship->GetOrbitElements(Elements, Parent) && Elements.SemiMajorAxisM > 0.0)
			{
				M.Add(TEXT("orbit_apo_m"), Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity));
				M.Add(TEXT("orbit_peri_m"), Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity));
				M.Add(TEXT("orbit_e"), Elements.Eccentricity);
				M.Add(TEXT("orbit_period_s"), 2.0 * UE_DOUBLE_PI * FMath::Sqrt(
					FMath::Pow(Elements.SemiMajorAxisM, 3.0) / FMath::Max(Info.GM, 1.0)));
			}
			M.Add(TEXT("docked"), Ship->IsDocked());
			M.Add(TEXT("impact_damage"), Ship->HasImpactDamage());
		}
	}
	// Fleet roster: every vessel and debris piece, so several craft and the pieces of a
	// fractured one can be watched at once instead of only the controlled hull.
	{
		const FVector PlayerPosM = Ship ? Ship->GetUniversePosMeters() : FVector::ZeroVector;
		const bool bHavePlayer = Ship != nullptr;
		UCosmOrbitSubsystem* RosterOrbit = World->GetSubsystem<UCosmOrbitSubsystem>();
		TArray<FCosmEntitySample> Entities;
		for (TActorIterator<AVessel> It(World); It; ++It)
		{
			AVessel* Other = *It;
			if (!Other || Other->IsActorBeingDestroyed()) { continue; }
			FCosmEntitySample Entity;
			Entity.Id = Other->GetName();
			Entity.Kind = TEXT("vessel");
			Entity.MassKg = Other->GetWetMassKg();
			Entity.Parts = Other->GetVesselDefinition() ? Other->GetVesselDefinition()->Parts.Num() : 0;
			Entity.State = (Other->IsOnRails() ? 1 : 0)
				| (Other->IsManualControlOverride() ? 2 : 0);
			const FVector PosM = Other->GetUniversePosMeters();
			const FVector VelMps = Other->GetUniverseVelMps();
			Entity.SpeedMps = VelMps.Size();
			FCosmBodyInfo EntityInfo;
			const FCosmBodyHandle EntityBody = RosterOrbit ? RosterOrbit->FindSOIBody(PosM) : FCosmBodyHandle();
			if (RosterOrbit && RosterOrbit->GetBodyInfoAtTime(EntityBody, Now, EntityInfo))
			{
				Entity.Soi = EntityInfo.Name.ToString();
				// Body-relative like the primary vessel above: universe coordinates
				// carry the body's own velocity around its parent.
				Entity.AltitudeM = (PosM - EntityInfo.UniPosM).Size() - EntityInfo.SurfaceRadiusM;
				Entity.SpeedMps = (VelMps - EntityInfo.UniVelMps).Size();
			}
			Entity.DistanceM = bHavePlayer ? FVector::Dist(PosM, PlayerPosM) : -1.0;
			Entities.Add(MoveTemp(Entity));
		}
		for (TActorIterator<ACosmDebris> It(World); It; ++It)
		{
			ACosmDebris* Piece = *It;
			if (!Piece || Piece->IsActorBeingDestroyed()) { continue; }
			FCosmEntitySample Entity;
			Entity.Id = Piece->GetName();
			Entity.Kind = TEXT("debris");
			Entity.MassKg = Piece->GetMassKg();
			Entity.Parts = 1;
			const FVector PosM = Piece->GetUniversePosM();
			const FVector VelMps = Piece->GetUniverseVelMps();
			Entity.SpeedMps = VelMps.Size();
			FCosmBodyInfo EntityInfo;
			const FCosmBodyHandle EntityBody = RosterOrbit ? RosterOrbit->FindSOIBody(PosM) : FCosmBodyHandle();
			if (RosterOrbit && RosterOrbit->GetBodyInfoAtTime(EntityBody, Now, EntityInfo))
			{
				Entity.Soi = EntityInfo.Name.ToString();
				Entity.AltitudeM = (PosM - EntityInfo.UniPosM).Size() - EntityInfo.SurfaceRadiusM;
				Entity.SpeedMps = (VelMps - EntityInfo.UniVelMps).Size();
			}
			Entity.DistanceM = bHavePlayer ? FVector::Dist(PosM, PlayerPosM) : -1.0;
			Entities.Add(MoveTemp(Entity));
		}
		Entities.Sort([](const FCosmEntitySample& A, const FCosmEntitySample& B)
		{
			return A.DistanceM < B.DistanceM;
		});
		// Count before capping so the totals describe the world, not the roster page.
		int32 FleetVessels = 0;
		int32 FleetDebris = 0;
		for (const FCosmEntitySample& Entity : Entities)
		{
			if (Entity.Kind == TEXT("vessel")) { ++FleetVessels; } else { ++FleetDebris; }
		}
		constexpr int32 MaxEntities = 64;
		if (Entities.Num() > MaxEntities) { Entities.SetNum(MaxEntities); }
		// Assigned, not accumulated: the sample struct persists between frames.
		View.VesselCount = FleetVessels;
		View.DebrisCount = FleetDebris;
		M.Add(TEXT("vessels"), View.VesselCount);
		M.Add(TEXT("debris"), View.DebrisCount);
		if (!Entities.IsEmpty() && Entities[0].DistanceM >= 0.0)
		{
			M.Add(TEXT("nearest_entity_m"), Entities[0].DistanceM);
		}
		View.Entities = MoveTemp(Entities);
	}	FString Career = TEXT("Sandbox");
	if (auto* C = World->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>(); C && C->IsEnabled())
	{
		Career = StaticEnum<ECosmCareerStage>()->GetNameStringByValue(int64(C->GetState().Stage));
		M.Add(TEXT("career_stage"), int32(C->GetState().Stage));
	}
	if (auto* Sim=World->GetSubsystem<UCosmVesselSimulationSubsystem>()) { M.Add(TEXT("fleet"),Sim->GetRecords().Num()); }
	{
		int32 Linked = 0, Hops = 0;
		if (auto* S = World->GetSubsystem<UCosmSignalSubsystem>())
		{
			M.Add(TEXT("terminals"),S->GetStatuses().Num());
			for (const auto& Link : S->GetStatuses())
			{
				if (Link.bConnected) { ++Linked; Hops = FMath::Max(Hops,Link.Hops); }
			}
			M.Add(TEXT("max_hops"),Hops);
		}
		M.Add(TEXT("links"),Linked);
	}
	auto* Program = World->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
	TArray<int32,TInlineAllocator<8>> Candidates;
	if (bRunning && Program && Program->IsEnabled())
	{
		for (int32 I=0; I<Runtime.Tasks.Num(); ++I)
		{
			const auto& Task = Runtime.Tasks[I];
			if (Task.Status==CosmObjectives::EStatus::Running && Task.Reward>0) { Candidates.Add(I); }
		}
	}
	if (bRunning) { SampleDockingPairs(); }
	Runtime.Tick(Now,M);
	for (int32 I : Candidates)
	{
		const auto& Task = Runtime.Tasks[I];
		if (Task.Status==CosmObjectives::EStatus::Complete && Program->AwardMission(Task.Id,Task.Reward))
		{
			Runtime.Note(FString::Printf(TEXT("%s / +%d research credit"),*Task.Id,Task.Reward));
		}
	}
	if (Program && Program->IsEnabled()) { M.Add(TEXT("research_credit"),Program->GetState().MissionCredit); }
	if (!bRefresh) { return; }
	NextPublish = Wall+0.5;
	View.Epoch = Now; View.Career = Career; View.Vessel = Craft; View.Soi = Soi;
	FillTelemetryView(*PC, *World, View, M);
	View.Metrics = MoveTemp(M);
	double Current[CosmLive::Count];
	CosmLive::ReadTotals(Current);
	for (int32 I=0; I<CosmLive::Count; ++I)
	{
		View.Modules[I] = (Current[I]-Previous[I])/BucketFrames;
		Previous[I] = Current[I];
	}
	BucketFrames = 0;
	View.Window = Pending;
	View.TotalHitches += Pending.Hitches;
	FMemory::Memcpy(View.WorstModules, WorstModules, sizeof(WorstModules));
	ResetWindow();
	FCosmPerfSample Engine;
	CosmLive::SampleEngine(Engine, true);
	if (View.Window.Count>0)
	{
		View.Gt = Engine.GameThreadMs; View.Rt = Engine.RenderThreadMs; View.Gpu = Engine.GpuFrameMs;
	}
	View.Ram = Engine.MemoryMb; View.Peak = Engine.PeakMemoryMb;
	// Memory trend, once a minute: RAM alone cannot say what grew, so log the
	// counts that actually allocate - terrain chunks, fleet records, promoted
	// vessel actors and live objects. A long warp run can then be bisected from
	// the log instead of from a profiler session.
	if (Wall - LastMemDiagWall > 60.0)
	{
		LastMemDiagWall = Wall;
		int32 Chunks = -1;
		for (TActorIterator<ACosmPlanetActor> It(World); It; ++It)
		{
			if (const UCosmTerrainLODComponent* LOD = It->GetTerrainLOD())
			{
				Chunks = LOD->GetBuiltChunkCount();
				break;
			}
		}
		int32 Fleet = 0;
		if (auto* Sim = World->GetSubsystem<UCosmVesselSimulationSubsystem>()) { Fleet = Sim->GetRecords().Num(); }
		int32 Vessels = 0;
		for (TActorIterator<AVessel> It(World); It; ++It) { ++Vessels; }
		UE_LOG(LogTemp, Display,
			TEXT("CosmMemDiag: ram=%.0f MB peak=%.0f MB chunks=%d fleet=%d vessels=%d objects=%d"),
			View.Ram, View.Peak, Chunks, Fleet, Vessels,
			GUObjectArray.GetObjectArrayNum());
	}
	if (Frames.Count > 0)
	{
		TArray<double> Sorted;
		Frames.CopyTo(Sorted);
		Sorted.Sort();
		View.P95 = Sorted[FMath::CeilToInt(0.95*Sorted.Num())-1];
		View.P99 = Sorted[FMath::CeilToInt(0.99*Sorted.Num())-1];
		double Sum = 0;
		const int32 Recent = FMath::Min(60, Frames.Count);
		for (int32 I = 0; I < Recent; ++I) { Sum += Frames.Latest(I); }
		View.Ms = Sum / Recent;
		View.Low = 1000./View.P99;
		if (LongFrames.Count > 0)
		{
			TArray<double> LongSorted;
			LongFrames.CopyTo(LongSorted);
			LongSorted.Sort();
			const int32 Idx999 = FMath::Clamp(FMath::CeilToInt(0.999 * LongSorted.Num()) - 1, 0, LongSorted.Num() - 1);
			View.P999 = LongSorted[Idx999];
			View.Low01 = View.P999 > 0.0 ? 1000.0 / View.P999 : 0.0;
		}
		History.Add(View.Window);
		if (History.Num()>120) { History.RemoveAt(0); }
	}
	if (bObjects && Wall>=NextScan) { ScanObjects(); }
	Diagnose(Wall);
	// Publish whenever live, not only when a viewer pulses: otherwise a viewer that
	// starts after the game never sees a file appear, and a fresh game looks dead.
	if (bLive) { Publish(); }
}

void UCosmMonitorSubsystem::Objects(bool Enable)
{
	FCoreUObjectDelegates::GetPostGarbageCollect().RemoveAll(this);
	Baseline.Reset(); FirstSeen.Reset(); ObjectRows.Reset();
	NewObjects = Survivors = GcEpoch = 0;
	bObjects = Enable;
	if (!Enable) { Message = TEXT("Object scan off"); return; }
	FCoreUObjectDelegates::GetPostGarbageCollect().AddUObject(this,&UCosmMonitorSubsystem::Collected);
	NextScan = FPlatformTime::Seconds()+5;
	TArray<UObject*> Found;
	GetObjectsWithOuter(GetWorld(), Found, true);
	if (auto* GI = GetWorld()->GetGameInstance()) { GetObjectsWithOuter(GI, Found, true); }
	for (auto* Obj : Found) { if (IsValid(Obj)) { Baseline.Add(Obj); } }
	Message = FString::Printf(TEXT("Baseline %d objects"),Baseline.Num());
}

void UCosmMonitorSubsystem::ScanObjects()
{
	if (!bObjects) { return; }
	NextScan = FPlatformTime::Seconds()+5;
	TArray<UObject*> Found;
	GetObjectsWithOuter(GetWorld(), Found, true);
	if (auto* GI = GetWorld()->GetGameInstance()) { GetObjectsWithOuter(GI, Found, true); }
	struct FGroup { int32 Count=0, Retained=0, Size=0, Age=-1; UObject* Example=nullptr; };
	TMap<UClass*,FGroup> Groups;
	TMap<TWeakObjectPtr<UObject>,int32> Current;
	Survivors = 0;
	for (auto* Obj : Found)
	{
		if (!IsValid(Obj) || Baseline.Contains(Obj) || Current.Contains(Obj)) { continue; }
		const auto* Seen = FirstSeen.Find(Obj);
		const int32 Epoch = Seen ? *Seen : GcEpoch;
		Current.Add(Obj,Epoch);
		const int32 Age = GcEpoch-Epoch;
		auto& Group = Groups.FindOrAdd(Obj->GetClass());
		++Group.Count;
		Group.Size += Obj->GetClass()->GetPropertiesSize();
		if (Age>=2) { ++Group.Retained; ++Survivors; }
		if (Age>Group.Age) { Group.Age=Age; Group.Example=Obj; }
	}
	FirstSeen = MoveTemp(Current);
	NewObjects = FirstSeen.Num();
	Groups.ValueSort([](const FGroup& A,const FGroup& B)
	{
		return A.Retained==B.Retained ? A.Size>B.Size : A.Retained>B.Retained;
	});
	ObjectRows.Reset();
	for (const auto& Pair : Groups)
	{
		const auto& G = Pair.Value;
		ObjectRows.Add(FString::Printf(TEXT("%s  +%d   GC2 %d   %.1f KiB"),*Pair.Key->GetName(),G.Count,G.Retained,G.Size/1024.));
		ObjectRows.Add(G.Example->GetPathName().Right(220));
		if (ObjectRows.Num()>=40) { break; }
	}
}

void UCosmMonitorSubsystem::Diagnose(double Wall)
{
	auto& M = View.Metrics;
	int32 Active = 0, Rails = 0, Built = 0, PendingCount = 0, Queued = 0, Failed = 0;
	double WorkerMs = -1, QueueMs = -1;
	for (TActorIterator<AVessel> It(GetWorld()); It; ++It)
	{
		++Active;
		if (It->IsOnRails()) { ++Rails; }
	}
	for (TActorIterator<ACosmPlanetActor> It(GetWorld()); It; ++It)
	{
		if (const auto* Terrain = It->FindComponentByClass<UCosmTerrainLODComponent>())
		{
			Built += Terrain->GetBuiltChunkCount();
			Queued += Terrain->GetQueuedBuildCount();
			PendingCount += Terrain->GetPendingBuildCount();
			Failed += Terrain->GetFailedChunkCount();
			WorkerMs = FMath::Max(WorkerMs,Terrain->GetLastWorkerMs());
			QueueMs = FMath::Max(QueueMs,Terrain->GetLastQueueMs());
		}
	}
	M.Add(TEXT("actors"),Active); M.Add(TEXT("rails_actors"),Rails);
	M.Add(TEXT("chunks"),Built); M.Add(TEXT("queued"),Queued);
	M.Add(TEXT("pending"),PendingCount); M.Add(TEXT("failed_builds"),Failed);
	M.Add(TEXT("worker_ms"),WorkerMs); M.Add(TEXT("queue_ms"),QueueMs);
	M.Add(TEXT("workers"),FTaskGraphInterface::Get().GetNumWorkerThreads());
	if (View.Gt>=0) { M.Add(TEXT("gt_wait"),FPlatformTime::ToMilliseconds(GGameThreadWaitTime)); }
	if (View.Rt>=0) { M.Add(TEXT("rt_wait"),FPlatformTime::ToMilliseconds(GRenderThreadWaitTime)); }
	if (GRHIThreadTime && View.Rt>=0) { M.Add(TEXT("rhi_ms"),FPlatformTime::ToMilliseconds(GRHIThreadTime)); }

	View.GpuPasses.Reset();
#if STATS && HAS_GPU_STATS
	if (const auto* Latest = FLatestGameThreadStatsData::Get().Latest)
	{
		for (const auto& Group : Latest->ActiveStatGroups)
		{
			for (const auto& Stat : Group.GpuStatsAggregate)
			{
				const auto Name = Stat.GetShortName();
				if (Name.GetNumber()!=int32(UE::RHI::GPUProfiler::FGPUStat::EType::Busy)
					|| Stat.NameAndInfo.GetField<EStatDataType>()!=EStatDataType::ST_double) { continue; }
				const double Ms = Stat.GetValue_double(EComplexStatField::IncAve);
				if (!FMath::IsFinite(Ms) || Ms<0) { continue; }
				FString Label = Name.GetPlainNameString();
				Label.RemoveFromStart(TEXT("STAT_"));
				Label.RemoveFromStart(TEXT("GPU0_Graphics0_"));
				View.GpuPasses.Add(Label,Ms);
			}
		}
	}
#endif
	if (View.Ram>=0 && (MemoryHistory.IsEmpty() || Wall-MemoryHistory.Last().Key>=10.))
	{
		MemoryHistory.Emplace(Wall,View.Ram);
		if (MemoryHistory.Num()>7) { MemoryHistory.RemoveAt(0); }
	}
	bool bGrowth = false;
	if (MemoryHistory.Num()==7)
	{
		const double Gain = MemoryHistory.Last().Value-MemoryHistory[0].Value;
		M.Add(TEXT("ram_rate"),Gain*60./(MemoryHistory.Last().Key-MemoryHistory[0].Key));
		bGrowth = Gain>=64;
		for (int32 I=1; I<7; ++I) { bGrowth &= MemoryHistory[I].Value>MemoryHistory[I-1].Value; }
	}
	M.Add(TEXT("growth"),bGrowth ? 1 : 0);
	const double Budget = View.Window.BudgetMs;
	int32 Hot = 0;
	for (int32 I=1; I<CosmLive::Count; ++I) { if (View.Modules[I]>View.Modules[Hot]) { Hot=I; } }
	if (bGrowth) { View.Diagnosis = TEXT("RAM growing for 60s"); }
	else if (View.Gpu>Budget && View.Gpu>=FMath::Max(View.Gt,View.Rt)) { View.Diagnosis = TEXT("GPU over budget"); }
	else if (View.Rt>Budget && View.Rt>View.Gt) { View.Diagnosis = TEXT("Render thread over budget"); }
	else if (View.Modules[Hot]>=Budget*0.5) { View.Diagnosis = FString(CosmLive::Label(CosmLive::EArea(Hot))) + TEXT(" >= 50% budget"); }
	else if (View.Gt>Budget) { View.Diagnosis = TEXT("Game thread over budget"); }
	else if (View.Window.Hitches) { View.Diagnosis = TEXT("Wall-time spike"); }
	else { View.Diagnosis = TEXT("No alert"); }
}

void UCosmMonitorSubsystem::Publish()
{
	{
		static int64 EntryCount = 0;
		++EntryCount;
		if (EntryCount == 1 || (EntryCount % 120) == 0)
		{
			UE_LOG(LogTemp, Display, TEXT("CosmMonitor: publish #%lld epoch=%.1f writeValid=%d ready=%d"),
				EntryCount, View.Epoch, Write.IsValid() ? 1 : 0,
				(Write.IsValid() && Write.IsReady()) ? 1 : 0);
		}
	}
	// A write must never wedge the pipeline. If one has been in flight for more
	// than a couple of seconds (a stalled IO thread during world load, for example)
	// abandon it and take the next sample, rather than returning here forever and
	// leaving the viewer with no file at all.
	if (Write.IsValid() && !Write.IsReady())
	{
		if (WriteStartWall > 0.0 && FPlatformTime::Seconds() - WriteStartWall > 2.0)
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmMonitor: abandoning a stalled telemetry write"));
			Write.Reset();
		}
		else
		{
			return;
		}
	}
	// Nothing new to say: at rest the epoch does not advance, so the four-a-second
	// rewrite was pure disk churn. Keep a slow heartbeat so a viewer still sees a
	// live file while the simulation is paused.
	if (View.Epoch == LastWrittenEpoch && FPlatformTime::Seconds() - LastWriteWall < 5.0)
	{
		return;
	}
	LastWrittenEpoch = View.Epoch;
	LastWriteWall = FPlatformTime::Seconds();
	if (Write.IsValid())
	{
		const bool Ok = Write.Get();
		CosmLive::Consume(WriteTrace,Ok ? TEXT("Saved"):TEXT("Failed"));
		if (!Ok) { Message = TEXT("Telemetry write failed"); }
	}
	TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
	const uint32 Pid = FPlatformProcess::GetCurrentProcessId();
	Data->SetNumberField(TEXT("pid"), Pid);
	Data->SetNumberField(TEXT("frame"), double(GFrameCounter));
	Data->SetNumberField(TEXT("ut"),View.Epoch);
	Data->SetNumberField(TEXT("ms"),View.Ms);
	const auto& W = View.Window;
	Data->SetNumberField(TEXT("budget_ms"),W.BudgetMs);
	Data->SetNumberField(TEXT("hitch_ms"),W.HitchMs);
	Data->SetNumberField(TEXT("worst_ms"),W.WorstMs);
	Data->SetNumberField(TEXT("worst_frame"),double(W.WorstFrame));
	Data->SetNumberField(TEXT("intervals"),W.Count);
	Data->SetNumberField(TEXT("over_budget"),W.Over);
	Data->SetNumberField(TEXT("hitches"),W.Hitches);
	Data->SetNumberField(TEXT("total_hitches"),double(View.TotalHitches));
	Data->SetNumberField(TEXT("p95"),View.P95);
	Data->SetNumberField(TEXT("p99"),View.P99);
	Data->SetNumberField(TEXT("p999"),View.P999);
	Data->SetNumberField(TEXT("low01"),View.Low01);
	Data->SetNumberField(TEXT("gt"),View.Gt);
	Data->SetNumberField(TEXT("rt"),View.Rt);
	Data->SetNumberField(TEXT("gpu"),View.Gpu);
	Data->SetNumberField(TEXT("ram"),View.Ram);
	Data->SetNumberField(TEXT("peak"),View.Peak);
	Data->SetStringField(TEXT("craft"),View.Vessel);
	Data->SetStringField(TEXT("career"),View.Career);
	Data->SetStringField(TEXT("soi"),View.Soi);
	// S14 flight telemetry / visualization summary (additive fields; older viewers ignore them).
	Data->SetBoolField(TEXT("telemetry_valid"),View.bTelemetryValid);
	Data->SetStringField(TEXT("task_kind"),View.TaskKind);
	Data->SetStringField(TEXT("task_phase"),View.TaskPhase);
	Data->SetStringField(TEXT("next_event"),View.NextEvent);
	Data->SetStringField(TEXT("nav_target"),View.NavTarget);
	Data->SetStringField(TEXT("autopilot_program"),View.AutopilotProgram);
	Data->SetStringField(TEXT("autopilot_phase"),View.AutopilotPhase);
	Data->SetBoolField(TEXT("autopilot_owns"),View.bAutopilotOwns);
	Data->SetBoolField(TEXT("autopilot_has_attitude"),View.bHasAttitude);
	Data->SetNumberField(TEXT("autopilot_attitude_error_deg"),View.AutopilotAttitudeErrorDeg);
	Data->SetNumberField(TEXT("autopilot_cmd_throttle"),View.AutopilotCommandThrottle);
	Data->SetNumberField(TEXT("autopilot_actual_throttle"),View.AutopilotActualThrottle);
	Data->SetNumberField(TEXT("charge_ec"),View.ChargeEC);
	Data->SetNumberField(TEXT("charge_capacity_ec"),View.ChargeCapacityEC);
	Data->SetNumberField(TEXT("net_ec_per_s"),View.NetPowerECPerSec);
	Data->SetNumberField(TEXT("heat_k"),View.HeatTempK);
	Data->SetNumberField(TEXT("heat_limit_k"),View.HeatLimitK);
	Data->SetNumberField(TEXT("heat_shield_coverage"),View.HeatShieldCoverage);
	Data->SetStringField(TEXT("heat_critical_part"),View.CriticalPartId.ToString());
	Data->SetNumberField(TEXT("ablator_remaining_01"),View.AblatorRemaining01);
	Data->SetNumberField(TEXT("critical_shield_protection_01"),View.CriticalShieldProtection01);
	Data->SetNumberField(TEXT("max_joint_utilization"),View.MaxJointUtilization);
	Data->SetNumberField(TEXT("total_dv_mps"),View.TotalDeltaVMps);
	Data->SetNumberField(TEXT("current_stage_dv_mps"),View.CurrentStageDeltaVMps);
	Data->SetNumberField(TEXT("viz_panels_open"),View.VizPanelsOpen);
	Data->SetBoolField(TEXT("viz_hub_open"),View.bVizHubOpen);
	Data->SetStringField(TEXT("viz_panels"),View.VizPanelsText);
	Data->SetNumberField(TEXT("viz_snapshot_ms"),View.VizSnapshotMs);
	Data->SetNumberField(TEXT("viz_paint_ms"),View.VizPaintMs);
	Data->SetBoolField(TEXT("telemetry_export_on"),View.bTelemetryExportOn);
	Data->SetStringField(TEXT("telemetry_export_file"),View.ExportFile);
	Data->SetNumberField(TEXT("telemetry_samples"),double(View.ExportedSamples));
	Data->SetNumberField(TEXT("telemetry_events"),double(View.ExportedEvents));
	Data->SetNumberField(TEXT("telemetry_rotations"),View.TelemetryRotations);
	Data->SetNumberField(TEXT("telemetry_ring_samples"),View.TelemetryRingSamples);
	Data->SetNumberField(TEXT("telemetry_ring_events"),View.TelemetryRingEvents);
	Data->SetNumberField(TEXT("vessels"),View.VesselCount);
	Data->SetNumberField(TEXT("debris"),View.DebrisCount);
	{
		// Fleet roster: every craft and piece, nearest first, so several can be watched
		// at once and a fracture can be followed piece by piece.
		auto Fleet = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (const FCosmEntitySample& Entity : View.Entities)
		{
			auto Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("id"),Entity.Id);
			Row->SetStringField(TEXT("kind"),Entity.Kind);
			Row->SetStringField(TEXT("soi"),Entity.Soi);
			Row->SetNumberField(TEXT("altitude_m"),Entity.AltitudeM);
			Row->SetNumberField(TEXT("speed_mps"),Entity.SpeedMps);
			Row->SetNumberField(TEXT("mass_kg"),Entity.MassKg);
			Row->SetNumberField(TEXT("parts"),Entity.Parts);
			Row->SetNumberField(TEXT("distance_m"),Entity.DistanceM);
			Row->SetNumberField(TEXT("state"),Entity.State);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
		Data->SetArrayField(TEXT("entities"),Rows);
		(void)Fleet;
	}
	Data->SetBoolField(TEXT("recording"),IsRecording());
	for (auto& It : View.Metrics) { Data->SetNumberField(It.Key,It.Value); }
	auto Worst = MakeShared<FJsonObject>();
	auto Areas = MakeShared<FJsonObject>();
	for (int32 I=0; I<CosmLive::Count; ++I)
	{
		Worst->SetNumberField(CosmLive::Label(CosmLive::EArea(I)),View.WorstModules[I]);
		Areas->SetNumberField(CosmLive::Label(CosmLive::EArea(I)),View.Modules[I]);
	}
	Data->SetObjectField(TEXT("worst_areas"),Worst);
	Data->SetObjectField(TEXT("areas"),Areas);
	auto Passes = MakeShared<FJsonObject>();
	for (const auto& Entry : View.GpuPasses) { Passes->SetNumberField(Entry.Key,Entry.Value); }
	Data->SetObjectField(TEXT("gpu_passes"),Passes);
	Data->SetStringField(TEXT("diagnosis"),View.Diagnosis);
	TArray<TSharedPtr<FJsonValue>> Tasks, Events;
	for (const auto& T : Runtime.Tasks)
	{
		auto Obj=MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("id"),T.Id);
		Obj->SetStringField(TEXT("title"),T.Title);
		Obj->SetNumberField(TEXT("reward_research"),T.Reward);
		Obj->SetStringField(TEXT("status"),T.StateName());
		Obj->SetStringField(TEXT("step"),T.Detail());
		Obj->SetNumberField(TEXT("progress"),T.Progress);
		if (T.bDockingPair && T.DockHostId.IsValid())
		{
			Obj->SetStringField(TEXT("host_id"),T.DockHostId.ToString());
			Obj->SetStringField(TEXT("guest_id"),T.DockGuestId.ToString());
			for (const auto& Reading : T.PairMetrics) { Obj->SetNumberField(Reading.Key, Reading.Value); }
		}
		Tasks.Add(MakeShared<FJsonValueObject>(Obj));
	}
	for (const FString& Line : Runtime.History) { Events.Add(MakeShared<FJsonValueString>(Line)); }
	Data->SetArrayField(TEXT("tasks"),Tasks);
	Data->SetArrayField(TEXT("events"),Events);
	if (bObjects)
	{
		Data->SetNumberField(TEXT("object_base"),Baseline.Num());
		Data->SetNumberField(TEXT("object_new"),NewObjects);
		Data->SetNumberField(TEXT("object_retained"),Survivors);
		Data->SetNumberField(TEXT("gc_epoch"),GcEpoch);
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (const auto& Line : ObjectRows) { Rows.Add(MakeShared<FJsonValueString>(Line)); }
		Data->SetArrayField(TEXT("objects"),Rows);
	}
	TArray<TSharedPtr<FJsonValue>> Jobs;
	const auto Recent = CosmLive::Jobs(GetWorld()->GetUniqueID());
	const double Now = FPlatformTime::Seconds();
	for (const auto& J : Recent)
	{
		auto Job = MakeShared<FJsonObject>();
		Job->SetNumberField(TEXT("id"),double(J.Id));
		Job->SetNumberField(TEXT("thread"),J.Thread);
		Job->SetStringField(TEXT("name"),J.Name);
		Job->SetStringField(TEXT("state"),J.State);
		const double End = J.Consumed ? J.Consumed : Now;
		Job->SetNumberField(TEXT("queue"),1000*((J.Started ? J.Started : End)-J.Enqueued));
		Job->SetNumberField(TEXT("work"),J.Started ? 1000*((J.Finished ? J.Finished : End)-J.Started) : -1);
		Job->SetNumberField(TEXT("return"),J.Finished ? 1000*(End-J.Finished) : -1);
		Jobs.Add(MakeShared<FJsonValueObject>(Job));
	}
	Data->SetArrayField(TEXT("jobs"),Jobs);
	{
		TArray<TSharedPtr<FJsonValue>> AlarmRows;
		for (const FCosmVizAlarm& Alarm : View.Alarms)
		{
			auto Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("severity"),static_cast<int32>(Alarm.Severity));
			Row->SetStringField(TEXT("text"),Alarm.Text);
			AlarmRows.Add(MakeShared<FJsonValueObject>(Row));
		}
		Data->SetArrayField(TEXT("alarms"),AlarmRows);
		TArray<TSharedPtr<FJsonValue>> FlightEvents;
		for (const FCosmMonitorEvent& Event : View.RecentEvents)
		{
			auto Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("epoch"),Event.EpochSec);
			Row->SetStringField(TEXT("kind"),Event.Kind);
			Row->SetStringField(TEXT("vessel"),Event.Vessel);
			Row->SetStringField(TEXT("detail"),Event.Detail);
			Row->SetBoolField(TEXT("warning"),Event.bWarning);
			FlightEvents.Add(MakeShared<FJsonValueObject>(Row));
		}
		Data->SetArrayField(TEXT("recent_events"),FlightEvents);
	}
	FString Json;
	FJsonSerializer::Serialize(Data,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
	const FString Dest = Directory / FString::Printf(TEXT("live-%u.json"),Pid);
	static int64 DispatchCount = 0;
	if (++DispatchCount == 1 || (DispatchCount % 120) == 0)
	{
		UE_LOG(LogTemp, Display, TEXT("CosmMonitor: dispatch #%lld to %s"), DispatchCount, *Dest);
	}
	WriteStartWall = FPlatformTime::Seconds();
	WriteTrace = CosmLive::Submit(GetWorld()->GetUniqueID(),TEXT("Telemetry"));
	Write = Async(EAsyncExecution::ThreadPool,[TraceId = WriteTrace,Dest,Json=MoveTemp(Json)]()
	{
		CosmLive::StartJob(TraceId);
		auto& Files = IFileManager::Get();
		Files.MakeDirectory(*FPaths::GetPath(Dest),true);
		const FString Temp = Dest+TEXT(".tmp");
		const bool Saved = FFileHelper::SaveStringToFile(Json,*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		const bool Moved = Saved && Files.Move(*Dest,*Temp,true,false,false,true);
		const bool Ok = Saved && Moved;
		static TAtomic<int32> Reported{0};
		if (Reported++ == 0)
		{
			UE_LOG(LogTemp, Display, TEXT("CosmMonitor: first telemetry write saved=%d moved=%d dest=%s"),
				Saved ? 1 : 0, Moved ? 1 : 0, *Dest);
		}
		CosmLive::FinishJob(TraceId);
		return Ok;
	});
}

static FAutoConsoleCommandWithWorldAndArgs GMonitorCommand(TEXT("CosmMonitor"),
	TEXT("CosmMonitor [toggle|record|reload|flush|hub|objects|scan|run <mission id>|cancel <mission id>]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args,UWorld* World)
	{
		auto* Monitor = World ? World->GetSubsystem<UCosmMonitorSubsystem>() : nullptr;
		if (!Monitor) { return; }
		if (!Args.Num() || Args[0]==TEXT("toggle")) { Monitor->Toggle(); }
		else if (Args[0]==TEXT("record")) { Monitor->Record(); }
		else if (Args[0]==TEXT("reload")) { Monitor->Reload(); }
		else if (Args[0]==TEXT("flush")) { Monitor->FlushTelemetryExport(); }
		else if (Args[0]==TEXT("hub")) { Monitor->ToggleVisualizationHub(); }
		else if (Args[0]==TEXT("objects")) { Monitor->Objects(!Monitor->bObjects); }
		else if (Args[0]==TEXT("scan")) { Monitor->ScanObjects(); }
		else if (Args.Num()==2)
		{
			const int32 I = Monitor->Runtime.Tasks.IndexOfByPredicate([&](const auto& T){return T.Id==Args[1];});
			if (I!=INDEX_NONE && (Args[0]==TEXT("run") || Args[0]==TEXT("cancel")) &&
				((Args[0]==TEXT("cancel")) == (Monitor->Runtime.Tasks[I].Status==CosmObjectives::EStatus::Running))) { Monitor->Run(I); }
		}
	}));
