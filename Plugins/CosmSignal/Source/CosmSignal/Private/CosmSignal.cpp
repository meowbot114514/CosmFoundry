#include "CosmSignal.h"

#include "Algo/Reverse.h"

namespace
{
	constexpr double MinDistanceM = 1.0;
	constexpr double OcclusionEpsilon = 1.0e-5;

	bool BandCompatible(const FName& A, const FName& B)
	{
		return A == B || A == TEXT("ANY") || B == TEXT("ANY");
	}

	double Log10Safe(double Value)
	{
		return FMath::LogX(10.0, FMath::Max(Value, 1.0e-30));
	}

	double ClampFinite(double Value, double Fallback = 0.0)
	{
		return FMath::IsFinite(Value) ? Value : Fallback;
	}

	struct FRouteCandidate
	{
		int32 Index = INDEX_NONE;
		double Cost = TNumericLimits<double>::Max();
		double BottleneckDb = -TNumericLimits<double>::Max();
		int32 Hops = 0;
	};

	int32 FindBestRouteInternal(
		int32 SourceIndex,
		int32 DestinationIndex,
		bool bAnyGroundDestination,
		const TArray<FCosmSignalTerminal>& Terminals,
		const TArray<FCosmSignalLink>& LinkMatrix,
		int32 MaxHops,
		TArray<int32>& OutPath,
		TArray<FCosmSignalLink>& OutLinks,
		double& OutMinMargin,
		FName& OutBlocker)
	{
		const int32 Count = Terminals.Num();
		if (!Terminals.IsValidIndex(SourceIndex) || Count == 0)
		{
			return INDEX_NONE;
		}
		if (!bAnyGroundDestination && !Terminals.IsValidIndex(DestinationIndex))
		{
			return INDEX_NONE;
		}
		if (!bAnyGroundDestination && SourceIndex == DestinationIndex)
		{
			OutPath.Reset();
			OutPath.Add(SourceIndex);
			OutLinks.Reset();
			OutMinMargin = 0.0;
			return DestinationIndex;
		}
		if (bAnyGroundDestination && Terminals[SourceIndex].bGroundStation)
		{
			OutPath.Reset();
			OutPath.Add(SourceIndex);
			OutLinks.Reset();
			OutMinMargin = 0.0;
			return SourceIndex;
		}

		TArray<double> Cost;
		TArray<double> Bottleneck;
		TArray<int32> Hops;
		TArray<int32> Prev;
		TArray<FCosmSignalLink> PrevLink;
		TArray<bool> Done;
		Cost.Init(TNumericLimits<double>::Max(), Count);
		Bottleneck.Init(-TNumericLimits<double>::Max(), Count);
		Hops.Init(0, Count);
		Prev.Init(INDEX_NONE, Count);
		PrevLink.Init(FCosmSignalLink(), Count);
		Done.Init(false, Count);
		Cost[SourceIndex] = 0.0;
		Bottleneck[SourceIndex] = TNumericLimits<double>::Max();

		int32 Found = INDEX_NONE;
		for (int32 Iteration = 0; Iteration < Count; ++Iteration)
		{
			FRouteCandidate Best;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (Done[Index] || Cost[Index] >= TNumericLimits<double>::Max())
				{
					continue;
				}
				if (Best.Index == INDEX_NONE
					|| Cost[Index] < Best.Cost - 1.0e-9
					|| (FMath::IsNearlyEqual(Cost[Index], Best.Cost, 1.0e-9)
						&& Bottleneck[Index] > Best.BottleneckDb))
				{
					Best.Index = Index;
					Best.Cost = Cost[Index];
					Best.BottleneckDb = Bottleneck[Index];
				}
			}
			if (Best.Index == INDEX_NONE)
			{
				break;
			}
			Done[Best.Index] = true;
			const bool bIsDestination = bAnyGroundDestination
				? Terminals[Best.Index].bGroundStation
				: Best.Index == DestinationIndex;
			if (bIsDestination && Best.Index != SourceIndex)
			{
				Found = Best.Index;
				break;
			}
			if (Hops[Best.Index] >= MaxHops)
			{
				continue;
			}

			for (int32 Next = 0; Next < Count; ++Next)
			{
				if (Next == Best.Index || Done[Next])
				{
					continue;
				}
				const FCosmSignalLink& Link =
					LinkMatrix[Best.Index * Count + Next];
				if (!Link.bValid)
				{
					continue;
				}
				const bool bNextDestination = bAnyGroundDestination
					? Terminals[Next].bGroundStation
					: Next == DestinationIndex;
				if (!bNextDestination && Next != SourceIndex
					&& !Terminals[Next].CanRelay())
				{
					continue;
				}
				const int32 NextHops = Hops[Best.Index] + 1;
				if (NextHops > MaxHops)
				{
					continue;
				}
				const double EdgeCost = 1.0 + 0.05 / (1.0 + FMath::Max(0.0, Link.MarginDb));
				const double NextCost = Cost[Best.Index] + EdgeCost;
				const double NextBottleneck = FMath::Min(
					Bottleneck[Best.Index], Link.MarginDb);
				const bool bBetter = NextCost < Cost[Next] - 1.0e-9
					|| (FMath::IsNearlyEqual(NextCost, Cost[Next], 1.0e-9)
						&& NextBottleneck > Bottleneck[Next] + 1.0e-9);
				if (bBetter)
				{
					Cost[Next] = NextCost;
					Bottleneck[Next] = NextBottleneck;
					Hops[Next] = NextHops;
					Prev[Next] = Best.Index;
					PrevLink[Next] = Link;
				}
			}
		}

		if (Found == INDEX_NONE)
		{
			// Best-effort diagnostic: report the body blocking a direct attempt.
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (Index == SourceIndex)
				{
					continue;
				}
				const bool bDestination = bAnyGroundDestination
					? Terminals[Index].bGroundStation
					: Index == DestinationIndex;
				if (!bDestination)
				{
					continue;
				}
				const FCosmSignalLink& Link =
					LinkMatrix[SourceIndex * Count + Index];
				if (Link.bOccluded && !Link.Blocker.IsNone())
				{
					OutBlocker = Link.Blocker;
					break;
				}
			}
			return INDEX_NONE;
		}

		TArray<int32> ReversePath;
		for (int32 At = Found; At != INDEX_NONE; At = Prev[At])
		{
			ReversePath.Add(At);
			if (ReversePath.Num() > Count + 1)
			{
				return INDEX_NONE;
			}
		}
		Algo::Reverse(ReversePath);
		OutPath = MoveTemp(ReversePath);
		OutLinks.Reset();
		for (int32 Index = 1; Index < OutPath.Num(); ++Index)
		{
			OutLinks.Add(PrevLink[OutPath[Index]]);
		}
		OutMinMargin = OutLinks.IsEmpty()
			? 0.0
			: TNumericLimits<double>::Max();
		for (const FCosmSignalLink& Link : OutLinks)
		{
			OutMinMargin = FMath::Min(OutMinMargin, Link.MarginDb);
		}
		return Found;
	}
}

namespace CosmSignal
{
	double FreeSpacePathLossDb(double DistanceM, double FrequencyHz)
	{
		if (DistanceM <= MinDistanceM || FrequencyHz <= 0.0)
		{
			return 0.0;
		}
		const double Ratio =
			4.0 * UE_DOUBLE_PI * DistanceM * FrequencyHz / SpeedOfLightMps;
		return ClampFinite(20.0 * Log10Safe(Ratio), 0.0);
	}

	double NoisePowerDbW(
		double BandwidthHz, double NoiseFigureDb, double TemperatureK)
	{
		if (BandwidthHz <= 0.0)
		{
			return -TNumericLimits<double>::Max();
		}
		const double ThermalW =
			BoltzmannJPerK * FMath::Max(TemperatureK, 1.0) * BandwidthHz;
		return ClampFinite(10.0 * Log10Safe(ThermalW) + NoiseFigureDb, -400.0);
	}

	double DeepSpacePlasmaLossDb(double DistanceM)
	{
		return ClampFinite(
			0.02 * FMath::Max(DistanceM, 0.0) / AstronomicalUnitM, 0.0);
	}

	bool SegmentSphereInterval(
		const FVector& A, const FVector& B, const FVector& Center,
		double RadiusM, double& OutEnterT, double& OutExitT)
	{
		OutEnterT = 0.0;
		OutExitT = 0.0;
		if (RadiusM <= 0.0)
		{
			return false;
		}
		const FVector Direction = B - A;
		const double A2 = Direction.SizeSquared();
		if (A2 < 1.0e-12)
		{
			return false;
		}
		const FVector Offset = A - Center;
		const double B2 = 2.0 * FVector::DotProduct(Offset, Direction);
		const double C2 = Offset.SizeSquared() - RadiusM * RadiusM;
		const double Discriminant = B2 * B2 - 4.0 * A2 * C2;
		if (Discriminant < 0.0)
		{
			return false;
		}
		const double Root = FMath::Sqrt(Discriminant);
		OutEnterT = (-B2 - Root) / (2.0 * A2);
		OutExitT = (-B2 + Root) / (2.0 * A2);
		return true;
	}

	double AtmosphericPathLengthM(
		const FVector& A, const FVector& B, const FCosmSignalBody& Body)
	{
		if (Body.AtmosphereTopM <= 0.0 || Body.RadiusM <= 0.0)
		{
			return 0.0;
		}
		const double DistanceM = FVector::Dist(A, B);
		if (DistanceM <= MinDistanceM)
		{
			return 0.0;
		}
		double OuterEnter = 0.0;
		double OuterExit = 0.0;
		if (!SegmentSphereInterval(
			A, B, Body.PositionM,
			Body.RadiusM + Body.AtmosphereTopM, OuterEnter, OuterExit))
		{
			return 0.0;
		}
		const double OuterLength =
			FMath::Clamp(OuterExit, 0.0, 1.0)
			- FMath::Clamp(OuterEnter, 0.0, 1.0);
		double InnerEnter = 0.0;
		double InnerExit = 0.0;
		double InnerLength = 0.0;
		if (SegmentSphereInterval(
			A, B, Body.PositionM, Body.RadiusM, InnerEnter, InnerExit))
		{
			InnerLength = FMath::Clamp(InnerExit, 0.0, 1.0)
				- FMath::Clamp(InnerEnter, 0.0, 1.0);
		}
		return FMath::Max(0.0, OuterLength - InnerLength) * DistanceM;
	}

	FCosmSignalLink EvaluateLink(
		const FCosmSignalTerminal& A, const FCosmSignalTerminal& B,
		const TArray<FCosmSignalBody>& Bodies)
	{
		FCosmSignalLink Best;
		if (!A.bPowered || !B.bPowered)
		{
			return Best;
		}
		Best.bValid = false;
		FCosmSignalLink Blocked;
		Blocked.bOccluded = false;
		double BestMargin = -TNumericLimits<double>::Max();
		const double DistanceM = FMath::Max(
			FVector::Dist(A.PositionM, B.PositionM), MinDistanceM);

		for (const FCosmAntennaSpec& AntennaA : A.Antennas)
		{
			for (const FCosmAntennaSpec& AntennaB : B.Antennas)
			{
				if (!AntennaA.IsValidAntenna() || !AntennaB.IsValidAntenna())
				{
					continue;
				}
				if (!BandCompatible(AntennaA.Band, AntennaB.Band))
				{
					continue;
				}
				if (AntennaA.MaxRangeM > 0.0 && DistanceM > AntennaA.MaxRangeM)
				{
					continue;
				}
				if (AntennaB.MaxRangeM > 0.0 && DistanceM > AntennaB.MaxRangeM)
				{
					continue;
				}

				bool bOccluded = false;
				FName Blocker = NAME_None;
				double AtmosphericLengthM = 0.0;
				for (const FCosmSignalBody& Body : Bodies)
				{
					if (!Body.bOpaque || Body.RadiusM <= 0.0)
					{
						continue;
					}
					AtmosphericLengthM += AtmosphericPathLengthM(
						A.PositionM, B.PositionM, Body);
					double EnterT = 0.0;
					double ExitT = 0.0;
					if (SegmentSphereInterval(
						A.PositionM, B.PositionM, Body.PositionM,
						Body.RadiusM, EnterT, ExitT)
						&& ExitT > OcclusionEpsilon
						&& EnterT < 1.0 - OcclusionEpsilon)
					{
						bOccluded = true;
						Blocker = Body.Name;
						break;
					}
				}

				const double FrequencyHz = AntennaA.FrequencyHz;
				const double FsplDb = FreeSpacePathLossDb(DistanceM, FrequencyHz);
				const double AtmosphereLossPerKm =
					FrequencyHz > 1.0e13 ? 0.20 : 0.002;
				const double AtmosphericLossDb =
					AtmosphericLengthM / 1000.0 * AtmosphereLossPerKm;
				const double PlasmaLossDb = DeepSpacePlasmaLossDb(DistanceM);
				const double EirpDbW =
					10.0 * Log10Safe(AntennaA.TxPowerW) + AntennaA.TxGainDbi;
				const double ReceivedPowerDbW = EirpDbW
					- FsplDb - AtmosphericLossDb - PlasmaLossDb
					+ AntennaB.RxGainDbi;
				const double NoiseDbW = NoisePowerDbW(
					FMath::Min(AntennaA.BandwidthHz, AntennaB.BandwidthHz),
					AntennaB.NoiseFigureDb);
				const double SnrDb = ReceivedPowerDbW - NoiseDbW;
				const double MarginDb = SnrDb - AntennaB.RequiredSnrDb;

				FCosmSignalLink Candidate;
				Candidate.bValid = !bOccluded && MarginDb >= 0.0;
				Candidate.bOccluded = bOccluded;
				Candidate.Blocker = Blocker;
				Candidate.DistanceM = DistanceM;
				Candidate.FrequencyHz = FrequencyHz;
				Candidate.Band = AntennaA.Band == TEXT("ANY")
					? AntennaB.Band : AntennaA.Band;
				Candidate.PathLossDb = FsplDb + AtmosphericLossDb + PlasmaLossDb;
				Candidate.AtmosphericLossDb = AtmosphericLossDb;
				Candidate.ReceivedPowerDbW = ReceivedPowerDbW;
				Candidate.SnrDb = SnrDb;
				Candidate.MarginDb = MarginDb;
				Candidate.LatencySec = DistanceM / SpeedOfLightMps;
				const double SnrLinear = FMath::Pow(10.0, SnrDb / 10.0);
				const double Bandwidth = FMath::Min(
					AntennaA.BandwidthHz, AntennaB.BandwidthHz);
				Candidate.DataRateBps = Candidate.bValid
					? FMath::Clamp(
						Bandwidth * FMath::Log2(1.0 + SnrLinear),
						0.0, 1.0e9)
					: 0.0;

				if (bOccluded)
				{
					if (!Blocked.bOccluded)
					{
						Blocked = Candidate;
					}
					continue;
				}
				if (!Candidate.bValid)
				{
					if (!Blocked.bOccluded && Candidate.MarginDb > BestMargin)
					{
						Blocked = Candidate;
						BestMargin = Candidate.MarginDb;
					}
					continue;
				}
				if (!Best.bValid || Candidate.MarginDb > Best.MarginDb)
				{
					Best = Candidate;
				}
			}
		}
		// Keep the best rejected candidate (occluded or below margin) so
		// diagnostics still report distance, path loss, SNR and margin. The
		// link remains bValid=false; routing only consumes valid links.
		if (!Best.bValid && Blocked.DistanceM > 0.0)
		{
			return Blocked;
		}
		return Best;
	}

	FCosmSignalRoute FindRoute(
		FName SourceId, FName DestinationId,
		const TArray<FCosmSignalTerminal>& Terminals,
		const TArray<FCosmSignalBody>& Bodies, int32 MaxHops)
	{
		FCosmSignalRoute Route;
		int32 Source = INDEX_NONE;
		int32 Destination = INDEX_NONE;
		for (int32 Index = 0; Index < Terminals.Num(); ++Index)
		{
			if (Terminals[Index].Id == SourceId)
			{
				Source = Index;
			}
			if (Terminals[Index].Id == DestinationId)
			{
				Destination = Index;
			}
		}
		if (Source == INDEX_NONE || Destination == INDEX_NONE)
		{
			return Route;
		}
		const int32 Count = Terminals.Num();
		TArray<FCosmSignalLink> Matrix;
		Matrix.SetNum(Count * Count);
		for (int32 A = 0; A < Count; ++A)
		{
			for (int32 B = 0; B < Count; ++B)
			{
				if (A != B)
				{
					Matrix[A * Count + B] =
						EvaluateLink(Terminals[A], Terminals[B], Bodies);
				}
			}
		}
		TArray<int32> Path;
		TArray<FCosmSignalLink> Links;
		double MinMargin = 0.0;
		FName Blocker;
		const int32 Found = FindBestRouteInternal(
			Source, Destination, false, Terminals, Matrix, MaxHops,
			Path, Links, MinMargin, Blocker);
		Route.BlockedBy = Blocker;
		if (Found == INDEX_NONE)
		{
			return Route;
		}
		Route.bConnected = true;
		Route.MinMarginDb = MinMargin;
		for (const int32 Index : Path)
		{
			Route.Path.Add(Terminals[Index].Id);
		}
		Route.Links = MoveTemp(Links);
		for (const FCosmSignalLink& Link : Route.Links)
		{
			Route.TotalLatencySec += Link.LatencySec;
			Route.DataRateBps = Route.DataRateBps <= 0.0
				? Link.DataRateBps
				: FMath::Min(Route.DataRateBps, Link.DataRateBps);
		}
		return Route;
	}

	FCosmSignalRoute FindRouteToGround(
		FName SourceId, const TArray<FCosmSignalTerminal>& Terminals,
		const TArray<FCosmSignalBody>& Bodies, int32 MaxHops)
	{
		FCosmSignalRoute Route;
		int32 Source = INDEX_NONE;
		for (int32 Index = 0; Index < Terminals.Num(); ++Index)
		{
			if (Terminals[Index].Id == SourceId)
			{
				Source = Index;
				break;
			}
		}
		if (Source == INDEX_NONE)
		{
			return Route;
		}
		const int32 Count = Terminals.Num();
		TArray<FCosmSignalLink> Matrix;
		Matrix.SetNum(Count * Count);
		for (int32 A = 0; A < Count; ++A)
		{
			for (int32 B = 0; B < Count; ++B)
			{
				if (A != B)
				{
					Matrix[A * Count + B] =
						EvaluateLink(Terminals[A], Terminals[B], Bodies);
				}
			}
		}
		TArray<int32> Path;
		TArray<FCosmSignalLink> Links;
		double MinMargin = 0.0;
		FName Blocker;
		const int32 Found = FindBestRouteInternal(
			Source, INDEX_NONE, true, Terminals, Matrix, MaxHops,
			Path, Links, MinMargin, Blocker);
		Route.BlockedBy = Blocker;
		if (Found == INDEX_NONE)
		{
			return Route;
		}
		Route.bConnected = true;
		Route.MinMarginDb = MinMargin;
		for (const int32 Index : Path)
		{
			Route.Path.Add(Terminals[Index].Id);
		}
		Route.Links = MoveTemp(Links);
		for (const FCosmSignalLink& Link : Route.Links)
		{
			Route.TotalLatencySec += Link.LatencySec;
			Route.DataRateBps = Route.DataRateBps <= 0.0
				? Link.DataRateBps
				: FMath::Min(Route.DataRateBps, Link.DataRateBps);
		}
		return Route;
	}

	bool HasCommandChannel(
		const FCosmSignalRoute& Route, const TArray<FCosmSignalTerminal>& Terminals,
		const TArray<FCosmSignalBody>& Bodies)
	{
		if (!Route.bConnected || Route.Path.Num() < 2)
		{
			return false;
		}
		const auto FindTerminal = [&Terminals](FName Id)
		{
			return Terminals.FindByPredicate([Id](const FCosmSignalTerminal& Terminal)
			{
				return Terminal.Id == Id;
			});
		};
		const FCosmSignalTerminal* From = FindTerminal(Route.Path.Last());
		if (!From || !From->bGroundStation)
		{
			return false;
		}
		// Radio budgets are directional. A valid science downlink by itself
		// does not imply the same spacecraft can receive a command.
		for (int32 Index = Route.Path.Num() - 2; Index >= 0; --Index)
		{
			const FCosmSignalTerminal* To = FindTerminal(Route.Path[Index]);
			if (!To || (Index > 0 && !To->CanRelay()) || !EvaluateLink(*From, *To, Bodies).bValid)
			{
				return false;
			}
			From = To;
		}
		return true;
	}

	void FindRoutesToGround(
		const TArray<int32>& SourceIndices,
		const TArray<FCosmSignalTerminal>& Terminals,
		const TArray<FCosmSignalBody>& Bodies, int32 MaxHops,
		TArray<FCosmSignalRoute>& OutRoutes)
	{
		OutRoutes.Reset();
		if (Terminals.IsEmpty() || SourceIndices.IsEmpty())
		{
			return;
		}
		const int32 Count = Terminals.Num();
		TArray<FCosmSignalLink> Matrix;
		Matrix.SetNum(Count * Count);
		for (int32 A = 0; A < Count; ++A)
		{
			for (int32 B = 0; B < Count; ++B)
			{
				if (A != B)
				{
					Matrix[A * Count + B] =
						EvaluateLink(Terminals[A], Terminals[B], Bodies);
				}
			}
		}
		OutRoutes.SetNum(SourceIndices.Num());
		for (int32 RouteIndex = 0; RouteIndex < SourceIndices.Num(); ++RouteIndex)
		{
			const int32 Source = SourceIndices[RouteIndex];
			if (!Terminals.IsValidIndex(Source))
			{
				continue;
			}
			FCosmSignalRoute& Route = OutRoutes[RouteIndex];
			TArray<int32> Path;
			TArray<FCosmSignalLink> Links;
			double MinMargin = 0.0;
			FName Blocker;
			const int32 Found = FindBestRouteInternal(
				Source, INDEX_NONE, true, Terminals, Matrix, MaxHops,
				Path, Links, MinMargin, Blocker);
			Route.BlockedBy = Blocker;
			if (Found == INDEX_NONE)
			{
				continue;
			}
			Route.bConnected = true;
			Route.MinMarginDb = MinMargin;
			for (const int32 Index : Path)
			{
				Route.Path.Add(Terminals[Index].Id);
			}
			Route.Links = MoveTemp(Links);
			for (const FCosmSignalLink& Link : Route.Links)
			{
				Route.TotalLatencySec += Link.LatencySec;
				Route.DataRateBps = Route.DataRateBps <= 0.0
					? Link.DataRateBps
					: FMath::Min(Route.DataRateBps, Link.DataRateBps);
			}
		}
	}

	FString DescribeLink(
		FName From, FName To, const FCosmSignalLink& Link)
	{
		if (!Link.bValid)
		{
			return FString::Printf(
				TEXT("%s -> %s: NO LINK%s"),
				*From.ToString(), *To.ToString(),
				Link.bOccluded
					? *FString::Printf(TEXT(" (blocked by %s)"), *Link.Blocker.ToString())
					: TEXT(""));
		}
		return FString::Printf(
			TEXT("%s -> %s: %.1f km  %s  SNR %.1f dB  margin %.1f dB  %.1f kbps"),
			*From.ToString(), *To.ToString(), Link.DistanceM / 1000.0,
			*Link.Band.ToString(), Link.SnrDb, Link.MarginDb,
			Link.DataRateBps / 1000.0);
	}

	FCosmAntennaSpec MakeAntenna(
		FName Band, double FrequencyHz, double TxPowerW,
		double TxGainDbi, double RxGainDbi, double BandwidthHz,
		double RequiredSnrDb, bool bCanRelay, double MaxRangeM)
	{
		FCosmAntennaSpec Spec;
		Spec.Band = Band;
		Spec.FrequencyHz = FrequencyHz;
		Spec.TxPowerW = TxPowerW;
		Spec.TxGainDbi = TxGainDbi;
		Spec.RxGainDbi = RxGainDbi;
		Spec.BandwidthHz = BandwidthHz;
		Spec.RequiredSnrDb = RequiredSnrDb;
		Spec.bCanRelay = bCanRelay;
		Spec.MaxRangeM = MaxRangeM;
		return Spec;
	}
}
