#include "CosmObjectives.h"
#include "Dom/JsonObject.h"
#include "Misc/Crc.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace CosmObjectives
{
	FString Examples()
	{
		return TEXT(R"JSON({"version":1,"missions":[
			{"id":"flight","reward_research":5,"title":"Flight check","steps":[
				{"label":"Climb above 2 km (datum)","all":[{"metric":"altitude_m","op":">=","value":2000}]},
				{"label":"Open system map","all":[{"metric":"map","op":"==","value":1}],"timeout":600}]},
			{"id":"link","reward_research":2,"title":"Communications","steps":[
				{"label":"Keep a link for 5 seconds","hold":5,"all":[{"metric":"links","op":">=","value":1}]}]},
			{"id":"build","reward_research":3,"title":"Base expansion","steps":[
				{"label":"Place a building","all":[{"event":"Cosm.Colony.BuildingPlaced"}]}]},
			{"id":"orbit","reward_research":10,"title":"Orbit operations","requires":"flight","steps":[
				{"label":"Change mode or reach 120 km","any":[{"event":"Cosm.Vessel.ModeChanged"},{"metric":"altitude_m","op":">=","value":120000}]}]},
			{"id":"d01","title":"D01 / Orbital docking","binding":"docking_pair","reward_research":15,"steps":[
				{"label":"Rendezvous within 2 km","all":[{"metric":"target_distance_m","op":"<=","value":2000}]},
				{"label":"Ports within 50 m, match speed to 1 m/s","all":[{"metric":"port_distance_m","op":"<=","value":50},{"metric":"closing_speed_mps","op":"<=","value":1}]},
				{"label":"Dock and hold for 30 s","hold":30,"all":[{"metric":"docked","op":"==","value":1}]},
				{"label":"Transfer 100 kg net in either direction","all":[{"metric":"docked","op":"==","value":1},{"metric":"transferred_fuel_kg","op":">=","value":100}]},
				{"label":"Undock and separate ports by 20 m","all":[{"metric":"undocked_distance_m","op":">=","value":20}]}]}
		]})JSON");
	}

	void FTask::ResetPair()
	{
		DockHostId.Invalidate();
		DockGuestId.Invalidate();
		DockCaptureId.Invalidate();
		DockHostPort = DockGuestPort = INDEX_NONE;
		PairMetrics.Reset();
		PairLabel.Reset();
	}

	FString FTask::StateName() const
	{
		switch (Status)
		{
		case EStatus::Running: return TEXT("RUNNING");
		case EStatus::Complete: return TEXT("COMPLETE");
		case EStatus::Failed: return TEXT("FAILED");
		case EStatus::Cancelled: return TEXT("CANCELLED");
		default: return TEXT("READY");
		}
	}

	FString FTask::Detail() const
	{
		if (!Reason.IsEmpty()) { return Reason; }
		if (Status == EStatus::Complete) { return TEXT("All objectives met"); }
		if (!Steps.IsValidIndex(Index)) { return TEXT(""); }
		const FStep& Step = Steps[Index];
		FString Result = FString::Printf(TEXT("%d/%d  %s"), Index + 1, Steps.Num(), *Step.Label);
		if (Step.Hold > 0 && HeldSince >= 0 && Status == EStatus::Running)
		{
			Result += FString::Printf(TEXT("  (%.1f s left)"), Step.Hold * FMath::Clamp(Index + 1.0 - Progress * Steps.Num(), 0.0, 1.0));
		}
		return Result;
	}

	using FObj = TSharedPtr<FJsonObject>;
	using FArray = TArray<TSharedPtr<FJsonValue>>;
	static bool ReadText(const FObj& O, const TCHAR* Field, FString& Value)
	{
		return O->TryGetStringField(Field, Value) && !Value.TrimStartAndEnd().IsEmpty() && Value.Len() <= 96;
	}
	static bool ReadTime(const FObj& O, const TCHAR* Field, double& Value)
	{
		return !O->HasField(Field) || (O->TryGetNumberField(Field, Value) && FMath::IsFinite(Value) && Value >= 0);
	}

	bool FRuntime::Load(const FString& Json, FString& Error)
	{
		Error = TEXT("Expected version 1 and 1..64 missions");
		FObj Root;
		const FArray* List = nullptr;
		double Version = 0;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root ||
			!Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
			!Root->TryGetArrayField(TEXT("missions"), List) || List->IsEmpty() || List->Num() > 64) { return false; }
		TArray<FTask> Parsed;
		TSet<FString> Ids;
		static const TSet<FString> Keys = {TEXT("altitude_m"),TEXT("speed_mps"),TEXT("fuel_kg"),TEXT("charge_ec"),
			TEXT("throttle"),TEXT("stage"),TEXT("rails"),TEXT("landed"),TEXT("map"),TEXT("eva"),
			TEXT("links"),TEXT("fleet"),TEXT("warp"),TEXT("elapsed_s"),TEXT("career_stage"),TEXT("docked")};
		// Bound rules never read another pilot's global telemetry or world events.
		static const TSet<FString> PairKeys = {TEXT("target_distance_m"),TEXT("relative_speed_mps"),
			TEXT("port_distance_m"),TEXT("port_alignment_deg"),TEXT("closing_speed_mps"),TEXT("docked"),
			TEXT("transferred_fuel_kg"),TEXT("undocked_distance_m"),TEXT("elapsed_s")};
		for (const auto& Item : *List)
		{
			Error = FString::Printf(TEXT("Invalid or duplicate mission %d"), Parsed.Num()+1);
			const FObj* O;
			FTask& Task = Parsed.AddDefaulted_GetRef();
			const FArray* Steps;
			if (!Item->TryGetObject(O) || !ReadText(*O,TEXT("id"),Task.Id) || Ids.Contains(Task.Id)
				|| !ReadText(*O,TEXT("title"),Task.Title) || !(*O)->TryGetArrayField(TEXT("steps"),Steps)
				|| Steps->IsEmpty() || Steps->Num()>64) { return false; }
			if ((*O)->HasField(TEXT("requires")) && (!ReadText(*O,TEXT("requires"),Task.RequiresId) || !Ids.Contains(Task.RequiresId)))
			{
				Error = Task.Id + TEXT(": requires must name an earlier mission");
				return false;
			}
			if ((*O)->HasField(TEXT("binding")))
			{
				FString Binding;
				if (!ReadText(*O,TEXT("binding"),Binding) || Binding != TEXT("docking_pair")) { return false; }
				Task.bDockingPair = true;
			}
			double Reward = 0;
			if (!ReadTime(*O,TEXT("reward_research"),Reward) || Reward>1000 || Reward!=FMath::FloorToDouble(Reward)) { return false; }
			Task.Reward = int32(Reward);
			FString Definition;
			FJsonSerializer::Serialize(O->ToSharedRef(),TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Definition));
			Task.Definition = FCrc::StrCrc32(*Definition);
			Ids.Add(Task.Id);
			for (const auto& Entry : *Steps)
			{
				Error = FString::Printf(TEXT("%s: invalid step %d"),*Task.Id,Task.Steps.Num()+1);
				const FObj* S;
				const FArray* Rules;
				FStep& Step = Task.Steps.AddDefaulted_GetRef();
				if (!Entry->TryGetObject(S) || !ReadText(*S,TEXT("label"),Step.Label)
					|| !ReadTime(*S,TEXT("hold"),Step.Hold) || !ReadTime(*S,TEXT("timeout"),Step.Timeout)
					|| (Step.Timeout > 0 && Step.Hold > Step.Timeout)) { return false; }
				Step.bAny = (*S)->HasField(TEXT("any"));
				if (Step.bAny == (*S)->HasField(TEXT("all")) ||
					!(*S)->TryGetArrayField(Step.bAny ? TEXT("any") : TEXT("all"),Rules) ||
					Rules->IsEmpty() || Rules->Num()>16) { return false; }
				for (const auto& Value : *Rules)
				{
					const FObj* R;
					if (!Value->TryGetObject(R)) { return false; }
					auto& C = Step.Conditions.AddDefaulted_GetRef();
					C.bEvent = (*R)->HasField(TEXT("event"));
					if (C.bEvent)
					{
						if (Task.bDockingPair || (*R)->HasField(TEXT("metric")) || !ReadText(*R,TEXT("event"),C.Key)) { return false; }
						C.Target = 1;
						C.Op = TEXT(">=");
						if ((*R)->HasField(TEXT("count")) && (!(*R)->TryGetNumberField(TEXT("count"),C.Target)
							|| !(C.Target >= 1 && C.Target <= 1000000) || FMath::FloorToDouble(C.Target)!=C.Target)) { return false; }
					}
					else if (!ReadText(*R,TEXT("metric"),C.Key) || !(Task.bDockingPair ? PairKeys : Keys).Contains(C.Key)
						|| !ReadText(*R,TEXT("op"),C.Op) || !(C.Op==TEXT(">=") || C.Op==TEXT("<=") || C.Op==TEXT("=="))
						|| !(*R)->TryGetNumberField(TEXT("value"),C.Target) || !FMath::IsFinite(C.Target)) { return false; }
				}
			}
		}
		Tasks = MoveTemp(Parsed);
		History.Reset();
		LastTime = -1;
		Error.Reset();
		return true;
	}

	TArray<FCosmObjectiveProgress> FRuntime::Snapshot(double Now) const
	{
		TArray<FCosmObjectiveProgress> Saved;
		for (const auto& T : Tasks)
		{
			if (T.Status == EStatus::Ready) { continue; }
			auto& P = Saved.AddDefaulted_GetRef();
			P.Id = T.Id; P.Definition = T.Definition; P.Status = uint8(T.Status); P.Step = T.Index;
			P.Elapsed = FMath::Max(0.,Now - T.Since + T.ElapsedOffset);
			P.Held = T.HeldSince < 0 ? -1 : FMath::Max(0.,Now - T.HeldSince + T.HeldOffset);
			P.Progress = T.Progress; P.Reason = T.Reason; P.Events = T.Events;
			P.DockHostId = T.DockHostId;
			P.DockGuestId = T.DockGuestId;
			P.DockCaptureId = T.DockCaptureId;
			P.DockHostPort = T.DockHostPort;
			P.DockGuestPort = T.DockGuestPort;
		}
		return Saved;
	}

	void FRuntime::Resume(const TArray<FCosmObjectiveProgress>& Saved, double Now)
	{
		LastTime = Now;
		History.Reset();
		for (auto& T : Tasks)
		{
			T.Status = EStatus::Ready; T.Index = 0; T.Progress = 0;
			T.Since = Now; T.HeldSince = -1; T.ElapsedOffset = T.HeldOffset = 0;
			T.Events.Reset(); T.Reason.Reset(); T.ResetPair();
			if (Saved.Num()>64) { continue; }
			const auto* P = Saved.FindByPredicate([&](const auto& V){ return V.Id==T.Id; });
			if (!P) { continue; }
			const bool bInvalidBinding = T.bDockingPair && (!P->DockHostId.IsValid() || !P->DockGuestId.IsValid()
				|| P->DockHostId == P->DockGuestId || (P->DockCaptureId.IsValid() && (P->DockHostPort < 0 || P->DockGuestPort < 0)));
			if (bInvalidBinding || P->Definition!=T.Definition || !P->Status || P->Status>uint8(EStatus::Cancelled)
				|| (P->Status==uint8(EStatus::Complete) ? P->Step!=T.Steps.Num() : !T.Steps.IsValidIndex(P->Step))
				|| !FMath::IsFinite(P->Elapsed) || P->Elapsed<0 || !FMath::IsFinite(P->Held) || P->Held>P->Elapsed
				|| !FMath::IsFinite(P->Progress) || P->Progress<0 || P->Progress>1 || P->Events.Num()>16 || P->Reason.Len()>160)
			{
				Note(T.Id + TEXT(" / incompatible progress reset"));
				continue;
			}
			if (T.bDockingPair)
			{
				T.DockHostId = P->DockHostId;
				T.DockGuestId = P->DockGuestId;
				T.DockCaptureId = P->DockCaptureId;
				T.DockHostPort = P->DockHostPort;
				T.DockGuestPort = P->DockGuestPort;
			}
			T.Status = EStatus(P->Status); T.Index = P->Step; T.Progress = P->Progress;
			T.ElapsedOffset = P->Elapsed; T.Reason = P->Reason;
			if (P->Held>=0) { T.HeldSince = Now; T.HeldOffset = P->Held; }
			if (T.Status == EStatus::Running)
			{
				for (const auto& Rule : T.Steps[T.Index].Conditions)
				{
					if (Rule.bEvent) { T.Events.Add(Rule.Key,FMath::Clamp(P->Events.FindRef(Rule.Key),0,1000000)); }
				}
			}
			Note(T.Id + TEXT(" / restored ") + T.StateName());
		}
	}

	void FRuntime::Note(const FString& S)
	{
		if (History.Num() >= 64) { History.RemoveAt(0); }
		History.Add(S);
	}

	bool FRuntime::Start(int32 I, double Now, FGuid HostId, FGuid GuestId)
	{
		if (!Tasks.IsValidIndex(I)) { return false; }
		auto& T = Tasks[I];
		if (T.Status == EStatus::Running) { return false; }
		if (!T.RequiresId.IsEmpty() && !Tasks.ContainsByPredicate([&](const FTask& P)
			{ return P.Id == T.RequiresId && P.Status == EStatus::Complete; }))
		{
			T.Reason = TEXT("Requires ") + T.RequiresId;
			Note(T.Id + TEXT(" / ") + T.Reason);
			return false;
		}
		if (T.bDockingPair && (!HostId.IsValid() || !GuestId.IsValid() || HostId == GuestId))
		{
			T.Reason = TEXT("Select a different target vessel first");
			return false;
		}
		T.ResetPair();
		if (T.bDockingPair) { T.DockHostId = HostId; T.DockGuestId = GuestId; }
		T.Status = EStatus::Running;
		T.Index = 0; T.Progress = 0; T.Since = Now; T.HeldSince = -1;
		T.ElapsedOffset = T.HeldOffset = 0;
		T.Reason.Reset(); T.Events.Reset();
		Note(T.Id + TEXT(" / started"));
		return true;
	}

	void FRuntime::Cancel(int32 I)
	{
		if (Tasks.IsValidIndex(I) && Tasks[I].Status == EStatus::Running)
		{
			Tasks[I].Status = EStatus::Cancelled;
			Tasks[I].Reason = TEXT("Cancelled by operator");
			Note(Tasks[I].Id + TEXT(" / cancelled"));
		}
	}

	void FRuntime::Event(const FString& Key)
	{
		for (auto& T : Tasks)
		{
			if (T.Status != EStatus::Running) { continue; }
			if (T.Steps[T.Index].Conditions.ContainsByPredicate([&](const FCondition& C){ return C.bEvent && C.Key == Key; }))
			{
				auto& Count = T.Events.FindOrAdd(Key);
				Count = FMath::Min(Count+1,1000000);
				Note(T.Id + TEXT(" / ") + Key);
			}
		}
	}

	void FRuntime::Tick(double Now, const TMap<FString,double>& Metrics)
	{
		for (auto& T : Tasks)
		{
			if (T.Status != EStatus::Running) { continue; }
			const FStep& S = T.Steps[T.Index];
			const double Elapsed = Now - T.Since + T.ElapsedOffset;
			if (Now < LastTime || Elapsed < 0 || (S.Timeout > 0 && Elapsed > S.Timeout))
			{
				T.Status = EStatus::Failed;
				T.Reason = (Now < LastTime || Elapsed < 0) ? TEXT("Clock reset") : TEXT("Timeout: ") + S.Label;
				Note(T.Id + TEXT(" / ") + T.Reason);
				continue;
			}
			int32 Hits = 0;
			for (const auto& C : S.Conditions)
			{
				double X;
				if (C.bEvent) { X = T.Events.FindRef(C.Key); }
				else if (C.Key == TEXT("elapsed_s")) { X = Elapsed; }
				else if (const auto* M = (T.bDockingPair ? T.PairMetrics : Metrics).Find(C.Key)) { X = *M; }
				else { continue; }
				if (C.Op == TEXT(">=") ? X >= C.Target : C.Op == TEXT("<=") ? X <= C.Target : FMath::IsNearlyEqual(X,C.Target,1.e-6)) { ++Hits; }
			}
			const bool bMet = S.bAny ? Hits > 0 : Hits == S.Conditions.Num();
			if (!bMet) { T.HeldSince = -1; T.HeldOffset = 0; }
			else if (T.HeldSince < 0) { T.HeldSince = Now; }
			const double Fraction = !bMet ? double(Hits)/S.Conditions.Num() :
				S.Hold > 0 ? FMath::Min(1.,(Now-T.HeldSince+T.HeldOffset)/S.Hold) : 1.;
			T.Progress = (T.Index + Fraction) / T.Steps.Num();
			if (bMet && Fraction >= 1.)
			{
				T.ElapsedOffset = T.HeldOffset = 0;
				++T.Index;
				T.Events.Reset(); T.Since = Now; T.HeldSince = -1;
				if (T.Index == T.Steps.Num()) { T.Status = EStatus::Complete; }
				Note(T.Id + TEXT(" / ") + T.Detail());
			}
		}
		LastTime = Now;
	}
}
