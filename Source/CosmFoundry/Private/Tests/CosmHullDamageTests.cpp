#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmDamage.h"
#include "CosmDebris.h"
#include "CosmFlightSurface.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmSaveSubsystem.h"
#include "CosmStructure.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselPartCatalog.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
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
	// Exercise heat damage independently of the current gameplay switch.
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
		State.ThermalParts.Reset(); // Legacy hull-only temperature must seed all active mounts.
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
		const auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		FCosmSurfaceSample Surface;
		if (!TestTrue(TEXT("Sample open terrain under the background vessel"), Planet
			&& CosmFlightSurface::SampleContact(*Planet, Home.Handle, Ship->GetStateUniverseTimeSec(),
				FVector(0.0, 0.0, Home.SurfaceRadiusM), Surface))) { return true; }
		const double GroundRadiusM = Surface.DatumRadiusM + Surface.GetSurfaceHeightM();
		const double ClearanceM = Ship->GetGroundContactReachM();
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmStructuralLoadsTest, "CosmFoundry.Flight.StructuralLoads", GameplayFlags)
bool FCosmStructuralLoadsTest::RunTest(const FString& Parameters)
{
	const auto StartedSec = MakeShared<double>(-1.0);
	const auto FreeFallMaxN = MakeShared<double>(0.0);
	const auto PoweredMaxUtil = MakeShared<double>(0.0);
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("placing the hull in vacuum free fall"), [this, StartedSec](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Home)) { return true; }
		Ship.SetSasMode(int32(ECosmVesselSasMode::Off));
		Ship.CutThrottle();
		Ship.SetBodyRelativeState(Home.Handle, FVector(0.0, 0.0, Home.SurfaceRadiusM + 60000.0),
			FVector::ZeroVector);
		*StartedSec = Ship.GetStateUniverseTimeSec();
		return true;
	});
	Scenario->AddStep(TEXT("checking that free fall carries no internal load"), [this, StartedSec, FreeFallMaxN](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetStateUniverseTimeSec() - *StartedSec < 0.25) { return false; }
		TestFalse(TEXT("No fracture before any overload"), Ship.bStructuralFailure);
		TArray<CosmStructure::FCosmSectionLoad> Loads;
		if (!TestTrue(TEXT("Ledger section loads available"), Ship.ComputeLedgerSectionLoads(Loads))) { return true; }
		TestEqual(TEXT("One section load per primary joint"), Loads.Num(), Ship.GetStructureGraph().Joints.Num());
		const double WeightN = Ship.GetWetMassKg() * 9.0;
		double MaxForceN = 0.0, MaxMomentNm = 0.0;
		for (const CosmStructure::FCosmSectionLoad& Load : Loads)
		{
			MaxForceN = FMath::Max(MaxForceN, Load.ForceMagnitudeN);
			MaxMomentNm = FMath::Max(MaxMomentNm, Load.MomentMagnitudeNm);
		}
		*FreeFallMaxN = MaxForceN;
		AddInfo(FString::Printf(TEXT("Free-fall section loads: max force %.2f N, max moment %.2f N*m, weight %.0f N"),
			MaxForceN, MaxMomentNm, WeightN));
		TestTrue(TEXT("Free fall leaves no internal force"), MaxForceN < 0.005 * WeightN);
		TestTrue(TEXT("Free fall leaves no internal moment"), MaxMomentNm < 0.01 * WeightN * 10.0);
		TArray<CosmStructure::FCosmEdgeLoad> EdgeLoads;
		TArray<int32> Failed;
		double MaxUtil = 0.0;
		Ship.FindOverloadedJoints(false, FVector::ZeroVector, 1.0, Loads, EdgeLoads, Failed, MaxUtil);
		TestTrue(TEXT("Free-fall joints stay far below their ratings"), Failed.IsEmpty() && MaxUtil < 0.01);

		// Now light the current stage: the same ledger must report large joint loads.
		Ship.SetPilotThrottle(0.5);
		return true;
	});
	Scenario->AddStep(TEXT("checking that thrust loads the ledger-backed joints"), [this, PoweredMaxUtil](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetAppliedStepLoads().ThrustN <= 0.0) { return false; }
		TArray<CosmStructure::FCosmSectionLoad> Loads;
		TArray<CosmStructure::FCosmEdgeLoad> EdgeLoads;
		TArray<int32> Failed;
		double MaxUtil = 0.0;
		if (!TestTrue(TEXT("Powered section loads available"),
			Ship.FindOverloadedJoints(false, FVector::ZeroVector, 1.0, Loads, EdgeLoads, Failed, MaxUtil))) { return true; }
		int32 GravityRows = 0, EngineRows = 0;
		for (const CosmStructure::FCosmPartForceRecord& Row : Ship.GetStepForceRecords())
		{
			if (Row.Source == CosmStructure::ECosmLoadSource::Gravity) { ++GravityRows; }
			if (Row.Source == CosmStructure::ECosmLoadSource::Engine) { ++EngineRows; }
		}
		TestTrue(TEXT("Ledger contains gravity and per-engine rows"), GravityRows == 1 && EngineRows >= 1);
		double MaxForceN = 0.0, MaxBendingNm = 0.0;
		for (const CosmStructure::FCosmSectionLoad& Load : Loads)
		{
			MaxForceN = FMath::Max(MaxForceN, Load.ForceMagnitudeN);
			MaxBendingNm = FMath::Max(MaxBendingNm, Load.BendingNm);
		}
		*PoweredMaxUtil = MaxUtil;
		AddInfo(FString::Printf(TEXT("Powered section loads: thrust %.0f N, max force %.0f N, max bending %.0f N*m, max util %.3f"),
			Ship.GetAppliedStepLoads().ThrustN, MaxForceN, MaxBendingNm, MaxUtil));
		TestTrue(TEXT("Thrust produces an internal load"), MaxForceN > 0.05 * Ship.GetAppliedStepLoads().ThrustN);
		TestTrue(TEXT("Normal powered flight stays inside the ratings"), Failed.IsEmpty() && MaxUtil > 0.0001 && MaxUtil < 1.0);
		TestFalse(TEXT("Normal powered flight does not fracture the hull"), Ship.bStructuralFailure);
		Ship.CutThrottle();
		return true;
	}, 5.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCommandOverheatTest, "CosmFoundry.Flight.CommandOverheat", GameplayFlags)
bool FCosmCommandOverheatTest::RunTest(const FString& Parameters)
{
	// A command module that is the hottest-limited component can be lost; the
	// remaining hull keeps flying (or becomes uncontrollable) without it.
	static IConsoleVariable* HeatCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Vessel.HeatDamage"));
	const int32 PreviousHeat = HeatCvar ? HeatCvar->GetInt() : 0;
	if (HeatCvar) { HeatCvar->Set(1, ECVF_SetByCode); }
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("starting a hot stack whose command module has the weakest limit"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Home)) { return true; }
		auto* Design = NewObject<UVesselDefinition>(&Ship);
		for (FName Id : {FName(TEXT("probe_octo")), FName(TEXT("tank_s_short"))})
		{
			auto& Mount = Design->Parts.AddDefaulted_GetRef();
			Mount.Part = CosmPartCatalog::CreatePart(Design, Id);
			Mount.RelTransform = FTransform(FQuat::Identity, FVector(0, 0, 200 * Design->Parts.Num()), Mount.Part->Physics.SizeM);
		}
		Ship.ApplyCraftDefinition(Design);
		Ship.SetBodyRelativeState(Home.Handle, FVector(0.0, 0.0, Home.SurfaceRadiusM + 30000.0), FVector(0.0, 0.0, -100.0));
		auto State = Ship.CaptureSystemsState();
		// Probe and tank have equal catalogue limits. Only the probe receives the local pulse.
		if (!TestEqual(TEXT("Two thermal nodes"), State.ThermalParts.Num(), 2)) { return true; }
		State.ThermalParts[0].TemperatureK = 1600.0;
		Ship.RestoreSystemsState(State);
		return true;
	});
	Scenario->AddStep(TEXT("checking that the command module itself is destroyed"), [this, PreviousHeat](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (!Ship.bStructuralFailure) { return false; }
		if (HeatCvar) { HeatCvar->Set(PreviousHeat, ECVF_SetByCode); }
		const UVesselDefinition* Design = Ship.GetVesselDefinition();
		if (!TestNotNull(TEXT("Design survives"), Design)) { return true; }
		TestEqual(TEXT("Only the tank remains after the command module is destroyed"), Design->Parts.Num(), 1);
		if (Design->Parts.Num() == 1)
		{
			TestTrue(TEXT("The remaining part is the tank"),
				Design->Parts[0].Part && Design->Parts[0].Part->PartId == FName(TEXT("tank_s_short")));
		}
		TestFalse(TEXT("A hull without a command module cannot operate"), Ship.CanOperateAfterDamage());
		TestTrue(TEXT("The destroyed command module left physical debris"),
			static_cast<bool>(TActorIterator<ACosmDebris>(Controller.GetWorld())));
		TestTrue(TEXT("Command-module loss conserves mass and momentum"),
			Ship.GetLastSplitError().IsSet() && Ship.GetLastSplitError().GetValue() <= 1.e-8);
		return true;
	}, 10.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmBraceRetainsTest, "CosmFoundry.Flight.BraceRetainsBranch", GameplayFlags)
bool FCosmBraceRetainsTest::RunTest(const FString& Parameters)
{
	// A brace across a failed primary mount keeps the branch attached and is
	// promoted to the new primary link instead of spawning debris.
	static IConsoleVariable* HeatCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Vessel.HeatDamage"));
	const int32 PreviousHeat = HeatCvar ? HeatCvar->GetInt() : 0;
	if (HeatCvar) { HeatCvar->Set(1, ECVF_SetByCode); }
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("starting a hot braced stack"), [this](ACosmPlayerController& Controller)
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
		for (FCosmVesselPartInstance& Mount : Design->Parts)
		{
			Mount.Links.InstanceId = FGuid::NewGuid();
		}
		Design->Parts[1].Links.ParentId = Design->Parts[0].Links.InstanceId;
		Design->Parts[2].Links.ParentId = Design->Parts[1].Links.InstanceId;
		Design->Parts[2].Links.Braces.Add(Design->Parts[0].Links.InstanceId);
		Ship.ApplyCraftDefinition(Design);
		Ship.SetBodyRelativeState(Home.Handle, FVector(0.0, 0.0, Home.SurfaceRadiusM + 30000.0), FVector(0.0, 0.0, -100.0));
		auto State = Ship.CaptureSystemsState();
		State.ThermalParts.Reset(); // Legacy hull-only temperature must seed all active mounts.
		State.HullTemperatureK = 1600.0;
		Ship.RestoreSystemsState(State);
		return true;
	});
	Scenario->AddStep(TEXT("checking that the brace takes over the failed mount"), [this, PreviousHeat](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (!Ship.bStructuralFailure) { return false; }
		if (HeatCvar) { HeatCvar->Set(PreviousHeat, ECVF_SetByCode); }
		const UVesselDefinition* Design = Ship.GetVesselDefinition();
		if (!TestNotNull(TEXT("Design survives"), Design)) { return true; }
		TestEqual(TEXT("The braced branch stays with the vessel"), Design->Parts.Num(), 3);
		int32 DebrisCount = 0;
		for (TActorIterator<ACosmDebris> It(Controller.GetWorld()); It; ++It) { ++DebrisCount; }
		TestEqual(TEXT("No debris is spawned when the brace holds"), DebrisCount, 0);
		TestTrue(TEXT("Promoted brace becomes the primary link"),
			Ship.GetStructureGraph().ParentOf.IsValidIndex(2) && Ship.GetStructureGraph().ParentOf[2] == 0);
		TestTrue(TEXT("Promoted brace is no longer a redundant edge"),
			Design->Parts[0].Links.Braces.IsEmpty() && Design->Parts[2].Links.Braces.IsEmpty());
		return true;
	}, 10.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDamageSustainedWindowTest, "CosmFoundry.Flight.DamageSustainedWindow", GameplayFlags)
bool FCosmDamageSustainedWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("comparing short overload pulse, sustained overload and DamageWindow rollback"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!TestNotNull(TEXT("Time subsystem"), Time)) { return true; }
		IConsoleVariable* DamageWindowCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.RigidBody.DamageWindow"));
		const int32 PreviousDamageWindow = DamageWindowCvar ? DamageWindowCvar->GetInt() : 1;
		ON_SCOPE_EXIT
		{
			if (DamageWindowCvar) { DamageWindowCvar->Set(PreviousDamageWindow, ECVF_SetByCode); }
		};

		const double StartSec = 2000.0;
		const double FixedDt = 1.0 / 120.0;
		const double RadiusM = Home.SurfaceRadiusM + FMath::Max(300000.0, Home.AtmosphereTopM + 100000.0);
		double TargetThrustN = 0.0;
		double MinJointStrengthN = 0.0;
		auto MakeHullDesign = [&]() -> UVesselDefinition*
		{
			auto* Design = NewObject<UVesselDefinition>(&Ship);
			for (const FName Id : { FName(TEXT("probe_octo")), FName(TEXT("tank_s_short")), FName(TEXT("engine_spark")) })
			{
				auto& Mount = Design->Parts.AddDefaulted_GetRef();
				Mount.Part = CosmPartCatalog::CreatePart(Design, Id);
				Mount.RelTransform = FTransform(FQuat::Identity,
					FVector(0.0, 0.0, 200.0 * Design->Parts.Num()), Mount.Part->Physics.SizeM);
			}
			MinJointStrengthN = TNumericLimits<double>::Max();
			for (const FCosmVesselPartInstance& Mount : Design->Parts)
			{
				MinJointStrengthN = FMath::Min(MinJointStrengthN, CosmStructure::PartJointStrengthN(Mount));
			}
			TargetThrustN = MinJointStrengthN * 1.30;
			for (FCosmVesselPartInstance& Mount : Design->Parts)
			{
				if (Mount.Part && Mount.Part->Engine.MaxThrustN > 0.0)
				{
					Mount.Part->Engine.MaxThrustN = TargetThrustN;
					Mount.Part->Engine.IspSec = 1.0e7;
				}
			}
			return Design;
		};
		auto ResetPhase = [&]()
		{
			Time->SetUniverseTime(StartSec);
			Ship.ApplyCraftDefinition(MakeHullDesign());
			Ship.SetActorRotation(FQuat::Identity);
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
			Ship.RestoreSteeringState(Steering);
			Ship.SetBodyRelativeState(Home.Handle, FVector(0.0, 0.0, RadiusM), FVector::ZeroVector);
		};
		auto AdvanceOneStep = [&]()
		{
			Time->SetUniverseTime(Time->GetUniverseTime() + FixedDt);
			Ship.Tick(static_cast<float>(FixedDt));
		};
		auto DamageArraysFinite = [&]()
		{
			const TArray<double> Damage = Ship.CaptureJointDamageArray();
			const TArray<double> Envelope = Ship.CaptureJointDamageEnvelopeArray();
			bool bFinite = Damage.Num() == Envelope.Num();
			for (const double Value : Damage)
			{
				bFinite = bFinite && FMath::IsFinite(Value) && Value >= 0.0 && Value <= 1.0;
			}
			for (const double Value : Envelope)
			{
				bFinite = bFinite && FMath::IsFinite(Value) && Value >= 0.0;
			}
			return bFinite;
		};

		// 1) One-step high-load pulse below InstantBreak: damage accrues but no fracture.
		ResetPhase();
		const int32 JointCount = Ship.GetStructureGraph().Joints.Num();
		if (!TestEqual(TEXT("Three-part stack has two structural joints"), JointCount, 2)) { return true; }
		Ship.SetPilotThrottle(1.0);
		AdvanceOneStep();
		Ship.CutThrottle();
		const CosmDamage::FCosmDamageStepResult PulseStep = Ship.GetLastJointDamageStep();
		const double PulseMaxDamage = PulseStep.MaxDamage;
		const double PulseMaxUtil = PulseStep.MaxUtilization;
		const double PulseThrust = Ship.GetLastAppliedThrustN();
		bool bPulseDamageFinite = DamageArraysFinite();
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-D09 pulse thrust=%.0f N util=%.4f maxDamage=%.5f envMax=%.4f damaged=%d failed=%d struct=%d finite=%d"),
			PulseThrust, PulseMaxUtil, PulseMaxDamage, PulseStep.MaxEnvelope, Ship.GetDamagedJointCount(),
			PulseStep.FailedJointCount, Ship.bStructuralFailure ? 1 : 0, bPulseDamageFinite ? 1 : 0));
		TestTrue(TEXT("Engine produces the target overload thrust"), PulseThrust > MinJointStrengthN);
		TestTrue(TEXT("Single-step pulse stays below InstantBreak utilization"), PulseMaxUtil > 1.0 && PulseMaxUtil < 2.0);
		TestTrue(TEXT("Single-step pulse raises damage without failing the joint"),
			PulseMaxDamage > 0.0 && PulseMaxDamage < 0.25 && Ship.GetDamagedJointCount() >= 1);
		TestTrue(TEXT("Single-step pulse does not fracture the hull"),
			!Ship.bStructuralFailure && PulseStep.NewlyFailedJoints.IsEmpty() && PulseStep.FailedJointCount == 0);
		TestTrue(TEXT("Pulse damage values stay finite and non-negative"), bPulseDamageFinite);
		const TArray<double> DamageAfterPulse = Ship.CaptureJointDamageArray();
		for (int32 CoastStep = 0; CoastStep < 60; ++CoastStep)
		{
			AdvanceOneStep();
		}
		const TArray<double> DamageAfterCoast = Ship.CaptureJointDamageArray();
		bool bDamageMonotonic = DamageAfterCoast.Num() == DamageAfterPulse.Num();
		double MaxDamageAfterCoast = 0.0;
		for (int32 Index = 0; Index < DamageAfterPulse.Num() && Index < DamageAfterCoast.Num(); ++Index)
		{
			bDamageMonotonic = bDamageMonotonic && DamageAfterCoast[Index] + 1.0e-12 >= DamageAfterPulse[Index];
			MaxDamageAfterCoast = FMath::Max(MaxDamageAfterCoast, DamageAfterCoast[Index]);
		}
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-D09 coast struct=%d maxDamage=%.5f monotonic=%d damaged=%d"),
			Ship.bStructuralFailure ? 1 : 0, MaxDamageAfterCoast, bDamageMonotonic ? 1 : 0, Ship.GetDamagedJointCount()));
		TestTrue(TEXT("Unloaded pulse damage does not heal or fracture"),
			!Ship.bStructuralFailure && bDamageMonotonic && MaxDamageAfterCoast < 1.0);

		// 2) Sustained overload crosses the time window and fractures the hull.
		ResetPhase();
		Ship.SetPilotThrottle(1.0);
		int32 FailureStep = -1;
		for (int32 StepIndex = 1; StepIndex <= 240; ++StepIndex)
		{
			AdvanceOneStep();
			if (Ship.bStructuralFailure)
			{
				FailureStep = StepIndex;
				break;
			}
		}
		Ship.CutThrottle();
		const CosmDamage::FCosmDamageStepResult SustainedStep = Ship.GetLastJointDamageStep();
		const bool bSplitErrorOk = Ship.GetLastSplitError().IsSet() && Ship.GetLastSplitError().GetValue() <= 1.0e-8;
		const bool bSustainedDamageFinite = DamageArraysFinite();
		const FVector SustainedPos = Ship.GetUniversePosMeters();
		const FVector SustainedVel = Ship.GetUniverseVelMps();
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-D09 sustained failStep=%d util=%.4f maxDamage=%.4f failedJoints=%d detached=%d splitErr=%d damageFinite=%d finite=%d"),
			FailureStep, SustainedStep.MaxUtilization, SustainedStep.MaxDamage, SustainedStep.FailedJointCount,
			Ship.GetLastDetachedVesselCount(), bSplitErrorOk ? 1 : 0, bSustainedDamageFinite ? 1 : 0,
			(!SustainedPos.ContainsNaN() && !SustainedVel.ContainsNaN()) ? 1 : 0));
		TestTrue(TEXT("Sustained overload fractures the hull after more than one step"),
			FailureStep > 1 && FailureStep <= 240);
		TestTrue(TEXT("Sustained fracture conserves mass/momentum (<=1e-8)"), bSplitErrorOk);
		TestTrue(TEXT("Sustained fracture reports failed joints"),
			SustainedStep.FailedJointCount > 0 || Ship.GetLastFractureJointCount() > 0 || Ship.GetLastDetachedVesselCount() > 0);
		TestTrue(TEXT("Sustained fracture state stays finite and damage valid"),
			bSustainedDamageFinite && !SustainedPos.ContainsNaN() && !SustainedVel.ContainsNaN());

		// 3) DamageWindow=0 rollback: the same first overloaded step fractures immediately.
		if (DamageWindowCvar) { DamageWindowCvar->Set(0, ECVF_SetByCode); }
		ResetPhase();
		Ship.SetPilotThrottle(1.0);
		AdvanceOneStep();
		Ship.CutThrottle();
		const bool bLegacySplitOk = Ship.GetLastSplitError().IsSet() && Ship.GetLastSplitError().GetValue() <= 1.0e-8;
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-D09 rollback fail=%d splitErr=%d finite=%d"),
			Ship.bStructuralFailure ? 1 : 0, bLegacySplitOk ? 1 : 0, DamageArraysFinite() ? 1 : 0));
		TestTrue(TEXT("DamageWindow=0 fractures immediately on the first overloaded step"), Ship.bStructuralFailure);
		TestTrue(TEXT("DamageWindow=0 fracture conserves mass/momentum (<=1e-8)"), bLegacySplitOk);
		TestTrue(TEXT("DamageWindow=0 fracture leaves finite non-negative damage"), DamageArraysFinite());
		if (DamageWindowCvar) { DamageWindowCvar->Set(PreviousDamageWindow, ECVF_SetByCode); }
		return true;
	}, 30.0);
	AddCommand(Scenario);
	return true;
}

#endif
