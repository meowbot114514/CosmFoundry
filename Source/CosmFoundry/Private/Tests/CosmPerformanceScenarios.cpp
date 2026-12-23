#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselSimulationSubsystem.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "CosmSun.h"
#include "CosmKepler.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Performance/CosmPerf.h"

namespace
{
	constexpr EAutomationTestFlags ScenarioWorldFlags =
		EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	const FCosmPerfMetricSummary* FindScenarioMetric(
		const FCosmPerfRunReport& Report, const TCHAR* Name)
	{
		const FName Wanted(Name);
		return Report.Metrics.FindByPredicate(
			[Wanted](const FCosmPerfMetricSummary& Metric)
			{
				return Metric.Name == Wanted;
			});
	}

	UWorld* FindPerfGameWorld()
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::Game
				&& Context.World() && Context.World()->HasBegunPlay())
			{
				return Context.World();
			}
		}
		return nullptr;
	}

	bool FindHomeBody(UCosmOrbitSubsystem* Orbit, FCosmBodyInfo& OutBody)
	{
		if (!Orbit)
		{
			return false;
		}
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		const FCosmBodyInfo* Home = Bodies.FindByPredicate(
			[](const FCosmBodyInfo& Body)
			{
				return Body.Name == FName(TEXT("Foundry-1"));
			});
		if (Home)
		{
			OutBody = *Home;
			return true;
		}
		return false;
	}

	/**
	 * Shared prerequisites of the fleet solar tests. A missing world, subsystem
	 * or home body is a hard error: silently reporting success used to hide
	 * broken automation (handoff 2026-12-13, S0b).
	 */
	struct FSolarFixture
	{
		UWorld* World = nullptr;
		UCosmOrbitSubsystem* Orbit = nullptr;
		UCosmVesselSimulationSubsystem* Sim = nullptr;
		UCosmTimeSubsystem* Time = nullptr;
		FCosmBodyInfo Home;
	};

	bool ResolveSolarFixture(UWorld* World, FSolarFixture& OutFixture, FString& OutError)
	{
		OutFixture = FSolarFixture();
		if (!World)
		{
			OutError = TEXT("requires a running game world; run this test with -Game");
			return false;
		}
		OutFixture.World = World;
		OutFixture.Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
		OutFixture.Sim = World->GetSubsystem<UCosmVesselSimulationSubsystem>();
		OutFixture.Time = World->GetSubsystem<UCosmTimeSubsystem>();
		if (!OutFixture.Orbit)
		{
			OutError = TEXT("found no UCosmOrbitSubsystem on the game world");
			return false;
		}
		if (!OutFixture.Sim)
		{
			OutError = TEXT("found no UCosmVesselSimulationSubsystem on the game world");
			return false;
		}
		if (!OutFixture.Time)
		{
			OutError = TEXT("found no UCosmTimeSubsystem on the game world");
			return false;
		}
		if (!FindHomeBody(OutFixture.Orbit, OutFixture.Home))
		{
			OutError = TEXT("found no Foundry-1 body in the orbit registry");
			return false;
		}
		return true;
	}

	double ParseDoubleParam(const TCHAR* Key, double DefaultValue)
	{
		double Value = DefaultValue;
		FParse::Value(FCommandLine::Get(), Key, Value);
		return Value;
	}

	int32 ParseIntParam(const TCHAR* Key, int32 DefaultValue)
	{
		int32 Value = DefaultValue;
		FParse::Value(FCommandLine::Get(), Key, Value);
		return Value;
	}

	void ApplyScenarioOverride(FCosmPerfRunMetadata& Metadata)
	{
		FString Scenario;
		if (FParse::Value(FCommandLine::Get(), TEXT("CosmPerfScenario="), Scenario)
			&& !Scenario.IsEmpty())
		{
			Metadata.ScenarioId = Scenario;
		}
	}

	bool ExportScenarioReport(
		FAutomationTestBase& Test, const FCosmPerfRunReport& Report,
		const TCHAR* Label)
	{
		FString Error;
		const bool bExported = CosmPerf::Export(FString(), Error);
		Test.TestTrue(
			*FString::Printf(TEXT("%s exports its report"), Label), bExported);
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
		Test.TestTrue(
			*FString::Printf(TEXT("%s wrote Summary.json"), Label),
			IFileManager::Get().FileExists(*SummaryPath));
		return true;
	}

	/**
	 * PERF-003: request 1x/10x/100x/1000x on a rails vessel, wait a short
	 * window at each rate, and assert requested/effective/measured are
	 * consistent and finite. Each rate publishes its own gauges so the report
	 * keeps per-rate values instead of only the final gauge.
	 */
	class FCosmPerfTimeWarpCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FCosmPerfTimeWarpCommand(FAutomationTestBase& InTest)
			: Test(InTest)
		{
			FString Spec;
			if (FParse::Value(FCommandLine::Get(), TEXT("CosmPerfWarpRates="), Spec))
			{
				// FParse stops at comma on some command lines; accept both
				// separators and normalize to '+'.
				Spec.ReplaceCharInline(TEXT(','), TEXT('+'));
				TArray<FString> Parts;
				Spec.ParseIntoArray(Parts, TEXT("+"), true);
				for (const FString& Part : Parts)
				{
					const double Rate = FCString::Atod(*Part.TrimStartAndEnd());
					if (Rate > 0.0)
					{
						Rates.Add(Rate);
					}
				}
			}
			if (Rates.IsEmpty())
			{
				Rates = { 1.0, 10.0, 100.0, 1000.0 };
			}
			StepSeconds = FMath::Clamp(
				ParseDoubleParam(TEXT("CosmPerfWarpStepSeconds="), 0.5), 0.1, 5.0);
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
				Deadline = Now + 120.0;
			}

			UWorld* World = FindPerfGameWorld();
			ACosmPlayerController* Controller = World
				? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
			if (!World || !Controller)
			{
				if (Now > Deadline)
				{
					Test.AddError(TEXT("TimeWarp: timed out waiting for game world/controller"));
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
				if (!Test.TestTrue(TEXT("TimeWarp possesses a vessel"),
					Cast<AVessel>(Controller->GetPawn()) != nullptr))
				{
					return true;
				}
				Controller->CosmOrbitBody(TEXT("Foundry-1"), 200.0f);
				Time = World->GetSubsystem<UCosmTimeSubsystem>();
				if (!Test.TestTrue(TEXT("TimeWarp has a time subsystem"), Time != nullptr))
				{
					return true;
				}

				FCosmPerfRunMetadata Metadata;
				Metadata.ScenarioId = TEXT("PERF-003");
				ApplyScenarioOverride(Metadata);
				Metadata.Mode = ECosmPerfMode::Counters;
				Metadata.MapOrWorld = World->GetMapName();
				Metadata.MeasureSeconds = Rates.Num() * StepSeconds;
				Metadata.Iterations = 1;
				if (!Test.TestTrue(TEXT("TimeWarp starts a run"),
					CosmPerf::BeginRun(Metadata)))
				{
					return true;
				}

				RateIndex = 0;
				AccumRealDelta = 0.0;
				ApplyRate(Rates[0]);
				StepStart = Now;
				StepUniverseStart = Time->GetUniverseTime();
				bStarted = true;
				return false;
			}

			if (Time)
			{
				AccumRealDelta += Time->GetLastStep().RealDeltaTimeSec;
			}
			if (Now - StepStart < StepSeconds)
			{
				return false;
			}

			EvaluateRate(Rates[RateIndex], Now);
			++RateIndex;
			if (RateIndex < Rates.Num())
			{
				ApplyRate(Rates[RateIndex]);
				StepStart = Now;
				StepUniverseStart = Time->GetUniverseTime();
				AccumRealDelta = 0.0;
				return false;
			}

			Test.TestTrue(TEXT("TimeWarp evaluated all configured rates"),
				RateIndex == Rates.Num());
			TArray<FString> RateTexts;
			for (const double Rate : Rates)
			{
				RateTexts.Add(FString::Printf(TEXT("%g"), Rate));
			}
			Test.AddInfo(FString::Printf(
				TEXT("TimeWarp configured rates: %s"),
				*FString::Join(RateTexts, TEXT(","))));
			ApplyRate(1.0);
			CosmPerf::EndRun();
			const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
			Test.TestTrue(TEXT("TimeWarp captured frame samples"),
				Report.FrameSamples.Num() > 0);
			const FCosmPerfMetricSummary* Measured =
				FindScenarioMetric(Report, TEXT("cosm.core.time.measured_warp_ratio"));
			Test.TestTrue(TEXT("TimeWarp measured-warp gauge is populated"),
				Measured && Measured->Count > 0);
			return ExportScenarioReport(Test, Report, TEXT("TimeWarp"));
		}

	private:
		void ApplyRate(double Rate)
		{
			if (Time)
			{
				Time->SetWarpRate(Rate);
			}
		}

		void EvaluateRate(double Rate, double Now)
		{
			const double WallDelta = Now - StepStart;
			const double RealDelta = AccumRealDelta > UE_SMALL_NUMBER
				? AccumRealDelta : WallDelta;
			const double UniDelta = Time->GetUniverseTime() - StepUniverseStart;
			const double Requested = Time->GetRequestedWarpRate();
			const double Effective = Time->GetEffectiveWarpRate();
			const double Measured = RealDelta > UE_SMALL_NUMBER
				? UniDelta / RealDelta : 0.0;

			const FString Key = FString::Printf(
				TEXT("cosm.scenario.timewarp.rate_%d"), FMath::RoundToInt(Rate));
			const CosmPerf::FCosmPerfMetricHandle RequestedHandle =
				CosmPerf::RegisterMetric(
					*(Key + TEXT(".requested_ratio")),
					ECosmPerfMetricType::Gauge, TEXT("ratio"),
					TEXT("Scenario.TimeWarp"));
			const CosmPerf::FCosmPerfMetricHandle EffectiveHandle =
				CosmPerf::RegisterMetric(
					*(Key + TEXT(".effective_ratio")),
					ECosmPerfMetricType::Gauge, TEXT("ratio"),
					TEXT("Scenario.TimeWarp"));
			const CosmPerf::FCosmPerfMetricHandle MeasuredHandle =
				CosmPerf::RegisterMetric(
					*(Key + TEXT(".measured_ratio")),
					ECosmPerfMetricType::Gauge, TEXT("ratio"),
					TEXT("Scenario.TimeWarp"));
			CosmPerf::SetGauge(RequestedHandle, Requested);
			CosmPerf::SetGauge(EffectiveHandle, Effective);
			CosmPerf::SetGauge(MeasuredHandle, Measured);

			const FString Prefix = FString::Printf(TEXT("TimeWarp %gx"), Rate);
			Test.TestTrue(
				*FString::Printf(TEXT("%s: requested is finite and matches"), *Prefix),
				FMath::IsFinite(Requested)
					&& FMath::Abs(Requested - Rate) <= FMath::Max(0.01 * Rate, 0.1));
			Test.TestTrue(
				*FString::Printf(TEXT("%s: effective is finite and not above requested"), *Prefix),
				FMath::IsFinite(Effective) && Effective <= Rate * 1.01 + 0.1);
			Test.TestTrue(
				*FString::Printf(TEXT("%s: measured follows effective"), *Prefix),
				FMath::IsFinite(Measured)
					&& FMath::Abs(Measured - Effective)
						<= FMath::Max(0.05 * Effective, 0.25));
			Test.TestTrue(
				*FString::Printf(TEXT("%s: universe time advanced"), *Prefix),
				UniDelta > 0.0);
			Test.AddInfo(FString::Printf(
				TEXT("TimeWarp %gx: requested=%.3f effective=%.3f measured=%.3f real=%.3fs uni=%.3fs"),
				Rate, Requested, Effective, Measured, RealDelta, UniDelta));
		}

		FAutomationTestBase& Test;
		TArray<double> Rates;
		UCosmTimeSubsystem* Time = nullptr;
		double StepSeconds = 0.5;
		double StepStart = 0.0;
		double StepUniverseStart = 0.0;
		double AccumRealDelta = 0.0;
		double Deadline = 0.0;
		int32 RateIndex = 0;
		bool bStarted = false;
	};

	/**
	 * PERF-004: spawn several real AVessels at low altitude and force them
	 * into manual flight. Measures manual integration/substeps and the global
	 * rails/manual counts.
	 */
	class FCosmPerfManualScaleCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FCosmPerfManualScaleCommand(FAutomationTestBase& InTest)
			: Test(InTest)
		{
			VesselCount = FMath::Clamp(
				ParseIntParam(TEXT("CosmPerfManualCount="), 10), 1, 50);
			MeasureSeconds = FMath::Clamp(
				ParseDoubleParam(TEXT("CosmPerfMeasureSeconds="), 5.0), 1.0, 30.0);
		}

		virtual bool Update() override
		{
			if (Test.HasAnyErrors())
			{
				Cleanup();
				return true;
			}
			const double Now = FPlatformTime::Seconds();
			if (Deadline == 0.0)
			{
				Deadline = Now + 120.0;
			}

			UWorld* World = FindPerfGameWorld();
			ACosmPlayerController* Controller = World
				? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
			if (!World || !Controller)
			{
				if (Now > Deadline)
				{
					Test.AddError(TEXT("ManualScale: timed out waiting for game world/controller"));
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
				if (!Test.TestTrue(TEXT("ManualScale possesses a vessel"),
					Cast<AVessel>(Controller->GetPawn()) != nullptr))
				{
					return true;
				}

				UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
				FCosmBodyInfo Home;
				if (!Test.TestTrue(TEXT("ManualScale finds Foundry-1"),
					FindHomeBody(Orbit, Home)))
				{
					return true;
				}

				UVesselDefinition* Definition =
					CosmVesselAssembler::CreateDemoRocket(Controller);
				if (!Test.TestTrue(TEXT("ManualScale creates a vessel definition"),
					Definition != nullptr))
				{
					return true;
				}

				const double RadiusM = Home.SurfaceRadiusM + 20000.0;
				const double SpeedMps = FMath::Sqrt(Home.GM / RadiusM);
				for (int32 Index = 0; Index < VesselCount; ++Index)
				{
					AVessel* Vessel = World->SpawnActorDeferred<AVessel>(
						AVessel::StaticClass(), FTransform::Identity,
						Controller, nullptr,
						ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
					if (!Vessel)
					{
						continue;
					}
					Vessel->SetVesselDefinition(Definition);
					Vessel->FinishSpawning(FTransform::Identity);
					Vessel->Tags.Add(TEXT("CosmPerfManual"));
					const FVector PosM = Home.UniPosM + FVector(RadiusM, 0.0, 0.0)
						+ FVector(0.0, Index * 1000.0, 0.0);
					const FVector VelMps(0.0, SpeedMps, 0.0);
					Vessel->InitializeInUniverse(PosM, VelMps);
					Vessel->ForceRailsStateAround(Home.Handle, PosM, VelMps);
					Vessel->SetBodyRelativeState(
						Home.Handle, PosM - Home.UniPosM, VelMps);
					Vessel->ToggleManual();
					if (!Vessel->IsOnRails())
					{
						Spawned.Add(Vessel);
					}
				}

				Test.TestTrue(TEXT("ManualScale created manual vessels"),
					Spawned.Num() > 0);
				FCosmPerfRunMetadata Metadata;
				Metadata.ScenarioId = TEXT("PERF-004");
				ApplyScenarioOverride(Metadata);
				Metadata.Mode = ECosmPerfMode::Counters;
				Metadata.MapOrWorld = World->GetMapName();
				Metadata.MeasureSeconds = MeasureSeconds;
				Metadata.Iterations = 1;
				if (!Test.TestTrue(TEXT("ManualScale starts a run"),
					CosmPerf::BeginRun(Metadata)))
				{
					Cleanup();
					return true;
				}
				StartedSec = Now;
				bStarted = true;
				return false;
			}

			if (Now - StartedSec < MeasureSeconds)
			{
				return false;
			}

			CosmPerf::EndRun();
			const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
			const FCosmPerfMetricSummary* Manual =
				FindScenarioMetric(Report, TEXT("cosm.vessel.manual_count"));
			Test.TestTrue(TEXT("ManualScale reports manual vessel count"),
				Manual && Manual->Last >= Spawned.Num());
			const FCosmPerfMetricSummary* Integration =
				FindScenarioMetric(Report, TEXT("cosm.vessel.manual_integration_count"));
			Test.TestTrue(TEXT("ManualScale measures manual integration"),
				Integration && Integration->Count > 0);
			const FCosmPerfMetricSummary* Substeps =
				FindScenarioMetric(Report, TEXT("cosm.vessel.manual_substeps"));
			Test.TestTrue(TEXT("ManualScale records manual substeps"),
				Substeps && Substeps->Count > 0);
			const FCosmPerfMetricSummary* LedgerRows =
				FindScenarioMetric(Report, TEXT("cosm.physics.ledger_rows"));
			Test.TestTrue(TEXT("ManualScale reports the physics force ledger"),
				LedgerRows && LedgerRows->Last >= 1.0);
			const FCosmPerfMetricSummary* LedgerForce =
				FindScenarioMetric(Report, TEXT("cosm.physics.ledger_force_n"));
			Test.TestTrue(TEXT("ManualScale reports non-zero ledger force"),
				LedgerForce && LedgerForce->Last > 0.0);
			const FCosmPerfMetricSummary* MaxJointUtil =
				FindScenarioMetric(Report, TEXT("cosm.physics.max_joint_utilization"));
			Test.TestTrue(TEXT("ManualScale reports structural utilization"),
				MaxJointUtil && MaxJointUtil->Count > 0);

			ExportScenarioReport(Test, Report, TEXT("ManualScale"));
			Cleanup();
			return true;
		}

	private:
		void Cleanup()
		{
			for (TWeakObjectPtr<AVessel>& Vessel : Spawned)
			{
				if (Vessel.IsValid())
				{
					Vessel->Destroy();
				}
			}
			Spawned.Reset();
		}

		FAutomationTestBase& Test;
		TArray<TWeakObjectPtr<AVessel>> Spawned;
		double StartedSec = 0.0;
		double Deadline = 0.0;
		double MeasureSeconds = 5.0;
		int32 VesselCount = 10;
		bool bStarted = false;
	};

	/**
	 * PERF-009: repeatedly teleport the focus vessel across the rebase
	 * threshold and validate the universe<->world mapping invariant after each
	 * rebase.
	 */
	class FCosmPerfOriginRebaseCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FCosmPerfOriginRebaseCommand(FAutomationTestBase& InTest)
			: Test(InTest)
		{
			StepCount = FMath::Clamp(
				ParseIntParam(TEXT("CosmPerfRebaseSteps="), 10), 1, 50);
		}

		virtual bool Update() override
		{
			if (Test.HasAnyErrors())
			{
				RestoreOrigin();
				return true;
			}
			const double Now = FPlatformTime::Seconds();
			if (Deadline == 0.0)
			{
				Deadline = Now + 120.0;
			}

			UWorld* World = FindPerfGameWorld();
			ACosmPlayerController* Controller = World
				? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
			if (!World || !Controller)
			{
				if (Now > Deadline)
				{
					Test.AddError(TEXT("OriginRebase: timed out waiting for game world/controller"));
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
				AVessel* Vessel = Cast<AVessel>(Controller->GetPawn());
				if (!Test.TestTrue(TEXT("OriginRebase possesses a vessel"), Vessel != nullptr))
				{
					return true;
				}
				Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
				Origin = World->GetSubsystem<UCosmOriginSubsystem>();
				Time = World->GetSubsystem<UCosmTimeSubsystem>();
				if (!Test.TestTrue(TEXT("OriginRebase finds orbit/origin/time"),
					Orbit != nullptr && Origin != nullptr && Time != nullptr)
					|| !Test.TestTrue(TEXT("OriginRebase finds Foundry-1"),
						FindHomeBody(Orbit, Home)))
				{
					return true;
				}

				FCosmPerfRunMetadata Metadata;
				Metadata.ScenarioId = TEXT("PERF-009");
				ApplyScenarioOverride(Metadata);
				Metadata.Mode = ECosmPerfMode::Counters;
				Metadata.MapOrWorld = World->GetMapName();
				Metadata.Iterations = 1;
				if (!Test.TestTrue(TEXT("OriginRebase starts a run"),
					CosmPerf::BeginRun(Metadata)))
				{
					return true;
				}

				FocusVessel = Vessel;
				Origin->SetFocusActor(Vessel);
				Origin->SetFrameDragEnabled(false);
				Origin->SetRebaseEnabled(true);
				Origin->SetSurfaceClearanceM(200000.0);
				bStarted = true;
				return false;
			}

			if (StepIndex < StepCount)
			{
				// Stay outside the planet: offset from the body centre by ~300 km
				// above the surface, not from the universe origin.
				const double OffsetM = (StepIndex % 2 == 0) ? 2500000.0 : -3000000.0;
				FCosmBodyInfo CurrentHome;
				Orbit->GetBodyInfoAtTime(
					Home.Handle, Time->GetUniverseTime(), CurrentHome);
				const FVector PositionUniM =
					CurrentHome.UniPosM + FVector(OffsetM, 0.0, 0.0);
				FocusVessel->SetBodyRelativeState(
					Home.Handle, FVector(OffsetM, 0.0, 0.0),
					FVector::ZeroVector);
				const FVector ExpectedUniM = FocusVessel->GetUniversePosMeters();
				const int32 Before = Origin->GetRebaseCount();
				Origin->TickAfterOrbit(0.0f);
				const int32 After = Origin->GetRebaseCount();
				const FVector MappedUniM =
					Origin->ToUniverseM(FocusVessel->GetActorLocation());
				const bool bRebased = After > Before;
				const bool bInvariant = MappedUniM.Equals(ExpectedUniM, 0.05)
					&& ExpectedUniM.Equals(PositionUniM, 0.05);
				if (bRebased)
				{
					++RebaseSuccesses;
				}
				Test.TestTrue(
					*FString::Printf(TEXT("OriginRebase step %d mapping invariant"), StepIndex + 1),
					bInvariant);
				const FString StepDetail = FString::Printf(
					TEXT("before=%d after=%d"), Before, After);
				CosmPerf::AddAssertion(
					*FString::Printf(TEXT("rebase_step_%d"), StepIndex + 1),
					bInvariant,
					*StepDetail);
				++StepIndex;
				return false;
			}

			CosmPerf::EndRun();
			const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
			const int32 RequiredRebases = FMath::CeilToInt(StepCount * 0.9);
			Test.TestTrue(TEXT("OriginRebase performs most teleports"),
				RebaseSuccesses >= RequiredRebases);
			CosmPerf::AddAssertion(
				TEXT("rebase_success_ratio"),
				RebaseSuccesses >= RequiredRebases,
				*FString::Printf(TEXT("%d/%d"), RebaseSuccesses, StepCount));
			const FCosmPerfMetricSummary* RebaseCount =
				FindScenarioMetric(Report, TEXT("cosm.core.origin.rebase_count"));
			Test.TestTrue(TEXT("OriginRebase reports rebase count"),
				RebaseCount && RebaseCount->Last >= RequiredRebases);
			const FCosmPerfMetricSummary* RebaseMs =
				FindScenarioMetric(Report, TEXT("cosm.core.origin.rebase_ms"));
			Test.TestTrue(TEXT("OriginRebase measures rebase cost"),
				RebaseMs && RebaseMs->Count > 0);

			RestoreOrigin();
			return ExportScenarioReport(Test, Report, TEXT("OriginRebase"));
		}

	private:
		void RestoreOrigin()
		{
			if (Origin)
			{
				Origin->SetFrameDragEnabled(true);
				Origin->SetSurfaceClearanceM(1.0e9);
			}
		}

		FAutomationTestBase& Test;
		UCosmOrbitSubsystem* Orbit = nullptr;
		UCosmOriginSubsystem* Origin = nullptr;
		UCosmTimeSubsystem* Time = nullptr;
		AVessel* FocusVessel = nullptr;
		FCosmBodyInfo Home;
		double Deadline = 0.0;
		int32 StepCount = 10;
		int32 StepIndex = 0;
		int32 RebaseSuccesses = 0;
		bool bStarted = false;
	};
}

/**
 * Negative case for the shared solar fixture (handoff 2026-12-13, S0b).
 * A missing game world must be rejected with an explanatory error; the fleet
 * tests above fail loudly instead of reporting a silent pass.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSolarFixtureGuardTest,
	"CosmFoundry.Vessel.SolarFixtureGuard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSolarFixtureGuardTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	FSolarFixture Fixture;
	FString Error;
	const bool bAccepted = ResolveSolarFixture(nullptr, Fixture, Error);
	TestFalse(TEXT("A null world is not an acceptable solar fixture"), bAccepted);
	TestFalse(TEXT("The rejection explains itself"), Error.IsEmpty());
	TestTrue(TEXT("The rejection names the missing game world"),
		Error.Contains(TEXT("game world")));
	TestTrue(TEXT("The rejected fixture stays empty"),
		Fixture.World == nullptr && Fixture.Orbit == nullptr
		&& Fixture.Sim == nullptr && Fixture.Time == nullptr);
	AddInfo(FString::Printf(TEXT("SolarFixtureGuard: rejection reason '%s'"), *Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfTimeWarpTest,
	"CosmFoundry.Performance.TimeWarpSweep",
	ScenarioWorldFlags)

bool FCosmPerfTimeWarpTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddCommand(new FCosmPerfTimeWarpCommand(*this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfManualScaleTest,
	"CosmFoundry.Performance.ManualScale",
	ScenarioWorldFlags)

bool FCosmPerfManualScaleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddCommand(new FCosmPerfManualScaleCommand(*this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfOriginRebaseTest,
	"CosmFoundry.Performance.OriginRebase",
	ScenarioWorldFlags)

bool FCosmPerfOriginRebaseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddCommand(new FCosmPerfOriginRebaseCommand(*this));
	return true;
}

/**
	 * PERF-006: run the real background auto-transfer to Dustmoon and measure
	 * the full transfer until the vessel is captured by the moon.
	 */
	class FCosmPerfBackgroundTransferCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FCosmPerfBackgroundTransferCommand(FAutomationTestBase& InTest)
			: Test(InTest)
		{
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
				Deadline = Now + 300.0;
			}

			UWorld* World = FindPerfGameWorld();
			ACosmPlayerController* Controller = World
				? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
			if (!World || !Controller)
			{
				if (Now > Deadline)
				{
					Test.AddError(TEXT("BackgroundTransfer: timed out waiting for world/controller"));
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
				AVessel* Vessel = Cast<AVessel>(Controller->GetPawn());
				if (!Test.TestTrue(TEXT("BackgroundTransfer possesses a vessel"),
					Vessel != nullptr))
				{
					return true;
				}
				Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
				TArray<FCosmBodyInfo> Bodies;
				if (Orbit) { Orbit->GetAllBodies(Bodies); }
				const FCosmBodyInfo* MoonPtr = Bodies.FindByPredicate(
					[](const FCosmBodyInfo& Body)
					{
						return Body.Name == FName(TEXT("Dustmoon"));
					});
				if (!Test.TestTrue(TEXT("BackgroundTransfer finds Dustmoon"),
					MoonPtr != nullptr))
				{
					return true;
				}
				Moon = *MoonPtr;
				if (!Vessel->IsOnRails())
				{
					Vessel->ToggleManual();
				}
				if (!Test.TestTrue(TEXT("BackgroundTransfer vessel is on rails"),
					Vessel->IsOnRails()))
				{
					return true;
				}

				FCosmPerfRunMetadata Metadata;
				Metadata.ScenarioId = TEXT("PERF-006");
				ApplyScenarioOverride(Metadata);
				Metadata.Mode = ECosmPerfMode::Counters;
				Metadata.MapOrWorld = World->GetMapName();
				Metadata.Iterations = 1;
				if (!Test.TestTrue(TEXT("BackgroundTransfer starts a run"),
					CosmPerf::BeginRun(Metadata)))
				{
					return true;
				}
				FocusVessel = Vessel;
				InitialFuelKg = Vessel->GetFuelKg();
				Controller->SetNavigationTarget(Moon.Handle);
				Controller->StartAutoTransferTo(Moon.Handle);
				bStarted = true;
				StartedSec = Now;
				return false;
			}

			const FCosmBodyHandle Current =
				Orbit ? Orbit->FindSOIBody(FocusVessel->GetUniversePosMeters())
					: FCosmBodyHandle();
			if (Current == Moon.Handle)
			{
				FOrbitalElements Elements;
				FCosmBodyHandle Parent;
				const bool bHasElements =
					FocusVessel->GetOrbitElements(Elements, Parent);
				if (!bHasElements || Parent != Moon.Handle)
				{
					// The actor crosses the SOI on its tick; the rails elements
					// are re-rooted on the following update. Give it a short
					// grace window before declaring failure.
					if (CaptureDetectedSec == 0.0)
					{
						CaptureDetectedSec = Now;
					}
					if (Now - CaptureDetectedSec < 2.0)
					{
						return false;
					}
					Test.AddError(TEXT("BackgroundTransfer SOI reached but elements did not re-root"));
					CosmPerf::EndRun();
					return true;
				}
				const double FuelKg = FocusVessel->GetFuelKg();
				Test.TestTrue(TEXT("BackgroundTransfer consumed fuel"),
					FuelKg < InitialFuelKg);
				Test.TestTrue(TEXT("BackgroundTransfer captured around Dustmoon"),
					bHasElements
						&& Parent == Moon.Handle
						&& FMath::IsFinite(Elements.SemiMajorAxisM)
						&& FMath::IsFinite(Elements.Eccentricity));
				CosmPerf::AddAssertion(TEXT("transfer_capture"),
					Parent == Moon.Handle, TEXT(""));
				Test.AddInfo(FString::Printf(
					TEXT("BackgroundTransfer captured in %.1f s, fuel %.1f -> %.1f kg"),
					Now - StartedSec, InitialFuelKg, FuelKg));
				CosmPerf::EndRun();
				return ExportScenarioReport(
					Test, CosmPerf::GetLastReport(), TEXT("BackgroundTransfer"));
			}

			if (Now - StartedSec > 240.0)
			{
				Test.AddError(TEXT("BackgroundTransfer did not capture around Dustmoon"));
				CosmPerf::EndRun();
				return true;
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		UCosmOrbitSubsystem* Orbit = nullptr;
		AVessel* FocusVessel = nullptr;
		FCosmBodyInfo Moon;
		double InitialFuelKg = 0.0;
		double StartedSec = 0.0;
		double CaptureDetectedSec = 0.0;
		double Deadline = 0.0;
		bool bStarted = false;
	};

/**
	 * PERF-005: coast a vessel into Dustmoon's SOI at 1x and assert the
	 * parent-space re-root without NaNs or an infinite element set.
	 */
	class FCosmPerfSoiTransitionCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FCosmPerfSoiTransitionCommand(FAutomationTestBase& InTest)
			: Test(InTest)
		{
			EntrySpeedMps = FMath::Clamp(
				ParseDoubleParam(TEXT("CosmPerfSoiSpeed="), 120.0), 10.0, 2000.0);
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
				Deadline = Now + 120.0;
			}

			UWorld* World = FindPerfGameWorld();
			ACosmPlayerController* Controller = World
				? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
			if (!World || !Controller)
			{
				if (Now > Deadline)
				{
					Test.AddError(TEXT("SOI: timed out waiting for game world/controller"));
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
				AVessel* Vessel = Cast<AVessel>(Controller->GetPawn());
				if (!Test.TestTrue(TEXT("SOI possesses a vessel"), Vessel != nullptr))
				{
					return true;
				}
				Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
				if (!Test.TestTrue(TEXT("SOI finds the orbit subsystem"), Orbit != nullptr))
				{
					return true;
				}
				Orbit->UpdatePositionsNow();
				TArray<FCosmBodyInfo> Bodies;
				Orbit->GetAllBodies(Bodies);
				const FCosmBodyInfo* MoonPtr = Bodies.FindByPredicate(
					[](const FCosmBodyInfo& Body)
					{
						return Body.Name == FName(TEXT("Dustmoon"));
					});
				if (!Test.TestTrue(TEXT("SOI finds Dustmoon"), MoonPtr != nullptr)
					|| !Test.TestTrue(TEXT("SOI finds the home body"),
						FindHomeBody(Orbit, Home)))
				{
					return true;
				}
				Moon = *MoonPtr;
				const FVector Outward = (Moon.UniPosM - Home.UniPosM).GetSafeNormal();
				const FVector CrossingPosM =
					Moon.UniPosM + Outward * (Moon.SOIRadiusM + 15.0);
				const FVector CrossingVelMps =
					Moon.UniVelMps - Outward * EntrySpeedMps;
				Test.TestTrue(TEXT("SOI start is outside Dustmoon"),
					Orbit->FindSOIBody(CrossingPosM) == Home.Handle);

				Controller->CosmWarp(0);
				Vessel->CutThrottle();
				Vessel->SetBodyRelativeState(
					Home.Handle, CrossingPosM - Home.UniPosM,
					CrossingVelMps - Home.UniVelMps);

				FCosmPerfRunMetadata Metadata;
				Metadata.ScenarioId = TEXT("PERF-005");
				ApplyScenarioOverride(Metadata);
				Metadata.Mode = ECosmPerfMode::Counters;
				Metadata.MapOrWorld = World->GetMapName();
				Metadata.MeasureSeconds = 2.0;
				Metadata.Iterations = 1;
				if (!Test.TestTrue(TEXT("SOI starts a run"),
					CosmPerf::BeginRun(Metadata)))
				{
					return true;
				}
				FocusVessel = Vessel;
				StartedSec = Now;
				bStarted = true;
				return false;
			}

			const FCosmBodyHandle Current =
				Orbit->FindSOIBody(FocusVessel->GetUniversePosMeters());
			if (Current == Moon.Handle)
			{
				FOrbitalElements Elements;
				FCosmBodyHandle Parent;
				const bool bHasOrbit = FocusVessel->GetOrbitElements(Elements, Parent);
				Test.TestTrue(TEXT("SOI re-roots at Dustmoon"), Parent == Moon.Handle);
				Test.TestTrue(TEXT("SOI elements are finite"),
					bHasOrbit && FMath::IsFinite(Elements.SemiMajorAxisM)
						&& FMath::IsFinite(Elements.Eccentricity)
						&& FocusVessel->GetUniversePosMeters().ContainsNaN() == false
						&& FocusVessel->GetUniverseVelMps().ContainsNaN() == false);
				CosmPerf::AddAssertion(
					TEXT("soi_handoff"), bHasOrbit && Parent == Moon.Handle, TEXT(""));
				Test.AddInfo(FString::Printf(
					TEXT("SOI handoff at %.3f s (entry %.1f m/s)"),
					Now - StartedSec, EntrySpeedMps));
				CosmPerf::EndRun();
				const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
				return ExportScenarioReport(Test, Report, TEXT("SOI"));
			}

			if (Now - StartedSec > 30.0)
			{
				Test.AddError(TEXT("SOI vessel did not cross into Dustmoon within 30 s"));
				CosmPerf::EndRun();
				return true;
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		UCosmOrbitSubsystem* Orbit = nullptr;
		AVessel* FocusVessel = nullptr;
		FCosmBodyInfo Home;
		FCosmBodyInfo Moon;
		double EntrySpeedMps = 120.0;
		double StartedSec = 0.0;
		double Deadline = 0.0;
		bool bStarted = false;
	};

	/**
	 * PERF-010: use the existing radar-colony demo to create real colony
	 * buildings, then measure the build manager tick and building count.
	 */
	class FCosmPerfColonyCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FCosmPerfColonyCommand(FAutomationTestBase& InTest)
			: Test(InTest)
		{
			MeasureSeconds = FMath::Clamp(
				ParseDoubleParam(TEXT("CosmPerfMeasureSeconds="), 5.0), 1.0, 30.0);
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
				Deadline = Now + 120.0;
			}

			UWorld* World = FindPerfGameWorld();
			ACosmPlayerController* Controller = World
				? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
			if (!World || !Controller)
			{
				if (Now > Deadline)
				{
					Test.AddError(TEXT("Colony: timed out waiting for game world/controller"));
					return true;
				}
				return false;
			}

			if (!bStarted)
			{
				Controller->CosmSignalRadarDemo();
				FCosmPerfRunMetadata Metadata;
				Metadata.ScenarioId = TEXT("PERF-010");
				ApplyScenarioOverride(Metadata);
				Metadata.Mode = ECosmPerfMode::Counters;
				Metadata.MapOrWorld = World->GetMapName();
				Metadata.MeasureSeconds = MeasureSeconds;
				Metadata.Iterations = 1;
				if (!Test.TestTrue(TEXT("Colony starts a run"),
					CosmPerf::BeginRun(Metadata)))
				{
					return true;
				}
				StartedSec = Now;
				bStarted = true;
				return false;
			}

			if (Now - StartedSec < MeasureSeconds)
			{
				return false;
			}

			CosmPerf::EndRun();
			const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
			const FCosmPerfMetricSummary* Buildings =
				FindScenarioMetric(Report, TEXT("cosm.colony.build.building_count"));
			Test.TestTrue(TEXT("Colony created buildings"),
				Buildings && Buildings->Last > 0);
			const FCosmPerfMetricSummary* Ticks =
				FindScenarioMetric(Report, TEXT("cosm.colony.build.tick_count"));
			Test.TestTrue(TEXT("Colony build tick is measured"),
				Ticks && Ticks->Count > 0);
			return ExportScenarioReport(Test, Report, TEXT("Colony"));
		}

	private:
		FAutomationTestBase& Test;
		double StartedSec = 0.0;
		double Deadline = 0.0;
		double MeasureSeconds = 5.0;
		bool bStarted = false;
	};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfBackgroundTransferTest,
	"CosmFoundry.Performance.BackgroundTransfer",
	ScenarioWorldFlags)

bool FCosmPerfBackgroundTransferTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddCommand(new FCosmPerfBackgroundTransferCommand(*this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfSoiTransitionTest,
	"CosmFoundry.Performance.SOITransition",
	ScenarioWorldFlags)

bool FCosmPerfSoiTransitionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddCommand(new FCosmPerfSoiTransitionCommand(*this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPerfColonyTest,
	"CosmFoundry.Performance.ColonyScale",
	ScenarioWorldFlags)

bool FCosmPerfColonyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddCommand(new FCosmPerfColonyCommand(*this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPerfSolarFleetTest, "CosmFoundry.Performance.SolarFleet",
	ScenarioWorldFlags)
bool FCosmPerfSolarFleetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	FSolarFixture Fixture;
	FString FixtureError;
	if (!ResolveSolarFixture(FindPerfGameWorld(), Fixture, FixtureError))
	{
		AddError(FString::Printf(TEXT("SolarFleet %s"), *FixtureError));
		return false;
	}
	UCosmOrbitSubsystem* Orbit = Fixture.Orbit;
	UCosmVesselSimulationSubsystem* Sim = Fixture.Sim;
	UCosmTimeSubsystem* Time = Fixture.Time;
	const FCosmBodyInfo& Home = Fixture.Home;

	auto* Definition = NewObject<UVesselDefinition>();
	for (FName Id : {FName(TEXT("battery_s")), FName(TEXT("probe_octo")), FName(TEXT("solar_s"))})
	{
		auto& Mount = Definition->Parts.AddDefaulted_GetRef();
		Mount.Part = CosmPartCatalog::CreatePart(Definition, Id);
		Mount.Stage = Id == TEXT("battery_s") ? 0 : 1;
	}

	FOrbitalElements Elements;
	Elements.SemiMajorAxisM = Home.SurfaceRadiusM + 300000.0;
	Elements.Eccentricity = 0.0;
	Elements.InclinationDeg = 10.0;
	Elements.EpochTimeSec = Time->GetUniverseTime();

	IConsoleVariable* CacheCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.SolarEphemerisCache"));
	if (!CacheCVar)
	{
		AddError(TEXT("SolarFleet: cosm.SolarEphemerisCache is not registered"));
		return false;
	}
	auto RunFleet = [&](int32 Count, double& OutMs, int64& OutQueries, int64& OutHits, double& OutCharge)
	{
		Sim->ClearStressRecords();
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Sim->AddRecord(Definition, Elements, Home.Handle, {}, true, false);
		}
		Sim->UpdateOrbits(Elements.EpochTimeSec, true);
		Orbit->ResetEphemerisQueryCounters();
		const double StartSec = FPlatformTime::Seconds();
		Sim->UpdateOrbits(Elements.EpochTimeSec + 600.0, true);
		OutMs = (FPlatformTime::Seconds() - StartSec) * 1000.0;
		OutQueries = Orbit->GetEphemerisQueryCount();
		OutHits = Orbit->GetEphemerisCacheHitCount();
		OutCharge = 0.0;
		for (const FCosmVesselRecord& Record : Sim->GetRecords())
		{
			OutCharge += Record.ElectricalBus.ChargeEC;
		}
	};

	for (int32 Count : {100, 1000})
	{
		CacheCVar->Set(1, ECVF_SetByGameSetting);
		double OnMs = 0.0, OnCharge = 0.0;
		int64 OnQueries = 0, OnHits = 0;
		RunFleet(Count, OnMs, OnQueries, OnHits, OnCharge);

		CacheCVar->Set(0, ECVF_SetByGameSetting);
		double OffMs = 0.0, OffCharge = 0.0;
		int64 OffQueries = 0, OffHits = 0;
		RunFleet(Count, OffMs, OffQueries, OffHits, OffCharge);
		CacheCVar->Set(1, ECVF_SetByGameSetting);

		AddInfo(FString::Printf(
			TEXT("SolarFleet %d: cache on %.2f ms (queries %lld, hits %lld, charge %.1f) | off %.2f ms (queries %lld, hits %lld, charge %.1f)"),
			Count, OnMs, static_cast<long long>(OnQueries), static_cast<long long>(OnHits), OnCharge,
			OffMs, static_cast<long long>(OffQueries), static_cast<long long>(OffHits), OffCharge));
		TestEqual(FString::Printf(TEXT("Fleet %d charge is identical with and without the cache"), Count),
			OnCharge, OffCharge, FMath::Max(1.0, OnCharge * 1.0e-6));
		TestTrue(FString::Printf(TEXT("Fleet %d cache serves hits"), Count), OnHits > 0);
		TestTrue(FString::Printf(TEXT("Fleet %d actually settles every ship (%lld queries, %.1f EC)"),
			Count, static_cast<long long>(OnQueries), OnCharge), OnQueries >= Count && OnCharge > 0.0);
		TestTrue(FString::Printf(TEXT("Fleet %d without the cache still queries every ship"), Count),
			OffQueries >= Count);
		TestEqual(FString::Printf(TEXT("Fleet %d records no cache hits when the cache is off"), Count),
			OffHits, static_cast<int64>(0));
		TestTrue(FString::Printf(TEXT("Fleet %d reports a measured duration"), Count),
			OnMs > 0.0 && OffMs > 0.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBackgroundSolarOrbitTest, "CosmFoundry.Vessel.BackgroundSolarOrbit",
	ScenarioWorldFlags)
bool FCosmBackgroundSolarOrbitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	FSolarFixture Fixture;
	FString FixtureError;
	if (!ResolveSolarFixture(FindPerfGameWorld(), Fixture, FixtureError))
	{
		AddError(FString::Printf(TEXT("BackgroundSolarOrbit %s"), *FixtureError));
		return false;
	}
	UCosmOrbitSubsystem* Orbit = Fixture.Orbit;
	UCosmVesselSimulationSubsystem* Sim = Fixture.Sim;
	UCosmTimeSubsystem* Time = Fixture.Time;
	const FCosmBodyInfo& Home = Fixture.Home;

	auto* Definition = NewObject<UVesselDefinition>();
	for (FName Id : {FName(TEXT("battery_s")), FName(TEXT("probe_octo")), FName(TEXT("solar_s"))})
	{
		auto& Mount = Definition->Parts.AddDefaulted_GetRef();
		Mount.Part = CosmPartCatalog::CreatePart(Definition, Id);
		Mount.Stage = Id == TEXT("battery_s") ? 0 : 1;
	}

	const double RadiusM = Home.SurfaceRadiusM + 300000.0;
	const double PeriodSec = 2.0 * UE_DOUBLE_PI * FMath::Sqrt(
		RadiusM * RadiusM * RadiusM / Home.GM);
	FOrbitalElements Elements;
	Elements.SemiMajorAxisM = RadiusM;
	Elements.Eccentricity = 0.0;
	Elements.InclinationDeg = 10.0;
	Elements.EpochTimeSec = Time->GetUniverseTime();

	Sim->ClearStressRecords();
	const FName Id = Sim->AddRecord(Definition, Elements, Home.Handle, {}, true, false);
	FCosmVesselRecord* Record = Sim->FindRecord(Id);
	if (!Record)
	{
		AddError(TEXT("BackgroundSolarOrbit: the added stress record is missing from the simulation"));
		return false;
	}
	// Fixture from the fix list: 10 EC/s, no load, plenty of battery space.
	Record->ElectricalBus.CapacityEC = 1.0e6;
	Record->ElectricalBus.ChargeEC = 0.0;
	Record->ElectricalBus.SolarECPerSec = 10.0;
	Record->ElectricalBus.StandbyECPerSec = 0.0;

	// One full lap in a single backend update: the tangent sampler would keep
	// the ship in sunlight and report ~30000 EC.
	Sim->UpdateOrbits(Elements.EpochTimeSec, true);
	Sim->UpdateOrbits(Elements.EpochTimeSec + PeriodSec, true);
	const double Charge = Record->ElectricalBus.ChargeEC;

	// Independent 0.1 s reference using the same ephemeris and eclipse model.
	double LitSec = 0.0;
	int32 RefSamples = 0;
	int32 RefFailures = 0;
	constexpr double Dt = 0.1;
	for (double T = Elements.EpochTimeSec; T < Elements.EpochTimeSec + PeriodSec; T += Dt)
	{
		FCosmBodyInfo HomeAt;
		FCosmBodyInfo StarAt;
		CosmKepler::FOrbitalState State;
		if (!Orbit->GetBodyInfoAtTime(Home.Handle, T, HomeAt)
			|| !Orbit->GetBodyInfoAtTime(Orbit->GetRootBodyHandle(), T, StarAt)
			|| !CosmKepler::SolveState(Elements, Home.GM, T, State))
		{
			++RefFailures;
			continue;
		}
		++RefSamples;
		const FVector Ship = HomeAt.UniPosM + State.PosM;
		const double Visibility = 1.0 - CosmSun::EclipseFraction(
			Ship, StarAt.UniPosM, HomeAt.UniPosM, Home.SurfaceRadiusM);
		LitSec += Visibility * Dt;
	}
	const double Expected = 10.0 * LitSec;

	AddInfo(FString::Printf(TEXT("BackgroundSolarOrbit: charge %.1f, reference %.1f, period %.0f s, samples %d, failures %d"),
		Charge, Expected, PeriodSec, RefSamples, RefFailures));
	TestTrue(TEXT("Backend record actually settled"), Charge > 0.0);
	TestTrue(TEXT("Orbit period is a positive duration"), PeriodSec > 0.0);
	TestEqual(TEXT("Reference sampler resolves every step"), RefFailures, 0);
	TestTrue(TEXT("Reference sampler produced samples"), RefSamples > 0);
	TestTrue(TEXT("Reference lap keeps the ship outside the star for part of the orbit"),
		LitSec > 0.0 && LitSec < PeriodSec);
	TestTrue(TEXT("Eclipse is accounted (not the tangent 30000 EC)"), Charge < 0.9 * 10.0 * PeriodSec);
	TestEqual(TEXT("Backend matches the orbit-sampled reference"), Charge, Expected,
		FMath::Max(1.0, Expected * 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSolarCacheMixedTest, "CosmFoundry.Vessel.SolarCacheMixed",
	ScenarioWorldFlags)
bool FCosmSolarCacheMixedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	FSolarFixture Fixture;
	FString FixtureError;
	if (!ResolveSolarFixture(FindPerfGameWorld(), Fixture, FixtureError))
	{
		AddError(FString::Printf(TEXT("SolarCacheMixed %s"), *FixtureError));
		return false;
	}
	UCosmOrbitSubsystem* Orbit = Fixture.Orbit;
	UCosmVesselSimulationSubsystem* Sim = Fixture.Sim;
	UCosmTimeSubsystem* Time = Fixture.Time;
	const FCosmBodyInfo& Home = Fixture.Home;

	auto* Definition = NewObject<UVesselDefinition>();
	for (FName Id : {FName(TEXT("battery_s")), FName(TEXT("probe_octo")), FName(TEXT("solar_s"))})
	{
		auto& Mount = Definition->Parts.AddDefaulted_GetRef();
		Mount.Part = CosmPartCatalog::CreatePart(Definition, Id);
		Mount.Stage = Id == TEXT("battery_s") ? 0 : 1;
	}

	const double BaseRadiusM = Home.SurfaceRadiusM + 400000.0;
	const double EpochSec = Time->GetUniverseTime();
	IConsoleVariable* CacheCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.SolarEphemerisCache"));
	if (!CacheCVar)
	{
		AddError(TEXT("SolarCacheMixed: cosm.SolarEphemerisCache is not registered"));
		return false;
	}

	struct FLeaseEvidence
	{
		int64 Queries = 0;
		int64 Hits = 0;
		int32 Records = 0;
	};

	auto RunMixed = [&](bool bCache, TArray<double>& OutCharges, FLeaseEvidence& OutEvidence)
	{
		CacheCVar->Set(bCache ? 1 : 0, ECVF_SetByGameSetting);
		Sim->ClearStressRecords();
		TArray<FName> Ids;
		constexpr int32 Count = 100;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FOrbitalElements Elements;
			Elements.SemiMajorAxisM = BaseRadiusM + Index * 5000.0;
			Elements.Eccentricity = 0.0;
			Elements.InclinationDeg = 5.0 + Index * 0.2;
			Elements.MeanAnomalyAtEpoch = 2.0 * UE_DOUBLE_PI * Index / Count;
			Elements.EpochTimeSec = EpochSec;
			Ids.Add(Sim->AddRecord(Definition, Elements, Home.Handle, {}, true, false));
		}
		for (const FName& Id : Ids)
		{
			if (FCosmVesselRecord* Record = Sim->FindRecord(Id))
			{
				Record->ElectricalBus.CapacityEC = 1.0e6;
				Record->ElectricalBus.ChargeEC = 0.0;
				Record->ElectricalBus.SolarECPerSec = 10.0;
				Record->ElectricalBus.StandbyECPerSec = 0.0;
			}
		}
		Orbit->ResetEphemerisQueryCounters();
		Sim->UpdateOrbits(EpochSec, true);
		Sim->UpdateOrbits(EpochSec + 600.0, true);
		OutEvidence.Queries = Orbit->GetEphemerisQueryCount();
		OutEvidence.Hits = Orbit->GetEphemerisCacheHitCount();
		OutEvidence.Records = Ids.Num();
		OutCharges.Reset();
		for (const FName& Id : Ids)
		{
			const FCosmVesselRecord* Record = Sim->FindRecord(Id);
			OutCharges.Add(Record ? Record->ElectricalBus.ChargeEC : 0.0);
		}
	};

	TArray<double> WithCache;
	TArray<double> WithoutCache;
	FLeaseEvidence WithEvidence;
	FLeaseEvidence WithoutEvidence;
	RunMixed(true, WithCache, WithEvidence);
	RunMixed(false, WithoutCache, WithoutEvidence);
	CacheCVar->Set(1, ECVF_SetByGameSetting);

	TestEqual(TEXT("Mixed fleet keeps its record count"), WithCache.Num(), WithoutCache.Num());
	int32 Mismatches = 0;
	double Total = 0.0;
	for (int32 Index = 0; Index < FMath::Min(WithCache.Num(), WithoutCache.Num()); ++Index)
	{
		if (!FMath::IsNearlyEqual(WithCache[Index], WithoutCache[Index], 1.0e-6))
		{
			++Mismatches;
		}
		Total += WithCache[Index];
	}
	AddInfo(FString::Printf(
		TEXT("SolarCacheMixed: %d ships, total %.1f EC, mismatches %d | cache on %lld queries/%lld hits, off %lld queries/%lld hits"),
		WithCache.Num(), Total, Mismatches,
		static_cast<long long>(WithEvidence.Queries), static_cast<long long>(WithEvidence.Hits),
		static_cast<long long>(WithoutEvidence.Queries), static_cast<long long>(WithoutEvidence.Hits)));
	TestEqual(TEXT("Every mixed-orbit ship matches the uncached result"), Mismatches, 0);
	TestEqual(TEXT("Cache run keeps every ship record"), WithEvidence.Records, 100);
	TestTrue(TEXT("Cache run actually samples the ephemeris"), WithEvidence.Queries > 0);
	TestTrue(TEXT("Cache run is served from the cache"), WithEvidence.Hits > 0);
	TestTrue(TEXT("Uncached run still samples the ephemeris"), WithoutEvidence.Queries > 0);
	TestEqual(TEXT("Uncached run records no cache hits"), WithoutEvidence.Hits, static_cast<int64>(0));
	TestTrue(TEXT("Mixed fleet is actually charged"), Total > 0.0);
	return true;
}

	/**
	 * PERF-014 / RB-P02: one real manual AVessel with and without 10k background
	 * swarm records. Only active manual hulls count as physics bodies/islands;
	 * background records must not create solver rows/contacts, and manual
	 * integration p95 must stay within +5% of the no-swarm baseline.
	 */
	struct FBackgroundSwarmMetrics
	{
		double ManualMeanMs = 0.0;
		double ManualP95Ms = 0.0;
		double ManualP99Ms = 0.0;
		int64 ManualSamples = 0;
		double BodiesLast = 0.0;
		double IslandsLast = 0.0;
		double ContactsLast = 0.0;
		double ConstraintRowsLast = 0.0;
		double SolverIterationsLast = 0.0;
	};

	FBackgroundSwarmMetrics SnapshotBackgroundSwarmMetrics(const FCosmPerfRunReport& Report)
	{
		FBackgroundSwarmMetrics Out;
		if (const FCosmPerfMetricSummary* M = FindScenarioMetric(Report, TEXT("cosm.vessel.manual_integration_ms")))
		{
			Out.ManualMeanMs = M->Mean;
			Out.ManualP95Ms = M->P95;
			Out.ManualP99Ms = M->P99;
			Out.ManualSamples = M->Count;
		}
		if (const FCosmPerfMetricSummary* M = FindScenarioMetric(Report, TEXT("cosm.physics.bodies"))) { Out.BodiesLast = M->Last; }
		if (const FCosmPerfMetricSummary* M = FindScenarioMetric(Report, TEXT("cosm.physics.islands"))) { Out.IslandsLast = M->Last; }
		if (const FCosmPerfMetricSummary* M = FindScenarioMetric(Report, TEXT("cosm.physics.contacts"))) { Out.ContactsLast = M->Last; }
		if (const FCosmPerfMetricSummary* M = FindScenarioMetric(Report, TEXT("cosm.physics.constraint_rows"))) { Out.ConstraintRowsLast = M->Last; }
		if (const FCosmPerfMetricSummary* M = FindScenarioMetric(Report, TEXT("cosm.physics.solver_iterations"))) { Out.SolverIterationsLast = M->Last; }
		return Out;
	}

	class FCosmPerfBackgroundSwarmCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FCosmPerfBackgroundSwarmCommand(FAutomationTestBase& InTest)
			: Test(InTest)
		{
			MeasureSeconds = FMath::Clamp(ParseDoubleParam(TEXT("CosmPerfMeasureSeconds="), 4.0), 1.0, 10.0);
			SwarmCount = FMath::Clamp(ParseIntParam(TEXT("CosmPerfSwarmCount="), 10000), 100, 20000);
		}

		virtual bool Update() override
		{
			if (Test.HasAnyErrors())
			{
				Cleanup();
				return true;
			}
			const double Now = FPlatformTime::Seconds();
			if (Deadline == 0.0) { Deadline = Now + 120.0; }
			UWorld* World = FindPerfGameWorld();
			ACosmPlayerController* Controller = World
				? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
			if (!World || !Controller)
			{
				if (Now > Deadline)
				{
					Test.AddError(TEXT("BackgroundSwarmNoSolve: timed out waiting for game world/controller"));
					return true;
				}
				return false;
			}
			if (Now > Deadline)
			{
				Test.AddError(TEXT("BackgroundSwarmNoSolve: timed out"));
				Cleanup();
				return true;
			}

			if (Phase == 0)
			{
				if (!Cast<AVessel>(Controller->GetPawn())) { Controller->CosmPossessVessel(); }
				if (!Test.TestTrue(TEXT("BackgroundSwarmNoSolve possesses a vessel"), Cast<AVessel>(Controller->GetPawn()) != nullptr))
				{
					Cleanup();
					return true;
				}
				UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
				FCosmBodyInfo Home;
				if (!Test.TestTrue(TEXT("BackgroundSwarmNoSolve finds Foundry-1"), FindHomeBody(Orbit, Home)))
				{
					Cleanup();
					return true;
				}
				UVesselDefinition* Definition = CosmVesselAssembler::CreateDemoRocket(Controller);
				if (!Test.TestTrue(TEXT("BackgroundSwarmNoSolve creates a vessel definition"), Definition != nullptr))
				{
					Cleanup();
					return true;
				}
				const double RadiusM = Home.SurfaceRadiusM + 20000.0;
				const double SpeedMps = FMath::Sqrt(Home.GM / RadiusM);
				AVessel* Vessel = World->SpawnActorDeferred<AVessel>(
					AVessel::StaticClass(), FTransform::Identity, Controller, nullptr,
					ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
				if (!Test.TestTrue(TEXT("BackgroundSwarmNoSolve spawns the manual vessel"), Vessel != nullptr))
				{
					Cleanup();
					return true;
				}
				Vessel->SetVesselDefinition(Definition);
				Vessel->FinishSpawning(FTransform::Identity);
				Vessel->Tags.Add(TEXT("CosmPerfSwarmManual"));
				const FVector PosM = Home.UniPosM + FVector(RadiusM, 0.0, 0.0);
				const FVector VelMps(0.0, SpeedMps, 0.0);
				Vessel->InitializeInUniverse(PosM, VelMps);
				Vessel->ForceRailsStateAround(Home.Handle, PosM, VelMps);
				Vessel->SetBodyRelativeState(Home.Handle, PosM - Home.UniPosM, VelMps);
				Vessel->ToggleManual();
				if (!Test.TestFalse(TEXT("BackgroundSwarmNoSolve manual vessel leaves rails"), Vessel->IsOnRails()))
				{
					Cleanup();
					return true;
				}
				Spawned = Vessel;

				FCosmPerfRunMetadata Metadata;
				Metadata.ScenarioId = TEXT("PERF-014A");
				Metadata.Mode = ECosmPerfMode::Counters;
				Metadata.MapOrWorld = World->GetMapName();
				Metadata.MeasureSeconds = MeasureSeconds;
				Metadata.Iterations = 1;
				if (!Test.TestTrue(TEXT("BackgroundSwarmNoSolve starts the baseline run"), CosmPerf::BeginRun(Metadata)))
				{
					Cleanup();
					return true;
				}
				StartSec = Now;
				Phase = 1;
				return false;
			}

			if (Phase == 1)
			{
				if (Now - StartSec < MeasureSeconds) { return false; }
				CosmPerf::EndRun();
				const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
				Baseline = SnapshotBackgroundSwarmMetrics(Report);
				ExportScenarioReport(Test, Report, TEXT("BackgroundSwarmBaseline"));
				Test.TestTrue(TEXT("Baseline manual integration samples exist"), Baseline.ManualSamples > 0);
				Test.TestTrue(TEXT("Baseline manual integration p95 is measured"), Baseline.ManualP95Ms > 0.0);

				// Spawn 10k background records after the baseline has been captured.
				BeforeActors = CountVessels(World);
				Controller->CosmSignalSatelliteStress(SwarmCount);
				UCosmVesselSimulationSubsystem* Swarm = World->GetSubsystem<UCosmVesselSimulationSubsystem>();
				if (!Test.TestNotNull(TEXT("BackgroundSwarmNoSolve finds the swarm subsystem"), Swarm))
				{
					Cleanup();
					return true;
				}
				Test.TestEqual(TEXT("BackgroundSwarmNoSolve creates all background records"), Swarm->Num(), SwarmCount);
				AfterActors = CountVessels(World);
				Test.TestEqual(TEXT("Background swarm records do not create extra AVessel actors"), AfterActors, BeforeActors);
				StartSec = Now;
				Phase = 2;
				return false;
			}

			if (Phase == 2)
			{
				if (Now - StartSec < 0.25) { return false; }
				FCosmPerfRunMetadata Metadata;
				Metadata.ScenarioId = TEXT("PERF-014");
				Metadata.Mode = ECosmPerfMode::Counters;
				Metadata.MapOrWorld = World->GetMapName();
				Metadata.MeasureSeconds = MeasureSeconds;
				Metadata.Iterations = 1;
				if (!Test.TestTrue(TEXT("BackgroundSwarmNoSolve starts the swarm run"), CosmPerf::BeginRun(Metadata)))
				{
					Cleanup();
					return true;
				}
				StartSec = Now;
				Phase = 3;
				return false;
			}

			if (Phase == 3)
			{
				if (Now - StartSec < MeasureSeconds) { return false; }
				CosmPerf::EndRun();
				const FCosmPerfRunReport& Report = CosmPerf::GetLastReport();
				const FBackgroundSwarmMetrics WithSwarm = SnapshotBackgroundSwarmMetrics(Report);
				ExportScenarioReport(Test, Report, TEXT("BackgroundSwarmNoSolve"));
				const int32 FinalActors = CountVessels(World);
				Test.TestTrue(TEXT("Swarm manual integration samples exist"), WithSwarm.ManualSamples > 0);
				Test.TestTrue(TEXT("10k background records leave the solver contacts at baseline"),
					WithSwarm.ContactsLast <= Baseline.ContactsLast + 0.01);
				Test.TestTrue(TEXT("10k background records leave constraint rows at baseline"),
					WithSwarm.ConstraintRowsLast <= Baseline.ConstraintRowsLast + 0.01);
				Test.TestTrue(TEXT("10k background records leave solver iterations at baseline"),
					WithSwarm.SolverIterationsLast <= Baseline.SolverIterationsLast + 0.01);
				Test.TestTrue(TEXT("Only the active manual hull counts as a physics body"),
					WithSwarm.BodiesLast > 0.0 && WithSwarm.BodiesLast <= Baseline.BodiesLast + 0.01);
				Test.TestTrue(TEXT("Only the active manual island counts as a physics island"),
					WithSwarm.IslandsLast > 0.0 && WithSwarm.IslandsLast <= Baseline.IslandsLast + 0.01);
				Test.TestTrue(TEXT("Swarm records keep the same AVessel actor count"), FinalActors == AfterActors);
				const double P95Budget = Baseline.ManualP95Ms * 1.05 + 1.0e-6;
				Test.AddInfo(FString::Printf(
					TEXT("PERF-014 BackgroundSwarmNoSolve: records=%d actors=%d->%d baseline(mean=%.5f p95=%.5f p99=%.5f n=%lld bodies=%.0f islands=%.0f contacts=%.0f rows=%.0f iters=%.0f) swarm(mean=%.5f p95=%.5f p99=%.5f n=%lld bodies=%.0f islands=%.0f contacts=%.0f rows=%.0f iters=%.0f) p95Budget=%.5f"),
					SwarmCount, BeforeActors, FinalActors,
					Baseline.ManualMeanMs, Baseline.ManualP95Ms, Baseline.ManualP99Ms,
					static_cast<long long>(Baseline.ManualSamples),
					Baseline.BodiesLast, Baseline.IslandsLast, Baseline.ContactsLast,
					Baseline.ConstraintRowsLast, Baseline.SolverIterationsLast,
					WithSwarm.ManualMeanMs, WithSwarm.ManualP95Ms, WithSwarm.ManualP99Ms,
					static_cast<long long>(WithSwarm.ManualSamples),
					WithSwarm.BodiesLast, WithSwarm.IslandsLast, WithSwarm.ContactsLast,
					WithSwarm.ConstraintRowsLast, WithSwarm.SolverIterationsLast, P95Budget));
				Test.TestTrue(TEXT("Manual integration p95 stays within +5% of the no-swarm baseline"),
					WithSwarm.ManualP95Ms <= P95Budget);
				Cleanup();
				return true;
			}
			return false;
		}

	private:
		static int32 CountVessels(UWorld* World)
		{
			int32 Count = 0;
			if (World)
			{
				for (TActorIterator<AVessel> It(World); It; ++It) { ++Count; }
			}
			return Count;
		}

		void Cleanup()
		{
			if (Spawned.IsValid()) { Spawned->Destroy(); Spawned.Reset(); }
			if (UWorld* World = FindPerfGameWorld())
			{
				if (UCosmVesselSimulationSubsystem* Swarm = World->GetSubsystem<UCosmVesselSimulationSubsystem>())
				{
					Swarm->ClearStressRecords();
				}
			}
		}

		FAutomationTestBase& Test;
		TWeakObjectPtr<AVessel> Spawned;
		FBackgroundSwarmMetrics Baseline;
		double Deadline = 0.0;
		double StartSec = 0.0;
		double MeasureSeconds = 4.0;
		int32 SwarmCount = 10000;
		int32 BeforeActors = 0;
		int32 AfterActors = 0;
		int32 Phase = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCosmPerfBackgroundSwarmNoSolveTest,
		"CosmFoundry.Performance.BackgroundSwarmNoSolve",
		ScenarioWorldFlags)

	bool FCosmPerfBackgroundSwarmNoSolveTest::RunTest(const FString& Parameters)
	{
		(void)Parameters;
		AddCommand(new FCosmPerfBackgroundSwarmCommand(*this));
		return true;
	}

#endif // WITH_DEV_AUTOMATION_TESTS