#pragma once

#include "CoreMinimal.h"

/**
 * Recovery helpers (handoff 2026-12-13, S6).
 *
 * Parachutes, landing legs and heat shields share a small amount of pure math
 * with the flight integrator so the behaviour can be unit-tested without a
 * world: when to open a chute, how much drag it adds, how much a shield cuts
 * the stagnation heat, and how the contact spring softens on legs.
 */
namespace CosmRecovery
{
	/** Canopy stages: a drogue slows the hull before the main opens. */
	enum class ECosmChutePhase : uint8
	{
		Stowed = 0,
		Drogue = 1,
		Main = 2
	};

	/** Drogue canopy size as a fraction of the rated main area. */
	constexpr double DrogueAreaFraction = 0.18;
	/** Below this altitude above ground the drogue may open, metres. */
	constexpr double DrogueDeployAltitudeM = 3000.0;
	/** Below this altitude above ground the main may open, metres. */
	constexpr double MainDeployAltitudeM = 900.0;
	/** A canopy needs this long to inflate; area ramps over it, seconds. */
	constexpr double ChuteInflationSec = 1.5;
	/** The main waits this long after the drogue before it may open. */
	constexpr double DrogueSettleSec = 0.8;
	/** Above this dynamic pressure a canopy is torn away. */
	constexpr double MaxChuteDynamicPressurePa = 40000.0;

	/** Open a chute when descending low enough and not yet at destructive q. */
	COSMVESSEL_API bool ShouldDeployParachutes(
		double AltitudeAglM, double VerticalSpeedMps, double DynamicPressurePa);

	/**
	 * The phase the canopy should be in now. Returns Current when nothing
	 * changes, so the caller can compare against its stored phase.
	 */
	COSMVESSEL_API ECosmChutePhase NextChutePhase(
		ECosmChutePhase Current, double AltitudeAglM, double VerticalSpeedMps,
		double DynamicPressurePa, double SecondsInPhase);

	/**
	 * Effective canopy area including inflation. The drogue stays out when the
	 * main opens, so the two add up instead of the area jumping.
	 */
	COSMVESSEL_API double ChuteAreaM2(
		ECosmChutePhase Phase, double RatedAreaM2, double SecondsInPhase);

	/**
	 * Multiplier on the steady canopy force while it inflates. A canopy that
	 * snaps open at speed pulls harder than the settled one behind it, which is
	 * what tears mounts off; the hump peaks mid-inflation and returns to 1.
	 */
	COSMVESSEL_API double ChuteOpeningFactor(double SecondsInPhase);

	/** Peak extra load during inflation, as a fraction of the steady force. */
	constexpr double ChuteOpeningPeakFraction = 0.8;

	/** Drag force of the canopy (N). Cd is folded in; area is the rated canopy area. */
	COSMVESSEL_API double ChuteDragN(double DensityKgM3, double SpeedMps, double AreaM2);

	/** Stagnation-heat multiplier for a shielded hull (1 = bare, lower = shielded). */
	COSMVESSEL_API double HeatFluxScale(double ShieldCoverage01);

	/** Flux below which a shield only chars without losing material, W/m^2. */
	constexpr double AblationThresholdWm2 = 2.0e6;
	/** Fraction of the shield consumed per second, per unit flux above threshold. */
	constexpr double AblationGainPerWm2 = 1.0e-4 / 1.0e6;

	/**
	 * Fraction of the remaining shield consumed per second by ablation at this
	 * stagnation flux. Zero below the threshold, so a gentle entry only chars.
	 */
	COSMVESSEL_API double AblationFractionPerSec(double HeatFluxWm2);

	/** Contact spring / damper multipliers when landing gear carries the impact. */
	COSMVESSEL_API double LegSpringScale(bool bHasLegs);
	COSMVESSEL_API double LegDampingScale(bool bHasLegs);

	/** Sum of foot reactions in the vessel axes. Positions use the flight root. */
	/** One foot, whether or not it touched, so a load can be traced to a part. */
	struct FGearFootContact
	{
		int32 FootIndex = INDEX_NONE;
		bool bContact = false;
		/** Compression along the leg axis, metres (negative while the foot is clear). */
		double CompressionM = 0.0;
		/** Closing speed into the ground, m/s; positive compresses. */
		double ClosingMps = 0.0;
		/** Contact point in the solver frame, metres. */
		FVector PointM = FVector::ZeroVector;
		/** Reaction on the hull at this foot, newtons. */
		FVector ForceN = FVector::ZeroVector;
	};

	/** Tip-specific contact geometry in vessel axes. Velocity excludes vessel spin. */
	struct FGearSupport
	{
		FVector Normal = FVector::UpVector;
		FVector RelativeVelocityMps = FVector::ZeroVector;
		double DepthM = 0.0;
	};

	struct FGearReaction
	{
		FVector ForceN = FVector::ZeroVector;
		FVector TorqueNm = FVector::ZeroVector;
		FVector IncomingMps = FVector::ZeroVector;
		double DeepestM = -TNumericLimits<double>::Max();
		int32 Contacts = 0;
		int32 ImpactFoot = INDEX_NONE;
		double NormalForceN = 0.0;
		/** Per-foot detail, same order as the tips passed in. Aggregate sums are unchanged. */
		TArray<FGearFootContact> Feet;
	};

	/** One support per tip, or a common tangent plane when Supports is empty. Positive closing speed compresses a leg. */
	COSMVESSEL_API FGearReaction SolveGear(TConstArrayView<FVector> TipsM, const FVector& CenterM,
		const FVector& Up, double RootHeightM, const FVector& VelocityOverGroundMps,
		const FVector& RelativeSpinRad, double MassKg, double Dt, TConstArrayView<FGearSupport> Supports = {});

	/** Usable leg stroke before the strut bottoms out, metres. */
	constexpr double LegStrokeM = 0.6;

	/**
	 * Spring/damper acceleration for one leg. Beyond the stroke the stop is
	 * stiffer. Rebound unloads the suspension and the result never pulls the
	 * hull down, so a leg can only push.
	 */
	COSMVESSEL_API double LegContactAccelMps2(
		double PenetrationM, double ClosingSpeedMps, double StrokeM,
		double StiffnessPerLeg, double DampingPerLeg);
}
