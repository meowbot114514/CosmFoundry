// S27 gameplay regressions: optional joint damage persistence across save/load
// and a century of manual<->rails handoffs plus a 183-day analytic coast.
#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmFlightCheckpoint.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmRcs.h"
#include "CosmRigidBody.h"
#include "CosmSaveGame.h"
#include "CosmSaveSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselAssembler.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeExit.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmS27DamagePersistenceTest, "CosmFoundry.Flight.DamagePersistence", GameplayFlags)
bool FCosmS27DamagePersistenceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FDamageSaved
	{
		FString Slot;
		int32 JointCount = 0;
	};
	auto Saved = MakeShared<FDamageSaved>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("seeding and saving joint damage on a three-part stack"), [this, Saved](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto* Design = NewObject<UVesselDefinition>(&Ship);
		for (const FName Id : { FName(TEXT("probe_octo")), FName(TEXT("tank_s_short")), FName(TEXT("engine_spark")) })
		{
			auto& Mount = Design->Parts.AddDefaulted_GetRef();
			Mount.Part = CosmPartCatalog::CreatePart(Design, Id);
			Mount.RelTransform = FTransform(FQuat::Identity,
				FVector(0.0, 0.0, 200.0 * Design->Parts.Num()), Mount.Part->Physics.SizeM);
		}
		Ship.ApplyCraftDefinition(Design);
		Saved->JointCount = Ship.GetStructureGraph().Joints.Num();
		if (!TestEqual(TEXT("Three-part stack has two joints"), Saved->JointCount, 2)) { return true; }

		// Seed through the public systems state; check old-save/empty clears it.
		auto State = Ship.CaptureSystemsState();
		State.JointDamage = { 0.15, 0.45 };
		State.JointDamageEnvelope = { 0.9, 1.3 };
		TestTrue(TEXT("Systems state with valid damage arrays is valid"), State.IsValid());
		Ship.RestoreSystemsState(State);
		TestEqual(TEXT("Seeded damage restores on joint 0"), Ship.GetJointDamage(0), 0.15, 1.0e-12);
		TestEqual(TEXT("Seeded damage restores on joint 1"), Ship.GetJointDamage(1), 0.45, 1.0e-12);
		TestEqual(TEXT("Seeded envelope restores on joint 1"), Ship.GetJointDamageEnvelope(1), 1.3, 1.0e-12);
		TestEqual(TEXT("Two damaged joints are counted"), Ship.GetDamagedJointCount(), 2);
		TestFalse(TEXT("Seeded 0.45 damage has not failed"), Ship.IsJointDamageFailed(1));

		// Old-save defaults (empty arrays) clear prior damage instead of keeping it.
		auto EmptyState = Ship.CaptureSystemsState();
		EmptyState.JointDamage.Reset();
		EmptyState.JointDamageEnvelope.Reset();
		Ship.RestoreSystemsState(EmptyState);
		TestEqual(TEXT("Empty legacy damage arrays clear tracker"), Ship.GetJointDamage(0), 0.0, 1.0e-15);
		TestEqual(TEXT("Cleared tracker has no damaged joints"), Ship.GetDamagedJointCount(), 0);

		// Mismatched array length clears instead of partially applying.
		auto BadState = Ship.CaptureSystemsState();
		BadState.JointDamage = { 0.5 };
		BadState.JointDamageEnvelope = { 1.0 };
		Ship.RestoreSystemsState(BadState);
		TestEqual(TEXT("Mismatched damage array length clears tracker"), Ship.GetJointDamage(0), 0.0, 1.0e-15);

		// Seed again for the save/load round trip.
		State = Ship.CaptureSystemsState();
		State.JointDamage = { 0.25, 0.55 };
		State.JointDamageEnvelope = { 1.0, 1.4 };
		Ship.RestoreSystemsState(State);
		Saved->Slot = TEXT("qa-s27-damage-") + FGuid::NewGuid().ToString();
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		FString Error;
		if (!TestTrue(TEXT("Save hull with joint damage"), Saves->SaveSlot(Saved->Slot, Error)))
		{
			AddError(Error);
		}
		return true;
	});

	Scenario->AddStep(TEXT("loading and verifying persisted joint damage"), [this, Saved](ACosmPlayerController& Controller)
	{
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		ON_SCOPE_EXIT
		{
			if (Saves && !Saved->Slot.IsEmpty()) { Saves->DeleteSlot(Saved->Slot); }
		};
		FString Error;
		if (!TestTrue(TEXT("Load hull with joint damage"), Saves->LoadSlot(Saved->Slot, Error)))
		{
			AddError(Error);
			return true;
		}
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		AddInfo(FString::Printf(TEXT("Restored damage: joints=%d d0=%.3f d1=%.3f e0=%.3f e1=%.3f"),
			Ship.GetStructureGraph().Joints.Num(), Ship.GetJointDamage(0), Ship.GetJointDamage(1),
			Ship.GetJointDamageEnvelope(0), Ship.GetJointDamageEnvelope(1)));
		TestEqual(TEXT("Restored stack keeps its joint count"), Ship.GetStructureGraph().Joints.Num(), Saved->JointCount);
		TestEqual(TEXT("Restored joint 0 damage persists"), Ship.GetJointDamage(0), 0.25, 1.0e-9);
		TestEqual(TEXT("Restored joint 1 damage persists"), Ship.GetJointDamage(1), 0.55, 1.0e-9);
		TestEqual(TEXT("Restored envelope persists"), Ship.GetJointDamageEnvelope(1), 1.4, 1.0e-9);
		TestEqual(TEXT("Restored damaged joint count"), Ship.GetDamagedJointCount(), 2);
		const auto Captured = Ship.CaptureSystemsState();
		TestEqual(TEXT("Restored systems snapshot keeps damage array size"), Captured.JointDamage.Num(), 2);
		if (Captured.JointDamage.Num() == 2)
		{
			TestEqual(TEXT("Systems snapshot damage value"), Captured.JointDamage[1], 0.55, 1.0e-9);
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmS27RailsHandoffTest, "CosmFoundry.Flight.RailsHandoff100", GameplayFlags)
bool FCosmS27RailsHandoffTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double OrbitAltitudeM = 200000.0;
	const double CoastDays = 183.0;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("cycling manual and rails one hundred times and coasting 183 days"), [this, OrbitAltitudeM, CoastDays](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!Orbit || !Time) { AddError(TEXT("Missing orbit/time subsystem")); return true; }

		const double RadiusM = Home.SurfaceRadiusM
			+ FMath::Max(OrbitAltitudeM, Home.AtmosphereTopM + 50000.0);
		const double CircularSpeed = FMath::Sqrt(Home.GM / RadiusM);
		const FVector RelPosM(RadiusM, 0.0, 0.0);
		const FVector RelVelMps(0.0, CircularSpeed, 0.0);
		Ship.CutThrottle();
		Ship.SetBodyRelativeState(Home.Handle, RelPosM, RelVelMps);
		const double MassBefore = Ship.GetWetMassKg();
		Time->SetUniverseTime(Time->GetUniverseTime());
		if (!TestTrue(TEXT("Force rails around the home body"),
			Ship.ForceRailsStateAround(Home.Handle, Ship.GetUniversePosMeters(), RelVelMps)))
		{
			return true;
		}

		bool bAllFinite = true;
		double MaxReturnDriftM = 0.0;
		int32 FailedLeave = 0;
		int32 FailedReturn = 0;
		for (int32 Cycle = 0; Cycle < 100; ++Cycle)
		{
			const FVector BeforePos = Ship.GetUniversePosMeters();
			Ship.ToggleManual();
			if (Ship.IsOnRails()) { ++FailedLeave; }
			const FVector ManualPos = Ship.GetUniversePosMeters();
			MaxReturnDriftM = FMath::Max(MaxReturnDriftM, (ManualPos - BeforePos).Size());
			bAllFinite = bAllFinite && !ManualPos.ContainsNaN() && !Ship.GetUniverseVelMps().ContainsNaN();

			Ship.ToggleManual();
			if (!Ship.IsOnRails()) { ++FailedReturn; }
			const FVector RailsPos = Ship.GetUniversePosMeters();
			MaxReturnDriftM = FMath::Max(MaxReturnDriftM, (RailsPos - ManualPos).Size());
			bAllFinite = bAllFinite && !RailsPos.ContainsNaN() && !Ship.GetUniverseVelMps().ContainsNaN();
		}
		AddInfo(FString::Printf(TEXT("Handoff100: leaveFailed=%d returnFailed=%d maxDrift=%.6e m finite=%d mass=%.1f"),
			FailedLeave, FailedReturn, MaxReturnDriftM, bAllFinite ? 1 : 0, Ship.GetWetMassKg()));
		TestEqual(TEXT("Every manual leave succeeds"), FailedLeave, 0);
		TestEqual(TEXT("Every return to rails succeeds"), FailedReturn, 0);
		TestTrue(TEXT("All 100 handoff cycles stay finite"), bAllFinite);
		TestTrue(TEXT("Handoffs keep the orbital state continuous"), MaxReturnDriftM < 0.01);
		TestEqual(TEXT("Handoffs do not lose mass"), Ship.GetWetMassKg(), MassBefore, 1.0e-6);
		TestTrue(TEXT("Vessel remains on rails after 100 cycles"), Ship.IsOnRails());

		// 183-day analytic coast: advance universe time and let AdvanceRails
		// catch up in its bounded slices.
		const double StartSec = Ship.GetStateUniverseTimeSec();
		const FVector StartRelPos = Ship.GetUniversePosMeters() - Home.UniPosM;
		const double CoastSec = CoastDays * 86400.0;
		Time->SetUniverseTime(StartSec + CoastSec);
		int32 TickCalls = 0;
		while (TickCalls < 200 && Ship.GetStateUniverseTimeSec() < StartSec + CoastSec - 1.0)
		{
			Ship.Tick(0.0f);
			++TickCalls;
		}
		const double FinalSec = Ship.GetStateUniverseTimeSec();
		FCosmBodyInfo HomeAtFinal;
		const bool bHomeFinal = Orbit->GetBodyInfoAtTime(Home.Handle, FinalSec, HomeAtFinal);
		const FVector FinalPos = Ship.GetUniversePosMeters();
		const FVector FinalVel = Ship.GetUniverseVelMps();
		const double RadiusAfter = bHomeFinal ? FVector::Dist(FinalPos, HomeAtFinal.UniPosM) : 0.0;
		AddInfo(FString::Printf(TEXT("183-day coast: reached=%.1f/%.1f s ticks=%d r=%.1f m (start %.1f) v=%.2f finite=%d"),
			FinalSec - StartSec, CoastSec, TickCalls, RadiusAfter, RadiusM, FinalVel.Size(),
			(!FinalPos.ContainsNaN() && !FinalVel.ContainsNaN()) ? 1 : 0));
		TestTrue(TEXT("183-day coast catches up to the target universe time"),
			FinalSec >= StartSec + CoastSec - 1.0);
		TestTrue(TEXT("183-day coast position/velocity stay finite"),
			!FinalPos.ContainsNaN() && !FinalVel.ContainsNaN() && bHomeFinal);
		TestTrue(TEXT("183-day coast remains bound near the starting orbit"),
			RadiusAfter > RadiusM * 0.5 && RadiusAfter < RadiusM * 2.0
			&& FinalVel.Size() > CircularSpeed * 0.5 && FinalVel.Size() < CircularSpeed * 2.0);
		const FVector FinalRelPos = bHomeFinal ? FinalPos - HomeAtFinal.UniPosM : FVector::ZeroVector;
		TestTrue(TEXT("183-day coast actually advances the orbital phase"),
			(FinalRelPos - StartRelPos).Size() > 1000.0);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRcsImpulsePointTest, "CosmFoundry.Flight.RCSImpulsePoint", GameplayFlags)
bool FCosmRcsImpulsePointTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("measuring RCS impulse at offset ports and free-spin conservation"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!TestTrue(TEXT("Time subsystem is available"), Time != nullptr)) { return true; }

		const double StartSec = 1200.0;
		const double FixedDt = 1.0 / 120.0;
		const double SmallPulseSec = 1.0e-4;
		const double LongPulseSec = 0.10;
		const double AltitudeM = FMath::Max(300000.0, Home.AtmosphereTopM + 100000.0);
		const double RadiusM = Home.SurfaceRadiusM + AltitudeM;
		const FVector InitialRelPos(RadiusM, 0.0, 0.0);
		const FVector InitialRelVel(0.0, FMath::Sqrt(Home.GM / RadiusM), 0.0);
		const FQuat InitialAttitude = (FQuat(FVector::UpVector, 0.3) * FQuat(FVector::ForwardVector, 0.2)).GetNormalized();

		Ship.ApplyCraftDefinition(CosmVesselAssembler::CreateSignalSatellite(&Ship));
		const TArray<double> InitialStageFuel = Ship.StageFuelKg;
		TestTrue(TEXT("Signal satellite has RCS ports and non-zero COM offset"),
			Ship.HasRcs() && !Ship.CenterOfMassLocalM.IsNearlyZero(1.0e-6));

		auto ResetShip = [&]()
		{
			Time->SetUniverseTime(StartSec);
			Ship.CutThrottle();
			Ship.StopRcs();
			Ship.SetSasMode(0);
			Ship.SetAutomationCommand({});
			auto Steering = Ship.CaptureSteeringState();
			Steering.Throttle = 0.0;
			Steering.SasMode = 0;
			Steering.ManualAngularVelocityLocalRad = FVector::ZeroVector;
			Steering.GuidanceDirection = FVector::ZeroVector;
			Steering.GuidanceThrottleAxis = 0.0f;
			Steering.GuidanceThrottleTarget.Reset();
			Steering.GuidanceAlignmentAxis = FVector::ZeroVector;
			Steering.EngineDeltaVMps = FVector::ZeroVector;
			Steering.RcsTranslation = FVector::ZeroVector;
			Steering.RcsRemainingSec = 0.0;
			Steering.bBalanceRcs = true;
			Ship.RestoreSteeringState(Steering);
			Ship.RestoreStageFuelState(0, InitialStageFuel);
			Ship.SetActorRotation(InitialAttitude);
			Ship.SetBodyRelativeState(Home.Handle, InitialRelPos, InitialRelVel);
		};
		auto AdvanceOneStep = [&]()
		{
			Time->SetUniverseTime(Time->GetUniverseTime() + FixedDt);
			Ship.Tick(static_cast<float>(FixedDt));
		};
		auto ComVelocity = [&]()
		{
			FVector RelPos, RefVel;
			Ship.GetBodyRelativeState(Home.Handle, RelPos, RefVel);
			return RefVel + Ship.GetPhysicsAttitude().RotateVector(
				FVector::CrossProduct(Ship.GetAngularVelocityLocalRad(), Ship.CenterOfMassLocalM));
		};

		// A tiny 1e-4 s pulse must reach the rigid body (S25 tight impulse threshold).
		ResetShip();
		const FVector V0 = ComVelocity();
		const FVector W0 = Ship.GetAngularVelocityLocalRad();
		const double Mass0 = Ship.GetWetMassKg();
		const FVector Com0 = Ship.CenterOfMassLocalM;
		const FCosmInertiaTensor InverseInertia0 = Ship.GetInverseInertiaTensorLocalKgM2();
		AdvanceOneStep();
		const FVector CoastDV = ComVelocity() - V0;
		const FVector CoastDW = Ship.GetAngularVelocityLocalRad() - W0;

		ResetShip();
		if (!TestTrue(TEXT("Tiny unbalanced RCS pulse accepted"),
			Ship.RequestRcsPulse(FVector::RightVector, SmallPulseSec, false))) { return true; }
		AdvanceOneStep();
		const FVector PulseDV = ComVelocity() - V0;
		const FVector PulseDW = Ship.GetAngularVelocityLocalRad() - W0;
		const FVector RcsDV = PulseDV - CoastDV;
		const FVector RcsDW = PulseDW - CoastDW;
		const FCosmRcsSolution SmallOutput = Ship.GetLastRcsOutput();
		const FVector SmallForceLocal = SmallOutput.ForceLocalN;
		const FVector SmallTorqueLocal = SmallOutput.TorqueLocalNm;
		const FVector SmallImpulseLocal = SmallForceLocal * SmallPulseSec;
		const FVector SmallTorqueImpulseLocal = SmallTorqueLocal * SmallPulseSec;
		const FVector ExpectedDV = InitialAttitude.RotateVector(SmallImpulseLocal) / Mass0;
		const FVector ExpectedDW = InverseInertia0.Multiply(SmallTorqueImpulseLocal);
		FVector RowImpulseLocal = FVector::ZeroVector;
		FVector RowTorqueImpulseLocal = FVector::ZeroVector;
		int32 RcsRowCount = 0;
		for (const CosmStructure::FCosmPartForceRecord& Row : Ship.GetStepForceRecords())
		{
			if (Row.Source != CosmStructure::ECosmLoadSource::Rcs) { continue; }
			++RcsRowCount;
			RowImpulseLocal += Row.ForceLocalN * FixedDt;
			RowTorqueImpulseLocal += (Row.TorqueLocalNm
				+ FVector::CrossProduct(Row.PointLocalM - Com0, Row.ForceLocalN)) * FixedDt;
		}
		const double DvScale = FMath::Max(1.0e-12, ExpectedDV.Size());
		const double DwScale = FMath::Max(1.0e-12, ExpectedDW.Size());
		const double TorqueScale = FMath::Max(1.0e-12, SmallTorqueImpulseLocal.Size());
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-D10 smallPulse rows=%d dv=(%.3e,%.3e,%.3e) exp=(%.3e,%.3e,%.3e) dw=(%.3e,%.3e,%.3e) exp=(%.3e,%.3e,%.3e) rowErr=%.3e torqueRowErr=%.3e"),
			RcsRowCount, RcsDV.X, RcsDV.Y, RcsDV.Z, ExpectedDV.X, ExpectedDV.Y, ExpectedDV.Z,
			RcsDW.X, RcsDW.Y, RcsDW.Z, ExpectedDW.X, ExpectedDW.Y, ExpectedDW.Z,
			(RowImpulseLocal - SmallImpulseLocal).Size(), (RowTorqueImpulseLocal - SmallTorqueImpulseLocal).Size()));
		TestTrue(TEXT("Small pulse produces non-zero RCS force and torque"),
			RcsRowCount > 0 && SmallForceLocal.Size() > 1.0 && SmallTorqueLocal.Size() > 1.0);
		TestTrue(TEXT("Small RCS impulse changes COM velocity by J/m (not swallowed)"),
			RcsDV.Size() > 1.0e-8 && (RcsDV - ExpectedDV).Size() < 1.0e-4 * DvScale);
		TestTrue(TEXT("Small RCS torque changes angular velocity by I^-1 (r x J)"),
			RcsDW.Size() > 1.0e-8 && (RcsDW - ExpectedDW).Size() < 1.0e-4 * DwScale);
		TestTrue(TEXT("ForceLedger RCS rows match RcsOutput force impulse"),
			(RowImpulseLocal - SmallImpulseLocal).Size() < 1.0e-7 * FMath::Max(1.0e-12, SmallImpulseLocal.Size()));
		TestTrue(TEXT("ForceLedger RCS rows match RcsOutput torque impulse"),
			(RowTorqueImpulseLocal - SmallTorqueImpulseLocal).Size() < 1.0e-7 * TorqueScale);

		// Longer pulse, then free coast: angular momentum and rotational energy stay constant.
		ResetShip();
		if (!TestTrue(TEXT("Long unbalanced RCS pulse accepted"),
			Ship.RequestRcsPulse(FVector::RightVector, LongPulseSec, false))) { return true; }
		int32 PulseSteps = 0;
		while (Ship.GetRcsRemainingSec() > 1.0e-9 && PulseSteps < 24)
		{
			AdvanceOneStep();
			++PulseSteps;
		}
		TestEqual(TEXT("Long RCS pulse consumes twelve fixed steps"), PulseSteps, 12);
		TestTrue(TEXT("RCS pulse finishes and stops applying force"), Ship.GetRcsRemainingSec() <= 1.0e-9);
		Ship.StopRcs();
		const FCosmInertiaTensor InertiaAfter = Ship.GetInertiaTensorLocalKgM2();
		const FVector OmegaAfterPulse = Ship.GetAngularVelocityLocalRad();
		auto AngularMomentumWorld = [&]()
		{
			return Ship.GetPhysicsAttitude().RotateVector(InertiaAfter.Multiply(Ship.GetAngularVelocityLocalRad()));
		};
		auto RotationalEnergy = [&]()
		{
			const FVector Omega = Ship.GetAngularVelocityLocalRad();
			return 0.5 * FVector::DotProduct(Omega, InertiaAfter.Multiply(Omega));
		};
		const FVector L0 = AngularMomentumWorld();
		const double E0 = RotationalEnergy();
		TestTrue(TEXT("RCS pulse imparts observable spin"),
			OmegaAfterPulse.Size() > 1.0e-4 && E0 > 1.0e-9);
		bool bAnyRcsRowsDuringCoast = false;
		bool bCoastFinite = true;
		const int32 CoastSteps = 60;
		for (int32 StepIndex = 0; StepIndex < CoastSteps; ++StepIndex)
		{
			AdvanceOneStep();
			for (const CosmStructure::FCosmPartForceRecord& Row : Ship.GetStepForceRecords())
			{
				if (Row.Source == CosmStructure::ECosmLoadSource::Rcs) { bAnyRcsRowsDuringCoast = true; }
			}
			FVector RelPos, RelVel;
			bCoastFinite = bCoastFinite && Ship.GetBodyRelativeState(Home.Handle, RelPos, RelVel)
				&& !RelPos.ContainsNaN() && !RelVel.ContainsNaN();
		}
		const FVector L1 = AngularMomentumWorld();
		const double E1 = RotationalEnergy();
		const double LRel = (L1 - L0).Size() / FMath::Max(1.0e-12, L0.Size());
		const double ERel = FMath::Abs(E1 - E0) / FMath::Max(1.0e-12, E0);
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-D10 freeCoast steps=%d omega=%.5f LErr=%.3e EErr=%.3e rcsRows=%d finite=%d"),
			CoastSteps, OmegaAfterPulse.Size(), LRel, ERel, bAnyRcsRowsDuringCoast ? 1 : 0, bCoastFinite ? 1 : 0));
		TestTrue(TEXT("No RCS loads remain after the pulse"), !bAnyRcsRowsDuringCoast);
		TestTrue(TEXT("Free coast state stays finite"), bCoastFinite);
		TestTrue(TEXT("Free-spin angular momentum is conserved (relative 1e-5)"), LRel < 1.0e-5);
		TestTrue(TEXT("Free-spin rotational energy is conserved (relative 1e-5)"), ERel < 1.0e-5);
		return true;
	}, 30.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmS27DamagePersistenceOldSaveTest, "CosmFoundry.Flight.DamagePersistenceOldSave", GameplayFlags)
bool FCosmS27DamagePersistenceOldSaveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("checking old-save damage arrays, corrupt arrays and checkpoint compatibility"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		if (!TestNotNull(TEXT("Save subsystem"), Saves)) { return true; }
		auto* Design = NewObject<UVesselDefinition>(&Ship);
		for (const FName Id : { FName(TEXT("probe_octo")), FName(TEXT("tank_s_short")), FName(TEXT("engine_spark")) })
		{
			auto& Mount = Design->Parts.AddDefaulted_GetRef();
			Mount.Part = CosmPartCatalog::CreatePart(Design, Id);
			Mount.RelTransform = FTransform(FQuat::Identity,
				FVector(0.0, 0.0, 200.0 * Design->Parts.Num()), Mount.Part->Physics.SizeM);
		}
		Ship.ApplyCraftDefinition(Design);
		const int32 JointCount = Ship.GetStructureGraph().Joints.Num();
		if (!TestEqual(TEXT("Three-part stack has two joints"), JointCount, 2)) { return true; }

		auto State = Ship.CaptureSystemsState();
		State.JointDamage = { 0.25, 0.55 };
		State.JointDamageEnvelope = { 1.0, 1.4 };
		if (!TestTrue(TEXT("Seeded damage state is valid"), State.IsValid())) { return true; }
		Ship.RestoreSystemsState(State);
		TestEqual(TEXT("Seeded damage restores"), Ship.GetJointDamage(0), 0.25, 1.0e-12);

		const FString OldSlot = TEXT("qa-t1-old-damage-") + FGuid::NewGuid().ToString();
		const FString BadSlot = TEXT("qa-t1-bad-damage-") + FGuid::NewGuid().ToString();
		ON_SCOPE_EXIT
		{
			Saves->DeleteSlot(OldSlot);
			Saves->DeleteSlot(BadSlot);
		};
		FString Error;
		if (!TestTrue(TEXT("Save seeded hull to old-slot fixture"), Saves->SaveSlot(OldSlot, Error)))
		{
			AddError(Error);
			return true;
		}
		if (!TestTrue(TEXT("Save seeded hull to corrupt-slot fixture"), Saves->SaveSlot(BadSlot, Error)))
		{
			AddError(Error);
			return true;
		}
		auto FindControlled = [](UCosmSaveGame* Save) -> FCosmVesselSave*
		{
			if (!Save) { return nullptr; }
			if (FCosmVesselSave* Found = Save->Vessels.FindByPredicate([](const FCosmVesselSave& V) { return V.bControlled; }))
			{
				return Found;
			}
			return Save->Vessels.IsEmpty() ? nullptr : &Save->Vessels[0];
		};

		// 1) Old-style save: joint damage arrays omitted (empty defaults).
		{
			UCosmSaveGame* Raw = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(OldSlot, 0));
			FCosmVesselSave* Record = FindControlled(Raw);
			if (!TestNotNull(TEXT("Old-slot raw save loads"), Raw)
				|| !TestNotNull(TEXT("Old-slot saved vessel exists"), Record)) { return true; }
			TestEqual(TEXT("Old-slot saved damage arrays start populated"), Record->Systems.JointDamage.Num(), JointCount);
			Record->Systems.JointDamage.Reset();
			Record->Systems.JointDamageEnvelope.Reset();
			TestTrue(TEXT("Missing damage arrays are a valid legacy systems state"), Record->Systems.IsValid());
			if (!TestTrue(TEXT("Write legacy empty-array save bytes"),
				UGameplayStatics::SaveGameToSlot(Raw, OldSlot, 0)))
			{
				return true;
			}
			TestEqual(TEXT("Live hull still carries seeded damage before legacy load"), Ship.GetJointDamage(0), 0.25, 1.0e-12);
			if (!TestTrue(TEXT("Load legacy save with omitted damage arrays"), Saves->LoadSlot(OldSlot, Error)))
			{
				AddError(Error);
				return true;
			}
			auto& Loaded = *CastChecked<AVessel>(Controller.GetPawn());
			AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-D11 oldSave joints=%d damaged=%d d0=%.3f envelope0=%.3f"),
				Loaded.GetStructureGraph().Joints.Num(), Loaded.GetDamagedJointCount(),
				Loaded.GetJointDamage(0), Loaded.GetJointDamageEnvelope(0)));
			TestEqual(TEXT("Legacy load keeps the hull joint topology"), Loaded.GetStructureGraph().Joints.Num(), JointCount);
			TestEqual(TEXT("Legacy empty damage arrays clear the tracker"), Loaded.GetDamagedJointCount(), 0);
			TestEqual(TEXT("Legacy load leaves joint damage at zero"), Loaded.GetJointDamage(0), 0.0, 1.0e-15);
			TestTrue(TEXT("Legacy load keeps systems finite"), Loaded.CaptureSystemsState().IsValid());
			TestFalse(TEXT("Legacy load does not create structural failure"), Loaded.bStructuralFailure);

			// Corrupt save: NaN damage must be rejected by load validation without
			// disturbing the live tracker.
			auto LiveState = Loaded.CaptureSystemsState();
			LiveState.JointDamage = { 0.1, 0.2 };
			LiveState.JointDamageEnvelope = { 0.5, 0.6 };
			Loaded.RestoreSystemsState(LiveState);
			TestEqual(TEXT("Live seeded damage before corrupted load"), Loaded.GetJointDamage(0), 0.1, 1.0e-12);

			UCosmSaveGame* BadRaw = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(BadSlot, 0));
			FCosmVesselSave* BadRecord = FindControlled(BadRaw);
			if (!TestNotNull(TEXT("Corrupt-slot raw save loads"), BadRaw)
				|| !TestNotNull(TEXT("Corrupt-slot saved vessel exists"), BadRecord)) { return true; }
			BadRecord->Systems.JointDamage[0] = FMath::Sqrt(-1.0);
			TestFalse(TEXT("NaN joint damage makes the saved systems state invalid"), BadRecord->Systems.IsValid());
			if (!TestTrue(TEXT("Write NaN-damage save bytes"),
				UGameplayStatics::SaveGameToSlot(BadRaw, BadSlot, 0)))
			{
				return true;
			}
			Error.Reset();
			TestFalse(TEXT("Load rejects a save with NaN joint damage"), Saves->LoadSlot(BadSlot, Error));
			TestTrue(TEXT("Rejected save error reports invalid flight state"), Error.Contains(TEXT("Invalid flight state")));
			TestEqual(TEXT("Rejected load leaves live damage untouched"), Loaded.GetJointDamage(0), 0.1, 1.0e-12);

			// In-memory corruption: systems state validation rejects NaN/out of range
			// before RestoreSystemsState can touch the tracker.
			auto BadState = LiveState;
			BadState.JointDamage[1] = FMath::Sqrt(-1.0);
			TestFalse(TEXT("NaN damage fails systems state validation"), BadState.IsValid());
			Loaded.RestoreSystemsState(BadState);
			TestEqual(TEXT("Invalid systems restore leaves tracker untouched"), Loaded.GetJointDamage(0), 0.1, 1.0e-12);
			auto RangeState = LiveState;
			RangeState.JointDamage[0] = 1.25;
			TestFalse(TEXT("Damage above one fails systems state validation"), RangeState.IsValid());
			Loaded.RestoreSystemsState(RangeState);
			TestEqual(TEXT("Out-of-range systems restore leaves tracker untouched"), Loaded.GetJointDamage(1), 0.2, 1.0e-12);
			auto BadEnvelope = LiveState;
			BadEnvelope.JointDamageEnvelope[0] = -0.25;
			TestFalse(TEXT("Negative envelope fails systems state validation"), BadEnvelope.IsValid());

			// Corrupt out-of-range payload also rejected by actual save/load path.
			UCosmSaveGame* BadRaw2 = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(BadSlot, 0));
			FCosmVesselSave* BadRecord2 = FindControlled(BadRaw2);
			if (BadRaw2 && BadRecord2)
			{
				BadRecord2->Systems.JointDamage[0] = 1.5;
				if (UGameplayStatics::SaveGameToSlot(BadRaw2, BadSlot, 0))
				{
					Error.Reset();
					TestFalse(TEXT("Load rejects a save with damage above one"), Saves->LoadSlot(BadSlot, Error));
				}
			}
		}

		// 2) Flight checkpoint old fields: empty arrays valid, corrupted rejected.
		TestTrue(TEXT("Checkpoint accepts legacy empty damage arrays"), FCosmFlightCheckpoint::ValidJointDamage({}, {}));
		TestTrue(TEXT("Checkpoint accepts valid damage arrays"), FCosmFlightCheckpoint::ValidJointDamage({ 0.25, 0.55 }, { 1.0, 1.4 }));
		TestFalse(TEXT("Checkpoint rejects NaN damage"), FCosmFlightCheckpoint::ValidJointDamage({ FMath::Sqrt(-1.0) }, { 1.0 }));
		TestFalse(TEXT("Checkpoint rejects damage above one"), FCosmFlightCheckpoint::ValidJointDamage({ 1.25 }, { 1.0 }));
		TestFalse(TEXT("Checkpoint rejects negative envelope"), FCosmFlightCheckpoint::ValidJointDamage({ 0.2 }, { -0.1 }));
		TestFalse(TEXT("Checkpoint rejects mismatched damage/envelope length"), FCosmFlightCheckpoint::ValidJointDamage({ 0.2 }, { 0.5, 0.6 }));
		AddInfo(TEXT("RBTest:Flight:RB-D11 corruptSave rejected=1 checkpointLegacy=1"));
		return true;
	}, 30.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmS27RailsRebase183Test, "CosmFoundry.Flight.RailsRebase183", GameplayFlags)
bool FCosmS27RailsRebase183Test::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double OrbitAltitudeM = 200000.0;
	const double CoastDays = 183.0;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("100 handoffs, real origin rebase and 183-day rails coast"), [this, OrbitAltitudeM, CoastDays](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		if (!TestTrue(TEXT("Orbit, time and origin subsystems are available"), Orbit && Time && Origin)) { return true; }

		const double RadiusM = Home.SurfaceRadiusM
			+ FMath::Max(OrbitAltitudeM, Home.AtmosphereTopM + 50000.0);
		const double CircularSpeed = FMath::Sqrt(Home.GM / RadiusM);
		Ship.CutThrottle();
		Ship.SetBodyRelativeState(Home.Handle, FVector(RadiusM, 0.0, 0.0), FVector(0.0, CircularSpeed, 0.0));
		const double MassBefore = Ship.GetWetMassKg();
		Time->SetUniverseTime(Time->GetUniverseTime());
		if (!TestTrue(TEXT("Force rails around the home body"),
			Ship.ForceRailsStateAround(Home.Handle, Ship.GetUniversePosMeters(), FVector(0.0, CircularSpeed, 0.0))))
		{
			return true;
		}

		bool bAllFinite = true;
		double MaxReturnDriftM = 0.0;
		int32 FailedLeave = 0;
		int32 FailedReturn = 0;
		for (int32 Cycle = 0; Cycle < 100; ++Cycle)
		{
			const FVector BeforePos = Ship.GetUniversePosMeters();
			Ship.ToggleManual();
			if (Ship.IsOnRails()) { ++FailedLeave; }
			const FVector ManualPos = Ship.GetUniversePosMeters();
			MaxReturnDriftM = FMath::Max(MaxReturnDriftM, (ManualPos - BeforePos).Size());
			bAllFinite = bAllFinite && !ManualPos.ContainsNaN() && !Ship.GetUniverseVelMps().ContainsNaN();
			Ship.ToggleManual();
			if (!Ship.IsOnRails()) { ++FailedReturn; }
			const FVector RailsPos = Ship.GetUniversePosMeters();
			MaxReturnDriftM = FMath::Max(MaxReturnDriftM, (RailsPos - ManualPos).Size());
			bAllFinite = bAllFinite && !RailsPos.ContainsNaN() && !Ship.GetUniverseVelMps().ContainsNaN();
		}
		TestEqual(TEXT("Every handoff leaves rails"), FailedLeave, 0);
		TestEqual(TEXT("Every handoff returns to rails"), FailedReturn, 0);
		TestTrue(TEXT("Handoff drift stays below one centimetre"), MaxReturnDriftM < 0.01 && bAllFinite);
		TestTrue(TEXT("Vessel remains on rails before rebase"), Ship.IsOnRails());

		// Perform a real UE world-origin rebase while the vessel stays in its
		// orbit; the universe state and render mapping must stay continuous.
		const int32 RebaseBefore = Origin->GetRebaseCount();
		const FVector PosBeforeRebase = Ship.GetUniversePosMeters();
		const FVector VelBeforeRebase = Ship.GetUniverseVelMps();
		const double MassBeforeRebase = Ship.GetWetMassKg();
		Origin->SetFocusActor(&Ship);
		Origin->SetFrameDragEnabled(false);
		Origin->SetRebaseEnabled(true);
		Origin->SetSurfaceClearanceM(200000.0);
		Origin->InitializeOriginAt(PosBeforeRebase + FVector(80000.0, 0.0, 0.0));
		Ship.SetActorLocation(Origin->ToWorldCm(PosBeforeRebase));
		Origin->TickAfterOrbit(0.0f);
		const int32 RebaseCountAfter = Origin->GetRebaseCount();
		const double MappingErrorAfterRebase = (Origin->ToUniverseM(Ship.GetActorLocation()) - Ship.GetUniversePosMeters()).Size();
		const FVector PosAfterRebase = Ship.GetUniversePosMeters();
		const FVector VelAfterRebase = Ship.GetUniverseVelMps();
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-D12 rebase count=%d->%d mapErr=%.4e posErr=%.3e velErr=%.3e massErr=%.3e drift=%.6f"),
			RebaseBefore, RebaseCountAfter, MappingErrorAfterRebase,
			(PosAfterRebase - PosBeforeRebase).Size(), (VelAfterRebase - VelBeforeRebase).Size(),
			FMath::Abs(Ship.GetWetMassKg() - MassBeforeRebase), MaxReturnDriftM));
		TestEqual(TEXT("Rebase increments the real origin rebase counter"), RebaseCountAfter, RebaseBefore + 1);
		TestTrue(TEXT("Actor maps to the same universe point after rebase (<2 cm)"), MappingErrorAfterRebase < 0.02);
		TestTrue(TEXT("Universe position and velocity are continuous across rebase"),
			(PosAfterRebase - PosBeforeRebase).Size() < 1.0e-6 && (VelAfterRebase - VelBeforeRebase).Size() < 1.0e-6);
		TestTrue(TEXT("Mass is continuous across rebase"), FMath::Abs(Ship.GetWetMassKg() - MassBeforeRebase) < 1.0e-6);

		// 183-day analytic coast after the rebase, driven in bounded rail slices.
		const double StartSec = Ship.GetStateUniverseTimeSec();
		const FVector StartRelPos = Ship.GetUniversePosMeters() - Home.UniPosM;
		const double CoastSec = CoastDays * 86400.0;
		Time->SetUniverseTime(StartSec + CoastSec);
		int32 TickCalls = 0;
		while (TickCalls < 200 && Ship.GetStateUniverseTimeSec() < StartSec + CoastSec - 1.0)
		{
			Ship.Tick(0.0f);
			++TickCalls;
		}
		const double FinalSec = Ship.GetStateUniverseTimeSec();
		FCosmBodyInfo HomeAtFinal;
		const bool bHomeFinal = Orbit->GetBodyInfoAtTime(Home.Handle, FinalSec, HomeAtFinal);
		const FVector FinalPos = Ship.GetUniversePosMeters();
		const FVector FinalVel = Ship.GetUniverseVelMps();
		const double RadiusAfter = bHomeFinal ? FVector::Dist(FinalPos, HomeAtFinal.UniPosM) : 0.0;
		const FVector FinalRelPos = bHomeFinal ? FinalPos - HomeAtFinal.UniPosM : FVector::ZeroVector;
		const double MappingErrorAfterCoast = (Origin->ToUniverseM(Ship.GetActorLocation()) - FinalPos).Size();
		const double MassAfter = Ship.GetWetMassKg();
		const bool bNoDamage = !Ship.bStructuralFailure && Ship.GetDamagedJointCount() == 0;
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-D12 coast reached=%.1f/%.1f s ticks=%d r=%.1f v=%.2f mapErr=%.4e phaseDelta=%.1f massErr=%.3e damage=%d"),
			FinalSec - StartSec, CoastSec, TickCalls, RadiusAfter, FinalVel.Size(),
			MappingErrorAfterCoast, (FinalRelPos - StartRelPos).Size(), FMath::Abs(MassAfter - MassBefore), bNoDamage ? 1 : 0));
		TestTrue(TEXT("183-day coast catches up to the target time"), FinalSec >= StartSec + CoastSec - 1.0);
		TestTrue(TEXT("183-day coast state stays finite"), bHomeFinal && !FinalPos.ContainsNaN() && !FinalVel.ContainsNaN());
		TestTrue(TEXT("183-day coast stays bound near the starting orbit"),
			RadiusAfter > RadiusM * 0.5 && RadiusAfter < RadiusM * 2.0
			&& FinalVel.Size() > CircularSpeed * 0.5 && FinalVel.Size() < CircularSpeed * 2.0);
		TestTrue(TEXT("183-day coast advances orbital phase"), (FinalRelPos - StartRelPos).Size() > 1000.0);
		TestTrue(TEXT("Actor mapping matches universe position after coast (<2 cm)"), MappingErrorAfterCoast < 0.02);
		TestTrue(TEXT("Mass stays continuous through the 183-day coast"), FMath::Abs(MassAfter - MassBefore) < 1.0e-6);
		TestTrue(TEXT("Coast and rebase cause no structural damage"), bNoDamage);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
