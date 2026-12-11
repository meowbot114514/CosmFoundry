#pragma once

#include "CoreMinimal.h"
#include "CosmTypes.h"
#include "CosmTransferPlan.generated.h"

/** One step in a system-wide patched-conic route. */
UENUM()
enum class ECosmTransferLegKind : uint8
{
	/** Vessel in a low orbit around CenterBody; target is a child moon. */
	Local,
	/** Vessel in a low orbit around OriginBody; transfer around CenterBody to TargetBody. */
	Sibling,
	/** Vessel in a low orbit around OriginBody; transfer to CenterBody itself. */
	ParentReturn
};

USTRUCT()
struct FCosmTransferRouteStep
{
	GENERATED_BODY()

	UPROPERTY() ECosmTransferLegKind Kind = ECosmTransferLegKind::Local;
	UPROPERTY() FCosmBodyHandle CenterBody;
	UPROPERTY() FCosmBodyHandle OriginBody;
	UPROPERTY() FCosmBodyHandle TargetBody;
	/** ParentReturn: TargetBody is CenterBody and the capture is at the center low orbit. */
	UPROPERTY() bool bTargetIsCenter = false;
	UPROPERTY() FString Label;
};

/**
 * One patched-conic transfer plan. This record is shared by the
 * player controller (planner/UI) and the 3D map (route drawing).
 *
 * The transfer arc is expressed around CenterBody:
 *  - local moon transfer: CenterBody is the current SOI body, and the target
 *    is one of its moons;
 *  - escape/sibling: CenterBody is the common parent (star or planet), the
 *    origin/target are sibling bodies (or the target is the center itself for
 *    a parent return).
 */
USTRUCT()
struct FCosmTransferPlan
{
	GENERATED_BODY()

	UPROPERTY() bool bValid = false;
	UPROPERTY() bool bLocalMoonTransfer = false;
	/** True when the departure is an escape from OriginBody rather than a
	 *  burn from a parking orbit around CenterBody. */
	UPROPERTY() bool bEscapeOrigin = false;
	UPROPERTY() bool bTargetIsCenter = false;

	UPROPERTY() FString OriginName;
	UPROPERTY() FString TargetName;
	UPROPERTY() FString CenterName;
	UPROPERTY() FString Status;
	UPROPERTY() FString RouteSummary;

	UPROPERTY() FCosmBodyHandle OriginBody;
	UPROPERTY() FCosmBodyHandle TargetBody;
	UPROPERTY() FCosmBodyHandle CenterBody;

	UPROPERTY() double CreatedTimeSec = 0.0;
	UPROPERTY() double DepartureTimeSec = 0.0;
	UPROPERTY() double ArrivalTimeSec = 0.0;
	UPROPERTY() double TimeToWindowSec = 0.0;
	/** Selected by departure/time-of-flight search using both endpoints' ephemerides. */
	UPROPERTY() bool bOptimizedWindow = false;

	UPROPERTY() double CenterGM = 0.0;
	UPROPERTY() double OriginRadiusM = 0.0;
	UPROPERTY() double TargetRadiusM = 0.0;
	UPROPERTY() double TransferSemiMajorM = 0.0;
	UPROPERTY() double TransferEccentricity = 0.0;
	UPROPERTY() double TransferParameterM = 0.0;
	UPROPERTY() double TransferDurationSec = 0.0;

	/** In-plane basis: P points to periapsis, Q is prograde. */
	UPROPERTY() FVector PlaneP = FVector(1.0, 0.0, 0.0);
	UPROPERTY() FVector PlaneQ = FVector(0.0, 1.0, 0.0);
	UPROPERTY() FVector PlaneNormal = FVector(0.0, 0.0, 1.0);
	UPROPERTY() double StartTrueAnomalyRad = 0.0;
	UPROPERTY() double EndTrueAnomalyRad = UE_DOUBLE_PI;

	UPROPERTY() double PhaseAngleDeg = 0.0;
	UPROPERTY() double RequiredPhaseDeg = 0.0;
	UPROPERTY() double VInfMps = 0.0;
	/** Total delta-v for this leg (escape + capture, or parking + capture). */
	UPROPERTY() double DeltaVMps = 0.0;
	UPROPERTY() double DepartureDeltaVMps = 0.0;
	UPROPERTY() double CaptureDeltaVMps = 0.0;
	UPROPERTY() double ParkingAltitudeM = 200000.0;

	/** State at departure, relative to CenterBody. */
	UPROPERTY() FVector DepartureRelM = FVector::ZeroVector;
	UPROPERTY() FVector DepartureRelVelMps = FVector::ZeroVector;
	UPROPERTY() FVector ArrivalRelM = FVector::ZeroVector;
};
