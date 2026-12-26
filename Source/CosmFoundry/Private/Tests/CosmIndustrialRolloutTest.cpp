#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmCareerSubsystem.h"
#include "CosmColonySubsystem.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmProjectLedger.h"
#include "CosmSaveGame.h"
#include "CosmSaveSubsystem.h"
#include "CosmVabSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmIndustrialRolloutTest,
	"CosmFoundry.Baseline.IndustrialRollout", CosmGameplayTest::GameplayFlags)

bool FCosmIndustrialRolloutTest::RunTest(const FString& Parameters)
{
	using namespace CosmGameplayTest;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]()
	{
		UWorld* World = FindGameWorld();
		if (auto* Game = World ? World->GetGameInstance() : nullptr)
		{
			Game->GetSubsystem<UCosmCareerSubsystem>()->Restore({});
		}
	});
	Scenario->AddStep(TEXT("opening the career map"), [](ACosmPlayerController& Controller)
	{
		UGameplayStatics::OpenLevel(&Controller, TEXT("/Engine/Maps/Entry"), true, TEXT("CosmCareer"));
		return true;
	});
	Scenario->AddStep(TEXT("funding a protected assembly, changing it and committing the rollout"), [this](ACosmPlayerController& Controller)
	{
		auto* World = Controller.GetWorld();
		auto* Program = Controller.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
		if (!World->URL.HasOption(TEXT("CosmCareer")) || !Program->IsEnabled()) { return false; }
		auto* Colony = World->GetSubsystem<UCosmColonySubsystem>();
		auto* Vab = World->GetSubsystem<UCosmVabSubsystem>();
		// Isolate the post-local-supply phase. Use the real starter craft, planet, colony and launch path.
		auto Fixture = Program->GetState();
		Fixture.Stage = ECosmCareerStage::Complete;
		Fixture.RolloutParts = 10.;
		// The completed prerequisite observations must remain valid on disk.
		for (auto* Sample : { &Fixture.Atmosphere, &Fixture.Survey })
		{
			Sample->VesselId = FGuid::NewGuid();
			Sample->AltitudeM = 20000.;
			Sample->SiteDir = FVector::UpVector;
			Sample->Transfer.Start(100.);
			Sample->bRecovered = true;
		}
		Fixture.Survey.District = Fixture.Home;
		Fixture.Survey.District.CellIndex = (Fixture.Home.CellIndex + 1) % 12;
		Fixture.Outpost = TEXT("ControlOutpost");
		Fixture.Lane = FGuid::NewGuid();
		Fixture.ManualBatch = FGuid::NewGuid();
		Program->Restore(Fixture);
		const auto& State = Program->GetState();
		const auto Pad = State.Home;
		auto* Tile = Colony->GetTileState(Colony->FindPlanetByName(HomeBodyName), Pad.CellIndex);
		if (!TestNotNull(TEXT("Pad exists"), Tile) || !TestTrue(TEXT("New career opted in"), Program->HasIndustrialLaunch())
			|| !TestTrue(TEXT("Enter VAB"), Vab->EnterVab(&Controller))) { return true; }
		const FName Parts(TEXT("Parts"));
		Tile->Inventory.Add(Parts, 12.);
		Tile->LocalReserveFloors.Add(Parts, 2.);
		Vab->FundIndustrialProject();
		const auto Project = State.Project;
		if (!TestTrue(TEXT("Funded from VAB"), Project.Id.IsValid())) { return true; }
		TestTrue(TEXT("Reload the project without a local craft file"), Vab->RestoreIndustrialProject());
		TestEqual(TEXT("Floor protected"), Tile->ProjectStock.FindRef(Parts), 10.);
		TestTrue(TEXT("Unfilled target"), FCosmProjectLedger::Missing(*Tile) > 0.);
		FString Error;
		TestFalse(TEXT("No launch with shortfall"), FCosmProjectLedger::Rollout(*Colony, HomeBodyName, Pad,
			Project.Id, FGuid::NewGuid(), Project.Required, Error));
		auto* Save = NewObject<UCosmSaveGame>();
		Save->Career = State;
		Save->ColonyBodies = Colony->CaptureSnapshot().BodyStates;
		TArray<uint8> Bytes;
		if (!TestTrue(TEXT("Save partially funded project"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) { return true; }
		auto* Copy = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
		if (!TestNotNull(TEXT("Read project save"), Copy)) { return true; }
		TestTrue(TEXT("Saved split stock reconciles"), FCosmProjectLedger::Validate(Copy->ColonyBodies,
			Copy->Career.Project.Id, Pad, Copy->Career.Project.Required, Error));
		auto Modified = Project.Required;
		Modified.Add(Parts, 5.);
		TestFalse(TEXT("Reject inconsistent manifest"), FCosmProjectLedger::Validate(Copy->ColonyBodies,
			Project.Id, Pad, Modified, Error));
		TestTrue(TEXT("Resize existing bin"), FCosmProjectLedger::Plan(*Colony, HomeBodyName, Pad,
			Project.Id, Modified, Error));
		TestEqual(TEXT("Excess returned"), Tile->Inventory.FindRef(Parts), 7.);
		TestTrue(TEXT("Cancel project"), Program->CancelProject(Error));
		TestFalse(TEXT("Cancel twice"), Program->CancelProject(Error));
		TestEqual(TEXT("No extra stock"), Tile->Inventory.FindRef(Parts), 12.);
		for (const auto& Cost : Project.Required) { Tile->Inventory.Add(Cost.Key, Cost.Value + 2.); }
		Vab->FundIndustrialProject();
		const auto Id = State.Project.Id;
		TestEqual(TEXT("Bin is full"), FCosmProjectLedger::Missing(*Tile), 0.);
		const auto Request = FGuid::NewGuid();
		if (!TestTrue(TEXT("Reserve a rollout"), FCosmProjectLedger::Rollout(*Colony, HomeBodyName,
			Pad, Id, Request, Project.Required, Error))) { AddError(Error); return true; }
		TestFalse(TEXT("Block overlapping reservation"), FCosmProjectLedger::Rollout(*Colony, HomeBodyName,
			Pad, Id, Request, Project.Required, Error));
		FCosmProjectLedger::Finish(*Colony, HomeBodyName, Pad, Id, Request, false);
		TestTrue(TEXT("Failed spawn restores the funded bin"), Tile->ProjectStock.OrderIndependentCompareEqual(Project.Required));
		TestEqual(TEXT("Starter stock gives no lunar credit"), Tile->ProjectLunarPrecision, 0.);
		if (!Program->CancelProject(Error)) { AddError(Error); return true; }
		const FName Precision(TEXT("PrecisionParts")), Rare(TEXT("RareMinerals"));
		Tile->Inventory.Add(Precision, Project.Required.FindChecked(Precision) - 1.);
		Tile->Inventory.Add(TEXT("Metal"), 25.);
		Tile->Inventory.FindOrAdd(Parts) += 20.;
		if (!Colony->StartIndustry(Colony->FindPlanetByName(HomeBodyName), Pad.CellIndex, TEXT("PrecisionFactory"), Error))
		{
			AddError(Error);
			return true;
		}
		Colony->SimulateEconomy(120.);
		Vab->FundIndustrialProject();
		const auto Control = State.Project;
		Vab->ExitVab(false);
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const FString Slot = TEXT("Industry_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!Saves->SaveSlot(Slot, Error)) { AddError(Error); return true; }
		Colony->SimulateEconomy(60.);
		TestEqual(TEXT("No delivery leaves a one-kit shortage"), Tile->ProjectDemand.FindRef(Precision), 1., 1.e-6);
		const bool bLoaded = Saves->LoadSlot(Slot, Error);
		Saves->DeleteSlot(Slot);
		if (!bLoaded) { AddError(Error); return true; }
		TestEqual(TEXT("Saved project identity"), State.Project.Id, Control.Id);
		TestEqual(TEXT("Embedded design restored"), State.Project.CraftJson, Control.CraftJson);
		if (!TestTrue(TEXT("Reopen VAB after loading"), Vab->EnterVab(&Controller))
			|| !TestTrue(TEXT("Use embedded design"), Vab->RestoreIndustrialProject())) { return true; }
		Tile = Colony->GetTileState(Colony->FindPlanetByName(HomeBodyName), Pad.CellIndex);
		if (!TestNotNull(TEXT("Restored launch district"), Tile)) { return true; }
		auto* Lines = World->GetSubsystem<UCosmInterbodySubsystem>();
		// The round-trip scenario proves flight and mining. Isolate the same two crates at the unload boundary.
		FCosmInterbodyLoad Load;
		Load.FlightId = FGuid::NewGuid();
		Load.VesselId = FGuid::NewGuid();
		Load.Design = TEXT("Control freighter");
		Load.From = Pad;
		Load.FromBody = TEXT("Dustmoon");
		Load.ToBody = HomeBodyName;
		Load.Cargo.Add(Rare, 2.);
		Load.PayloadKg = 2. * UCosmColonySubsystem::ResourceMassKg(Rare);
		Lines->RecordFlight(Load);
		if (!Lines->DeliverFlight(Load.VesselId, Pad, 1., 0., false, false, Error)) { AddError(Error); return true; }
		TestEqual(TEXT("Crates received"), Tile->LunarOre, 2.);
		const double Consumed = Tile->ConsumedUnits.FindRef(Rare);
		const double Made = Tile->ProducedUnits.FindRef(Precision);
		Colony->SimulateEconomy(60.);
		TestEqual(TEXT("Workshop consumed two crates"), Tile->ConsumedUnits.FindRef(Rare) - Consumed, 2., 1.e-6);
		TestEqual(TEXT("Workshop produced one precision kit"), Tile->ProducedUnits.FindRef(Precision) - Made, 1., 1.e-6);
		TestEqual(TEXT("Workshop filled the original project"), Tile->ProjectLunarPrecision, 1., 1.e-6);
		const auto BeforeLaunch = Tile->Inventory;
		const double Water = Tile->Inventory.FindRef(TEXT("Water"));
		Vab->StartLaunch();
		auto* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Rollout created ship"), Ship) ||
			!TestTrue(TEXT("New launch id"), Ship->GetPersistentId() == State.FlightId && State.FlightId != State.BaseShip)) { return true; }
		TestFalse(TEXT("Project consumed"), State.Project.Id.IsValid() || Tile->ProjectId.IsValid());
		for (const auto& Cost : Project.Required) { TestEqual(TEXT("Each charge exactly once"), Tile->Inventory.FindRef(Cost.Key), BeforeLaunch.FindRef(Cost.Key), 1.e-6); }
		TestEqual(TEXT("No second fuel charge"), Tile->Inventory.FindRef(TEXT("Water")), Water);
		TestTrue(TEXT("Credit bound to actual project vessel"), State.PendingDeepSpaceFlight == State.FlightId);
		if (!World->GetSubsystem<UCosmFlightControlSubsystem>()->StartAscent(*Ship, Error)) { AddError(Error); }
		return true;
	});
	Scenario->AddStep(TEXT("climbing above the industrial launch pad"), [](ACosmPlayerController& Controller)
	{
		const auto& State = Controller.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->GetState();
		auto* Ship = Cast<AVessel>(Controller.GetPawn());
		FVector P, V;
		return State.bLocalDeepSpaceLaunch && Ship && Ship->GetPersistentId() == State.FlightId
			&& Ship->GetBodyRelativeState(Ship->GetVelocityReferenceBody(), P, V) && P.Size() > State.HomeRelativeM.Size() + 100.;
	}, 50.);
	AddCommand(Scenario);
	return true;
}

#endif
