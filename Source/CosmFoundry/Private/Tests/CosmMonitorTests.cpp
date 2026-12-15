#if WITH_DEV_AUTOMATION_TESTS
#include "CosmGameplayScenario.h"
#include "Misc/App.h"
#include "CosmMonitorSubsystem.h"
#include "CosmosEventBus.h"
#include "CosmTimeSubsystem.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"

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
		Monitor->Run(2);
		PC.GetWorld()->GetSubsystem<UCosmosEventBusSubsystem>()->PublishSimple(ECosmEventChannels::BuildingPlaced,FVector::ZeroVector);
		Monitor->Record();
		return TestTrue(TEXT("Run started"),Monitor->IsRecording());
	});
	Scenario->AddStep(TEXT("collect actual frames"),[this](ACosmPlayerController& PC)
	{
		auto* M=PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
		if (M->History.Num()<7) { return false; }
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
