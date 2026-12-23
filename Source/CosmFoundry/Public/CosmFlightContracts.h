#pragma once

#include "CoreMinimal.h"

/**
 * Flight planning/execution data contracts (Phase 0 of the autonomous flight
 * goal specification, Docs/Design/AUTONOMOUS_FLIGHT_PLANNING_AND_VISUALIZATION_GOALS.md).
 *
 * These are plain value types shared by planners, executors, telemetry and UI.
 * Rules:
 *  - Every spatial vector names its reference frame.
 *  - Every timestamp is universe seconds unless the field name says otherwise.
 *  - Distances are metres, velocities m/s, mass kg, angles radians unless a
 *    field carries a Deg suffix.
 *  - Plans, predictions and execution reports link through state/plan versions.
 */

/** Reference frame identifier for every spatial vector in a flight contract object. */
enum class ECosmVectorsFrame : uint8
{
	/** Scalar/abstract quantity only; never used for a spatial vector. */
	Undefined = 0,
	/** Star-system barycentric inertial frame (CosmCore Universe space), metres. */
	UniverseInertial,
	/** Parent-body centred inertial frame, axes parallel to UniverseInertial, body-relative metres. */
	BodyInertial,
	/** Parent-body rotating surface frame, metres from the body centre. */
	BodyFixed,
	/** Local-vertical local-horizontal at the vessel: X along-track, Y radial (up), Z cross-track. */
	Lvlh,
	/** Vessel body frame: X forward, Y right, Z up. */
	VesselBody,
	/** Maneuver local orbital frame: X prograde, Y orbit normal, Z radial outward. */
	ManeuverLocal
};

/** Data quality/freshness state used by telemetry, predictions and UI badges. */
enum class ECosmDataValidity : uint8
{
	Valid,
	Stale,
	Estimated,
	Missing,
	Invalid
};

/** Flight task type carried by planning requests and task state machines. */
enum class ECosmFlightTaskType : uint8
{
	None = 0,
	OrbitTransfer,
	Ascent,
	Landing,
	Rendezvous,
	Docking,
	Reentry,
	NodeBurn,
	MissionScript,
	Return,
	OrbitAdjust
};

/**
 * Unified task state machine (goal specification section 8).
 * It lives with the data contracts, not only in UI; every transition records
 * its trigger, time, versions, controller state and failure/abort note.
 */
enum class ECosmFlightTaskState : uint8
{
	Idle = 0,
	Configuring,
	Planning,
	PlanningFailed,
	PlanReady,
	Rejected,
	AwaitingConfirmation,
	Executing,
	Paused,
	Aborting,
	Aborted,
	ConstraintViolation,
	Failed,
	Completed
};

/** Orbit state classification for snapshots and predictions. */
enum class ECosmOrbitState : uint8
{
	Unknown = 0,
	BoundElliptic,
	Hyperbolic,
	Parabolic,
	Suborbital,
	Landed,
	Surface
};

/** Lifecycle of a plan candidate. */
enum class ECosmPlanStatus : uint8
{
	Draft = 0,
	Valid,
	PreviewOnly,
	Rejected,
	Stale,
	Executing,
	Completed,
	Failed
};

/** One transition in the unified task state machine. */
struct FCosmTaskTransition
{
	ECosmFlightTaskState From = ECosmFlightTaskState::Idle;
	ECosmFlightTaskState To = ECosmFlightTaskState::Idle;
	/** Universe seconds when the transition happened. */
	double EpochSec = 0.0;
	/** Flight state version the decision was based on. */
	uint64 StateVersion = 0;
	/** Plan version associated with the task at the transition. */
	uint32 PlanVersion = 0;
	/** Why the transition happened (human-readable). */
	FString Trigger;
	/** Operator or system source, e.g. "pilot", "auto", "system". */
	FString Actor;
	/** Short snapshot of the flight state at the transition. */
	FString FlightStateSummary;
	/** Controller ownership/status at the transition. */
	FString ControllerStatus;
	/** Failure or abort note; empty for normal transitions. */
	FString FailureNote;
};

/** Task state machine with a bounded transition log. */
struct FCosmTaskStateMachine
{
	static constexpr int32 MaxHistory = 128;

	ECosmFlightTaskState State = ECosmFlightTaskState::Idle;
	uint64 StateVersion = 0;
	uint32 PlanVersion = 0;
	TArray<FCosmTaskTransition> History;

	void Reset()
	{
		State = ECosmFlightTaskState::Idle;
		StateVersion = 0;
		PlanVersion = 0;
		History.Reset();
	}

	bool CanTransitionTo(ECosmFlightTaskState To) const;

	/**
	 * Try to transition. Illegal transitions leave the machine unchanged and
	 * fill OutError when provided. A successful transition appends a record.
	 */
	bool TransitionTo(ECosmFlightTaskState To, double EpochSec, const FString& Trigger, const FString& Actor,
		const FString& ControllerStatus = FString(), const FString& FailureNote = FString(),
		const FString& FlightStateSummary = FString(), FString* OutError = nullptr);

	const FCosmTaskTransition* LastTransition() const
	{
		return History.IsEmpty() ? nullptr : &History.Last();
	}
};

namespace CosmFlightContracts
{
	inline const TCHAR* ModelVersion()
	{
		return TEXT("cosmfoundry.flight.v1");
	}

	const TCHAR* FrameName(ECosmVectorsFrame Frame);
	const TCHAR* ValidityName(ECosmDataValidity Validity);
	const TCHAR* TaskTypeName(ECosmFlightTaskType Type);
	const TCHAR* TaskStateName(ECosmFlightTaskState State);
	const TCHAR* PlanStatusName(ECosmPlanStatus Status);
	const TCHAR* OrbitStateName(ECosmOrbitState State);

	bool IsTerminalTaskState(ECosmFlightTaskState State);
	bool CanTaskStateTransition(ECosmFlightTaskState From, ECosmFlightTaskState To);

	/** Classify a measured/predicted value from age and origin. */
	ECosmDataValidity ClassifyFreshness(bool bHasData, bool bEstimated, double AgeSec, double StaleAfterSec);

	/** Age of a sample/prediction; negative or non-finite ages are Invalid. */
	double DataAgeSec(double NowSec, double SampleEpochSec);
} // namespace CosmFlightContracts

// ---------------------------------------------------------------------------
// Data objects (goal specification section 9)
// ---------------------------------------------------------------------------

/** Timed flight state snapshot. Position/velocity are in ReferenceFrame (body-relative unless UniverseInertial). */
struct FCosmFlightStateSnapshot
{
	double EpochSec = 0.0;
	FGuid VehicleId;
	FString VehicleName;
	uint64 StateVersion = 0;
	ECosmVectorsFrame ReferenceFrame = ECosmVectorsFrame::BodyInertial;
	FVector PositionM = FVector::ZeroVector;
	FVector VelocityMps = FVector::ZeroVector;
	FQuat Attitude = FQuat::Identity;
	FVector AngularVelocityRadSec = FVector::ZeroVector;
	double MassKg = 0.0;
	double PropellantMassKg = 0.0;
	double ThrustN = 0.0;
	ECosmOrbitState OrbitState = ECosmOrbitState::Unknown;
	ECosmDataValidity Validity = ECosmDataValidity::Missing;
	FString ModelVersion = TEXT("cosmfoundry.flight.v1");
};

/** Constraint definition carried by a planning request. */
struct FCosmConstraintSpec
{
	FString Id;
	double Limit = 0.0;
	FString Unit;
	/** "<=", ">=", "==" or "range". */
	FString Comparison;
};

struct FCosmObjectiveWeight
{
	FString Metric;
	double Weight = 0.0;
};

struct FCosmResourceLimits
{
	/** 0 = not limited. */
	double MaxDeltaVMps = 0.0;
	/** Fraction of delta-v budget kept in reserve, 0..1. */
	double MinReserveFraction = 0.03;
	/** 0 with bHasMaxDuration=false = not limited. */
	double MaxDurationSec = 0.0;
	bool bHasMaxDuration = false;
};

/** Input to a planner run. */
struct FCosmPlanningRequest
{
	FString RequestId;
	ECosmFlightTaskType TaskType = ECosmFlightTaskType::None;
	uint64 StartStateVersion = 0;
	double CreatedEpochSec = 0.0;
	FString TargetDefinition;
	TArray<FCosmConstraintSpec> Constraints;
	TArray<FCosmObjectiveWeight> ObjectiveWeights;
	bool bHasTimeWindow = false;
	double EarliestEpochSec = 0.0;
	double LatestEpochSec = 0.0;
	FCosmResourceLimits ResourceLimits;
};

/** One planned maneuver. DeltaVMps is expressed in Frame (default ManeuverLocal: X prograde, Y normal, Z radial). */
struct FCosmPlanManeuver
{
	FString Label;
	double EpochSec = 0.0;
	FVector DeltaVMps = FVector::ZeroVector;
	ECosmVectorsFrame Frame = ECosmVectorsFrame::ManeuverLocal;
	double EstimatedBurnSec = 0.0;
	FString EngineSelection;
	FString Constraints;
};

struct FCosmResourceEstimate
{
	double DeltaVMps = 0.0;
	double AvailableDeltaVMps = 0.0;
	double PropellantKg = 0.0;
	double DurationSec = 0.0;
	double ReserveFraction = 0.0;
};

struct FCosmConstraintResult
{
	FString Id;
	double Value = 0.0;
	double Limit = 0.0;
	FString Unit;
	bool bSatisfied = true;
	FString Detail;
};

struct FCosmObjectiveMetric
{
	FString Metric;
	double Value = 0.0;
	FString Unit;
};

/**
 * Uncertainty summary. It is only shown/published when IsPublishable() is
 * true: no decorative "3 sigma" or "success probability" without sample count,
 * confidence level, method and model assumption.
 */
struct FCosmUncertaintySummary
{
	bool bEnabled = false;
	int32 SampleCount = 0;
	/** Confidence level in (0, 1], e.g. 0.95. */
	double ConfidenceLevel = 0.0;
	FString Method;
	FString ModelAssumption;
	double PositionSigmaM = 0.0;
	double VelocitySigmaMps = 0.0;

	bool IsPublishable() const
	{
		return bEnabled && SampleCount >= 2 && ConfidenceLevel > 0.0 && ConfidenceLevel <= 1.0
			&& !Method.IsEmpty() && !ModelAssumption.IsEmpty();
	}
};

/** One plan candidate in the common contract (transport candidates adapt into this shape). */
struct FCosmPlanCandidate
{
	FString PlanId;
	uint32 PlanVersion = 0;
	uint64 SourceStateVersion = 0;
	double CreatedAtSec = 0.0;
	ECosmFlightTaskType TaskType = ECosmFlightTaskType::None;
	TArray<FCosmPlanManeuver> ManeuverSequence;
	FString PredictedTrajectoryRef;
	FCosmResourceEstimate ResourceEstimate;
	TArray<FCosmConstraintResult> ConstraintReport;
	TArray<FCosmObjectiveMetric> ObjectiveMetrics;
	FCosmUncertaintySummary Uncertainty;
	ECosmPlanStatus Status = ECosmPlanStatus::Draft;
};

/** Trajectory sample in PredictionResult::Frame. */
struct FCosmTrajectorySample
{
	double EpochSec = 0.0;
	FVector PositionM = FVector::ZeroVector;
	FVector VelocityMps = FVector::ZeroVector;
};

struct FCosmPredictionEvent
{
	double EpochSec = 0.0;
	FString Kind;
	FString Text;
};

struct FCosmConstraintExtremum
{
	FString Id;
	double Value = 0.0;
	double Limit = 0.0;
	FString Unit;
	double EpochSec = 0.0;
	bool bExceeded = false;
};

/** Output of the prediction layer for one plan version. */
struct FCosmPredictionResult
{
	FString PredictionId;
	uint64 SourceStateVersion = 0;
	uint32 PlanVersion = 0;
	FString ModelVersion = TEXT("cosmfoundry.flight.v1");
	double GeneratedAtSec = 0.0;
	double HorizonSec = 0.0;
	ECosmVectorsFrame Frame = ECosmVectorsFrame::BodyInertial;
	TArray<FCosmTrajectorySample> NominalTrajectory;
	FCosmUncertaintySummary Uncertainty;
	TArray<FCosmPredictionEvent> EventPredictions;
	TArray<FCosmConstraintExtremum> ConstraintExtrema;
	ECosmDataValidity Validity = ECosmDataValidity::Missing;

	double AgeSec(double NowSec) const { return CosmFlightContracts::DataAgeSec(NowSec, GeneratedAtSec); }

	bool IsStale(double NowSec, double StaleAfterSec) const
	{
		return AgeSec(NowSec) > FMath::Max(StaleAfterSec, 0.0);
	}
};

struct FCosmExecutionDeviation
{
	FString Id;
	double Planned = 0.0;
	double Actual = 0.0;
	FString Unit;
	double EpochSec = 0.0;
};

struct FCosmExecutionEvent
{
	double EpochSec = 0.0;
	FString Kind;
	FString Text;
	bool bWarning = false;
};

/** Runtime report of the execution layer for a plan version. */
struct FCosmExecutionReport
{
	FString TaskId;
	uint32 PlanVersion = 0;
	ECosmFlightTaskState ExecutionState = ECosmFlightTaskState::Idle;
	int32 CurrentStep = 0;
	uint64 ActualStateVersion = 0;
	FString CommandedControl;
	FString ConstraintStatus;
	TArray<FCosmExecutionDeviation> Deviations;
	TArray<FCosmExecutionEvent> EventLog;
	double UpdatedEpochSec = 0.0;
};

// ---------------------------------------------------------------------------
// Parameter dictionary helpers
// ---------------------------------------------------------------------------

struct FCosmParamDescriptor
{
	FString Id;
	FString DisplayName;
	FString Unit;
	/** Undefined only for scalar/abstract parameters; spatial vectors must name a frame. */
	ECosmVectorsFrame Frame = ECosmVectorsFrame::Undefined;
	FString TimeBase;
	FString ValidityRule;
	FString Source;
};

namespace CosmFlightContracts
{
	/** Data dictionary for externally visible/planned parameters (goal specification section 4). */
	const TArray<FCosmParamDescriptor>& ParameterDictionary();
	const FCosmParamDescriptor* FindParameter(const FString& Id);

	/** Validate that a plan links to its request (state version, task type, version/id present). */
	bool ValidatePlanLink(const FCosmPlanningRequest& Request, const FCosmPlanCandidate& Plan, FString* OutError = nullptr);
	/** Validate that a prediction is bound to the plan's state version and plan version. */
	bool ValidatePredictionLink(const FCosmPlanCandidate& Plan, const FCosmPredictionResult& Prediction, FString* OutError = nullptr);
	/** Validate that an execution report is bound to the plan version and has a task id. */
	bool ValidateExecutionLink(const FCosmPlanCandidate& Plan, const FCosmExecutionReport& Execution, FString* OutError = nullptr);
} // namespace CosmFlightContracts

// ---------------------------------------------------------------------------
// Inline implementations
// ---------------------------------------------------------------------------

inline const TCHAR* CosmFlightContracts::FrameName(ECosmVectorsFrame Frame)
{
	switch (Frame)
	{
	case ECosmVectorsFrame::UniverseInertial: return TEXT("UniverseInertial");
	case ECosmVectorsFrame::BodyInertial: return TEXT("BodyInertial");
	case ECosmVectorsFrame::BodyFixed: return TEXT("BodyFixed");
	case ECosmVectorsFrame::Lvlh: return TEXT("LVLH");
	case ECosmVectorsFrame::VesselBody: return TEXT("VesselBody");
	case ECosmVectorsFrame::ManeuverLocal: return TEXT("ManeuverLocal");
	default: return TEXT("Undefined");
	}
}

inline const TCHAR* CosmFlightContracts::ValidityName(ECosmDataValidity Validity)
{
	switch (Validity)
	{
	case ECosmDataValidity::Valid: return TEXT("VALID");
	case ECosmDataValidity::Stale: return TEXT("STALE");
	case ECosmDataValidity::Estimated: return TEXT("ESTIMATED");
	case ECosmDataValidity::Missing: return TEXT("MISSING");
	case ECosmDataValidity::Invalid: return TEXT("INVALID");
	default: return TEXT("UNKNOWN");
	}
}

inline const TCHAR* CosmFlightContracts::TaskTypeName(ECosmFlightTaskType Type)
{
	switch (Type)
	{
	case ECosmFlightTaskType::OrbitTransfer: return TEXT("ORBIT TRANSFER");
	case ECosmFlightTaskType::Ascent: return TEXT("ASCENT");
	case ECosmFlightTaskType::Landing: return TEXT("LANDING");
	case ECosmFlightTaskType::Rendezvous: return TEXT("RENDEZVOUS");
	case ECosmFlightTaskType::Docking: return TEXT("DOCKING");
	case ECosmFlightTaskType::Reentry: return TEXT("REENTRY");
	case ECosmFlightTaskType::NodeBurn: return TEXT("NODE BURN");
	case ECosmFlightTaskType::MissionScript: return TEXT("MISSION SCRIPT");
	case ECosmFlightTaskType::Return: return TEXT("RETURN");
	case ECosmFlightTaskType::OrbitAdjust: return TEXT("ORBIT ADJUST");
	default: return TEXT("NONE");
	}
}

inline const TCHAR* CosmFlightContracts::TaskStateName(ECosmFlightTaskState State)
{
	switch (State)
	{
	case ECosmFlightTaskState::Idle: return TEXT("Idle");
	case ECosmFlightTaskState::Configuring: return TEXT("Configuring");
	case ECosmFlightTaskState::Planning: return TEXT("Planning");
	case ECosmFlightTaskState::PlanningFailed: return TEXT("PlanningFailed");
	case ECosmFlightTaskState::PlanReady: return TEXT("PlanReady");
	case ECosmFlightTaskState::Rejected: return TEXT("Rejected");
	case ECosmFlightTaskState::AwaitingConfirmation: return TEXT("AwaitingConfirmation");
	case ECosmFlightTaskState::Executing: return TEXT("Executing");
	case ECosmFlightTaskState::Paused: return TEXT("Paused");
	case ECosmFlightTaskState::Aborting: return TEXT("Aborting");
	case ECosmFlightTaskState::Aborted: return TEXT("Aborted");
	case ECosmFlightTaskState::ConstraintViolation: return TEXT("ConstraintViolation");
	case ECosmFlightTaskState::Failed: return TEXT("Failed");
	case ECosmFlightTaskState::Completed: return TEXT("Completed");
	default: return TEXT("Unknown");
	}
}

inline const TCHAR* CosmFlightContracts::PlanStatusName(ECosmPlanStatus Status)
{
	switch (Status)
	{
	case ECosmPlanStatus::Draft: return TEXT("Draft");
	case ECosmPlanStatus::Valid: return TEXT("Valid");
	case ECosmPlanStatus::PreviewOnly: return TEXT("PreviewOnly");
	case ECosmPlanStatus::Rejected: return TEXT("Rejected");
	case ECosmPlanStatus::Stale: return TEXT("Stale");
	case ECosmPlanStatus::Executing: return TEXT("Executing");
	case ECosmPlanStatus::Completed: return TEXT("Completed");
	case ECosmPlanStatus::Failed: return TEXT("Failed");
	default: return TEXT("Unknown");
	}
}

inline const TCHAR* CosmFlightContracts::OrbitStateName(ECosmOrbitState State)
{
	switch (State)
	{
	case ECosmOrbitState::BoundElliptic: return TEXT("BoundElliptic");
	case ECosmOrbitState::Hyperbolic: return TEXT("Hyperbolic");
	case ECosmOrbitState::Parabolic: return TEXT("Parabolic");
	case ECosmOrbitState::Suborbital: return TEXT("Suborbital");
	case ECosmOrbitState::Landed: return TEXT("Landed");
	case ECosmOrbitState::Surface: return TEXT("Surface");
	default: return TEXT("Unknown");
	}
}

inline bool CosmFlightContracts::IsTerminalTaskState(ECosmFlightTaskState State)
{
	return State == ECosmFlightTaskState::Aborted || State == ECosmFlightTaskState::Failed
		|| State == ECosmFlightTaskState::Completed;
}

inline bool CosmFlightContracts::CanTaskStateTransition(ECosmFlightTaskState From, ECosmFlightTaskState To)
{
	if (From == To)
	{
		return false;
	}
	switch (From)
	{
	case ECosmFlightTaskState::Idle:
		return To == ECosmFlightTaskState::Configuring;
	case ECosmFlightTaskState::Configuring:
		return To == ECosmFlightTaskState::Planning || To == ECosmFlightTaskState::Idle;
	case ECosmFlightTaskState::Planning:
		return To == ECosmFlightTaskState::PlanningFailed || To == ECosmFlightTaskState::PlanReady
			|| To == ECosmFlightTaskState::Rejected || To == ECosmFlightTaskState::Idle;
	case ECosmFlightTaskState::PlanningFailed:
		return To == ECosmFlightTaskState::Configuring || To == ECosmFlightTaskState::Planning
			|| To == ECosmFlightTaskState::Idle;
	case ECosmFlightTaskState::PlanReady:
		return To == ECosmFlightTaskState::AwaitingConfirmation || To == ECosmFlightTaskState::Rejected
			|| To == ECosmFlightTaskState::Configuring || To == ECosmFlightTaskState::Planning;
	case ECosmFlightTaskState::Rejected:
		return To == ECosmFlightTaskState::Configuring || To == ECosmFlightTaskState::Idle;
	case ECosmFlightTaskState::AwaitingConfirmation:
		return To == ECosmFlightTaskState::Executing || To == ECosmFlightTaskState::Rejected
			|| To == ECosmFlightTaskState::Configuring || To == ECosmFlightTaskState::Idle;
	case ECosmFlightTaskState::Executing:
		return To == ECosmFlightTaskState::Paused || To == ECosmFlightTaskState::Aborting
			|| To == ECosmFlightTaskState::ConstraintViolation || To == ECosmFlightTaskState::Failed
			|| To == ECosmFlightTaskState::Completed;
	case ECosmFlightTaskState::Paused:
		return To == ECosmFlightTaskState::Executing || To == ECosmFlightTaskState::Aborting
			|| To == ECosmFlightTaskState::Failed;
	case ECosmFlightTaskState::Aborting:
		return To == ECosmFlightTaskState::Aborted;
	case ECosmFlightTaskState::Aborted:
		return To == ECosmFlightTaskState::Configuring || To == ECosmFlightTaskState::Idle;
	case ECosmFlightTaskState::ConstraintViolation:
		return To == ECosmFlightTaskState::Aborting || To == ECosmFlightTaskState::Failed
			|| To == ECosmFlightTaskState::Configuring || To == ECosmFlightTaskState::Idle;
	case ECosmFlightTaskState::Failed:
		return To == ECosmFlightTaskState::Configuring || To == ECosmFlightTaskState::Idle;
	case ECosmFlightTaskState::Completed:
		return To == ECosmFlightTaskState::Configuring || To == ECosmFlightTaskState::Idle;
	default:
		return false;
	}
}

inline bool FCosmTaskStateMachine::CanTransitionTo(ECosmFlightTaskState To) const
{
	return CosmFlightContracts::CanTaskStateTransition(State, To);
}

inline bool FCosmTaskStateMachine::TransitionTo(ECosmFlightTaskState To, double EpochSec, const FString& Trigger,
	const FString& Actor, const FString& ControllerStatus, const FString& FailureNote,
	const FString& FlightStateSummary, FString* OutError)
{
	if (!CanTransitionTo(To))
	{
		if (OutError)
		{
			*OutError = FString::Printf(TEXT("Illegal task transition %s -> %s"),
				CosmFlightContracts::TaskStateName(State), CosmFlightContracts::TaskStateName(To));
		}
		return false;
	}
	FCosmTaskTransition Record;
	Record.From = State;
	Record.To = To;
	Record.EpochSec = EpochSec;
	Record.StateVersion = StateVersion;
	Record.PlanVersion = PlanVersion;
	Record.Trigger = Trigger;
	Record.Actor = Actor;
	Record.FlightStateSummary = FlightStateSummary;
	Record.ControllerStatus = ControllerStatus;
	Record.FailureNote = FailureNote;
	History.Add(MoveTemp(Record));
	if (History.Num() > MaxHistory)
	{
		History.RemoveAt(0, History.Num() - MaxHistory, EAllowShrinking::No);
	}
	State = To;
	return true;
}

inline double CosmFlightContracts::DataAgeSec(double NowSec, double SampleEpochSec)
{
	const double Age = NowSec - SampleEpochSec;
	return (FMath::IsFinite(Age) && Age >= 0.0) ? Age : -1.0;
}

inline ECosmDataValidity CosmFlightContracts::ClassifyFreshness(bool bHasData, bool bEstimated, double AgeSec, double StaleAfterSec)
{
	if (!bHasData)
	{
		return ECosmDataValidity::Missing;
	}
	if (!FMath::IsFinite(AgeSec) || AgeSec < 0.0)
	{
		return ECosmDataValidity::Invalid;
	}
	if (AgeSec > FMath::Max(StaleAfterSec, 0.0))
	{
		return ECosmDataValidity::Stale;
	}
	return bEstimated ? ECosmDataValidity::Estimated : ECosmDataValidity::Valid;
}

inline const TArray<FCosmParamDescriptor>& CosmFlightContracts::ParameterDictionary()
{
	static const TArray<FCosmParamDescriptor> Dictionary = []()
	{
		TArray<FCosmParamDescriptor> D;
		auto Add = [&D](const TCHAR* Id, const TCHAR* Name, const TCHAR* Unit, ECosmVectorsFrame Frame,
			const TCHAR* TimeBase, const TCHAR* Validity, const TCHAR* Source)
		{
			FCosmParamDescriptor P;
			P.Id = Id;
			P.DisplayName = Name;
			P.Unit = Unit;
			P.Frame = Frame;
			P.TimeBase = TimeBase;
			P.ValidityRule = Validity;
			P.Source = Source;
			D.Add(MoveTemp(P));
		};
		Add(TEXT("epoch_sec"), TEXT("Epoch"), TEXT("s"), ECosmVectorsFrame::Undefined,
			TEXT("universe seconds since game epoch"), TEXT("valid while simulation time advances"), TEXT("UCosmTimeSubsystem"));
		Add(TEXT("state_version"), TEXT("State Version"), TEXT("counter"), ECosmVectorsFrame::Undefined,
			TEXT("monotonic per vessel"), TEXT("valid when > 0 and matches plan.SourceStateVersion"), TEXT("FCosmVesselFlightState"));
		Add(TEXT("position_m"), TEXT("Position"), TEXT("m"), ECosmVectorsFrame::BodyInertial,
			TEXT("evaluated at epoch"), TEXT("valid when finite and frame named"), TEXT("AVessel::GetBodyRelativeState"));
		Add(TEXT("velocity_mps"), TEXT("Velocity"), TEXT("m/s"), ECosmVectorsFrame::BodyInertial,
			TEXT("evaluated at epoch"), TEXT("valid when finite and frame named"), TEXT("AVessel::GetBodyRelativeState"));
		Add(TEXT("acceleration_mps2"), TEXT("Acceleration"), TEXT("m/s^2"), ECosmVectorsFrame::BodyInertial,
			TEXT("instantaneous"), TEXT("valid when finite"), TEXT("AVessel telemetry"));
		Add(TEXT("attitude_quaternion"), TEXT("Attitude"), TEXT("unit quaternion"), ECosmVectorsFrame::VesselBody,
			TEXT("instantaneous"), TEXT("valid when normalised"), TEXT("AVessel::GetActorQuat"));
		Add(TEXT("angular_velocity_rad_s"), TEXT("Angular Velocity"), TEXT("rad/s"), ECosmVectorsFrame::VesselBody,
			TEXT("instantaneous"), TEXT("valid when finite"), TEXT("AVessel::GetAngularVelocityLocalRad"));
		Add(TEXT("mass_kg"), TEXT("Mass"), TEXT("kg"), ECosmVectorsFrame::Undefined,
			TEXT("instantaneous"), TEXT("valid when > 0"), TEXT("AVessel::GetWetMassKg"));
		Add(TEXT("propellant_mass_kg"), TEXT("Propellant Mass"), TEXT("kg"), ECosmVectorsFrame::Undefined,
			TEXT("instantaneous"), TEXT("valid when >= 0 and <= mass"), TEXT("AVessel::GetFuelKg"));
		Add(TEXT("thrust_n"), TEXT("Thrust"), TEXT("N"), ECosmVectorsFrame::Undefined,
			TEXT("instantaneous applied thrust"), TEXT("valid when >= 0"), TEXT("AVessel::GetLastAppliedThrustN"));
		Add(TEXT("orbit_a_m"), TEXT("Semi-major Axis"), TEXT("m"), ECosmVectorsFrame::Undefined,
			TEXT("osculating at epoch around central body"), TEXT("valid only with central body and epoch"), TEXT("CosmKepler::StateToElements"));
		Add(TEXT("orbit_e"), TEXT("Eccentricity"), TEXT("ratio"), ECosmVectorsFrame::Undefined,
			TEXT("osculating at epoch"), TEXT("valid when >= 0"), TEXT("CosmKepler::StateToElements"));
		Add(TEXT("orbit_i_deg"), TEXT("Inclination"), TEXT("deg"), ECosmVectorsFrame::Undefined,
			TEXT("osculating at epoch"), TEXT("valid with reference plane named"), TEXT("CosmKepler::StateToElements"));
		Add(TEXT("altitude_m"), TEXT("Altitude"), TEXT("m"), ECosmVectorsFrame::Undefined,
			TEXT("relative to body surface datum at epoch"), TEXT("valid when >= -radius"), TEXT("AVessel telemetry"));
		Add(TEXT("dynamic_pressure_pa"), TEXT("Dynamic Pressure"), TEXT("Pa"), ECosmVectorsFrame::Undefined,
			TEXT("instantaneous"), TEXT("valid in atmosphere and manual mode"), TEXT("AVessel::LastAero"));
		Add(TEXT("heat_flux_wm2"), TEXT("Heat Flux"), TEXT("W/m^2"), ECosmVectorsFrame::Undefined,
			TEXT("instantaneous"), TEXT("valid when >= 0"), TEXT("AVessel::HeatFluxWm2"));
		Add(TEXT("delta_v_mps"), TEXT("Delta-v"), TEXT("m/s"), ECosmVectorsFrame::ManeuverLocal,
			TEXT("planned at engine ignition epoch"), TEXT("valid when executable and within budget"), TEXT("planner candidate"));
		Add(TEXT("ignition_epoch_sec"), TEXT("Ignition Epoch"), TEXT("s"), ECosmVectorsFrame::Undefined,
			TEXT("universe seconds"), TEXT("valid when > 0 and finite"), TEXT("planner candidate"));
		Add(TEXT("burn_time_sec"), TEXT("Burn Duration"), TEXT("s"), ECosmVectorsFrame::Undefined,
			TEXT("duration"), TEXT("valid when > 0"), TEXT("UCosmFlightControlSubsystem::GetNodeBurnTiming"));
		Add(TEXT("relative_position_lvlh_m"), TEXT("Relative Position (LVLH)"), TEXT("m"), ECosmVectorsFrame::Lvlh,
			TEXT("evaluated at epoch"), TEXT("valid when a target vessel exists"), TEXT("telemetry snapshot"));
		Add(TEXT("relative_velocity_lvlh_mps"), TEXT("Relative Velocity (LVLH)"), TEXT("m/s"), ECosmVectorsFrame::Lvlh,
			TEXT("evaluated at epoch"), TEXT("valid when a target vessel exists"), TEXT("telemetry snapshot"));
		return D;
	}();
	return Dictionary;
}

inline const FCosmParamDescriptor* CosmFlightContracts::FindParameter(const FString& Id)
{
	return ParameterDictionary().FindByPredicate([&Id](const FCosmParamDescriptor& P) { return P.Id == Id; });
}

inline bool CosmFlightContracts::ValidatePlanLink(const FCosmPlanningRequest& Request, const FCosmPlanCandidate& Plan, FString* OutError)
{
	auto Fail = [OutError](const FString& Message)
	{
		if (OutError) { *OutError = Message; }
		return false;
	};
	if (Plan.PlanId.IsEmpty()) { return Fail(TEXT("Plan candidate has no plan id")); }
	if (Plan.PlanVersion == 0) { return Fail(TEXT("Plan candidate has plan version 0")); }
	if (Plan.SourceStateVersion == 0 || Request.StartStateVersion == 0
		|| Plan.SourceStateVersion != Request.StartStateVersion)
	{
		return Fail(TEXT("Plan candidate source state version does not match the planning request"));
	}
	if (Plan.TaskType != Request.TaskType)
	{
		return Fail(TEXT("Plan candidate task type does not match the planning request"));
	}
	if (Plan.Status == ECosmPlanStatus::Draft) { return Fail(TEXT("Plan candidate is still a draft")); }
	return true;
}

inline bool CosmFlightContracts::ValidatePredictionLink(const FCosmPlanCandidate& Plan, const FCosmPredictionResult& Prediction, FString* OutError)
{
	auto Fail = [OutError](const FString& Message)
	{
		if (OutError) { *OutError = Message; }
		return false;
	};
	if (Prediction.PredictionId.IsEmpty()) { return Fail(TEXT("Prediction has no prediction id")); }
	if (Prediction.ModelVersion.IsEmpty()) { return Fail(TEXT("Prediction has no model version")); }
	if (Prediction.SourceStateVersion != Plan.SourceStateVersion)
	{
		return Fail(TEXT("Prediction source state version does not match the plan"));
	}
	if (Prediction.PlanVersion == 0 || Prediction.PlanVersion != Plan.PlanVersion)
	{
		return Fail(TEXT("Prediction plan version does not match the plan"));
	}
	if (Prediction.Frame == ECosmVectorsFrame::Undefined)
	{
		return Fail(TEXT("Prediction trajectory frame is undefined"));
	}
	return true;
}

inline bool CosmFlightContracts::ValidateExecutionLink(const FCosmPlanCandidate& Plan, const FCosmExecutionReport& Execution, FString* OutError)
{
	auto Fail = [OutError](const FString& Message)
	{
		if (OutError) { *OutError = Message; }
		return false;
	};
	if (Execution.TaskId.IsEmpty()) { return Fail(TEXT("Execution report has no task id")); }
	if (Execution.PlanVersion == 0 || Execution.PlanVersion != Plan.PlanVersion)
	{
		return Fail(TEXT("Execution report plan version does not match the plan"));
	}
	return true;
}
