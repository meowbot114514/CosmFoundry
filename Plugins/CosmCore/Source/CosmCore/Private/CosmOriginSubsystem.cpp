#include "CosmOriginSubsystem.h"

#include "CosmArchTrace.h"

#include "GameFramework/Actor.h"
#include "Misc/CommandLine.h"
#include "Stats/Stats.h"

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
	LastFrameDragM = 0.0;
	if (bFrameBodyValid && bFrameDragEnabled)
	{
		const FVector DragDelta = FrameBodyUniM - LastFrameBodyUniM;
		LastFrameDragM = DragDelta.Size();
		UniverseOriginM += DragDelta;
	}
	LastFrameBodyUniM = FrameBodyUniM;
	bFrameBodyValid = true;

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

	// Never move the world origin while the camera is close to the ground.
	// A rebase here shifts every actor and the render scene in one frame; at
	// contact the player is staring at nearby geometry and any actor/mapping
	// mismatch is a visible jolt. LWC keeps 50 km coordinates precise enough.
	if (SurfaceClearanceM < 10000.0)
	{
		return;
	}

	if (!Focus || !World)
	{
		return;
	}

	const FVector FocusWorldCm = Focus->GetActorLocation();
	if (FMath::Abs(FocusWorldCm.X) < RebaseThresholdMeters * 100.0 &&
		FMath::Abs(FocusWorldCm.Y) < RebaseThresholdMeters * 100.0 &&
		FMath::Abs(FocusWorldCm.Z) < RebaseThresholdMeters * 100.0)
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
		UE_LOG(LogTemp, Warning,
			TEXT("CosmOrigin: rebase rejected oldWorld=(%d,%d,%d) requested=(%d,%d,%d)"),
			OldWorldOrigin.X, OldWorldOrigin.Y, OldWorldOrigin.Z,
			NewOriginWorldCm.X, NewOriginWorldCm.Y, NewOriginWorldCm.Z);
		return;
	}

	LastRebaseDeltaM = -World->OriginOffsetThisFrame / 100.0;
	UniverseOriginM += LastRebaseDeltaM;
	++RebaseCount;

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
