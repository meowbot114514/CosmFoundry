#pragma once

#include "CoreMinimal.h"
#include "CosmOrbitalTypes.h"

/**
 * Pure orbital-view math shared by the 3D system map, its HUD and tests.
 *
 * All states are parent-relative unless a function explicitly says otherwise.
 * Nothing here touches rendering or world subsystems.
 */
namespace CosmMapOrbit
{
	struct FApsides
	{
		bool bValid = false;
		double PeriapsisRadiusM = 0.0;
		double ApoapsisRadiusM = 0.0;
		double PeriapsisAltM = 0.0;
		double ApoapsisAltM = 0.0;
		FVector PeriapsisDir = FVector::ZeroVector;
		FVector ApoapsisDir = FVector::ZeroVector;
	};

	FApsides DescribeApsides(const FOrbitalElements& Elements, double SurfaceRadiusM);

	/** Zoom-aware polyline resolution for an orbit around a body. */
	int32 OrbitSegments(
		double SemiMajorAxisM,
		double Eccentricity,
		double CameraDistanceCm,
		double ViewHeightPx,
		double FieldOfViewDeg,
		double MapScale,
		int32 MinSegments = 48,
		int32 MaxSegments = 512);

	/** Zoom-aware resolution for a hyperbolic arc spanning PeriapsisM..MaxRadiusM. */
	int32 HyperbolaSegments(
		double Eccentricity,
		double PeriapsisM,
		double MaxRadiusM,
		double CameraDistanceCm,
		double ViewHeightPx,
		double FieldOfViewDeg,
		double MapScale,
		int32 MinSegments = 48,
		int32 MaxSegments = 512);

	/** Zoom-aware resolution for an arbitrary arc (transfer / flyby). */
	int32 ArcSegments(
		double SpanRadians,
		double RepresentativeRadiusM,
		double CameraDistanceCm,
		double ViewHeightPx,
		double FieldOfViewDeg,
		double MapScale,
		int32 MinSegments = 24,
		int32 MaxSegments = 384);

	/**
	 * Build the visible part of an unbound conic from a state vector. The
	 * asymptote is clipped by MaxRadiusM (usually the parent SOI).
	 */
	bool SampleHyperbola(
		const FVector& RelPosM,
		const FVector& RelVelMps,
		double ParentGM,
		double MaxRadiusM,
		int32 Segments,
		TArray<FVector>& OutPoints,
		double& OutEccentricity,
		double& OutVInfMps,
		double* OutPeriapsisM = nullptr);

	struct FEscapeExitState
	{
		bool bValid = false;
		double ExitTimeSec = 0.0;
		FVector RelPosM = FVector::ZeroVector;
		FVector RelVelMps = FVector::ZeroVector;
	};

	/**
	 * State and time at which a hyperbolic orbit (e > 1) reaches TargetRadiusM
	 * on its outbound leg. A vessel already at/beyond the radius returns its
	 * state at FromTimeSec. Bound / near-parabolic conics return false.
	 */
	bool EscapeToRadius(
		const FOrbitalElements& Elements,
		double ParentGM,
		double TargetRadiusM,
		double FromTimeSec,
		FEscapeExitState& Out);

	struct FClosestApproach
	{
		bool bValid = false;
		double TimeSec = 0.0;
		double DistanceM = 0.0;
		FVector VesselRelM = FVector::ZeroVector;
		FVector VesselVelMps = FVector::ZeroVector;
		FVector TargetRelM = FVector::ZeroVector;
		FVector TargetVelMps = FVector::ZeroVector;
	};

	/**
	 * Minimum separation between two trajectories around the same central body
	 * over [StartSec, StartSec + HorizonSec]. Works for bound and hyperbolic
	 * conics; unavailable times are skipped.
	 */
	bool ClosestApproach(
		const FOrbitalElements& VesselOrbit,
		const FOrbitalElements& TargetOrbit,
		double CentralGM,
		double StartSec,
		double HorizonSec,
		int32 Samples,
		FClosestApproach& Out);

	/** Suggested search horizon (one period for ellipses, bounded for escapes). */
	double ClosestApproachHorizonSec(
		const FOrbitalElements& VesselOrbit,
		const FOrbitalElements& TargetOrbit,
		double CentralGM,
		double StartSec,
		double MinHorizonSec = 600.0,
		double MaxHorizonSec = 30.0 * 86400.0);

	struct FEncounter
	{
		bool bValid = false;
		/** True when the body-relative trajectory is bound (a capture orbit). */
		bool bCapture = false;
		/** True when the body-relative periapsis is below the surface. */
		bool bImpact = false;
		double TimeSec = 0.0;
		double DistanceM = 0.0;
		double Eccentricity = 0.0;
		double VInfMps = 0.0;
		double PeriapsisRadiusM = 0.0;
		double PeriapsisAltM = 0.0;
		/** Central-frame positions at TimeSec. */
		FVector VesselRelM = FVector::ZeroVector;
		FVector TargetRelM = FVector::ZeroVector;
		/** Encounter-body-relative state and elements at TimeSec. */
		FVector RelPosM = FVector::ZeroVector;
		FVector RelVelMps = FVector::ZeroVector;
		FOrbitalElements RelativeElements;
	};

	/** Convert a solved closest approach into a body-relative encounter, applying the current SOI. */
	bool ClassifyEncounter(const FClosestApproach& Closest, double BodyGM, double BodySurfaceRadiusM,
		double BodySoiRadiusM, FEncounter& Out);

	/**
	 * Detect a flyby or ballistic capture with BodyOrbit around the shared
	 * central body. An encounter exists when the minimum separation lies inside
	 * the body's SOI.
	 */
	bool EncounterWithBody(
		const FOrbitalElements& VesselOrbit,
		const FOrbitalElements& BodyOrbit,
		double CentralGM,
		double StartSec,
		double HorizonSec,
		double BodyGM,
		double BodySurfaceRadiusM,
		double BodySoiRadiusM,
		int32 Samples,
		FEncounter& Out);

	/**
	 * Pick the revolution of an orbit phase time closest to ReferenceTimeSec
	 * so dragging a node across the orbit's 0/period seam stays continuous,
	 * then clamp to [MinTimeSec, MaxTimeSec]. PhaseTimeSec is the orbit time
	 * within one period (e.g. EpochTimeSec + mean anomaly offset).
	 */
	double ClosestOrbitOccurrence(
		double PhaseTimeSec,
		double ReferenceTimeSec,
		double PeriodSec,
		double MinTimeSec,
		double MaxTimeSec);
}
