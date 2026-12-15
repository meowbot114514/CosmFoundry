#include "Performance/CosmPerf.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	FString SanitizePathSegment(const FString& In)
	{
		FString Out = In;
		const TCHAR* Invalid = TEXT("/\\:*?\"<>|");
		for (const TCHAR* Char = Invalid; *Char; ++Char)
		{
			Out.ReplaceCharInline(*Char, TEXT('_'));
		}
		if (Out.IsEmpty())
		{
			Out = TEXT("unnamed");
		}
		return Out;
	}

	FString TypeToString(ECosmPerfMetricType Type)
	{
		switch (Type)
		{
		case ECosmPerfMetricType::Counter: return TEXT("Counter");
		case ECosmPerfMetricType::Gauge: return TEXT("Gauge");
		case ECosmPerfMetricType::Duration: return TEXT("Duration");
		case ECosmPerfMetricType::Event: return TEXT("Event");
		default: return TEXT("Unknown");
		}
	}

	TSharedPtr<FJsonObject> MakeMetadataObject(const FCosmPerfRunMetadata& Metadata)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetNumberField(TEXT("schema_version"), Metadata.SchemaVersion);
		Obj->SetStringField(TEXT("run_id"), Metadata.RunId);
		Obj->SetStringField(TEXT("scenario_id"), Metadata.ScenarioId);
		Obj->SetStringField(TEXT("git_commit"), Metadata.GitCommit);
		Obj->SetStringField(TEXT("git_branch"), Metadata.GitBranch);
		Obj->SetStringField(TEXT("build_configuration"), Metadata.BuildConfiguration);
		Obj->SetStringField(TEXT("engine_version"), Metadata.EngineVersion);
		Obj->SetStringField(TEXT("platform"), Metadata.Platform);
		Obj->SetStringField(TEXT("cpu_name"), Metadata.CpuName);
		Obj->SetNumberField(TEXT("physical_cores"), Metadata.PhysicalCores);
		Obj->SetNumberField(TEXT("logical_cores"), Metadata.LogicalCores);
		Obj->SetStringField(TEXT("gpu_name"), Metadata.GpuName);
		Obj->SetStringField(TEXT("rhi"), Metadata.Rhi);
		Obj->SetNumberField(TEXT("ram_total_mb"), Metadata.RamTotalMb);
		Obj->SetNumberField(TEXT("resolution_x"), Metadata.ResolutionX);
		Obj->SetNumberField(TEXT("resolution_y"), Metadata.ResolutionY);
		Obj->SetStringField(TEXT("map_or_world"), Metadata.MapOrWorld);
		Obj->SetNumberField(TEXT("seed"), Metadata.Seed);
		Obj->SetStringField(TEXT("clock_mode"), Metadata.ClockMode);
		Obj->SetNumberField(TEXT("frame_cap"), Metadata.FrameCap);
		Obj->SetBoolField(TEXT("deterministic"), Metadata.bDeterministic);
		Obj->SetStringField(TEXT("start_utc"), Metadata.StartUtc);
		Obj->SetNumberField(TEXT("warmup_seconds"), Metadata.WarmupSeconds);
		Obj->SetNumberField(TEXT("measure_seconds"), Metadata.MeasureSeconds);
		Obj->SetNumberField(TEXT("iterations"), Metadata.Iterations);
		Obj->SetNumberField(TEXT("warmup_frames"), Metadata.WarmupFrames);
		Obj->SetNumberField(TEXT("measured_frames"), Metadata.MeasuredFrames);
		Obj->SetBoolField(TEXT("gpu_frame_time_available"), Metadata.bGpuFrameTimeAvailable);
		return Obj;
	}

	bool WriteJson(
		const FString& Path,
		const TSharedRef<FJsonObject>& Object,
		FString& OutError)
	{
		FString Text;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
		if (!FJsonSerializer::Serialize(Object, Writer))
		{
			OutError = FString::Printf(TEXT("Failed to serialize %s"), *Path);
			return false;
		}
		if (!FFileHelper::SaveStringToFile(
			Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			OutError = FString::Printf(TEXT("Failed to write %s"), *Path);
			return false;
		}
		return true;
	}

	TSharedPtr<FJsonObject> MakeSummaryObject(const FCosmPerfRunReport& Report)
	{
		TSharedPtr<FJsonObject> Root = MakeMetadataObject(Report.Metadata);
		Root->SetStringField(TEXT("result"), Report.Result);
		Root->SetNumberField(TEXT("duration_seconds"), Report.DurationSeconds);
		Root->SetNumberField(TEXT("dropped_samples"), Report.DroppedSamples);

		TSharedPtr<FJsonObject> Sample = MakeShared<FJsonObject>();
		Sample->SetNumberField(TEXT("warmup_seconds"), Report.Metadata.WarmupSeconds);
		Sample->SetNumberField(TEXT("measure_seconds"), Report.Metadata.MeasureSeconds);
		Sample->SetNumberField(TEXT("iterations"), Report.Metadata.Iterations);
		Sample->SetNumberField(TEXT("frame_samples"), Report.FrameSamples.Num());
		Root->SetObjectField(TEXT("sample"), Sample);

		TSharedPtr<FJsonObject> Metrics = MakeShared<FJsonObject>();
		for (const FCosmPerfMetricSummary& Metric : Report.Metrics)
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetNumberField(TEXT("count"), static_cast<double>(Metric.Count));
			Entry->SetNumberField(TEXT("sum"), Metric.Sum);
			Entry->SetNumberField(TEXT("min"), Metric.Min);
			Entry->SetNumberField(TEXT("mean"), Metric.Mean);
			Entry->SetNumberField(TEXT("median"), Metric.Median);
			Entry->SetNumberField(TEXT("p95"), Metric.P95);
			Entry->SetNumberField(TEXT("p99"), Metric.P99);
			Entry->SetNumberField(TEXT("max"), Metric.Max);
			Entry->SetNumberField(TEXT("last"), Metric.Last);
			Entry->SetNumberField(TEXT("retained"), Metric.Retained);
			Entry->SetNumberField(TEXT("dropped"), Metric.Dropped);
			Entry->SetStringField(TEXT("unit"), Metric.Unit);
			Entry->SetStringField(TEXT("category"), Metric.Category.ToString());
			Entry->SetStringField(TEXT("type"), TypeToString(Metric.Type));
			Metrics->SetObjectField(Metric.Name.ToString(), Entry);
		}
		Root->SetObjectField(TEXT("metrics"), Metrics);

		TArray<TSharedPtr<FJsonValue>> Assertions;
		for (const FCosmPerfAssertion& Assertion : Report.Assertions)
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("name"), Assertion.Name);
			Entry->SetBoolField(TEXT("passed"), Assertion.bPassed);
			Entry->SetStringField(TEXT("detail"), Assertion.Detail);
			Assertions.Add(MakeShared<FJsonValueObject>(Entry));
		}
		Root->SetArrayField(TEXT("assertions"), Assertions);

		TArray<TSharedPtr<FJsonValue>> Warnings;
		for (const FString& Warning : Report.Warnings)
		{
			Warnings.Add(MakeShared<FJsonValueString>(Warning));
		}
		Root->SetArrayField(TEXT("warnings"), Warnings);
		return Root;
	}

	bool WriteMetricsCsv(const FString& Path, const FCosmPerfRunReport& Report, FString& OutError)
	{
		FString Csv;
		Csv.Reserve(1024 + Report.FrameSamples.Num() * 256);
		Csv += TEXT("run_id,scenario_id,sample_index,frame_index,wall_time_seconds,universe_time_seconds,metric_name,metric_value,unit,category\n");

		const FString RunId = Report.Metadata.RunId;
		const FString ScenarioId = Report.Metadata.ScenarioId;
		for (int32 Index = 0; Index < Report.FrameSamples.Num(); ++Index)
		{
			const FCosmPerfSample& Sample = Report.FrameSamples[Index];
			auto AddRow = [&Csv, &RunId, &ScenarioId, Index](const FCosmPerfSample& InSample,
				const TCHAR* Metric, double Value, const TCHAR* Unit, const TCHAR* Category)
			{
				Csv += FString::Printf(
					TEXT("%s,%s,%d,%llu,%.6f,%.6f,%s,%.6f,%s,%s\n"),
					*RunId, *ScenarioId, Index, InSample.FrameIndex,
					InSample.WallTimeSeconds, InSample.UniverseTimeSeconds,
					Metric, Value, Unit, Category);
			};

			AddRow(Sample, TEXT("cosm.engine.frame.frame_time_ms"),
				Sample.FrameTimeMs, TEXT("ms"), TEXT("Engine.Frame"));
			if (Sample.GameThreadMs >= 0.0f)
			{
				AddRow(Sample, TEXT("cosm.engine.frame.game_thread_ms"),
					Sample.GameThreadMs, TEXT("ms"), TEXT("Engine.Frame"));
			}
			if (Sample.RenderThreadMs >= 0.0f)
			{
				AddRow(Sample, TEXT("cosm.engine.frame.render_thread_ms"),
					Sample.RenderThreadMs, TEXT("ms"), TEXT("Engine.Frame"));
			}
			if (Sample.GpuFrameMs >= 0.0f)
			{
				AddRow(Sample, TEXT("cosm.engine.frame.gpu_frame_ms"),
					Sample.GpuFrameMs, TEXT("ms"), TEXT("Engine.Frame"));
			}
			if (Sample.PeakMemoryMb >= 0.0f)
			{
				AddRow(Sample, TEXT("cosm.engine.memory.peak_mb"), Sample.PeakMemoryMb, TEXT("mb"), TEXT("Engine.Memory"));
			}
			if (Sample.MemoryMb >= 0.0f)
			{
				AddRow(Sample, TEXT("cosm.engine.memory.current_mb"),
					Sample.MemoryMb, TEXT("mb"), TEXT("Engine.Memory"));
			}
		}

		if (!FFileHelper::SaveStringToFile(
			Csv, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			OutError = FString::Printf(TEXT("Failed to write %s"), *Path);
			return false;
		}
		return true;
	}

	bool WriteMetricSummaryCsv(const FString& Path, const FCosmPerfRunReport& Report, FString& OutError)
	{
		FString Csv;
		Csv.Reserve(256 + Report.Metrics.Num() * 160);
		Csv += TEXT("run_id,scenario_id,metric_name,metric_type,unit,category,count,sum,min,mean,median,p95,p99,max,last,retained,dropped\n");
		for (const FCosmPerfMetricSummary& Metric : Report.Metrics)
		{
			Csv += FString::Printf(
				TEXT("%s,%s,%s,%s,%s,%s,%lld,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%d\n"),
				*Report.Metadata.RunId,
				*Report.Metadata.ScenarioId,
				*Metric.Name.ToString(),
				*TypeToString(Metric.Type),
				*Metric.Unit,
				*Metric.Category.ToString(),
				Metric.Count, Metric.Sum, Metric.Min, Metric.Mean,
				Metric.Median, Metric.P95, Metric.P99, Metric.Max, Metric.Last,
				Metric.Retained, Metric.Dropped);
		}
		if (!FFileHelper::SaveStringToFile(
			Csv, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			OutError = FString::Printf(TEXT("Failed to write %s"), *Path);
			return false;
		}
		return true;
	}

	bool WriteAssertionsJson(const FString& Path, const FCosmPerfRunReport& Report, FString& OutError)
	{
		TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("run_id"), Report.Metadata.RunId);
		Root->SetStringField(TEXT("scenario_id"), Report.Metadata.ScenarioId);
		TArray<TSharedPtr<FJsonValue>> Assertions;
		for (const FCosmPerfAssertion& Assertion : Report.Assertions)
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("name"), Assertion.Name);
			Entry->SetBoolField(TEXT("passed"), Assertion.bPassed);
			Entry->SetStringField(TEXT("detail"), Assertion.Detail);
			Assertions.Add(MakeShared<FJsonValueObject>(Entry));
		}
		Root->SetArrayField(TEXT("assertions"), Assertions);
		return WriteJson(Path, Root.ToSharedRef(), OutError);
	}
}

namespace CosmPerf
{
	bool Export(const FString& OutputDir, FString& OutError)
	{
		OutError.Reset();
		const FCosmPerfRunReport& Report = GetLastReport();
		if (Report.Metadata.RunId.IsEmpty())
		{
			OutError = TEXT("No completed performance run to export.");
			return false;
		}

		FString Directory = OutputDir;
		if (Directory.IsEmpty())
		{
			Directory = FPaths::Combine(
				FPaths::ProjectSavedDir(),
				TEXT("TestReports/Performance"),
				SanitizePathSegment(Report.Metadata.ScenarioId),
				SanitizePathSegment(Report.Metadata.RunId));
		}
		if (!IFileManager::Get().MakeDirectory(*Directory, true))
		{
			OutError = FString::Printf(TEXT("Failed to create %s"), *Directory);
			return false;
		}

		const FString MetadataPath = FPaths::Combine(Directory, TEXT("Metadata.json"));
		const FString SummaryPath = FPaths::Combine(Directory, TEXT("Summary.json"));
		const FString AssertionsPath = FPaths::Combine(Directory, TEXT("Assertions.json"));
		const FString MetricsPath = FPaths::Combine(Directory, TEXT("Metrics.csv"));
		const FString MetricSummaryPath = FPaths::Combine(Directory, TEXT("MetricSummary.csv"));

		if (!WriteJson(MetadataPath, MakeMetadataObject(Report.Metadata).ToSharedRef(), OutError)
			|| !WriteJson(SummaryPath, MakeSummaryObject(Report).ToSharedRef(), OutError)
			|| !WriteAssertionsJson(AssertionsPath, Report, OutError)
			|| !WriteMetricsCsv(MetricsPath, Report, OutError)
			|| !WriteMetricSummaryCsv(MetricSummaryPath, Report, OutError))
		{
			return false;
		}
		return true;
	}

	bool Export(const FString& OutputDir)
	{
		FString Error;
		const bool bOk = Export(OutputDir, Error);
		if (!bOk && !Error.IsEmpty())
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmPerf: %s"), *Error);
		}
		return bOk;
	}
}