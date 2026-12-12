#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmCareerSubsystem.h"
#include "CosmColonySubsystem.h"
#include "CosmCommandAuthority.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmVabSubsystem.h"
#include "InputKeyEventArgs.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCareerRolloutTest,
	"CosmFoundry.Baseline.CareerFirstFlight", CosmGameplayTest::GameplayFlags)

bool FCosmCareerRolloutTest::RunTest(const FString& Parameters)
{
	using namespace CosmGameplayTest;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("opening the same career map as the title screen"), [](ACosmPlayerController& Controller)
	{
		UGameplayStatics::OpenLevel(&Controller, TEXT("/Engine/Maps/Entry"), true, TEXT("CosmCareer"));
		return true;
	});
	Scenario->AddStep(TEXT("initializing a staffed equatorial base"), [this](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		auto* Program = Controller.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
		if (!World->URL.HasOption(TEXT("CosmCareer")) || !Program->IsEnabled()) { return false; }
		auto* Vab = World->GetSubsystem<UCosmVabSubsystem>();
		auto* Colony = World->GetSubsystem<UCosmColonySubsystem>();
		const auto& State = Program->GetState();
		const auto* Planet = Colony->FindPlanetByName(HomeBodyName);
		const double WaterBefore = Colony->GetTileAvailableStock(HomeBodyName, State.Home, TEXT("Water"));
		if (!TestNotNull(TEXT("Foundry-1"), Planet)
			|| !TestTrue(TEXT("Stock mission enters VAB"), Vab->EnterVab(&Controller))
			|| !TestFalse(TEXT("Survey stack passes launch validation"), Vab->HasErrors()))
		{
			return true;
		}
		Vab->StartLaunch();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Rollout possesses the new stack"), Ship)) { return true; }
		TestEqual(TEXT("Program follows the actual rollout"), State.FlightId, Ship->GetPersistentId());
		TestEqual(TEXT("Hardware kit settled once"), State.Kits, 3);
		TestEqual(TEXT("Water is charged by tank capacity"),
			WaterBefore - Colony->GetTileAvailableStock(HomeBodyName, State.Home, TEXT("Water")), 47.0, 0.01);
		TestTrue(TEXT("One pilot boarded"), Program->HasCrew(*Ship) && State.FlightCrew.FindRef(State.FlightId) == 1);
		const auto* Base = Colony->FindColony(Planet, State.HomeColony);
		TestTrue(TEXT("Base debited one resident"), Base && Base->Population.ResidentPop == 15);
		TestTrue(TEXT("Player can fly even before route refresh"), CosmCommandAuthority::CanCommand(*Ship));
		FString Error;
		if (!World->GetSubsystem<UCosmFlightControlSubsystem>()->StartAscent(*Ship, Error)) { AddError(Error); }
		return true;
	});
	Scenario->AddStep(TEXT("handing the view back to base during powered ascent"), [this](ACosmPlayerController& Controller)
	{
		const auto& State = Controller.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->GetState();
		if (!State.bLiftedOff) { return false; }
		auto* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Active ship"), Ship)) { return true; }
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Y, IE_Pressed, 1.0f));
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Y, IE_Released, 0.0f));
		const auto* Base = Cast<AVessel>(Controller.GetPawn());
		TestTrue(TEXT("View returned to the parked vessel"), Base && Base->GetPersistentId() == State.BaseShip);
		TestTrue(TEXT("Flight still under power"), !Ship->IsOnRails() && Ship->GetThrottle() > 0.0
			&& Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Ship).HasGuidanceTask());
		return true;
	});
	Scenario->AddStep(TEXT("climbing through the sounding band and receiving telemetry"), [this](ACosmPlayerController& Controller)
	{
		auto* Program = Controller.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
		const auto& State = Program->GetState();
		if (State.Stage != ECosmCareerStage::OrbitalResearch) { return false; }
		TestTrue(TEXT("Actual flight produced and sent the sample"), State.bLiftedOff
			&& State.Atmosphere.AltitudeM >= 10000.0 && State.Atmosphere.Transfer.IsDelivered());
		auto* Colony = Controller.GetWorld()->GetSubsystem<UCosmColonySubsystem>();
		const double Before = Colony->GetTileAvailableStock(HomeBodyName, State.Home, TEXT("Research"));
		if (Before < 20.0) { return false; }
		Program->TakeAction();
		TestTrue(TEXT("Receipt unlocks orbital survey"), State.Stage == ECosmCareerStage::Survey);
		TestEqual(TEXT("Exactly one research cost"),
			Before - Colony->GetTileAvailableStock(HomeBodyName, State.Home, TEXT("Research")), 20.0, 0.0001);
		Program->Restore({});
		return true;
	}, 120.0);
	AddCommand(Scenario);
	return true;
}

#endif
