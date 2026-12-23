#pragma once

#include "CosmTransferPlan.h"
#include "CosmTransferCandidates.h"

class AVessel;
class UCosmOrbitSubsystem;
struct FCosmBodyInfo;
struct FCosmManeuverNode;
struct FOrbitalElements;

namespace CosmTransferPlanner
{
	struct FCosmMissionConic
	{
		bool bValid = false;
		double Eccentricity = 0.0;
		double PeriapsisM = 0.0;
		FVector PeriapsisDir = FVector(1.0, 0.0, 0.0);
		FVector Normal = FVector(0.0, 0.0, 1.0);
	};

	double WrapPositiveAngle(double Angle);
	FString FormatDuration(double Seconds);
	double ParkingRadiusForBody(const FCosmBodyInfo& Body);
	bool EvaluateMissionConic(const FVector& PositionM, const FVector& VelocityMps, double Mu, FCosmMissionConic& Out);
	double TimeToApsisFromElements(const FOrbitalElements& Elements, double Mu, double NowSec, bool bApoapsis);
	double TimeToPeriapsisFromElements(const FOrbitalElements& Elements, double Mu, double NowSec);

	/** Hand-edited nodes stay within the current map arc. A scheduled ephemeris event may be many revolutions away. */
	enum class ENodeTimeRange : uint8 { MapArc, ScheduledEvent };
	bool BuildManeuverNode(const UCosmOrbitSubsystem& Orbit, FCosmManeuverNode& Node,
		const FOrbitalElements& BaseElements, FCosmBodyHandle ParentBody, double Now, double NodeTimeSec,
		ENodeTimeRange Range = ENodeTimeRange::MapArc);
	FString DescribeRoute(const TArray<FCosmTransferRouteStep>& Route, int32 StepIndex);

	bool BuildRoute(const UCosmOrbitSubsystem& Orbit, FCosmBodyHandle Start, FCosmBodyHandle Target,
		TArray<FCosmTransferRouteStep>& OutRoute);
	bool BuildPlan(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmBodyHandle Target,
		FCosmTransferPlan& OutPlan);
	bool BuildLegPlan(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, const FCosmTransferRouteStep& Step,
		FCosmTransferPlan& OutPlan);
	bool OptimizeSiblingWindow(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmTransferPlan& InOut);
	/** Search departure phase on the actual parking orbit and propagate to the moon's SOI boundary. */
	bool OptimizeParentReturn(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmTransferPlan& InOut);

	/**
	 * Generate selectable transfer solutions for the window without mutating the
	 * vessel, clock, route state or maneuver nodes. Each candidate holds a
	 * first-leg plan estimated at the current epoch; subsequent legs are
	 * re-planned when reached during execution.
	 */
	bool GenerateTransferCandidates(
		const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmBodyHandle TargetHandle,
		const FCosmTransferSearchOptions& Options, TArray<FCosmTransferCandidate>& OutCandidates,
		FString* OutError = nullptr, uint64 SourceStateVersion = 0, uint32 PlanVersion = 1);
}
