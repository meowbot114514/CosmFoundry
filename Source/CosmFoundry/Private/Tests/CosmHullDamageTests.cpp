#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmDebris.h"
#include "CosmSaveSubsystem.h"
#include "CosmVesselPartCatalog.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDamagedRestart, "CosmFoundry.Flight.DamagedRestart", GameplayFlags)
bool FCosmDamagedRestart::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("restoring impact history on a powered stack"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Home)) { return true; }
		Ship.SetBodyRelativeState(Home.Handle, FVector(0,0,Home.SurfaceRadiusM + 30000), FVector(0,0,-10));
		auto State = Ship.CaptureSystemsState();
		State.bImpactDamage = true;
		Ship.RestoreSystemsState(State);
		TestTrue(TEXT("Surviving command and bus permit restart"), Ship.CanOperateAfterDamage() && Ship.HasElectricalPower());
		Ship.SetPilotThrottle(0.35);
		return true;
	});
	Scenario->AddStep(TEXT("checking actual engine loads after a tick"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetAppliedStepLoads().ThrustN <= 0) { return false; }
		FVector Total = FVector::ZeroVector;
		for (const auto& Record : Ship.GetStepForceRecords())
		{
			if (Record.Source != CosmStructure::ECosmLoadSource::Engine) { continue; }
			TestTrue(TEXT("Engine mass belongs to one mount"), Record.MassKg > 0 && Record.MassKg < Ship.GetWetMassKg());
			Total += Record.ForceLocalN;
		}
		TestEqual(TEXT("Per-engine total"), Total.Z, Ship.GetAppliedStepLoads().ThrustN, 0.01);
		Ship.CutThrottle();
		return true;
	}, 5.0);
	Scenario->AddStep(TEXT("checking shutdown and a headless stack"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		TestEqual(TEXT("No stale thrust"), Ship.GetAppliedStepLoads().ThrustN, 0.0);
		auto* Craft = NewObject<UVesselDefinition>(&Ship);
		for (FName Id : {FName(TEXT("tank_s_short")), FName(TEXT("engine_spark"))})
		{
			Craft->Parts.AddDefaulted_GetRef().Part = CosmPartCatalog::CreatePart(Craft, Id);
		}
		Ship.ApplyCraftDefinition(Craft);
		auto State = Ship.CaptureSystemsState();
		State.bImpactDamage = true;
		Ship.RestoreSystemsState(State);
		Ship.SetPilotThrottle(1.0);
		TestFalse(TEXT("No command module"), Ship.CanOperateAfterDamage());
		TestEqual(TEXT("Cannot restart a headless stack"), Ship.GetThrottle(), 0.0);
		auto* Powered = NewObject<UVesselDefinition>(&Ship);
		Powered->Parts.AddDefaulted_GetRef().Part = CosmPartCatalog::CreatePart(Powered, TEXT("probe_octo"));
		Ship.ApplyCraftDefinition(Powered);
		State = Ship.CaptureSystemsState();
		State.bImpactDamage = true;
		State.ChargeEC = 0.0;
		Ship.RestoreSystemsState(State);
		TestFalse(TEXT("Empty battery cannot control the damaged probe"), Ship.CanOperateAfterDamage());
		State.ChargeEC = 1.0;
		Ship.RestoreSystemsState(State);
		TestTrue(TEXT("Restoring EC restores command without erasing damage"), Ship.CanOperateAfterDamage() && Ship.HasImpactDamage());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLocalFractureTest, "CosmFoundry.Flight.LocalFracture", GameplayFlags)
bool FCosmLocalFractureTest::RunTest(const FString& Parameters)
{
	// This test is about heat breaking a hull, so it turns heat damage on for its own
	// run: the default is off until the thermal model is rebuilt.
	static IConsoleVariable* HeatCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Vessel.HeatDamage"));
	static int32 PreviousHeat = 0;
	PreviousHeat = HeatCvar ? HeatCvar->GetInt() : 0;
	if (HeatCvar) { HeatCvar->Set(1, ECVF_SetByCode); }
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("starting a hot atmospheric descent with partially filled tanks"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Home)) { return true; }
		auto* Design = NewObject<UVesselDefinition>(&Ship);
		for (FName Id : {FName(TEXT("probe_octo")), FName(TEXT("tank_s_short")), FName(TEXT("parachute"))})
		{
			auto& Mount = Design->Parts.AddDefaulted_GetRef();
			Mount.Part = CosmPartCatalog::CreatePart(Design, Id);
			Mount.RelTransform = FTransform(FQuat::Identity, FVector(0, 0, 200 * Design->Parts.Num()), Mount.Part->Physics.SizeM);
		}
		Ship.ApplyCraftDefinition(Design);
		Ship.RestoreStageFuelState(0, {450.0});
		Ship.SetBodyRelativeState(Home.Handle, FVector(0, 0, Home.SurfaceRadiusM + 30000.0), FVector(0, 0, -100.0));
		auto State = Ship.CaptureSystemsState();
		State.HullTemperatureK = 1600.0;
		Ship.RestoreSystemsState(State);
		return true;
	});
	Scenario->AddStep(TEXT("checking the weakest component separates and stays off after restore"), [this](ACosmPlayerController& Controller)
	{
		const auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (!Ship.bStructuralFailure) { return false; }
		const auto* Design = Ship.GetVesselDefinition();
		TestEqual(TEXT("Only the lowest-temperature component detached"), Design->Parts.Num(), 2);
		TestFalse(TEXT("The lost parachute no longer contributes to the design"), Design->Parts.ContainsByPredicate(
			[](const FCosmVesselPartInstance& Mount) { return Mount.Part && Mount.Part->bParachute; }));
		TestTrue(TEXT("Physical debris exists"), static_cast<bool>(TActorIterator<ACosmDebris>(Controller.GetWorld())));
		TestEqual(TEXT("No stage fired"), Ship.GetCurrentStage(), 0);
		TestEqual(TEXT("Surviving tank retained the exact remaining fuel"), Ship.GetFuelKg(), 450.0, 0.001);
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		if (Design->Parts.Num() != 2) { return true; }
		const auto Before = Design->Parts[1].Links;
		const FString Slot = TEXT("qa-fracture-") + FGuid::NewGuid().ToString();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!TestTrue(TEXT("Save damaged hull"), Saves->SaveSlot(Slot, Error))
			|| !TestTrue(TEXT("Restore damaged hull"), Saves->LoadSlot(Slot, Error))) { AddError(Error); return true; }
		const auto& Restored = *CastChecked<AVessel>(Controller.GetPawn());
		TestTrue(TEXT("Persist structural damage and remaining assembly"), Restored.bStructuralFailure
			&& Restored.GetVesselDefinition()->Parts.Num() == 2 && Restored.HeatTempK > 1500.0);
		if (Restored.GetVesselDefinition()->Parts.Num() == 2)
		{
			const auto& After = Restored.GetVesselDefinition()->Parts[1].Links;
			TestTrue(TEXT("Save preserves surviving identity and mount"), Before.InstanceId.IsValid()
				&& Before.InstanceId == After.InstanceId && Before.ParentId == After.ParentId);
		}
		if (HeatCvar) { HeatCvar->Set(PreviousHeat, ECVF_SetByCode); }
		return true;
	}, 10.0);
	AddCommand(Scenario);
	// The scenario framework runs the steps after this returns, so the switch is restored
	// from the last step instead of here.
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBackgroundGroundContactRestoreTest,
	"CosmFoundry.Baseline.BackgroundGroundContactRestore", GameplayFlags)
bool FCosmBackgroundGroundContactRestoreTest::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	const auto ShipId = MakeShared<FGuid>();
	Scenario->AddStep(TEXT("saving and restoring a contacted background vessel"), [this, ShipId](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		auto* Ship = World.SpawnActor<AVessel>();
		if (!TestNotNull(TEXT("Background vessel"), Ship)) { return true; }
		*ShipId = Ship->GetPersistentId();
		const double GroundRadiusM = Home.SurfaceRadiusM + 2000.0;
		const double ClearanceM = Ship->GetGroundContactClearanceM();
		Ship->SetBodyRelativeState(Home.Handle, FVector(0.0, 0.0, GroundRadiusM + ClearanceM - 0.2), FVector::ZeroVector);
		Ship->SetGroundContact(Home.Handle, GroundRadiusM, ClearanceM);
		auto State = Ship->CaptureSystemsState();
		State.TerrainContactMps = FVector(0.0, 0.0, -1.0);
		Ship->RestoreSystemsState(State);

		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const FString Slot = TEXT("qa-contact-") + FGuid::NewGuid().ToString();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!Saves->SaveSlot(Slot, Error) || !Saves->LoadSlot(Slot, Error)) { AddError(Error); }
		return true;
	});
	Scenario->AddStep(TEXT("checking contact on a later tick without a pilot"), [this, ShipId](ACosmPlayerController& Controller)
	{
		for (TActorIterator<AVessel> It(Controller.GetWorld()); It; ++It)
		{
			if (It->GetPersistentId() != *ShipId) { continue; }
			const auto State = It->CaptureSystemsState();
			TestTrue(TEXT("The unpossessed vessel still uses the saved contact plane"),
				Controller.GetPawn() != *It && !It->IsLandedSleeping() && State.GroundContactRadiusM.IsSet());
			TestTrue(TEXT("First contact survives a manual tick"), State.TerrainContactMps.IsSet()
				&& State.TerrainContactMps.GetValue().Equals(FVector(0.0, 0.0, -1.0)));
			return true;
		}
		AddError(TEXT("Background vessel missing after load"));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
