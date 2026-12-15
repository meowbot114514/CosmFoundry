#include "CosmMonitorSubsystem.h"
#include "CosmCareerSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmosEventBus.h"
#include "CosmPlayerController.h"
#include "CosmSignalSubsystem.h"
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
	Runtime.Load(CosmObjectives::Examples(), Message);
	Reload();
}

void UCosmMonitorSubsystem::Deinitialize()
{
	if (auto* Bus = GetWorld()->GetSubsystem<UCosmosEventBusSubsystem>()) { Bus->OnAnyEvent.RemoveAll(this); }
	if (Panel) { Toggle(); }
	if (IsRecording()) { Record(); }
	SetLive(false);
	if (Write.IsValid()) { Write.Wait(); }
	Super::Deinitialize();
}

void UCosmMonitorSubsystem::SetLive(bool bActive)
{
	if (bActive == bLive) { return; }
	bLive = bActive;
	if (bLive)
	{
		CosmLive::Attach();
		CosmLive::ReadTotals(Previous);
		View = FCosmMonitorSample();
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
	if (!FPaths::FileExists(Path)) { Data = CosmObjectives::Examples(); }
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
	else { SetLive(true); Runtime.Start(I,GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime()); }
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

void UCosmMonitorSubsystem::Toggle()
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (Panel)
	{
		if (Viewport) { Viewport->RemoveViewportWidgetContent(Panel.ToSharedRef()); }
		Panel.Reset();
		bFrozen = false;
		return;
	}
	if (!Viewport) { return; }
	Panel = SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(FMargin(0,0,16,0))
		.Visibility(EVisibility::SelfHitTestInvisible)[SNew(SCosmMonitor).Monitor(this)];
	Viewport->AddViewportWidgetContent(Panel.ToSharedRef(), 280);
	SetLive(true);
}

void UCosmMonitorSubsystem::Tick(float DeltaSeconds)
{
	const double Wall = FPlatformTime::Seconds();
	UWorld* World = GetWorld();
	if (bInitial)
	{
		bInitial = false;
		if (FParse::Param(FCommandLine::Get(),TEXT("CosmMonitor"))) { Toggle(); }
		if (FParse::Param(FCommandLine::Get(),TEXT("CosmMonitorRecord"))) { Record(); }
		if (FParse::Param(FCommandLine::Get(),TEXT("CosmMissions")))
		{
			for (int32 I=0; I<Runtime.Tasks.Num(); ++I) { if (Runtime.Tasks[I].RequiresId.IsEmpty()) { Run(I); } }
		}
	}
	if (Wall >= NextProbe)
	{
		NextProbe = Wall+1;
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*(Directory / TEXT("viewer.pulse")));
		bRemote = FMath::Abs((FDateTime::UtcNow()-Stamp).GetTotalSeconds()) < 5;
	}
	const bool bRunning = Runtime.Tasks.ContainsByPredicate([](const CosmObjectives::FTask& T)
		{ return T.Status == CosmObjectives::EStatus::Running; });
	SetLive(Panel.IsValid() || bStream || bRemote || bRunning || IsRecording());
	if (!bLive) { return; }

	if (LastWall > 0 && Wall > LastWall)
	{
		Frames.Add((Wall-LastWall)*1000.);
		if (Frames.Num()>300) { Frames.RemoveAt(0,1,EAllowShrinking::No); }
	}
	LastWall = Wall;
	++BucketFrames;
	const bool bRefresh = Wall >= NextPublish;
	if (!bRefresh && !bRunning) { return; }
	COSM_LIVE(Objectives);
	auto* Clock = World->GetSubsystem<UCosmTimeSubsystem>();
	auto* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController());
	if (!Clock || !PC) { return; }
	const double Now = Clock->GetUniverseTime();
	TMap<FString,double> M;
	M.Add(TEXT("map"),PC->IsMapMode());
	M.Add(TEXT("eva"),PC->GetEvaVessel()!=nullptr);
	M.Add(TEXT("warp"),Clock->GetEffectiveWarpRate());
	FString Craft = TEXT("Observer");
	AVessel* Ship = Cast<AVessel>(PC->GetPawn());
	if (!Ship) { Ship = PC->GetEvaVessel(); }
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
			M.Add(TEXT("altitude_m"), P.Size()-Info.SurfaceRadiusM);
			M.Add(TEXT("speed_mps"), V.Size());
		}
	}
	FString Career = TEXT("Sandbox");
	if (auto* C = World->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>(); C && C->IsEnabled())
	{
		Career = StaticEnum<ECosmCareerStage>()->GetNameStringByValue(int64(C->GetState().Stage));
		M.Add(TEXT("career_stage"), int32(C->GetState().Stage));
	}
	if (auto* Sim=World->GetSubsystem<UCosmVesselSimulationSubsystem>()) { M.Add(TEXT("fleet"),Sim->GetRecords().Num()); }
	{
		int32 Linked = 0;
		if (auto* S = World->GetSubsystem<UCosmSignalSubsystem>())
		{
			for (const auto& Link : S->GetStatuses()) { Linked += Link.bConnected ? 1 : 0; }
		}
		M.Add(TEXT("links"),Linked);
	}
	Runtime.Tick(Now,M);
	if (!bRefresh) { return; }
	NextPublish = Wall+0.25;
	View.Epoch = Now; View.Metrics = MoveTemp(M); View.Career = Career; View.Vessel = Craft;
	double Current[CosmLive::Count];
	CosmLive::ReadTotals(Current);
	for (int32 I=0; I<CosmLive::Count; ++I)
	{
		View.Modules[I] = (Current[I]-Previous[I])/BucketFrames;
		Previous[I] = Current[I];
	}
	BucketFrames = 0;
	FCosmPerfSample Engine;
	CosmLive::SampleEngine(Engine, true);
	View.Gt = Engine.GameThreadMs; View.Rt = Engine.RenderThreadMs; View.Gpu = Engine.GpuFrameMs;
	View.Ram = Engine.MemoryMb; View.Peak = Engine.PeakMemoryMb;
	if (Frames.Num())
	{
		TArray<double> Sorted = Frames;
		Sorted.Sort();
		View.P95 = Sorted[FMath::CeilToInt(0.95*Sorted.Num())-1];
		View.P99 = Sorted[FMath::CeilToInt(0.99*Sorted.Num())-1];
		double Sum = 0;
		for (int32 I=Frames.Num()-1; I>=FMath::Max(0,Frames.Num()-60); --I) { Sum+=Frames[I]; }
		View.Ms = Sum/FMath::Min(60,Frames.Num());
		View.Low = 1000./View.P99;
		History.Add(View.Ms);
		if (History.Num()>120) { History.RemoveAt(0); }
	}
	if (bRemote || bStream) { Publish(); }
}

void UCosmMonitorSubsystem::Publish()
{
	if (Write.IsValid() && !Write.IsReady()) { return; }
	if (Write.IsValid() && !Write.Get()) { Message = TEXT("Telemetry write failed"); }
	TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
	const uint32 Pid = FPlatformProcess::GetCurrentProcessId();
	Data->SetNumberField(TEXT("pid"), Pid);
	Data->SetNumberField(TEXT("frame"), double(GFrameCounter));
	Data->SetNumberField(TEXT("ut"),View.Epoch);
	Data->SetNumberField(TEXT("ms"),View.Ms);
	Data->SetNumberField(TEXT("p95"),View.P95);
	Data->SetNumberField(TEXT("p99"),View.P99);
	Data->SetNumberField(TEXT("gt"),View.Gt);
	Data->SetNumberField(TEXT("rt"),View.Rt);
	Data->SetNumberField(TEXT("gpu"),View.Gpu);
	Data->SetNumberField(TEXT("ram"),View.Ram);
	Data->SetNumberField(TEXT("peak"),View.Peak);
	Data->SetStringField(TEXT("craft"),View.Vessel);
	Data->SetStringField(TEXT("career"),View.Career);
	Data->SetBoolField(TEXT("recording"),IsRecording());
	for (auto& It : View.Metrics) { Data->SetNumberField(It.Key,It.Value); }
	auto Areas = MakeShared<FJsonObject>();
	for (int32 I=0; I<CosmLive::Count; ++I)
	{
		Areas->SetNumberField(CosmLive::Label(CosmLive::EArea(I)),View.Modules[I]);
	}
	Data->SetObjectField(TEXT("areas"),Areas);
	TArray<TSharedPtr<FJsonValue>> Tasks, Events;
	for (const auto& T : Runtime.Tasks)
	{
		auto Obj=MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("id"),T.Id);
		Obj->SetStringField(TEXT("title"),T.Title);
		Obj->SetStringField(TEXT("status"),T.StateName());
		Obj->SetStringField(TEXT("step"),T.Detail());
		Obj->SetNumberField(TEXT("progress"),T.Progress);
		Tasks.Add(MakeShared<FJsonValueObject>(Obj));
	}
	for (const FString& Line : Runtime.History) { Events.Add(MakeShared<FJsonValueString>(Line)); }
	Data->SetArrayField(TEXT("tasks"),Tasks);
	Data->SetArrayField(TEXT("events"),Events);
	FString Json;
	FJsonSerializer::Serialize(Data,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
	const FString Dest = Directory / FString::Printf(TEXT("live-%u.json"),Pid);
	Write = Async(EAsyncExecution::ThreadPool,[Dest,Json=MoveTemp(Json)]()
	{
		auto& Files = IFileManager::Get();
		Files.MakeDirectory(*FPaths::GetPath(Dest),true);
		const FString Temp = Dest+TEXT(".tmp");
		return FFileHelper::SaveStringToFile(Json,*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			&& Files.Move(*Dest,*Temp,true,false,false,true);
	});
}

static FAutoConsoleCommandWithWorldAndArgs GMonitorCommand(TEXT("CosmMonitor"),
	TEXT("CosmMonitor [toggle|record|reload|run <mission id>|cancel <mission id>]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args,UWorld* World)
	{
		auto* Monitor = World ? World->GetSubsystem<UCosmMonitorSubsystem>() : nullptr;
		if (!Monitor) { return; }
		if (!Args.Num() || Args[0]==TEXT("toggle")) { Monitor->Toggle(); }
		else if (Args[0]==TEXT("record")) { Monitor->Record(); }
		else if (Args[0]==TEXT("reload")) { Monitor->Reload(); }
		else if (Args.Num()==2)
		{
			const int32 I = Monitor->Runtime.Tasks.IndexOfByPredicate([&](const auto& T){return T.Id==Args[1];});
			if (I!=INDEX_NONE && (Args[0]==TEXT("run") || Args[0]==TEXT("cancel")) &&
				((Args[0]==TEXT("cancel")) == (Monitor->Runtime.Tasks[I].Status==CosmObjectives::EStatus::Running))) { Monitor->Run(I); }
		}
	}));
