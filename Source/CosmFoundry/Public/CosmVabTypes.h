#pragma once

#include "CoreMinimal.h"
#include "CosmVesselTypes.h"
#include "CosmVabTypes.generated.h"

/** Which node of the parent a VAB part is attached to. */
UENUM()
enum class ECosmVabAttach : uint8
{
	Root,
	Top,
	Bottom,
	Radial
};

/** One editable part in the VAB. Transform is craft-local, centimeters. */
USTRUCT()
struct FCosmVabPart
{
	GENERATED_BODY()

	UPROPERTY()
	FName PartId;

	UPROPERTY()
	TObjectPtr<UPartDefinition> Part = nullptr;

	UPROPERTY()
	FTransform Transform = FTransform::Identity;

	UPROPERTY()
	int32 Stage = 0;

	UPROPERTY()
	int32 Parent = INDEX_NONE;

	UPROPERTY()
	ECosmVabAttach ParentAttach = ECosmVabAttach::Root;

	UPROPERTY()
	int32 SymmetryGroup = INDEX_NONE;

	UPROPERTY()
	int32 SymmetryIndex = 0;

	UPROPERTY()
	int32 SymmetryCount = 1;
};

/** Per-stage numbers used by the stage strip. */
struct FCosmVabStageInfo
{
	int32 Stage = 0;
	int32 PartCount = 0;
	double DryMassKg = 0.0;
	double FuelKg = 0.0;
	double ThrustN = 0.0;
	double IspSec = 0.0;
	double WetMassKg = 0.0;
	double TWR = 0.0;
	double DeltaVMps = 0.0;
};

/** A fixed geographic launch site on the main planet. */
struct FCosmVabSite
{
	FString Name;
	FString DisplayName;
	double LatDeg = 0.0;
	double LonDeg = 0.0;
};
