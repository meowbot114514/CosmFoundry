#pragma once

#include "CoreMinimal.h"
#include "CosmFlightContracts.h"
#include "CosmTransferPlan.h"

/** How a candidate trajectory was produced. */
enum class ECosmTransferCandidateKind : uint8
{
	Hohmann,
	LambertShort,
	LambertLong
};

/** Arrival/capture profile flown by the automatic transfer executor. */
enum class ECosmTransferCaptureMode : uint8
{
	/** Insert into an ellipse at periapsis, then circularize at periapsis. */
	EllipseCircularize = 0,
	/** One burn at periapsis directly into the circular target orbit. */
	DirectCircular = 1,
	/** Capture into the arrival ellipse and stop (no circularization burn). */
	EllipseOnly = 2
};

/** Readiness of one candidate against the vessel's propellant budget. */
enum class ECosmTransferFeasibility : uint8
{
	Ready,
	Tight,
	Insufficient,
	NeedsFix,
	Invalid
};

/** Live search parameters for the transfer planner window. */
struct FCosmTransferSearchOptions
{
	/** Number of departure windows / synodic periods to scan. */
	int32 WindowCount = 3;
	/** Time-of-flight samples around the reference transfer per window. */
	int32 TofSamples = 5;
	bool bIncludeLambert = true;
	bool bIncludeLongWay = true;
	/** Add direct-circular and elliptical-only arrival variants for Lambert arcs. */
	bool bIncludeCaptureVariants = true;
	double TofMinFactor = 0.60;
	double TofMaxFactor = 1.75;
	/** 0 = use the body's stock parking radius. */
	double TargetAltitudeM = 0.0;
	double BudgetReserveFraction = 0.03;
	int32 MaxCandidates = 12;
};

/** One selectable transfer solution shown by the planner window and drawn on the map. */
struct FCosmTransferCandidate
{
	FString Key;
	FString Label;
	FString Source;
	ECosmTransferCandidateKind Kind = ECosmTransferCandidateKind::Hohmann;
	/** Search window index this candidate was found in (0 = first window). */
	int32 WindowIndex = 0;
	TArray<FCosmTransferRouteStep> Route;
	/** Leg plans estimated at the planning epoch. Downstream legs are re-planned on arrival. */
	TArray<FCosmTransferPlan> LegPlans;
	FString RouteSummary;
	FString Summary;
	FString CaptureModeLabel;
	/** Executable arrival profile (matches CaptureModeLabel). */
	ECosmTransferCaptureMode CaptureMode = ECosmTransferCaptureMode::EllipseCircularize;
	double CreatedTimeSec = 0.0;
	double DepartureTimeSec = 0.0;
	double ArrivalTimeSec = 0.0;
	double TimeToWindowSec = 0.0;
	double TransferDurationSec = 0.0;
	double DepartureDeltaVMps = 0.0;
	double CaptureDeltaVMps = 0.0;
	double CircularizeDeltaVMps = 0.0;
	double TotalDeltaVMps = 0.0;
	double AvailableDeltaVMps = 0.0;
	double MarginFraction = 0.0;
	double ArrivalPeriapsisM = 0.0;
	double ArrivalApoapsisM = 0.0;
	double ArrivalEccentricity = 0.0;
	double TargetSurfaceRadiusM = 0.0;
	double TargetSOIRadiusM = 0.0;
	int32 BurnCount = 0;
	ECosmTransferFeasibility Feasibility = ECosmTransferFeasibility::Invalid;
	bool bRecommended = false;
	/** False for estimates the automatic executor cannot fly yet. */
	bool bExecutable = true;
	/** True when the arrival stops in the capture ellipse (no circularize burn). */
	bool bEllipticalArrival = false;
	TArray<FString> Tags;
	TArray<FString> Warnings;
	double Score = 0.0;
	double PlanMS = 0.0;

	// ---- flight contract binding (Phase 0/2) ----
	/** Common-contract plan id; matches Key so selections survive live refreshes. */
	FString PlanId;
	/** Monotonic planner solve version; increases every refresh. */
	uint32 PlanVersion = 1;
	/** Flight state version the candidate was computed from. */
	uint64 SourceStateVersion = 0;
	/** Marked when the source state changed, the last solve failed, or the user must replan. */
	bool bStale = false;

	bool IsFeasible() const
	{
		return Feasibility == ECosmTransferFeasibility::Ready
			|| Feasibility == ECosmTransferFeasibility::Tight;
	}
};

namespace CosmTransferCandidates
{
	/**
	 * A candidate is stale when marked so (failed refresh) or when the vessel's
	 * flight-state version no longer matches the version it was computed from.
	 */
	inline bool IsStale(const FCosmTransferCandidate& Candidate, uint64 CurrentStateVersion)
	{
		if (Candidate.bStale)
		{
			return true;
		}
		return Candidate.SourceStateVersion != 0 && CurrentStateVersion != Candidate.SourceStateVersion;
	}
}
