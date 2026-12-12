#pragma once

#include "CosmTypes.h"
#include "CosmAscentTask.generated.h"

UENUM()
enum class ECosmAscentPhase : uint8 { Climb, Insertion, Orbit, Failed, Cancelled };

/** Flight-only state. Distance is measured from the launch body, time is universe seconds. */
USTRUCT()
struct FCosmAscentTask
{
	GENERATED_BODY()

	UPROPERTY() FCosmBodyHandle Body;
	UPROPERTY() double PadRadiusM = 0.0;
	UPROPERTY() double StartTimeSec = 0.0;
	UPROPERTY() FVector PlaneNormal = FVector::UpVector;
	UPROPERTY() ECosmAscentPhase Phase = ECosmAscentPhase::Climb;
	UPROPERTY() FString Reason;

	bool IsRunning() const { return Phase == ECosmAscentPhase::Climb || Phase == ECosmAscentPhase::Insertion; }
};
