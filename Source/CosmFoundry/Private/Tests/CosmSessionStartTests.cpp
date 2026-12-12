#if WITH_DEV_AUTOMATION_TESTS
#include "CosmSessionStart.h"
#include "CosmSaveGame.h"
#include "Misc/AutomationTest.h"
#include "Kismet/GameplayStatics.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSessionEntryTest, "CosmFoundry.Session.EntryPriority",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSessionEntryTest::RunTest(const FString&)
{
	using namespace CosmSessionStart;
	const TCHAR* Demo = TEXT("-CosmDemoBase -CosmStartBody=Foundry-1");
	TestTrue(TEXT("Load skips both base and orbit timers"), Resolve(false, true, false, false, Demo) == EMode::Resume);
	TestTrue(TEXT("Fresh demo uses base"), Resolve(false, false, false, false, Demo) == EMode::Base);
	TestTrue(TEXT("Standalone career"), Resolve(false, false, false, false, TEXT("-CosmCareer")) == EMode::Career);
	TestTrue(TEXT("Menu overrides process"), Resolve(false, false, true, false, TEXT("-CosmCareer")) == EMode::Base);
	TestTrue(TEXT("Surface handoff wins"), Resolve(true, false, true, true, Demo) == EMode::Surface);
	TestTrue(TEXT("QA orbit remains available"), Resolve(false, false, false, false, TEXT("-CosmStartBody=Ember")) == EMode::FreeFlight);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSessionPersistenceTest, "CosmFoundry.Session.BaseAndSystems",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSessionPersistenceTest::RunTest(const FString&)
{
	UCosmSaveGame* Save = NewObject<UCosmSaveGame>();
	Save->Header.Format = TEXT("cosmfoundry.save");
	FString Error;
	Save->Header.Schema = 5;
	TestTrue(TEXT("Previous world format is readable"), UCosmSaveGame::ValidateHeader(Save->Header, Error));
	Save->Header.Schema = UCosmSaveGame::CurrentSchema;
	Save->BaseVesselId = FGuid::NewGuid();
	Save->LaunchSiteDir = FVector::UpVector;
	auto& Parked = Save->Vessels.AddDefaulted_GetRef();
	Parked.PersistentId = Save->BaseVesselId;
	Parked.Systems.ChargeEC = 12.5;
	Parked.Systems.bImpactDamage = true;
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("Write UE save"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) { return false; }
	auto* Loaded = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	if (!Loaded || !TestEqual(TEXT("One parked ship"), Loaded->Vessels.Num(), 1)) { return false; }
	TestTrue(TEXT("Base identity"), Loaded->BaseVesselId == Loaded->Vessels[0].PersistentId && Loaded->BaseVesselId == Save->BaseVesselId);
	TestTrue(TEXT("Body-local site"), Loaded->LaunchSiteDir == FVector::UpVector);
	TestEqual(TEXT("Stored charge"), Loaded->Vessels[0].Systems.ChargeEC, 12.5);
	TestTrue(TEXT("Stored impact"), Loaded->Vessels[0].Systems.bImpactDamage);
	TestFalse(TEXT("Legacy default has no active career"), Loaded->Career.bEnabled);
	Loaded->Career.bEnabled = true;
	Loaded->Career.BaseShip = Loaded->BaseVesselId;
	Loaded->Career.HangarDir = Loaded->LaunchSiteDir;
	Loaded->Career.Atmosphere.VesselId = FGuid::NewGuid();
	TestTrue(TEXT("Historic samples may outlive the flight"), Loaded->ValidateBaseAndCrew(Error));
	Loaded->Career.FlightId = FGuid::NewGuid();
	TestFalse(TEXT("Unresolved active flight"), Loaded->ValidateBaseAndCrew(Error));
	Loaded->Vessels.AddDefaulted_GetRef().PersistentId = Loaded->Career.FlightId;
	Loaded->Career.FlightCrew.Add(Loaded->Career.FlightId, 1);
	TestTrue(TEXT("Roster resolves to the fleet"), Loaded->ValidateBaseAndCrew(Error));
	Loaded->Career.FlightCrew.Add(FGuid::NewGuid(), 1);
	TestFalse(TEXT("Unresolved crew"), Loaded->ValidateBaseAndCrew(Error));
	return true;
}
#endif
