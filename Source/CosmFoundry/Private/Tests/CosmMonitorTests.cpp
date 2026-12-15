#if WITH_DEV_AUTOMATION_TESTS
#include "CosmGameplayScenario.h"
#include "Misc/App.h"
#include "CosmMonitorSubsystem.h"
#include "CosmCareerSubsystem.h"
#include "CosmSaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "CosmosEventBus.h"
#include "CosmTimeSubsystem.h"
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
		if (FApp::CanEverRender()) { FScreenshotRequest::RequestScreenshot(TEXT("FlightMonitor"),true,false); }
		return true;
	});
	Scenario->AddStep(TEXT("finish and export"),[this,Frames=0](ACosmPlayerController& PC) mutable
	{
		if (++Frames<10) { return false; }
		auto* M=PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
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
