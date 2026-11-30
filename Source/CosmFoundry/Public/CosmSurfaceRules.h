#pragma once

#include "CoreMinimal.h"

/**
 * Shared rules for the space <-> surface transition.
 *
 * The two layers are separate worlds: they only exchange the landing record
 * and the universe time through UCosmSessionSubsystem. These constants are
 * gameplay policy, not simulation state.
 */
namespace CosmSurface
{
	/** Both worlds are built from this empty level; the GameMode picks the layer. */
	inline const TCHAR* TransitionLevel = TEXT("/Engine/Maps/Entry");

	/** Low-orbit transition gate (m above the surface). */
	constexpr double MaxLandingAltitudeM = 600000.0;

	/** Thick atmospheres widen the gate a little; airless bodies use the base gate. */
	inline double LandingAltitudeLimitM(double AtmosphereTopM)
	{
		return FMath::Max(MaxLandingAltitudeM, AtmosphereTopM * 3.0);
	}
}
