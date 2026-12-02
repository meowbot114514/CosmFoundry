#pragma once

#include "CoreMinimal.h"

/**
 * Depth-aware helpers for the orbital map.
 *
 * The 3D map draws orbit curves in screen/world space while planets are solid
 * spheres. The 2D HUD fallback must use the same sphere occlusion, otherwise a
 * line painted after the 3D pass appears on top of a planet even when its 3D
 * points are behind the body.
 */
namespace CosmMapOcclusion
{
	/** True when the sphere blocks the camera's view of Point. */
	COSMFOUNDRY_API bool IsPointOccludedBySphere(
		const FVector& Camera,
		const FVector& Point,
		const FVector& Center,
		double Radius);

	/**
	 * Conservative segment test used by the HUD polyline: samples the segment
	 * so a chord crossing behind a planet is dropped instead of drawn over it.
	 */
	COSMFOUNDRY_API bool IsSegmentOccludedBySphere(
		const FVector& Camera,
		const FVector& A,
		const FVector& B,
		const FVector& Center,
		double Radius);
}
