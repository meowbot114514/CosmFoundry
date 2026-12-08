#include "CosmSignalLinkActor.h"

#include "Components/LineBatchComponent.h"
#include "CosmOriginSubsystem.h"
#include "CosmSignal.h"
#include "CosmSignalSubsystem.h"
#include "Engine/World.h"
#include "SceneTypes.h"

namespace
{
	constexpr uint32 SignalLineBatchId = 0x5151u;

	FString MakeLinkKey(const FName& A, const FName& B)
	{
		return A.ToString() + TEXT("|") + B.ToString();
	}
}

ACosmSignalLinkActor::ACosmSignalLinkActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.0f;
	Lines = CreateDefaultSubobject<ULineBatchComponent>(TEXT("SignalLines"));
	SetRootComponent(Lines);
	Lines->SetMobility(EComponentMobility::Movable);
	Lines->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Lines->SetGenerateOverlapEvents(false);
	Lines->SetCastShadow(false);
}

void ACosmSignalLinkActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bLinesVisible)
	{
		return;
	}
	RefreshTimer += DeltaSeconds;
	// Rebuild every frame: at 1000x warp a 0.25 s cache is minutes of motion,
	// which left radar/vessel endpoints visibly behind the planet.
	RefreshLines();
}

void ACosmSignalLinkActor::SetLinesVisible(bool bVisible)
{
	bLinesVisible = bVisible;
	if (Lines)
	{
		Lines->SetVisibility(bVisible);
		if (!bVisible)
		{
			Lines->ClearBatch(SignalLineBatchId);
		}
		else
		{
			RefreshTimer = 0.0f;
		}
	}
}

void ACosmSignalLinkActor::ToggleLines()
{
	SetLinesVisible(!bLinesVisible);
}

void ACosmSignalLinkActor::DrawDashedLine(
	const FVector& Start, const FVector& End,
	const FLinearColor& Color, float Thickness)
{
	if (!Lines)
	{
		return;
	}
	const double Length = FVector::Dist(Start, End);
	if (Length < 1.0)
	{
		return;
	}
	const int32 SegmentCount = FMath::Clamp(
		FMath::FloorToInt(Length / 20000.0), 8, 48);
	const FVector Direction = (End - Start) / Length;
	const double SegmentLength = Length / SegmentCount;
	for (int32 Index = 0; Index < SegmentCount; Index += 2)
	{
		const FVector A = Start + Direction * (Index * SegmentLength);
		const FVector B = Start + Direction * ((Index + 1) * SegmentLength);
		Lines->DrawLine(
			A, B, Color, SDPG_World, Thickness, 0.0f, SignalLineBatchId);
	}
}

void ACosmSignalLinkActor::RefreshLines()
{
	if (!Lines)
	{
		return;
	}
	Lines->ClearBatch(SignalLineBatchId);
	UWorld* World = GetWorld();
	UCosmSignalSubsystem* Signal = World
		? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Signal || !Origin)
	{
		return;
	}
	const TArray<FCosmSignalTerminal>& Terminals = Signal->GetTerminals();
	const TArray<FCosmSignalBody>& Bodies = Signal->GetBodies();
	if (Terminals.Num() < 2)
	{
		return;
	}

	TSet<FString> RouteEdges;
	int32 DrawnLines = 0;
	for (const FCosmSignalStatus& Status : Signal->GetStatuses())
	{
		if (!Status.bConnected)
		{
			continue;
		}
		for (int32 Index = 0; Index + 1 < Status.Route.Path.Num(); ++Index)
		{
			const FName& A = Status.Route.Path[Index];
			const FName& B = Status.Route.Path[Index + 1];
			RouteEdges.Add(MakeLinkKey(A, B));
			RouteEdges.Add(MakeLinkKey(B, A));
		}
	}

	for (int32 A = 0; A < Terminals.Num(); ++A)
	{
		for (int32 B = A + 1; B < Terminals.Num(); ++B)
		{
			const FCosmSignalLink Link =
				CosmSignal::EvaluateLink(Terminals[A], Terminals[B], Bodies);
			const FVector WorldA = Origin->ToWorldCm(Terminals[A].PositionM);
			const FVector WorldB = Origin->ToWorldCm(Terminals[B].PositionM);
			if (Link.bOccluded)
			{
				DrawDashedLine(WorldA, WorldB,
					FLinearColor(0.95f, 0.18f, 0.12f, 0.9f), 2.0f);
				++DrawnLines;
				continue;
			}
			if (!Link.bValid)
			{
				continue;
			}
			const bool bRoute = RouteEdges.Contains(
				MakeLinkKey(Terminals[A].Id, Terminals[B].Id));
			const FLinearColor Color = bRoute
				? FLinearColor(0.10f, 1.0f, 0.45f, 1.0f)
				: FLinearColor(0.12f, 0.52f, 0.90f, 0.65f);
			Lines->DrawLine(
				WorldA, WorldB, Color, SDPG_World,
				bRoute ? 6.0f : 2.0f, 0.0f, SignalLineBatchId);
			++DrawnLines;
		}
	}

	if (DrawnLines != LastLineCount)
	{
		LastLineCount = DrawnLines;
		UE_LOG(LogTemp, Display,
			TEXT("CosmSignalLines: %d terminal(s), %d link(s)"),
			Terminals.Num(), DrawnLines);
	}
}