#pragma once

#include "CoreMinimal.h"
#include "CosmVesselTypes.h"

class UVesselDefinition;

/** Assembly cache. Dimensions are in part axes, positions relative to the flight root. */
struct FCosmAeroPart
{
	int32 DefinitionIndex = INDEX_NONE;
	FQuat Orientation = FQuat::Identity;
	FVector RelPosM = FVector::ZeroVector;
	FVector DimsM = FVector(1.0, 1.0, 1.0);
	double DryMassKg = 100.0;
	double WingAreaM2 = 0.0;
	double LiftCoeff = 0.0;
	int32 Stage = 0;

	/** Part-local centre of mass (m). Aircraft loads and moments use it as the reference. */
	FVector CenterOfMassM = FVector::ZeroVector;
	/** Single-piece aircraft branch (AeroShape == Aircraft) and its lumped coefficients. */
	bool bAircraft = false;
	FCosmPartAircraftSpec Aircraft;

	/** Positive for tapered adapters with a finite +Z interface. */
	double TopDiameterM = 0.;
	double AxialAreaM2 = 0.0;
	double SideAreaXM2 = 0.0;
	double SideAreaYM2 = 0.0;
	double AxialCd = 0.8;
	double ReverseCd = 0.8;
	double SideCd = 0.4;
	/** Authored DragCoefficient / 0.30 profile multiplier (1 for default 0.30). */
	double DragScale = 1.0;
	/** 1 for body shapes whose axial drag is split into forebody + wake base drag; 0 for total-Cd shapes (sphere/cube/wing). */
	double BaseDragScale = 0.0;
	double ParachuteAreaM2 = 0.0;
	bool bRound = true;
	/** Geometric cone flag (visual/telemetry); includes engines, parachute packs and frusta. */
	bool bCone = false;
	/** Sharp-cone TN D-3088 foredrag lookup applies (nose/fairing cones, conical capsules, spike antennas). */
	bool bSharpCone = false;
	/** Sphere/Cube shapes use their own published Cd(Mach) tables instead of Cd * MachDragMultiplier. */
	bool bSphereDrag = false;
	bool bCubeDrag = false;
	bool bHeatShield = false;
	/** Fraction of each vessel-axis face visible looking down the corresponding ray. */
	FVector Positive = FVector::OneVector;
	FVector Negative = FVector::OneVector;

	/** Unit direction from vessel into the flow, in vessel axes. */
	double Exposure(const FVector& TowardFlowLocal) const
	{
		const FVector& V = TowardFlowLocal;
		return V.X * V.X * (V.X >= 0 ? Positive.X : Negative.X)
			+ V.Y * V.Y * (V.Y >= 0 ? Positive.Y : Negative.Y)
			+ V.Z * V.Z * (V.Z >= 0 ? Positive.Z : Negative.Z);
	}

	bool bTopOccluded = false;
	bool bBottomOccluded = false;

	// ---- Phase 2 assembly interference cache (filled by BuildParts, not saved) ----
	/** Local dynamic-pressure factor behind upstream open bases along vessel +Z / -Z flow (1 = free stream). */
	double WakeForward = 1.0;
	double WakeBackward = 1.0;
	/** Multiplier on forward-flight base drag when a downstream body closes the wake (1 = open base). */
	double BaseClosure = 1.0;

	/** Load at which this part's weld to the stack fails. */
	double JointStrengthN = 2.0e6;
};

struct FCosmAeroComponentLoad
{
	FName Name;
	ECosmAirframeComponent Kind = ECosmAirframeComponent::Other;
	FVector ForceLocalN = FVector::ZeroVector;
	/** Application point (component aero centre) in vessel-local metres. */
	FVector PointLocalM = FVector::ZeroVector;
	double LocalAoaDeg = 0.0;
	double LocalCl = 0.0;
};

struct FCosmAeroResult
{
	double DensityKgM3 = 0.0;
	double SpeedMps = 0.0;
	double DynamicPressurePa = 0.0;
	double Mach = 0.0;
	/** Local speed of sound used for the Mach number (0 in vacuum). */
	double SoundSpeedMps = 0.0;
	double DragN = 0.0;
	double LiftN = 0.0;
	double InducedDragN = 0.0;
	double LoadN = 0.0;
	double MinJointStrengthN = 0.0;
	double AngleOfAttackDeg = 0.0;
	/** Lateral flow angle asin(V_y / |V|) in vessel-local axes (+Y right). */
	double SlipDeg = 0.0;
	/** True when the 12 g safety cap scaled the loads in this evaluation. */
	bool bLimited = false;
	/** SolveParts result before integration limiting, about the step COM. */
	FVector RawForceLocalN = FVector::ZeroVector;
	FVector RawTorqueLocalNm = FVector::ZeroVector;
	double AppliedScale = 1.0;
	/** Drag component from exposed aft-facing wake base pressure (positive magnitude, along DragDirLocal). */
	double BaseDragN = 0.0;
	FVector DragDirLocal = FVector::ZeroVector;
	FVector LiftDirLocal = FVector::ZeroVector;
	FVector CenterOfPressureLocalM = FVector::ZeroVector;
	FVector DragForceLocalN = FVector::ZeroVector;
	FVector LiftForceLocalN = FVector::ZeroVector;
	FVector TorqueLocalNm = FVector::ZeroVector;
	/** Raw loads of each modeled airframe component (populated for distributed aircraft). */
	TArray<FCosmAeroComponentLoad> AircraftLoads;
};

/** One modeled airframe component's raw load in vessel-local axes from the vessel origin. */

/** Air-relative COM flow and loads in vessel axes. ChuteDragN is the total canopy drag. */
struct FCosmAeroFlow
{
	FVector VelocityMps = FVector::ZeroVector;
	FVector AngularRadPerSec = FVector::ZeroVector;
	FVector CenterM = FVector::ZeroVector;
	double DensityKgM3 = 0.0;
	double SoundSpeedMps = 340.0;
	double ChuteDragN = 0.0;
	double ThrustN = 0.0;
	double MaxForceN = TNumericLimits<double>::Max();
	bool bStruts = false;

	/** Both flight backends supply root velocity relative to the air at the root. */
	void SetRootFlow(const FVector& RootAirMps, const FVector& RelativeOmega, const FVector& ComLocalM)
	{
		CenterM = ComLocalM;
		AngularRadPerSec = RelativeOmega;
		VelocityMps = RootAirMps + FVector::CrossProduct(RelativeOmega, ComLocalM);
	}

	/** Velocity through co-rotating air at a mount, in vessel axes (m/s). */
	FVector VelocityAtMps(const FVector& MountM) const
	{
		return VelocityMps + FVector::CrossProduct(AngularRadPerSec, MountM - CenterM);
	}
};

struct FCosmStaticStability
{
	FVector CenterM = FVector::ZeroVector;
	FVector PressureM = FVector::ZeroVector;
	double DiameterM = 0.0;
	double Margin = 0.0;
	bool bHasPressure = false;
	bool bRocket = false;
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
	/** Uncapped, zero-slip +/-2 degree probe. Axis is a transverse unit vector in vessel axes. */
	COSMVESSEL_API TOptional<double> StaticMargin(const TArray<FCosmAeroPart>& Parts,
		FCosmAeroFlow Flow, const FVector& Axis, double Mach, double DiameterM);
	/** Populate active geometry, resolve directional visibility, wake shade and base closure once per assembly. */
	COSMVESSEL_API void BuildParts(const UVesselDefinition& Definition, int32 MinStage, TArray<FCosmAeroPart>& Out);
	/** O(n) local loads. Optional forces and application points use Parts order. */
	COSMVESSEL_API FCosmAeroResult SolveParts(const TArray<FCosmAeroPart>& Parts, const FCosmAeroFlow& Flow,
		TArray<FVector>* OutForcesN = nullptr, TArray<FVector>* OutPointsM = nullptr);
	/** Full tanks, Mach 0.30, small pitch and yaw perturbations about +Z. */
	COSMVESSEL_API FCosmStaticStability Preview(const UVesselDefinition& Definition);
	/** Resolve axial occlusion and accumulate exposed face areas and their moments. */
	FCosmDragCube BuildDragCube(TArray<FCosmAeroPart>& Parts);

	/**
	 * Legacy aggregate estimate for drag-cube tools. Flight uses SolveParts.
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
