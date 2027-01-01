#pragma once

#include "CosmSignal.h"
#include "CosmSignalTypes.h"

namespace CosmMapSignalDisplay
{
	inline constexpr double ModerateMarginDb = 10.0;
	inline constexpr double StrongMarginDb = 20.0;

	inline FColor ColorForMargin(double MarginDb)
	{
		const FLinearColor Weak(FColor(255, 65, 58));
		const FLinearColor Moderate(FColor(255, 215, 57));
		const FLinearColor Strong(FColor(52, 230, 112));
		const double Margin = FMath::Clamp(MarginDb, 0.0, StrongMarginDb);
		if (Margin <= ModerateMarginDb)
		{
			return FMath::Lerp(Weak, Moderate, Margin / ModerateMarginDb).ToFColorSRGB();
		}
		return FMath::Lerp(Moderate, Strong,
			(Margin - ModerateMarginDb) / (StrongMarginDb - ModerateMarginDb)).ToFColorSRGB();
	}

	/** One line per in-use pair, using the weaker margin when paths use both directions. */
	inline TMap<TPair<FName, FName>, double> CollectActiveLinks(TConstArrayView<FCosmSignalStatus> Statuses)
	{
		TMap<TPair<FName, FName>, double> Margins;
		for (const FCosmSignalStatus& Status : Statuses)
		{
			if (!Status.bConnected)
			{
				continue;
			}
			const FCosmSignalRoute& Route = Status.Route;
			for (int32 Hop = 0; Hop < Route.Links.Num() && Hop + 1 < Route.Path.Num(); ++Hop)
			{
				const FCosmSignalLink& Link = Route.Links[Hop];
				if (!Link.bValid || !FMath::IsFinite(Link.MarginDb))
				{
					continue;
				}
				const FName A = Route.Path[Hop];
				const FName B = Route.Path[Hop + 1];
				const TPair<FName, FName> Pair = A.LexicalLess(B)
					? TPair<FName, FName>(A, B) : TPair<FName, FName>(B, A);
				double& Margin = Margins.FindOrAdd(Pair, Link.MarginDb);
				Margin = FMath::Min(Margin, Link.MarginDb);
			}
		}
		return Margins;
	}

	/** Map HUD summary of one connected route: relay path, bottleneck hop and margin. */
	struct FCosmSignalRouteSummary
	{
		bool bValid = false;
		FName Source;
		FName Destination;
		FString PathText;
		FName BottleneckFrom;
		FName BottleneckTo;
		double BottleneckRateBps = 0.0;
		double MinMarginDb = 0.0;
		int32 Hops = 0;
	};

	inline FCosmSignalRouteSummary SummarizeRoute(const FCosmSignalStatus& Status)
	{
		FCosmSignalRouteSummary Summary;
		const FCosmSignalRoute& Route = Status.Route;
		if (!Status.bConnected || !Route.bConnected || Route.Path.Num() < 2)
		{
			return Summary;
		}
		Summary.bValid = true;
		Summary.Source = Route.Path[0];
		Summary.Destination = Route.Path.Last();
		TArray<FString> Names;
		Names.Reserve(Route.Path.Num());
		for (const FName& Hop : Route.Path)
		{
			Names.Add(Hop.ToString());
		}
		Summary.PathText = FString::Join(Names, TEXT(" > "));
		Summary.MinMarginDb = Route.MinMarginDb;
		Summary.Hops = Route.Path.Num() - 1;
		int32 LinkIndex = INDEX_NONE;
		if (CosmSignal::FindBottleneckLink(Route, LinkIndex)
			&& Route.Path.IsValidIndex(LinkIndex)
			&& Route.Path.IsValidIndex(LinkIndex + 1))
		{
			Summary.BottleneckFrom = Route.Path[LinkIndex];
			Summary.BottleneckTo = Route.Path[LinkIndex + 1];
			Summary.BottleneckRateBps = Route.Links[LinkIndex].DataRateBps;
		}
		else
		{
			Summary.BottleneckRateBps = Route.DataRateBps;
		}
		return Summary;
	}

	inline FString FormatRouteSummary(const FCosmSignalRouteSummary& Summary)
	{
		if (!Summary.bValid)
		{
			return TEXT("NO SIGNAL");
		}
		const FString Bottleneck = Summary.BottleneckFrom.IsNone()
			? FString(TEXT("-"))
			: FString::Printf(TEXT("%s > %s"),
				*Summary.BottleneckFrom.ToString(), *Summary.BottleneckTo.ToString());
		return FString::Printf(
			TEXT("%s  |  %d hop(s)  |  bottleneck %s %.1f kbps  |  min margin %.1f dB"),
			*Summary.PathText, Summary.Hops, *Bottleneck,
			Summary.BottleneckRateBps / 1000.0, Summary.MinMarginDb);
	}

	/** One HUD line for a concurrent flow and its scheduler allocation. */
	inline FString FormatFlowAllocation(
		const FCosmSignalFlow& Flow, const FCosmSignalAllocation& Allocation)
	{
		const bool bQueued = Allocation.GrantedBps <= 0.0;
		const FString State = bQueued ? FString(TEXT("QUEUED"))
			: (Allocation.bDemandLimited ? FString(TEXT("DEMAND")) : FString(TEXT("GRANTED")));
		return FString::Printf(TEXT("flow %s  P%d w%.1f  %s %.1f kbps"),
			*Flow.Id.ToString(), Flow.Priority, Flow.Weight,
			*State, Allocation.GrantedBps / 1000.0);
	}
}
