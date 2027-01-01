#pragma once

#include "CoreMinimal.h"
#include "CosmSignalTransfer.generated.h"

struct FCosmSignalStatus;

/**
 * One independently resumable science downlink. All timestamps use the
 * universe clock, not real time. The caller owns the vessel and payload IDs.
 */
USTRUCT()
struct COSMSIGNAL_API FCosmSignalTransfer
{
	GENERATED_BODY()

	/** Start a new payload. Invalid sizes leave the previous transfer intact. */
	bool Start(double Bits);

	/** Apply this route over [StartUniverseSec, EndUniverseSec]. True once all bits arrive. */
	bool Advance(const FCosmSignalStatus& Status, double StartUniverseSec, double EndUniverseSec);

	/**
	 * Apply a scheduler-granted rate (SIG-T13) over [StartUniverseSec,
	 * EndUniverseSec]. The route must still be connected and supplies the
	 * propagation latency; AllocatedRateBps is the share after contention.
	 * A zero allocation pauses sending without losing queued bits.
	 */
	bool AdvanceAllocated(
		const FCosmSignalStatus& Status, double AllocatedRateBps,
		double StartUniverseSec, double EndUniverseSec);

	bool IsValid() const;
	bool IsStarted() const { return TotalBits > 0.0; }
	bool IsInFlight() const { return IsStarted() && RemainingBits == 0.0 && !IsDelivered(); }
	bool IsDelivered() const
	{
		return IsStarted() && RemainingBits == 0.0 && bAdvanced && ThroughSec >= LatestArrivalSec;
	}
	double GetRemainingBits() const { return RemainingBits; }

private:
	UPROPERTY(SaveGame)
	double TotalBits = 0.0;

	UPROPERTY(SaveGame)
	double RemainingBits = 0.0;

	/** Latest arrival for any transmitted chunk, including earlier, longer paths. */
	UPROPERTY(SaveGame)
	double LatestArrivalSec = 0.0;

	UPROPERTY(SaveGame)
	double ThroughSec = 0.0;

	UPROPERTY(SaveGame)
	bool bAdvanced = false;

	bool AdvanceWindow(
		bool bRadioAvailable, double RateBps, double LatencySec,
		double StartUniverseSec, double EndUniverseSec);
};
