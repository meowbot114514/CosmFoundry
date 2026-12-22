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
	const auto AscentShip = MakeShared<TWeakObjectPtr<AVessel>>();
	Scenario->SetCleanup([]()
	{
		UWorld* World = FindGameWorld();
		if (auto* Game = World ? World->GetGameInstance() : nullptr)
		{
			Game->GetSubsystem<UCosmCareerSubsystem>()->Restore({});
		}
	});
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
		// 2026-12-23: real-scale tanks carry 124,034 kg on the stock three-stage
		// rocket; at 1 Water per 2 t of propellant the rollout charges 62.017
		// (was 47.0 with the old 47 t propellant load).
		TestEqual(TEXT("Water is charged by tank capacity"),
			WaterBefore - Colony->GetTileAvailableStock(HomeBodyName, State.Home, TEXT("Water")), 62.017, 0.01);
		TestTrue(TEXT("One pilot boarded"), Program->HasCrew(*Ship) && State.FlightCrew.FindRef(State.FlightId) == 1);
		const auto* Base = Colony->FindColony(Planet, State.HomeColony);
		TestTrue(TEXT("Base debited one resident"), Base && Base->Population.ResidentPop == 15);
		TestTrue(TEXT("Player can fly even before route refresh"), CosmCommandAuthority::CanCommand(*Ship));
		FString Error;
		if (!World->GetSubsystem<UCosmFlightControlSubsystem>()->StartAscent(*Ship, Error)) { AddError(Error); }
		return true;
	});
	Scenario->AddStep(TEXT("requesting the base view during powered ascent"), [this, AscentShip](ACosmPlayerController& Controller)
	{
		const auto& State = Controller.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->GetState();
		if (!State.bLiftedOff) { return false; }
		auto* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Active ship"), Ship)) { return true; }
		*AscentShip = Ship;
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Y, IE_Pressed, 1.0f));
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Y, IE_Released, 0.0f));
		return true;
	});
	Scenario->AddStep(TEXT("waiting for the base view while the launched ship flies"), [this, AscentShip](ACosmPlayerController& Controller)
	{
		const auto& State = Controller.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->GetState();
		const auto* Base = Cast<AVessel>(Controller.GetPawn());
		if (!Base || Base->GetPersistentId() != State.BaseShip) { return false; }
		AVessel* Ship = AscentShip->Get();
		if (!TestNotNull(TEXT("Launched ship remains in the world"), Ship)) { return true; }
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
		return true;
	}, 120.0);
	AddCommand(Scenario);
	return true;
}

#endif
