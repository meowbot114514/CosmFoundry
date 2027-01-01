#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmFlightSurface.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmVabHangar.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselAero.h"
#include "CosmVesselSystems.h"

using namespace CosmGameplayTest;

// Single-piece F-35A: place the catalog part as the root of a new craft, pass
// VAB validation, roll out horizontally onto the runway, accelerate on the
// landing gear, rotate and climb away before the runway end.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmF35ALaunchTest, "CosmFoundry.Flight.F35ALaunch", GameplayFlags)

bool FCosmF35ALaunchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FRunway
	{
		FCosmBodyHandle Body;
		TWeakObjectPtr<ACosmVabHangar> Hangar;
		double StartFuelKg = 0.0;
		double RotationSpeedMps = 0.0;
		double RotationAlongM = 0.0;
		double LiftOffSpeedMps = 0.0;
		double LiftOffAlongM = 0.0;
		double LiftOffLateralM = 0.0;
		double MaxPitchDeg = 0.0;
		double MaxNozzleTiltDeg = 0.0;
		double MinDeflectionXRad = 0.0;
		double LastLogSec = -10.0;
		bool bRotating = false;
		bool bUpReleased = false;
	};
	const TSharedRef<FRunway> Runway = MakeShared<FRunway>();
	auto* Scenario = new FGameplayScenario(*this);

	Scenario->AddStep(TEXT("build the F-35A in the VAB and roll it out onto the runway"),
		[this, Runway](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("Enter VAB"), Vab && Vab->EnterVab(&Controller))) { return true; }
		Vab->NewEmptyCraft();
		Vab->SetPendingPart(TEXT("f35a"));
		Vab->AttachPending(ECosmVabAttach::Root);
		const FCosmVesselStats& Stats = Vab->GetStats();
		TestEqual(TEXT("Single-piece craft"), Stats.PartCount, 1);
		TestTrue(TEXT("F-35A passes VAB validation"), !Vab->HasErrors());
		TestTrue(TEXT("Wet mass 18,370 kg"), FMath::IsNearlyEqual(Stats.WetMassKg, 18370.0, 0.5));
		TestTrue(TEXT("Stall/afterburner thrust 191.3 kN and TWR 1.06"),
			FMath::IsNearlyEqual(Stats.MaxThrustN, 191300.0, 1.0) && Stats.LaunchTWR > 1.02 && Stats.LaunchTWR < 1.10);
		AddInfo(FString::Printf(TEXT("VAB F-35A: %s"), *Vab->GetSummary().Replace(TEXT("\n"), TEXT(" | "))));
		TestTrue(TEXT("VAB classifies the F-35A as a runway aircraft"), Vab->IsAircraftCraft());

		ACosmVabHangar* Hangar = Vab->GetHangar();
		if (!TestNotNull(TEXT("Base hangar with runway exists"), Hangar)) { return true; }
		FVector RunwayLoc, RunwayUp, RunwayHeading;
		Hangar->GetRunwayWorld(RunwayLoc, RunwayUp, RunwayHeading);
		FVector PadLoc, PadUp, PadForward;
		Vab->GetBasePadWorld(PadLoc, PadUp, PadForward);

		Vab->StartLaunch();
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Launch spawns and possesses the vessel"), Vessel)) { return true; }
		TestFalse(TEXT("Launching closes the VAB"), Vab->IsInVab());
		TestTrue(TEXT("Fresh aircraft starts parked and asleep on the runway"), Vessel->IsLandedSleeping());
		TestFalse(TEXT("Runway rollout does not engage the vertical launch clamp"), Vessel->IsLaunchClamped());
		TestTrue(TEXT("F-35A has three wheel contacts (nose plus two main)"),
			Vessel->HasAircraftGear() && Vessel->GetLegTipsLocalM().Num() == 3);
		const double StanceDeg = FMath::RadiansToDegrees(Vessel->GetAircraftGearStancePitchRad());
		AddInfo(FString::Printf(TEXT("F-35A gear stance %.2f deg"), StanceDeg));
		TestTrue(TEXT("Gear stance is a small nose-up attitude (2-4 deg)"), StanceDeg > 2.0 && StanceDeg < 4.0);

		const FVector Heading = RunwayHeading.GetSafeNormal();
		const FVector Up = RunwayUp.GetSafeNormal();
		FVector Position, Velocity;
		if (!TestTrue(TEXT("Runway body state is available"), Vessel->GetBodyRelativeState(Home.Handle, Position, Velocity))) { return true; }
		TestTrue(TEXT("Zero body-relative speed at the runway threshold"), Velocity.Size() < 0.01);
		TestTrue(TEXT("Full fuel and air-breathing engine on the runway"),
			FMath::IsNearlyEqual(Vessel->GetFuelKg(), 8390.0, 1.0)
			&& FMath::IsNearlyEqual(Vessel->MaxThrustN, 191300.0, 1.0) && Vessel->GetCurrentStage() == 0);

		const double SpawnAlongPadM = FVector::DotProduct(RunwayLoc - PadLoc, Heading) * 0.01;
		TestTrue(FString::Printf(TEXT("Runway spawn sits 95 m past the pad along the takeoff heading (%.1f m)"), SpawnAlongPadM),
			FMath::Abs(SpawnAlongPadM - 95.0) < 0.5);
		const FQuat Attitude = Vessel->GetActorQuat().GetNormalized();
		TestTrue(TEXT("Nose points along the runway takeoff heading"),
			FVector::DotProduct(Attitude.GetAxisZ(), Heading) > 0.995);
		TestTrue(TEXT("Lift axis points along runway up"),
			FVector::DotProduct(Attitude.GetAxisX(), Up) > 0.995);
		TestTrue(FString::Printf(TEXT("Parked aircraft is pitched nose-up %.1f deg on its gear"),
			FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(FVector::DotProduct(Attitude.GetAxisZ(), Up), -1.0, 1.0)))),
			FVector::DotProduct(Attitude.GetAxisZ(), Up) > 0.03 && FVector::DotProduct(Attitude.GetAxisZ(), Up) < 0.06);
		TestTrue(TEXT("Wheel gear is the active ground support while parked"), Vessel->IsAircraftGearOnGround());

		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		if (TestNotNull(TEXT("Home planet actor exists"), Planet))
		{
			FCosmSurfaceSample Sample;
			if (TestTrue(TEXT("Runway deck is sampled under the spawn"),
				CosmFlightSurface::SampleContact(*Planet, Home.Handle, Vessel->GetStateUniverseTimeSec(), Position, Sample)))
			{
				TestTrue(TEXT("Analytic runway deck is present"), Sample.DeckHeightM.IsSet());
				const double DeckRadiusM = Sample.DatumRadiusM + Sample.GetSurfaceHeightM();
				const double RootHeightM = Position.Size() - DeckRadiusM;
				AddInfo(FString::Printf(TEXT("F-35A runway start: root %.2f m above deck, deck height %.2f m, terrain %.2f m"),
					RootHeightM, Sample.GetSurfaceHeightM(), Sample.TerrainHeightM));
				TestTrue(TEXT("Aircraft stands on its gear about 2 m above the runway deck"),
					RootHeightM > 1.5 && RootHeightM < 2.6);
			}
		}

		Runway->Body = Home.Handle;
		Runway->Hangar = Hangar;
		Runway->StartFuelKg = Vessel->GetFuelKg();
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
		Vessel->SetVirtualThrottleAxis(1.0f);
		return true;
	});

	Scenario->AddStep(TEXT("accelerates along the runway, rotates and climbs out"),
		[this, Runway](ACosmPlayerController& Controller)
	{
		AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Flying vessel"), Vessel)) { return true; }
		ACosmVabHangar* Hangar = Runway->Hangar.Get();
		if (!TestNotNull(TEXT("Runway hangar survives launch"), Hangar)) { return true; }
		FVector RunwayLoc, RunwayUp, RunwayHeading;
		Hangar->GetRunwayWorld(RunwayLoc, RunwayUp, RunwayHeading);
		const FVector Up = RunwayUp.GetSafeNormal();
		const FVector Heading = RunwayHeading.GetSafeNormal();
		const FVector Right = FVector::CrossProduct(Up, Heading).GetSafeNormal();
		const FVector DeltaM = (Vessel->GetActorLocation() - RunwayLoc) * 0.01;
		const double AlongM = FVector::DotProduct(DeltaM, Heading);
		const double LateralM = FVector::DotProduct(DeltaM, Right);
		const double HeightM = FVector::DotProduct(DeltaM, Up);
		const double AltGainM = HeightM - 2.0; // spawn root sits ~2 m above the deck on its gear
		FVector Position, Velocity;
		if (!Vessel->GetBodyRelativeState(Runway->Body, Position, Velocity)) { return false; }
		// Ground speed excludes the planet's co-rotation carried by the raw
		// body-relative state (a parked aircraft still moves at omega x r).
		const double SpeedMps = CosmFlightSurface::AirVelocityMps(*Vessel, Position, Velocity).Size();
		const FQuat Attitude = Vessel->GetActorQuat().GetNormalized();
		const double SinPitch = FVector::DotProduct(Attitude.GetAxisZ(), Up);
		const double PitchDeg = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(SinPitch, -1.0, 1.0)));
		Runway->MaxPitchDeg = FMath::Max(Runway->MaxPitchDeg, PitchDeg);
		const FVector NozzleDir = Vessel->GetEngineNozzleDirectionLocal(0);
		const double NozzleTiltDeg = FMath::RadiansToDegrees(
			FMath::Acos(FMath::Clamp(static_cast<double>(NozzleDir.Z), -1.0, 1.0)));
		Runway->MaxNozzleTiltDeg = FMath::Max(Runway->MaxNozzleTiltDeg, NozzleTiltDeg);
		Runway->MinDeflectionXRad = FMath::Min(Runway->MinDeflectionXRad,
			Vessel->GetEngineGimbalDeflectionRad().X);
		const double SimTime = Vessel->GetStateUniverseTimeSec();
		if (SimTime - Runway->LastLogSec >= 1.0)
		{
			Runway->LastLogSec = SimTime;
			UE_LOG(LogTemp, Display,
				TEXT("F35A runway: t=%.1f speed=%.1f along=%.0f lat=%.2f height=%.2f pitch=%.1f gear=%d throttle=%.2f nozzleTilt=%.2f"),
				SimTime, SpeedMps, AlongM, LateralM, HeightM, PitchDeg,
				Vessel->IsAircraftGearOnGround() ? 1 : 0, Vessel->GetThrottle(), NozzleTiltDeg);
		}

		if (!Runway->bRotating)
		{
			if (SpeedMps < 68.0)
			{
				if (!TestTrue(TEXT("Aircraft stays on its wheels during the ground roll"), Vessel->IsAircraftGearOnGround())) { return true; }
				if (!TestTrue(FString::Printf(TEXT("Aircraft rolls at runway height (%.2f m above the deck)"), HeightM),
					HeightM > 1.6 && HeightM < 2.4)) { return true; }
				TestTrue(FString::Printf(TEXT("Straight runway roll stays near the centerline (%.2f m)"), LateralM),
					FMath::Abs(LateralM) < 10.0 && AlongM < 855.0);
				return false;
			}
			TestTrue(FString::Printf(TEXT("Rotation begun at %.1f m/s on the gear, %.0f m down the runway"), SpeedMps, AlongM),
				Vessel->IsAircraftGearOnGround() && FMath::Abs(LateralM) < 12.0 && AlongM < 760.0);
			Runway->bRotating = true;
			Runway->RotationSpeedMps = SpeedMps;
			Runway->RotationAlongM = AlongM;
			// Stability SAS recaptures attitude while the stick is held and
			// keeps the rotation attitude after release.
			Vessel->SetSasMode(1);
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Pressed, 1.0f));
			return false;
		}

		if (!Runway->bUpReleased)
		{
			if (PitchDeg >= 12.0)
			{
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Released, 0.0f));
				Runway->bUpReleased = true;
				return false;
			}
			if (PitchDeg > 15.5 || AlongM > 840.0)
			{
				TestTrue(FString::Printf(TEXT("Rotation stays controlled (pitch %.1f deg, along %.0f m)"), PitchDeg, AlongM), false);
				return true;
			}
			return false;
		}

		if (AltGainM >= 5.0 && !Vessel->IsAircraftGearOnGround() && HeightM > 6.5)
		{
			Runway->LiftOffSpeedMps = SpeedMps;
			Runway->LiftOffAlongM = AlongM;
			Runway->LiftOffLateralM = LateralM;
			TestTrue(FString::Printf(TEXT("Aircraft lifted off at %.1f m/s, %.0f m down the 900 m runway, %.1f m lateral"),
				SpeedMps, AlongM, LateralM),
				AlongM < 855.0 && FMath::Abs(LateralM) < 15.0 && SpeedMps > 65.0);
			TestTrue(FString::Printf(TEXT("Fuel is burning under full afterburner (%.0f kg left)"), Vessel->GetFuelKg()),
				Vessel->GetThrottle() > 0.9 && Vessel->GetFuelKg() < Runway->StartFuelKg - 0.5);
			TestTrue(TEXT("Aircraft is undamaged after takeoff"), !Vessel->HasImpactDamage());
			TestTrue(FString::Printf(TEXT("Takeoff attitude reached %.1f deg, climb %.1f m"), Runway->MaxPitchDeg, AltGainM),
				Runway->MaxPitchDeg > 8.0 && AltGainM >= 5.0);
			TestTrue(FString::Printf(TEXT("Thrust-vectoring nozzle pitched up during rotation (deflection X %.2f deg, max nozzle tilt %.1f deg)"),
				FMath::RadiansToDegrees(Runway->MinDeflectionXRad), Runway->MaxNozzleTiltDeg),
				Runway->MinDeflectionXRad < -FMath::DegreesToRadians(0.5) && Runway->MaxNozzleTiltDeg > 0.5);
			AddInfo(FString::Printf(
				TEXT("F-35A takeoff: rotate %.1f m/s at %.0f m, liftoff %.1f m/s at %.0f m (lateral %.1f m), max pitch %.1f deg, climb %.1f m, fuel %.0f kg, vectoring %.1f deg"),
				Runway->RotationSpeedMps, Runway->RotationAlongM, Runway->LiftOffSpeedMps,
				Runway->LiftOffAlongM, Runway->LiftOffLateralM, Runway->MaxPitchDeg, AltGainM, Vessel->GetFuelKg(),
				Runway->MaxNozzleTiltDeg));
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Released, 0.0f));
			Vessel->SetVirtualThrottleAxis(0.0f);
			Vessel->CutThrottle();
			return true;
		}
		if (AlongM > 855.0 || Vessel->HasImpactDamage())
		{
			TestTrue(FString::Printf(
				TEXT("Takeoff failed before the runway end (speed %.1f, along %.0f m, alt %.1f m, pitch %.1f deg, gear %d)"),
				SpeedMps, AlongM, AltGainM, PitchDeg, Vessel->IsAircraftGearOnGround() ? 1 : 0), false);
			return true;
		}
		return false;
	});
	AddCommand(Scenario);
	return true;
}

// In-game supersonic pass check: launch the catalog F-35A and use the sandbox
// Mach pass teleport to sample the live AVessel aerodynamics at M0.8 / 1.01 /
// 1.6 / 2.0 at 2 km AGL. This exercises the same SolveParts path as flight and
// confirms the distributed component loads remain finite across the transonic
// and supersonic bands.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmF35ASupersonicPassTest, "CosmFoundry.Flight.F35ASupersonicPass", GameplayFlags)

bool FCosmF35ASupersonicPassTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("launch the F-35A for Mach passes"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("Enter VAB"), Vab && Vab->EnterVab(&Controller))) { return true; }
		Vab->NewEmptyCraft();
		Vab->SetPendingPart(TEXT("f35a"));
		Vab->AttachPending(ECosmVabAttach::Root);
		Vab->StartLaunch();
		TestNotNull(TEXT("F-35A launched for Mach passes"), Cast<AVessel>(Controller.GetPawn()));
		return true;
	});
	const float Targets[] = {0.8f, 1.01f, 1.6f, 2.0f};
	for (int32 Pass = 0; Pass < UE_ARRAY_COUNT(Targets); ++Pass)
	{
		auto Frame = MakeShared<int32>(0);
		auto Previous = MakeShared<double>(0.0);
		const float Target = Targets[Pass];
		Scenario->AddStep(TEXT("sample live supersonic aerodynamics"), [this, Frame, Previous, Target, Pass](ACosmPlayerController& Controller)
		{
			AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
			if (!TestNotNull(TEXT("Controlled F-35A"), Ship)) { return true; }
			if (*Frame == 0)
			{
				Ship->CutThrottle();
				Controller.CosmMachPass(Target, 2.0f);
			}
			++(*Frame);
			if (*Frame < 14) { return false; }
			const FCosmAeroResult& A = Ship->LastAero;
			const double CD = A.DragN / FMath::Max(A.DynamicPressurePa * 42.7, 1.0);
			TestTrue(FString::Printf(TEXT("Mach %.2f pass retains requested Mach (got %.3f) and finite freestream"),
				Target, A.Mach),
				FMath::Abs(A.Mach - Target) < 0.06 && A.DynamicPressurePa > 1000.0
				&& FMath::IsFinite(A.DragN) && FMath::IsFinite(A.LiftN) && A.DragN > 0.0);
			TestEqual(FString::Printf(TEXT("Mach %.2f pass reports all 17 F-35A component loads"), Target),
				A.AircraftLoads.Num(), 17);
			TestTrue(FString::Printf(TEXT("Mach %.2f pass effective CD=%.4f is physical (0.015-0.10)"), Target, CD),
				CD > 0.015 && CD < 0.10);
			if (Pass == 0) { *Previous = A.DragN; }
			if (Pass == 3)
			{
				TestTrue(FString::Printf(TEXT("M2.0 drag %.1f kN exceeds M0.8 drag %.1f kN at the same 2 km pass altitude"),
					A.DragN / 1000.0, *Previous / 1000.0), A.DragN > 2.5 * *Previous);
			}
			AddInfo(FString::Printf(
				TEXT("F-35A live pass M=%.2f: q=%.0f Pa, drag=%.1f kN, lift=%.1f kN, CD=%.4f, loads=%d"),
				A.Mach, A.DynamicPressurePa, A.DragN / 1000.0, A.LiftN / 1000.0, CD, A.AircraftLoads.Num()));
			return true;
		});
	}
	AddCommand(Scenario);
	return true;
}

#endif
