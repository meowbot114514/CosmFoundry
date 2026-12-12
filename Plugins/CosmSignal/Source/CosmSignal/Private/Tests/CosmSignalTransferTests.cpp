#include "CosmSignalTransfer.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmSignal.h"
#include "CosmSignalSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/Class.h"

namespace
{
	// Exercise reflected save fields, including the cursor and in-flight deadline.
	FCosmSignalTransfer RestoreTransfer(FCosmSignalTransfer& Transfer)
	{
		TArray<uint8> Bytes;
		{
			FMemoryWriter Writer(Bytes);
			FObjectAndNameAsStringProxyArchive Archive(Writer, false);
			Archive.ArIsSaveGame = true;
			FCosmSignalTransfer::StaticStruct()->SerializeItem(Archive, &Transfer, nullptr);
		}
		FCosmSignalTransfer Restored;
		FMemoryReader Reader(Bytes);
		FObjectAndNameAsStringProxyArchive Archive(Reader, false);
		Archive.ArIsSaveGame = true;
		FCosmSignalTransfer::StaticStruct()->SerializeItem(Archive, &Restored, nullptr);
		return Restored;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSignalTransferResume, "CosmFoundry.Signal.TransferResume",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalTransferResume::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmSignalStatus Radio;
	Radio.bConnected = Radio.Route.bConnected = true;
	Radio.Route.DataRateBps = 100.0;
	Radio.Route.TotalLatencySec = 3.0;
	FCosmSignalTransfer Transfer;
	TestTrue(TEXT("An empty save is valid but has no payload"), Transfer.IsValid() && !Transfer.IsStarted());
	TestFalse(TEXT("Reject an empty observation"), Transfer.Start(0.0));
	TestTrue(TEXT("Prepare a 500-bit observation"), Transfer.Start(500.0));
	TestFalse(TEXT("Two seconds send only 200 bits"), Transfer.Advance(Radio, 10.0, 12.0));
	TestEqual(TEXT("Unsent bits"), Transfer.GetRemainingBits(), 300.0);
	Transfer = RestoreTransfer(Transfer);
	TestTrue(TEXT("Partial payload survives serialization"), Transfer.IsStarted() && Transfer.IsValid());
	Transfer.Advance(Radio, 11.0, 13.0);
	TestEqual(TEXT("An overlapping interval sends its new second only"), Transfer.GetRemainingBits(), 200.0);
	Transfer.Advance({}, 13.0, 18.0);
	Transfer.Advance(Radio, 13.0, 18.0);
	TestEqual(TEXT("No backfill when coverage returns"), Transfer.GetRemainingBits(), 200.0);
	TestFalse(TEXT("Delay starts on the last bit at t=20"), Transfer.Advance(Radio, 18.0, 21.0));
	Transfer = RestoreTransfer(Transfer);
	TestTrue(TEXT("Awaiting the last radio wave"), Transfer.IsInFlight());
	TestFalse(TEXT("Not early after signal loss"), Transfer.Advance({}, 21.0, 22.9));
	TestTrue(TEXT("A transmitted packet arrives even without link"), Transfer.Advance({}, 22.9, 23.0));
	TestTrue(TEXT("Delivery persists after reload"), RestoreTransfer(Transfer).IsDelivered());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSignalTransferPathChange, "CosmFoundry.Signal.TransferPathChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalTransferPathChange::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmSignalStatus Radio;
	Radio.bConnected = Radio.Route.bConnected = true;
	Radio.Route.DataRateBps = 10.0;
	Radio.Route.TotalLatencySec = 12.0;
	FCosmSignalTransfer Transfer;
	Transfer.Start(100.0);
	Transfer.Advance(Radio, 0.0, 1.0);
	Radio.Route.DataRateBps = 90.0;
	Radio.Route.TotalLatencySec = 0.125;
	TestFalse(TEXT("An overtaking packet cannot complete the data set"), Transfer.Advance(Radio, 1.0, 4.0));
	TestTrue(TEXT("All data arrives at the later deadline"), Transfer.Advance({}, 4.0, 13.0));
	Transfer.Start(100.0);
	Radio.Route.DataRateBps = 0.0;
	TestFalse(TEXT("A zero-rate link cannot send data"), Transfer.Advance(Radio, 0.0, 50.0));
	Radio.Route.DataRateBps = 10.0;
	TestTrue(TEXT("A large warp step can contain both emission and arrival"), Transfer.Advance(Radio, 50.0, 61.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSignalRemoteControl, "CosmFoundry.Signal.RemoteControl",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalRemoteControl::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TArray<FCosmSignalTerminal> Network;
	Network.SetNum(3);
	FCosmSignalTerminal& Probe = Network[0];
	FCosmSignalTerminal& Relay = Network[1];
	FCosmSignalTerminal& Station = Network[2];
	Probe.Id = TEXT("Probe");
	Relay.Id = TEXT("Relay");
	Station.Id = TEXT("Base");
	Station.bGroundStation = true;
	Station.Antennas = UCosmSignalSubsystem::MakeDefaultGroundAntennas(true);
	Station.PositionM = FVector(20000.0, 0.0, 0.0);
	Relay.PositionM = FVector(10000.0, 0.0, 0.0);
	Probe.Antennas.Add(CosmSignal::MakeAntenna(TEXT("UHF"), 437.0e6, 5.0, 3.0, 3.0, 50.0e3, 3.0, false, 15000.0));
	Relay.Antennas = Probe.Antennas;
	Relay.bRelay = true;
	const auto GetRoute = [&Network, &Probe]() { return CosmSignal::FindRouteToGround(Probe.Id, Network, {}); };
	const FCosmSignalRoute Route = GetRoute();
	TestTrue(TEXT("A powered relay reaches the UHF station"), Route.bConnected && Route.Links.Num() == 2);
	TestTrue(TEXT("The station can command this probe"), CosmSignal::HasCommandChannel(Route, Network, {}));
	Probe.Antennas[0].RxGainDbi = -200.0;
	TestTrue(TEXT("The receiver fault does not affect telemetry"), GetRoute().bConnected);
	TestFalse(TEXT("A one-way link cannot carry commands"), CosmSignal::HasCommandChannel(Route, Network, {}));
	Probe.Antennas[0].RxGainDbi = 3.0;
	Relay.bPowered = false;
	TestFalse(TEXT("No command on a stale unpowered route"), CosmSignal::HasCommandChannel(Route, Network, {}));
	TestFalse(TEXT("The relay cannot forward without power"), GetRoute().bConnected);
	Relay.bPowered = true;
	Relay.bRelay = false;
	TestFalse(TEXT("A receiver by itself cannot forward"), GetRoute().bConnected);
	Relay.bRelay = true;
	TestTrue(TEXT("The recovered relay restores both directions"), CosmSignal::HasCommandChannel(GetRoute(), Network, {}));
	return true;
}

#endif
