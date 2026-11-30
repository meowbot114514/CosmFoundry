#include "CosmOriginSubsystem.h"

#include "CosmArchTrace.h"

#include "GameFramework/Actor.h"
#include "Stats/Stats.h"

void UCosmOriginSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UniverseOriginM = FVector::ZeroVector;
	FocusActor = nullptr;
	bFrameBodyValid = false;
	FrameBodyUniM = FVector::ZeroVector;
	LastFrameBodyUniM = FVector::ZeroVector;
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
	Super::Tick(DeltaTime);

	// --- 1. frame drag: compensate the SOI body's on-rails motion ---
	if (bFrameBodyValid && bFrameDragEnabled)
	{
		const FVector DragDelta = FrameBodyUniM - LastFrameBodyUniM;
		UniverseOriginM += DragDelta;
	}
	LastFrameBodyUniM = FrameBodyUniM;
	bFrameBodyValid = true;

	// --- 2. origin rebasing when the focus moves far in world space ---
	if (!bRebaseEnabled)
	{
		return;
	}

	AActor* Focus = FocusActor.Get();
	UWorld* World = GetWorld();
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

	const FIntVector NewOriginCm(
		FMath::RoundToInt32(FocusWorldCm.X),
		FMath::RoundToInt32(FocusWorldCm.Y),
		FMath::RoundToInt32(FocusWorldCm.Z));

	ApplyRebase(NewOriginCm);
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
	const FVector DeltaCm(
		static_cast<double>(NewOriginWorldCm.X),
		static_cast<double>(NewOriginWorldCm.Y),
		static_cast<double>(NewOriginWorldCm.Z));
	UniverseOriginM += DeltaCm / 100.0;

	World->SetNewWorldOrigin(NewOriginWorldCm);
}

TStatId UCosmOriginSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmOriginSubsystem, STATGROUP_Tickables);
}
