#include "CosmMissionScript.h"

#include "CosmCheats.h"
#include "CosmCommandAuthority.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmFlightRecorderSubsystem.h"
#include "CosmOrbitOperation.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Misc/DefaultValueHelper.h"

namespace
{
	bool ReadStep(const TArray<FString>& Words, const TMap<FName, FCosmBodyHandle>& Bodies, FCosmMissionStep& Out)
	{
		const FString Verb = Words[0].ToUpper();
		if (Verb == TEXT("STAGE") && Words.Num() == 1) { Out.Action = ECosmMissionAction::Stage; return true; }
		if (Words.Num() != 2) { return false; }
		const FString& Argument = Words[1];
		if (Verb == TEXT("TRANSFER"))
		{
			Out.Action = ECosmMissionAction::Transfer;
			Out.Body = FName(*Argument);
			return Bodies.Contains(Out.Body);
		}
		if (Verb == TEXT("CIRCULARIZE"))
		{
			if (Argument.Equals(TEXT("AP"), ESearchCase::IgnoreCase)) { Out.Action = ECosmMissionAction::CircularizeAp; return true; }
			if (Argument.Equals(TEXT("PE"), ESearchCase::IgnoreCase)) { Out.Action = ECosmMissionAction::CircularizePe; return true; }
			return false;
		}
		if (Verb == TEXT("RECORD"))
		{
			Out.Action = ECosmMissionAction::Record;
			if (Argument.Equals(TEXT("ON"), ESearchCase::IgnoreCase)) { Out.Value = 1.0; return true; }
			return Argument.Equals(TEXT("OFF"), ESearchCase::IgnoreCase);
		}
		double Value;
		if (!FDefaultValueHelper::ParseDouble(Argument, Value) || !FMath::IsFinite(Value) || Value < 0.0) { return false; }
		Out.Value = Value;
		if (Verb == TEXT("WAIT")) { Out.Action = ECosmMissionAction::Wait; return true; }
		if (Verb == TEXT("INCLINATION")) { Out.Action = ECosmMissionAction::Inclination; return Value <= 180.0; }
		if (Verb == TEXT("APOAPSIS") || Verb == TEXT("PERIAPSIS"))
		{
			Out.Action = Verb == TEXT("APOAPSIS") ? ECosmMissionAction::Apoapsis : ECosmMissionAction::Periapsis;
			Out.Value *= 1000.0;
			return FMath::IsFinite(Out.Value);
		}
		return false;
	}

	ECosmOrbitOperation OrbitOperation(ECosmMissionAction Action)
	{
		switch (Action)
		{
		case ECosmMissionAction::CircularizeAp: return ECosmOrbitOperation::CircularizeAtApoapsis;
		case ECosmMissionAction::CircularizePe: return ECosmOrbitOperation::CircularizeAtPeriapsis;
		case ECosmMissionAction::Apoapsis: return ECosmOrbitOperation::SetApoapsis;
		case ECosmMissionAction::Periapsis: return ECosmOrbitOperation::SetPeriapsis;
		default: check(Action == ECosmMissionAction::Inclination); return ECosmOrbitOperation::SetInclination;
		}
	}

	TMap<FName, FCosmBodyHandle> BodyTable(const UWorld& World)
	{
		TArray<FCosmBodyInfo> All;
		World.GetSubsystem<UCosmOrbitSubsystem>()->GetAllBodies(All);
		TMap<FName, FCosmBodyHandle> Bodies;
		for (const FCosmBodyInfo& Body : All) { Bodies.Add(Body.Name, Body.Handle); }
		return Bodies;
	}
}

bool FCosmMissionScript::Bind(const TMap<FName, FCosmBodyHandle>& Bodies, FString& Error)
{
	Steps.Reset();
	if (Source.Len() > 8192) { Error = TEXT("Script exceeds 8192 characters"); return false; }
	TArray<FString> Lines;
	Source.ParseIntoArrayLines(Lines, false);
	for (int32 Line = 0; Line < Lines.Num(); ++Line)
	{
		FString& Text = Lines[Line];
		int32 Comment;
		if (Text.FindChar('#', Comment)) { Text.LeftInline(Comment); }
		TArray<FString> Words;
		Text.ParseIntoArrayWS(Words);
		if (Words.IsEmpty()) { continue; }
		FCosmMissionStep Step;
		Step.Line = Line + 1;
		if (Steps.Num() >= 64 || !ReadStep(Words, Bodies, Step))
		{
			Error = FString::Printf(TEXT("Line %d: invalid instruction, argument or body (64 steps maximum)"), Step.Line);
			return false;
		}
		Steps.Add(Step);
	}
	const bool bValidIndex = Phase == ECosmMissionPhase::Complete ? Index == Steps.Num() : Steps.IsValidIndex(Index);
	if (Steps.IsEmpty() || !bValidIndex || Phase > ECosmMissionPhase::Cancelled || !FMath::IsFinite(ResumeTimeSec) || ResumeTimeSec < 0.0)
	{
		Error = TEXT("Empty script or invalid script progress");
		return false;
	}
	if (Steps.IsValidIndex(Index))
	{
		const ECosmMissionAction A = Steps[Index].Action;
		if ((Phase == ECosmMissionPhase::Waiting && A != ECosmMissionAction::Wait)
			|| (Phase == ECosmMissionPhase::Transferring && A != ECosmMissionAction::Transfer)
			|| (Phase == ECosmMissionPhase::Burning && (A < ECosmMissionAction::CircularizeAp || A > ECosmMissionAction::Inclination)))
		{
			Error = TEXT("Saved script phase does not match the instruction");
			return false;
		}
	}
	return true;
}

FString FCosmMissionScript::Describe() const
{
	if (Phase == ECosmMissionPhase::Complete) { return FString::Printf(TEXT("Complete · %d steps"), Steps.Num()); }
	const int32 Line = Steps.IsValidIndex(Index) ? Steps[Index].Line : 0;
	switch (Phase)
	{
	case ECosmMissionPhase::Waiting: return FString::Printf(TEXT("Line %d · waiting until UT %.1f s"), Line, ResumeTimeSec);
	case ECosmMissionPhase::Burning: return FString::Printf(TEXT("Line %d · executing maneuver"), Line);
	case ECosmMissionPhase::Transferring: return FString::Printf(TEXT("Line %d · transferring to %s"), Line, *Steps[Index].Body.ToString());
	case ECosmMissionPhase::Failed: return FString::Printf(TEXT("Line %d failed · %s"), Line, *Reason);
	case ECosmMissionPhase::Cancelled: return FString::Printf(TEXT("Stopped at line %d"), Line);
	default: return FString::Printf(TEXT("Line %d · ready"), Line);
	}
}

bool UCosmFlightControlSubsystem::StartMissionScript(AVessel& Vessel, const FString& Text, FString& Error)
{
	if (!CosmCommandAuthority::CanCommand(Vessel)) { Error = TEXT("No command link"); return false; }
	const FCosmVesselFlightState& S = ReadState(&Vessel);
	if (S.HasRunningScript() || S.HasGuidanceTask() || S.bNodeBurnActive || S.bAutoTransferActive || S.bWarpToTargetActive ||
		S.ActiveManeuverNode.bValid || S.CompletedBurn || S.bMissionMoonEnroute || S.bMissionReturnEnroute)
	{
		Error = TEXT("Finish or clear the current flight program before starting a script");
		return false;
	}
	FCosmMissionScript Script;
	Script.Source = Text;
	if (!Script.Bind(BodyTable(*GetWorld()), Error)) { return false; }
	EditState(&Vessel).Mission = MoveTemp(Script);
	return true;
}

void UCosmFlightControlSubsystem::EndMission(AVessel& Vessel, FCosmVesselFlightState& S, ECosmMissionPhase Phase, const FString& Reason)
{
	const ECosmMissionPhase Previous = S.Mission->Phase;
	S.Mission->Phase = Phase;
	S.Mission->Reason = Reason;
	if (Previous == ECosmMissionPhase::Transferring && S.bAutoTransferActive) { CancelAutoTransfer(Vessel); }
	if (Previous == ECosmMissionPhase::Burning || Previous == ECosmMissionPhase::Transferring)
	{
		CancelNodeBurn(&Vessel, true);
		Vessel.SetSasNodeTarget(FVector::ZeroVector, false);
		S.ActiveManeuverNode = {};
		S.ManeuverNodeChain.Reset();
		S.SelectedManeuverStage = 0;
		S.bNodeBaseOverride = false;
	}
}

void UCosmFlightControlSubsystem::CancelMissionScript(AVessel& Vessel)
{
	if (FCosmVesselFlightState* S = States.Find(&Vessel); S && S->HasRunningScript())
	{
		EndMission(Vessel, *S, ECosmMissionPhase::Cancelled, {});
		RefreshWarpCap();
	}
}

void UCosmFlightControlSubsystem::AdvanceMission(AVessel& Vessel, FCosmVesselFlightState& S, double NowSec)
{
	FCosmMissionScript& M = S.Mission.GetValue();
	const FCosmMissionStep& Step = M.Steps[M.Index];
	auto Next = [&M]()
	{
		++M.Index;
		M.Phase = M.Index == M.Steps.Num() ? ECosmMissionPhase::Complete : ECosmMissionPhase::Ready;
	};
	auto Fail = [&](const FString& Why) { EndMission(Vessel, S, ECosmMissionPhase::Failed, Why); };
	switch (M.Phase)
	{
	case ECosmMissionPhase::Waiting:
		if (NowSec >= M.ResumeTimeSec) { Next(); }
		return;
	case ECosmMissionPhase::Burning:
		if (S.CompletedBurn)
		{
			if (!S.CompletedBurn->Error.IsEmpty()) { const FString Error = S.CompletedBurn->Error; Fail(Error); return; }
			S.CompletedBurn.Reset();
			S.ActiveManeuverNode = {};
			Vessel.SetSasNodeTarget(FVector::ZeroVector, false);
			Next();
		}
		else if (!S.bNodeBurnActive) { Fail(TEXT("Maneuver interrupted")); }
		else if (!CosmCheats::bInfiniteFuel && Vessel.GetCurrentStageFuelKg() <= 0.0) { Fail(TEXT("Active stage has no propellant")); }
		return;
	case ECosmMissionPhase::Transferring:
		if (!S.bAutoTransferActive)
		{
			FOrbitalElements Elements;
			FCosmBodyHandle Parent;
			FCosmBodyInfo Body;
			if (S.AutoTransferTarget.IsValid() && S.ActiveRouteStep == S.ActiveRoute.Num() && Vessel.GetOrbitElements(Elements, Parent)
				&& Elements.SemiMajorAxisM > 0.0 && GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Parent, Body) && Body.Name == Step.Body)
			{
				Next();
			}
			else { Fail(TEXT("Transfer ended before target capture")); }
		}
		return;
	default: break;
	}

	switch (Step.Action)
	{
	case ECosmMissionAction::Wait:
		M.ResumeTimeSec = NowSec + Step.Value;
		if (!FMath::IsFinite(M.ResumeTimeSec)) { Fail(TEXT("Wait exceeds the clock range")); return; }
		M.Phase = ECosmMissionPhase::Waiting;
		return;
	case ECosmMissionAction::Record:
		if (!GetWorld()->GetSubsystem<UCosmFlightRecorderSubsystem>()->SetRecording(Vessel, Step.Value != 0.0)) { Fail(TEXT("Vessel state unavailable for recording")); return; }
		Next();
		return;
	case ECosmMissionAction::Stage:
	{
		const int32 Before = Vessel.GetCurrentStage();
		Vessel.StageVessel();
		if (Vessel.GetCurrentStage() == Before) { Fail(TEXT("No releasable stage")); return; }
		Next();
		return;
	}
	case ECosmMissionAction::Transfer:
	{
		M.Phase = ECosmMissionPhase::Transferring;
		StartAutoTransfer(Vessel, BodyTable(*GetWorld()).FindRef(Step.Body), ECosmFlightCommandSource::Script);
		if (!S.bAutoTransferActive) { Fail(TEXT("Transfer planner could not start the requested route")); }
		return;
	}
	default:
	{
		FString Error;
		if (!QueueOrbitOperation(Vessel, OrbitOperation(Step.Action), Step.Value, Error, ECosmFlightCommandSource::Script)) { Fail(Error); return; }
		M.Phase = ECosmMissionPhase::Burning;
		double BurnSeconds;
		if (!BeginNodeBurn(Vessel, S.ActiveManeuverNode, true, false, {}, BurnSeconds, Error, ECosmFlightCommandSource::Script)) { Fail(Error); }
		return;
	}
	}
}
