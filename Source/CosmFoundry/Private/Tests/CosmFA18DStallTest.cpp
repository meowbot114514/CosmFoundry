#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmFlightSurface.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmVabHangar.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselAero.h"

using namespace CosmGameplayTest;

// F/A-18D stall recovery: take off, climb, idle the engine and pull into a
// stall with SAS OFF; hold back stick for 2 s, then release and verify the
// aircraft noses over and recovers instead of departing into an unrecoverable
// falling leaf / tumble.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFA18DStallTest, "CosmFoundry.Flight.FA18DStall", GameplayFlags)

bool FCosmFA18DStallTest::RunTest(const FString& Parameters)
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
		double PhaseStart = 0.0;
		double NextLog = 0.0;
		double LiftOffSpeed = 0.0;
		double StallEntrySpeed = 0.0;
		double StallEntryAlt = 0.0;
		double StallEntryAoA = 0.0;
		bool bUpReleased = false;
		bool bGearRaised = false;
		bool bDownPressed = false;
		bool bRollKeyDown = false;
		bool bPullStarted = false;
		// stall-hold window
		double HoldMaxAoA = 0.0, HoldMaxPitch = 0.0, HoldMaxRoll = 0.0, HoldMaxSlip = 0.0;
		double HoldMaxRate[3] = {0, 0, 0};
		// recovery window
		double RecMaxAoA = 0.0, RecMinAoA = 999.0, RecMaxRoll = 0.0, RecMaxSlip = 0.0, RecMaxPitch = 0.0;
		double FinalAoA = 0.0, FinalPitch = 0.0, FinalRoll = 0.0, FinalSpeed = 0.0, FinalAgl = 0.0;
		double FinalSurfDeg = 0.0;
		int32 Samples = 0;
	};
	const TSharedRef<FRun> Run = MakeShared<FRun>();
	auto* Scenario = new FGameplayScenario(*this);
	auto Now = [](ACosmPlayerController& C) { return C.GetWorld()->GetTimeSeconds(); };

	Scenario->AddStep(TEXT("build and fly the F/A-18D into a stall, hold back stick, release and recover"),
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
		const double RollDeg = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(FVector::DotProduct(Att.GetAxisY(), Run->Up), -1.0, 1.0)));
		const FVector AirVel = CosmFlightSurface::AirVelocityMps(*V, Pos, Vel);
		const double Speed = AirVel.Size();
		const double AGL = GetState();
		const double AeroAoA = V->LastAero.AngleOfAttackDeg;
		const double Slip = V->LastAero.SlipDeg;
		const FVector Omega = V->GetAngularVelocityLocalRad();
		const FCosmAirframeControlState& Ctrl = V->GetAircraftControlState();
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
			if (PitchDeg >= 9.0 && !V->IsAircraftGearOnGround() && AGL > 4.0)
			{
				Run->LiftOffSpeed = Speed;
				if (!Run->bGearRaised)
				{
					V->ToggleAircraftLandingGear();
					Run->bGearRaised = true;
				}
				Run->Phase = 3;
			}
			else if (Now(Controller) - Run->PhaseStart > 12.0)
			{
				TestTrue(FString::Printf(TEXT("Takeoff timed out (speed %.1f pitch %.1f agl %.1f)"), Speed, PitchDeg, AGL), false);
				return true;
			}
			return false;
		}
		if (Run->Phase == 3)
		{
			// Climb to 800 m AGL, then level off with moderate power.
			if (AGL < 800.0)
			{
				if (Now(Controller) - Run->PhaseStart > 55.0)
				{
					TestTrue(FString::Printf(TEXT("Climb timed out (speed %.1f pitch %.1f agl %.1f)"), Speed, PitchDeg, AGL), false);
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
			if (PitchDeg > 0.7 && Now(Controller) - Run->PhaseStart < 3.0) { return false; }
			if (Run->bDownPressed)
			{
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Down, IE_Released, 0.0f));
				Run->bDownPressed = false;
			}
			// Idle the engine and pull up to a ~28 deg climb, then hold that attitude
			// hands-off while the speed bleeds off into the stall.
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Pressed, 1.0f));
			V->SetPilotThrottle(0.0);
			Run->PhaseStart = Now(Controller);
			Run->NextLog = 0.0;
			Run->Phase = 5;
			AddInfo(FString::Printf(TEXT("FA18D stall: leveled at %.0f m AGL, speed %.1f m/s, pitch %.2f deg; idle + climb to bleed speed"),
				AGL, Speed, PitchDeg));
			return false;
		}
		if (Run->Phase == 5)
		{
			const double T = Now(Controller) - Run->PhaseStart;
			if (PitchDeg >= 28.0)
			{
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Released, 0.0f));
				Run->PhaseStart = Now(Controller);
				Run->NextLog = 0.0;
				Run->Phase = 6;
				AddInfo(FString::Printf(TEXT("FA18D stall: climb attitude %.1f deg at %.1f m/s, throttle %.2f, %.0f m AGL; holding attitude to decelerate"),
					PitchDeg, Speed, V->GetThrottle(), AGL));
				return false;
			}
			if (T > 8.0)
			{
				TestTrue(FString::Printf(TEXT("Climb attitude not reached (speed %.1f aoa %.1f pitch %.1f agl %.0f)"), Speed, AeroAoA, PitchDeg, AGL), false);
				return true;
			}
			return false;
		}
		if (Run->Phase == 6)
		{
			const double T = Now(Controller) - Run->PhaseStart;
			if (T >= Run->NextLog)
			{
				Run->NextLog += 1.0;
				AddInfo(FString::Printf(TEXT("  stall-decel t=%.1fs speed=%.1f aoa=%.1f pitch=%.1f agl=%.0f"),
					T, Speed, AeroAoA, PitchDeg, AGL));
			}
			if (!Run->bPullStarted && Speed <= 112.0)
			{
				Run->bPullStarted = true;
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Pressed, 1.0f));
				AddInfo(FString::Printf(TEXT("FA18D stall: pull-up at %.1f m/s, aoa %.1f, pitch %.1f, %.0f m AGL"),
					Speed, AeroAoA, PitchDeg, AGL));
			}
			if (AeroAoA >= 25.0)
			{
				Run->StallEntrySpeed = Speed;
				Run->StallEntryAlt = AGL;
				Run->StallEntryAoA = AeroAoA;
				// Worst case: SAS OFF at stall entry, full back stick and a brief roll
				// input to seed the falling-leaf asymmetry.
				V->SetSasMode(0);
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Pressed, 1.0f));
				Run->bRollKeyDown = true;
				Run->PhaseStart = Now(Controller);
				Run->NextLog = 0.0;
				Run->Phase = 7;
				AddInfo(FString::Printf(TEXT("FA18D stall: entry at %.1f m/s, aoa %.1f deg, %.0f m AGL, pitch %.1f deg; SAS OFF + full back stick"),
					Speed, AeroAoA, AGL, PitchDeg));
				return false;
			}
			if (T > 35.0 || AGL < 250.0)
			{
				TestTrue(FString::Printf(TEXT("Stall entry timed out or too low (speed %.1f aoa %.1f pitch %.1f agl %.0f)"), Speed, AeroAoA, PitchDeg, AGL), false);
				return true;
			}
			return false;
		}
		if (Run->Phase == 7)
		{
			// Hold full back stick for 2 s with SAS OFF after stall entry.
			const double T = Now(Controller) - Run->PhaseStart;
			if (Run->bRollKeyDown && T >= 0.35)
			{
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Released, 0.0f));
				Run->bRollKeyDown = false;
			}
			Run->HoldMaxAoA = FMath::Max(Run->HoldMaxAoA, AeroAoA);
			Run->HoldMaxPitch = FMath::Max(Run->HoldMaxPitch, FMath::Abs(PitchDeg));
			Run->HoldMaxRoll = FMath::Max(Run->HoldMaxRoll, FMath::Abs(RollDeg));
			Run->HoldMaxSlip = FMath::Max(Run->HoldMaxSlip, FMath::Abs(Slip));
			for (int32 A = 0; A < 3; ++A) { Run->HoldMaxRate[A] = FMath::Max(Run->HoldMaxRate[A], FMath::Abs(Omega[A])); }
			if (T >= Run->NextLog)
			{
				Run->NextLog += 0.5;
				AddInfo(FString::Printf(TEXT("  stall-hold t=%.1fs speed=%.1f aoa=%.1f pitch=%.1f roll=%.1f slip=%.1f agl=%.0f rate=(%.2f,%.2f,%.2f) stab=%.1f/%.1f ail=%.1f/%.1f rud=%.1f/%.1f slat=%.1f"),
					T, Speed, AeroAoA, PitchDeg, RollDeg, Slip, AGL, Omega.X, Omega.Y, Omega.Z,
					Ctrl.StabilatorL, Ctrl.StabilatorR, Ctrl.AileronL, Ctrl.AileronR, Ctrl.RudderL, Ctrl.RudderR, Ctrl.SlatL));
			}
			if (T >= 2.0)
			{
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Released, 0.0f));
				if (Run->bRollKeyDown)
				{
					Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Released, 0.0f));
					Run->bRollKeyDown = false;
				}
				Run->PhaseStart = Now(Controller);
				Run->NextLog = 0.0;
				Run->Phase = 8;
			}
			return false;
		}
		if (Run->Phase == 8)
		{
			// Release the stick and let the airframe recover hands-off (SAS OFF).
			const double T = Now(Controller) - Run->PhaseStart;
			Run->RecMaxAoA = FMath::Max(Run->RecMaxAoA, AeroAoA);
			Run->RecMinAoA = FMath::Min(Run->RecMinAoA, AeroAoA);
			Run->RecMaxRoll = FMath::Max(Run->RecMaxRoll, FMath::Abs(RollDeg));
			Run->RecMaxSlip = FMath::Max(Run->RecMaxSlip, FMath::Abs(Slip));
			Run->RecMaxPitch = FMath::Max(Run->RecMaxPitch, FMath::Abs(PitchDeg));
			if (T >= Run->NextLog)
			{
				Run->NextLog += 0.5;
				AddInfo(FString::Printf(TEXT("  stall-recover t=%.1fs speed=%.1f aoa=%.1f pitch=%.1f roll=%.1f slip=%.1f agl=%.0f rate=(%.2f,%.2f,%.2f) stab=%.1f/%.1f ail=%.1f/%.1f rud=%.1f/%.1f"),
					T, Speed, AeroAoA, PitchDeg, RollDeg, Slip, AGL, Omega.X, Omega.Y, Omega.Z,
					Ctrl.StabilatorL, Ctrl.StabilatorR, Ctrl.AileronL, Ctrl.AileronR, Ctrl.RudderL, Ctrl.RudderR));
			}
			if (T < 6.0) { return false; }
			Run->FinalAoA = AeroAoA;
			Run->FinalPitch = PitchDeg;
			Run->FinalRoll = RollDeg;
			Run->FinalSpeed = Speed;
			Run->FinalAgl = AGL;
			// HALF-flap aileron droop (symmetric 15 deg at low speed) is not a roll
			// command; neutral means stabilators/rudders at zero and ailerons level.
			Run->FinalSurfDeg = FMath::Max3(
				FMath::Max(FMath::Abs(Ctrl.StabilatorL), FMath::Abs(Ctrl.StabilatorR)),
				FMath::Abs(Ctrl.AileronL - Ctrl.AileronR),
				FMath::Max(FMath::Abs(Ctrl.RudderL), FMath::Abs(Ctrl.RudderR)));
			AddInfo(FString::Printf(TEXT("FA18D stall summary: entry V=%.1f aoa=%.1f agl=%.0f; hold maxAoA %.1f pitch %.1f roll %.1f slip %.1f rates %.2f/%.2f/%.2f; recover final V=%.1f aoa=%.1f pitch=%.1f roll=%.1f agl=%.0f maxAoA %.1f maxRoll %.1f maxSlip %.1f surfaces %.2f deg"),
				Run->StallEntrySpeed, Run->StallEntryAoA, Run->StallEntryAlt,
				Run->HoldMaxAoA, Run->HoldMaxPitch, Run->HoldMaxRoll, Run->HoldMaxSlip,
				Run->HoldMaxRate[0], Run->HoldMaxRate[1], Run->HoldMaxRate[2],
				Run->FinalSpeed, Run->FinalAoA, Run->FinalPitch, Run->FinalRoll, Run->FinalAgl,
				Run->RecMaxAoA, Run->RecMaxRoll, Run->RecMaxSlip, Run->FinalSurfDeg));
			TestTrue(TEXT("Stall entry reaches a meaningful post-stall AoA without a tumble"),
				Run->StallEntryAoA >= 25.0 && Run->HoldMaxAoA > 25.0 && Run->HoldMaxAoA < 65.0
				&& Run->HoldMaxPitch < 80.0);
			TestTrue(FString::Printf(TEXT("Roll kick seeds a lateral asymmetry (max roll %.1f deg, slip %.1f deg)"),
				Run->HoldMaxRoll, Run->HoldMaxSlip), Run->HoldMaxRoll > 1.5 || Run->HoldMaxSlip > 0.5);
			TestTrue(TEXT("Holding back stick post-stall stays in a bounded falling stall, not a lateral departure"),
				Run->HoldMaxRoll < 60.0 && Run->HoldMaxSlip < 30.0);
			TestTrue(TEXT("Releasing the stick at stall noses over and recovers to attached flow"),
				Run->RecMaxAoA < 70.0 && Run->FinalAoA < 16.0 && Run->FinalPitch < 45.0
				&& Run->RecMaxRoll < 60.0 && Run->RecMaxSlip < 25.0 && Run->FinalAgl > 150.0);
			TestTrue(TEXT("SAS OFF recovery returns surfaces to neutral"), Run->FinalSurfDeg < 1.0);
			return true;
		}
		return true;
	}, 120.0);
	AddCommand(Scenario);
	return true;
}

#endif
