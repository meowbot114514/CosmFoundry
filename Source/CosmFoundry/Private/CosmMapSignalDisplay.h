#pragma once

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
}
