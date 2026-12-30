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

/** How a part is copied when symmetry is enabled. */
UENUM()
enum class ECosmVabSymmetryMode : uint8
{
	/** N copies equally spaced around the parent's local Z axis. */
	Radial,
	/** Mirror across the parent's local YZ plane (X -> -X). */
	MirrorX,
	/** Mirror across the parent's local XZ plane (Y -> -Y). */
	MirrorY
};

/** Why a part appears in the release sequence. */
UENUM()
enum class ECosmVabReleaseType : uint8
{
	Decoupler,
	Fairing,
	Parachute
};

/** Mouse interaction state owned by the VAB subsystem. */
UENUM()
enum class ECosmVabInteraction : uint8
{
	Idle,
	/** LMB is down on a catalog row; not yet moved enough to drag. */
	CatalogPress,
	/** Catalog ghost follows the cursor and snaps to the hovered part. */
	CatalogDrag,
	/** LMB is down on a placed part; not yet moved enough to drag. */
	PartPress,
	/** The placed part follows the cursor in the camera plane. */
	PartDrag,
	/** A transform-gizmo axis or yaw ring is being dragged. */
	GizmoDrag
};

/** Resolved snap target for a catalog drag or a direct part drag. */
struct FCosmVabDropTarget
{
	bool bValid = false;
	bool bAttach = false;
	int32 Parent = INDEX_NONE;
	ECosmVabAttach Side = ECosmVabAttach::Root;
	FVector RadialDir = FVector::ZeroVector;
	FTransform Transform = FTransform::Identity;
	FVector ContactPoint = FVector::ZeroVector;
	FVector FreeLocalLocation = FVector::ZeroVector;
	int32 Stage = 0;
	FString Hint;
};

/** Editable numeric transform components in the VAB inspector. */
UENUM()
enum class ECosmVabTransformField : uint8
{
	LocationX,
	LocationY,
	LocationZ,
	Pitch,
	Yaw,
	Roll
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

	UPROPERTY()
	ECosmVabSymmetryMode SymmetryMode = ECosmVabSymmetryMode::Radial;

	/**
	 * Position in the release sequence. 0 fires first. Only decouplers,
	 * fairings and parachutes are release events; the value is INDEX_NONE for
	 * ordinary parts.
	 */
	UPROPERTY()
	int32 ReleaseOrder = INDEX_NONE;

	/**
	 * Stage on which this part's release action runs. Derived from the release
	 * order: decouplers count from 0 upward, while fairings/parachutes use the
	 * number of decouplers that precede them. This is independent from Stage,
	 * which remains the propulsion/structural stage.
	 */
	UPROPERTY()
	int32 ActionStage = INDEX_NONE;

	/** Fairing petal count / legacy-shroud state for fairing kit parts. */
	UPROPERTY()
	FCosmFairingConfig Fairing;

	/** Editable per-part options (landing leg angle, engine closure shroud). */
	UPROPERTY()
	FCosmPartCustomization Customization;

	/** Legacy endpoint links preserved with the editable part. */
	UPROPERTY()
	FCosmPartLinks Links;
};

/** One row in the drag-reorderable release sequence. */
struct FCosmVabReleaseEvent
{
	int32 PartIndex = INDEX_NONE;
	int32 Order = 0;
	int32 Stage = 0;
	ECosmVabReleaseType Type = ECosmVabReleaseType::Decoupler;
	FString Label;
	FString PartName;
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
