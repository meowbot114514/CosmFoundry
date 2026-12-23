// Phase 0 flight contracts: unified task state machine, plan/prediction/
// execution version links, freshness/uncertainty rules and the parameter
// dictionary (Docs/Design/FLIGHT_DATA_CONTRACTS.md).

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmFlightContracts.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContractsStateMachineTest, "CosmFoundry.Contracts.StateMachine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContractsStateMachineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	FCosmTaskStateMachine Machine;
	Machine.StateVersion = 7;
	Machine.PlanVersion = 3;
	TestTrue(TEXT("Fresh machine starts idle"), Machine.State == ECosmFlightTaskState::Idle && Machine.History.IsEmpty());
	TestFalse(TEXT("Idle cannot jump straight to executing"), Machine.CanTransitionTo(ECosmFlightTaskState::Executing));
	FString Error;
	TestFalse(TEXT("Illegal transition is rejected"), Machine.TransitionTo(ECosmFlightTaskState::Executing, 10.0,
		TEXT("skip planning"), TEXT("pilot"), FString(), FString(), FString(), &Error));
	TestTrue(TEXT("Illegal transition leaves state untouched"), Machine.State == ECosmFlightTaskState::Idle && Machine.History.IsEmpty());
	TestTrue(TEXT("Illegal transition explains itself"), Error.Contains(TEXT("Illegal task transition")));
	TestFalse(TEXT("No self transition"), Machine.CanTransitionTo(ECosmFlightTaskState::Idle));

	// Full successful task with a pause/resume and a normal completion.
	const TArray<ECosmFlightTaskState> HappyPath = {
		ECosmFlightTaskState::Configuring, ECosmFlightTaskState::Planning, ECosmFlightTaskState::PlanReady,
		ECosmFlightTaskState::AwaitingConfirmation, ECosmFlightTaskState::Executing, ECosmFlightTaskState::Paused,
		ECosmFlightTaskState::Executing, ECosmFlightTaskState::Completed
	};
	double Epoch = 100.0;
	for (const ECosmFlightTaskState To : HappyPath)
	{
		TestTrue(*FString::Printf(TEXT("Happy path reaches %s"), CosmFlightContracts::TaskStateName(To)),
			Machine.TransitionTo(To, Epoch, TEXT("test step"), TEXT("pilot"), TEXT("controller=auto"), FString(), TEXT("orbit stable")));
		Epoch += 1.0;
	}
	TestEqual(TEXT("Happy path records every transition"), Machine.History.Num(), 8);
	const FCosmTaskTransition& Last = Machine.History.Last();
	TestTrue(TEXT("Transition stores from/to"), Last.From == ECosmFlightTaskState::Executing && Last.To == ECosmFlightTaskState::Completed);
	TestEqual(TEXT("Transition stores epoch"), Last.EpochSec, 107.0);
	TestEqual(TEXT("Transition stores state version"), Last.StateVersion, uint64(7));
	TestEqual(TEXT("Transition stores plan version"), Last.PlanVersion, uint32(3));
	TestEqual(TEXT("Transition stores trigger"), Last.Trigger, FString(TEXT("test step")));
	TestEqual(TEXT("Transition stores actor"), Last.Actor, FString(TEXT("pilot")));
	TestEqual(TEXT("Transition stores controller status"), Last.ControllerStatus, FString(TEXT("controller=auto")));
	TestEqual(TEXT("Transition stores flight state summary"), Last.FlightStateSummary, FString(TEXT("orbit stable")));
	TestTrue(TEXT("Completed is terminal"), CosmFlightContracts::IsTerminalTaskState(ECosmFlightTaskState::Completed));
	TestTrue(TEXT("Aborted and Failed are terminal"), CosmFlightContracts::IsTerminalTaskState(ECosmFlightTaskState::Aborted)
		&& CosmFlightContracts::IsTerminalTaskState(ECosmFlightTaskState::Failed));
	TestFalse(TEXT("Executing is not terminal"), CosmFlightContracts::IsTerminalTaskState(ECosmFlightTaskState::Executing));
	TestFalse(TEXT("Completed cannot jump to executing"), Machine.CanTransitionTo(ECosmFlightTaskState::Executing));

	// Replanning and failure branches.
	TestTrue(TEXT("Replan starts from terminal"), Machine.TransitionTo(ECosmFlightTaskState::Configuring, 200.0,
		TEXT("new target"), TEXT("pilot")));
	TestTrue(TEXT("Start planning"), Machine.TransitionTo(ECosmFlightTaskState::Planning, 201.0, TEXT("solve"), TEXT("auto")));
	TestTrue(TEXT("Planning failure is a state"), Machine.TransitionTo(ECosmFlightTaskState::PlanningFailed, 202.0,
		TEXT("solver failed"), TEXT("auto"), FString(), TEXT("no candidate within budget")));
	TestEqual(TEXT("Failure note recorded"), Machine.LastTransition()->FailureNote, FString(TEXT("no candidate within budget")));
	TestTrue(TEXT("Retry planning"), Machine.TransitionTo(ECosmFlightTaskState::Planning, 203.0, TEXT("retry"), TEXT("pilot")));
	TestTrue(TEXT("Plan ready"), Machine.TransitionTo(ECosmFlightTaskState::PlanReady, 204.0, TEXT("plan"), TEXT("auto")));
	TestTrue(TEXT("Reject plan"), Machine.TransitionTo(ECosmFlightTaskState::Rejected, 205.0, TEXT("user rejects"), TEXT("pilot")));
	TestTrue(TEXT("Rejected returns to idle"), Machine.TransitionTo(ECosmFlightTaskState::Idle, 206.0, TEXT("clear"), TEXT("pilot")));

	// Constraint violation and abort path.
	TestTrue(TEXT("Begin aborted task"), Machine.TransitionTo(ECosmFlightTaskState::Configuring, 300.0, TEXT("start"), TEXT("pilot")));
	TestTrue(TEXT("Plan quick task"), Machine.TransitionTo(ECosmFlightTaskState::Planning, 300.1, TEXT("plan"), TEXT("auto")));
	TestTrue(TEXT("Plan accepted"), Machine.TransitionTo(ECosmFlightTaskState::PlanReady, 300.2, TEXT("ready"), TEXT("auto")));
	TestTrue(TEXT("Confirm"), Machine.TransitionTo(ECosmFlightTaskState::AwaitingConfirmation, 300.3, TEXT("confirm"), TEXT("pilot")));
	TestTrue(TEXT("Execute"), Machine.TransitionTo(ECosmFlightTaskState::Executing, 300.4, TEXT("go"), TEXT("pilot")));
	TestTrue(TEXT("Constraint violation interrupts execution"), Machine.TransitionTo(ECosmFlightTaskState::ConstraintViolation, 301.0,
		TEXT("maxQ exceeded"), TEXT("system"), FString(), TEXT("q 45 kPa > 42 kPa")));
	TestFalse(TEXT("Constraint violation cannot silently resume"), Machine.CanTransitionTo(ECosmFlightTaskState::Executing));
	TestTrue(TEXT("Constraint violation aborts"), Machine.TransitionTo(ECosmFlightTaskState::Aborting, 302.0, TEXT("abort"), TEXT("auto")));
	TestTrue(TEXT("Abort completes"), Machine.TransitionTo(ECosmFlightTaskState::Aborted, 303.0, TEXT("stopped"), TEXT("auto")));

	// History is bounded.
	for (int32 Cycle = 0; Cycle < 100; ++Cycle)
	{
		Machine.TransitionTo(ECosmFlightTaskState::Configuring, 400.0 + Cycle, TEXT("cycle"), TEXT("test"));
		Machine.TransitionTo(ECosmFlightTaskState::Idle, 400.5 + Cycle, TEXT("cycle"), TEXT("test"));
	}
	TestTrue(TEXT("History stays bounded"), Machine.History.Num() <= FCosmTaskStateMachine::MaxHistory);
	TestTrue(TEXT("Latest transition survives trimming"), Machine.LastTransition() && Machine.LastTransition()->To == ECosmFlightTaskState::Idle);

	// Reset clears state and history.
	Machine.Reset();
	TestTrue(TEXT("Reset returns to idle"), Machine.State == ECosmFlightTaskState::Idle && Machine.History.IsEmpty()
		&& Machine.PlanVersion == 0 && Machine.StateVersion == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContractsLinksTest, "CosmFoundry.Contracts.Links",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContractsLinksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	FCosmPlanningRequest Request;
	Request.RequestId = TEXT("req-1");
	Request.TaskType = ECosmFlightTaskType::OrbitTransfer;
	Request.StartStateVersion = 42;
	Request.CreatedEpochSec = 1000.0;
	Request.TargetDefinition = TEXT("Dustmoon low orbit");
	Request.Constraints.Add({ TEXT("max_q"), 42000.0, TEXT("Pa"), TEXT("<=") });
	Request.ObjectiveWeights.Add({ TEXT("delta_v"), 0.7 });
	Request.ObjectiveWeights.Add({ TEXT("time"), 0.3 });

	FCosmPlanCandidate Plan;
	Plan.PlanId = TEXT("plan-1");
	Plan.PlanVersion = 2;
	Plan.SourceStateVersion = 42;
	Plan.CreatedAtSec = 1001.0;
	Plan.TaskType = ECosmFlightTaskType::OrbitTransfer;
	Plan.Status = ECosmPlanStatus::Valid;
	FString Error;
	TestTrue(TEXT("Valid plan links to request"), CosmFlightContracts::ValidatePlanLink(Request, Plan, &Error));
	TestTrue(TEXT("No error on valid link"), Error.IsEmpty());

	FCosmPlanCandidate Bad = Plan;
	Bad.SourceStateVersion = 41;
	TestFalse(TEXT("Stale source state version is rejected"), CosmFlightContracts::ValidatePlanLink(Request, Bad, &Error));
	TestTrue(TEXT("Source mismatch explains itself"), Error.Contains(TEXT("state version")));
	Bad = Plan;
	Bad.TaskType = ECosmFlightTaskType::Ascent;
	TestFalse(TEXT("Task mismatch is rejected"), CosmFlightContracts::ValidatePlanLink(Request, Bad, &Error));
	Bad = Plan;
	Bad.PlanVersion = 0;
	TestFalse(TEXT("Plan version 0 is rejected"), CosmFlightContracts::ValidatePlanLink(Request, Bad, &Error));
	Bad = Plan;
	Bad.PlanId.Reset();
	TestFalse(TEXT("Empty plan id is rejected"), CosmFlightContracts::ValidatePlanLink(Request, Bad, &Error));
	Bad = Plan;
	Bad.Status = ECosmPlanStatus::Draft;
	TestFalse(TEXT("Draft candidate cannot be executed"), CosmFlightContracts::ValidatePlanLink(Request, Bad, &Error));

	FCosmPredictionResult Prediction;
	Prediction.PredictionId = TEXT("pred-1");
	Prediction.SourceStateVersion = Plan.SourceStateVersion;
	Prediction.PlanVersion = Plan.PlanVersion;
	Prediction.ModelVersion = CosmFlightContracts::ModelVersion();
	Prediction.GeneratedAtSec = 1002.0;
	Prediction.HorizonSec = 3600.0;
	Prediction.Frame = ECosmVectorsFrame::BodyInertial;
	Prediction.NominalTrajectory.Add({ 1002.0, FVector(1.0e6, 0.0, 0.0), FVector(0.0, 3000.0, 0.0) });
	Prediction.EventPredictions.Add({ 4602.0, TEXT("ARRIVAL"), TEXT("Dustmoon SOI") });
	Prediction.ConstraintExtrema.Add({ TEXT("max_q"), 19300.0, 42000.0, TEXT("Pa"), 1120.0, false });
	Prediction.Validity = ECosmDataValidity::Valid;
	TestTrue(TEXT("Valid prediction links to plan"), CosmFlightContracts::ValidatePredictionLink(Plan, Prediction, &Error));

	FCosmPredictionResult BadPrediction = Prediction;
	BadPrediction.PlanVersion = 1;
	TestFalse(TEXT("Prediction with old plan version is rejected"), CosmFlightContracts::ValidatePredictionLink(Plan, BadPrediction, &Error));
	BadPrediction = Prediction;
	BadPrediction.SourceStateVersion = 43;
	TestFalse(TEXT("Prediction with wrong state version is rejected"), CosmFlightContracts::ValidatePredictionLink(Plan, BadPrediction, &Error));
	BadPrediction = Prediction;
	BadPrediction.Frame = ECosmVectorsFrame::Undefined;
	TestFalse(TEXT("Prediction without a frame is rejected"), CosmFlightContracts::ValidatePredictionLink(Plan, BadPrediction, &Error));
	BadPrediction = Prediction;
	BadPrediction.ModelVersion.Reset();
	TestFalse(TEXT("Prediction without model version is rejected"), CosmFlightContracts::ValidatePredictionLink(Plan, BadPrediction, &Error));

	TestEqual(TEXT("Fresh prediction age"), Prediction.AgeSec(1002.5), 0.5);
	TestFalse(TEXT("Fresh prediction is not stale"), Prediction.IsStale(1002.5, 5.0));
	TestTrue(TEXT("Old prediction is stale"), Prediction.IsStale(1010.0, 5.0));

	FCosmExecutionReport Execution;
	Execution.TaskId = TEXT("task-1");
	Execution.PlanVersion = Plan.PlanVersion;
	Execution.ExecutionState = ECosmFlightTaskState::Executing;
	Execution.CurrentStep = 1;
	Execution.ActualStateVersion = 43;
	Execution.CommandedControl = TEXT("throttle=1 node=PRO");
	Execution.Deviations.Add({ TEXT("delta_v_mps"), 1000.0, 1002.5, TEXT("m/s"), 1500.0 });
	Execution.EventLog.Add({ 1500.0, TEXT("IGNITION"), TEXT("node burn started"), false });
	Execution.UpdatedEpochSec = 1500.0;
	TestTrue(TEXT("Execution report links to plan version"), CosmFlightContracts::ValidateExecutionLink(Plan, Execution, &Error));
	FCosmExecutionReport BadExecution = Execution;
	BadExecution.PlanVersion = 3;
	TestFalse(TEXT("Execution report with wrong plan version is rejected"), CosmFlightContracts::ValidateExecutionLink(Plan, BadExecution, &Error));
	BadExecution = Execution;
	BadExecution.TaskId.Reset();
	TestFalse(TEXT("Execution report without task id is rejected"), CosmFlightContracts::ValidateExecutionLink(Plan, BadExecution, &Error));

	// Uncertainty cannot be published without sample count, confidence, method and model assumption.
	FCosmUncertaintySummary Uncertainty;
	TestFalse(TEXT("Default uncertainty is not publishable"), Uncertainty.IsPublishable());
	Uncertainty.bEnabled = true;
	Uncertainty.SampleCount = 1;
	Uncertainty.ConfidenceLevel = 0.95;
	Uncertainty.Method = TEXT("Monte Carlo");
	Uncertainty.ModelAssumption = TEXT("two-body + burn dispersion");
	TestFalse(TEXT("Single sample is not publishable"), Uncertainty.IsPublishable());
	Uncertainty.SampleCount = 128;
	TestTrue(TEXT("Complete uncertainty summary is publishable"), Uncertainty.IsPublishable());
	Uncertainty.ConfidenceLevel = 0.0;
	TestFalse(TEXT("Missing confidence level is rejected"), Uncertainty.IsPublishable());
	Uncertainty.ConfidenceLevel = 0.95;
	Uncertainty.ModelAssumption.Reset();
	TestFalse(TEXT("Missing model assumption is rejected"), Uncertainty.IsPublishable());

	// Freshness classification.
	TestTrue(TEXT("Missing data"), CosmFlightContracts::ClassifyFreshness(false, false, 0.0, 1.0) == ECosmDataValidity::Missing);
	TestTrue(TEXT("Negative age is invalid"), CosmFlightContracts::ClassifyFreshness(true, false, -1.0, 1.0) == ECosmDataValidity::Invalid);
	TestTrue(TEXT("Fresh data is valid"), CosmFlightContracts::ClassifyFreshness(true, false, 0.2, 1.0) == ECosmDataValidity::Valid);
	TestTrue(TEXT("Fresh estimate keeps estimate flag"), CosmFlightContracts::ClassifyFreshness(true, true, 0.2, 1.0) == ECosmDataValidity::Estimated);
	TestTrue(TEXT("Old data is stale"), CosmFlightContracts::ClassifyFreshness(true, false, 1.5, 1.0) == ECosmDataValidity::Stale);
	TestEqual(TEXT("Data age"), CosmFlightContracts::DataAgeSec(10.0, 7.5), 2.5);
	TestEqual(TEXT("Negative data age is rejected"), CosmFlightContracts::DataAgeSec(10.0, 11.0), -1.0);

	FCosmFlightStateSnapshot Snapshot;
	TestTrue(TEXT("Snapshot names the model version"), Snapshot.ModelVersion == CosmFlightContracts::ModelVersion());
	TestTrue(TEXT("Snapshot defaults to missing validity"), Snapshot.Validity == ECosmDataValidity::Missing);
	TestTrue(TEXT("Snapshot names its reference frame"), Snapshot.ReferenceFrame != ECosmVectorsFrame::Undefined);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContractsDictionaryTest, "CosmFoundry.Contracts.Dictionary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContractsDictionaryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const TArray<FCosmParamDescriptor>& Dictionary = CosmFlightContracts::ParameterDictionary();
	TestTrue(TEXT("Dictionary covers the core flight parameters"), Dictionary.Num() >= 18);
	TArray<FString> Seen;
	for (const FCosmParamDescriptor& P : Dictionary)
	{
		TestFalse(*FString::Printf(TEXT("Parameter %s has an id"), *P.Id), P.Id.IsEmpty());
		TestFalse(*FString::Printf(TEXT("Parameter %s has a display name"), *P.Id), P.DisplayName.IsEmpty());
		TestFalse(*FString::Printf(TEXT("Parameter %s has a unit"), *P.Id), P.Unit.IsEmpty());
		TestFalse(*FString::Printf(TEXT("Parameter %s has a time base"), *P.Id), P.TimeBase.IsEmpty());
		TestFalse(*FString::Printf(TEXT("Parameter %s has a validity rule"), *P.Id), P.ValidityRule.IsEmpty());
		TestFalse(*FString::Printf(TEXT("Parameter %s has a source"), *P.Id), P.Source.IsEmpty());
		TestFalse(*FString::Printf(TEXT("Parameter %s id is unique"), *P.Id), Seen.Contains(P.Id));
		Seen.Add(P.Id);
	}

	const FCosmParamDescriptor* Position = CosmFlightContracts::FindParameter(TEXT("position_m"));
	const FCosmParamDescriptor* Velocity = CosmFlightContracts::FindParameter(TEXT("velocity_mps"));
	const FCosmParamDescriptor* DeltaV = CosmFlightContracts::FindParameter(TEXT("delta_v_mps"));
	const FCosmParamDescriptor* RelPos = CosmFlightContracts::FindParameter(TEXT("relative_position_lvlh_m"));
	const FCosmParamDescriptor* Mass = CosmFlightContracts::FindParameter(TEXT("mass_kg"));
	if (!TestNotNull(TEXT("position parameter exists"), Position)
		|| !TestNotNull(TEXT("velocity parameter exists"), Velocity)
		|| !TestNotNull(TEXT("delta-v parameter exists"), DeltaV)
		|| !TestNotNull(TEXT("relative position parameter exists"), RelPos)
		|| !TestNotNull(TEXT("mass parameter exists"), Mass))
	{
		return true;
	}
	TestTrue(TEXT("Position is body-inertial metres"), Position->Unit == TEXT("m") && Position->Frame == ECosmVectorsFrame::BodyInertial);
	TestTrue(TEXT("Velocity is body-inertial m/s"), Velocity->Unit == TEXT("m/s") && Velocity->Frame == ECosmVectorsFrame::BodyInertial);
	TestTrue(TEXT("Delta-v names the maneuver local frame"), DeltaV->Frame == ECosmVectorsFrame::ManeuverLocal);
	TestTrue(TEXT("Relative position names LVLH"), RelPos->Frame == ECosmVectorsFrame::Lvlh && RelPos->Unit == TEXT("m"));
	TestTrue(TEXT("Mass is a scalar (undefined frame)"), Mass->Frame == ECosmVectorsFrame::Undefined && Mass->Unit == TEXT("kg"));
	TestTrue(TEXT("Unknown parameter returns null"), CosmFlightContracts::FindParameter(TEXT("not_a_parameter")) == nullptr);

	// Every spatial parameter must name a frame (unspecified frames are forbidden).
	const TArray<FString> SpatialIds = { TEXT("position_m"), TEXT("velocity_mps"), TEXT("acceleration_mps2"),
		TEXT("attitude_quaternion"), TEXT("angular_velocity_rad_s"), TEXT("delta_v_mps"),
		TEXT("relative_position_lvlh_m"), TEXT("relative_velocity_lvlh_mps") };
	for (const FString& Id : SpatialIds)
	{
		const FCosmParamDescriptor* P = CosmFlightContracts::FindParameter(Id);
		TestTrue(*FString::Printf(TEXT("Spatial parameter %s names its frame"), *Id),
			P && P->Frame != ECosmVectorsFrame::Undefined);
	}

	// Frame/state names are stable and non-empty for UI and logs.
	TestEqual(TEXT("Body inertial frame name"), FString(CosmFlightContracts::FrameName(ECosmVectorsFrame::BodyInertial)), FString(TEXT("BodyInertial")));
	TestEqual(TEXT("LVLH frame name"), FString(CosmFlightContracts::FrameName(ECosmVectorsFrame::Lvlh)), FString(TEXT("LVLH")));
	TestEqual(TEXT("Stale validity name"), FString(CosmFlightContracts::ValidityName(ECosmDataValidity::Stale)), FString(TEXT("STALE")));
	TestEqual(TEXT("Awaiting confirmation state name"), FString(CosmFlightContracts::TaskStateName(ECosmFlightTaskState::AwaitingConfirmation)),
		FString(TEXT("AwaitingConfirmation")));
	TestEqual(TEXT("Orbit transfer task name"), FString(CosmFlightContracts::TaskTypeName(ECosmFlightTaskType::OrbitTransfer)), FString(TEXT("ORBIT TRANSFER")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
