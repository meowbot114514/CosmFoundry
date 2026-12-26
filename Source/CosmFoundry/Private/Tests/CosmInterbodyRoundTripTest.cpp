#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmCareerSubsystem.h"
#include "CosmColonySubsystem.h"
#include "CosmHexGrid.h"
#include "CosmInterbodyFlight.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"

namespace CosmInterbodyScenario
{
	// Control only the kinematic state. Tile resolution, touchdown admission,
	// deployment, production, reloading and unloading use the player paths.
	bool Park(AVessel& Ship, FName Name, int32 Cell)
	{
		auto* World = Ship.GetWorld();
		auto* Colony = World->GetSubsystem<UCosmColonySubsystem>();
		const auto* Planet = Colony->FindPlanetByName(Name);
		const auto* Grid = Planet ? Colony->GetGrid(Planet) : nullptr;
		if (!Grid || !Planet->GetPlanetDefinition()) { return false; }
		TArray<FCosmBodyInfo> Bodies;
		World->GetSubsystem<UCosmOrbitSubsystem>()->GetAllBodies(Bodies);
		const auto* Body = Bodies.FindByPredicate([Name](const auto& B) { return B.Name == Name; });
		if (!Body) { return false; }
		const double Epoch = World->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		const auto Fixed = Grid->GetCenterDir(Cell);
		const auto Up = ACosmPlanetActor::RotationAt(*Planet->GetPlanetDefinition(), Epoch).RotateVector(Fixed);
		const double Radius = Planet->GetRadiusMeters() + Planet->GetHeightAtDirMeters(Fixed) + Ship.GetGroundContactClearanceM();
		Ship.CutThrottle();
		Ship.SetBodyAngularVelocityRadPerSec(FVector::ZeroVector);
		Ship.SetBodyRelativeState(Body->Handle, Up * Radius, FVector::ZeroVector);
		Ship.SetLaunchPadContact(Body->Handle, Radius);
		Ship.SetLandedSleep(true);
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmInterbodyRoundTripTest,
	"CosmFoundry.Baseline.InterbodyRoundTrip", CosmGameplayTest::GameplayFlags)

bool FCosmInterbodyRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace CosmGameplayTest;
	auto* Scenario = new FGameplayScenario(*this);
	const FName Moon(TEXT("Dustmoon")), Ore(TEXT("RareMinerals"));
	Scenario->SetCleanup([]()
	{
		UWorld* World = FindGameWorld();
		if (auto* Game = World ? World->GetGameInstance() : nullptr)
		{
			Game->GetSubsystem<UCosmCareerSubsystem>()->Restore({});
		}
	});
	Scenario->AddStep(TEXT("opening career"), [](ACosmPlayerController& PC)
	{
		UGameplayStatics::OpenLevel(&PC, TEXT("/Engine/Maps/Entry"), true, TEXT("CosmCareer"));
		return true;
	});
	Scenario->AddStep(TEXT("launching a manifested, crewed VAB design"), [this, Moon](ACosmPlayerController& PC)
	{
		auto* World = PC.GetWorld();
		auto* Program = PC.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
		if (!World->URL.HasOption(TEXT("CosmCareer")) || !Program->IsEnabled()) { return false; }
		// Seed only the completed prerequisite stage and pad inventory. No route,
		// settlement, flight, lunar mineral stock or receipt is fabricated.
		auto Stage = Program->GetState();
		Stage.Stage = ECosmCareerStage::Complete;
		Program->Restore(Stage);
		Program->CycleDestination();
		if (!TestEqual(TEXT("First transport destination"), Program->GetState().Destination, Moon)) { return true; }
		auto* Colony = World->GetSubsystem<UCosmColonySubsystem>();
		auto& Pad = Colony->FindBodyState(HomeBodyName)->Tiles.FindChecked(Stage.Home);
		for (FName Id : { FName(TEXT("Parts")), FName(TEXT("PrecisionParts")), FName(TEXT("Propellant")) })
		{
			Pad.Inventory.Add(Id, 800.);
		}
		auto* Vab = World->GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("Enter career VAB"), Vab->EnterVab(&PC))) { return true; }
		const double StartFood = Pad.Inventory.FindRef(TEXT("Food"));
		Vab->StartLaunch();
		auto* Ship = Cast<AVessel>(PC.GetPawn());
		if (!TestTrue(TEXT("Normal launch attaches a physical manifest"), Ship && CosmInterbodyFlight::HasLoad(*Ship)))
		{
			AddError(Program->GetStatus());
			return true;
		}
		const int32 Crew = Program->GetState().FlightCrew.FindRef(Ship->GetPersistentId());
		TestEqual(TEXT("Starter stores and voyage kit have mass"), Ship->GetPayloadMassKg(), 1320. + Crew * 95.5, 1.e-6);
		TestEqual(TEXT("Launch paid for supplies once"), StartFood - Pad.Inventory.FindRef(TEXT("Food")), 6. + Crew * 0.03, 1.e-6);
		FString Error;
		TestFalse(TEXT("Cannot unload before arrival"), CosmInterbodyFlight::Deliver(*Ship, false, Error));
		TestTrue(TEXT("Failed handoff keeps the manifest"), CosmInterbodyFlight::HasLoad(*Ship));
		return true;
	});
	Scenario->AddStep(TEXT("landing at a surveyed rare deposit, deploying and loading the same ship"),
		[this, Moon, Ore](ACosmPlayerController& PC)
	{
		auto* World = PC.GetWorld();
		auto* Program = PC.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
		auto* Lines = World->GetSubsystem<UCosmInterbodySubsystem>();
		auto* Ship = Cast<AVessel>(PC.GetPawn());
		if (!Ship || PC.IsVabMode()) { return false; }
		const auto* Flight = Lines->FindFlight(Ship->GetPersistentId());
		if (!TestNotNull(TEXT("Freight stayed aboard"), Flight)) { return true; }
		if (World->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime() <= Flight->DepartSec) { return false; }
		auto* Colony = World->GetSubsystem<UCosmColonySubsystem>();
		const auto* Planet = Colony->FindPlanetByName(Moon);
		const auto* Grid = Planet ? Colony->GetGrid(Planet) : nullptr;
		if (!TestNotNull(TEXT("Dustmoon districts"), Grid)) { return true; }
		FCosmTileAttributes Land;
		int32 Site = INDEX_NONE;
		for (int32 I = 0; I < Grid->GetCellCount(); ++I)
		{
			if (Colony->GetTileAttributes(Planet, I, Land) && Land.BuildableFraction > 0.1
				&& Land.Deposits.ContainsByPredicate([Ore](const auto& Deposit)
					{ return Deposit.ResourceId == Ore && Deposit.ReserveUnits >= 10. && Deposit.Grade > 0.; }))
			{
				Site = I;
				break;
			}
		}
		if (!TestTrue(TEXT("Surveyed landing district with usable ore"), Site != INDEX_NONE
			&& Colony->RecordOrbitalSurvey(Planet, Land.Id) && CosmInterbodyScenario::Park(*Ship, Moon, Site))) { return true; }
		const int32 Crew = Program->GetState().FlightCrew.FindRef(Ship->GetPersistentId());
		Program->TakeAction();
		if (!TestEqual(TEXT("One proof after deployment"), Lines->GetState().Routes.Num(), 1))
		{
			AddError(Program->GetStatus());
			return true;
		}
		auto* Body = Colony->FindBodyState(Moon);
		const auto& Landed = Body->Tiles.FindChecked(Land.Id).Inventory;
		TestEqual(TEXT("Only the shipped water"), Landed.FindRef(TEXT("Water")), 1.);
		TestEqual(TEXT("Only the shipped food"), Landed.FindRef(TEXT("Food")), 6.);
		TestEqual(TEXT("Only the shipped air"), Landed.FindRef(TEXT("Air")), 2.);
		TestEqual(TEXT("Only the crew admitted"), Body->Colonies[0].Population.ResidentPop, Crew);
		TestFalse(TEXT("Settled passengers left the ship"), Program->HasCrew(*Ship));
		TestEqual(TEXT("Payload released"), Ship->GetPayloadMassKg(), 0.);
		FString Error;
		TestTrue(TEXT("Request a heavier load through the transport command"), Lines->SetLoad(Ore, 3., Error));
		TestFalse(TEXT("Cannot export before extraction"), CosmInterbodyFlight::Reload(*Ship, HomeBodyName, Error));
		Colony->SimulateEconomy(240.);
		auto& Tile = Body->Tiles.FindChecked(Land.Id);
		const double Before = Tile.Inventory.FindRef(Ore);
		if (!TestTrue(TEXT("Rare mine produced the return load"), Before >= 3. && Tile.ProducedUnits.FindRef(Ore) >= 3.))
		{
			return true;
		}
		const auto Fuel = Ship->GetStageFuelKgArray();
		Ship->RestoreFlightState(Ship->GetCurrentStage(), 0.);
		TestFalse(TEXT("No departure with empty tanks"), CosmInterbodyFlight::Reload(*Ship, HomeBodyName, Error));
		TestEqual(TEXT("Failed loading did not debit inventory"), Tile.Inventory.FindRef(Ore), Before);
		Ship->RestoreStageFuelState(Ship->GetCurrentStage(), Fuel);
		CosmInterbodyScenario::Park(*Ship, Moon, Site);
		Program->TakeAction();
		if (!TestTrue(TEXT("Same vessel loaded for independent return"), CosmInterbodyFlight::HasLoad(*Ship)))
		{
			AddError(Program->GetStatus());
			return true;
		}
		TestEqual(TEXT("Return cargo debited once"), Tile.Inventory.FindRef(Ore), Before - 3., 1.e-6);
		TestEqual(TEXT("Actual mass of three mineral crates"), Ship->GetPayloadMassKg(), 150.);
		TestTrue(TEXT("One-off load order completed"), Lines->GetState().LoadResource.IsNone());
		TestFalse(TEXT("Cannot reload twice"), CosmInterbodyFlight::Reload(*Ship, HomeBodyName, Error));
		return true;
	});
	Scenario->AddStep(TEXT("returning the loaded vessel to the home district"), [this, Ore, Moon](ACosmPlayerController& PC)
	{
		auto* World = PC.GetWorld();
		auto* Program = PC.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
		auto* Ship = Cast<AVessel>(PC.GetPawn());
		auto* Lines = World->GetSubsystem<UCosmInterbodySubsystem>();
		const auto Pad = Program->GetState().Home;
		const auto* Flight = Ship ? Lines->FindFlight(Ship->GetPersistentId()) : nullptr;
		if (!TestNotNull(TEXT("Loaded return flight"), Flight)) { return true; }
		if (World->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime() <= Flight->DepartSec) { return false; }
		if (!TestTrue(TEXT("Return to original pad district"), Ship && CosmInterbodyScenario::Park(*Ship, HomeBodyName, Pad.CellIndex)))
		{
			return true;
		}
		auto* Colony = World->GetSubsystem<UCosmColonySubsystem>();
		const double Before = Colony->GetTileAvailableStock(HomeBodyName, Pad, Ore);
		Program->TakeAction();
		if (!TestEqual(TEXT("Return direction gets its own proof"), Lines->GetState().Routes.Num(), 2))
		{
			AddError(Program->GetStatus());
			return true;
		}
		TestEqual(TEXT("Only actual minerals delivered"), Colony->GetTileAvailableStock(HomeBodyName, Pad, Ore), Before + 3.);
		const auto& Routes = Lines->GetState().Routes;
		TestEqual(TEXT("Proven capacity follows the delivered load"), Routes[1].Proof.PayloadKg, 150.);
		TestEqual(TEXT("Recovered design references the outbound proof"), Routes[1].Proof.OutboundRouteId, Routes[0].RouteId);
		FString Error;
		TestFalse(TEXT("No free second return without another hull"), Lines->Dispatch(Routes[1].RouteId, Error));
		TestFalse(TEXT("No double delivery"), CosmInterbodyFlight::Deliver(*Ship, false, Error));
		TestTrue(TEXT("Round-trip save validation"), UCosmInterbodySubsystem::Validate(Lines->GetState(), Error));
		const auto Base = Program->GetState().HomeColony;
		const auto Outpost = Colony->FindBodyState(Moon)->Colonies[0].ColonyId;
		FCosmIndustrialPolicy LunarPolicy, HomePolicy;
		LunarPolicy.Trade.Add(TEXT("Food"), ECosmTradePolicy::Import);
		HomePolicy.Trade.Add(Ore, ECosmTradePolicy::Import);
		if (!Colony->SetIndustrialPolicy(Moon, Outpost, LunarPolicy, Error)
			|| !Colony->SetIndustrialPolicy(HomeBodyName, Base, HomePolicy, Error)
			|| !Colony->SetColonyDelegation(HomeBodyName, Base, ECosmDelegationDomain::Freight, true, Error)
			|| !Colony->SetColonyDelegation(HomeBodyName, Base, ECosmDelegationDomain::Migration, true, Error)
			|| !Colony->SetColonyDelegation(Moon, Outpost, ECosmDelegationDomain::Freight, true, Error)
			|| !Lines->SetEnabled(Routes[0].RouteId, true, Error)
			|| !Lines->SetEnabled(Routes[1].RouteId, true, Error))
		{
			AddError(Error);
			return true;
		}
		Colony->SimulateEconomy(190.);
		// The sealed landing stores leave 1 m3 of water against a 5 m3 floor.
		// Each verified outbound service can move only 1320 kg of freight.
		TestTrue(TEXT("Scheduled migration reaches the outpost without Q"), Routes[0].DeliveredCrew > 0);
		TestTrue(TEXT("First flights replenish life support before discretionary imports"),
			Routes[0].Delivered.FindRef(TEXT("Water")) > 0. && Routes[0].Delivered.FindRef(TEXT("Food")) == 0.);
		Colony->SimulateEconomy(350.);
		if (!TestTrue(TEXT("Requested food delivered after restoring the water reserve"),
			Routes[0].Delivered.FindRef(TEXT("Water")) >= 4. && Routes[0].Delivered.FindRef(TEXT("Food")) > 0.))
		{
			AddError(FString::Printf(TEXT("Water %.3f, food %.3f, %s"), Routes[0].Delivered.FindRef(TEXT("Water")),
				Routes[0].Delivered.FindRef(TEXT("Food")), *Routes[0].Status));
		}
		if (!TestTrue(TEXT("A recovered hull actually delivered local ore on the return service"),
			Routes[1].Delivered.FindRef(Ore) >= 3.)) { AddError(Routes[1].Status); }
		TestTrue(TEXT("Automatic receipts survive validation"), UCosmInterbodySubsystem::Validate(Lines->GetState(), Error));
		return true;
	});
	AddCommand(Scenario);
	return true;
}
#endif
