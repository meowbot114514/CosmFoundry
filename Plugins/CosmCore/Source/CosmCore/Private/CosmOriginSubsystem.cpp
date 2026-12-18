#include "CosmOriginSubsystem.h"

#include "CosmArchTrace.h"
#include "Performance/CosmPerf.h"

#include "Components/LightComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/CommandLine.h"
#include "SceneInterface.h"
#include "Stats/Stats.h"
#include "UObject/UObjectIterator.h"

namespace
{
	struct FOriginPerfMetrics
	{
		CosmPerf::FCosmPerfMetricHandle FrameDragMs = CosmPerf::RegisterMetric(
			TEXT("cosm.core.origin.frame_drag_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Core.Origin"));
		CosmPerf::FCosmPerfMetricHandle LastFrameDragM = CosmPerf::RegisterMetric(
			TEXT("cosm.core.origin.last_frame_drag_m"),
			ECosmPerfMetricType::Gauge, TEXT("m"), TEXT("Core.Origin"));
		CosmPerf::FCosmPerfMetricHandle RebaseCount = CosmPerf::RegisterMetric(
			TEXT("cosm.core.origin.rebase_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Core.Origin"));
		CosmPerf::FCosmPerfMetricHandle RebaseMs = CosmPerf::RegisterMetric(
			TEXT("cosm.core.origin.rebase_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Core.Origin"));
		CosmPerf::FCosmPerfMetricHandle RebaseEvent = CosmPerf::RegisterMetric(
			TEXT("cosm.core.origin.rebase_event"),
			ECosmPerfMetricType::Event, TEXT("event"), TEXT("Core.Origin"));
		CosmPerf::FCosmPerfMetricHandle RebaseRejected = CosmPerf::RegisterMetric(
			TEXT("cosm.core.origin.rebase_rejected_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Core.Origin"));
	};

	FOriginPerfMetrics& GetOriginPerfMetrics()
	{
		static FOriginPerfMetrics Metrics;
		return Metrics;
	}
}

void UCosmOriginSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UniverseOriginM = FVector::ZeroVector;
	FocusActor = nullptr;
	bFrameBodyValid = false;
	FrameBodyUniM = FVector::ZeroVector;
	LastFrameBodyUniM = FVector::ZeroVector;
	RebaseCount = 0;
	LastRebaseDeltaM = FVector::ZeroVector;
	LastFrameDragM = 0.0;
	bOriginLog = FParse::Param(
		FCommandLine::Get(), TEXT("CosmOriginLog"));
}

void UCosmOriginSubsystem::Deinitialize()
{
	FocusActor = nullptr;
	Super::Deinitialize();
}

FVector UCosmOriginSubsystem::ToWorldCm(const FVector& UniM) const
{
	return (UniM - UniverseOriginM) * 100.0;
}

FVector UCosmOriginSubsystem::ToUniverseM(const FVector& WorldCm) const
{
	return UniverseOriginM + WorldCm / 100.0;
}

void UCosmOriginSubsystem::SetFrameBodyUniM(const FVector& BodyUniM)
{
	FrameBodyUniM = BodyUniM;
}

void UCosmOriginSubsystem::SetFrameBody(
	const FCosmBodyHandle& Handle, const FVector& BodyUniM)
{
	if (bFrameBodyValid && !(FrameBodyHandle == Handle))
	{
		// The focus crossed an SOI. Do not treat the distance between the old
		// and new anchor as this frame's orbital drag: doing so shifts every
		// actor by millions of metres and is the source of the broken planet
		// rendering right at a cross-body SOI handoff.
		LastFrameBodyUniM = BodyUniM;
	}
	FrameBodyHandle = Handle;
	FrameBodyUniM = BodyUniM;
}

void UCosmOriginSubsystem::InitializeOriginAt(const FVector& UniAnchorM)
{
	COSM_ARCH_SCOPE_CAT(TEXT("InitializeOriginAt"), TEXT("Origin"));
	UniverseOriginM = UniAnchorM;
	if (bFrameBodyValid)
	{
		// Keep frame-drag consistent when re-anchored mid-flight.
		LastFrameBodyUniM = FrameBodyUniM;
	}
}

void UCosmOriginSubsystem::Tick(float DeltaTime)
{
	if (!bOrbitDriven)
	{
		TickAfterOrbit(DeltaTime);
	}
}

void UCosmOriginSubsystem::TickAfterOrbit(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// --- 1. frame drag: compensate the SOI body's on-rails motion ---
	// Live switch: a frame drag moves the origin outside ApplyRebase, so anything
	// placed earlier in the same frame is a frame behind. Setting this to 0 is the
	// quickest way to tell whether a shimmer comes from the drag or from terrain.
	static TAutoConsoleVariable<float> CVarFrameDrag(
		TEXT("cosm.Origin.FrameDrag"), 1.0f,
		TEXT("1 keeps the world origin tracking the SOI body (default), 0 disables the per-frame drag."),
		ECVF_Default);
	const bool bDragAllowedByCvar = CVarFrameDrag.GetValueOnGameThread() > 0.5f;
	const bool bCapture = CosmPerf::IsCapturing();
	const double DragStartSec = bCapture ? FPlatformTime::Seconds() : 0.0;
	LastFrameDragM = 0.0;
	if (bFrameBodyValid && bFrameDragEnabled && bDragAllowedByCvar)
	{
		const FVector DragDelta = FrameBodyUniM - LastFrameBodyUniM;
		LastFrameDragM = DragDelta.Size();
		UniverseOriginM += DragDelta;
	}
	LastFrameBodyUniM = FrameBodyUniM;
	bFrameBodyValid = true;

	if (bCapture)
	{
		FOriginPerfMetrics& Metrics = GetOriginPerfMetrics();
		CosmPerf::RecordDuration(
			Metrics.FrameDragMs, (FPlatformTime::Seconds() - DragStartSec) * 1000.0);
		CosmPerf::SetGauge(Metrics.LastFrameDragM, LastFrameDragM);
		CosmPerf::SetGauge(Metrics.RebaseCount, static_cast<double>(RebaseCount));
	}

	AActor* Focus = FocusActor.Get();
	UWorld* World = GetWorld();
	if (bOriginLog && Focus && World)
	{
		const double Now = World->GetTimeSeconds();
		if (Now - OriginLogTime >= 1.0)
		{
			OriginLogTime = Now;
			const FVector FocusWorldCm = Focus->GetActorLocation();
			UE_LOG(LogTemp, Display,
				TEXT("CosmOrigin: worldOrigin=(%d,%d,%d) uniOriginM=(%.2f,%.2f,%.2f) focusWorldCm=(%.1f,%.1f,%.1f) focusUniM=(%.2f,%.2f,%.2f) frameDragM=%.3f rebases=%d"),
				World->OriginLocation.X, World->OriginLocation.Y,
				World->OriginLocation.Z,
				UniverseOriginM.X, UniverseOriginM.Y, UniverseOriginM.Z,
				FocusWorldCm.X, FocusWorldCm.Y, FocusWorldCm.Z,
				ToUniverseM(FocusWorldCm).X, ToUniverseM(FocusWorldCm).Y,
				ToUniverseM(FocusWorldCm).Z, LastFrameDragM, RebaseCount);
		}
	}

	// --- 2. origin rebasing when the focus moves far in world space ---
	if (!bRebaseEnabled)
	{
		return;
	}

	// Near the ground the world origin is still moved, just with a tighter
	// threshold. Leaving it fixed there was meant to avoid a jolt at contact, but it
	// let world coordinates grow into the kilometres, where float32 vertex and actor
	// positions no longer agree between neighbouring terrain chunks - the cracks and
	// the shimmer seen at low altitude, absent from orbit where the origin is rebased
	// routinely. A shift of a few kilometres moves every actor together, so it is
	// seamless, and it keeps coordinates small enough to draw the ground cleanly.
	// cosm.Origin.NearGroundThresholdM 0 restores the old behaviour.
	static TAutoConsoleVariable<float> CVarNearGroundThresholdM(
		TEXT("cosm.Origin.NearGroundThresholdM"), 3000.0f,
		TEXT("Rebase threshold in metres while below 10 km clearance; 0 keeps the origin fixed near the ground."),
		ECVF_Default);
	const double NearGroundThresholdM = CVarNearGroundThresholdM.GetValueOnGameThread();
	const double FocusMagnitudeCm = Focus ? Focus->GetActorLocation().Size() : 0.0;
	constexpr double RunawayRebaseCm = 2.0e7; // 200 km
	if (SurfaceClearanceM < 10000.0 && NearGroundThresholdM <= 0.0
		&& FocusMagnitudeCm < RunawayRebaseCm)
	{
		return;
	}
	if (!Focus || !World)
	{
		return;
	}

	const FVector FocusWorldCm = Focus->GetActorLocation();
	const double ThresholdM = (SurfaceClearanceM < 10000.0 && NearGroundThresholdM > 0.0)
		? NearGroundThresholdM : RebaseThresholdMeters;
	if (FMath::Abs(FocusWorldCm.X) < ThresholdM * 100.0 &&
		FMath::Abs(FocusWorldCm.Y) < ThresholdM * 100.0 &&
		FMath::Abs(FocusWorldCm.Z) < ThresholdM * 100.0)
	{
		return;
	}

	// UE uses int32 centimetres for its origin. Keep each shift representable
	// even when the accumulated engine origin wraps during long-distance travel.
	const auto ShiftAxis = [](int32 Current, double DistanceCm)
	{
		constexpr double MaxShiftCm = 1000000000.0;
		const int32 Offset = FMath::RoundToInt32(FMath::Clamp(DistanceCm, -MaxShiftCm, MaxShiftCm));
		return static_cast<int32>(static_cast<uint32>(Current) + static_cast<uint32>(Offset));
	};
	const FIntVector Current = World->OriginLocation;
	ApplyRebase(FIntVector(
		ShiftAxis(Current.X, FocusWorldCm.X),
		ShiftAxis(Current.Y, FocusWorldCm.Y),
		ShiftAxis(Current.Z, FocusWorldCm.Z)));
}

void UCosmOriginSubsystem::ApplyRebase(const FIntVector& NewOriginWorldCm)
{
	COSM_ARCH_SCOPE_CAT(TEXT("ApplyRebase"), TEXT("Origin"));
	FCosmPerfDurationScope PerfScope(GetOriginPerfMetrics().RebaseMs);
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// The universe point mapping to world zero moves by the rebase delta.
	const FIntVector OldWorldOrigin = World->OriginLocation;
	if (OldWorldOrigin == NewOriginWorldCm)
	{
		return;
	}
	const FVector OldUniOriginM = UniverseOriginM;

	// The universe mapping must only move when the world shift actually
	// happened. SetNewWorldOrigin can refuse while a visibility request is
	// pending; updating UniverseOriginM in that case desynchronises every
	// actor from its universe position and shows up as a one-frame jump.
	if (!World->SetNewWorldOrigin(NewOriginWorldCm))
	{
		if (CosmPerf::IsCapturing())
		{
			CosmPerf::AddCounter(GetOriginPerfMetrics().RebaseRejected);
		}
		UE_LOG(LogTemp, Warning,
			TEXT("CosmOrigin: rebase rejected oldWorld=(%d,%d,%d) requested=(%d,%d,%d)"),
			OldWorldOrigin.X, OldWorldOrigin.Y, OldWorldOrigin.Z,
			NewOriginWorldCm.X, NewOriginWorldCm.Y, NewOriginWorldCm.Z);
		return;
	}

	// UE 5.8 shifts light proxies in place during SetNewWorldOrigin, without
	// adding the lights to the GPU Scene change set. Publish their translated
	// transforms before another scene update or capture uses the old positions.
	if (World->Scene)
	{
		for (TObjectIterator<ULightComponent> Light; Light; ++Light)
		{
			if (Light->IsRenderStateCreated() && Light->GetWorld() == World)
			{
				World->Scene->UpdateLightTransform(*Light);
			}
		}
	}
	LastRebaseDeltaM = -World->OriginOffsetThisFrame / 100.0;
	UniverseOriginM += LastRebaseDeltaM;
	++RebaseCount;
	if (CosmPerf::IsCapturing())
	{
		FOriginPerfMetrics& Metrics = GetOriginPerfMetrics();
		CosmPerf::SetGauge(Metrics.RebaseCount, static_cast<double>(RebaseCount));
		CosmPerf::AddEvent(Metrics.RebaseEvent);
	}

	const FVector FocusWorldAfter = FocusActor.IsValid()
		? FocusActor->GetActorLocation() : FVector::ZeroVector;
	UE_LOG(LogTemp, Display,
		TEXT("CosmOrigin: rebase #%d oldWorld=(%d,%d,%d) newWorld=(%d,%d,%d) deltaM=(%.2f,%.2f,%.2f) uniOriginM=(%.2f,%.2f,%.2f)->(%.2f,%.2f,%.2f) focusAfterCm=(%.1f,%.1f,%.1f)"),
		RebaseCount,
		OldWorldOrigin.X, OldWorldOrigin.Y, OldWorldOrigin.Z,
		NewOriginWorldCm.X, NewOriginWorldCm.Y, NewOriginWorldCm.Z,
		LastRebaseDeltaM.X, LastRebaseDeltaM.Y, LastRebaseDeltaM.Z,
		OldUniOriginM.X, OldUniOriginM.Y, OldUniOriginM.Z,
		UniverseOriginM.X, UniverseOriginM.Y, UniverseOriginM.Z,
		FocusWorldAfter.X, FocusWorldAfter.Y, FocusWorldAfter.Z);
}

TStatId UCosmOriginSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmOriginSubsystem, STATGROUP_Tickables);
}
