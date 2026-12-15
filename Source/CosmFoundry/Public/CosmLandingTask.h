#pragma once

#include "CosmTypes.h"
#include "CosmLandingTask.generated.h"

UENUM()
enum class ECosmLandingPhase : uint8 { Coast, Approach, Landed, Cancelled, Failed };

USTRUCT()
struct FCosmLandingTask
{
	GENERATED_BODY()
	UPROPERTY() FCosmBodyHandle Body;
	UPROPERTY() FVector TargetDirection = FVector::ZeroVector;
	/**
	 * The same site expressed in the body-fixed frame. A site on a spinning body
	 * moves through space, so the fixed direction above is re-derived from this
	 * one every step; with the body static the two are identical.
	 */
	UPROPERTY() FVector BodyFixedTargetDirection = FVector::ZeroVector;
	UPROPERTY() double ApproachTimeSec = 0.0;
	UPROPERTY() ECosmLandingPhase Phase = ECosmLandingPhase::Approach;
	UPROPERTY() bool bBrakingFromOrbit = false;
	/** Target terrain/sea radius in the reference body's frame, in metres. */
	UPROPERTY() double SiteRadiusM = 0.0;
	UPROPERTY() FString Reason;
	/** Incoming velocity at first physical terrain contact, before contact impulses, in the body's frame. */
	UPROPERTY() FVector ContactVelocityMps = FVector::ZeroVector;
	UPROPERTY() double MissDistanceM = 0.0;
	bool IsRunning() const { return Phase == ECosmLandingPhase::Coast || Phase == ECosmLandingPhase::Approach; }
};
