#if WITH_DEV_AUTOMATION_TESTS

#include "CosmCareerSubsystem.h"
#include "CosmSignalTypes.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCareerEvidenceTest,
	"CosmFoundry.Career.Evidence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmCareerEvidenceTest::RunTest(const FString& Parameters)
{
	FCosmCareerState State;
	FString Error;
	TestTrue(TEXT("An absent career block restores sandbox"), UCosmCareerSubsystem::Validate(State, Error));
	State.bEnabled = true;
	TestFalse(TEXT("A career needs a base"), UCosmCareerSubsystem::Validate(State, Error));
	State.BaseShip = FGuid::NewGuid();
	State.Home = { 8, 1 };
	State.HomeRelativeM = FVector(2001200, 0, 0);
	State.HangarDir = FVector::ForwardVector;
	State.HomeColony = TEXT("Foundry-1_C1");
	State.Stage = ECosmCareerStage::OrbitalResearch;
	TestFalse(TEXT("Do not unlock research without a receipt"), UCosmCareerSubsystem::Validate(State, Error));
	State.Atmosphere.VesselId = FGuid::NewGuid();
	State.Atmosphere.SiteDir = FVector::ForwardVector;
	State.Atmosphere.AltitudeM = 10700;
	State.Atmosphere.EpochSec = 10;
	State.Atmosphere.Transfer.Start(100);
	FCosmSignalStatus Route;
	Route.bConnected = Route.Route.bConnected = true;
	Route.Route.TotalLatencySec = 1.0;
	Route.Route.DataRateBps = 50;
	State.Atmosphere.Transfer.Advance(Route, 10, 12);
	TestFalse(TEXT("Packets in flight do not unlock the lab"), UCosmCareerSubsystem::Validate(State, Error));
	State.Atmosphere.Transfer.Advance({}, 12, 13);
	TestTrue(TEXT("Receipt unlocks the lab without a duplicate transmission"),
		UCosmCareerSubsystem::Validate(State, Error));
	State.Stage = ECosmCareerStage::Survey;
	State.FlightId = FGuid::NewGuid();
	State.FlightCrew.Add(State.FlightId, 1);
	State.Survey.VesselId = State.FlightId;
	State.Survey.SiteDir = FVector::RightVector;
	State.Survey.AltitudeM = 150000.0;
	State.Survey.District = { 8, 9 };
	State.Survey.EpochSec = 200;
	State.Survey.Transfer.Start(100);
	State.Survey.Transfer.Advance(Route, 200, 201);
	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes);
		FObjectAndNameAsStringProxyArchive Archive(Writer, false);
		FCosmCareerState::StaticStruct()->SerializeItem(Archive, &State, nullptr);
	}
	FCosmCareerState Reloaded;
	{
		FMemoryReader Reader(Bytes);
		FObjectAndNameAsStringProxyArchive Archive(Reader, false);
		FCosmCareerState::StaticStruct()->SerializeItem(Archive, &Reloaded, nullptr);
	}
	TestTrue(TEXT("Mid-transmission save is valid"), UCosmCareerSubsystem::Validate(Reloaded, Error));
	TestEqual(TEXT("Unsent bits survive reload"), Reloaded.Survey.Transfer.GetRemainingBits(), 50.0);
	TestEqual(TEXT("Crew follows the flight GUID"), Reloaded.FlightCrew.FindRef(State.FlightId), 1);
	Reloaded.Stage = ECosmCareerStage::Expedition;
	TestFalse(TEXT("Partial scan cannot unlock landing"), UCosmCareerSubsystem::Validate(Reloaded, Error));
	Reloaded.Survey.bRecovered = true;
	TestTrue(TEXT("Physical recovery delivers a partial downlink"), UCosmCareerSubsystem::Validate(Reloaded, Error));
	Reloaded.Stage = ECosmCareerStage::Relaunch;
	TestFalse(TEXT("No freighter means no production qualification"), UCosmCareerSubsystem::Validate(Reloaded, Error));
	Reloaded.Stage = ECosmCareerStage::Expedition;
	Reloaded.FlightCrew.Add(State.FlightId, -1);
	TestFalse(TEXT("Reject invalid manifests"), UCosmCareerSubsystem::Validate(Reloaded, Error));
	return true;
}

#endif
