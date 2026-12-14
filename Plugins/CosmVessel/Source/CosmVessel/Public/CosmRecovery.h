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
	/** Open a chute when descending low enough and not yet at destructive q. */
	COSMVESSEL_API bool ShouldDeployParachutes(
		double AltitudeAglM, double VerticalSpeedMps, double DynamicPressurePa);

	/** Drag force of the canopy (N). Cd is folded in; area is the rated canopy area. */
	COSMVESSEL_API double ChuteDragN(double DensityKgM3, double SpeedMps, double AreaM2);

	/** Stagnation-heat multiplier for a shielded hull (1 = bare, lower = shielded). */
	COSMVESSEL_API double HeatFluxScale(double ShieldCoverage01);

	/** Contact spring / damper multipliers when landing gear carries the impact. */
	COSMVESSEL_API double LegSpringScale(bool bHasLegs);
	COSMVESSEL_API double LegDampingScale(bool bHasLegs);
}