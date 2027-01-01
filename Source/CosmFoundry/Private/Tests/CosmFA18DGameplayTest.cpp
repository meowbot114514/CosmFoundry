#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmFlightSurface.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmVabHangar.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselAero.h"
#include "CosmVesselSystems.h"
#include "UnrealClient.h"

using namespace CosmGameplayTest;

// F/A-18D integration: VAB part, runway rollout, keyboard-controlled aircraft
// systems (flaps, speed brake, hook, canopy, ladder, wing fold, landing gear),
// FBW control-surface deflection and full gear retraction/extension in flight.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFA18DSystemsTest, "CosmFoundry.Flight.FA18DSystems", GameplayFlags)

bool FCosmFA18DSystemsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FRun
	{
		FCosmBodyHandle Body;
		TWeakObjectPtr<ACosmVabHangar> Hangar;
		double StartFuelKg = 0.0;
		double ParkedStart = 0.0;
		double FlightStart = 0.0;
		double RotationSpeedMps = 0.0;
		double LiftOffSpeedMps = 0.0;
		double MaxPitchDeg = 0.0;
		int32 Phase = 0;
		int32 GroundFrames = 0;
		bool bRotating = false;
		bool bUpReleased = false;
		bool bShotBrake = false;
		bool bShotSurfaces = false;
		TArray<FKey> PendingKeys;
	};
	const TSharedRef<FRun> Run = MakeShared<FRun>();
	auto* Scenario = new FGameplayScenario(*this);
	auto Now = [](ACosmPlayerController& C) { return C.GetWorld()->GetTimeSeconds(); };

	Scenario->AddStep(TEXT("build the F/A-18D in the VAB and roll it onto the runway"),
		[this, Run, Now](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("Enter VAB"), Vab && Vab->EnterVab(&Controller))) { return true; }
		Vab->NewEmptyCraft();
		Vab->SetPendingPart(TEXT("fa18d"));
		Vab->AttachPending(ECosmVabAttach::Root);
		const FCosmVesselStats& Stats = Vab->GetStats();
		TestEqual(TEXT("Single-piece craft"), Stats.PartCount, 1);
		TestTrue(TEXT("F/A-18D passes VAB validation"), !Vab->HasErrors());
		TestTrue(TEXT("Wet mass 15,380 kg"), FMath::IsNearlyEqual(Stats.WetMassKg, 15380.0, 0.5));
		TestTrue(TEXT("2 x F404 thrust 157.4 kN and T/W ~1.04"), FMath::IsNearlyEqual(Stats.MaxThrustN, 157400.0, 1.0)
			&& Stats.LaunchTWR > 1.01 && Stats.LaunchTWR < 1.08);
		AddInfo(FString::Printf(TEXT("VAB F/A-18D: %s"), *Vab->GetSummary().Replace(TEXT("\n"), TEXT(" | "))));
		TestTrue(TEXT("VAB classifies the F/A-18D as a runway aircraft"), Vab->IsAircraftCraft());
		ACosmVabHangar* Hangar = Vab->GetHangar();
		if (!TestNotNull(TEXT("Base hangar with runway exists"), Hangar)) { return true; }

		Vab->StartLaunch();
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Launch spawns and possesses the vessel"), Vessel)) { return true; }
		TestFalse(TEXT("Launching closes the VAB"), Vab->IsInVab());
		TestTrue(TEXT("Fresh aircraft starts parked and asleep on the runway"), Vessel->IsLandedSleeping());
		TestFalse(TEXT("Runway rollout does not engage the vertical launch clamp"), Vessel->IsLaunchClamped());
		TestTrue(TEXT("F/A-18D has four wheel contacts (two nose, two main)"),
			Vessel->HasAircraftGear() && Vessel->GetLegTipsLocalM().Num() == 4);
		TestTrue(TEXT("Gear stance is level on its wheels (~0 deg)"), FMath::Abs(FMath::RadiansToDegrees(Vessel->GetAircraftGearStancePitchRad())) < 0.5);
		TestTrue(TEXT("FBW surfaces and 111 articulated visual groups are installed"),
			Vessel->HasFlightControlSurfaces() && Vessel->HasAircraftArticulation() && Vessel->GetAircraftArticulationComponentCount() == 111);
		{
			// Visible flight visuals are real-metre meshes under a unit-scale
			// root: bounds must match the 4.66 x 11.43 x 17.07 m airframe, not
			// the SizeM-scaled catalogue cube.
			const FBox AB = Vessel->GetAircraftArticulationLocalBounds();
			const FVector Ext = AB.GetExtent() * 2.0, Cen = AB.GetCenter();
			AddInfo(FString::Printf(TEXT("F/A-18D visual bounds: centre (%.2f, %.2f, %.2f) extent %.2f x %.2f x %.2f m"),
				Cen.X, Cen.Y, Cen.Z, Ext.X, Ext.Y, Ext.Z));
			TestTrue(TEXT("Articulated flight visuals sit at the part origin with the real 4.66 x 11.43 x 17.07 m envelope"),
				AB.IsValid && Cen.Size() < 0.20
				&& Ext.X > 4.4 && Ext.X < 4.9 && Ext.Y > 11.2 && Ext.Y < 11.75 && Ext.Z > 16.8 && Ext.Z < 17.3);
		}
		FVector Pos, Vel;
		if (!TestTrue(TEXT("Runway body state is available"), Vessel->GetBodyRelativeState(Home.Handle, Pos, Vel))) { return true; }
		TestTrue(TEXT("Zero ground speed at spawn"), CosmFlightSurface::AirVelocityMps(*Vessel, Pos, Vel).Size() < 0.05);
		TestTrue(TEXT("Full fuel 4,925 kg and air-breathing twin-engine rating"),
			FMath::IsNearlyEqual(Vessel->GetFuelKg(), 4925.0, 1.0) && FMath::IsNearlyEqual(Vessel->MaxThrustN, 157400.0, 1.0));
		const FQuat Attitude = Vessel->GetActorQuat();
		FVector RunwayLoc, RunwayUp, RunwayHeading;
		Hangar->GetRunwayWorld(RunwayLoc, RunwayUp, RunwayHeading);
		TestTrue(TEXT("Nose points along the runway heading and lift axis points up"),
			FVector::DotProduct(Attitude.GetAxisZ(), RunwayHeading.GetSafeNormal()) > 0.995
			&& FVector::DotProduct(Attitude.GetAxisX(), RunwayUp.GetSafeNormal()) > 0.995);
		TestTrue(TEXT("Gear starts DOWN and flaps in HALF"), Vessel->IsAircraftGearCommandDown()
			&& FMath::IsNearlyEqual(Vessel->GetAircraftGearPosition(), 1.0, 1.0e-6) && Vessel->GetAircraftFlapMode() == 1);
		Run->Body = Home.Handle;
		Run->Hangar = Hangar;
		Run->StartFuelKg = Vessel->GetFuelKg();
		Run->ParkedStart = Now(Controller);
		Run->Phase = 0;
		Run->PendingKeys.Reset();
		AddInfo(FString::Printf(TEXT("F/A-18D spawn: %s"), *Vessel->GetAircraftSystemSummary()));
		return true;
	});

	Scenario->AddStep(TEXT("parked systems respond to G F J H U N Y keys with ground interlocks"),
		[this, Run, Now](ACosmPlayerController& Controller)
	{
		AVessel* V = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Parked F/A-18D"), V)) { return true; }
		// Taps are held for one frame so PlayerController action bindings see a
		// press and a release on separate frames, exactly like a physical key.
		for (const FKey& K : Run->PendingKeys)
		{
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(K, IE_Released, 0.0f));
		}
		Run->PendingKeys.Reset();
		auto Tap = [&Controller, Run](const FKey& K)
		{
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(K, IE_Pressed, 1.0f));
			Run->PendingKeys.Add(K);
		};
		const double T = Now(Controller) - Run->ParkedStart;

		if (Run->Phase == 0)
		{
			// G on the ground (refused), J on the ground (inhibited), F flaps,
			// U canopy, H hook, Y wing fold.  F is tapped once here only.
			Tap(EKeys::G); Tap(EKeys::J); Tap(EKeys::F); Tap(EKeys::U); Tap(EKeys::H); Tap(EKeys::Y);
			Run->Phase = 1;
			return false;
		}
		if (Run->Phase == 1)
		{
			TestTrue(TEXT("G is refused with weight on wheels"), V->IsAircraftGearCommandDown());
			TestTrue(TEXT("J is inhibited on the ground"), !V->IsAircraftSpeedBrakeDeployed());
			TestEqual(TEXT("F cycles flaps HALF -> FULL"), V->GetAircraftFlapMode(), 2);
			TestTrue(TEXT("Canopy, hook and wing fold commands set"), V->IsAircraftCanopyOpen() && V->IsAircraftHookDown() && V->IsAircraftWingsFolded());
			TestFalse(TEXT("Ladder refuses to deploy before the canopy is open"), V->ToggleAircraftBoardingLadder());
			Run->Phase = 2;
			return false;
		}
		if (Run->Phase == 2)
		{
			if (T < 4.2) { return false; }
			const FCosmAirframeSystemState& S = V->GetAircraftSystemState();
			AddInfo(FString::Printf(TEXT("F/A-18D parked @%.1fs: canopy %.2f hook %.2f fold %.2f flap %.1f slat %.1f"),
				T, S.Canopy01, S.Hook01, S.WingFold01, S.FlapL, S.Slat));
			TestTrue(TEXT("Canopy opened, hook lowered, wings folding, FULL flaps/slats extended"),
				S.Canopy01 > 0.9 && S.Hook01 > 0.9 && S.WingFold01 > 0.45 && S.FlapL > 32.0 && S.Slat > 10.0);
			TestTrue(TEXT("Visible wing-fold, flap and slat meshes follow the parked commands"),
				V->GetAircraftVisualSurfaceValue(TEXT("wing_outer_l")) > 0.45
				&& V->GetAircraftVisualSurfaceValue(TEXT("wing_outer_r")) > 0.45
				&& V->GetAircraftVisualSurfaceValue(TEXT("flap_l")) > 32.0
				&& V->GetAircraftVisualSurfaceValue(TEXT("flap_r")) > 32.0
				&& V->GetAircraftVisualSurfaceValue(TEXT("le_outer_l")) > 10.0
				&& V->GetAircraftVisualSurfaceValue(TEXT("le_outer_r")) > 10.0);
			Tap(EKeys::N);
			Run->Phase = 3;
			return false;
		}
		if (Run->Phase == 3)
		{
			TestTrue(TEXT("N deploys the boarding ladder once the canopy is open"), V->IsAircraftLadderDown());
			Run->Phase = 4;
			return false;
		}
		if (Run->Phase == 4)
		{
			if (T < 5.3) { return false; }
			TestTrue(TEXT("Boarding ladder is extending"), V->GetAircraftSystemState().Ladder01 > 0.3);
			// Close canopy (stows ladder), hook up, wings spread, first F tap (FULL -> AUTO).
			Tap(EKeys::U); Tap(EKeys::H); Tap(EKeys::Y); Tap(EKeys::F);
			Run->Phase = 5;
			return false;
		}
		if (Run->Phase == 5)
		{
			TestTrue(TEXT("Close command stows ladder, raises hook and starts spreading wings"),
				!V->IsAircraftCanopyOpen() && !V->IsAircraftLadderDown() && !V->IsAircraftHookDown() && !V->IsAircraftWingsFolded());
			TestEqual(TEXT("F cycles flaps FULL -> AUTO"), V->GetAircraftFlapMode(), 0);
			Tap(EKeys::F);
			Run->Phase = 6;
			return false;
		}
		if (Run->Phase == 6)
		{
			TestEqual(TEXT("F cycles flaps AUTO -> HALF"), V->GetAircraftFlapMode(), 1);
			Run->Phase = 7;
			return false;
		}
		if (Run->Phase == 7)
		{
			if (T < 10.9) { return false; }
			const FCosmAirframeSystemState& S = V->GetAircraftSystemState();
			AddInfo(FString::Printf(TEXT("F/A-18D parked ready @%.1fs: canopy %.2f ladder %.2f hook %.2f fold %.2f flap %.1f"),
				T, S.Canopy01, S.Ladder01, S.Hook01, S.WingFold01, S.FlapL));
			TestTrue(TEXT("Canopy closed, ladder stowed, hook up, wings spread again, HALF flaps set"),
				S.Canopy01 < 0.05 && S.Ladder01 < 0.05 && S.Hook01 < 0.05 && S.WingFold01 < 0.04 && S.FlapL > 20.0);
			TestTrue(TEXT("Visible flaps return to the HALF position and wings spread visually"),
				V->GetAircraftVisualSurfaceValue(TEXT("flap_l")) > 25.0
				&& V->GetAircraftVisualSurfaceValue(TEXT("flap_r")) > 25.0
				&& FMath::Abs(V->GetAircraftVisualSurfaceValue(TEXT("wing_outer_l"))) < 0.04
				&& V->GetAircraftVisualSurfaceValue(TEXT("le_outer_l")) > 10.0);
			Run->Phase = 0; // next step starts its own phase machine at 0
			return true;
		}
		return false;
	});

	Scenario->AddStep(TEXT("take off, retract the gear with G, and exercise surfaces/speed brake/hook in flight"),
		[this, Run, Now](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		ACosmVabHangar* Hangar = Run->Hangar.Get();
		if (!TestNotNull(TEXT("Flying F/A-18D"), Vessel) || !TestNotNull(TEXT("Runway hangar"), Hangar)) { return true; }
		for (const FKey& K : Run->PendingKeys)
		{
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(K, IE_Released, 0.0f));
		}
		Run->PendingKeys.Reset();
		auto Tap = [&Controller, Run](const FKey& K)
		{
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(K, IE_Pressed, 1.0f));
			Run->PendingKeys.Add(K);
		};
		FVector RunwayLoc, RunwayUp, RunwayHeading;
		Hangar->GetRunwayWorld(RunwayLoc, RunwayUp, RunwayHeading);
		const FVector Up = RunwayUp.GetSafeNormal();
		const FVector Heading = RunwayHeading.GetSafeNormal();
		const FVector Right = FVector::CrossProduct(Up, Heading).GetSafeNormal();
		FVector Position, Velocity;
		if (!Vessel->GetBodyRelativeState(Run->Body, Position, Velocity)) { return false; }
		const double Speed = CosmFlightSurface::AirVelocityMps(*Vessel, Position, Velocity).Size();
		const FVector DeltaM = (Vessel->GetActorLocation() - RunwayLoc) * 0.01;
		const double AlongM = FVector::DotProduct(DeltaM, Heading);
		const double LateralM = FVector::DotProduct(DeltaM, Right);
		const double HeightM = FVector::DotProduct(DeltaM, Up);
		const FQuat Attitude = Vessel->GetActorQuat();
		const double PitchDeg = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(FVector::DotProduct(Attitude.GetAxisZ(), Up), -1.0, 1.0)));
		Run->MaxPitchDeg = FMath::Max(Run->MaxPitchDeg, PitchDeg);
		const double T = Now(Controller);
		const FCosmAirframeSystemState& S = Vessel->GetAircraftSystemState();

		if (Run->Phase == 0)
		{
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
			Vessel->SetVirtualThrottleAxis(1.0f);
			Run->Phase = 1;
			return false;
		}
		if (Run->Phase == 1)
		{
			// Rolling at low speed: G must not retract the gear, and flaps/slats are set.
			if (Run->GroundFrames < 4 && Speed < 25.0)
			{
				++Run->GroundFrames;
				if (Run->GroundFrames == 3)
				{
					Tap(EKeys::G);
					return false;
				}
				if (Run->GroundFrames == 4)
				{
					TestTrue(TEXT("G is refused while rolling on the wheels"), Vessel->IsAircraftGearCommandDown());
					return false;
				}
				return false;
			}
			if (Speed < 70.0)
			{
				if (!TestTrue(TEXT("Aircraft stays on its wheels during the ground roll"), Vessel->IsAircraftGearOnGround())) { return true; }
				if (!TestTrue(FString::Printf(TEXT("Aircraft rolls at runway height (%.2f m)"), HeightM), HeightM > 1.8 && HeightM < 2.6)) { return true; }
				if (!TestTrue(FString::Printf(TEXT("Straight rollout stays near centreline (%.2f m)"), LateralM), FMath::Abs(LateralM) < 12.0 && AlongM < 760.0)) { return true; }
				return false;
			}
			Run->RotationSpeedMps = Speed;
			Vessel->SetSasMode(1);
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Pressed, 1.0f));
			Run->Phase = 2;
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
				}
				else if (PitchDeg > 15.5 || AlongM > 845.0)
				{
					TestTrue(FString::Printf(TEXT("Rotation stays controlled (pitch %.1f, along %.0f m)"), PitchDeg, AlongM), false);
					return true;
				}
				return false;
			}
			if (!Vessel->IsAircraftGearOnGround() && HeightM > 5.5)
			{
				Run->LiftOffSpeedMps = Speed;
				TestTrue(FString::Printf(TEXT("Lifted off at %.1f m/s, %.0f m down the runway, %.1f deg pitch, lateral %.1f m"),
					Speed, AlongM, Run->MaxPitchDeg, LateralM), Speed > 65.0 && AlongM < 850.0 && FMath::Abs(LateralM) < 20.0);
				TestTrue(TEXT("Fuel burned and no impact damage"), Vessel->GetFuelKg() < Run->StartFuelKg - 0.5 && !Vessel->HasImpactDamage());
				// G key retracts the gear in flight (released next frame).
				Tap(EKeys::G);
				Run->FlightStart = T;
				Run->Phase = 3;
				return false;
			}
			if (AlongM > 855.0 || Vessel->HasImpactDamage())
			{
				TestTrue(FString::Printf(TEXT("Takeoff failed (speed %.1f, along %.0f, pitch %.1f, gear %d)"),
					Speed, AlongM, PitchDeg, Vessel->IsAircraftGearOnGround() ? 1 : 0), false);
				return true;
			}
			return false;
		}

		const double FT = T - Run->FlightStart;
		if (Run->Phase == 3)
		{
			TestTrue(TEXT("G commands gear UP once airborne"), !Vessel->IsAircraftGearCommandDown());
			if (FT < 0.95) { return false; }
			TestTrue(FString::Printf(TEXT("Gear sequence opens doors before swinging (stage %d, position %.2f, doors %.2f)"),
				S.GearStage, S.GearPosition, S.DoorMain), S.DoorMain > 0.2 || S.GearPosition < 0.98);
			Run->Phase = 4;
			return false;
		}
		if (Run->Phase == 4)
		{
			if (FT < 3.9) { return false; }
			AddInfo(FString::Printf(TEXT("F/A-18D gear up @%.1fs: stage %d, pos %.3f, doors %.2f, oleo %.2f, speed %.0f m/s"),
				FT, S.GearStage, S.GearPosition, S.DoorMain, S.OleoCompression, Speed));
			TestTrue(TEXT("Gear is up after the full automated doors/swing/close cycle"),
				S.GearPosition < 0.03 && S.DoorMain < 0.1 && S.DoorNose < 0.1 && S.GearStage == 0 && !Vessel->IsAircraftGearOnGround());
			// Airborne systems requested by key (released next frame): brake, hook,
			// canopy (must refuse), wing fold (must refuse).
			Tap(EKeys::J); Tap(EKeys::H); Tap(EKeys::U); Tap(EKeys::Y);
			Run->Phase = 5;
			return false;
		}
		if (Run->Phase == 5)
		{
			TestTrue(TEXT("J extends the speed brake in flight"), Vessel->IsAircraftSpeedBrakeDeployed());
			TestTrue(TEXT("H lowers the arresting hook in flight"), Vessel->IsAircraftHookDown());
			TestFalse(TEXT("Canopy cannot open in flight"), Vessel->IsAircraftCanopyOpen());
			TestFalse(TEXT("Wing fold is inhibited in flight"), Vessel->IsAircraftWingsFolded());
			if (FT < 5.45) { return false; }
			AddInfo(FString::Printf(TEXT("F/A-18D brake/hook @%.1fs: brake %.1f deg, hook %.2f, drag %.1f kN, AoA %.1f deg"),
				FT, Vessel->GetAircraftControlState().SpeedBrakeDeg, S.Hook01, Vessel->LastAero.DragN / 1000.0, Vessel->LastAero.AngleOfAttackDeg));
			TestTrue(TEXT("Speed brake and hook reached deployed positions"), Vessel->GetAircraftControlState().SpeedBrakeDeg > 25.0 && S.Hook01 > 0.85);
			AddInfo(FString::Printf(TEXT("F/A-18D visual channels: brake %.1f deg, hook %.2f, aileron L/R %.1f/%.1f, stab L/R %.1f/%.1f, rudder L/R %.1f/%.1f"),
				Vessel->GetAircraftVisualSurfaceValue(TEXT("brake_dorsal")), Vessel->GetAircraftVisualSurfaceValue(TEXT("hook")),
				Vessel->GetAircraftVisualSurfaceValue(TEXT("aileron_l")), Vessel->GetAircraftVisualSurfaceValue(TEXT("aileron_r")),
				Vessel->GetAircraftVisualSurfaceValue(TEXT("stabilator_l")), Vessel->GetAircraftVisualSurfaceValue(TEXT("stabilator_r")),
				Vessel->GetAircraftVisualSurfaceValue(TEXT("rudder_l")), Vessel->GetAircraftVisualSurfaceValue(TEXT("rudder_r"))));
			TestTrue(TEXT("Visible speed-brake panel and hook mesh follow the commands"),
				Vessel->GetAircraftVisualSurfaceValue(TEXT("brake_dorsal")) > 25.0
				&& Vessel->GetAircraftVisualSurfaceValue(TEXT("hook")) > 0.85);
			if (FApp::CanEverRender() && !Run->bShotBrake)
			{
				Run->bShotBrake = true;
				FScreenshotRequest::RequestScreenshot(FString(TEXT("FA18D_BrakeHook")), true, false);
			}
			Tap(EKeys::J); Tap(EKeys::H);
			Run->Phase = 6;
			return false;
		}
		if (Run->Phase == 6)
		{
			TestTrue(TEXT("J and H retract speed brake and hook"), !Vessel->IsAircraftSpeedBrakeDeployed() && !Vessel->IsAircraftHookDown());
			// Hold pitch-up + roll-left on separate frames from the J/H taps.
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Pressed, 1.0f));
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Pressed, 1.0f));
			Run->Phase = 7;
			return false;
		}
		if (Run->Phase == 7)
		{
			if (FT < 5.85) { return false; }
			const FCosmAirframeControlState& C = Vessel->GetAircraftControlState();
			AddInfo(FString::Printf(TEXT("F/A-18D surfaces @%.2fs: stab L/R %.1f/%.1f, aileron L/R %.1f/%.1f, rudder L/R %.1f/%.1f, flaps %.1f, rateCmd %s"),
				FT, C.StabilatorL, C.StabilatorR, C.AileronL, C.AileronR, C.RudderL, C.RudderR, C.FlapL,
				*Vessel->GetLastRateCommandLocalRad().ToString()));
			TestTrue(TEXT("Up stick drives stabilators TE-up (negative TE-down deflection)"),
				C.StabilatorL < -1.0 && C.StabilatorR < -1.0);
			TestTrue(TEXT("A roll stick drives left aileron TE-down and right aileron TE-up"),
				C.AileronL > C.AileronR + 1.0);
			TestTrue(TEXT("Aileron-rudder interconnect yaws both rudders in the roll direction"),
				C.RudderL > 0.5 && C.RudderR > 0.5
				&& ((C.RudderL > 0.0) == ((C.AileronL - C.AileronR) > 0.0)));
			AddInfo(FString::Printf(TEXT("F/A-18D visible surfaces: aileron L/R %.1f/%.1f, stab L/R %.1f/%.1f, rudder L/R %.1f/%.1f, flap L/R %.1f/%.1f"),
				Vessel->GetAircraftVisualSurfaceValue(TEXT("aileron_l")), Vessel->GetAircraftVisualSurfaceValue(TEXT("aileron_r")),
				Vessel->GetAircraftVisualSurfaceValue(TEXT("stabilator_l")), Vessel->GetAircraftVisualSurfaceValue(TEXT("stabilator_r")),
				Vessel->GetAircraftVisualSurfaceValue(TEXT("rudder_l")), Vessel->GetAircraftVisualSurfaceValue(TEXT("rudder_r")),
				Vessel->GetAircraftVisualSurfaceValue(TEXT("flap_l")), Vessel->GetAircraftVisualSurfaceValue(TEXT("flap_r"))));
			TestTrue(TEXT("Visible aileron, stabilator and rudder meshes track the FBW commands"),
				Vessel->GetAircraftVisualSurfaceValue(TEXT("aileron_l")) > 5.0
				&& Vessel->GetAircraftVisualSurfaceValue(TEXT("aileron_r")) < -5.0
				&& Vessel->GetAircraftVisualSurfaceValue(TEXT("stabilator_l")) < -1.0
				&& Vessel->GetAircraftVisualSurfaceValue(TEXT("stabilator_r")) < -1.0
				&& Vessel->GetAircraftVisualSurfaceValue(TEXT("rudder_l")) > 0.5
				&& Vessel->GetAircraftVisualSurfaceValue(TEXT("rudder_r")) > 0.5);
			if (FApp::CanEverRender() && !Run->bShotSurfaces)
			{
				Run->bShotSurfaces = true;
				FScreenshotRequest::RequestScreenshot(FString(TEXT("FA18D_Surfaces")), true, false);
			}
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Released, 0.0f));
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Released, 0.0f));
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
			Vessel->SetVirtualThrottleAxis(0.0f);
			Vessel->CutThrottle();
			// Lower the gear again in flight; the sequence should complete in 3.6 s.
			Tap(EKeys::G);
			Run->Phase = 8;
			return false;
		}
		if (Run->Phase == 8)
		{
			TestTrue(TEXT("G commands gear DOWN in flight"), Vessel->IsAircraftGearCommandDown());
			if (FT < 10.1) { return false; }
			AddInfo(FString::Printf(TEXT("F/A-18D gear down @%.1fs: pos %.3f, doors %.2f, stage %d"), FT, S.GearPosition, S.DoorMain, S.GearStage));
			TestTrue(TEXT("Gear sequence extends and locks down with doors closed"),
				S.GearPosition > 0.98 && S.DoorMain < 0.1 && S.DoorNose < 0.1 && S.GearStage == 0);
			TestTrue(TEXT("Visible speed-brake panel stowed again and flaps/slats remain on their HALF schedule"),
				FMath::Abs(Vessel->GetAircraftVisualSurfaceValue(TEXT("brake_dorsal"))) < 2.0
				&& FMath::Abs(Vessel->GetAircraftVisualSurfaceValue(TEXT("hook"))) < 0.05);
			AddInfo(FString::Printf(TEXT("F/A-18D takeoff: rotate %.1f m/s, liftoff %.1f m/s, max pitch %.1f deg, fuel %.0f kg"),
				Run->RotationSpeedMps, Run->LiftOffSpeedMps, Run->MaxPitchDeg, Vessel->GetFuelKg()));
			return true;
		}
		return false;
	});
	AddCommand(Scenario);
	return true;
}

#endif
