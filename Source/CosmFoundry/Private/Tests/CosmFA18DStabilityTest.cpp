#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmFlightSurface.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmVabHangar.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselAero.h"

using namespace CosmGameplayTest;

// F/A-18D flight-dynamics check: after a normal takeoff, level off and fly
// hands-off with SAS STABILITY for several seconds, then compare that with
// SAS OFF.  Logs peak/late angular rates, AoA/slip and attitude instead of
// judging only the takeoff rollout.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFA18DStabilityTest, "CosmFoundry.Flight.FA18DStability", GameplayFlags)

bool FCosmFA18DStabilityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FRun
	{
		FCosmBodyHandle Body;
		TWeakObjectPtr<ACosmVabHangar> Hangar;
		bool bBuilt = false;
		FVector SpawnRelPos = FVector::ZeroVector;
		FVector Up = FVector::UpVector;
		FVector Heading = FVector::ForwardVector;
		int32 Phase = 0;
		int32 Sub = 0;
		double PhaseStart = 0.0;
		double HandsStart = 0.0;
		double NextLog = 0.0;
		double MaxSpeed = 0.0;
		double MaxPitch = 0.0;
		double LiftOffSpeed = 0.0;
		bool bUpReleased = false;
		bool bDownPressed = false;
		bool bGearRaised = false;
		bool bSasOffStarted = false;
		TArray<double> StartPos, StartVel;
		// statistics windows
		double MaxOmega[3] = {0, 0, 0};
		double MaxOmegaLate[3] = {0, 0, 0};
		double MaxAoA = 0.0, MinAoA = 999.0, MaxSlip = 0.0, MaxRoll = 0.0, MaxPitchExc = 0.0;
		double LateMaxOmega[3] = {0, 0, 0};
		double LateMaxAoA = 0.0, LateMinAoA = 999.0, LateMaxSlip = 0.0, LateMaxRoll = 0.0;
		int32 Samples = 0, LateSamples = 0;
	};
	const TSharedRef<FRun> Run = MakeShared<FRun>();
	auto* Scenario = new FGameplayScenario(*this);
	auto Now = [](ACosmPlayerController& C) { return C.GetWorld()->GetTimeSeconds(); };

	Scenario->AddStep(TEXT("build F/A-18D, launch and take off under SAS STABILITY"),
		[this, Run, Now](ACosmPlayerController& Controller)
	{
		AVessel* V = Cast<AVessel>(Controller.GetPawn());
		if (!Run->bBuilt)
		{
			UWorld& World = *Controller.GetWorld();
			FCosmBodyInfo Home;
			if (!GetHomeBody(*this, World, Home)) { return true; }
			UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
			if (!TestTrue(TEXT("VAB"), Vab && Vab->EnterVab(&Controller))) { return true; }
			Vab->NewEmptyCraft();
			Vab->SetPendingPart(TEXT("fa18d"));
			Vab->AttachPending(ECosmVabAttach::Root);
			ACosmVabHangar* Hangar = Vab->GetHangar();
			if (!TestNotNull(TEXT("Hangar"), Hangar)) { return true; }
			Vab->StartLaunch();
			Run->bBuilt = true;
			FVector RLoc, RUp, RHeading;
			Hangar->GetRunwayWorld(RLoc, RUp, RHeading);
			Run->Body = Home.Handle;
			Run->Hangar = Hangar;
			Run->Up = RUp.GetSafeNormal();
			Run->Heading = RHeading.GetSafeNormal();
			Run->Phase = 0;
			Run->Samples = 0;
			return false;
		}
		if (!V) { return false; }
		FVector Pos0, Vel0;
		if (!V->GetBodyRelativeState(Run->Body, Pos0, Vel0)) { return false; }
		if (Run->Phase == 0 && Run->Samples == 0)
		{
			Run->SpawnRelPos = Pos0;
			Run->Samples = 1;
			V->SetSasMode(1);
		}
		FVector Pos, Vel;
		if (!V->GetBodyRelativeState(Run->Body, Pos, Vel)) { return false; }
		auto GetState = [&]()
		{
			return FVector::DotProduct(Pos - Run->SpawnRelPos, Run->Up);
		};
		const FQuat Att = V->GetActorQuat();
		const double PitchDeg = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(FVector::DotProduct(Att.GetAxisZ(), Run->Up), -1.0, 1.0)));
		const FVector AirVel = CosmFlightSurface::AirVelocityMps(*V, Pos, Vel);
		const double Speed = AirVel.Size();
		const double VSpd = FVector::DotProduct(Vel, Run->Up);
		Run->MaxSpeed = FMath::Max(Run->MaxSpeed, Speed);
		Run->MaxPitch = FMath::Max(Run->MaxPitch, PitchDeg);
		if (Run->Phase == 0)
		{
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
			V->SetVirtualThrottleAxis(1.0f);
			Run->Phase = 1;
			return false;
		}
		if (Run->Phase == 1)
		{
			if (Speed >= 70.0)
			{
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Pressed, 1.0f));
				Run->Phase = 2;
			}
			return false;
		}
		if (Run->Phase == 2)
		{
			if (!Run->bUpReleased)
			{
				if (PitchDeg >= 11.5)
				{
					Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Released, 0.0f));
					Run->bUpReleased = true;
					Run->PhaseStart = Now(Controller);
				}
				else if (PitchDeg > 18.0)
				{
					TestTrue(TEXT("Rotation overshoot"), false);
					return true;
				}
				return false;
			}
			if (PitchDeg >= 9.0 && !V->IsAircraftGearOnGround() && GetState() > 4.0)
			{
				Run->LiftOffSpeed = Speed;
				if (!Run->bGearRaised)
				{
					V->ToggleAircraftLandingGear();
					Run->bGearRaised = true;
				}
				Run->Sub = 0;
				Run->Phase = 3;
			}
			else if (Now(Controller) - Run->PhaseStart > 12.0)
			{
				TestTrue(FString::Printf(TEXT("Takeoff timed out (speed %.1f pitch %.1f agl %.1f)"), Speed, PitchDeg, GetState()), false);
				return true;
			}
			return false;
		}
		if (Run->Phase == 3)
		{
			// Climb to 500 m AGL, then reduce power and level off.
			if (GetState() < 500.0)
			{
				if (Now(Controller) - Run->PhaseStart > 45.0)
				{
					TestTrue(FString::Printf(TEXT("Climb timed out (speed %.1f pitch %.1f agl %.1f)"), Speed, PitchDeg, GetState()), false);
					return true;
				}
				return false;
			}
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
			V->SetVirtualThrottleAxis(0.8f);
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Down, IE_Pressed, 1.0f));
			Run->bDownPressed = true;
			Run->PhaseStart = Now(Controller);
			Run->Phase = 4;
			return false;
		}
		if (Run->Phase == 4)
		{
			// Ease the nose down to level flight while SAS stability is active.
			if (PitchDeg > 0.7 && Now(Controller) - Run->PhaseStart < 3.0)
			{
				return false;
			}
			if (Run->bDownPressed)
			{
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Down, IE_Released, 0.0f));
				Run->bDownPressed = false;
			}
			Run->HandsStart = Now(Controller);
			AddInfo(FString::Printf(TEXT("FA18D stability: liftoff %.1f m/s, leveled at speed %.1f m/s, pitch %.2f deg, agl %.0f m"),
				Run->LiftOffSpeed, Speed, PitchDeg, GetState()));
			Run->Phase = 5;
			return false;
		}
		// Phase 5: hands-off full-throttle SAS ON for 5 s, then SAS OFF for 8 s.
		if (Run->Phase == 5 || Run->Phase == 6)
		{
			const double T = Now(Controller);
			const FVector Omega = V->GetAngularVelocityLocalRad();
			const double AeroAoA = V->LastAero.AngleOfAttackDeg;
			const double Slip = V->LastAero.SlipDeg;
			const double RollDeg = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(FVector::DotProduct(Att.GetAxisY(), Run->Up), -1.0, 1.0)));
			const double ExcPitch = FMath::Abs(PitchDeg);
			if (Run->Phase == 5)
			{
				const double Elapsed = T - Run->HandsStart;
				for (int32 A = 0; A < 3; ++A) { Run->MaxOmega[A] = FMath::Max(Run->MaxOmega[A], FMath::Abs(Omega[A])); }
				Run->MaxAoA = FMath::Max(Run->MaxAoA, AeroAoA);
				Run->MinAoA = FMath::Min(Run->MinAoA, AeroAoA);
				Run->MaxSlip = FMath::Max(Run->MaxSlip, FMath::Abs(Slip));
				Run->MaxRoll = FMath::Max(Run->MaxRoll, FMath::Abs(RollDeg));
				Run->MaxPitchExc = FMath::Max(Run->MaxPitchExc, ExcPitch);
				// Late window: last 3 s of the 6 s window
				if (Elapsed > 2.0)
				{
					Run->LateSamples++;
					for (int32 A = 0; A < 3; ++A) { Run->LateMaxOmega[A] = FMath::Max(Run->LateMaxOmega[A], FMath::Abs(Omega[A])); }
					Run->LateMaxAoA = FMath::Max(Run->LateMaxAoA, AeroAoA);
					Run->LateMinAoA = FMath::Min(Run->LateMinAoA, AeroAoA);
					Run->LateMaxSlip = FMath::Max(Run->LateMaxSlip, FMath::Abs(Slip));
					Run->LateMaxRoll = FMath::Max(Run->LateMaxRoll, FMath::Abs(RollDeg));
				}
				Run->Samples++;
				if (Elapsed < 4.0) { return false; }
				AddInfo(FString::Printf(TEXT("FA18D SAS-ON 4s: maxRate(yaw/pitch/roll) %.3f/%.3f/%.3f rad/s, lateMax %.3f/%.3f/%.3f, AoA %.2f..%.2f (late %.2f..%.2f), slip max %.2f, roll max %.2f, pitch max %.2f, speed %.1f"),
					Run->MaxOmega[0], Run->MaxOmega[1], Run->MaxOmega[2],
					Run->LateMaxOmega[0], Run->LateMaxOmega[1], Run->LateMaxOmega[2],
					Run->MinAoA, Run->MaxAoA, Run->LateMinAoA, Run->LateMaxAoA,
					Run->MaxSlip, Run->MaxRoll, Run->MaxPitchExc, Speed));
				TestTrue(TEXT("Hands-off SAS STABILITY keeps pitch/roll/yaw rates damped (no severe oscillation)"),
					Run->LateMaxOmega[0] < 0.15 && Run->LateMaxOmega[1] < 0.15 && Run->LateMaxOmega[2] < 0.20
					&& Run->LateMaxSlip < 4.0 && Run->LateMaxRoll < 20.0 && Run->LateMaxAoA < 14.0);
				// Now switch SAS OFF and keep hands off for 4 s.
				for (int32 A = 0; A < 3; ++A) { Run->MaxOmega[A] = 0.0; Run->LateMaxOmega[A] = 0.0; }
				Run->MaxAoA = 0.0; Run->MinAoA = 999.0; Run->MaxSlip = 0.0; Run->MaxRoll = 0.0; Run->MaxPitchExc = 0.0;
				Run->Samples = 0; Run->LateSamples = 0;
				Run->NextLog = 0.0;
				V->SetSasMode(0);
				Run->HandsStart = T;
				Run->Phase = 6;
				Run->Sub = 0;
				return false;
			}
			// Phase 6: SAS OFF, 0.35 s roll kick (A) then 8 s hands-off.
			if (Run->Sub == 0)
			{
				if (T - Run->HandsStart < 0.4) { return false; }
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Pressed, 1.0f));
				Run->PhaseStart = T;
				Run->Sub = 1;
				return false;
			}
			if (Run->Sub == 1)
			{
				if (T - Run->PhaseStart < 0.35) { return false; }
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Released, 0.0f));
				for (int32 A = 0; A < 3; ++A) { Run->MaxOmega[A] = 0.0; Run->LateMaxOmega[A] = 0.0; }
				Run->MaxAoA = 0.0; Run->MinAoA = 999.0; Run->MaxSlip = 0.0; Run->MaxRoll = 0.0; Run->MaxPitchExc = 0.0;
				Run->Samples = 0; Run->LateSamples = 0; Run->NextLog = 0.0;
				Run->HandsStart = T;
				Run->Sub = 2;
				return false;
			}
			const double Elapsed = T - Run->HandsStart;
			for (int32 A = 0; A < 3; ++A) { Run->MaxOmega[A] = FMath::Max(Run->MaxOmega[A], FMath::Abs(Omega[A])); }
			Run->MaxAoA = FMath::Max(Run->MaxAoA, AeroAoA);
			Run->MinAoA = FMath::Min(Run->MinAoA, AeroAoA);
			Run->MaxSlip = FMath::Max(Run->MaxSlip, FMath::Abs(Slip));
			Run->MaxRoll = FMath::Max(Run->MaxRoll, FMath::Abs(RollDeg));
			Run->MaxPitchExc = FMath::Max(Run->MaxPitchExc, ExcPitch);
			if (Elapsed >= Run->NextLog)
			{
				Run->NextLog += 0.5;
				const FCosmAirframeControlState& C = V->GetAircraftControlState();
				const FVector TA = V->LastAero.TorqueLocalNm;
				AddInfo(FString::Printf(TEXT("  SAS-OFF trace t=%.1fs V=%.1f M=%.3f slip=%.2f pitch=%.1f aoa=%.1f roll=%.1f omega=(%.3f,%.3f,%.3f) stab L/R=%.1f/%.1f ail L/R=%.1f/%.1f rud L/R=%.1f/%.1f flaps=%.1f/%.1f slats=%.1f brake=%.1f | aeroT=(%.0f,%.0f,%.0f)"),
					Elapsed, Speed, V->LastAero.Mach, V->LastAero.SlipDeg, PitchDeg, AeroAoA, RollDeg, Omega.X, Omega.Y, Omega.Z,
					C.StabilatorL, C.StabilatorR, C.AileronL, C.AileronR, C.RudderL, C.RudderR, C.FlapL, C.FlapR, C.SlatL, C.SpeedBrakeDeg,
					TA.X, TA.Y, TA.Z));
			}
			if (Elapsed > 6.0)
			{
				Run->LateSamples++;
				for (int32 A = 0; A < 3; ++A) { Run->LateMaxOmega[A] = FMath::Max(Run->LateMaxOmega[A], FMath::Abs(Omega[A])); }
				Run->LateMaxAoA = FMath::Max(Run->LateMaxAoA, AeroAoA);
				Run->LateMinAoA = FMath::Min(Run->LateMinAoA, AeroAoA);
				Run->LateMaxSlip = FMath::Max(Run->LateMaxSlip, FMath::Abs(Slip));
				Run->LateMaxRoll = FMath::Max(Run->LateMaxRoll, FMath::Abs(RollDeg));
			}
			Run->Samples++;
			if (Elapsed < 8.0) { return false; }
			const FCosmAirframeControlState& CFinal = V->GetAircraftControlState();
			const double FinalSurfDeg = FMath::Max3(
				FMath::Max(FMath::Abs(CFinal.StabilatorL), FMath::Abs(CFinal.StabilatorR)),
				FMath::Max(FMath::Abs(CFinal.AileronL), FMath::Abs(CFinal.AileronR)),
				FMath::Max(FMath::Abs(CFinal.RudderL), FMath::Abs(CFinal.RudderR)));
			AddInfo(FString::Printf(TEXT("FA18D SAS-OFF roll-kick + 8s hands-off: maxRate(yaw/pitch/roll) %.3f/%.3f/%.3f rad/s, lateMax %.3f/%.3f/%.3f, AoA %.2f..%.2f (late %.2f..%.2f), slip max %.2f, roll max %.2f, pitch max %.2f, speed %.1f, VSpd %.1f, finalSurfacesMax %.2f deg"),
				Run->MaxOmega[0], Run->MaxOmega[1], Run->MaxOmega[2],
				Run->LateMaxOmega[0], Run->LateMaxOmega[1], Run->LateMaxOmega[2],
				Run->MinAoA, Run->MaxAoA, Run->LateMinAoA, Run->LateMaxAoA,
				Run->MaxSlip, Run->MaxRoll, Run->MaxPitchExc, Speed, VSpd, FinalSurfDeg));
			TestTrue(TEXT("SAS OFF roll kick damps without a violent sustained roll/yaw/pitch oscillation"),
				Run->LateMaxOmega[0] < 0.15 && Run->LateMaxOmega[1] < 0.15 && Run->LateMaxOmega[2] < 0.20
				&& Run->LateMaxSlip < 4.0 && Run->MaxAoA < 25.0);
			TestTrue(TEXT("SAS OFF hands-off returns the FBW stabilators, ailerons and rudders to neutral"),
				FinalSurfDeg < 0.5 && CFinal.FlapL < 0.5 && CFinal.FlapR < 0.5);
			return true;
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
