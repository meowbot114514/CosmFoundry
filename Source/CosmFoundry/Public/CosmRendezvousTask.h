#pragma once

#include "CosmTypes.h"
#include "CosmRendezvousTask.generated.h"

class AVessel;

UENUM()
enum class ECosmRendezvousPhase : uint8 { Departure, Coast, MatchVelocity, Approach, Closing, Complete, Failed, Cancelled };

USTRUCT()
struct FCosmRendezvousTask
{
	GENERATED_BODY()
	UPROPERTY() FGuid TargetId;
	UPROPERTY() FCosmBodyHandle Body;
	UPROPERTY() ECosmRendezvousPhase Phase = ECosmRendezvousPhase::Approach;
	UPROPERTY() double ArrivalSec = 0.0;
	UPROPERTY() bool bDock = false;
	UPROPERTY() int32 Port = INDEX_NONE;
	UPROPERTY() int32 TargetPort = INDEX_NONE;
	UPROPERTY() FString Status;
	/** Bound at start or after all saved vessels have been restored. */
	TWeakObjectPtr<AVessel> Target;
	/** First failed capture in this continuous attempt, in universe seconds.
	 * Runtime only: restored vessels must establish fresh contact evidence. */
	TOptional<double> FirstLatchRejectionSec;
	bool IsRunning() const { return Phase <= ECosmRendezvousPhase::Closing; }
};
