#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTelemetry.h"
#include "CosmTelemetrySubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmTransferCandidates.h"
#include "CosmTransferPlanner.h"

using namespace CosmGameplayTest;

namespace
{
	const FCosmBodyInfo* FindBodyByName(const TArray<FCosmBodyInfo>& Bodies, const TCHAR* Name)
	{
		return Bodies.FindByPredicate([Name](const FCosmBodyInfo& Body)
		{
			return Body.Name == Name;
		});
	}

	FString CandidateSignature(const TArray<FCosmTransferCandidate>& Candidates)
	{
		TArray<FString> Parts;
		for (const FCosmTransferCandidate& Candidate : Candidates)
		{
			Parts.Add(FString::Printf(TEXT("%s@%.1f/%.1f"), *Candidate.Key,
				Candidate.DepartureTimeSec, Candidate.TotalDeltaVMps));
		}
		return FString::Join(Parts, TEXT(";"));
	}

	/** Seed a one-leg Dustmoon auto transfer around a periapsis orbit for capture-profile tests. */
	bool SeedDustmoonArrival(AVessel& Ship, UCosmOrbitSubsystem& Orbit, UCosmFlightControlSubsystem& Flight,
		UCosmTimeSubsystem& Time, FCosmBodyHandle MoonHandle, bool bHyperbolicArrival,
		ECosmTransferCaptureMode Mode, bool bUseSelected, FCosmBodyInfo& OutMoon)
	{
		const double Now = Time.GetUniverseTime();
		if (!Orbit.GetBodyInfoAtTime(MoonHandle, Now, OutMoon) || OutMoon.GM <= 0.0)
		{
			return false;
		}
		const double Rp = OutMoon.SurfaceRadiusM + 80000.0;
		const double Ra = FMath::Min(
			FMath::Max(Rp * 4.0, Rp + 50000.0),
			FMath::Max(Rp + 1000.0, OutMoon.SOIRadiusM * 0.70));
		const double A = 0.5 * (Rp + Ra);
		const double Speed = bHyperbolicArrival
			? FMath::Sqrt(2.0 * OutMoon.GM / Rp + 550.0 * 550.0)
			: FMath::Sqrt(OutMoon.GM * (2.0 / Rp - 1.0 / A));
		// ForceRailsStateAround takes body-relative velocity; universe position.
		Ship.ForceRailsStateAround(MoonHandle,
			OutMoon.UniPosM + FVector(Rp, 0.0, 0.0),
			FVector(0.0, Speed, 0.0));
		FCosmVesselFlightState& S = Flight.EditState(&Ship);
		S = FCosmVesselFlightState();
		S.bAutoTransferActive = true;
		S.AutoTransferTarget = MoonHandle;
		S.ActiveTransferPlan = FCosmTransferPlan();
		S.ActiveTransferPlan.bValid = true;
		S.ActiveTransferPlan.bLocalMoonTransfer = true;
		S.ActiveTransferPlan.bTargetIsCenter = false;
		S.ActiveTransferPlan.TargetBody = MoonHandle;
		S.ActiveTransferPlan.CenterBody = MoonHandle;
		S.ActiveTransferPlan.OriginBody = MoonHandle;
		S.ActiveRoute.Reset();
		FCosmTransferRouteStep Step;
		Step.Kind = ECosmTransferLegKind::Local;
		Step.CenterBody = MoonHandle;
		Step.OriginBody = MoonHandle;
		Step.TargetBody = MoonHandle;
		S.ActiveRoute.Add(Step);
		S.ActiveRouteStep = 0;
		S.AutoTransferPhase = bHyperbolicArrival ? 2 : 3;
		S.AutoTransferPhaseStartSec = Now;
		S.bAutoUseSelectedCandidate = bUseSelected;
		S.AutoSelectedCaptureMode = static_cast<uint8>(Mode);
		S.bNodeBurnActive = false;
		S.bNodeBurnWaiting = false;
		S.bNodeBurnAligning = false;
		if (bUseSelected)
		{
			FCosmExecutionReport& Report = S.ExecutionReport;
			S.bHasExecutionReport = true;
			Report.TaskId = TEXT("auto-transfer[test-seed]");
			Report.PlanVersion = 1;
			Report.ExecutionState = ECosmFlightTaskState::Executing;
			Report.ActualStateVersion = S.StateVersion;
			Report.CommandedControl = TEXT("seeded arrival");
			Report.UpdatedEpochSec = Now;
			FCosmExecutionEvent Event;
			Event.EpochSec = Now;
			Event.Kind = TEXT("START");
			Event.Text = TEXT("seeded capture profile test");
			Event.bWarning = false;
			Report.EventLog.Add(MoveTemp(Event));
			S.AutoSelectedPlannedArrivalPeM = Rp - OutMoon.SurfaceRadiusM;
			S.AutoSelectedPlannedArrivalApM = Ra - OutMoon.SurfaceRadiusM;
			S.AutoSelectedPlannedArrivalE = (Ra - Rp) / FMath::Max(Ra + Rp, 1.0);
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmTransferCandidates, "CosmFoundry.Flight.TransferCandidates", GameplayFlags)
bool FCosmTransferCandidates::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("generating local and sibling transfer candidates without mutating state"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
		UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!Time || !Orbit || !Ship || Time->GetUniverseTime() < 2.0)
		{
			return false;
		}
		FOrbitalElements ElementsBefore;
		FCosmBodyHandle ParentBefore;
		if (!TestTrue(TEXT("Read pre-plan parking orbit"), Ship->GetOrbitElements(ElementsBefore, ParentBefore)))
		{
			return true;
		}
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		const FCosmBodyInfo* Moon = FindBodyByName(Bodies, TEXT("Dustmoon"));
		const FCosmBodyInfo* Ceria = FindBodyByName(Bodies, TEXT("Ceria"));
		if (!TestNotNull(TEXT("Dustmoon exists"), Moon) || !TestNotNull(TEXT("Ceria exists"), Ceria))
		{
			return true;
		}
		const double FuelBefore = Ship->GetTotalActiveFuelKg();
		const double StateTimeBefore = Ship->GetStateUniverseTimeSec();
		const double UniverseBefore = Time->GetUniverseTime();
		const FVector PosBefore = Ship->GetUniversePosMeters();

		FCosmTransferSearchOptions Options;
		Options.WindowCount = 3;
		Options.TofSamples = 5;
		Options.bIncludeLambert = true;
		Options.bIncludeLongWay = true;
		Options.bIncludeCaptureVariants = true;
		Options.MaxCandidates = 12;

		// ---- local moon transfer (foundry-1 -> Dustmoon) ----
		TArray<FCosmTransferCandidate> DustmoonCandidates;
		FString Error;
		const double LocalStart = FPlatformTime::Seconds();
		const bool bLocalOk = CosmTransferPlanner::GenerateTransferCandidates(
			*Orbit, *Ship, Moon->Handle, Options, DustmoonCandidates, &Error);
		const double LocalMs = (FPlatformTime::Seconds() - LocalStart) * 1000.0;
		TestTrue(FString::Printf(TEXT("Dustmoon candidates generated (%s)"), *Error), bLocalOk);
		TestTrue(TEXT("Dustmoon has at least two candidates"), DustmoonCandidates.Num() >= 2);
		UE_LOG(LogTemp, Display, TEXT("CosmPlannerTest: Dustmoon candidates=%d in %.1f ms"), DustmoonCandidates.Num(), LocalMs);
		for (const FCosmTransferCandidate& C : DustmoonCandidates)
		{
			UE_LOG(LogTemp, Display,
				TEXT("  Dustmoon [%s] kind=%d %s | dv=%.0f (%.0f+%.0f+%.0f) T+=%.0f tof=%.0f exec=%d feas=%d margin=%.3f rec=%d | arrive pe=%.0f ap=%.0f alt km e=%.3f surf=%.0f soi=%.0f km vinf=%.0f"),
				*C.Key, (int32)C.Kind, *C.CaptureModeLabel, C.TotalDeltaVMps, C.DepartureDeltaVMps,
				C.CaptureDeltaVMps, C.CircularizeDeltaVMps, C.TimeToWindowSec, C.TransferDurationSec,
				C.bExecutable ? 1 : 0, (int32)C.Feasibility, C.MarginFraction, C.bRecommended ? 1 : 0,
				(C.ArrivalPeriapsisM - C.TargetSurfaceRadiusM) / 1000.0,
				(C.ArrivalApoapsisM - C.TargetSurfaceRadiusM) / 1000.0,
				C.ArrivalEccentricity, C.TargetSurfaceRadiusM / 1000.0, C.TargetSOIRadiusM / 1000.0,
				C.LegPlans.IsEmpty() ? 0.0 : C.LegPlans[0].VInfMps);
		}
		TestTrue(TEXT("Local candidates include Lambert arcs"),
			DustmoonCandidates.ContainsByPredicate([](const FCosmTransferCandidate& C)
			{
				return C.Kind == ECosmTransferCandidateKind::LambertShort || C.Kind == ECosmTransferCandidateKind::LambertLong;
			}));
		TestTrue(TEXT("Local candidates include executable capture profile"),
			DustmoonCandidates.ContainsByPredicate([](const FCosmTransferCandidate& C)
			{
				return C.bExecutable && C.CaptureModeLabel.Contains(TEXT("Ellipse capture"));
			}));
		TestTrue(TEXT("Capture variants are executable with typed capture modes"),
			DustmoonCandidates.ContainsByPredicate([](const FCosmTransferCandidate& C)
			{
				return C.bExecutable && C.CaptureMode == ECosmTransferCaptureMode::DirectCircular
					&& C.CaptureModeLabel.Contains(TEXT("Direct circular"))
					&& FMath::IsNearlyEqual(C.CircularizeDeltaVMps, 0.0, 0.01);
			})
			&& DustmoonCandidates.ContainsByPredicate([](const FCosmTransferCandidate& C)
			{
				return C.bExecutable && C.CaptureMode == ECosmTransferCaptureMode::EllipseOnly
					&& C.CaptureModeLabel.Contains(TEXT("Ellipse only"))
					&& C.bEllipticalArrival && FMath::IsNearlyEqual(C.CircularizeDeltaVMps, 0.0, 0.01);
			}));
		const FCosmTransferCandidate* DustmoonRecommended = DustmoonCandidates.FindByPredicate(
			[](const FCosmTransferCandidate& C) { return C.bRecommended; });
		TestTrue(TEXT("Recommended candidate finishes in a circular orbit"),
			DustmoonRecommended && DustmoonRecommended->bExecutable && DustmoonRecommended->IsFeasible()
				&& DustmoonRecommended->CaptureMode != ECosmTransferCaptureMode::EllipseOnly);
		TestEqual(TEXT("Exactly one recommended candidate"),
			DustmoonCandidates.FilterByPredicate([](const FCosmTransferCandidate& C) { return C.bRecommended; }).Num(), 1);
		TestFalse(TEXT("Every local candidate carries a valid first-leg plan, route and budget"),
			DustmoonCandidates.ContainsByPredicate([](const FCosmTransferCandidate& C)
			{
				return !(C.LegPlans.Num() == 1 && C.LegPlans[0].bValid && C.Route.Num() == 1
					&& C.LegPlans[0].TargetBody.IsValid() && !C.Key.IsEmpty()
					&& C.TotalDeltaVMps > 0.0 && C.TransferDurationSec > 0.0
					&& C.AvailableDeltaVMps > 0.0 && C.TargetSurfaceRadiusM > 0.0);
			}));
		TestFalse(TEXT("Every candidate carries a plan id/version and starts fresh"),
			DustmoonCandidates.ContainsByPredicate([](const FCosmTransferCandidate& C)
			{
				return C.PlanId != C.Key || C.PlanVersion < 1 || C.bStale;
			}));
		{
			TArray<FCosmTransferCandidate> Versioned;
			Error.Reset();
			TestTrue(TEXT("Versioned generation succeeds"),
				CosmTransferPlanner::GenerateTransferCandidates(*Orbit, *Ship, Moon->Handle, Options, Versioned, &Error, 77, 9));
			TestFalse(TEXT("Generated candidates bind the requested state version and plan version"),
				Versioned.ContainsByPredicate([](const FCosmTransferCandidate& C)
				{
					return C.SourceStateVersion != 77 || C.PlanVersion != 9 || C.PlanId != C.Key || C.bStale;
				}));
			FCosmTransferCandidate Probe = Versioned.IsEmpty() ? FCosmTransferCandidate() : Versioned[0];
			Probe.SourceStateVersion = 7;
			TestFalse(TEXT("Candidate is fresh for its source state version"), CosmTransferCandidates::IsStale(Probe, 7));
			TestTrue(TEXT("Candidate turns stale after the state version changes"), CosmTransferCandidates::IsStale(Probe, 8));
			Probe.bStale = true;
			TestTrue(TEXT("Explicitly stale candidate stays stale"), CosmTransferCandidates::IsStale(Probe, 7));
		}
		TestTrue(TEXT("Lambert local plans target the selected body and carry the aim state"),
			DustmoonCandidates.ContainsByPredicate([Moon](const FCosmTransferCandidate& C)
			{
				return C.Kind != ECosmTransferCandidateKind::Hohmann
					&& C.LegPlans[0].TargetBody == Moon->Handle
					&& !C.LegPlans[0].ArrivalRelM.IsNearlyZero()
					&& !C.LegPlans[0].DepartureRelM.IsNearlyZero();
			}));

		// Deterministic: same state, same options, same output.
		TArray<FCosmTransferCandidate> DustmoonAgain;
		Error.Reset();
		TestTrue(TEXT("Second local run succeeds"),
			CosmTransferPlanner::GenerateTransferCandidates(*Orbit, *Ship, Moon->Handle, Options, DustmoonAgain, &Error));
		TestEqual(TEXT("Candidate list is deterministic"), CandidateSignature(DustmoonAgain), CandidateSignature(DustmoonCandidates));

		// Planning is side-effect free on the vessel, clock and flight state.
		const FCosmVesselFlightState& StateAfterLocal = World->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Ship);
		TestEqual(TEXT("Planning leaves fuel untouched"), Ship->GetTotalActiveFuelKg(), FuelBefore);
		TestEqual(TEXT("Planning leaves vessel state time untouched"), Ship->GetStateUniverseTimeSec(), StateTimeBefore);
		TestEqual(TEXT("Planning leaves universe time untouched"), Time->GetUniverseTime(), UniverseBefore);
		TestTrue(TEXT("Planning leaves position untouched"), Ship->GetUniversePosMeters().Equals(PosBefore, 1.0));
		FOrbitalElements ElementsAfter;
		FCosmBodyHandle ParentAfter;
		TestTrue(TEXT("Read post-plan orbit"), Ship->GetOrbitElements(ElementsAfter, ParentAfter));
		TestEqual(TEXT("Planning leaves semi-major axis untouched"), ElementsAfter.SemiMajorAxisM, ElementsBefore.SemiMajorAxisM, 0.01);
		TestEqual(TEXT("Planning leaves eccentricity untouched"), ElementsAfter.Eccentricity, ElementsBefore.Eccentricity, 1.0e-9);
		TestTrue(TEXT("Planning leaves parent untouched"), ParentAfter == ParentBefore);
		TestFalse(TEXT("Planning does not arm an automatic transfer"), StateAfterLocal.bAutoTransferActive);
		TestFalse(TEXT("Planning does not alter the active maneuver node"), StateAfterLocal.ActiveManeuverNode.bValid);
		TestTrue(TEXT("Planning leaves the active route empty"), StateAfterLocal.ActiveRoute.IsEmpty());

		// ---- sibling / interplanetary transfer (foundry-1 -> Ceria) ----
		TArray<FCosmTransferCandidate> CeriaCandidates;
		Error.Reset();
		const double SiblingStart = FPlatformTime::Seconds();
		const bool bSiblingOk = CosmTransferPlanner::GenerateTransferCandidates(
			*Orbit, *Ship, Ceria->Handle, Options, CeriaCandidates, &Error);
		const double SiblingMs = (FPlatformTime::Seconds() - SiblingStart) * 1000.0;
		TestTrue(FString::Printf(TEXT("Ceria candidates generated (%s)"), *Error), bSiblingOk);
		TestTrue(TEXT("Ceria has at least two candidates"), CeriaCandidates.Num() >= 2);
		UE_LOG(LogTemp, Display, TEXT("CosmPlannerTest: Ceria candidates=%d in %.1f ms"), CeriaCandidates.Num(), SiblingMs);
		for (const FCosmTransferCandidate& C : CeriaCandidates)
		{
			UE_LOG(LogTemp, Display,
				TEXT("  Ceria [%s] kind=%d %s | dv=%.0f (%.0f+%.0f+%.0f) T+=%.0f tof=%.0f exec=%d feas=%d margin=%.3f rec=%d"),
				*C.Key, (int32)C.Kind, *C.CaptureModeLabel, C.TotalDeltaVMps, C.DepartureDeltaVMps,
				C.CaptureDeltaVMps, C.CircularizeDeltaVMps, C.TimeToWindowSec, C.TransferDurationSec,
				C.bExecutable ? 1 : 0, (int32)C.Feasibility, C.MarginFraction, C.bRecommended ? 1 : 0);
		}
		TestTrue(TEXT("Ceria route starts with a sibling escape leg"),
			!CeriaCandidates.IsEmpty() && !CeriaCandidates[0].Route.IsEmpty()
				&& CeriaCandidates[0].Route[0].Kind == ECosmTransferLegKind::Sibling);
		TestTrue(TEXT("Ceria candidates mix the optimized baseline with Lambert arcs"),
			CeriaCandidates.ContainsByPredicate([](const FCosmTransferCandidate& C) { return C.Kind == ECosmTransferCandidateKind::Hohmann; })
				&& CeriaCandidates.ContainsByPredicate([](const FCosmTransferCandidate& C) { return C.Kind != ECosmTransferCandidateKind::Hohmann; }));
		TestTrue(TEXT("Ceria Lambert plans name their origin and target bodies"),
			CeriaCandidates.ContainsByPredicate([Ceria](const FCosmTransferCandidate& C)
			{
				return C.Kind != ECosmTransferCandidateKind::Hohmann
					&& C.LegPlans[0].TargetBody == Ceria->Handle
					&& C.LegPlans[0].OriginBody != FCosmBodyHandle()
					&& C.LegPlans[0].OriginBody != Ceria->Handle
					&& C.LegPlans[0].OriginName != C.LegPlans[0].TargetName;
			}));

		// ---- option toggles ----
		FCosmTransferSearchOptions NoLong = Options;
		NoLong.bIncludeLongWay = false;
		TArray<FCosmTransferCandidate> NoLongCandidates;
		Error.Reset();
		TestTrue(TEXT("Long-way disabled still solves"),
			CosmTransferPlanner::GenerateTransferCandidates(*Orbit, *Ship, Moon->Handle, NoLong, NoLongCandidates, &Error));
		TestFalse(TEXT("Long-way disabled removes long-way candidates"),
			NoLongCandidates.ContainsByPredicate([](const FCosmTransferCandidate& C)
			{
				return C.Kind == ECosmTransferCandidateKind::LambertLong;
			}));
		FCosmTransferSearchOptions BaselineOnly = Options;
		BaselineOnly.bIncludeLambert = false;
		TArray<FCosmTransferCandidate> BaselineCandidates;
		Error.Reset();
		TestTrue(TEXT("Lambert disabled still returns the Hohmann baseline"),
			CosmTransferPlanner::GenerateTransferCandidates(*Orbit, *Ship, Moon->Handle, BaselineOnly, BaselineCandidates, &Error)
				&& BaselineCandidates.Num() == 1 && BaselineCandidates[0].Kind == ECosmTransferCandidateKind::Hohmann);
		FCosmTransferSearchOptions NoVariants = Options;
		NoVariants.bIncludeCaptureVariants = false;
		NoVariants.MaxCandidates = 24;
		TArray<FCosmTransferCandidate> SingleProfile;
		Error.Reset();
		TestTrue(TEXT("Capture variants disabled still solves"),
			CosmTransferPlanner::GenerateTransferCandidates(*Orbit, *Ship, Moon->Handle, NoVariants, SingleProfile, &Error));
		TestTrue(TEXT("Capture variants disabled leaves only executable standard profiles"),
			SingleProfile.Num() > 0 && !SingleProfile.ContainsByPredicate([](const FCosmTransferCandidate& C)
			{
				return !C.bExecutable || C.CaptureMode != ECosmTransferCaptureMode::EllipseCircularize;
			}));

		// ---- low 125 km parking orbit (the normal launch scenario) still finds short-way arcs ----
		FCosmBodyInfo Home;
		if (GetHomeBody(*this, *World, Home))
		{
			FVector RelPos, RelVel;
			if (TestTrue(TEXT("Read body-relative parking state"), Ship->GetBodyRelativeState(Home.Handle, RelPos, RelVel)))
			{
				const double LowR = Home.SurfaceRadiusM + 125000.0;
				const FVector LowPos = Home.UniPosM + RelPos.GetSafeNormal() * LowR;
				const FVector LowVel = RelVel.GetSafeNormal() * FMath::Sqrt(Home.GM / LowR);
				TestTrue(TEXT("Lower the ship into a 125 km circular orbit"), Ship->ForceRailsStateAround(Home.Handle, LowPos, LowVel));
				TArray<FCosmTransferCandidate> LowCandidates;
				Error.Reset();
				const double LowStart = FPlatformTime::Seconds();
				const bool bLowOk = CosmTransferPlanner::GenerateTransferCandidates(
					*Orbit, *Ship, Moon->Handle, Options, LowCandidates, &Error);
				const double LowMs = (FPlatformTime::Seconds() - LowStart) * 1000.0;
				TestTrue(FString::Printf(TEXT("125 km orbit candidates generated (%s)"), *Error), bLowOk);
				TestTrue(TEXT("125 km orbit still lists at least two candidates"), LowCandidates.Num() >= 2);
				UE_LOG(LogTemp, Display, TEXT("CosmPlannerTest: 125 km orbit Dustmoon candidates=%d in %.1f ms"), LowCandidates.Num(), LowMs);
				for (const FCosmTransferCandidate& C : LowCandidates)
				{
					UE_LOG(LogTemp, Display,
						TEXT("  125km [%s] kind=%d %s | dv=%.0f (%.0f+%.0f+%.0f) T+=%.0f tof=%.0f exec=%d feas=%d"),
						*C.Key, (int32)C.Kind, *C.CaptureModeLabel, C.TotalDeltaVMps, C.DepartureDeltaVMps,
						C.CaptureDeltaVMps, C.CircularizeDeltaVMps, C.TimeToWindowSec, C.TransferDurationSec,
						C.bExecutable ? 1 : 0, (int32)C.Feasibility);
				}
				const FCosmTransferCandidate* LowShort = LowCandidates.FindByPredicate([](const FCosmTransferCandidate& C)
				{
					return C.Kind == ECosmTransferCandidateKind::LambertShort && C.bExecutable && C.IsFeasible();
				});
				TestNotNull(TEXT("125 km orbit exposes an executable short-way candidate"), LowShort);
				if (LowShort)
				{
					TestTrue(TEXT("125 km short-way transfer is cheaper than the long-way fallback"),
						LowShort->TotalDeltaVMps < 3000.0);
				}
			}
		}

		TestFalse(TEXT("Planning still leaves auto transfer idle"), Controller.IsAutoTransferActive());
		TestFalse(TEXT("Planning does not open the window by itself"), Controller.IsTransferPlannerOpen());
		return true;
	}, 120.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmTransferPlannerWindow, "CosmFoundry.Flight.TransferPlannerWindow", GameplayFlags)
bool FCosmTransferPlannerWindow::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FProbe
	{
		FCosmBodyHandle Target;
		FString SelectedKey;
		FString SelectedSource;
		FString SelectedCapture;
		double SelectedDepartureSec = 0.0;
		double WaitStartSec = 0.0;
		int32 CandidateCount = 0;
	};
	const TSharedRef<FProbe> Probe = MakeShared<FProbe>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("opening the planner, pinning two arcs and sorting/filtering safely"),
		[this, Probe](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
		UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		if (!Time || !Orbit || !Cast<AVessel>(Controller.GetPawn()) || Time->GetUniverseTime() < 2.0)
		{
			return false;
		}
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		const FCosmBodyInfo* Moon = FindBodyByName(Bodies, TEXT("Dustmoon"));
		if (!TestNotNull(TEXT("Dustmoon exists"), Moon))
		{
			return true;
		}
		Probe->Target = Moon->Handle;
		Controller.OpenTransferPlanner(Moon->Handle);
		TestTrue(TEXT("F3/menu open shows the planner window"), Controller.IsTransferPlannerOpen());
		TestTrue(TEXT("Planner exposes a live preview to the map"), Controller.HasTransferPlannerPreview());
		TestEqual(TEXT("Planner targets Dustmoon"), Controller.GetTransferPlannerTarget().Handle, Moon->Handle.Handle);
		TestEqual(TEXT("Planner sets the navigation target without canceling anything"),
			Controller.GetNavigationTarget().Handle, Moon->Handle.Handle);
		TestFalse(TEXT("Planner is not refreshing after the synchronous open solve"), Controller.IsTransferPlannerRefreshing());
		TestTrue(TEXT("Planner solve is timed"), Controller.GetTransferPlannerLastPlanMs() >= 0.0);

		const TArray<FCosmTransferCandidate>& Candidates = Controller.GetTransferCandidates();
		Probe->CandidateCount = Candidates.Num();
		TestTrue(TEXT("Planner lists at least two candidates"), Candidates.Num() >= 2);
		TestTrue(TEXT("Planner search options are the defaults"),
			Controller.GetTransferSearchOptions().WindowCount == 3
				&& Controller.GetTransferSearchOptions().TofSamples == 5
				&& Controller.GetTransferSearchOptions().bIncludeLongWay);
		TestTrue(TEXT("Planner header summaries are populated"),
			!Controller.GetTransferPlannerVesselSummary().IsEmpty()
				&& Controller.GetTransferPlannerTargetName() == TEXT("Dustmoon")
				&& !Controller.GetTransferPlannerRouteSummary().IsEmpty());
		const FCosmTransferCandidate* Selected = Controller.GetSelectedTransferCandidate();
		if (!TestNotNull(TEXT("Planner selects a candidate by default"), Selected))
		{
			return true;
		}
		TestTrue(TEXT("Default selection is the recommended circular-arrival candidate"),
			Selected->bRecommended && Selected->bExecutable && Selected->IsFeasible()
				&& Selected->CaptureMode != ECosmTransferCaptureMode::EllipseOnly);
		TestEqual(TEXT("Selected key matches accessor"), Selected->Key, Controller.GetTransferPlannerSelectedKey());
		{
			auto* FlightProbe = World->GetSubsystem<UCosmFlightControlSubsystem>();
			AVessel* ShipProbe = Cast<AVessel>(Controller.GetPawn());
			TestTrue(TEXT("Planner candidates bind the current flight state version"),
				FlightProbe && ShipProbe && Selected->SourceStateVersion == FlightProbe->GetStateVersionFor(ShipProbe)
					&& Selected->SourceStateVersion != 0);
			TestTrue(TEXT("Planner candidates carry a plan version and id"),
				Selected->PlanId == Selected->Key && Selected->PlanVersion == Controller.GetTransferPlannerPlanVersion()
					&& Selected->PlanVersion > 0 && !Selected->bStale);
		}
		Probe->SelectedKey = Selected->Key;
		Probe->SelectedSource = Selected->Source;
		Probe->SelectedCapture = Selected->CaptureModeLabel;
		Probe->SelectedDepartureSec = Selected->DepartureTimeSec;

		// Capture variants are executable and selectable for inspection/start.
		const FCosmTransferCandidate* DirectPick = Candidates.FindByPredicate([](const FCosmTransferCandidate& C)
		{
			return C.bExecutable && C.CaptureMode == ECosmTransferCaptureMode::DirectCircular;
		});
		const FCosmTransferCandidate* EllipsePick = Candidates.FindByPredicate([](const FCosmTransferCandidate& C)
		{
			return C.bExecutable && C.CaptureMode == ECosmTransferCaptureMode::EllipseOnly;
		});
		TestNotNull(TEXT("Direct circular variant is listed as executable"), DirectPick);
		TestNotNull(TEXT("Ellipse-only variant is listed as executable"), EllipsePick);
		if (DirectPick)
		{
			TestTrue(TEXT("Direct circular candidate can be selected"), Controller.SelectTransferCandidate(DirectPick->Key));
			TestEqual(TEXT("Direct circular candidate is now selected"), Controller.GetTransferPlannerSelectedKey(), DirectPick->Key);
		}
		if (EllipsePick)
		{
			TestTrue(TEXT("Ellipse-only candidate can be selected"), Controller.SelectTransferCandidate(EllipsePick->Key));
			TestEqual(TEXT("Ellipse-only candidate is now selected"), Controller.GetTransferPlannerSelectedKey(), EllipsePick->Key);
		}
		TestTrue(TEXT("Recommended candidate reselects"), Controller.SelectTransferCandidate(Probe->SelectedKey));

		// Selection survives an immediate live replan; pinned arcs are capped at two.
		Controller.ReplanTransfer();
		TestEqual(TEXT("Live replan keeps the selected candidate key"), Controller.GetTransferPlannerSelectedKey(), Probe->SelectedKey);
		const TArray<FCosmTransferCandidate>& Fresh = Controller.GetTransferCandidates();
		TestTrue(TEXT("Replan keeps at least two candidates"), Fresh.Num() >= 2);
		TArray<FString> Keys;
		for (const FCosmTransferCandidate& C : Fresh)
		{
			Keys.AddUnique(C.Key);
		}
		TestTrue(TEXT("Pin first arc"), Controller.TogglePinTransferCandidate(Keys[0]));
		if (Keys.Num() > 1)
		{
			TestTrue(TEXT("Pin second arc"), Controller.TogglePinTransferCandidate(Keys[1]));
			if (Keys.Num() > 2)
			{
				TestFalse(TEXT("Third pin is refused (max two)"), Controller.TogglePinTransferCandidate(Keys[2]));
			}
		}
		TestEqual(TEXT("Pin list holds at most two arcs"), Controller.GetTransferPinnedKeys().Num(), FMath::Min(2, Keys.Num()));
		if (Keys.Num() > 0)
		{
			TestEqual(TEXT("First pinned candidate is pin A"), Controller.GetTransferCandidatePinIndex(Keys[0]), 0);
			TestTrue(TEXT("Pinned candidate reports pinned"), Controller.IsTransferCandidatePinned(Keys[0]));
		}
		if (Keys.Num() > 1)
		{
			TestEqual(TEXT("Second pinned candidate is pin B"), Controller.GetTransferCandidatePinIndex(Keys[1]), 1);
		}
		if (Keys.Num() > 2)
		{
			TestTrue(TEXT("First arc unpins"), Controller.TogglePinTransferCandidate(Keys[0]));
			TestTrue(TEXT("Third arc now pins"), Controller.TogglePinTransferCandidate(Keys[2]));
			TestEqual(TEXT("Unpinned arc re-packs to pin A"), Controller.GetTransferCandidatePinIndex(Keys[1]), 0);
			TestEqual(TEXT("Third arc becomes pin B"), Controller.GetTransferCandidatePinIndex(Keys[2]), 1);
		}
		Controller.SetHoveredTransferCandidate(Keys.Last());
		TestEqual(TEXT("Hover preview key is exposed"), Controller.GetTransferPlannerHoveredKey(), Keys.Last());
		Controller.SetHoveredTransferCandidate(FString());
		TestTrue(TEXT("Hover preview clears"), Controller.GetTransferPlannerHoveredKey().IsEmpty());

		// Unknown keys are ignored.
		TestFalse(TEXT("Unknown candidate key cannot be selected"), Controller.SelectTransferCandidate(TEXT("does-not-exist")));
		TestFalse(TEXT("Unknown candidate key cannot be pinned"), Controller.TogglePinTransferCandidate(TEXT("does-not-exist")));

		// Search option edits are clamped and replan immediately.
		FCosmTransferSearchOptions Edited = Controller.GetTransferSearchOptions();
		Edited.WindowCount = 99;
		Edited.TofSamples = -4;
		Edited.MaxCandidates = 1;
		Edited.TofMinFactor = 0.05;
		Edited.TofMaxFactor = 9.0;
		Edited.BudgetReserveFraction = 0.9;
		Edited.TargetAltitudeM = -500.0;
		Controller.SetTransferSearchOptions(Edited);
		TestEqual(TEXT("Window count clamps to 6"), Controller.GetTransferSearchOptions().WindowCount, 6);
		TestEqual(TEXT("TOF samples clamp to 2"), Controller.GetTransferSearchOptions().TofSamples, 2);
		TestEqual(TEXT("Max candidates clamps to 2"), Controller.GetTransferSearchOptions().MaxCandidates, 2);
		TestEqual(TEXT("TOF min factor clamps to 0.25"), Controller.GetTransferSearchOptions().TofMinFactor, 0.25, 1.0e-6);
		TestEqual(TEXT("TOF max factor clamps to 3.0"), Controller.GetTransferSearchOptions().TofMaxFactor, 3.0, 1.0e-6);
		TestEqual(TEXT("Budget reserve clamps to 20%"), Controller.GetTransferSearchOptions().BudgetReserveFraction, 0.2, 1.0e-6);
		TestEqual(TEXT("Negative target altitude clamps to auto"), Controller.GetTransferSearchOptions().TargetAltitudeM, 0.0, 1.0e-6);
		TestTrue(TEXT("Clamped search still solves"), Controller.GetTransferCandidates().Num() >= 1);

		// Target altitude override moves the arrival parking orbit.
		FCosmTransferSearchOptions AltOptions = FCosmTransferSearchOptions();
		AltOptions.TargetAltitudeM = 300000.0;
		Controller.SetTransferSearchOptions(AltOptions);
		const TArray<FCosmTransferCandidate>& AltCandidates = Controller.GetTransferCandidates();
		if (TestTrue(TEXT("Target-altitude search returns candidates"), AltCandidates.Num() >= 1))
		{
			const double AltKm = (AltCandidates[0].ArrivalPeriapsisM - AltCandidates[0].TargetSurfaceRadiusM) / 1000.0;
			UE_LOG(LogTemp, Display, TEXT("CosmPlannerTest: target altitude candidate0 kind=%d capture=%s peAlt=%.1f km"),
				(int32)AltCandidates[0].Kind, *AltCandidates[0].CaptureModeLabel, AltKm);
			const FCosmTransferCandidate* AltBaseline = AltCandidates.FindByPredicate(
				[](const FCosmTransferCandidate& C) { return C.Kind == ECosmTransferCandidateKind::Hohmann; });
			TestTrue(TEXT("Target-altitude search includes the Hohmann baseline"), AltBaseline != nullptr);
			if (AltBaseline)
			{
				const double BaseAltKm = (AltBaseline->ArrivalPeriapsisM - AltBaseline->TargetSurfaceRadiusM) / 1000.0;
				TestTrue(TEXT("Target altitude override sets the baseline arrival periapsis"), BaseAltKm > 295.0 && BaseAltKm < 305.0);
			}
			TestTrue(TEXT("Target altitude override moves Lambert arrivals near the requested altitude"), AltKm > 200.0 && AltKm < 400.0);
		}
		// Restore defaults for the live-refresh step.
		Controller.SetTransferSearchOptions(FCosmTransferSearchOptions());
		TestEqual(TEXT("Restored window count"), Controller.GetTransferSearchOptions().WindowCount, 3);
		TestEqual(TEXT("Restored target altitude"), Controller.GetTransferSearchOptions().TargetAltitudeM, 0.0, 1.0e-6);

		// Choose an executable, feasible candidate and wait for the live tick refresh.
		const FCosmTransferCandidate* Executable = Controller.GetTransferCandidates().FindByPredicate([](const FCosmTransferCandidate& C)
		{
			return C.bExecutable && C.IsFeasible();
		});
		if (!TestNotNull(TEXT("An executable feasible candidate exists"), Executable))
		{
			return true;
		}
		TestTrue(TEXT("Select executable candidate"), Controller.SelectTransferCandidate(Executable->Key));
		Probe->SelectedKey = Executable->Key;
		Probe->SelectedSource = Executable->Source;
		Probe->SelectedCapture = Executable->CaptureModeLabel;
		Probe->SelectedDepartureSec = Executable->DepartureTimeSec;
		Probe->WaitStartSec = Time->GetUniverseTime();
		return true;
	}, 120.0);

	Scenario->AddStep(TEXT("keeping the selection while the simulation clock advances without freezing"),
		[this, Probe](ACosmPlayerController& Controller)
	{
		UCosmTimeSubsystem* Time = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
		if (!Controller.IsTransferPlannerOpen() || !Time)
		{
			AddError(TEXT("Planner window did not stay open during live refresh"));
			return true;
		}
		// The planner never freezes or hides the simulation: let the real clock advance.
		if (Time->GetUniverseTime() < Probe->WaitStartSec + 1.0)
		{
			return false;
		}
		TestTrue(TEXT("Universe clock advanced while the planner stayed open"),
			Time->GetUniverseTime() > Probe->WaitStartSec + 0.5);
		Controller.ReplanTransfer();
		const FCosmTransferCandidate* Selected = Controller.GetSelectedTransferCandidate();
		if (!TestNotNull(TEXT("Selection survives the live replan"), Selected))
		{
			return true;
		}
		TestEqual(TEXT("Selection keeps its source across a live replan"), Selected->Source, Probe->SelectedSource);
		TestEqual(TEXT("Selection keeps its capture mode across a live replan"), Selected->CaptureModeLabel, Probe->SelectedCapture);
		TestTrue(TEXT("Selection keeps a nearby departure window across a live replan"),
			FMath::Abs(Selected->DepartureTimeSec - Probe->SelectedDepartureSec) <= 1800.0);
		TestTrue(TEXT("Selected candidate is still executable and feasible"), Selected->bExecutable && Selected->IsFeasible());
		Probe->SelectedKey = Selected->Key;
		Probe->SelectedDepartureSec = Selected->DepartureTimeSec;
		FCosmTransferPlan Mirrored;
		TestTrue(TEXT("Active transfer plan is valid"), Controller.GetActiveTransferPlan(Mirrored) && Mirrored.bValid);
		TestEqual(TEXT("Mirrored plan departure matches the selection"), Mirrored.DepartureTimeSec, Selected->DepartureTimeSec, 0.01);

		// ---- start the selected candidate ----
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto* Flight = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		const uint64 PreStartStateVersion = Selected->SourceStateVersion;
		const uint32 PreStartPlanVersion = Selected->PlanVersion;
		TestTrue(TEXT("Start selected candidate succeeds"), Controller.StartSelectedTransferCandidate());
		const FCosmVesselFlightState& State = Flight->ReadState(&Ship);
		TestTrue(TEXT("Auto transfer is active"), Controller.IsAutoTransferActive());
		TestTrue(TEXT("Executor honours the selected planner candidate"), State.bAutoUseSelectedCandidate);
		TestEqual(TEXT("Executor records the selected candidate key"), State.AutoSelectedCandidateKey, Probe->SelectedKey);
		TestEqual(TEXT("Executor stores the selected capture profile"), State.AutoSelectedCaptureMode,
			static_cast<uint8>(Selected->CaptureMode));
		TestTrue(TEXT("Executor armed a real maneuver node"), State.ActiveManeuverNode.bValid);
		TestEqual(TEXT("Executor departure node is placed at the selected window"),
			State.ActiveManeuverNode.NodeTimeSec, Probe->SelectedDepartureSec, 2.0);
		TestTrue(TEXT("Track detail names the planner selection"),
			Controller.GetTransferPlannerTrackDetail().Contains(TEXT("planner selection")));
		TestTrue(TEXT("Track status shows the auto transfer active"), Controller.GetAutoTransferStatus().Contains(TEXT("AUTO TRANSFER: ON")));
		TestTrue(TEXT("Track progress is in range"), Controller.GetTransferPlannerTrackProgress() >= 0.0f
			&& Controller.GetTransferPlannerTrackProgress() <= 1.0f);
		TestTrue(TEXT("Auto transfer records an execution report"),
			State.bHasExecutionReport && State.ExecutionReport.TaskId.StartsWith(TEXT("auto-transfer"))
				&& State.ExecutionReport.ExecutionState == ECosmFlightTaskState::Executing
				&& State.ExecutionReport.EventLog.Num() >= 2
				&& State.ExecutionReport.EventLog[0].Kind == TEXT("START")
				&& State.ExecutionReport.EventLog[0].Text.Contains(TEXT("capture"))
				&& State.ExecutionReport.EventLog.ContainsByPredicate([](const FCosmExecutionEvent& Event)
				{
					return Event.Kind == TEXT("NODE");
				}));
		if (UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(&Controller))
		{
			const FCosmVisualizationSnapshot PlanSnap = Telemetry->BuildSnapshot(Controller);
			TestTrue(TEXT("Snapshot carries the auto transfer execution report"),
				PlanSnap.bHasExecution && PlanSnap.Execution.TaskId.StartsWith(TEXT("auto-transfer")));
			TestTrue(TEXT("Active planner transfer explains its choice and abort conditions"),
				PlanSnap.Nav.Explanation.Num() >= 4
					&& PlanSnap.Nav.Explanation.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("auto transfer")); })
					&& PlanSnap.Nav.Explanation.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("ABORT IF")); })
					&& PlanSnap.Nav.Explanation.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("EXECUTION")); }));
		}

		// ABORT returns to idle and clears the selected-window override.
		TestTrue(TEXT("Starting a transfer bumps the flight state version"),
			Flight->GetStateVersionFor(&Ship) > PreStartStateVersion);
		TestTrue(TEXT("Pre-start candidates are stale once execution changed the state"),
			Controller.HasStaleTransferCandidates());
		Controller.DisableAutoTransfer();
		TestFalse(TEXT("Abort stops the automatic transfer"), Controller.IsAutoTransferActive());
		const FCosmVesselFlightState& Stopped = Flight->ReadState(&Ship);
		TestTrue(TEXT("Abort marks the execution report aborted with the current state version"),
			Stopped.bHasExecutionReport && Stopped.ExecutionReport.ExecutionState == ECosmFlightTaskState::Aborted
				&& Stopped.ExecutionReport.ActualStateVersion == Stopped.StateVersion
				&& Stopped.ExecutionReport.EventLog.ContainsByPredicate([](const FCosmExecutionEvent& Event)
				{
					return Event.Kind == TEXT("ABORTED");
				}));
		TestFalse(TEXT("Abort clears the selected candidate override"), Stopped.bAutoUseSelectedCandidate);
		TestTrue(TEXT("Abort clears the selected candidate key"), Stopped.AutoSelectedCandidateKey.IsEmpty());
		TestEqual(TEXT("Abort clears the selected capture profile"), Stopped.AutoSelectedCaptureMode, uint8(0));
		TestTrue(TEXT("Abort leaves the previous plan stale until replan"), Controller.HasStaleTransferCandidates());
		Controller.ReplanTransfer();
		TestFalse(TEXT("Replan clears stale candidates"), Controller.HasStaleTransferCandidates());
		if (const FCosmTransferCandidate* Refreshed = Controller.GetSelectedTransferCandidate())
		{
			TestEqual(TEXT("Fresh plan is bound to the current state version"),
				Refreshed->SourceStateVersion, Flight->GetStateVersionFor(&Ship));
			TestTrue(TEXT("Replan advances the plan version"), Refreshed->PlanVersion > PreStartPlanVersion);
			TestFalse(TEXT("Fresh plan is not marked stale"), Refreshed->bStale);
		}
		else
		{
			AddError(TEXT("Replan lost the selected candidate"));
		}

		// Capture variants start and forward their capture profile to the executor.
		auto StartCaptureProfile = [&](ECosmTransferCaptureMode Mode, const TCHAR* Label) -> bool
		{
			const FCosmTransferCandidate* Pick = Controller.GetTransferCandidates().FindByPredicate(
				[Mode](const FCosmTransferCandidate& C)
				{
					return C.bExecutable && C.IsFeasible() && C.CaptureMode == Mode;
				});
			if (!TestNotNull(Label, Pick) || !Controller.SelectTransferCandidate(Pick->Key)) { return false; }
			if (!TestTrue(TEXT("Capture profile candidate starts"), Controller.StartSelectedTransferCandidate())) { return false; }
			const FCosmVesselFlightState& Started = Flight->ReadState(&Ship);
			const bool bOk = Started.bAutoUseSelectedCandidate
				&& Started.AutoSelectedCaptureMode == static_cast<uint8>(Mode)
				&& Controller.IsAutoTransferActive();
			Controller.DisableAutoTransfer();
			return bOk && !Controller.IsAutoTransferActive();
		};
		TestTrue(TEXT("Direct circular candidate starts with its capture profile"),
			StartCaptureProfile(ECosmTransferCaptureMode::DirectCircular, TEXT("Direct circular candidate exists")));
		TestTrue(TEXT("Ellipse-only candidate starts with its capture profile"),
			StartCaptureProfile(ECosmTransferCaptureMode::EllipseOnly, TEXT("Ellipse-only candidate exists")));
		TestTrue(TEXT("Standard ellipse+circularize candidate starts with its capture profile"),
			StartCaptureProfile(ECosmTransferCaptureMode::EllipseCircularize, TEXT("Standard candidate exists")));

		// [7] is the one-click execution path for the selected/recommended planner candidate.
		const FCosmTransferCandidate* HotkeyPick = Controller.GetTransferCandidates().FindByPredicate([](const FCosmTransferCandidate& C)
		{
			return C.bExecutable && C.IsFeasible();
		});
		if (HotkeyPick && TestTrue(TEXT("Select candidate for [7]"), Controller.SelectTransferCandidate(HotkeyPick->Key)))
		{
			TestTrue(TEXT("[7] action binding exists and fires"), InvokeAction(*this, Controller, TEXT("AutoTransfer")));
			const FCosmVesselFlightState& HotkeyState = Flight->ReadState(&Ship);
			TestTrue(TEXT("[7] starts the planner-selected candidate"),
				Controller.IsAutoTransferActive() && HotkeyState.bAutoUseSelectedCandidate);
			TestEqual(TEXT("[7] flies the selected candidate key"),
				HotkeyState.AutoSelectedCandidateKey, Controller.GetTransferPlannerSelectedKey());
			TestTrue(TEXT("[7] armed a real departure node"), HotkeyState.ActiveManeuverNode.bValid);
			Controller.DisableAutoTransfer();
			TestFalse(TEXT("[7] abort stops auto transfer"), Controller.IsAutoTransferActive());
		}

		// ---- warp to the selected window, then close the planner ----
		const FCosmTransferCandidate* WarpPick = Controller.GetTransferCandidates().FindByPredicate([](const FCosmTransferCandidate& C)
		{
			return C.bExecutable && C.IsFeasible() && C.TimeToWindowSec > 10.0;
		});
		if (WarpPick && TestTrue(TEXT("Select warp candidate"), Controller.SelectTransferCandidate(WarpPick->Key)))
		{
			const double WarpDeparture = WarpPick->LegPlans[0].DepartureTimeSec;
			Controller.WarpToSelectedTransferWindow();
			const FCosmVesselFlightState& WarpState = Flight->ReadState(&Ship);
			TestTrue(TEXT("Warp to window engages the transfer-window warp"),
				WarpState.bWarpToTargetActive && WarpState.bWarpToTransferWindow);
			TestEqual(TEXT("Warp target is the selected departure epoch"), WarpState.WarpTargetSec, WarpDeparture, 0.01);
			Controller.CosmTransferClear();
		}
		Controller.CloseTransferPlanner();
		TestFalse(TEXT("Close hides the planner window"), Controller.IsTransferPlannerOpen());
		TestFalse(TEXT("Closed planner stops the map multi-arc preview"), Controller.HasTransferPlannerPreview());
		Controller.OnToggleTransferPlanner();
		TestTrue(TEXT("F3 handler reopens the planner on the navigation target"), Controller.IsTransferPlannerOpen());
		TestEqual(TEXT("Reopened planner keeps the target"), Controller.GetTransferPlannerTarget().Handle, Probe->Target.Handle);
		Controller.CloseTransferPlanner();
		return true;
	}, 120.0);

	Scenario->AddStep(TEXT("starting an interplanetary sibling planner candidate"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!World || !Orbit || !Time || !Ship)
		{
			return true;
		}
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		const FCosmBodyInfo* Ceria = FindBodyByName(Bodies, TEXT("Ceria"));
		if (!TestNotNull(TEXT("Ceria exists"), Ceria))
		{
			return true;
		}
		Controller.OpenTransferPlanner(Ceria->Handle);
		TestTrue(TEXT("Planner opens on the sibling target"), Controller.IsTransferPlannerOpen());
		TestEqual(TEXT("Planner retargets to Ceria"), Controller.GetTransferPlannerTarget().Handle, Ceria->Handle.Handle);
		const TArray<FCosmTransferCandidate>& Candidates = Controller.GetTransferCandidates();
		TestTrue(TEXT("Ceria candidates exist"), Candidates.Num() >= 2);
		const FCosmTransferCandidate* Pick = Candidates.FindByPredicate([](const FCosmTransferCandidate& C)
		{
			return C.bRecommended && C.bExecutable && C.IsFeasible() && !C.Route.IsEmpty()
				&& C.Route[0].Kind == ECosmTransferLegKind::Sibling;
		});
		if (!Pick)
		{
			Pick = Candidates.FindByPredicate([](const FCosmTransferCandidate& C)
			{
				return C.bExecutable && C.IsFeasible() && !C.Route.IsEmpty()
					&& C.Route[0].Kind == ECosmTransferLegKind::Sibling;
			});
		}
		if (!TestNotNull(TEXT("An executable sibling candidate exists"), Pick))
		{
			Controller.CloseTransferPlanner();
			return true;
		}
		const FString PickKey = Pick->Key;
		const double PickDep = Pick->LegPlans[0].DepartureTimeSec;
		const int32 PickLegs = Pick->Route.Num();
		TestTrue(TEXT("Select sibling candidate"), Controller.SelectTransferCandidate(PickKey));
		TestTrue(TEXT("Start sibling candidate succeeds"), Controller.StartSelectedTransferCandidate());
		auto* Flight = World->GetSubsystem<UCosmFlightControlSubsystem>();
		const FCosmVesselFlightState& State = Flight->ReadState(Ship);
		TestTrue(TEXT("Sibling auto transfer is active"), Controller.IsAutoTransferActive());
		TestTrue(TEXT("Sibling executor honours the selected planner window"), State.bAutoUseSelectedCandidate);
		TestEqual(TEXT("Sibling executor records the selected candidate key"), State.AutoSelectedCandidateKey, PickKey);
		TestEqual(TEXT("Sibling route keeps the candidate route length"), State.ActiveRoute.Num(), PickLegs);
		TestTrue(TEXT("Sibling executor armed the escape node"), State.ActiveManeuverNode.bValid);
		TestEqual(TEXT("Sibling escape node sits at the selected departure epoch"),
			State.ActiveManeuverNode.NodeTimeSec, PickDep, 2.0);
		TestTrue(TEXT("Sibling escape node delta-v is finite and positive"),
			State.ActiveManeuverNode.DeltaVMps.Size() > 1.0
				&& FMath::IsFinite(State.ActiveManeuverNode.DeltaVMps.Size()));
		Controller.DisableAutoTransfer();
		TestFalse(TEXT("Sibling abort stops auto transfer"), Controller.IsAutoTransferActive());
		Controller.CloseTransferPlanner();
		return true;
	}, 60.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmTransferCaptureProfilesTest, "CosmFoundry.Flight.TransferCaptureProfiles", GameplayFlags)
bool FCosmTransferCaptureProfilesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FProbe
	{
		bool bEllipseOnlyStarted = false;
		bool bStandardStarted = false;
		double StartWall = 0.0;
	};
	const TSharedRef<FProbe> Probe = MakeShared<FProbe>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]()
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				PC->DisableAutoTransfer();
			}
		}
	});

	Scenario->AddStep(TEXT("capture profiles build profile-specific capture nodes"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		UCosmFlightControlSubsystem* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!Orbit || !Time || !Flight || !Ship) { return false; }
		if (Time->GetUniverseTime() < 2.0) { return false; }
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		const FCosmBodyInfo* Moon = FindBodyByName(Bodies, TEXT("Dustmoon"));
		if (!TestNotNull(TEXT("Dustmoon exists"), Moon)) { return true; }

		auto BuildNode = [&](ECosmTransferCaptureMode Mode, FCosmManeuverNode& OutNode)
		{
			FCosmBodyInfo MoonNow;
			if (!SeedDustmoonArrival(*Ship, *Orbit, *Flight, *Time, Moon->Handle, true, Mode, true, MoonNow))
			{
				return false;
			}
			FString Message;
			const bool bOk = Flight->CreateLunarCaptureNode(*Ship, MoonNow, Message);
			TestTrue(FString::Printf(TEXT("Capture node builds for profile %d"), (int32)Mode), bOk);
			OutNode = Flight->ReadState(Ship).ActiveManeuverNode;
			return bOk;
		};
		FCosmManeuverNode EllipseNode, DirectNode, EllipseOnlyNode;
		const bool bEllipse = BuildNode(ECosmTransferCaptureMode::EllipseCircularize, EllipseNode);
		const bool bDirect = BuildNode(ECosmTransferCaptureMode::DirectCircular, DirectNode);
		const bool bEllipseOnly = BuildNode(ECosmTransferCaptureMode::EllipseOnly, EllipseOnlyNode);
		Controller.DisableAutoTransfer();
		if (!TestTrue(TEXT("All capture profiles build nodes"), bEllipse && bDirect && bEllipseOnly))
		{
			return true;
		}
		const double EllipseDv = EllipseNode.DeltaVMps.Size();
		const double DirectDv = DirectNode.DeltaVMps.Size();
		const double EllipseOnlyDv = EllipseOnlyNode.DeltaVMps.Size();
		UE_LOG(LogTemp, Display, TEXT("CosmPlannerTest: capture dV ellipse=%.1f direct=%.1f ellipseOnly=%.1f"),
			EllipseDv, DirectDv, EllipseOnlyDv);
		TestTrue(TEXT("Ellipse capture node is valid"), EllipseNode.bValid && EllipseDv > 1.0);
		TestTrue(TEXT("Direct circular insertion needs more delta-v than ellipse capture"), DirectDv > EllipseDv + 1.0);
		TestTrue(TEXT("Ellipse-only uses the same capture burn as the standard profile"),
			FMath::IsNearlyEqual(EllipseOnlyDv, EllipseDv, 1.0));
		TestTrue(TEXT("Direct circular insertion result is bound and near-circular"),
			DirectNode.bResultBound && DirectNode.ResultElements.Eccentricity < 0.05);
		TestTrue(TEXT("Ellipse capture result stays eccentric"),
			EllipseNode.bResultBound && EllipseNode.ResultElements.Eccentricity > 0.15);
		return true;
	}, 60.0);

	Scenario->AddStep(TEXT("ellipse-only arrival completes without circularization"),
		[this, Probe](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		UCosmFlightControlSubsystem* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
		if (!Ship || !Orbit || !Time || !Flight) { return true; }
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		const FCosmBodyInfo* Moon = FindBodyByName(Bodies, TEXT("Dustmoon"));
		if (!Moon) { return true; }
		if (!Probe->bEllipseOnlyStarted)
		{
			FCosmBodyInfo MoonNow;
			if (!SeedDustmoonArrival(*Ship, *Orbit, *Flight, *Time, Moon->Handle, false,
				ECosmTransferCaptureMode::EllipseOnly, true, MoonNow))
			{
				return false;
			}
			Probe->bEllipseOnlyStarted = true;
			Probe->StartWall = FPlatformTime::Seconds();
			return false;
		}
		const FCosmVesselFlightState& S = Flight->ReadState(Ship);
		if (S.bAutoTransferActive)
		{
			if (FPlatformTime::Seconds() - Probe->StartWall > 20.0)
			{
				AddError(TEXT("Ellipse-only arrival did not complete"));
				Controller.DisableAutoTransfer();
				return true;
			}
			return false;
		}
		TestTrue(TEXT("Ellipse-only arrival completes at the target"), S.AutoTransferStatus.Contains(TEXT("COMPLETE")));
		TestFalse(TEXT("Ellipse-only arrival arms no circularization node"),
			S.ActiveManeuverNode.bValid || S.bNodeBurnActive || S.bNodeBurnWaiting);
		TestFalse(TEXT("Ellipse-only completion clears the selected candidate override"), S.bAutoUseSelectedCandidate);
		TestEqual(TEXT("Ellipse-only completion resets the capture mode"), S.AutoSelectedCaptureMode, uint8(0));
		TestTrue(TEXT("Completion finalizes the execution report with arrival deviations"),
			S.bHasExecutionReport && S.ExecutionReport.ExecutionState == ECosmFlightTaskState::Completed
				&& S.ExecutionReport.ActualStateVersion == S.StateVersion
				&& S.ExecutionReport.Deviations.ContainsByPredicate([](const FCosmExecutionDeviation& Deviation)
				{
					return Deviation.Id == TEXT("arrival_pe_alt_m") && FMath::IsFinite(Deviation.Planned) && FMath::IsFinite(Deviation.Actual);
				})
				&& S.ExecutionReport.EventLog.ContainsByPredicate([](const FCosmExecutionEvent& Event)
				{
					return Event.Kind == TEXT("COMPLETE") && Event.Text.Contains(TEXT("arrived at"));
				}));
		return true;
	}, 40.0);

	Scenario->AddStep(TEXT("standard arrival arms a circularization burn"),
		[this, Probe](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		UCosmFlightControlSubsystem* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
		if (!Ship || !Orbit || !Time || !Flight) { return true; }
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		const FCosmBodyInfo* Moon = FindBodyByName(Bodies, TEXT("Dustmoon"));
		if (!Moon) { return true; }
		if (!Probe->bStandardStarted)
		{
			FCosmBodyInfo MoonNow;
			if (!SeedDustmoonArrival(*Ship, *Orbit, *Flight, *Time, Moon->Handle, false,
				ECosmTransferCaptureMode::EllipseCircularize, false, MoonNow))
			{
				return false;
			}
			Probe->bStandardStarted = true;
			Probe->StartWall = FPlatformTime::Seconds();
			return false;
		}
		const FCosmVesselFlightState& S = Flight->ReadState(Ship);
		if (S.bAutoTransferActive && S.AutoTransferPhase == 3
			&& !S.ActiveManeuverNode.bValid && !S.bNodeBurnActive && !S.bNodeBurnWaiting)
		{
			if (FPlatformTime::Seconds() - Probe->StartWall > 20.0)
			{
				AddError(TEXT("Standard arrival did not arm circularization"));
				Controller.DisableAutoTransfer();
				return true;
			}
			return false;
		}
		TestTrue(TEXT("Standard arrival arms a circularization burn"),
			S.bAutoCircularizeForArrival || S.ActiveManeuverNode.bValid
				|| S.AutoTransferPhase == 5 || S.AutoTransferPhase == 6
				|| S.bNodeBurnActive || S.bNodeBurnWaiting);
		TestTrue(TEXT("Standard arrival status is populated"), !S.AutoTransferStatus.IsEmpty());
		Controller.DisableAutoTransfer();
		TestFalse(TEXT("Arrival test cleanup stops the auto transfer"), Controller.IsAutoTransferActive());
		return true;
	}, 40.0);

	AddCommand(Scenario);
	return true;
}

#endif
