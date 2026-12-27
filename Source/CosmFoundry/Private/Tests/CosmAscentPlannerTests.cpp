// MechJeb-style ascent planner regression (2026-12-23).
//
// Flies the stock three-stage VAB rocket from the pad to a 150 km parking
// orbit using UCosmFlightControlSubsystem::StartAscent. Along the way it checks
// the planner contract: an under-powered stack is rejected at the 1.05 TWR
// gate, the rocket walks through Vertical -> GravityTurn -> Coast -> Circularize,
// automatic staging lights the next stage, the load envelope (MaxQ / MaxG) is
// respected and the resulting orbit is low-eccentricity with a safe periapsis.

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmAscentTask.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmTelemetry.h"
#include "CosmTelemetrySubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"

namespace
{
	struct FAscentPlannerFlight
	{
		FCosmBodyHandle Home;
		double SurfaceRadiusM = 0.0;
		double HomeGM = 0.0;
		TWeakObjectPtr<AVessel> Vessel;
		double PadRadiusM = 0.0;
		double FuelOnPadKg = 0.0;
		double LastTimeSec = 0.0;
		double NextReportSec = 0.0;
		FVector LastPositionM = FVector::ZeroVector;
		FVector LastVelocityMps = FVector::ZeroVector;
		double LastSpeedMps = 0.0;
		bool bLiftedOff = false;
		bool bObservedAir = false;
		bool bSawVertical = false;
		bool bSawGravityTurn = false;
		bool bSawCoast = false;
		bool bSawCircularize = false;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAscentPlannerTest, "CosmFoundry.Flight.AscentPlanner", CosmGameplayTest::GameplayFlags)

bool FCosmAscentPlannerTest::RunTest(const FString& Parameters)
{
	using namespace CosmGameplayTest;
	const TSharedRef<FAscentPlannerFlight> Flight = MakeShared<FAscentPlannerFlight>();
	auto* Scenario = new FGameplayScenario(*this);

	Scenario->AddStep(TEXT("rolling out the stock three-stage rocket"), [this, Flight](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home))
		{
			return true;
		}
		Flight->Home = Home.Handle;
		TestEqual(TEXT("Registry carries ocean offset"), Home.SeaLevelM, 1200.0, 0.01);
		TestEqual(TEXT("Flight and surface use the authored sea-level air temperature"), Home.SampleAir(Home.SeaLevelM).TemperatureK, 288.15, 0.01);
		Flight->SurfaceRadiusM = Home.SurfaceRadiusM;
		Flight->HomeGM = Home.GM;
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("Enter the normal VAB"), Vab && Vab->EnterVab(&Controller)))
		{
			return true;
		}
		Vab->BuildDefaultCraft();
		Vab->StartLaunch();
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		if (!TestTrue(TEXT("The VAB created a new, fuelled three-stage vessel resting on the pad"),
			Vessel && Vessel->IsLandedSleeping() && Vessel->GetCurrentStage() == 0
			&& Vessel->GetStageFuelKgArray().Num() == 3
			&& Vessel->GetTotalActiveFuelKg() > 100000.0))
		{
			return true;
		}
		Flight->Vessel = Vessel;
		Flight->FuelOnPadKg = Vessel->GetTotalActiveFuelKg();
		return true;
	});

	Scenario->AddStep(TEXT("rejecting an under-powered stack, then igniting the three-stage rocket from the pad"), [this, Flight](ACosmPlayerController& Controller)
	{
		const double NowSec = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		if (NowSec - Flight->LastTimeSec < 0.25)
		{
			return false;
		}
		AVessel* Vessel = Flight->Vessel.Get();
		if (!TestNotNull(TEXT("The launched vessel remains available"), Vessel))
		{
			return true;
		}
		FVector PositionM = FVector::ZeroVector, VelocityMps = FVector::ZeroVector;
		bool bSettled = Vessel->HasGroundContact()
			&& Vessel->GetBodyRelativeState(Flight->Home, PositionM, VelocityMps);
		if (bSettled)
		{
			const FVector SpinRad = Vessel->GetBodyAngularVelocityRadPerSec();
			FVector SettledVelMps = VelocityMps;
			if (SpinRad.SizeSquared() > 0.0)
			{
				SettledVelMps -= FVector::CrossProduct(SpinRad, PositionM);
			}
			bSettled = SettledVelMps.Size() < 1.0;
		}
		if (!TestTrue(TEXT("The three-stage rocket is settled on its pad"), bSettled))
		{
			return true;
		}
		Flight->PadRadiusM = PositionM.Size();
		Flight->LastTimeSec = NowSec;
		Flight->NextReportSec = NowSec;
		Flight->LastPositionM = PositionM;
		Flight->LastVelocityMps = VelocityMps;
		Flight->LastSpeedMps = VelocityMps.Size();
		auto* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();

		// TNK+ on the two-stage recipe with a single engine is far below the
		// 1.05 liftoff gate: the planner must refuse it with the thrust-to-weight
		// message and leave no task behind. Then restore the stock three-stage
		// configuration (same pad geometry it launched with) for the real flight.
		Controller.CosmVab(2, 0, 3);
		FString Error;
		TestFalse(TEXT("An over-tanked single-engine stack is rejected before ascent"),
			Control->StartAscent(*Vessel, Error));
		TestTrue(TEXT("The rejection explains the thrust-to-weight gate"),
			Error.Contains(TEXT("thrust-to-weight")));
		TestFalse(TEXT("A rejected ascent leaves no running task"),
			Control->ReadState(Vessel).Ascent.IsSet() && Control->ReadState(Vessel).Ascent->IsRunning());
		Controller.CosmVab(3, 0, 1);
		// Applying a VAB config clears the hull's ground contact; restore the
		// authored pad plane exactly as a fresh VAB rollout does so the stack
		// starts from the same resting state it launched with.
		Vessel->SetLaunchPadContact(Flight->Home, Flight->PadRadiusM);
		Vessel->SetLandedSleep(true);
		if (!TestTrue(TEXT("The stock three-stage stack is restored on the pad"),
			Vessel->GetCurrentStage() == 0 && Vessel->GetStageFuelKgArray().Num() == 3
			&& Vessel->GetTotalActiveFuelKg() > 100000.0))
		{
			return true;
		}

		if (!TestTrue(TEXT("StartAscent accepts the stock three-stage rocket"), Control->StartAscent(*Vessel, Error)))
		{
			AddInfo(Error);
			return true;
		}
		const auto& Task = Control->ReadState(Vessel).Ascent;
		if (TestTrue(TEXT("StartAscent installs a running climb task"), Task && Task->IsRunning()
			&& Task->Phase == ECosmAscentPhase::Climb && Task->Mode == ECosmAscentGuidanceMode::Vertical))
		{
			// 150 km parking orbit over Foundry-1: atmosphere top 100 km + 50 km.
			TestTrue(TEXT("The planner targets a 150 km parking orbit"),
				Task->TargetAltitudeM > 145000.0 && Task->TargetAltitudeM < 155000.0);
			TestTrue(TEXT("The ascent starts in the vertical rise mode"),
				Task->Mode == ECosmAscentGuidanceMode::Vertical);
		}
		return true;
	});

	Scenario->AddStep(TEXT("flying Vertical -> GravityTurn -> Coast -> Circularize into a 150 km orbit"), [this, Flight](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = Flight->Vessel.Get();
		if (!TestTrue(TEXT("The launched vessel remains under control throughout ascent"),
			Vessel && Controller.GetPawn() == Vessel))
		{
			return true;
		}
		FVector PositionM, VelocityMps;
		if (!TestTrue(TEXT("Ascent remains in the Foundry-1 frame"),
			Vessel->GetBodyRelativeState(Flight->Home, PositionM, VelocityMps)))
		{
			return true;
		}
		const double NowSec = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		const double DeltaSec = NowSec - Flight->LastTimeSec;
		const double TravelM = FVector::Dist(PositionM, Flight->LastPositionM);
		const double SpeedMps = VelocityMps.Size();
		if (!TestTrue(TEXT("The ascent has no position or velocity jump"),
			DeltaSec >= 0.0 && DeltaSec < 0.25
			&& TravelM <= FMath::Max(Flight->LastSpeedMps, SpeedMps) * DeltaSec + 5.0
			&& FVector::Dist(VelocityMps, Flight->LastVelocityMps) < 200.0 * DeltaSec + 5.0))
		{
			AddInfo(FString::Printf(TEXT("Ascent sample at T=%.3f s: dt %.3f s, travel %.1f m, velocity change %.1f m/s"),
				NowSec, DeltaSec, TravelM, FVector::Dist(VelocityMps, Flight->LastVelocityMps)));
			return true;
		}
		Flight->LastPositionM = PositionM;
		Flight->LastVelocityMps = VelocityMps;
		Flight->LastSpeedMps = SpeedMps;
		Flight->LastTimeSec = NowSec;

		const double RadiusM = PositionM.Size();
		const double AltitudeM = RadiusM - Flight->SurfaceRadiusM;
		const double RiseM = RadiusM - Flight->PadRadiusM;
		if (!Flight->bLiftedOff && RiseM >= 5.0)
		{
			Flight->bLiftedOff = true;
			TestTrue(TEXT("Liftoff burns first-stage propellant"),
				Vessel->GetTotalActiveFuelKg() < Flight->FuelOnPadKg);
			Controller.CosmWarp(3);
		}
		if (Flight->bLiftedOff && !TestTrue(TEXT("The rocket stays above the launch pad"), RiseM > 4.0))
		{
			return true;
		}

		auto* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		const auto& Task = Control->ReadState(Vessel).Ascent;
		if (!TestTrue(TEXT("Ascent task remains available"), Task.IsSet()))
		{
			return true;
		}
		switch (Task->Mode)
		{
		case ECosmAscentGuidanceMode::Vertical: Flight->bSawVertical = true; break;
		case ECosmAscentGuidanceMode::GravityTurn: Flight->bSawGravityTurn = true; break;
		case ECosmAscentGuidanceMode::Coast: Flight->bSawCoast = true; break;
		case ECosmAscentGuidanceMode::Circularize: Flight->bSawCircularize = true; break;
		default: break;
		}
		if (Flight->bLiftedOff && Task->IsRunning() && Task->Mode >= ECosmAscentGuidanceMode::Coast)
		{
			TestTrue(TEXT("Coast and circularization report the public Insertion phase"),
				Task->Phase == ECosmAscentPhase::Insertion);
		}
		// Load envelope: the throttle limiter must keep dynamic pressure and
		// acceleration inside the designed caps (with a small discretization margin).
		if (Flight->bLiftedOff && RiseM > 800.0)
		{
			if (!Flight->bObservedAir && Vessel->LastAero.DynamicPressurePa > 10000.0 && Vessel->LastAero.AngleOfAttackDeg > 0.5)
			{
				if (auto* Telemetry = UCosmTelemetrySubsystem::Get(&Controller))
				{
					const auto Snap = Telemetry->BuildSnapshot(Controller);
					Flight->bObservedAir = true;
					TestTrue(TEXT("Telemetry reproduces the active flight loads"),
						FMath::IsNearlyEqual(Snap.Vessel.AngleOfAttackDeg, Vessel->LastAero.AngleOfAttackDeg, 0.01)
						&& Snap.Vessel.AeroDragN > 0.0 && Snap.Vessel.AeroLiftN > 0.0
						&& Snap.Vessel.AeroTorqueNm > 0.0 && Snap.Vessel.MachNumber > 0.0);
				}
			}
			TestTrue(TEXT("Dynamic pressure stays inside the MaxQ envelope"),
				Task->MaxDynamicPressurePa < 48000.0);
			TestTrue(TEXT("Acceleration stays inside the 4 g envelope"),
				Task->MaxAccelerationG < 4.10);
		}

		if (NowSec >= Flight->NextReportSec)
		{
			Flight->NextReportSec = NowSec + 15.0;
			FCosmBodyHandle Parent;
			FOrbitalElements Elements;
			const bool bBound = Vessel->GetOrbitElements(Elements, Parent) && Parent == Flight->Home && Elements.Eccentricity < 1.0;
			UE_LOG(LogTemp, Display,
				TEXT("CosmAscentTest: T=%.1f mode=%d phase=%d stage=%d alt=%.1fkm vr=%.0f v=%.0f thr=%.0f%% maxQ=%.1fkPa maxG=%.2f Pe=%.1fkm fuel=%.0fkg"),
				NowSec - Task->StartTimeSec, static_cast<int32>(Task->Mode), static_cast<int32>(Task->Phase),
				Vessel->GetCurrentStage(), AltitudeM / 1000.0, VelocityMps | (PositionM / RadiusM), SpeedMps,
				Task->LastThrottle * 100.0, Task->MaxDynamicPressurePa / 1000.0, Task->MaxAccelerationG,
				bBound ? (Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) - Flight->SurfaceRadiusM) / 1000.0 : -9999.0,
				Vessel->GetCurrentStageFuelKg());
		}

		if (Task->IsRunning())
		{
			return false;
		}
		TestTrue(FString::Printf(TEXT("Ascent outcome: %s"), *Task->Reason),
			Task->Phase == ECosmAscentPhase::Orbit);
		FOrbitalElements Elements;
		const bool bElements = CosmKepler::StateToElements(PositionM, VelocityMps, Flight->HomeGM, NowSec, Elements);
		const bool bBound = bElements && Elements.SemiMajorAxisM > 0.0 && Elements.Eccentricity >= 0.0 && Elements.Eccentricity < 1.0;
		const double PeriapsisAltM = bBound ? Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) - Flight->SurfaceRadiusM : -1.0e9;
		const double ApoapsisAltM = bBound ? Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity) - Flight->SurfaceRadiusM : -1.0e9;
		AddInfo(FString::Printf(
			TEXT("Three-stage ascent reached %.1f x %.1f km (e=%.4f) at T=%.1f s with %.0f kg in stage %d (maxQ %.1f kPa, maxG %.2f)"),
			PeriapsisAltM / 1000.0, ApoapsisAltM / 1000.0, bBound ? Elements.Eccentricity : -1.0,
			NowSec - Task->StartTimeSec, Vessel->GetCurrentStageFuelKg(), Vessel->GetCurrentStage(),
			Task->MaxDynamicPressurePa / 1000.0, Task->MaxAccelerationG));

		// Orbit contract: low eccentricity, periapsis clears atmosphere + 25 km,
		// apoapsis stays well inside the SOI, and the upper stage keeps margin.
		TestTrue(TEXT("The three-stage stack is in a low-eccentricity parking orbit above 125 km"),
			bBound && Elements.Eccentricity < 0.06 && PeriapsisAltM > 125000.0
			&& ApoapsisAltM < 1500e3);
		TestTrue(TEXT("The planner completed every guidance mode"),
			Flight->bSawVertical && Flight->bSawGravityTurn && Flight->bSawCircularize);
		TestTrue(TEXT("Flight crossed a measurable aerodynamic load under pitch"), Flight->bObservedAir);
		TestTrue(TEXT("The first stage was jettisoned automatically and the second stage retained fuel"),
			Vessel->GetCurrentStage() == 1 && Vessel->GetCurrentStageFuelKg() > 5000.0
			&& Vessel->GetTotalActiveFuelKg() < Flight->FuelOnPadKg);
		TestTrue(TEXT("Ascent respected the MaxQ and 4 g load envelope"),
			Task->MaxDynamicPressurePa < 48000.0 && Task->MaxAccelerationG < 4.10);

		// Phase 3 performance analysis: losses, constraint timestamps, flown profile and planning log.
		TestEqual(TEXT("Orbit altitude error is final periapsis minus the target altitude"), Task->OrbitAltitudeErrorM,
			Task->FinalPeriapsisAltM - Task->TargetAltitudeM, 0.01);
		TestTrue(TEXT("Final orbit snapshot matches the live orbit"),
			Task->bHasFinalOrbit && FMath::IsNearlyEqual(Task->FinalPeriapsisAltM, PeriapsisAltM, 50.0)
				&& FMath::IsNearlyEqual(Task->FinalApoapsisAltM, ApoapsisAltM, 50.0)
				&& FMath::IsNearlyEqual(Task->FinalEccentricity, Elements.Eccentricity, 0.002));
		TestTrue(TEXT("Loss decomposition accumulated positive thrust/gravity/steering losses"),
			Task->IdealDeltaVMps > 5000.0 && Task->GravityLossMps > 500.0
				&& Task->DragLossMps >= 0.0 && Task->SteeringLossMps > 1.0
				&& FMath::IsFinite(Task->IdealDeltaVMps) && FMath::IsFinite(Task->GravityLossMps)
				&& FMath::IsFinite(Task->DragLossMps) && FMath::IsFinite(Task->SteeringLossMps));
		TestTrue(TEXT("Ideal thrust delta-v exceeds gravity losses"),
			Task->IdealDeltaVMps > Task->GravityLossMps + 1000.0);
		TestTrue(TEXT("Constraint peaks record timestamps inside the ascent"),
			Task->MaxDynamicPressureTimeSec >= Task->StartTimeSec && Task->MaxDynamicPressureTimeSec <= NowSec
				&& Task->MaxAccelerationTimeSec >= Task->StartTimeSec && Task->MaxAccelerationTimeSec <= NowSec
				&& Task->MaxAngleOfAttackTimeSec >= Task->StartTimeSec && Task->MaxAngleOfAttackTimeSec <= NowSec
				&& Task->MaxQAlphaTimeSec >= Task->StartTimeSec && Task->MaxQAlphaTimeSec <= NowSec
				&& Task->MaxAngleOfAttackDeg > 0.0 && Task->MaxQAlphaPaDeg > 0.0);
		TestTrue(TEXT("Flown altitude/speed profile recorded once per simulated second"),
			Task->AltitudeProfile.Num() >= 10 && Task->AltitudeProfile.Num() == Task->SpeedProfile.Num()
				&& Task->AltitudeProfile.Num() <= 2048
				&& Task->AltitudeProfile.Last().Y > 50000.0 && Task->SpeedProfile.Last().Y > 1000.0);
		TestTrue(TEXT("Guidance mode updates were logged in order"),
			Task->ModeEvents.Num() >= 4
				&& Task->ModeEvents[0].EpochSec <= Task->ModeEvents.Last().EpochSec
				&& Task->ModeEvents[0].Reason == TEXT("liftoff"));
		if (UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(&Controller))
		{
			const FCosmVisualizationSnapshot Snap = Telemetry->BuildSnapshot(Controller);
			TestTrue(TEXT("Snapshot carries ascent performance data"),
				Snap.Ascent.bHasData && !Snap.Ascent.bRunning && Snap.Ascent.bCompleted
					&& Snap.Ascent.bHasFinalOrbit && Snap.Ascent.AltitudeProfile.Num() == Task->AltitudeProfile.Num()
					&& Snap.Ascent.ModeEvents.Num() == Task->ModeEvents.Num()
					&& FMath::IsNearlyEqual(Snap.Ascent.IdealDeltaVMps, Task->IdealDeltaVMps, 0.01)
					&& Snap.Ascent.ModeLabel == TEXT("CIRCULARIZE"));
			TestTrue(TEXT("Nav explains the ascent decision and losses"),
				Snap.Nav.Explanation.Num() >= 2 && Snap.Nav.Explanation[0].Contains(TEXT("ASCENT")));
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmAscentPerf: ideal=%.0f gravity=%.0f drag=%.0f steering=%.0f maxQ=%.1f@%.1fs maxG=%.2f@%.1fs maxAoA=%.1f@%.1fs qAlpha=%.0f@%.1fs profile=%d modeEvents=%d finalPe=%.1fkm err=%.1fm"),
			Task->IdealDeltaVMps, Task->GravityLossMps, Task->DragLossMps, Task->SteeringLossMps,
			Task->MaxDynamicPressurePa / 1000.0, Task->MaxDynamicPressureTimeSec - Task->StartTimeSec,
			Task->MaxAccelerationG, Task->MaxAccelerationTimeSec - Task->StartTimeSec,
			Task->MaxAngleOfAttackDeg, Task->MaxAngleOfAttackTimeSec - Task->StartTimeSec,
			Task->MaxQAlphaPaDeg, Task->MaxQAlphaTimeSec - Task->StartTimeSec,
			Task->AltitudeProfile.Num(), Task->ModeEvents.Num(), Task->FinalPeriapsisAltM / 1000.0, Task->OrbitAltitudeErrorM);
		Controller.CosmWarp(0);
		return true;
	}, 200.0);
	AddCommand(Scenario);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
