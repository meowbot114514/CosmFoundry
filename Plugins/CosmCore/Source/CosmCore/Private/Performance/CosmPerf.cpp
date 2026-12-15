#include "Performance/CosmPerf.h"
#include "Performance/CosmLive.h"

#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "DynamicRHI.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformProperties.h"
#include "HAL/PlatformTLS.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/ScopeLock.h"
#include "Stats/Stats.h"
#include "Tickable.h"

#include <atomic>
#include <cfloat>

namespace
{
	constexpr int32 MaxRecordsPerThread = 131072;
	constexpr int32 MaxMetrics = 1024;
	/** Keep percentile samples bounded per metric; counters stay exact. */
	constexpr int64 TargetDurationSamples = 1024;
	constexpr int32 MaxFrameSamples = 200000;
	constexpr int32 MaxReportedEvents = 4096;

	struct FCosmPerfMetricState
	{
		FName Name;
		FString Unit;
		FName Category;
		ECosmPerfMetricType Type = ECosmPerfMetricType::Counter;

		// Counters and gauges are aggregated atomically; only duration/event
		// samples go through the per-thread ring. This keeps the ring from
		// overflowing on high-frequency counters.
		std::atomic<int64> Count{0};
		std::atomic<double> Sum{0.0};
		std::atomic<double> Last{0.0};
		std::atomic<double> Min{DBL_MAX};
		std::atomic<double> Max{-DBL_MAX};
	};

	void AtomicMin(std::atomic<double>& Target, double Value)
	{
		double Old = Target.load(std::memory_order_relaxed);
		while (Value < Old
			&& !Target.compare_exchange_weak(
				Old, Value,
				std::memory_order_relaxed, std::memory_order_relaxed))
		{
		}
	}

	void AtomicMax(std::atomic<double>& Target, double Value)
	{
		double Old = Target.load(std::memory_order_relaxed);
		while (Value > Old
			&& !Target.compare_exchange_weak(
				Old, Value,
				std::memory_order_relaxed, std::memory_order_relaxed))
		{
		}
	}

	void AtomicAdd(std::atomic<double>& Target, double Value)
	{
		double Old = Target.load(std::memory_order_relaxed);
		while (!Target.compare_exchange_weak(
			Old, Old + Value,
			std::memory_order_relaxed, std::memory_order_relaxed))
		{
		}
	}

	/**
	 * Deterministic downsampling keeps duration percentiles bounded even when
	 * a solver is called hundreds of thousands of times per second. The
	 * stride doubles as the count grows, so early samples are dense and later
	 * samples are a uniform sample of the tail.
	 */
	bool ShouldRetainDurationSample(int64 NewCount)
	{
		if (NewCount <= TargetDurationSamples)
		{
			return true;
		}
		int64 Bucket = TargetDurationSamples;
		int64 Stride = 1;
		while (Bucket < NewCount)
		{
			Bucket <<= 1;
			Stride <<= 1;
		}
		return (NewCount & (Stride - 1)) == 0;
	}

	struct FCosmPerfRecord
	{
		int32 MetricIndex = INDEX_NONE;
		double Value = 0.0;
		double TimeSeconds = 0.0;
		uint64 FrameIndex = 0;
	};

	/**
	 * Fixed-size, thread-local record buffer. Writers are lock-free; the
	 * exporter turns bAccepting off and waits for ActiveWriters to drain
	 * before reading. No allocation or formatting happens on the hot path.
	 */
	struct FCosmPerfThreadBuffer
	{
		FCosmPerfRecord Records[MaxRecordsPerThread];
		std::atomic<int32> Count{0};
		std::atomic<int32> Dropped{0};
		std::atomic<int32> ActiveWriters{0};
		uint32 ThreadId = 0;
	};

	struct FCosmPerfState
	{
		FCriticalSection RegistryLock;
		FCriticalSection FrameLock;

		std::atomic<bool> bRunning{false};
		std::atomic<bool> bCapturing{false};
		std::atomic<bool> bAccepting{false};
		std::atomic<ECosmPerfMode> Mode{ECosmPerfMode::Off};
		std::atomic<double> UniverseTime{0.0};

		/** Active counter/gauge/duration/event writers (atomic path). */
		std::atomic<int32> MetricWriters{0};

		FCosmPerfMetricState* Metrics[MaxMetrics] = {};
		std::atomic<int32> NumMetrics{0};
		TMap<FName, int32> MetricIndex;

		TArray<FCosmPerfThreadBuffer*> ThreadBuffers;

		TArray<FCosmPerfSample> FrameSamples;
		int32 FrameSamplesDropped = 0;

		TArray<FCosmPerfAssertion> Assertions;
		TArray<FString> Warnings;

		FCosmPerfRunMetadata Metadata;
		FCosmPerfRunReport LastReport;

		double StartWallSeconds = 0.0;
		uint64 StartFrame = 0;
		int32 RunCounter = 0;
	};

	FCosmPerfState& PerfState()
	{
		// Deliberately leaked: workers and static scopes can still reach it
		// during engine teardown.
		static FCosmPerfState* Instance = new FCosmPerfState();
		return *Instance;
	}

	thread_local FCosmPerfThreadBuffer* GThreadBuffer = nullptr;

	/** Keeps EndRun from aggregating while an atomic metric update is in flight. */
	struct FMetricWriterScope
	{
		explicit FMetricWriterScope(FCosmPerfState& InState)
			: StateRef(InState)
		{
			StateRef.MetricWriters.fetch_add(1, std::memory_order_acq_rel);
		}

		~FMetricWriterScope()
		{
			StateRef.MetricWriters.fetch_sub(1, std::memory_order_release);
		}

		FCosmPerfState& StateRef;
	};

	FCosmPerfThreadBuffer* GetThreadBuffer()
	{
		if (!PerfState().bAccepting.load(std::memory_order_acquire))
		{
			return nullptr;
		}
		if (!GThreadBuffer)
		{
			FCosmPerfThreadBuffer* NewBuffer = new FCosmPerfThreadBuffer();
			NewBuffer->ThreadId = FPlatformTLS::GetCurrentThreadId();
			{
				FScopeLock Lock(&PerfState().RegistryLock);
				PerfState().ThreadBuffers.Add(NewBuffer);
			}
			GThreadBuffer = NewBuffer;
		}
		return GThreadBuffer;
	}

	void RecordSample(int32 MetricIndex, double Value)
	{
		if (MetricIndex < 0
			|| MetricIndex >= PerfState().NumMetrics.load(std::memory_order_acquire))
		{
			return;
		}

		FCosmPerfThreadBuffer* Buffer = GetThreadBuffer();
		if (!Buffer)
		{
			return;
		}

		Buffer->ActiveWriters.fetch_add(1, std::memory_order_acq_rel);
		if (!PerfState().bAccepting.load(std::memory_order_acquire))
		{
			Buffer->ActiveWriters.fetch_sub(1, std::memory_order_release);
			return;
		}

		const int32 Index = Buffer->Count.fetch_add(1, std::memory_order_relaxed);
		if (Index < MaxRecordsPerThread)
		{
			FCosmPerfRecord& Rec = Buffer->Records[Index];
			Rec.MetricIndex = MetricIndex;
			Rec.Value = Value;
			Rec.TimeSeconds = FPlatformTime::Seconds();
			Rec.FrameIndex = GFrameCounter;
		}
		else
		{
			Buffer->Dropped.fetch_add(1, std::memory_order_relaxed);
		}

		Buffer->ActiveWriters.fetch_sub(1, std::memory_order_release);
	}

	void ResetThreadBuffers()
	{
		FScopeLock Lock(&PerfState().RegistryLock);
		for (FCosmPerfThreadBuffer* Buffer : PerfState().ThreadBuffers)
		{
			Buffer->Count.store(0, std::memory_order_relaxed);
			Buffer->Dropped.store(0, std::memory_order_relaxed);
		}
	}

	void WaitForWriters()
	{
		for (int32 Guard = 0; Guard < 2000; ++Guard)
		{
			bool bAnyWriter = PerfState().MetricWriters.load(std::memory_order_acquire) != 0;
			if (!bAnyWriter)
			{
				FScopeLock Lock(&PerfState().RegistryLock);
				for (FCosmPerfThreadBuffer* Buffer : PerfState().ThreadBuffers)
				{
					if (Buffer->ActiveWriters.load(std::memory_order_acquire) != 0)
					{
						bAnyWriter = true;
						break;
					}
				}
			}
			if (!bAnyWriter)
			{
				return;
			}
			FPlatformProcess::Sleep(0.001f);
		}
	}

	FString BuildConfigurationName()
	{
#if UE_BUILD_DEBUG
		return TEXT("Debug");
#elif UE_BUILD_DEVELOPMENT
		return TEXT("Development");
#elif UE_BUILD_TEST
		return TEXT("Test");
#elif UE_BUILD_SHIPPING
		return TEXT("Shipping");
#else
		return TEXT("Unknown");
#endif
	}

	FString CommandLineValue(const TCHAR* Key)
	{
		FString Value;
		FParse::Value(FCommandLine::Get(), Key, Value);
		return Value;
	}

	void FillMetadataDefaults(FCosmPerfRunMetadata& Metadata)
	{
		if (Metadata.SchemaVersion <= 0)
		{
			Metadata.SchemaVersion = 1;
		}
		if (Metadata.BuildConfiguration.IsEmpty())
		{
			Metadata.BuildConfiguration = BuildConfigurationName();
		}
		if (Metadata.EngineVersion.IsEmpty())
		{
			Metadata.EngineVersion = FEngineVersion::Current().ToString();
		}
		if (Metadata.Platform.IsEmpty())
		{
			Metadata.Platform = FString(ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName()));
		}
		if (Metadata.CpuName.IsEmpty())
		{
			Metadata.CpuName = FPlatformMisc::GetCPUBrand();
		}
		if (Metadata.PhysicalCores <= 0)
		{
			Metadata.PhysicalCores = FPlatformMisc::NumberOfCores();
		}
		if (Metadata.LogicalCores <= 0)
		{
			Metadata.LogicalCores = FPlatformMisc::NumberOfCoresIncludingHyperthreads();
		}
		if (Metadata.RamTotalMb <= 0)
		{
			Metadata.RamTotalMb = static_cast<int32>(
				FPlatformMemory::GetPhysicalGBRam() * 1024u);
		}
		if (Metadata.Rhi.IsEmpty())
		{
			Metadata.Rhi = FApp::GetGraphicsRHI();
		}
		if (GUsingNullRHI)
		{
			Metadata.Rhi = TEXT("NullRHI");
		}
		else if (GDynamicRHI)
		{
			if (Metadata.GpuName.IsEmpty()) { Metadata.GpuName = FPlatformMisc::GetPrimaryGPUBrand(); }
			if (IsInGameThread() && GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport
				&& Metadata.ResolutionX==0 && Metadata.ResolutionY==0)
			{
				const FIntPoint Size = GEngine->GameViewport->Viewport->GetSizeXY();
				Metadata.ResolutionX = Size.X;
				Metadata.ResolutionY = Size.Y;
			}
		}
		if (Metadata.GitCommit.IsEmpty())
		{
			Metadata.GitCommit = CommandLineValue(TEXT("CosmPerfGitCommit="));
			if (Metadata.GitCommit.IsEmpty())
			{
				Metadata.GitCommit = FPlatformMisc::GetEnvironmentVariable(
					TEXT("COSM_GIT_COMMIT"));
			}
		}
		if (Metadata.GitBranch.IsEmpty())
		{
			Metadata.GitBranch = CommandLineValue(TEXT("CosmPerfGitBranch="));
			if (Metadata.GitBranch.IsEmpty())
			{
				Metadata.GitBranch = FPlatformMisc::GetEnvironmentVariable(
					TEXT("COSM_GIT_BRANCH"));
			}
		}
		if (Metadata.MapOrWorld.IsEmpty())
		{
			Metadata.MapOrWorld = CommandLineValue(TEXT("CosmPerfWorld="));
		}
		if (Metadata.Seed == 0)
		{
			int32 Seed = 0;
			if (FParse::Value(FCommandLine::Get(), TEXT("CosmPerfSeed="), Seed))
			{
				Metadata.Seed = Seed;
			}
		}
		if (Metadata.ClockMode.IsEmpty())
		{
			Metadata.ClockMode = CommandLineValue(TEXT("CosmPerfClockMode="));
			if (Metadata.ClockMode.IsEmpty())
			{
				Metadata.ClockMode = TEXT("realtime");
			}
		}
		if (Metadata.FrameCap <= 0)
		{
			int32 FrameCap = 0;
			if (FParse::Value(FCommandLine::Get(), TEXT("CosmPerfFrameCap="), FrameCap))
			{
				Metadata.FrameCap = FMath::Max(FrameCap, 0);
			}
		}
		Metadata.bDeterministic =
			FParse::Param(FCommandLine::Get(), TEXT("Deterministic"));
		if (Metadata.StartUtc.IsEmpty())
		{
			Metadata.StartUtc = FDateTime::UtcNow().ToIso8601();
		}
		if (Metadata.RunId.IsEmpty())
		{
			FString Scenario = Metadata.ScenarioId.IsEmpty()
				? FString(TEXT("PERF")) : Metadata.ScenarioId;
			const FString Stamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"));
			const int32 Sequence = ++PerfState().RunCounter;
			Metadata.RunId = FString::Printf(
				TEXT("%s-%s-%03d"), *Scenario, *Stamp, Sequence);
		}
	}

	void EnsureSampler();

	void AggregateReport()
	{
		FCosmPerfState& S = PerfState();
		FCosmPerfRunReport Report;
		Report.Metadata = S.Metadata;
		Report.Metadata.MeasuredFrames = S.FrameSamples.Num();
		Report.Assertions = S.Assertions;
		Report.Warnings = S.Warnings;
		Report.FrameSamples = S.FrameSamples;
		Report.DurationSeconds = FPlatformTime::Seconds() - S.StartWallSeconds;

		const int32 MetricCount = S.NumMetrics.load(std::memory_order_acquire);
		TArray<TArray<double>> Distributions;
		Distributions.SetNum(MetricCount);

		int32 Dropped = S.FrameSamplesDropped;
		{
			FScopeLock Lock(&S.RegistryLock);
			for (FCosmPerfThreadBuffer* Buffer : S.ThreadBuffers)
			{
				const int32 Written = FMath::Min(
					Buffer->Count.load(std::memory_order_acquire),
					MaxRecordsPerThread);
				for (int32 Index = 0; Index < Written; ++Index)
				{
					const FCosmPerfRecord& Rec = Buffer->Records[Index];
					if (Rec.MetricIndex < 0 || Rec.MetricIndex >= MetricCount)
					{
						continue;
					}
					const FCosmPerfMetricState& Metric = *S.Metrics[Rec.MetricIndex];
					if (Metric.Type == ECosmPerfMetricType::Duration
						|| Metric.Type == ECosmPerfMetricType::Event)
					{
						Distributions[Rec.MetricIndex].Add(Rec.Value);
					}
					if (Metric.Type == ECosmPerfMetricType::Event
						&& Report.Events.Num() < MaxReportedEvents)
					{
						FCosmPerfEvent Event;
						Event.Name = Metric.Name.ToString();
						Event.Category = Metric.Category.ToString();
						Event.TimeSeconds = Rec.TimeSeconds;
						Event.FrameIndex = Rec.FrameIndex;
						Report.Events.Add(Event);
					}
				}
				Dropped += Buffer->Dropped.load(std::memory_order_relaxed);
			}
		}

		for (int32 Index = 0; Index < MetricCount; ++Index)
		{
			const FCosmPerfMetricState& Metric = *S.Metrics[Index];
			FCosmPerfMetricSummary Summary;
			Summary.Name = Metric.Name;
			Summary.Category = Metric.Category;
			Summary.Unit = Metric.Unit;
			Summary.Type = Metric.Type;
			Summary.Count = Metric.Count.load(std::memory_order_relaxed);
			Summary.Sum = Metric.Sum.load(std::memory_order_relaxed);
			Summary.Last = Metric.Last.load(std::memory_order_relaxed);
			Summary.Min = Metric.Min.load(std::memory_order_relaxed);
			Summary.Max = Metric.Max.load(std::memory_order_relaxed);
			if (Summary.Min == DBL_MAX)
			{
				Summary.Min = 0.0;
			}
			if (Summary.Max == -DBL_MAX)
			{
				Summary.Max = 0.0;
			}
			if (Summary.Count > 0)
			{
				Summary.Mean = Summary.Sum / static_cast<double>(Summary.Count);
			}

			TArray<double>& Values = Distributions[Index];
			if (Summary.Type == ECosmPerfMetricType::Duration
				|| Summary.Type == ECosmPerfMetricType::Event)
			{
				Summary.Retained = Values.Num();
			}
			if (Summary.Type == ECosmPerfMetricType::Event)
			{
				// Event records are never intentionally downsampled; any gap
				// is a real full-buffer loss.
				Summary.Dropped = FMath::Max(
					0, static_cast<int32>(Summary.Count) - Values.Num());
			}
			if (Values.Num() > 0)
			{
				Values.Sort();
				Summary.Median = Values[FMath::Clamp(
					FMath::FloorToInt(0.5 * (Values.Num() - 1)), 0, Values.Num() - 1)];
				Summary.P95 = Values[FMath::Clamp(
					FMath::CeilToInt(0.95 * Values.Num()) - 1, 0, Values.Num() - 1)];
				Summary.P99 = Values[FMath::Clamp(
					FMath::CeilToInt(0.99 * Values.Num()) - 1, 0, Values.Num() - 1)];
			}
			else if (Summary.Count > 0)
			{
				// Counters/gauges have no useful distribution; Last is the
				// value consumers actually read.
				Summary.Median = Summary.Last;
				Summary.P95 = Summary.Last;
				Summary.P99 = Summary.Last;
			}
			Report.Metrics.Add(MoveTemp(Summary));
		}

		Report.DroppedSamples = Dropped;
		if (Dropped > 0)
		{
			Report.Warnings.Add(FString::Printf(
				TEXT("Performance buffer overflow: %d sample(s) dropped."), Dropped));
		}

		bool bAnyFailed = false;
		for (const FCosmPerfAssertion& Assertion : Report.Assertions)
		{
			if (!Assertion.bPassed)
			{
				bAnyFailed = true;
				break;
			}
		}
		Report.Result = bAnyFailed
			? FString(TEXT("FAIL"))
			: (Report.Warnings.Num() > 0 ? FString(TEXT("WARNING")) : FString(TEXT("PASS")));

		S.LastReport = MoveTemp(Report);
	}

	class FCosmPerfSampler final : public FTickableGameObject
	{
	public:
		virtual ETickableTickType GetTickableTickType() const override
		{
			return ETickableTickType::Conditional;
		}

		virtual bool IsTickable() const override
		{
			return CosmPerf::IsCapturing();
		}

		virtual void Tick(float DeltaTime) override
		{
			FCosmPerfSample Sample;
			Sample.FrameIndex = GFrameCounter;
			Sample.WallTimeSeconds = FPlatformTime::Seconds();
			Sample.UniverseTimeSeconds = CosmPerf::GetUniverseTime();
			Sample.FrameTimeMs = DeltaTime * 1000.0f;
			static int32 MemorySampleCounter = 0;
			CosmLive::SampleEngine(Sample, MemorySampleCounter++ % 30 == 0);
			CosmPerf::CaptureFrameSample(Sample);

			static const CosmPerf::FCosmPerfMetricHandle FrameTime =
				CosmPerf::RegisterMetric(
					TEXT("cosm.engine.frame.frame_time_ms"),
					ECosmPerfMetricType::Duration,
					TEXT("ms"),
					TEXT("Engine.Frame"));
			CosmPerf::RecordDuration(FrameTime, Sample.FrameTimeMs);

			static const auto GameTime = CosmPerf::RegisterMetric(TEXT("cosm.engine.frame.game_thread_ms"),
				ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Engine.Frame"));
			static const auto RenderTime = CosmPerf::RegisterMetric(TEXT("cosm.engine.frame.render_thread_ms"),
				ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Engine.Frame"));
			static const auto GpuTime = CosmPerf::RegisterMetric(TEXT("cosm.engine.frame.gpu_frame_ms"),
				ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Engine.Frame"));
			if (Sample.GameThreadMs >= 0) { CosmPerf::RecordDuration(GameTime, Sample.GameThreadMs); }
			if (Sample.RenderThreadMs >= 0) { CosmPerf::RecordDuration(RenderTime, Sample.RenderThreadMs); }
			if (Sample.GpuFrameMs >= 0) { CosmPerf::RecordDuration(GpuTime, Sample.GpuFrameMs); }
			if (Sample.PeakMemoryMb >= 0)
			{
				static const auto Peak = CosmPerf::RegisterMetric(TEXT("cosm.engine.memory.peak_mb"),
					ECosmPerfMetricType::Gauge, TEXT("mb"), TEXT("Engine.Memory"));
				CosmPerf::SetGauge(Peak, Sample.PeakMemoryMb);
			}

			if (Sample.MemoryMb >= 0.0f)
			{
				static const CosmPerf::FCosmPerfMetricHandle Memory =
					CosmPerf::RegisterMetric(
						TEXT("cosm.engine.memory.current_mb"),
						ECosmPerfMetricType::Gauge,
						TEXT("mb"),
						TEXT("Engine.Memory"));
				CosmPerf::SetGauge(Memory, Sample.MemoryMb);
			}
		}

		virtual TStatId GetStatId() const override
		{
			RETURN_QUICK_DECLARE_CYCLE_STAT(FCosmPerfSampler, STATGROUP_Tickables);
		}
	};

	FCosmPerfSampler* GSampler = nullptr;

	void EnsureSampler()
	{
		if (!GSampler)
		{
			GSampler = new FCosmPerfSampler();
		}
	}

	void ConsoleSetMode(const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			return;
		}
		const int32 Value = FCString::Atoi(*Args[0]);
		CosmPerf::SetMode(static_cast<ECosmPerfMode>(FMath::Clamp(Value, 0, 2)));
	}

	void ConsoleStatus(const TArray<FString>& Args)
	{
		(void)Args;
		UE_LOG(LogTemp, Display, TEXT("%s"), *CosmPerf::GetStatusLine());
	}

	void ConsoleExport(const TArray<FString>& Args)
	{
		FString Error;
		const FString Dir = Args.Num() > 0 ? Args[0] : FString();
		if (!CosmPerf::Export(Dir, Error))
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmPerf: export failed: %s"), *Error);
			return;
		}
		UE_LOG(LogTemp, Display, TEXT("CosmPerf: exported %s"), *Dir);
	}

	FAutoConsoleCommand CosmPerfModeCommand(
		TEXT("CosmPerfMode"),
		TEXT("CosmPerfMode <0|1|2>  Set performance capture mode (Off/Counters/Trace)."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ConsoleSetMode));

	FAutoConsoleCommand CosmPerfStatusCommand(
		TEXT("CosmPerfStatus"),
		TEXT("CosmPerfStatus  Print the current performance run state."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ConsoleStatus));

	FAutoConsoleCommand CosmPerfExportCommand(
		TEXT("CosmPerfExport"),
		TEXT("CosmPerfExport [OutputDir]  Export the last completed performance run."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ConsoleExport));
}

namespace CosmPerf
{
	void SetMode(ECosmPerfMode NewMode)
	{
		FCosmPerfState& S = PerfState();
		S.Mode.store(NewMode, std::memory_order_relaxed);
		const bool bNowCapturing = S.bRunning.load(std::memory_order_acquire)
			&& NewMode != ECosmPerfMode::Off;
		S.bCapturing.store(bNowCapturing, std::memory_order_release);
		S.bAccepting.store(bNowCapturing, std::memory_order_release);
		if (bNowCapturing)
		{
			EnsureSampler();
		}
	}

	ECosmPerfMode GetMode()
	{
		return PerfState().Mode.load(std::memory_order_relaxed);
	}

	bool IsRunning()
	{
		return PerfState().bRunning.load(std::memory_order_acquire);
	}

	bool IsCapturing()
	{
		return PerfState().bCapturing.load(std::memory_order_relaxed);
	}

	bool IsTrace()
	{
		return GetMode() == ECosmPerfMode::Trace;
	}

	FCosmPerfMetricHandle RegisterMetric(
		const TCHAR* Name,
		ECosmPerfMetricType Type,
		const TCHAR* Unit,
		const TCHAR* Category)
	{
		if (!Name || !*Name)
		{
			return FCosmPerfMetricHandle{};
		}

		const FName MetricName(Name);
		FCosmPerfState& S = PerfState();
		FScopeLock Lock(&S.RegistryLock);
		if (const int32* Found = S.MetricIndex.Find(MetricName))
		{
			return FCosmPerfMetricHandle{*Found};
		}

		const int32 Index = S.NumMetrics.load(std::memory_order_relaxed);
		if (Index >= MaxMetrics)
		{
			return FCosmPerfMetricHandle{};
		}
		FCosmPerfMetricState* Metric = new FCosmPerfMetricState();
		Metric->Name = MetricName;
		Metric->Unit = Unit ? Unit : TEXT("");
		Metric->Category = Category ? FName(Category) : FName(TEXT("General"));
		Metric->Type = Type;
		S.Metrics[Index] = Metric;
		S.MetricIndex.Add(MetricName, Index);
		S.NumMetrics.store(Index + 1, std::memory_order_release);
		return FCosmPerfMetricHandle{Index};
	}

	FCosmPerfMetricHandle FindMetric(const TCHAR* Name)
	{
		if (!Name || !*Name)
		{
			return FCosmPerfMetricHandle{};
		}
		FCosmPerfState& S = PerfState();
		FScopeLock Lock(&S.RegistryLock);
		if (const int32* Found = S.MetricIndex.Find(FName(Name)))
		{
			return FCosmPerfMetricHandle{*Found};
		}
		return FCosmPerfMetricHandle{};
	}

	namespace
	{
		FCosmPerfMetricState* GetMetricState(int32 Index)
		{
			if (Index < 0
				|| Index >= PerfState().NumMetrics.load(std::memory_order_acquire))
			{
				return nullptr;
			}
			return PerfState().Metrics[Index];
		}
	}

	void AddCounter(FCosmPerfMetricHandle Handle, int64 Delta)
	{
		FCosmPerfState& S = PerfState();
		FMetricWriterScope Writer(S);
		if (!S.bAccepting.load(std::memory_order_acquire))
		{
			return;
		}
		FCosmPerfMetricState* Metric = GetMetricState(Handle.Index);
		if (!Metric)
		{
			return;
		}
		Metric->Count.fetch_add(1, std::memory_order_relaxed);
		AtomicAdd(Metric->Sum, static_cast<double>(Delta));
		Metric->Last.store(static_cast<double>(Delta), std::memory_order_relaxed);
	}

	void SetGauge(FCosmPerfMetricHandle Handle, double Value)
	{
		FCosmPerfState& S = PerfState();
		FMetricWriterScope Writer(S);
		if (!S.bAccepting.load(std::memory_order_acquire))
		{
			return;
		}
		FCosmPerfMetricState* Metric = GetMetricState(Handle.Index);
		if (!Metric)
		{
			return;
		}
		Metric->Count.fetch_add(1, std::memory_order_relaxed);
		Metric->Last.store(Value, std::memory_order_relaxed);
		AtomicMin(Metric->Min, Value);
		AtomicMax(Metric->Max, Value);
	}

	void RecordDuration(FCosmPerfMetricHandle Handle, double DurationMs)
	{
		FCosmPerfState& S = PerfState();
		FMetricWriterScope Writer(S);
		if (!S.bAccepting.load(std::memory_order_acquire))
		{
			return;
		}
		FCosmPerfMetricState* Metric = GetMetricState(Handle.Index);
		if (!Metric)
		{
			return;
		}
		const double Value = FMath::IsFinite(DurationMs) ? DurationMs : 0.0;
		const int64 NewCount = Metric->Count.fetch_add(
			1, std::memory_order_relaxed) + 1;
		AtomicAdd(Metric->Sum, Value);
		Metric->Last.store(Value, std::memory_order_relaxed);
		AtomicMin(Metric->Min, Value);
		AtomicMax(Metric->Max, Value);
		if (ShouldRetainDurationSample(NewCount))
		{
			RecordSample(Handle.Index, Value);
		}
	}

	void AddEvent(FCosmPerfMetricHandle Handle)
	{
		FCosmPerfState& S = PerfState();
		FMetricWriterScope Writer(S);
		if (!S.bAccepting.load(std::memory_order_acquire))
		{
			return;
		}
		FCosmPerfMetricState* Metric = GetMetricState(Handle.Index);
		if (!Metric)
		{
			return;
		}
		Metric->Count.fetch_add(1, std::memory_order_relaxed);
		Metric->Last.store(1.0, std::memory_order_relaxed);
		RecordSample(Handle.Index, 1.0);
	}

	void AddCounter(const TCHAR* Name, int64 Delta)
	{
		FCosmPerfMetricHandle Handle = FindMetric(Name);
		if (!Handle.IsValid())
		{
			Handle = RegisterMetric(
				Name, ECosmPerfMetricType::Counter, TEXT("count"), TEXT("General"));
		}
		AddCounter(Handle, Delta);
	}

	void SetGauge(const TCHAR* Name, double Value)
	{
		FCosmPerfMetricHandle Handle = FindMetric(Name);
		if (!Handle.IsValid())
		{
			Handle = RegisterMetric(
				Name, ECosmPerfMetricType::Gauge, TEXT("value"), TEXT("General"));
		}
		SetGauge(Handle, Value);
	}

	void RecordDuration(const TCHAR* Name, double DurationMs)
	{
		FCosmPerfMetricHandle Handle = FindMetric(Name);
		if (!Handle.IsValid())
		{
			Handle = RegisterMetric(
				Name, ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("General"));
		}
		RecordDuration(Handle, DurationMs);
	}

	void AddEvent(const TCHAR* Name)
	{
		FCosmPerfMetricHandle Handle = FindMetric(Name);
		if (!Handle.IsValid())
		{
			Handle = RegisterMetric(
				Name, ECosmPerfMetricType::Event, TEXT("event"), TEXT("General"));
		}
		AddEvent(Handle);
	}

	bool BeginRun(const FCosmPerfRunMetadata& InMetadata)
	{
		FCosmPerfState& S = PerfState();
		if (S.bRunning.load(std::memory_order_acquire))
		{
			return false;
		}

		// The previous run must have drained its writers.
		S.bAccepting.store(false, std::memory_order_release);
		S.bCapturing.store(false, std::memory_order_release);
		WaitForWriters();

		{
			FScopeLock Lock(&S.FrameLock);
			S.FrameSamples.Reset();
			S.FrameSamplesDropped = 0;
		}
		S.Assertions.Reset();
		S.Warnings.Reset();
		S.LastReport = FCosmPerfRunReport();
		S.Metadata = InMetadata;
		FillMetadataDefaults(S.Metadata);

		ResetThreadBuffers();

		{
			FScopeLock Lock(&S.RegistryLock);
			const int32 MetricCount = S.NumMetrics.load(std::memory_order_acquire);
			for (int32 Index = 0; Index < MetricCount; ++Index)
			{
				FCosmPerfMetricState* Metric = S.Metrics[Index];
				Metric->Count.store(0, std::memory_order_relaxed);
				Metric->Sum.store(0.0, std::memory_order_relaxed);
				Metric->Last.store(0.0, std::memory_order_relaxed);
				Metric->Min.store(DBL_MAX, std::memory_order_relaxed);
				Metric->Max.store(-DBL_MAX, std::memory_order_relaxed);
			}
		}

		S.StartWallSeconds = FPlatformTime::Seconds();
		S.StartFrame = GFrameCounter;
		S.Mode.store(S.Metadata.Mode, std::memory_order_relaxed);
		S.bRunning.store(true, std::memory_order_release);

		const bool bCapture = S.Metadata.Mode != ECosmPerfMode::Off;
		S.bCapturing.store(bCapture, std::memory_order_release);
		S.bAccepting.store(bCapture, std::memory_order_release);
		if (bCapture)
		{
			EnsureSampler();
		}
		return true;
	}

	void EndRun()
	{
		FCosmPerfState& S = PerfState();
		if (!S.bRunning.load(std::memory_order_acquire))
		{
			return;
		}

		S.bAccepting.store(false, std::memory_order_release);
		S.bCapturing.store(false, std::memory_order_release);
		WaitForWriters();
		{
			// Sampling and aggregation must not overlap: a sampler that passed
			// its outer checks re-checks bCapturing under this lock.
			FScopeLock FrameLock(&S.FrameLock);
			AggregateReport();
		}

		S.bRunning.store(false, std::memory_order_release);
	}

	const FCosmPerfRunReport& GetLastReport()
	{
		return PerfState().LastReport;
	}

	FString GetRunId()
	{
		return PerfState().LastReport.Metadata.RunId.IsEmpty()
			? PerfState().Metadata.RunId
			: PerfState().LastReport.Metadata.RunId;
	}

	FString GetScenarioId()
	{
		return PerfState().Metadata.ScenarioId;
	}

	void AddAssertion(const TCHAR* Name, bool bPassed, const TCHAR* Detail)
	{
		FCosmPerfAssertion Assertion;
		Assertion.Name = Name ? Name : TEXT("");
		Assertion.bPassed = bPassed;
		Assertion.Detail = Detail ? Detail : TEXT("");
		PerfState().Assertions.Add(MoveTemp(Assertion));
	}

	void AddWarning(const TCHAR* Warning)
	{
		if (Warning && *Warning)
		{
			PerfState().Warnings.Add(Warning);
		}
	}

	void CaptureFrameSample(const FCosmPerfSample& Sample)
	{
		FCosmPerfState& S = PerfState();
		FScopeLock Lock(&S.FrameLock);
		if (!S.bCapturing.load(std::memory_order_acquire))
		{
			return;
		}
		if (S.FrameSamples.Num() < MaxFrameSamples)
		{
			S.Metadata.bGpuFrameTimeAvailable |= Sample.GpuFrameMs >= 0.0f;
			S.FrameSamples.Add(Sample);
		}
		else
		{
			++S.FrameSamplesDropped;
		}
	}

	void SetUniverseTime(double TimeSec)
	{
		PerfState().UniverseTime.store(TimeSec, std::memory_order_relaxed);
	}

	double GetUniverseTime()
	{
		return PerfState().UniverseTime.load(std::memory_order_relaxed);
	}

	int32 GetDroppedSampleCount()
	{
		FCosmPerfState& S = PerfState();
		int32 Dropped = S.FrameSamplesDropped;
		FScopeLock Lock(&S.RegistryLock);
		for (FCosmPerfThreadBuffer* Buffer : S.ThreadBuffers)
		{
			Dropped += Buffer->Dropped.load(std::memory_order_relaxed);
		}
		return Dropped;
	}

	FString GetStatusLine()
	{
		FCosmPerfState& S = PerfState();
		return FString::Printf(
			TEXT("CosmPerf: running=%d mode=%d run=%s scenario=%s frames=%d dropped=%d metrics=%d"),
			S.bRunning.load(std::memory_order_relaxed) ? 1 : 0,
			static_cast<int32>(S.Mode.load(std::memory_order_relaxed)),
			*S.Metadata.RunId,
			*S.Metadata.ScenarioId,
			S.FrameSamples.Num(),
			GetDroppedSampleCount(),
			S.NumMetrics.load(std::memory_order_relaxed));
	}
}