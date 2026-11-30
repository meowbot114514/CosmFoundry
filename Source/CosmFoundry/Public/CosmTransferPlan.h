#pragma once

#include "CoreMinimal.h"
#include "CosmTypes.h"

/** One step in a system-wide patched-conic route. */
enum class ECosmTransferLegKind : uint8
{
	/** Vessel in a low orbit around CenterBody; target is a child moon. */
	Local,
	/** Vessel in a low orbit around OriginBody; transfer around CenterBody to TargetBody. */
	Sibling,
	/** Vessel in a low orbit around OriginBody; transfer to CenterBody itself. */
	ParentReturn
};

struct FCosmTransferRouteStep
{
	ECosmTransferLegKind Kind = ECosmTransferLegKind::Local;
	FCosmBodyHandle CenterBody;
	FCosmBodyHandle OriginBody;
	FCosmBodyHandle TargetBody;
	/** ParentReturn: TargetBody is CenterBody and the capture is at the center low orbit. */
	bool bTargetIsCenter = false;
	FString Label;
};

/**
 * One Hohmann transfer plan. This is a plain, inspectable record shared by the
 * player controller (planner/UI) and the 3D map (route drawing).
 *
 * The transfer is always a half-ellipse around CenterBody:
 *  - local moon transfer: CenterBody is the current SOI body, and the target
 *    is one of its moons;
 *  - escape/sibling: CenterBody is the common parent (star or planet), the
 *    origin/target are sibling bodies (or the target is the center itself for
 *    a parent return).
 */
struct FCosmTransferPlan
{
	bool bValid = false;
	bool bLocalMoonTransfer = false;
	/** True when the departure is an escape from OriginBody rather than a
	 *  burn from a parking orbit around CenterBody. */
	bool bEscapeOrigin = false;
	bool bTargetIsCenter = false;

	FString OriginName;
	FString TargetName;
	FString CenterName;
	FString Status;
	FString RouteSummary;

	FCosmBodyHandle OriginBody;
	FCosmBodyHandle TargetBody;
	FCosmBodyHandle CenterBody;

	double CreatedTimeSec = 0.0;
	double DepartureTimeSec = 0.0;
	double ArrivalTimeSec = 0.0;
	double TimeToWindowSec = 0.0;

	double CenterGM = 0.0;
	double OriginRadiusM = 0.0;
	double TargetRadiusM = 0.0;
	double TransferSemiMajorM = 0.0;
	double TransferEccentricity = 0.0;
	double TransferParameterM = 0.0;
	double TransferDurationSec = 0.0;

	/** In-plane basis: P points to periapsis, Q is prograde. */
	FVector PlaneP = FVector(1.0, 0.0, 0.0);
	FVector PlaneQ = FVector(0.0, 1.0, 0.0);
	FVector PlaneNormal = FVector(0.0, 0.0, 1.0);
	double StartTrueAnomalyRad = 0.0;
	double EndTrueAnomalyRad = UE_DOUBLE_PI;

	double PhaseAngleDeg = 0.0;
	double RequiredPhaseDeg = 0.0;
	double VInfMps = 0.0;
	/** Total delta-v for this leg (escape + capture, or parking + capture). */
	double DeltaVMps = 0.0;
	double DepartureDeltaVMps = 0.0;
	double CaptureDeltaVMps = 0.0;
	double ParkingAltitudeM = 200000.0;

	/** State at departure, relative to CenterBody. */
	FVector DepartureRelM = FVector::ZeroVector;
	FVector DepartureRelVelMps = FVector::ZeroVector;
	FVector ArrivalRelM = FVector::ZeroVector;
};
