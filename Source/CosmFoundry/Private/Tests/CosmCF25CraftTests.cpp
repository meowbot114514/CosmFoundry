#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmAscentTask.h"
#include "CosmCheats.h"
#include "CosmContentCatalog.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmRcs.h"
#include "CosmRecovery.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselTypes.h"
#include "Engine/World.h"
#include "EngineUtils.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmCF25CraftTest, "CosmFoundry.Flight.CF25RPathfinder", GameplayFlags)

bool FCosmCF25CraftTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		bool bPhaseInitialized = false;
		int32 Phase = 0;
		double PhaseStartSec = 0.0;
		double FuelBeforeRcs = 0.0;
		int32 ReleasedVessels = 0;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	auto* Scenario = new FGameplayScenario(*this);

	Scenario->AddStep(TEXT("loading the CF25R stock craft in the VAB and checking its hardware"),
		[this, State](ACosmPlayerController& Controller) -> bool
	{
		UWorld& World = *Controller.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		const UCosmContentCatalog* Content = UCosmContentCatalog::Get(Controller);
		const FName CraftId(TEXT("cosmfoundry.base:cf25_pathfinder"));
		if (!TestNotNull(TEXT("VAB subsystem"), Vab)
			|| !TestNotNull(TEXT("Content catalog"), Content))
		{
			return true;
		}
		if (!TestTrue(TEXT("Stock CF25R craft is registered in the content catalog"),
			Content->ResolveCraft(CraftId) != nullptr))
		{
			return true;
		}
		if (!TestTrue(TEXT("Enter the normal VAB"), Vab->EnterVab(&Controller)))
		{
			return true;
		}
		TestTrue(TEXT("Load the CF25R Pathfinder from the VAB catalog"),
			Vab->LoadCatalogCraft(CraftId));
		const FCosmVesselStats Stats = Vab->GetStats();
		TestEqual(TEXT("CF25R Pathfinder has 24 parts"), Stats.PartCount, 24);
		TestEqual(TEXT("CF25R Pathfinder is a two-stage vehicle"), Vab->GetStageCount(), 2);
		TestFalse(TEXT("The loaded CF25R craft passes VAB validation"), Vab->HasErrors());
		TestTrue(TEXT("CF25R Pathfinder lifts off with margin and reaches orbit energy"),
			Stats.LaunchTWR > 1.7 && Stats.DeltaVMps > 6500.0);

		Vab->StartLaunch();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("CF25R Pathfinder launches as the player vessel"), Ship))
		{
			return true;
		}
		TestEqual(TEXT("Launched vessel keeps all 24 parts"), Ship->GetPartStates().Num(), 24);
		TestEqual(TEXT("Launched vessel starts at stage 0"), Ship->GetCurrentStage(), 0);
		TestEqual(TEXT("All four ATL-1 legs are active"), Ship->GetActiveLegCount(), 4);
		TestTrue(TEXT("The vessel recognizes its RCS jets"), Ship->HasRcs());
		TestTrue(TEXT("The stock craft settles on its launch pad"), Ship->IsLandedSleeping());

		const UVesselDefinition* Definition = Ship->GetVesselDefinition();
		int32 Legs = 0, RcsBlocks = 0, Engines = 0, Pods = 0;
		for (const FCosmVesselPartInstance& Instance : Definition->Parts)
		{
			if (!Instance.Part) { continue; }
			if (Instance.Part->PartId == TEXT("cfp-000048")) { ++Legs; }
			if (Instance.Part->PartId == TEXT("cfp-000049")) { ++RcsBlocks; }
			if (Instance.Part->HasEngine()) { ++Engines; }
			if (Instance.Part->bIsCommand) { ++Pods; }
			if (Instance.Part->PartId == TEXT("cfp-000049"))
			{
				TestTrue(TEXT("Each quad RCS block keeps its four canted nozzles"),
					Instance.Part->RcsJetDirections.Num() == 4
					&& FMath::IsNearlyEqual(Instance.Part->RcsThrustN, 3000.0));
			}
		}
		TestTrue(TEXT("CF25R Pathfinder carries four ATL-1 legs, four quad RCS blocks, two engines and the crew capsule"),
			Legs == 4 && RcsBlocks == 4 && Engines == 2 && Pods == 1);

		// The second-stage ATL-1 feet reach below the second-stage Forge bell so
		// the lander touches down on its legs rather than its engine.
		double LandersEngineBottom = TNumericLimits<double>::Max();
		double LowestLegTip = TNumericLimits<double>::Max();
		for (const FCosmVesselPartInstance& Instance : Definition->Parts)
		{
			if (!Instance.Part || Instance.Stage < 1) { continue; }
			const FVector OriginM = Instance.RelTransform.GetLocation() * 0.01;
			if (Instance.Part->Engine.MaxThrustN > 0.0)
			{
				LandersEngineBottom = FMath::Min(LandersEngineBottom,
					OriginM.Z - Instance.Part->Physics.GetProxyExtentM().Z);
			}
			if (Instance.Part->bLandingLeg)
			{
				const FVector AxisZ = Instance.RelTransform.GetRotation().GetAxisZ();
				LowestLegTip = FMath::Min(LowestLegTip,
					OriginM.Z - AxisZ.Z * (Instance.Part->Physics.GetProxyExtentM().Z + CosmRecovery::LegStrokeM));
			}
		}
		TestTrue(TEXT("The lander's four feet reach at least 5 cm below its engine bell"),
			LowestLegTip < LandersEngineBottom - 0.05);
		double HighestTankM = -1.0e10;
		double InterstageTopM = -1.0e10;
		for (const auto& Mount : Definition->Parts)
		{
			if (!Mount.Part || Mount.Stage != 0) { continue; }
			const double TopM = Mount.RelTransform.GetLocation().Z * .01 + Mount.Part->Physics.SizeM.Z * .5;
			if (Mount.Part->PartId == TEXT("tank_m")) { HighestTankM = FMath::Max(HighestTankM, TopM); }
			if (Mount.Part->PartId == TEXT("cfp-000004")) { InterstageTopM = TopM; }
		}
		TestTrue(TEXT("Forge clears the tank and the interstage thrust plate, not just the decoupler"),
			HighestTankM > 0. && LandersEngineBottom - HighestTankM > 1.0
			&& InterstageTopM > HighestTankM && LandersEngineBottom > InterstageTopM - .20);
		return true;
	});

	Scenario->AddStep(TEXT("staging the booster in orbit and exercising the four-way RCS"),
		[this, State](ACosmPlayerController& Controller) -> bool
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("Player vessel"), Ship)
			|| !TestTrue(TEXT("Orbit, origin and home body"),
				Orbit && Origin && GetHomeBody(*this, World, Home)))
		{
			return true;
		}
		if (!State->bPhaseInitialized)
		{
			const double RadiusM = Home.SurfaceRadiusM + 220000.0;
			const FVector Position = Home.UniPosM + FVector(RadiusM, 0.0, 0.0);
			const FVector Velocity = FVector(0.0, FMath::Sqrt(Home.GM / RadiusM), 0.0);
			if (!TestTrue(TEXT("Park the CF25R Pathfinder in a 220 km orbit"),
				Ship->ForceRailsStateAround(Home.Handle, Position, Velocity)))
			{
				return true;
			}
			Ship->SetActorRotation(FQuat::Identity);
			Ship->CutThrottle();
			Ship->StopRcs();
			Ship->SetSasMode(0);
			Origin->SetFocusActor(Ship);
			State->bPhaseInitialized = true;
			return false;
		}

		if (State->Phase == 0)
		{
			// Count vessels before staging so the jettisoned booster can be observed.
			for (TActorIterator<AVessel> It(&World); It; ++It) { ++State->ReleasedVessels; }
			Controller.CosmStage();
			TestEqual(TEXT("Staging jettisons the booster"), Ship->GetCurrentStage(), 1);
			TestEqual(TEXT("The lander still has 13 parts"), Ship->GetPartStates().Num(), 13);
			TestEqual(TEXT("The lander still has four active landing legs"), Ship->GetActiveLegCount(), 4);
			TestTrue(TEXT("The lander still has its Forge engine and RCS"),
				Ship->GetStats().StageThrustN.IsValidIndex(1)
				&& Ship->GetStats().StageThrustN[1] > 0.0 && Ship->HasRcs());
			int32 LanderVessels = 0;
			for (TActorIterator<AVessel> It(&World); It; ++It) { ++LanderVessels; }
			TestEqual(TEXT("Separation releases one intact booster vessel"), LanderVessels, State->ReleasedVessels + 1);

			TArray<FCosmRcsJet> Jets;
			CosmRcs::BuildJets(*Ship->GetVesselDefinition(), Ship->GetCurrentStage(), Jets);
			TestEqual(TEXT("The lander exposes sixteen physical RCS jets"), Jets.Num(), 16);
			bool bNegX = false, bPosX = false, bNegY = false, bPosY = false, bNegZ = false, bPosZ = false;
			for (const FCosmRcsJet& Jet : Jets)
			{
				bPosX |= Jet.ForceN.X > 50.0; bNegX |= Jet.ForceN.X < -50.0;
				bPosY |= Jet.ForceN.Y > 50.0; bNegY |= Jet.ForceN.Y < -50.0;
				bPosZ |= Jet.ForceN.Z > 100.0; bNegZ |= Jet.ForceN.Z < -100.0;
			}
			TestTrue(TEXT("The quad blocks cover all six translation directions through cant and mounting"),
				bPosX && bNegX && bPosY && bNegY && bPosZ && bNegZ);
			for (const FVector& Direction : {FVector::ForwardVector, -FVector::ForwardVector,
				FVector::RightVector, -FVector::RightVector, FVector::UpVector, -FVector::UpVector})
			{
				TestTrue(TEXT("Every axis has balanced RCS translation authority"),
					Ship->GetRcsAuthority(Direction) > 1.0e-5);
			}
			TestTrue(TEXT("A +Z RCS pulse is accepted by the staged lander"),
				Ship->RequestRcsPulse(FVector::UpVector, 0.35, true));
			TestTrue(TEXT("Requesting the pulse leaves analytic rails"), !Ship->IsOnRails());
			State->FuelBeforeRcs = Ship->GetFuelKg();
			State->Phase = 1;
			State->PhaseStartSec = Ship->GetStateUniverseTimeSec();
			return false;
		}

		if (Ship->GetRcsRemainingSec() > 0.0)
		{
			return false;
		}
		const FCosmRcsSolution& Output = Ship->GetLastRcsOutput();
		TestTrue(TEXT("The four-way block delivers the commanded +Z translation"),
			Output.ForceLocalN.Z > 200.0 && FMath::Abs(Output.ForceLocalN.X) < Output.ForceLocalN.Z
			&& FMath::Abs(Output.ForceLocalN.Y) < Output.ForceLocalN.Z);
		TestTrue(TEXT("RCS propellant is drawn from the lander stage"),
			Ship->GetFuelKg() < State->FuelBeforeRcs || CosmCheats::bInfiniteFuel);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmCF25AscentTest, "CosmFoundry.Flight.CF25RAscentToOrbit", GameplayFlags)

bool FCosmCF25AscentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		FCosmBodyHandle Body;
		double SurfaceRadiusM = 0.0;
		double GM = 0.0;
		double PadRadiusM = 0.0;
		double FuelOnPadKg = 0.0;
		bool bLiftedOff = false;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	auto* Scenario = new FGameplayScenario(*this);

	Scenario->AddStep(TEXT("rolling the CF25R Pathfinder out of the VAB"),
		[this, State](ACosmPlayerController& Controller) -> bool
	{
		UWorld& World = *Controller.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("Home body"), GetHomeBody(*this, World, Home))
			|| !TestNotNull(TEXT("VAB subsystem"), Vab)
			|| !TestTrue(TEXT("Enter VAB"), Vab->EnterVab(&Controller))
			|| !TestTrue(TEXT("Load CF25R Pathfinder"),
				Vab->LoadCatalogCraft(FName(TEXT("cosmfoundry.base:cf25_pathfinder")))))
		{
			return true;
		}
		State->Body = Home.Handle;
		State->SurfaceRadiusM = Home.SurfaceRadiusM;
		State->GM = Home.GM;
		Vab->StartLaunch();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Launched CF25R Pathfinder"), Ship))
		{
			return true;
		}
		State->FuelOnPadKg = Ship->GetTotalActiveFuelKg();
		return true;
	});

	Scenario->AddStep(TEXT("starting the built-in ascent guidance from the pad"),
		[this, State](ACosmPlayerController& Controller) -> bool
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Vessel on the pad"), Ship)) { return true; }
		FVector PositionM, VelocityMps;
		if (!Ship->HasGroundContact()
			|| !Ship->GetBodyRelativeState(State->Body, PositionM, VelocityMps))
		{
			return false;
		}
		const FVector SpinRad = Ship->GetBodyAngularVelocityRadPerSec();
		const FVector Settled = VelocityMps - FVector::CrossProduct(SpinRad, PositionM);
		if (Settled.Size() >= 1.0) { return false; }
		State->PadRadiusM = PositionM.Size();
		auto* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		FString Error;
		if (!TestTrue(TEXT("Ascent guidance accepts the CF25R Pathfinder"),
			Control && Control->StartAscent(*Ship, Error)))
		{
			AddError(Error);
		}
		return true;
	});

	Scenario->AddStep(TEXT("flying the CF25R Pathfinder into a parking orbit"),
		[this, State](ACosmPlayerController& Controller) -> bool
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		auto* Control = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		if (!TestNotNull(TEXT("Vessel in flight"), Ship) || !TestNotNull(TEXT("Flight control"), Control))
		{
			return true;
		}
		const auto& Task = Control->ReadState(Ship).Ascent;
		if (!TestTrue(TEXT("Ascent task present"), Task.IsSet())) { return true; }
		FVector PositionM, VelocityMps;
		if (!Ship->GetBodyRelativeState(State->Body, PositionM, VelocityMps)) { return true; }
		const double RadiusM = PositionM.Size();
		if (!State->bLiftedOff && RadiusM - State->PadRadiusM >= 5.0)
		{
			State->bLiftedOff = true;
			Controller.CosmWarp(3);
		}
		if (Task->IsRunning()) { return false; }

		TestTrue(FString::Printf(TEXT("Ascent guidance outcome: %s"), *Task->Reason),
			Task->Phase == ECosmAscentPhase::Orbit);
		const double NowSec = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		FOrbitalElements Elements;
		const bool bElements = CosmKepler::StateToElements(PositionM, VelocityMps, State->GM, NowSec, Elements);
		const bool bBound = bElements && Elements.SemiMajorAxisM > 0.0
			&& Elements.Eccentricity >= 0.0 && Elements.Eccentricity < 1.0;
		const double PeriapsisAltM = bBound
			? Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) - State->SurfaceRadiusM : -1.0e9;
		TestTrue(TEXT("CF25R Pathfinder reaches a bound parking orbit above the atmosphere"),
			bBound && PeriapsisAltM > 100000.0 && Elements.Eccentricity < 0.1);
		TestEqual(TEXT("The booster was jettisoned and the lander is the active stage"),
			Ship->GetCurrentStage(), 1);
		TestTrue(TEXT("The orbital lander retains landing legs, RCS and fuel"),
			Ship->GetActiveLegCount() == 4 && Ship->HasRcs() && Ship->GetCurrentStageFuelKg() > 0.0
			&& Ship->GetTotalActiveFuelKg() < State->FuelOnPadKg);
		AddInfo(FString::Printf(TEXT("CF25R Pathfinder orbit: Pe=%.1f km e=%.4f stage=%d fuel=%.0f kg maxQ=%.1f kPa"),
			PeriapsisAltM / 1000.0, bBound ? Elements.Eccentricity : -1.0, Ship->GetCurrentStage(),
			Ship->GetCurrentStageFuelKg(), Task->MaxDynamicPressurePa / 1000.0));
		Controller.CosmWarp(0);
		return true;
	}, 200.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSasRetrogradeHoldTest, "CosmFoundry.Flight.SasRetrogradeHold", GameplayFlags)

bool FCosmSasRetrogradeHoldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("launching the CF25R Pathfinder for an SAS retrograde hold"), [this](ACosmPlayerController& Controller)
	{
		UCosmVabSubsystem* Vab = Controller.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if (!TestNotNull(TEXT("VAB subsystem"), Vab)) { return true; }
		if (!TestTrue(TEXT("Enter VAB"), Vab->EnterVab(&Controller))) { return true; }
		TestTrue(TEXT("Load CF25R Pathfinder"), Vab->LoadCatalogCraft(FName(TEXT("cosmfoundry.base:cf25_pathfinder"))));
		Vab->StartLaunch();
		const AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		TestTrue(TEXT("CF25R Pathfinder launches as pawn"), Ship != nullptr && Ship->GetCurrentStage() == 0);
		return true;
	});
	Scenario->AddStep(TEXT("switching from prograde to retrograde holds attitude without a limit cycle"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("Orbit, time and home body"), Orbit && Time && GetHomeBody(*this, World, Home))) { return true; }
		if (!TestTrue(TEXT("Lander has RCS before the hold test"), Ship.HasRcs())) { return true; }

		const double R = Home.SurfaceRadiusM + 220000.0;
		const double Speed = FMath::Sqrt(Home.GM / R);
		const FVector RelPos(R, 0.0, 0.0);
		const FVector RelVel(0.0, Speed, 0.0);
		if (!TestTrue(TEXT("Park the Pathfinder on rails"), Ship.ForceRailsStateAround(Home.Handle, Home.UniPosM + RelPos, RelVel)))
		{
			return true;
		}
		Controller.CosmStage();
		TestEqual(TEXT("Booster separated, lander is the active stage"), Ship.GetCurrentStage(), 1);
		const double RcsAuthorityMps2 = Ship.GetRcsAuthority(FVector::RightVector);
		AddInfo(FString::Printf(TEXT("CF25R lander lateral RCS authority %.4f m/s2 (mass %.0f kg)"),
			RcsAuthorityMps2, Ship.GetWetMassKg()));
		TestTrue(TEXT("Staged CF25R lander has usable RCS translation authority (>0.08 m/s2)"),
			RcsAuthorityMps2 > 0.08);
		Ship.CutThrottle();
		Ship.StopRcs();
		Ship.SetSasMode(0);
		Ship.SetAutomationCommand({});
		Ship.SetLandedSleep(false);
		if (Ship.IsOnRails()) { Ship.ToggleManual(); }
		TestTrue(TEXT("Retrograde hold is tested in manual torque flight"), !Ship.IsOnRails());

		const FVector Up = RelPos.GetSafeNormal();
		const FVector Prograde = RelVel.GetSafeNormal();
		Ship.SetActorRotation(FRotationMatrix::MakeFromZX(Prograde, Up).Rotator().Quaternion());
		Ship.SetBodyRelativeState(Home.Handle, RelPos, RelVel);
		if (!Ship.IsManualControlOverride() || Ship.IsOnRails())
		{
			if (!Ship.IsOnRails()) { Ship.ToggleManual(); }
			if (Ship.IsOnRails()) { Ship.ToggleManual(); }
		}
		TestTrue(TEXT("Retrograde hold is tested in manual torque flight"),
			!Ship.IsOnRails() && Ship.IsManualControlOverride());
		Ship.SetBodyRelativeState(Home.Handle, RelPos, RelVel);
		Ship.SetSasMode(int32(ECosmVesselSasMode::Prograde));

		const double Dt = 1.0 / 120.0;
		const double StartSec = Time->GetUniverseTime();
		auto Advance = [&](double Seconds)
		{
			const int32 Steps = FMath::RoundToInt(Seconds / Dt);
			for (int32 Step = 0; Step < Steps; ++Step)
			{
				Time->SetUniverseTime(Time->GetUniverseTime() + Dt);
				Ship.Tick(static_cast<float>(Dt));
			}
		};
		auto RetroErrorDeg = [&]()
		{
			FVector P, V;
			if (!Ship.GetBodyRelativeState(Home.Handle, P, V)) { return 180.0; }
			const FVector Target = -V.GetSafeNormal();
			const FVector Nose = Ship.GetPhysicsAttitude().RotateVector(FVector::UpVector);
			return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Nose, Target), -1.0, 1.0)));
		};

		Advance(8.0);
		const double ProgradeError = [&]()
		{
			FVector P, V;
			if (!Ship.GetBodyRelativeState(Home.Handle, P, V)) { return 180.0; }
			const FVector Target = V.GetSafeNormal();
			const FVector Nose = Ship.GetPhysicsAttitude().RotateVector(FVector::UpVector);
			return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Nose, Target), -1.0, 1.0)));
		}();
		AddInfo(FString::Printf(TEXT("SAS RET test: prograde settled error=%.2f deg omega=%.3f deg/s"),
			ProgradeError, FMath::RadiansToDegrees(Ship.GetAngularVelocityLocalRad().Size())));
		TestTrue(TEXT("Prograde settles before the retrograde switch"), ProgradeError < 3.0);

		Ship.SetSasMode(int32(ECosmVesselSasMode::Retrograde));
		TestTrue(TEXT("Retrograde switch keeps manual flight"), !Ship.IsOnRails());
		double MaxErrorDeg = 0.0;
		int32 SignChanges = 0;
		double PrevOmegaX = 0.0;
		for (int32 Sample = 0; Sample < 15; ++Sample)
		{
			Advance(2.0);
			const FVector Omega = Ship.GetAngularVelocityLocalRad();
			if (FMath::Abs(Omega.X) > 1.0e-4 && PrevOmegaX * Omega.X < 0.0) { ++SignChanges; }
			if (FMath::Abs(Omega.X) > 1.0e-4) { PrevOmegaX = Omega.X; }
			const double ErrorNow = RetroErrorDeg();
			if (Sample >= 1) { MaxErrorDeg = FMath::Max(MaxErrorDeg, ErrorNow); }
			AddInfo(FString::Printf(TEXT("SAS RET test: t=%.0f s error=%.2f deg omega=(%.4f,%.4f,%.4f) rad/s"),
				(Sample + 1) * 2.0, ErrorNow, Omega.X, Omega.Y, Omega.Z));
		}
		const double FinalError = RetroErrorDeg();
		const double FinalOmega = Ship.GetAngularVelocityLocalRad().Size();
		AddInfo(FString::Printf(TEXT("SAS RET test: elapsed=%.1f finalError=%.2f maxError=%.2f omega=%.4f signChanges=%d"),
			Time->GetUniverseTime() - StartSec, FinalError, MaxErrorDeg, FinalOmega, SignChanges));
		TestTrue(TEXT("Retrograde converges to within 3 degrees"), FinalError < 3.0);
		TestTrue(TEXT("Retrograde hold leaves negligible residual angular rate"), FinalOmega < 0.02);
		TestEqual(TEXT("Retrograde switch does not oscillate across the command axis"), SignChanges, 0);

		// A powered retrograde burn exercises the gimbal/thrust torque path as well.
		Ship.SetPilotThrottle(0.2);
		double BurnMaxErrorDeg = 0.0;
		double BurnMaxOmega = 0.0;
		for (int32 Sample = 0; Sample < 5; ++Sample)
		{
			Advance(1.0);
			const double ErrorNow = RetroErrorDeg();
			const double OmegaNow = Ship.GetAngularVelocityLocalRad().Size();
			BurnMaxErrorDeg = FMath::Max(BurnMaxErrorDeg, ErrorNow);
			BurnMaxOmega = FMath::Max(BurnMaxOmega, OmegaNow);
			AddInfo(FString::Printf(TEXT("SAS RET burn test: t=%.0f s error=%.2f deg omega=%.4f rad/s throttle=%.2f"),
				Sample + 1.0, ErrorNow, OmegaNow, Ship.GetThrottle()));
		}
		Ship.CutThrottle();
		TestTrue(TEXT("Powered retrograde hold keeps the nose on target"), BurnMaxErrorDeg < 5.0);
		TestTrue(TEXT("Powered retrograde hold does not oscillate"), BurnMaxOmega < 0.08);

		// Near-zero speed during hover / terminal descent: a velocity vector that
		// chatters across zero must not flip the retrograde target 180 degrees
		// every frame (the old regular back-and-forth swing).
		{
			FVector HoldPos, HoldVel;
			Ship.GetBodyRelativeState(Home.Handle, HoldPos, HoldVel);
			const FVector NoseAtZero = Ship.GetPhysicsAttitude().GetAxisZ();
			double ZeroMaxErrorDeg = 0.0;
			double ZeroMaxOmega = 0.0;
			for (int32 Step = 0; Step < 240; ++Step)
			{
				const double Sign = ((Step / 15) % 2 == 0) ? 1.0 : -1.0;
				Ship.SetBodyRelativeState(Home.Handle, HoldPos, NoseAtZero * (0.2 * Sign));
				Advance(Dt);
				const FVector Nose = Ship.GetPhysicsAttitude().GetAxisZ();
				const double Error = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
					FVector::DotProduct(Nose, NoseAtZero), -1.0, 1.0)));
				ZeroMaxErrorDeg = FMath::Max(ZeroMaxErrorDeg, Error);
				ZeroMaxOmega = FMath::Max(ZeroMaxOmega, Ship.GetAngularVelocityLocalRad().Size());
			}
			AddInfo(FString::Printf(TEXT("SAS RET zero-speed latch: maxError=%.2f deg maxOmega=%.4f rad/s"),
				ZeroMaxErrorDeg, ZeroMaxOmega));
			TestTrue(TEXT("Near-zero velocity keeps the latched retrograde target without swinging"),
				ZeroMaxErrorDeg < 5.0 && ZeroMaxOmega < 0.05);
		}

		// Near-vertical retrograde (descent / entry): the velocity direction is
		// within 11.5 degrees of radial. The old fixed radial roll reference
		// jumped to a fallback ~90 degrees away at the 0.98 dot threshold and
		// made SAS roll back and forth as the flight path crossed it.
		{
			const FVector Tangent(0.0, 1.0, 0.0);
			const FVector Normal(0.0, 0.0, 1.0);
			const double SpeedMps = 600.0;
			auto VelocityAt = [&](double TiltDeg)
			{
				const double T = FMath::DegreesToRadians(TiltDeg);
				return (-Up * FMath::Cos(T) - Tangent * FMath::Sin(T)) * SpeedMps;
			};
			auto AttitudeAt = [&](double TiltDeg)
			{
				const double T = FMath::DegreesToRadians(TiltDeg);
				const FVector Target = Up * FMath::Cos(T) + Tangent * FMath::Sin(T);
				return FRotationMatrix::MakeFromZX(Target, Normal).Rotator().Quaternion();
			};
			Ship.SetBodyRelativeState(Home.Handle, RelPos, VelocityAt(8.0));
			Ship.SetActorRotation(AttitudeAt(8.0));
			Ship.SetBodyRelativeState(Home.Handle, RelPos, VelocityAt(8.0));
			Ship.SetSasMode(int32(ECosmVesselSasMode::Retrograde));
			Advance(1.0);
			double ThresholdMaxRollRate = 0.0;
			double ThresholdMaxErrorDeg = 0.0;
			for (int32 Leg = 0; Leg < 8; ++Leg)
			{
				const double TiltDeg = (Leg % 2 == 0) ? 15.0 : 8.0;
				Ship.SetBodyRelativeState(Home.Handle, RelPos, VelocityAt(TiltDeg));
				for (int32 Sample = 0; Sample < 4; ++Sample)
				{
					Advance(0.125);
					FVector P, V;
					Ship.GetBodyRelativeState(Home.Handle, P, V);
					const FVector Target = -V.GetSafeNormal();
					const FVector Nose = Ship.GetPhysicsAttitude().GetAxisZ();
					const double Error = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
						FVector::DotProduct(Nose, Target), -1.0, 1.0)));
					const double RollRate = FMath::Abs(Ship.GetAngularVelocityLocalRad().Z);
					ThresholdMaxErrorDeg = FMath::Max(ThresholdMaxErrorDeg, Error);
					if (Leg >= 1 || Sample >= 2)
					{
						ThresholdMaxRollRate = FMath::Max(ThresholdMaxRollRate, RollRate);
					}
				}
			}
			AddInfo(FString::Printf(TEXT("SAS RET near-vertical threshold: maxError=%.2f deg maxRollRate=%.4f rad/s"),
				ThresholdMaxErrorDeg, ThresholdMaxRollRate));
			TestTrue(TEXT("Near-vertical retrograde stays on target without roll-reference flips"),
				ThresholdMaxErrorDeg < 8.0 && ThresholdMaxRollRate < 0.03);
		}

		// Steep atmospheric entry: heatshield-forward (retrograde) is the
		// aerodynamically loaded attitude.
		const double EntryAltM = FMath::Max(Home.AtmosphereTopM * 0.5, 25000.0);
		const FVector EntryPos = Up * (Home.SurfaceRadiusM + EntryAltM);
		const FVector EntryVel = FVector(0.0, 1800.0, 0.0) - Up * 120.0;
		Ship.SetActorRotation(FRotationMatrix::MakeFromZX(-EntryVel.GetSafeNormal(), Up).Rotator().Quaternion());
		Ship.SetBodyRelativeState(Home.Handle, EntryPos, EntryVel);
		Ship.SetSasMode(int32(ECosmVesselSasMode::Retrograde));
		double EntryMaxErrorDeg = 0.0;
		double EntryMaxOmega = 0.0;
		for (int32 Sample = 0; Sample < 6; ++Sample)
		{
			Advance(0.5);
			const double ErrorNow = RetroErrorDeg();
			const double OmegaNow = Ship.GetAngularVelocityLocalRad().Size();
			EntryMaxErrorDeg = FMath::Max(EntryMaxErrorDeg, ErrorNow);
			EntryMaxOmega = FMath::Max(EntryMaxOmega, OmegaNow);
			AddInfo(FString::Printf(TEXT("SAS RET entry test: t=%.1f s error=%.2f deg omega=%.4f rad/s alt=%.1f km"),
				(Sample + 1) * 0.5, ErrorNow, OmegaNow, EntryPos.Size() / 1000.0));
		}
		AddInfo(FString::Printf(TEXT("SAS RET entry summary: maxError=%.2f deg maxOmega=%.4f rad/s"),
			EntryMaxErrorDeg, EntryMaxOmega));
		TestTrue(TEXT("Retrograde entry hold stays on target"), EntryMaxErrorDeg < 10.0);
		TestTrue(TEXT("Retrograde entry hold does not oscillate"), EntryMaxOmega < 0.1);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
