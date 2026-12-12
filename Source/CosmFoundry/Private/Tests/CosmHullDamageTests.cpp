#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmDebris.h"
#include "CosmSaveSubsystem.h"
#include "CosmVesselPartCatalog.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLocalFractureTest, "CosmFoundry.Flight.LocalFracture", GameplayFlags)
bool FCosmLocalFractureTest::RunTest(const FString& Parameters)
{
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
			Mount.RelTransform = FTransform(FQuat::Identity, FVector(0, 0, 200 * Design->Parts.Num()), Mount.Part->MeshScaleM);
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
		const FString Slot = TEXT("qa-fracture-") + FGuid::NewGuid().ToString();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!TestTrue(TEXT("Save damaged hull"), Saves->SaveSlot(Slot, Error))
			|| !TestTrue(TEXT("Restore damaged hull"), Saves->LoadSlot(Slot, Error))) { AddError(Error); return true; }
		const auto& Restored = *CastChecked<AVessel>(Controller.GetPawn());
		TestTrue(TEXT("Persist structural damage and remaining assembly"), Restored.bStructuralFailure
			&& Restored.GetVesselDefinition()->Parts.Num() == 2 && Restored.HeatTempK > 1500.0);
		return true;
	}, 10.0);
	AddCommand(Scenario);
	return true;
}

#endif
