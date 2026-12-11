#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Async/ParallelFor.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselAssembler.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Performance/CosmPerf.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	constexpr EAutomationTestFlags PerfTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	const FCosmPerfMetricSummary* FindMetric(
		const FCosmPerfRunReport& Report, const TCHAR* Name)
	{
		const FName Wanted(Name);
		return Report.Metrics.FindByPredicate(
			[Wanted](const FCosmPerfMetricSummary& Metric)
			{
				return Metric.Name == Wanted;
			});
	}

	void ResetPerfState()
	{
		if (CosmPerf::IsRunning())
		{
			CosmPerf::EndRun();
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfApiLifecycleTest,
	"CosmFoundry.Performance.ApiLifecycle",
	PerfTestFlags)

bool FCosmPerfApiLifecycleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const ECosmPerfMode PreviousMode = CosmPerf::GetMode();
	ResetPerfState();

	FCosmPerfRunMetadata Metadata;
	Metadata.ScenarioId = TEXT("PERF-TEST-LIFECYCLE");
	Metadata.Mode = ECosmPerfMode::Counters;
	Metadata.Seed = 12345;
	Metadata.WarmupFrames = 2;
	if (!TestTrue(TEXT("BeginRun accepts a fresh run"), CosmPerf::BeginRun(Metadata)))
	{
		CosmPerf::SetMode(PreviousMode);
		return false;
	}
	TestTrue(TEXT("Run is active"), CosmPerf::IsRunning());
	TestTrue(TEXT("Counters mode is capturing"), CosmPerf::IsCapturing());
	TestFalse(TEXT("Counters mode is not Trace"), CosmPerf::IsTrace());
	TestFalse(TEXT("Run id is generated"), CosmPerf::GetRunId().IsEmpty());
	TestEqual(TEXT("Scenario id is preserved"), CosmPerf::GetScenarioId(),
		FString(TEXT("PERF-TEST-LIFECYCLE")));

	const CosmPerf::FCosmPerfMetricHandle Counter = CosmPerf::RegisterMetric(
		TEXT("test.lifecycle.counter"),
		ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Test"));
	const CosmPerf::FCosmPerfMetricHandle Gauge = CosmPerf::RegisterMetric(
		TEXT("test.lifecycle.gauge"),
		ECosmPerfMetricType::Gauge, TEXT("ratio"), TEXT("Test"));
	const CosmPerf::FCosmPerfMetricHandle Duration = CosmPerf::RegisterMetric(
		TEXT("test.lifecycle.duration_ms"),
		ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Test"));
	const CosmPerf::FCosmPerfMetricHandle Event = CosmPerf::RegisterMetric(
		TEXT("test.lifecycle.event"),
		ECosmPerfMetricType::Event, TEXT("event"), TEXT("Test"));

	TestTrue(TEXT("Metric handles are valid"),
		Counter.IsValid() && Gauge.IsValid() && Duration.IsValid() && Event.IsValid());

	CosmPerf::AddCounter(Counter, 3);
	CosmPerf::AddCounter(Counter, 2);
	CosmPerf::SetGauge(Gauge, 7.5);
	CosmPerf::RecordDuration(Duration, 1.25);
	CosmPerf::RecordDuration(Duration, 2.75);
	CosmPerf::AddEvent(Event);
	CosmPerf::AddEvent(Event);
	CosmPerf::AddAssertion(TEXT("finite_state"), true, TEXT("test"));

	CosmPerf::EndRun();
	TestFalse(TEXT("Run is no longer active"), CosmPerf::IsRunning());
	TestFalse(TEXT("Capture stopped"), CosmPerf::IsCapturing());

	const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
	TestEqual(TEXT("Assertions pass"), Report.Result, FString(TEXT("PASS")));
	TestEqual(TEXT("One assertion is recorded"), Report.Assertions.Num(), 1);

	const FCosmPerfMetricSummary* CounterSummary =
		FindMetric(Report, TEXT("test.lifecycle.counter"));
	if (TestNotNull(TEXT("Counter metric is exported"), CounterSummary))
	{
		TestEqual(TEXT("Counter records two adds"), CounterSummary->Count, static_cast<int64>(2));
		TestEqual(TEXT("Counter sums its deltas"), CounterSummary->Sum, 5.0);
	}

	const FCosmPerfMetricSummary* GaugeSummary =
		FindMetric(Report, TEXT("test.lifecycle.gauge"));
	if (TestNotNull(TEXT("Gauge metric is exported"), GaugeSummary))
	{
		TestEqual(TEXT("Gauge records its last value"), GaugeSummary->Last, 7.5);
	}

	const FCosmPerfMetricSummary* DurationSummary =
		FindMetric(Report, TEXT("test.lifecycle.duration_ms"));
	if (TestNotNull(TEXT("Duration metric is exported"), DurationSummary))
	{
		TestEqual(TEXT("Duration count"), DurationSummary->Count, static_cast<int64>(2));
		TestEqual(TEXT("Duration mean"), DurationSummary->Mean, 2.0);
		TestEqual(TEXT("Duration p99 is the max sample"), DurationSummary->P99, 2.75);
	}

	const FCosmPerfMetricSummary* EventSummary =
		FindMetric(Report, TEXT("test.lifecycle.event"));
	if (TestNotNull(TEXT("Event metric is exported"), EventSummary))
	{
		TestEqual(TEXT("Event count"), EventSummary->Count, static_cast<int64>(2));
	}
	TestTrue(TEXT("Event records are exported"), Report.Events.Num() >= 2);

	CosmPerf::SetMode(PreviousMode);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfThreadSafetyTest,
	"CosmFoundry.Performance.ThreadSafety",
	PerfTestFlags)

bool FCosmPerfThreadSafetyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const ECosmPerfMode PreviousMode = CosmPerf::GetMode();
	ResetPerfState();

	FCosmPerfRunMetadata Metadata;
	Metadata.ScenarioId = TEXT("PERF-TEST-THREADS");
	Metadata.Mode = ECosmPerfMode::Counters;
	if (!TestTrue(TEXT("Begin threaded run"), CosmPerf::BeginRun(Metadata)))
	{
		CosmPerf::SetMode(PreviousMode);
		return false;
	}

	const CosmPerf::FCosmPerfMetricHandle Counter = CosmPerf::RegisterMetric(
		TEXT("test.thread.counter"),
		ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Test"));

	constexpr int32 Threads = 4;
	constexpr int32 PerThread = 2000;
	ParallelFor(Threads, [Counter](int32)
	{
		for (int32 Index = 0; Index < PerThread; ++Index)
		{
			CosmPerf::AddCounter(Counter, 1);
		}
	});

	CosmPerf::EndRun();
	const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
	const FCosmPerfMetricSummary* Summary =
		FindMetric(Report, TEXT("test.thread.counter"));
	if (TestNotNull(TEXT("Thread counter metric exists"), Summary))
	{
		TestEqual(TEXT("All thread-local adds are aggregated"),
			Summary->Sum, static_cast<double>(Threads * PerThread));
		TestEqual(TEXT("No threaded samples are dropped"), Report.DroppedSamples, 0);
	}

	CosmPerf::SetMode(PreviousMode);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfBufferOverflowTest,
	"CosmFoundry.Performance.BufferOverflow",
	PerfTestFlags)

bool FCosmPerfBufferOverflowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const ECosmPerfMode PreviousMode = CosmPerf::GetMode();
	ResetPerfState();

	FCosmPerfRunMetadata Metadata;
	Metadata.ScenarioId = TEXT("PERF-TEST-OVERFLOW");
	Metadata.Mode = ECosmPerfMode::Counters;
	if (!TestTrue(TEXT("Begin overflow run"), CosmPerf::BeginRun(Metadata)))
	{
		CosmPerf::SetMode(PreviousMode);
		return false;
	}

	// Events are never downsampled, so they exercise the real full-buffer
	// path; duration metrics use deterministic downsampling instead.
	const CosmPerf::FCosmPerfMetricHandle Event = CosmPerf::RegisterMetric(
		TEXT("test.overflow.event"),
		ECosmPerfMetricType::Event, TEXT("event"), TEXT("Test"));
	constexpr int32 SampleCount = 140000;
	for (int32 Index = 0; Index < SampleCount; ++Index)
	{
		CosmPerf::AddEvent(Event);
	}

	CosmPerf::EndRun();
	const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
	TestTrue(TEXT("Overflow is reported, not hidden"), Report.DroppedSamples > 0);
	const FCosmPerfMetricSummary* Summary =
		FindMetric(Report, TEXT("test.overflow.event"));
	if (TestNotNull(TEXT("Overflow metric exists"), Summary))
	{
		TestEqual(TEXT("Aggregate count includes all calls"),
			Summary->Count, static_cast<int64>(SampleCount));
		TestTrue(TEXT("Dropped distribution samples are counted"),
			Summary->Dropped > 0);
	}
	TestEqual(TEXT("Overflow downgrades the result with a warning"),
		Report.Result, FString(TEXT("WARNING")));

	CosmPerf::SetMode(PreviousMode);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfExportTest,
	"CosmFoundry.Performance.ExportReports",
	PerfTestFlags)

bool FCosmPerfExportTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const ECosmPerfMode PreviousMode = CosmPerf::GetMode();
	ResetPerfState();

	FCosmPerfRunMetadata Metadata;
	Metadata.ScenarioId = TEXT("PERF-TEST-EXPORT");
	Metadata.Mode = ECosmPerfMode::Counters;
	Metadata.GitCommit = TEXT("test-commit");
	Metadata.GitBranch = TEXT("test-branch");
	if (!TestTrue(TEXT("Begin export run"), CosmPerf::BeginRun(Metadata)))
	{
		CosmPerf::SetMode(PreviousMode);
		return false;
	}

	const CosmPerf::FCosmPerfMetricHandle Counter = CosmPerf::RegisterMetric(
		TEXT("test.export.counter"),
		ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Test"));
	CosmPerf::AddCounter(Counter, 4);
	CosmPerf::AddAssertion(TEXT("export_ok"), true, TEXT("test"));
	CosmPerf::EndRun();

	const FString Directory = FPaths::Combine(
		FPaths::ProjectSavedDir(),
		TEXT("TestReports/Performance"),
		TEXT("ApiTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FString Error;
	const bool bExported = CosmPerf::Export(Directory, Error);
	TestTrue(TEXT("Export succeeds"), bExported);
	if (!bExported)
	{
		TestTrue(*FString::Printf(TEXT("Export error: %s"), *Error), false);
		CosmPerf::SetMode(PreviousMode);
		return false;
	}

	const FString SummaryPath = FPaths::Combine(Directory, TEXT("Summary.json"));
	const FString CsvPath = FPaths::Combine(Directory, TEXT("Metrics.csv"));
	TestTrue(TEXT("Summary.json exists"), IFileManager::Get().FileExists(*SummaryPath));
	TestTrue(TEXT("Metrics.csv exists"), IFileManager::Get().FileExists(*CsvPath));

	FString JsonText;
	if (TestTrue(TEXT("Read Summary.json"),
		FFileHelper::LoadFileToString(JsonText, *SummaryPath)))
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
		if (TestTrue(TEXT("Summary.json parses"), FJsonSerializer::Deserialize(Reader, Root)))
		{
			TestEqual(TEXT("Report schema version"), Root->GetIntegerField(TEXT("schema_version")), 1);
			TestEqual(TEXT("Run id round-trips"), Root->GetStringField(TEXT("run_id")),
				CosmPerf::GetLastReport().Metadata.RunId);
			const TSharedPtr<FJsonObject>* Metrics = nullptr;
			if (TestTrue(TEXT("Metrics object exists"),
				Root->TryGetObjectField(TEXT("metrics"), Metrics) && Metrics))
			{
				TestTrue(TEXT("Export metric is present"),
					(*Metrics)->HasField(TEXT("test.export.counter")));
			}
		}
	}

	FString CsvText;
	if (TestTrue(TEXT("Read Metrics.csv"), FFileHelper::LoadFileToString(CsvText, *CsvPath)))
	{
		TestTrue(TEXT("CSV has the stable header"),
			CsvText.StartsWith(TEXT("run_id,scenario_id,sample_index,frame_index,wall_time_seconds,universe_time_seconds,metric_name,metric_value,unit,category")));
	}

	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	CosmPerf::SetMode(PreviousMode);
	return true;
}

namespace
{
	/**
	 * Latent world smoke: starts a real performance run in the normal game
	 * world, lets the time/orbit/origin instrumentation collect for a few
	 * seconds, then exports the report. This is the first end-to-end check
	 * that the API is wired into the actual simulation, not only unit tests.
	 */
	class FCosmPerfWorldSmokeCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FCosmPerfWorldSmokeCommand(
			FAutomationTestBase& InTest,
			bool bInPqsDrop = false,
			bool bInOrbitalScale = false,
			int32 InVesselCount = 100)
			: Test(InTest)
			, bPqsDrop(bInPqsDrop)
			, bOrbitalScale(bInOrbitalScale)
			, VesselCount(InVesselCount)
		{
			double DropAltitudeM = 10000.0;
			FParse::Value(FCommandLine::Get(), TEXT("CosmPerfDropAltitude="), DropAltitudeM);
			PqsDropAltitudeM = FMath::Clamp(DropAltitudeM, 1000.0, 120000.0);
		}

		virtual bool Update() override
		{
			if (Test.HasAnyErrors())
			{
				return true;
			}

			const double Now = FPlatformTime::Seconds();
			if (Deadline == 0.0)
			{
				Deadline = Now + 90.0;
			}

			UWorld* World = nullptr;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.WorldType == EWorldType::Game
					&& Context.World() && Context.World()->HasBegunPlay())
				{
					World = Context.World();
					break;
				}
			}
			if (!World)
			{
				if (Now > Deadline)
				{
					Test.AddError(TEXT("Timed out waiting for a game world"));
					return true;
				}
				return false;
			}

			ACosmPlayerController* Controller =
				Cast<ACosmPlayerController>(World->GetFirstPlayerController());
			if (!Controller)
			{
				if (Now > Deadline)
				{
					Test.AddError(TEXT("Timed out waiting for ACosmPlayerController"));
					return true;
				}
				return false;
			}

			if (!bStarted)
			{
				if (!Cast<AVessel>(Controller->GetPawn()))
				{
					Controller->CosmPossessVessel();
				}
				if (!Test.TestTrue(TEXT("World smoke possesses a vessel"),
					Cast<AVessel>(Controller->GetPawn()) != nullptr))
				{
					return true;
				}

				if (CosmPerf::IsRunning())
				{
					CosmPerf::EndRun();
				}
				FCosmPerfRunMetadata Metadata;
				Metadata.ScenarioId = bOrbitalScale
					? TEXT("PERF-002-ORBITAL-SCALE")
					: (bPqsDrop
						? TEXT("PERF-007-PQS-SMOKE")
						: TEXT("PERF-001-WORLD-SMOKE"));
				FString ScenarioOverride;
				if (FParse::Value(FCommandLine::Get(),
					TEXT("CosmPerfScenario="), ScenarioOverride)
					&& !ScenarioOverride.IsEmpty())
				{
					Metadata.ScenarioId = ScenarioOverride;
				}
				Metadata.Mode = ECosmPerfMode::Counters;
				Metadata.MapOrWorld = World->GetMapName();
				Metadata.WarmupSeconds = 0.0;
				Metadata.MeasureSeconds = bOrbitalScale ? 5.0 : (bPqsDrop ? 8.0 : 3.0);
				float MeasureOverride = 0.0f;
				if (FParse::Value(FCommandLine::Get(),
					TEXT("CosmPerfMeasureSeconds="), MeasureOverride)
					&& MeasureOverride > 0.0f)
				{
					Metadata.MeasureSeconds = MeasureOverride;
				}
				Metadata.Iterations = 1;
				if (!Test.TestTrue(TEXT("World smoke starts a run"),
					CosmPerf::BeginRun(Metadata)))
				{
					return true;
				}
				if (bOrbitalScale)
				{
					Controller->CosmSignalSatelliteStress(VesselCount);
				}
				else if (bPqsDrop)
				{
					if (AVessel* Vessel = Cast<AVessel>(Controller->GetPawn()))
					{
						FString Message;
						Vessel->DropAtAltitude(PqsDropAltitudeM, Message);
						Test.AddInfo(FString::Printf(
							TEXT("PQS smoke drop: %s"), *Message));
					}
				}
				else
				{
					// Put the measured vessel on a stable rails orbit so the
					// base smoke also exercises AdvanceRails rather than only
					// the manual integrator.
					Controller->CosmOrbitBody(TEXT("Foundry-1"), 200.0f);
				}
				StartedSec = Now;
				MeasureSeconds = Metadata.MeasureSeconds;
				bStarted = true;
				return false;
			}

			if (Now - StartedSec < MeasureSeconds)
			{
				return false;
			}

			CosmPerf::EndRun();
			const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
			Test.TestTrue(TEXT("World smoke captured frame samples"),
				Report.FrameSamples.Num() > 0);

			const FCosmPerfMetricSummary* StepCount =
				FindMetric(Report, TEXT("cosm.core.time.step_count"));
			Test.TestTrue(TEXT("Time step counter is populated"),
				StepCount && StepCount->Count > 0);

			const FCosmPerfMetricSummary* KeplerCount =
				FindMetric(Report, TEXT("cosm.orbital.kepler_solve_count"));
			Test.TestTrue(TEXT("Kepler solve counter is populated"),
				KeplerCount && KeplerCount->Count > 0);

			const FCosmPerfMetricSummary* FrameDrag =
				FindMetric(Report, TEXT("cosm.core.origin.frame_drag_ms"));
			Test.TestTrue(TEXT("Origin frame drag is measured"),
				FrameDrag && FrameDrag->Count > 0);

			const FCosmPerfMetricSummary* VesselTicks =
				FindMetric(Report, TEXT("cosm.vessel.tick_count"));
			Test.TestTrue(TEXT("Vessel tick instrumentation is populated"),
				VesselTicks && VesselTicks->Count > 0);

			if (!bPqsDrop && !bOrbitalScale)
			{
				const FCosmPerfMetricSummary* RailsUpdates =
					FindMetric(Report, TEXT("cosm.vessel.rails_update_count"));
				Test.TestTrue(TEXT("Rails update instrumentation is populated"),
					RailsUpdates && RailsUpdates->Count > 0);
			}

			if (bOrbitalScale)
			{
				const FCosmPerfMetricSummary* Records =
					FindMetric(Report, TEXT("cosm.vessel.record_count"));
				Test.TestTrue(TEXT("Orbital scale creates swarm records"),
					Records && Records->Last == VesselCount);
				const FCosmPerfMetricSummary* Active =
					FindMetric(Report, TEXT("cosm.vessel.active_actor_count"));
				Test.TestTrue(TEXT("Automatic promotion stays within the near-field actor budget"),
					Active && Active->Count > 0 && Active->Max <= 8);
				const FCosmPerfMetricSummary* SwarmUpdates =
					FindMetric(Report, TEXT("cosm.vessel.swarm_update_ms"));
				Test.TestTrue(TEXT("Swarm orbit update is measured"),
					SwarmUpdates && SwarmUpdates->Count > 0);
				Controller->CosmSignalSatelliteClear();
			}

			const FCosmPerfMetricSummary* PqsTicks =
				FindMetric(Report, TEXT("cosm.planetary.pqs.tick_count"));
			Test.TestTrue(TEXT("PQS tick instrumentation is populated"),
				PqsTicks && PqsTicks->Count > 0);

			if (bPqsDrop)
			{
				const FCosmPerfMetricSummary* Quadtree =
					FindMetric(Report, TEXT("cosm.planetary.pqs.quadtree_ms"));
				Test.TestTrue(TEXT("PQS quadtree update is measured"),
					Quadtree && Quadtree->Count > 0);
				const FCosmPerfMetricSummary* ChunkBuilds =
					FindMetric(Report, TEXT("cosm.planetary.pqs.chunk_build_count"));
				Test.TestTrue(TEXT("PQS chunk builds are measured"),
					ChunkBuilds && ChunkBuilds->Count > 0);
			}

			FString Error;
			const bool bExported = CosmPerf::Export(FString(), Error);
			Test.TestTrue(TEXT("World smoke exports its report"), bExported);
			if (!bExported)
			{
				Test.AddError(Error);
				return true;
			}

			const FString SummaryPath = FPaths::Combine(
				FPaths::ProjectSavedDir(),
				TEXT("TestReports/Performance"),
				Report.Metadata.ScenarioId,
				Report.Metadata.RunId,
				TEXT("Summary.json"));
			Test.TestTrue(TEXT("World smoke wrote Summary.json"),
				IFileManager::Get().FileExists(*SummaryPath));
			return true;
		}

	private:
		FAutomationTestBase& Test;
		double Deadline = 0.0;
		double StartedSec = 0.0;
		double MeasureSeconds = 3.0;
		double PqsDropAltitudeM = 10000.0;
		bool bStarted = false;
		bool bPqsDrop = false;
		bool bOrbitalScale = false;
		int32 VesselCount = 100;
	};

	constexpr EAutomationTestFlags WorldSmokeFlags =
		EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfWorldSmokeTest,
	"CosmFoundry.Performance.WorldSmoke",
	WorldSmokeFlags)

bool FCosmPerfWorldSmokeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddCommand(new FCosmPerfWorldSmokeCommand(*this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfPqsSmokeTest,
	"CosmFoundry.Performance.PQSSmoke",
	WorldSmokeFlags)

bool FCosmPerfPqsSmokeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddCommand(new FCosmPerfWorldSmokeCommand(*this, true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfOrbitalScaleSmokeTest,
	"CosmFoundry.Performance.OrbitalScaleSmoke",
	WorldSmokeFlags)

bool FCosmPerfOrbitalScaleSmokeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	int32 VesselCount = 100;
	FParse::Value(FCommandLine::Get(), TEXT("CosmPerfVesselCount="), VesselCount);
	VesselCount = FMath::Clamp(VesselCount, 1, 50000);
	AddCommand(new FCosmPerfWorldSmokeCommand(*this, false, true, VesselCount));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
