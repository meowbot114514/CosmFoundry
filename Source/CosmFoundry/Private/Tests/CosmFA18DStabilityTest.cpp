#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmBodyFrame.h"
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

namespace
{
	struct FNoSasAircraftRun
	{
		bool bVectoring = false;
		int32 Phase = 0;
		double PhaseStart = 0.0;
		FVector RateAtPress = FVector::ZeroVector;
		double RollRate = 0.0;
		double PitchRate = 0.0;
		double YawRate = 0.0;
		double AileronMax = 0.0;
		double StabilatorMax = 0.0;
		double RudderMax = 0.0;
		FVector GimbalAtPitch = FVector::ZeroVector;
		FVector GimbalAtYaw = FVector::ZeroVector;
		double AileronL = 0.0;
		double AileronR = 0.0;
		double AeroTorqueZ = 0.0;
		double SaTorqueZ = 0.0;
		FVector RateCmdAtRoll = FVector::ZeroVector;
		FVector MaxTorqueAtRoll = FVector::ZeroVector;
		double Speed = 0.0;
	};

	FGameplayScenario* MakeNoSasAircraftScenario(FAutomationTestBase& Test, const TCHAR* PartId)
	{
		const bool bVectoring = FString(PartId) == TEXT("f35a");
		const TSharedRef<FNoSasAircraftRun> Run = MakeShared<FNoSasAircraftRun>();
		Run->bVectoring = bVectoring;
		auto* Scenario = new FGameplayScenario(Test);
		Scenario->AddStep(TEXT("launch the single-piece aircraft and place it in high-speed SAS-off flight"),
			[&Test, Run, PartId](ACosmPlayerController& Controller) -> bool
		{
			UWorld& World = *Controller.GetWorld();
			FCosmBodyInfo Home;
			if (!GetHomeBody(Test, World, Home)) { return true; }
			UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
			if (!Test.TestTrue(TEXT("Enter VAB"), Vab && Vab->EnterVab(&Controller))) { return true; }
			Vab->NewEmptyCraft();
			Vab->SetPendingPart(PartId);
			Vab->AttachPending(ECosmVabAttach::Root);
			Vab->StartLaunch();
			AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
			if (!Test.TestNotNull(TEXT("Controlled aircraft"), Ship)) { return true; }
			Ship->SetLandedSleep(false);
			Ship->SetSasMode(0);
			Ship->SetAutomationCommand({});
			Ship->CutThrottle();
			Ship->StopRcs();
			Ship->SetRcsEnabled(false);
			const FVector Up(1.0, 0.0, 0.0);
			const FVector Heading(0.0, 1.0, 0.0);
			const FVector RelPos = Up * (Home.SurfaceRadiusM + 5000.0);
			const FVector Spin = FCosmBodyFrame::AngularVelocityRadPerSec(Home.RotationPeriodSec, Home.AxialTiltDeg);
			const FVector SurfaceVel = FCosmBodyFrame::SurfaceVelocityMps(Home.UniPosM + RelPos, Home.UniPosM, Spin);
			Ship->SetBodyRelativeState(Home.Handle, RelPos, SurfaceVel + Heading * 330.0);
			Ship->AlignToRunway(Up, Heading);
			Ship->SetVirtualAttitude(0.0f, 0.0f, 0.0f);
			Ship->SetPilotThrottle(0.95);
			if (Ship->IsAircraftGearCommandDown()) { Ship->ToggleAircraftLandingGear(); }
			Run->PhaseStart = World.GetTimeSeconds();
			Run->Phase = 1;
			return true;
		});
		Scenario->AddStep(TEXT("verify SAS-off roll, pitch and yaw response and their control effectors"),
			[&Test, Run](ACosmPlayerController& Controller) -> bool
		{
			AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
			if (!Test.TestNotNull(TEXT("Aircraft pawn"), Ship)) { return true; }
			const double Now = Controller.GetWorld()->GetTimeSeconds();
			const auto Pressure = [&Controller](const FKey& Key)
			{
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1.0f));
			};
			const auto Release = [&Controller](const FKey& Key)
			{
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0.0f));
			};
			const auto Advance = [Run, Now]()
			{
				Run->PhaseStart = Now;
				++Run->Phase;
			};
			const FCosmAirframeControlState Surfaces = Ship->GetAircraftControlState();
			const FVector Omega = Ship->GetAngularVelocityLocalRad();
			const FVector Gimbal = Ship->GetEngineGimbalDeflectionRad();
			if (Run->Phase == 4)
			{
				if (FMath::Abs(Gimbal.X) > FMath::Abs(Run->GimbalAtPitch.X)) { Run->GimbalAtPitch.X = Gimbal.X; }
			}
			if (Run->Phase == 6)
			{
				if (FMath::Abs(Gimbal.Y) > FMath::Abs(Run->GimbalAtYaw.Y)) { Run->GimbalAtYaw.Y = Gimbal.Y; }
			}
			if (Run->Phase == 1)
			{
				if (Now - Run->PhaseStart < 1.5) { return false; }
				Run->Speed = Ship->LastAero.SpeedMps;
				Test.TestTrue(FString::Printf(TEXT("Aircraft is airborne at high speed (aero speed %.1f m/s, gearOnGround %d, landedSleep %d)"),
					Run->Speed, Ship->IsAircraftGearOnGround() ? 1 : 0, Ship->IsLandedSleeping() ? 1 : 0),
					Run->Speed > 150.0 && !Ship->IsAircraftGearOnGround());
				Run->RateAtPress = Omega;
				Pressure(EKeys::A);
				Advance();
				return false;
			}
			if (Run->Phase == 2)
			{
				if (Now - Run->PhaseStart < 0.6) { return false; }
				Run->RollRate = Omega.Z - Run->RateAtPress.Z;
				Run->AileronL = Surfaces.AileronL;
				Run->AileronR = Surfaces.AileronR;
				Run->AileronMax = FMath::Max(FMath::Abs(Surfaces.AileronL), FMath::Abs(Surfaces.AileronR));
				Run->AeroTorqueZ = Ship->LastAero.TorqueLocalNm.Z;
				Run->SaTorqueZ = Ship->GetLastAttitudeTorqueLocalNm().Z;
				Run->RateCmdAtRoll = Ship->GetLastRateCommandLocalRad();
				Run->MaxTorqueAtRoll = Ship->GetActuatorAuthority().MaxTorqueNm;
				Release(EKeys::A);
				Advance();
				return false;
			}
			if (Run->Phase == 3)
			{
				if (Now - Run->PhaseStart < 0.4) { return false; }
				Run->RateAtPress = Omega;
				Pressure(EKeys::Up);
				Advance();
				return false;
			}
			if (Run->Phase == 4)
			{
				if (Now - Run->PhaseStart < 0.6) { return false; }
				Run->PitchRate = Omega.Y - Run->RateAtPress.Y;
				Run->StabilatorMax = FMath::Max(FMath::Abs(Surfaces.StabilatorL), FMath::Abs(Surfaces.StabilatorR));
				Release(EKeys::Up);
				Advance();
				return false;
			}
			if (Run->Phase == 5)
			{
				if (Now - Run->PhaseStart < 0.4) { return false; }
				Run->RateAtPress = Omega;
				Pressure(EKeys::Right);
				Advance();
				return false;
			}
			if (Run->Phase == 6)
			{
				if (Now - Run->PhaseStart < 0.6) { return false; }
				Run->YawRate = Omega.X - Run->RateAtPress.X;
				Run->RudderMax = FMath::Max(FMath::Abs(Surfaces.RudderL), FMath::Abs(Surfaces.RudderR));
				Release(EKeys::Right);
				Advance();
				return false;
			}
			if (Now - Run->PhaseStart < 0.4) { return false; }
			Test.AddInfo(FString::Printf(
				TEXT("NoSAS %s: speed=%.1f roll=%.3f rad/s rateCmd=(%.3f,%.3f,%.3f) ailL/R=%.1f/%.1f deg aeroMz=%.0f saMz=%.0f maxTqZ=%.0f pitch=%.3f stab=%.1f gimbalX=%.2f deg yaw=%.3f rud=%.1f gimbalY=%.2f deg"),
				Run->bVectoring ? TEXT("F-35A") : TEXT("F/A-18D"), Run->Speed,
				Run->RollRate, Run->RateCmdAtRoll.X, Run->RateCmdAtRoll.Y, Run->RateCmdAtRoll.Z,
				Run->AileronL, Run->AileronR, Run->AeroTorqueZ, Run->SaTorqueZ, Run->MaxTorqueAtRoll.Z,
				Run->PitchRate, Run->StabilatorMax,
				FMath::RadiansToDegrees(Run->GimbalAtPitch.X), Run->YawRate, Run->RudderMax,
				FMath::RadiansToDegrees(Run->GimbalAtYaw.Y)));
			Test.TestTrue(TEXT("SAS-off roll input produces a visible roll-rate change"), FMath::Abs(Run->RollRate) > 0.05);
			Test.TestTrue(TEXT("SAS-off pitch input produces a visible pitch-rate change"), FMath::Abs(Run->PitchRate) > 0.04);
			Test.TestTrue(TEXT("SAS-off yaw input produces a visible yaw-rate change"), FMath::Abs(Run->YawRate) > 0.03);
			if (Run->bVectoring)
			{
				Test.TestTrue(TEXT("F-35A thrust vectoring responds to pitch input"),
					FMath::Abs(Run->GimbalAtPitch.X) > FMath::DegreesToRadians(0.5));
				Test.TestTrue(TEXT("F-35A thrust vectoring responds to yaw input"),
					FMath::Abs(Run->GimbalAtYaw.Y) > FMath::DegreesToRadians(0.5));
			}
			else
			{
				Test.TestTrue(TEXT("F/A-18D ailerons deflect for roll input"), Run->AileronMax > 3.0);
				Test.TestTrue(TEXT("F/A-18D stabilators deflect for pitch input"), Run->StabilatorMax > 3.0);
				Test.TestTrue(TEXT("F/A-18D rudders deflect for yaw input"), Run->RudderMax > 3.0);
			}
			return true;
		}, 20.0);
		return Scenario;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmF35ANoSasControlTest, "CosmFoundry.Flight.F35ANoSasControl", GameplayFlags)
bool FCosmF35ANoSasControlTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddCommand(MakeNoSasAircraftScenario(*this, TEXT("f35a")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFA18DNoSasControlTest, "CosmFoundry.Flight.FA18DNoSasControl", GameplayFlags)
bool FCosmFA18DNoSasControlTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddCommand(MakeNoSasAircraftScenario(*this, TEXT("fa18d")));
	return true;
}

#endif
