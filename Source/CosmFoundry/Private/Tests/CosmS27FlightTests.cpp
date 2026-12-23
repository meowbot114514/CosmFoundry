// S27 gameplay regressions: optional joint damage persistence across save/load
// and a century of manual<->rails handoffs plus a 183-day analytic coast.
#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmSaveSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselPartCatalog.h"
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

#endif // WITH_DEV_AUTOMATION_TESTS
