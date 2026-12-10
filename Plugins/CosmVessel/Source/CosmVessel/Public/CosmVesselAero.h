#pragma once

#include "CoreMinimal.h"

/**
 * One part's aerodynamic box in vessel-local space (meters).
 *
 * KSP uses a six-faced drag cube per part: face area * Cd, weighted by how
 * squarely the face meets the airstream, minus faces covered by another part.
 * We keep the same model, but the aggregate force is applied to Cosm's custom
 * double-precision rigid body instead of a Chaos body.
 */
struct FCosmAeroPart
{
	FVector RelPosM = FVector::ZeroVector;
	FVector DimsM = FVector(1.0, 1.0, 1.0);
	double DryMassKg = 100.0;
	double WingAreaM2 = 0.0;
	double LiftCoeff = 0.0;
	int32 Stage = 0;

	double AxialAreaM2 = 0.0;
	double SideAreaXM2 = 0.0;
	double SideAreaYM2 = 0.0;
	double AxialCd = 0.8;
	double SideCd = 0.4;

	bool bTopOccluded = false;
	bool bBottomOccluded = false;

	/** Load at which this part's weld to the stack fails. */
	double JointStrengthN = 2.0e6;
};

struct FCosmAeroResult
{
	double DensityKgM3 = 0.0;
	double SpeedMps = 0.0;
	double DynamicPressurePa = 0.0;
	double Mach = 0.0;
	double DragN = 0.0;
	double LiftN = 0.0;
	double InducedDragN = 0.0;
	double LoadN = 0.0;
	double MinJointStrengthN = 0.0;
	double AngleOfAttackDeg = 0.0;
	FVector DragDirLocal = FVector::ZeroVector;
	FVector LiftDirLocal = FVector::ZeroVector;
	FVector CenterOfPressureLocalM = FVector::ZeroVector;
	FVector DragForceLocalN = FVector::ZeroVector;
	FVector LiftForceLocalN = FVector::ZeroVector;
};

struct FCosmDragFace
{
	double AreaCd = 0.0;
	FVector FirstMoment = FVector::ZeroVector;
};

/** Fixed geometry of the attached stack, in vessel-local axes. */
struct FCosmDragCube
{
	FCosmDragFace Top, Bottom, SideX, SideY;
	double MinJointStrengthN = 0.0;
};

namespace CosmVesselAero
{
	/** Resolve axial occlusion and accumulate exposed face areas and their moments. */
	FCosmDragCube BuildDragCube(TArray<FCosmAeroPart>& Parts);

	/**
	 * Solve the aggregate drag/lift for a vessel.
	 *
	 * @param LocalVelocityMps  Air-relative velocity in vessel-local axes.
	 * @param LocalUp           Vessel nose/+Z axis in local space.
	 * @param WingAreaM2        Total exposed lifting area.
	 * @param AvgLiftCoeff      Area-weighted lift coefficient.
	 * @param ThrustN           Current engine thrust, used for joint stress.
	 * @param bStruts           Reinforced joints (strut factor).
	 */
	FCosmAeroResult Solve(
		const FCosmDragCube& Cube,
		const FVector& LocalVelocityMps,
		const FVector& LocalUp,
		double DensityKgM3,
		double SpeedOfSoundMps,
		double WingAreaM2,
		double AvgLiftCoeff,
		double ThrustN,
		bool bStruts);

	/** One-shot solve for callers supplying their own per-part occlusion flags. */
	FCosmAeroResult Solve(
		const TArray<FCosmAeroPart>& Parts,
		const FVector& LocalVelocityMps, const FVector& LocalUp, double DensityKgM3,
		double SpeedOfSoundMps, double WingAreaM2, double AvgLiftCoeff, double ThrustN, bool bStruts);
}
