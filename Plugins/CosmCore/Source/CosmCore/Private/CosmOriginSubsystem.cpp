#include "CosmOriginSubsystem.h"

#include "CosmArchTrace.h"
#include "Performance/CosmPerf.h"

#include "Components/LightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/CommandLine.h"
#include "SceneInterface.h"
#include "Stats/Stats.h"
#include "UObject/UObjectIterator.h"

namespace
{
	/** Largest engine-origin shift one SetNewWorldOrigin call can carry per axis
	 *  (int32 centimetres, kept one below the minimum so the engine's int32
	 *  subtraction of old and new origin cannot overflow). */
	constexpr double MaxRebaseShiftCm = 2147483647.0;

	/** Build the engine origin target for a requested per-axis shift and the
	 *  shift that is actually representable. */
	bool ComputeRebaseShift(const FIntVector& Current, const FVector& RequestedCm,
		FIntVector& OutNewOrigin, FVector& OutAppliedM)
	{
		const auto ShiftAxis = [](int32 Cur, double DistanceCm, int32& OutOffset)
		{
			const double Clamped = FMath::Clamp(DistanceCm, -MaxRebaseShiftCm, MaxRebaseShiftCm);
			OutOffset = static_cast<int32>(static_cast<int64>(FMath::RoundToDouble(Clamped)));
			return static_cast<int32>(static_cast<uint32>(Cur) + static_cast<uint32>(OutOffset));
		};
		int32 OffsetX = 0, OffsetY = 0, OffsetZ = 0;
		const int32 NewX = ShiftAxis(Current.X, RequestedCm.X, OffsetX);
		const int32 NewY = ShiftAxis(Current.Y, RequestedCm.Y, OffsetY);
		const int32 NewZ = ShiftAxis(Current.Z, RequestedCm.Z, OffsetZ);
		OutNewOrigin = FIntVector(NewX, NewY, NewZ);
		OutAppliedM = FVector(OffsetX / 100.0, OffsetY / 100.0, OffsetZ / 100.0);
		return OffsetX != 0 || OffsetY != 0 || OffsetZ != 0;
	}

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
	bFrameRotationEnabled = true;
	FrameBodyUniM = FVector::ZeroVector;
	FrameBodyQuat = FQuat::Identity;
	FrameDragQuat = FQuat::Identity;
	FrameRotOffsetBodyM = FVector::ZeroVector;
	FrameInertialOffsetM = FVector::ZeroVector;
	FrameRotationCapM = 0.0;
	bFrameDragActive = false;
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

bool UCosmOriginSubsystem::ResolveFocusUniverseAt(double EpochSec, FVector& OutUniM) const
{
	const AActor* Focus = FocusActor.Get();
	if (!Focus)
	{
		return false;
	}
	if (EpochSec >= 0.0 && FocusUniverseProvider && FocusUniverseProvider(Focus, EpochSec, OutUniM))
	{
		return true;
	}
	OutUniM = ToUniverseM(Focus->GetActorLocation());
	return true;
}

void UCosmOriginSubsystem::SetFrameBodyUniM(const FVector& BodyUniM)
{
	FrameBodyUniM = BodyUniM;
}

FVector UCosmOriginSubsystem::GetFrameCoRotOffsetUniverseM() const
{
	if (!bFrameBodyValid || !bFrameRotationEnabled || !bFrameDragActive
		|| !(FrameRotationCapM > 0.0))
	{
		return FVector::ZeroVector;
	}
	return FrameDragQuat.RotateVector(FrameRotOffsetBodyM);
}

void UCosmOriginSubsystem::SetFrameRotationEnabled(bool bEnabled)
{
	if (bFrameRotationEnabled == bEnabled)
	{
		return;
	}
	bFrameRotationEnabled = bEnabled;
	if (bEnabled)
	{
		// Resume from the body's true current rotation without moving the origin:
		// the held rotation may be hours behind after a frozen-rotation session.
		FrameDragQuat = FrameBodyQuat;
		if (bFrameBodyValid)
		{
			CaptureFrameOffsets();
		}
	}
}

void UCosmOriginSubsystem::SetFrameBody(
	const FCosmBodyHandle& Handle, const FVector& BodyUniM,
	const FQuat& BodyQuat, double RotationLeverCapM)
{
	const FQuat NewQuat = BodyQuat.GetNormalized();
	bool bRecapture = false;
	if (!bFrameBodyValid || !(FrameBodyHandle == Handle))
	{
		// First anchor or the focus crossed an SOI: keep the origin fixed and
		// re-express its offset relative to the new anchor.
		bRecapture = true;
	}
	else if (bFrameRotationEnabled
		&& FMath::RadiansToDegrees(FrameDragQuat.AngularDistance(NewQuat)) > 5.0)
	{
		// Non-continuous rotation input (planet rotation toggled, re-enabled after
		// a frozen session, ...): never feed the jump into a frame drag delta.
		bRecapture = true;
	}

	FrameBodyHandle = Handle;
	FrameBodyUniM = BodyUniM;
	FrameBodyQuat = NewQuat;
	FrameRotationCapM = FMath::Max(RotationLeverCapM, 0.0);
	if (bRecapture)
	{
		if (bFrameRotationEnabled)
		{
			FrameDragQuat = NewQuat;
		}
		bFrameBodyValid = true;
		CaptureFrameOffsets();
	}
	else if (bFrameRotationEnabled)
	{
		// Continuous spin: the stored body-fixed offset follows the new rotation.
		FrameDragQuat = NewQuat;
	}
}

void UCosmOriginSubsystem::CaptureFrameOffsets()
{
	if (!bFrameBodyValid)
	{
		return;
	}
	if (bFrameRotationEnabled)
	{
		FrameDragQuat = FrameBodyQuat;
	}
	const FQuat R = FrameDragQuat.GetNormalized();
	const FVector Delta = UniverseOriginM - FrameBodyUniM;
	FVector BodyFixed = R.UnrotateVector(Delta);
	const double LenSq = BodyFixed.SizeSquared();
	if (!(FrameRotationCapM > 0.0) || LenSq <= 0.0)
	{
		BodyFixed = FVector::ZeroVector;
	}
	else
	{
		const double Len = FMath::Sqrt(LenSq);
		if (Len > FrameRotationCapM)
		{
			BodyFixed *= FrameRotationCapM / Len;
		}
	}
	FrameRotOffsetBodyM = BodyFixed;
	FrameInertialOffsetM = Delta - R.RotateVector(BodyFixed);
}

void UCosmOriginSubsystem::InitializeOriginAt(const FVector& UniAnchorM)
{
	COSM_ARCH_SCOPE_CAT(TEXT("InitializeOriginAt"), TEXT("Origin"));
	UniverseOriginM = UniAnchorM;
	if (bFrameBodyValid)
	{
		// Keep frame-drag offsets consistent when re-anchored mid-flight.
		CaptureFrameOffsets();
	}
}

bool UCosmOriginSubsystem::RebaseWorldToUniverseOrigin(const FVector& NewUniverseOriginM)
{
	UWorld* World = GetWorld();
	if (!World || NewUniverseOriginM.ContainsNaN() || !FMath::IsFinite(NewUniverseOriginM.X)
		|| !FMath::IsFinite(NewUniverseOriginM.Y) || !FMath::IsFinite(NewUniverseOriginM.Z))
	{
		return false;
	}
	const FVector DeltaM = NewUniverseOriginM - UniverseOriginM;
	if (DeltaM.SizeSquared() < 1.0e-12)
	{
		return true;
	}
	// Express the origin shift through the engine so every registered world
	// actor and component (not just the ones that happen to tick this frame)
	// is moved by the same delta. Wrap each axis through the same int32
	// centimetre origin arithmetic the automatic rebase path uses.
	const FVector DeltaCmD = DeltaM * 100.0;
	if (!FMath::IsFinite(DeltaCmD.X) || !FMath::IsFinite(DeltaCmD.Y) || !FMath::IsFinite(DeltaCmD.Z))
	{
		return false;
	}
	FIntVector Requested;
	FVector AppliedM;
	if (!ComputeRebaseShift(World->OriginLocation, DeltaCmD, Requested, AppliedM))
	{
		return true;
	}
	const int32 RebaseBefore = RebaseCount;
	ApplyRebase(Requested);
	if (RebaseCount == RebaseBefore)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmOrigin: could not rebase world to new universe origin (%.2f,%.2f,%.2f) requestedWorld=(%d,%d,%d)"),
			NewUniverseOriginM.X, NewUniverseOriginM.Y, NewUniverseOriginM.Z,
			Requested.X, Requested.Y, Requested.Z);
		return false;
	}
	const FVector ErrorCm = (UniverseOriginM - NewUniverseOriginM) * 100.0;
	if (ErrorCm.SizeSquared() > FMath::Square(10.0))
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmOrigin: rebase residual %.2f cm after requesting new universe origin (%.2f,%.2f,%.2f)"),
			ErrorCm.Size(), NewUniverseOriginM.X, NewUniverseOriginM.Y, NewUniverseOriginM.Z);
		return false;
	}
	return true;
}

void UCosmOriginSubsystem::Tick(float DeltaTime)
{
	if (!bOrbitDriven)
	{
		TickAfterOrbit(DeltaTime, -1.0);
	}
}

void UCosmOriginSubsystem::TickAfterOrbit(double DeltaTime, double EpochSec)
{
	Super::Tick(static_cast<float>(DeltaTime));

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
	if (!bFrameBodyValid)
	{
		// Legacy position-only callers (SetFrameBodyUniM): anchor the offsets at
		// the current origin so the first frame does not move the world.
		bFrameBodyValid = true;
		FrameDragQuat = FrameBodyQuat;
		CaptureFrameOffsets();
	}
	bFrameDragActive = bFrameDragEnabled && bDragAllowedByCvar;
	if (bFrameDragActive)
	{
		// Closed-form origin from the anchor body state: translation plus the
		// co-rotating part of the offset. No incremental accumulation, so the
		// mapping cannot drift by rounding and a resting point on a spinning
		// body keeps constant world coordinates (no periodic near-ground rebase).
		const FQuat DragRotation = (bFrameRotationEnabled ? FrameBodyQuat : FrameDragQuat).GetNormalized();
		const FVector NewOriginM = FrameBodyUniM
			+ DragRotation.RotateVector(FrameRotOffsetBodyM) + FrameInertialOffsetM;
		LastFrameDragM = FVector::Dist(NewOriginM, UniverseOriginM);
		UniverseOriginM = NewOriginM;
	}
	else
	{
		// Origin stays put; re-express its offset so re-enabling drag resumes smoothly.
		CaptureFrameOffsets();
	}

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

	// Rebasing near the ground used to use a tighter 3 km threshold, on the
	// premise that float32 terrain chunk positions disagreed at kilometre-scale
	// world coordinates. That premise no longer holds in UE 5.8 LWC (chunk
	// vertices are chunk-centre-relative float, centres/actors are double), and
	// the original cracks were traced to mixed relative rotations. On a spinning
	// planet a resting focus drifts in world space at the surface spin speed
	// (~145 m/s on Foundry-1), so a 3 km threshold forced a full origin rebase
	// every ~20 s. The default is now the same 50 km threshold used in space:
	// the origin still follows the focus, but a parked craft is not rebased
	// periodically. cosm.Origin.NearGroundThresholdM 0 disables the near-ground
	// threshold entirely (only the 200 km runaway bound remains).
	static TAutoConsoleVariable<float> CVarNearGroundThresholdM(
		TEXT("cosm.Origin.NearGroundThresholdM"), 50000.0f,
		TEXT("Rebase threshold in metres while below 10 km clearance; 0 keeps the origin fixed near the ground up to the runaway bound."),
		ECVF_Default);
	const double NearGroundThresholdM = CVarNearGroundThresholdM.GetValueOnGameThread();
	// Prefer the authoritative focus position at this epoch (game module
	// provider): at high warp the actor transform still holds the previous
	// frame's position, which made rebasing recenter a stale point and left the
	// current frame's displacement as a large world coordinate.
	FVector FocusUniM;
	if (!World || !ResolveFocusUniverseAt(EpochSec, FocusUniM))
	{
		return;
	}
	const FVector FocusWorldCm = ToWorldCm(FocusUniM);
	const double FocusMagnitudeCm = FocusWorldCm.Size();
	constexpr double RunawayRebaseCm = 2.0e7; // 200 km
	if (SurfaceClearanceM < 10000.0 && NearGroundThresholdM <= 0.0
		&& FocusMagnitudeCm < RunawayRebaseCm)
	{
		return;
	}
	const double ThresholdM = (SurfaceClearanceM < 10000.0 && NearGroundThresholdM > 0.0)
		? NearGroundThresholdM : RebaseThresholdMeters;
	const double ThresholdCm = ThresholdM * 100.0;
	const auto WithinThreshold = [ThresholdCm](const FVector& P)
	{
		return FMath::Abs(P.X) < ThresholdCm
			&& FMath::Abs(P.Y) < ThresholdCm
			&& FMath::Abs(P.Z) < ThresholdCm;
	};
	if (WithinThreshold(FocusWorldCm))
	{
		return;
	}

	// One call can shift the engine origin by the full int32-centimetre range on
	// each axis. A high-warp frame can move the focus further than that in one
	// step, so keep applying representable shifts until the focus is back inside
	// the threshold (bounded so a pathological frame cannot stall the tick).
	// Previously each call was clamped to 10,000 km, which made warp-sized frames
	// fall further behind every frame instead of catching up.
	FVector RemainingCm = FocusWorldCm;
	constexpr int32 MaxRebasePassesPerFrame = 8;
	for (int32 Pass = 0; Pass < MaxRebasePassesPerFrame && !WithinThreshold(RemainingCm); ++Pass)
	{
		FIntVector NewOrigin;
		FVector RequestedShiftM;
		if (!ComputeRebaseShift(World->OriginLocation, RemainingCm, NewOrigin, RequestedShiftM))
		{
			break;
		}
		if (!ApplyRebase(NewOrigin))
		{
			break;
		}
		// ApplyRebase records the representable shift that was actually applied.
		RemainingCm -= LastRebaseDeltaM * 100.0;
	}
}

bool UCosmOriginSubsystem::ApplyRebase(const FIntVector& NewOriginWorldCm)
{
	COSM_ARCH_SCOPE_CAT(TEXT("ApplyRebase"), TEXT("Origin"));
	FCosmPerfDurationScope PerfScope(GetOriginPerfMetrics().RebaseMs);
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	// The universe point mapping to world zero moves by the rebase delta.
	const FIntVector OldWorldOrigin = World->OriginLocation;
	if (OldWorldOrigin == NewOriginWorldCm)
	{
		return false;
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
		return false;
	}

	// UE 5.8 shifts light proxies in place during SetNewWorldOrigin, without
	// adding the lights to the GPU Scene change set. Publish their translated
	// transforms before another scene update or capture uses the old positions.
	// Sky light and sky atmosphere proxies are not ULightComponents and are
	// not covered by that engine fix, so refresh them explicitly too: a stale
	// atmosphere centre at the old world origin leaves the camera outside the
	// air shell (black starry sky, no aerial perspective) after a VAB rebase.
	if (World->Scene)
	{
		for (TObjectIterator<ULightComponent> Light; Light; ++Light)
		{
			if (Light->IsRenderStateCreated() && Light->GetWorld() == World)
			{
				World->Scene->UpdateLightTransform(*Light);
			}
		}
		for (TObjectIterator<USkyLightComponent> SkyLight; SkyLight; ++SkyLight)
		{
			if (SkyLight->IsRenderStateCreated() && SkyLight->GetWorld() == World)
			{
				SkyLight->MarkRenderStateDirty();
			}
		}
		for (TObjectIterator<USkyAtmosphereComponent> Atmosphere; Atmosphere; ++Atmosphere)
		{
			if (Atmosphere->IsRenderStateCreated() && Atmosphere->GetWorld() == World)
			{
				Atmosphere->MarkRenderStateDirty();
			}
		}
	}
	LastRebaseDeltaM = -World->OriginOffsetThisFrame / 100.0;
	UniverseOriginM += LastRebaseDeltaM;
	// Re-express the frame-drag offsets around the shifted origin so the next
	// drag continues from the new mapping instead of the pre-rebase one.
	CaptureFrameOffsets();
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
	return true;
}

TStatId UCosmOriginSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmOriginSubsystem, STATGROUP_Tickables);
}
