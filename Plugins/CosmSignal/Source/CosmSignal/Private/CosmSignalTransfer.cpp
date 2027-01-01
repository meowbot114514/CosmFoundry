#include "CosmSignalTransfer.h"

#include "CosmSignalTypes.h"

bool FCosmSignalTransfer::Start(double Bits)
{
	if (!FMath::IsFinite(Bits) || Bits <= 0.0)
	{
		return false;
	}
	*this = FCosmSignalTransfer();
	TotalBits = Bits;
	RemainingBits = Bits;
	return true;
}

bool FCosmSignalTransfer::IsValid() const
{
	if (!FMath::IsFinite(TotalBits) || !FMath::IsFinite(RemainingBits)
		|| !FMath::IsFinite(LatestArrivalSec) || !FMath::IsFinite(ThroughSec)
		|| RemainingBits < 0.0 || RemainingBits > TotalBits)
	{
		return false;
	}
	if (!bAdvanced)
	{
		return ThroughSec == 0.0 && LatestArrivalSec == 0.0 && RemainingBits == TotalBits;
	}
	return IsStarted() && (RemainingBits < TotalBits || LatestArrivalSec == 0.0);
}

bool FCosmSignalTransfer::Advance(
	const FCosmSignalStatus& Status, double StartUniverseSec, double EndUniverseSec)
{
	const FCosmSignalRoute& Route = Status.Route;
	const bool bUsable = Status.bConnected && Route.bConnected
		&& FMath::IsFinite(Route.DataRateBps) && Route.DataRateBps > 0.0
		&& FMath::IsFinite(Route.TotalLatencySec) && Route.TotalLatencySec >= 0.0;
	return AdvanceWindow(bUsable, Route.DataRateBps, Route.TotalLatencySec,
		StartUniverseSec, EndUniverseSec);
}

bool FCosmSignalTransfer::AdvanceAllocated(
	const FCosmSignalStatus& Status, double AllocatedRateBps,
	double StartUniverseSec, double EndUniverseSec)
{
	const FCosmSignalRoute& Route = Status.Route;
	const bool bUsable = Status.bConnected && Route.bConnected
		&& FMath::IsFinite(AllocatedRateBps) && AllocatedRateBps > 0.0
		&& FMath::IsFinite(Route.TotalLatencySec) && Route.TotalLatencySec >= 0.0;
	return AdvanceWindow(bUsable,
		bUsable ? AllocatedRateBps : 0.0, Route.TotalLatencySec,
		StartUniverseSec, EndUniverseSec);
}

bool FCosmSignalTransfer::AdvanceWindow(
	bool bRadioAvailable, double RateBps, double LatencySec,
	double StartUniverseSec, double EndUniverseSec)
{
	if (!IsValid() || !IsStarted())
	{
		return false;
	}
	if (IsDelivered() || !FMath::IsFinite(StartUniverseSec) || !FMath::IsFinite(EndUniverseSec)
		|| EndUniverseSec <= StartUniverseSec || (bAdvanced && EndUniverseSec <= ThroughSec))
	{
		return IsDelivered();
	}

	// Account for each simulation interval once, including periods without coverage.
	const double BeginSec = bAdvanced ? FMath::Max(ThroughSec, StartUniverseSec) : StartUniverseSec;
	ThroughSec = EndUniverseSec;
	bAdvanced = true;
	if (RemainingBits > 0.0 && bRadioAvailable
		&& FMath::IsFinite(RateBps) && RateBps > 0.0
		&& FMath::IsFinite(LatencySec) && LatencySec >= 0.0)
	{
		const double WindowSec = EndUniverseSec - BeginSec;
		const double NeededSec = RemainingBits / RateBps;
		const bool bFinalChunk = NeededSec <= WindowSec;
		const double EndOfSendSec = bFinalChunk ? BeginSec + NeededSec : EndUniverseSec;
		const double ArrivalSec = EndOfSendSec + LatencySec;
		const double LeftBits = bFinalChunk ? 0.0 : FMath::Max(0.0, RemainingBits - RateBps * WindowSec);
		if (FMath::IsFinite(ArrivalSec) && LeftBits < RemainingBits)
		{
			LatestArrivalSec = RemainingBits == TotalBits ? ArrivalSec : FMath::Max(LatestArrivalSec, ArrivalSec);
			RemainingBits = LeftBits;
		}
	}
	// A radio outage cannot recall data already in flight.
	return IsDelivered();
}
