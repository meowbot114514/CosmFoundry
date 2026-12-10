#pragma once

#include "CosmTypes.h"
#include "CosmMissionScript.generated.h"

enum class ECosmMissionAction : uint8 { Wait, Record, CircularizeAp, CircularizePe, Apoapsis, Periapsis, Inclination, Transfer, Stage };
UENUM()
enum class ECosmMissionPhase : uint8 { Ready, Waiting, Burning, Transferring, Complete, Failed, Cancelled };

struct FCosmMissionStep
{
	ECosmMissionAction Action = ECosmMissionAction::Wait;
	/** Wait in universe seconds, apsis in metres above datum, inclination in degrees, recording 0/1. */
	double Value = 0.0;
	FName Body;
	int32 Line = 1;
};

USTRUCT()
struct FCosmMissionScript
{
	GENERATED_BODY()
	UPROPERTY() FString Source;
	UPROPERTY() int32 Index = 0;
	UPROPERTY() ECosmMissionPhase Phase = ECosmMissionPhase::Ready;
	UPROPERTY() double ResumeTimeSec = 0.0;
	UPROPERTY() FString Reason;
	/** Derived from the saved source and bound before the world is changed. */
	TArray<FCosmMissionStep> Steps;

	bool IsRunning() const { return Phase <= ECosmMissionPhase::Transferring; }
	FString Describe() const;
	bool Bind(const TMap<FName, FCosmBodyHandle>& Bodies, FString& Error);
};
