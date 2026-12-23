#if WITH_DEV_AUTOMATION_TESTS
#include "CosmGameplayScenario.h"
#include "Misc/App.h"
#include "CosmMonitorSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmCareerSubsystem.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmSaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "CosmosEventBus.h"
#include "CosmTelemetrySubsystem.h"
#include "CosmTimeSubsystem.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMonitorWindowTest,"CosmFoundry.Monitor.FrameWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmMonitorWindowTest::RunTest(const FString&)
{
	FCosmFrameWindow W;
	W.Add(W.BudgetMs, 100);
	W.Add(25, 101);
	W.Add(50, 102);
	W.Add(5, 103);
	TestEqual(TEXT("One isolated hitch"),W.Hitches,1);
	TestEqual(TEXT("Strict budget"),W.Over,2);
	TestEqual(TEXT("All intervals"),W.Count,4);
	TestEqual(TEXT("Hitch frame preserved"),W.WorstFrame,uint64(102));
	TestEqual(TEXT("Hitch duration"),W.WorstMs,50.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMissionSaveTest,"CosmFoundry.Monitor.Persistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmMissionSaveTest::RunTest(const FString&)
{
	CosmObjectives::FRuntime R;
	FString Error;
	if (!R.Load(CosmObjectives::Examples(),Error)) { return false; }
	R.Start(1,100); R.Start(2,100);
	TMap<FString,double> M; M.Add(TEXT("links"),1);
	R.Tick(100,M); R.Event(TEXT("Cosm.Colony.BuildingPlaced"));
	auto* Save = NewObject<UCosmSaveGame>();
	Save->Objectives = R.Snapshot(103);
	auto* Program = NewObject<UCosmCareerSubsystem>(NewObject<UGameInstance>());
	TestFalse(TEXT("Sandbox pays nothing"),Program->AwardMission(TEXT("flight"),5));
	FCosmCareerState State; State.bEnabled = true;
	Program->Restore(State);
	TestTrue(TEXT("Credit"),Program->AwardMission(TEXT("flight"),5));
	Save->Career = Program->GetState();
	TArray<uint8> Bytes;
	if (!UGameplayStatics::SaveGameToMemory(Save,Bytes)) { return false; }
	auto* Loaded = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	if (!Loaded) { return false; }
	Program->Restore(Loaded->Career);
	TestFalse(TEXT("No second payment"),Program->AwardMission(TEXT("flight"),5));
	TestEqual(TEXT("Ledger saved"),Program->GetState().MissionCredit,5.);
	R.Resume(Loaded->Objectives,0);
	R.Tick(1,M);
	TestTrue(TEXT("In-flight event retained"),R.Tasks[2].Status==CosmObjectives::EStatus::Complete);
	TestTrue(TEXT("Hold not complete early"),R.Tasks[1].Status==CosmObjectives::EStatus::Running);
	R.Tick(2,M);
	TestTrue(TEXT("Hold survives epoch reset"),R.Tasks[1].Status==CosmObjectives::EStatus::Complete);
	Loaded->Objectives[0].Definition++;
	R.Resume(Loaded->Objectives,0);
	TestTrue(TEXT("Definition drift resets only affected task"),R.Tasks[1].Status==CosmObjectives::EStatus::Ready);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmObjectiveRulesTest,"CosmFoundry.Monitor.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmObjectiveRulesTest::RunTest(const FString&)
{
	CosmObjectives::FRuntime R;
	FString Error;
	if (!TestTrue(TEXT("Built-in mission catalog"),R.Load(CosmObjectives::Examples(),Error))) { return false; }
	TestFalse(TEXT("Reject missing prerequisite"),R.Start(3,0));
	TestTrue(TEXT("Start first"),R.Start(0,0));
	TestTrue(TEXT("Parallel mission"),R.Start(1,0));
	TestTrue(TEXT("Event mission"),R.Start(2,0));
	TestFalse(TEXT("Invalid reload fails"),R.Load(TEXT("{}"),Error));
	TestEqual(TEXT("Load is transactional"),R.Tasks.Num(),4);
	R.Event(TEXT("Cosm.Colony.BuildingPlaced"));
	TMap<FString,double> M;
	M.Add(TEXT("links"),1);
	M.Add(TEXT("altitude_m"),2000);
	R.Tick(0,M);
	TestEqual(TEXT("Advance only one step"),R.Tasks[0].Index,1);
	TestTrue(TEXT("Building event completes"),R.Tasks[2].Status == CosmObjectives::EStatus::Complete);
	M.Add(TEXT("links"),0);
	M.Add(TEXT("map"),1);
	R.Tick(3,M);
	M.Add(TEXT("links"),1);
	R.Tick(4,M);
	TestTrue(TEXT("Dependency met"),R.Start(3,4));
	R.Tick(6,M);
	TestTrue(TEXT("Hold restarted"),R.Tasks[1].Status == CosmObjectives::EStatus::Running);
	R.Event(TEXT("Cosm.Vessel.ModeChanged"));
	R.Tick(9,M);
	TestTrue(TEXT("Any matched"),R.Tasks[3].Status == CosmObjectives::EStatus::Complete);
	TestTrue(TEXT("Hold completed"),R.Tasks[1].Status == CosmObjectives::EStatus::Complete);
	R.Start(0,10); R.Tick(10,M); R.Tick(611,M);
	TestTrue(TEXT("Timeout"),R.Tasks[0].Status == CosmObjectives::EStatus::Failed);
	R.Start(0,612); R.Cancel(0);
	TestTrue(TEXT("Cancel"),R.Tasks[0].Status == CosmObjectives::EStatus::Cancelled);
	for (const auto* Bad : {TEXT(R"({"version":1,"missions":[{"id":"x","title":"X","steps":[{"label":"bad","all":[{"metric":"oops","op":"==","value":0}]}]}]})"),
		TEXT(R"({"version":1,"missions":[{"id":"x","title":"X","requires":"x","steps":[]}]})")})
	{
		TestFalse(TEXT("Reject bad definition"),R.Load(Bad,Error));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMonitorFieldsTest,"CosmFoundry.Monitor.Fields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmMonitorFieldsTest::RunTest(const FString&)
{
	FCosmMonitorSample S;
	TestFalse(TEXT("Telemetry view defaults to invalid"),S.bTelemetryValid);
	TestEqual(TEXT("Default task kind"),S.TaskKind,FString(TEXT("MANUAL")));
	TestEqual(TEXT("Default autopilot program"),S.AutopilotProgram,FString(TEXT("MANUAL CONTROL")));
	TestEqual(TEXT("Attitude error sentinel"),S.AutopilotAttitudeErrorDeg,-1.0);
	TestEqual(TEXT("Manual command throttle sentinel"),S.AutopilotCommandThrottle,-1.0);
	TestTrue(TEXT("Auto export defaults on"),S.bTelemetryExportOn);
	TestEqual(TEXT("No alarms by default"),S.Alarms.Num(),0);
	TestEqual(TEXT("No recent flight events by default"),S.RecentEvents.Num(),0);
	TestEqual(TEXT("No visualization windows open by default"),S.VizPanelsOpen,0);
	TestFalse(TEXT("Visualization hub closed by default"),S.bVizHubOpen);
	TestEqual(TEXT("Heat limit default"),S.HeatLimitK,1500.0);
	TestTrue(TEXT("Telemetry file defaults empty"),S.ExportFile.IsEmpty());
	FCosmMonitorEvent Ev;
	Ev.EpochSec=2.5; Ev.Kind=TEXT("STAGE"); Ev.Vessel=TEXT("V"); Ev.Detail=TEXT("stage 1 -> 0");
	TestFalse(TEXT("Event warning defaults off"),Ev.bWarning);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMissionTravelTest,"CosmFoundry.Monitor.TravelReward",CosmGameplayTest::GameplayFlags)
bool FCosmMissionTravelTest::RunTest(const FString&)
{
	using namespace CosmGameplayTest;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]()
	{
		if (auto* World = FindGameWorld()) { World->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->Restore({}); }
	});
	Scenario->AddStep(TEXT("start an event objective before level travel"),[](ACosmPlayerController& PC)
	{
		auto* Monitor = PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
		FString Error;
		Monitor->Runtime.Load(CosmObjectives::Examples(),Error);
		Monitor->Run(2);
		UGameplayStatics::OpenLevel(&PC,TEXT("/Engine/Maps/Entry"),true,TEXT("CosmCareer"));
		return true;
	});
	Scenario->AddStep(TEXT("deliver event in next world"),[this](ACosmPlayerController& PC)
	{
		auto* World = PC.GetWorld();
		if (!World->URL.HasOption(TEXT("CosmCareer")) || !PC.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->IsEnabled()) { return false; }
		auto* Monitor = World->GetSubsystem<UCosmMonitorSubsystem>();
		TestTrue(TEXT("Active mission crossed OpenLevel"), Monitor->Runtime.Tasks.IsValidIndex(2)
			&& Monitor->Runtime.Tasks[2].Status==CosmObjectives::EStatus::Running);
		World->GetSubsystem<UCosmosEventBusSubsystem>()->PublishSimple(ECosmEventChannels::BuildingPlaced,FVector::ZeroVector);
		return true;
	});
	Scenario->AddStep(TEXT("retry the completed objective"),[this](ACosmPlayerController& PC)
	{
		auto* Monitor = PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
		TestEqual(TEXT("Career received research credit"),PC.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->GetState().MissionCredit,3.);
		Monitor->Run(2);
		PC.GetWorld()->GetSubsystem<UCosmosEventBusSubsystem>()->PublishSimple(ECosmEventChannels::BuildingPlaced,FVector::ZeroVector);
		return true;
	});
	Scenario->AddStep(TEXT("retry cannot pay twice"),[this](ACosmPlayerController& PC)
	{
		TestEqual(TEXT("Paid once"),PC.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->GetState().MissionCredit,3.);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMonitorTelemetryTest,"CosmFoundry.Monitor.Telemetry",CosmGameplayTest::GameplayFlags)
bool FCosmMonitorTelemetryTest::RunTest(const FString&)
{
	using namespace CosmGameplayTest;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]()
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				PC->CloseAllVisualizationPanels();
				if (PC->IsVisualizationHubOpen()) { PC->ToggleVisualizationHub(); }
				PC->VizCancelAutopilot();
			}
		}
	});
	Scenario->AddStep(TEXT("open the monitor panel and visualization windows"),[this](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!Time || Time->GetUniverseTime()<2.0) { return false; }
		UCosmMonitorSubsystem* Monitor = World.GetSubsystem<UCosmMonitorSubsystem>();
		UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(&PC);
		if (!TestNotNull(TEXT("Monitor subsystem"),Monitor) || !TestNotNull(TEXT("Telemetry subsystem"),Telemetry)) { return true; }
		PC.CosmOrbitBody(HomeBodyName.ToString(),200.0f);
		Telemetry->SetAutoExportEnabled(true);
		Monitor->Toggle();
		PC.OpenVisualizationPanel(ECosmVizPanel::Vessel);
		PC.OpenVisualizationPanel(ECosmVizPanel::Orbit);
		if (!PC.IsVisualizationHubOpen()) { PC.ToggleVisualizationHub(); }
		return true;
	});
	Scenario->AddStep(TEXT("wait for the monitor telemetry view and start a mission script"),[this](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		UCosmMonitorSubsystem* Monitor = World.GetSubsystem<UCosmMonitorSubsystem>();
		AVessel* Ship = Cast<AVessel>(PC.GetPawn());
		if (!Monitor || !Ship) { return true; }
		if (!Monitor->View.bTelemetryValid || Monitor->View.VizPanelsOpen!=2 || !Monitor->View.bVizHubOpen
			|| Monitor->View.ExportFile.IsEmpty())
		{
			return false;
		}
		UCosmFlightControlSubsystem* Control = World.GetSubsystem<UCosmFlightControlSubsystem>();
		FString Error;
		if (!TestTrue(TEXT("Mission script starts for the monitor autopilot view"),
			Control && Control->StartMissionScript(*Ship,TEXT("WAIT 600"),Error)))
		{
			AddInfo(Error);
		}
		return true;
	});
	Scenario->AddStep(TEXT("verify S14 telemetry fields, export flush and recent flight events"),[this,StartWall=0.0](ACosmPlayerController& PC) mutable
	{
		UWorld& World = *PC.GetWorld();
		UCosmMonitorSubsystem* Monitor = World.GetSubsystem<UCosmMonitorSubsystem>();
		UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(&PC);
		if (!Monitor || !Telemetry) { return true; }
		const bool bScriptEvent = Monitor->View.RecentEvents.ContainsByPredicate([](const FCosmMonitorEvent& Ev)
		{
			return Ev.Kind==TEXT("SCRIPT");
		});
		if (!bScriptEvent || !Monitor->View.AutopilotProgram.Contains(TEXT("MISSION")) || !Monitor->View.bAutopilotOwns)
		{
			if (StartWall == 0.0) { StartWall = FPlatformTime::Seconds(); }
			if (FPlatformTime::Seconds() - StartWall > 10.0)
			{
				AddError(TEXT("Timed out waiting for the mission script in the monitor telemetry view"));
				AddInfo(FString::Printf(TEXT("mview kind=%s phase=%s program=%s owns=%d events=%d telemetryEvents=%d viewEpoch=%.2f ut=%.2f"),
					*Monitor->View.TaskKind, *Monitor->View.TaskPhase, *Monitor->View.AutopilotProgram,
					Monitor->View.bAutopilotOwns ? 1 : 0, Monitor->View.RecentEvents.Num(), Telemetry->GetEvents().Num(),
					Monitor->View.Epoch, World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime()));
				for (const FCosmMonitorEvent& Ev : Monitor->View.RecentEvents)
				{
					AddInfo(FString::Printf(TEXT("view event %s %s %s"), *Ev.Kind, *Ev.Vessel, *Ev.Detail));
				}
				const TArray<FCosmTelemetryEvent>& AllEvents = Telemetry->GetEvents();
				for (int32 I = FMath::Max(0, AllEvents.Num() - 6); I < AllEvents.Num(); ++I)
				{
					AddInfo(FString::Printf(TEXT("tele event %s %s %s"), *AllEvents[I].KindText, *AllEvents[I].VesselName, *AllEvents[I].Detail));
				}
				return true;
			}
			return false;
		}
		TestTrue(TEXT("Telemetry snapshot valid"),Monitor->View.bTelemetryValid);
		TestEqual(TEXT("Task kind follows the running mission"),Monitor->View.TaskKind,FString(TEXT("MISSION SCRIPT")));
		TestTrue(TEXT("Task phase populated"),!Monitor->View.TaskPhase.IsEmpty());
		TestTrue(TEXT("Autopilot program mirrors the script"),Monitor->View.AutopilotProgram.Contains(TEXT("MISSION"))
			&& Monitor->View.bAutopilotOwns);
		TestTrue(TEXT("Visualization state mirrored"),Monitor->View.VizPanelsOpen==2
			&& Monitor->View.VizPanelsText.Contains(TEXT("VESSEL"))
			&& Monitor->View.VizPanelsText.Contains(TEXT("ORBIT")) && Monitor->View.bVizHubOpen);
		TestTrue(TEXT("Auto export state mirrored"),Monitor->View.bTelemetryExportOn
			&& !Monitor->View.ExportFile.IsEmpty() && Monitor->View.ExportedSamples>0);
		TestTrue(TEXT("Recent flight events include SCRIPT"),Monitor->View.RecentEvents.Num()>=1
			&& Monitor->View.RecentEvents.ContainsByPredicate([](const FCosmMonitorEvent& Ev)
			{
				return Ev.Kind==TEXT("SCRIPT") && !Ev.Vessel.IsEmpty() && !Ev.Detail.IsEmpty();
			}));
		TestTrue(TEXT("Resource/load summary finite"),Monitor->View.HeatLimitK>0.0
			&& FMath::IsFinite(Monitor->View.MaxJointUtilization) && FMath::IsFinite(Monitor->View.TotalDeltaVMps));
		Monitor->FlushTelemetryExport();
		TestTrue(TEXT("Flush telemetry export action reports rows"),Monitor->Message.Contains(TEXT("Flushed telemetry export"))
			&& Telemetry->GetExportedSampleRows()>0);
		FString LiveJson;
		const FString LivePath = FPaths::ProjectSavedDir() / TEXT("Telemetry")
			/ FString::Printf(TEXT("live-%u.json"),FPlatformProcess::GetCurrentProcessId());
		TestTrue(TEXT("Monitor live JSON readable"),FFileHelper::LoadFileToString(LiveJson,*LivePath));
		TestTrue(TEXT("Live JSON carries S14 telemetry fields"),LiveJson.Contains(TEXT("\"task_kind\""))
			&& LiveJson.Contains(TEXT("\"autopilot_program\"")) && LiveJson.Contains(TEXT("\"viz_panels_open\""))
			&& LiveJson.Contains(TEXT("\"viz_panels\"")) && LiveJson.Contains(TEXT("\"telemetry_export_file\""))
			&& LiveJson.Contains(TEXT("\"alarms\"")) && LiveJson.Contains(TEXT("\"recent_events\"")));
		PC.VizCancelAutopilot();
		PC.CloseVisualizationPanel(ECosmVizPanel::Vessel);
		PC.CloseVisualizationPanel(ECosmVizPanel::Orbit);
		if (PC.IsVisualizationHubOpen()) { Monitor->ToggleVisualizationHub(); }
		Monitor->Toggle();
		return true;
	},60.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMonitorLiveTest,"CosmFoundry.Monitor.Live",CosmGameplayTest::GameplayFlags)
bool FCosmMonitorLiveTest::RunTest(const FString&)
{
	auto* Scenario = new CosmGameplayTest::FGameplayScenario(*this,false);
	Scenario->AddStep(TEXT("start live capture and observe the world event bus"),[this](ACosmPlayerController& PC)
	{
		auto* Monitor=PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
		if (!TestNotNull(TEXT("Live subsystem"),Monitor)) { return true; }
		FString Error;
		if (!TestTrue(TEXT("Load test tasks"),Monitor->Runtime.Load(CosmObjectives::Examples(),Error))) { return true; }
		Monitor->Toggle();
		Monitor->Objects(true);
		// UObject itself is an abstract UCLASS, so the probe has to be a
		// concrete class that still lands under the subsystem's outer.
		auto* Probe = NewObject<UCosmSaveGame>(Monitor);
		Monitor->ScanObjects();
		TestTrue(TEXT("Object growth detected"),Probe && Monitor->NewObjects>0);
		Monitor->Objects(false);
		TestEqual(TEXT("Snapshot cleared"),Monitor->NewObjects,0);
		const uint32 World = PC.GetWorld()->GetUniqueID();
		const auto Ticket = CosmLive::Submit(World,TEXT("Probe"));
		CosmLive::StartJob(Ticket);
		CosmLive::FinishJob(Ticket);
		CosmLive::Consume(Ticket,TEXT("Applied"));
		const auto Jobs = CosmLive::Jobs(World);
		TestTrue(TEXT("Task lifecycle"),Jobs.Num()>0 && Jobs[0].Id==Ticket && Jobs[0].Thread!=0
			&& Jobs[0].Consumed>=Jobs[0].Finished && Jobs[0].Finished>=Jobs[0].Started && Jobs[0].State==TEXT("Applied"));
		Monitor->Run(2);
		PC.GetWorld()->GetSubsystem<UCosmosEventBusSubsystem>()->PublishSimple(ECosmEventChannels::BuildingPlaced,FVector::ZeroVector);
		Monitor->Record();
		return TestTrue(TEXT("Run started"),Monitor->IsRecording());
	});
	Scenario->AddStep(TEXT("collect actual frames"),[this](ACosmPlayerController& PC)
	{
		auto* M=PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
		if (M->History.Num()<7) { return false; }
		TestTrue(TEXT("Worst interval captured"), M->View.Window.WorstFrame>0 && M->View.Window.Count>0 && M->View.Window.WorstMs>0);
		TestTrue(TEXT("Live frame time"), M->View.Ms>0 && M->View.Peak>0 && M->View.Ram>0);
		TestTrue(TEXT("Native event drives objective"),M->Runtime.Tasks[2].Status==CosmObjectives::EStatus::Complete);
		TestTrue(TEXT("Real activity"),M->View.Modules[CosmLive::Vessel]>0);
		TestTrue(TEXT("S14 telemetry summary populated"), !M->View.TaskKind.IsEmpty()
			&& !M->View.AutopilotProgram.IsEmpty() && !M->View.ExportFile.IsEmpty() && FMath::IsFinite(M->View.HeatLimitK));
		if (FApp::CanEverRender()) { FScreenshotRequest::RequestScreenshot(TEXT("FlightMonitor"),true,false); }
		// Exercise the S14 monitor actions: one visualization window + the F2 hub.
		PC.OpenVisualizationPanel(ECosmVizPanel::Vessel);
		M->ToggleVisualizationHub();
		return true;
	});
	Scenario->AddStep(TEXT("finish and export"),[this,Frames=0,Retries=0](ACosmPlayerController& PC) mutable
	{
		auto* M=PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
		if (M->History.Num()<8 || !M->View.bVizHubOpen || M->View.VizPanelsOpen<1)
		{
			if (++Retries>900) { AddError(TEXT("Timed out waiting for the S14 monitor telemetry view")); return true; }
			return false;
		}
		if (++Frames<10) { return false; }
		TestTrue(TEXT("Visualization hub state mirrored"), M->View.bVizHubOpen && M->View.VizPanelsOpen==1
			&& M->View.VizPanelsText.Contains(TEXT("VESSEL")));
		TestTrue(TEXT("Vessel resources mirrored"), M->View.HeatLimitK>0.0 && M->View.TotalDeltaVMps>=0.0
			&& FMath::IsFinite(M->View.MaxJointUtilization) && FMath::IsFinite(M->View.NetPowerECPerSec));
		TestTrue(TEXT("Auto export state mirrored"), M->View.bTelemetryExportOn && M->View.ExportedSamples>0);
		M->FlushTelemetryExport();
		TestTrue(TEXT("Flush telemetry action reports export"), M->Message.Contains(TEXT("Flushed telemetry export")));
		FString LiveJson;
		const FString LivePath = FPaths::ProjectSavedDir() / TEXT("Telemetry")
			/ FString::Printf(TEXT("live-%u.json"), FPlatformProcess::GetCurrentProcessId());
		TestTrue(TEXT("Monitor live JSON readable"), FFileHelper::LoadFileToString(LiveJson, *LivePath));
		TestTrue(TEXT("Live JSON carries S14 telemetry fields"), LiveJson.Contains(TEXT("\"task_kind\""))
			&& LiveJson.Contains(TEXT("\"autopilot_program\"")) && LiveJson.Contains(TEXT("\"viz_panels_open\""))
			&& LiveJson.Contains(TEXT("\"telemetry_export_file\"")) && LiveJson.Contains(TEXT("\"recent_events\"")));
		PC.CloseVisualizationPanel(ECosmVizPanel::Vessel);
		M->ToggleVisualizationHub();
		const FString Id=M->CaptureId;
		M->Record();
		M->Toggle();
		const FString Dir = FPaths::ProjectSavedDir() / TEXT("TestReports/Performance/Live") / Id;
		AddInfo(Dir);
		TestTrue(TEXT("Exported CSV"),FPaths::FileExists(Dir / TEXT("Metrics.csv")));
		FString Summary, Csv;
		TestTrue(TEXT("Exported JSON"),FFileHelper::LoadFileToString(Summary,*(Dir / TEXT("Summary.json"))));
		TestTrue(TEXT("Read exported frames"),FFileHelper::LoadFileToString(Csv,*(Dir / TEXT("Metrics.csv"))));
		TestTrue(TEXT("Peak memory sampled"),Summary.Contains(TEXT("cosm.engine.memory.peak_mb")) && Csv.Contains(TEXT("cosm.engine.memory.peak_mb")));
		TestTrue(TEXT("Real time recorded"),Summary.Contains(TEXT("cosm.live.wall_ms")));
		TestTrue(TEXT("Module timings"),Summary.Contains(TEXT("cosm.live.vessel_ms")));
		if (M->View.Gpu >= 0)
		{
			TestTrue(TEXT("Available GPU times exported"),Csv.Contains(TEXT("cosm.engine.frame.gpu_frame_ms"))
				&& Summary.Contains(TEXT("cosm.engine.frame.gpu_frame_ms")));
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}
#endif
