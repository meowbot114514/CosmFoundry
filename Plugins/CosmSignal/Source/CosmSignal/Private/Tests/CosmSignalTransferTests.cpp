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


namespace
{
	FCosmSignalFlow MakeSharedFlow(
		FName Id, int32 Priority, double Weight, double DemandBps,
		const TArray<FName>& Path, const TArray<double>& Capacities)
	{
		FCosmSignalFlow Flow;
		Flow.Id = Id;
		Flow.Priority = Priority;
		Flow.Weight = Weight;
		Flow.DemandBps = DemandBps;
		Flow.Route.bConnected = true;
		Flow.Route.Path = Path;
		double Bottleneck = 0.0;
		for (int32 Index = 0; Index < Capacities.Num() && Index + 1 < Path.Num(); ++Index)
		{
			FCosmSignalLink& Link = Flow.Route.Links.AddDefaulted_GetRef();
			Link.bValid = true;
			Link.DataRateBps = Capacities[Index];
			Bottleneck = Index == 0 ? Capacities[Index] : FMath::Min(Bottleneck, Capacities[Index]);
		}
		Flow.Route.DataRateBps = Bottleneck;
		Flow.Route.MinMarginDb = 10.0;
		return Flow;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSignalSharedBandwidth,
	"CosmFoundry.Signal.SharedBandwidth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalSharedBandwidth::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto Allocate = [](const TArray<FCosmSignalFlow>& Flows)
	{
		TArray<FCosmSignalAllocation> Allocations;
		CosmSignal::AllocateSharedBandwidth(Flows, Allocations);
		return Allocations;
	};

	// Two equal probes share the relay -> ground hop (1000 bit/s).
	const TArray<FName> ProbeA = { TEXT("P1"), TEXT("R"), TEXT("G") };
	const TArray<FName> ProbeB = { TEXT("P2"), TEXT("R"), TEXT("G") };
	const TArray<double> Fast = { 5000.0, 5000.0 };
	const TArray<double> Shared = { 5000.0, 1000.0 };
	{
		TArray<FCosmSignalFlow> Flows = {
			MakeSharedFlow(TEXT("A"), 0, 1.0, 0.0, ProbeA, Shared),
			MakeSharedFlow(TEXT("B"), 0, 1.0, 0.0, ProbeB, Shared)
		};
		const TArray<FCosmSignalAllocation> Out = Allocate(Flows);
		TestEqual(TEXT("One allocation per flow"), Out.Num(), 2);
		TestTrue(TEXT("Equal elastic flows split the shared hop"),
			FMath::IsNearlyEqual(Out[0].GrantedBps, 500.0, 1.0e-6)
			&& FMath::IsNearlyEqual(Out[1].GrantedBps, 500.0, 1.0e-6));
		TestTrue(TEXT("Shared grants never exceed the bottleneck"),
			Out[0].GrantedBps + Out[1].GrantedBps <= 1000.0 + 1.0e-6);
		TestTrue(TEXT("Elastic flows are not marked demand-limited"),
			!Out[0].bDemandLimited && !Out[1].bDemandLimited);

		Flows[1].Weight = 3.0;
		const TArray<FCosmSignalAllocation> Weighted = Allocate(Flows);
		TestTrue(TEXT("Weights split the shared hop 1:3"),
			FMath::IsNearlyEqual(Weighted[0].GrantedBps, 250.0, 1.0e-6)
			&& FMath::IsNearlyEqual(Weighted[1].GrantedBps, 750.0, 1.0e-6));

		Flows[1].Weight = 1.0;
		Flows[0].Priority = 10;
		const TArray<FCosmSignalAllocation> Strict = Allocate(Flows);
		TestTrue(TEXT("Higher priority takes the whole elastic bottleneck first"),
			FMath::IsNearlyEqual(Strict[0].GrantedBps, 1000.0, 1.0e-6)
			&& FMath::IsNearlyEqual(Strict[1].GrantedBps, 0.0, 1.0e-6));

		Flows[0].DemandBps = 400.0;
		const TArray<FCosmSignalAllocation> Capped = Allocate(Flows);
		TestTrue(TEXT("A demand cap releases leftover bandwidth to lower priority"),
			FMath::IsNearlyEqual(Capped[0].GrantedBps, 400.0, 1.0e-6)
			&& Capped[0].bDemandLimited
			&& FMath::IsNearlyEqual(Capped[1].GrantedBps, 600.0, 1.0e-6)
			&& !Capped[1].bDemandLimited);
	}

	// A probe with its own 100 bit/s upstream only uses 100 of the fair 500,
	// so the other probe gets the freed 900 bit/s on the shared R->G hop.
	{
		const TArray<double> Narrow = { 100.0, 1000.0 };
		TArray<FCosmSignalFlow> Flows = {
			MakeSharedFlow(TEXT("A"), 0, 1.0, 0.0, ProbeA, Narrow),
			MakeSharedFlow(TEXT("B"), 0, 1.0, 0.0, ProbeB, Shared)
		};
		const TArray<FCosmSignalAllocation> Out = Allocate(Flows);
		TestTrue(TEXT("Upstream bottleneck frees downstream capacity"),
			FMath::IsNearlyEqual(Out[0].GrantedBps, 100.0, 1.0e-6)
			&& FMath::IsNearlyEqual(Out[1].GrantedBps, 900.0, 1.0e-6));
	}

	// Independent, invalid, zero-weight and demand-capped flows.
	{
		const TArray<FName> ProbeC = { TEXT("X"), TEXT("Y") };
		const TArray<FName> ProbeD = { TEXT("X2"), TEXT("Y2") };
		const TArray<FName> ProbeE = { TEXT("X3"), TEXT("Y3") };
		const TArray<double> Only = { 300.0 };
		FCosmSignalFlow Disconnected = MakeSharedFlow(TEXT("off"), 5, 1.0, 0.0, ProbeC, Only);
		Disconnected.Route.bConnected = false;
		TArray<FCosmSignalFlow> Flows = {
			MakeSharedFlow(TEXT("solo"), 0, 1.0, 0.0, ProbeC, Only),
			Disconnected,
			MakeSharedFlow(TEXT("zero"), 0, 0.0, 0.0, ProbeD, Only),
			MakeSharedFlow(TEXT("capped"), 0, 1.0, 120.0, ProbeE, Only)
		};
		const TArray<FCosmSignalAllocation> Out = Allocate(Flows);
		TestEqual(TEXT("Order and ids follow the input"), Out[0].Id, FName(TEXT("solo")));
		TestEqual(TEXT("A non-shared link grants its full capacity"), Out[0].GrantedBps, 300.0);
		TestEqual(TEXT("A disconnected route gets nothing"), Out[1].GrantedBps, 0.0);
		TestEqual(TEXT("A zero-weight flow gets nothing"), Out[2].GrantedBps, 0.0);
		TestTrue(TEXT("An explicit demand caps a flow and marks it"),
			FMath::IsNearlyEqual(Out[3].GrantedBps, 120.0, 1.0e-6) && Out[3].bDemandLimited);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSignalTransferScheduled,
	"CosmFoundry.Signal.TransferScheduled",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalTransferScheduled::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmSignalStatus Radio;
	Radio.bConnected = Radio.Route.bConnected = true;
	Radio.Route.Path = { TEXT("PROBE"), TEXT("GROUND") };
	Radio.Route.Links.AddDefaulted();
	Radio.Route.Links[0].bValid = true;
	Radio.Route.Links[0].DataRateBps = 100.0;
	Radio.Route.Links[0].LatencySec = 3.0;
	Radio.Route.DataRateBps = 100.0;
	Radio.Route.TotalLatencySec = 3.0;

	// Two equal flows share one 100 bit/s link.
	const TArray<FName> Path = { TEXT("PROBE"), TEXT("GROUND") };
	const TArray<double> Capacity = { 100.0 };
	TArray<FCosmSignalFlow> Flows = {
		MakeSharedFlow(TEXT("A"), 0, 1.0, 0.0, Path, Capacity),
		MakeSharedFlow(TEXT("B"), 0, 1.0, 0.0, Path, Capacity)
	};
	TArray<FCosmSignalAllocation> Allocations;
	CosmSignal::AllocateSharedBandwidth(Flows, Allocations);
	TestEqual(TEXT("Two flows share the single hop"), Allocations.Num(), 2);
	TestEqual(TEXT("Each flow gets half the link"), Allocations[0].GrantedBps, 50.0);

	FCosmSignalTransfer Shared;
	FCosmSignalTransfer Raw;
	Shared.Start(500.0);
	Raw.Start(500.0);
	TestFalse(TEXT("Shared flow sends 100 bits in two seconds"), Shared.AdvanceAllocated(Radio, Allocations[0].GrantedBps, 0.0, 2.0));
	TestEqual(TEXT("Scheduled transfer uses its allocated rate"), Shared.GetRemainingBits(), 400.0);
	Raw.Advance(Radio, 0.0, 2.0);
	TestEqual(TEXT("Unallocated transfer still uses the raw route rate"), Raw.GetRemainingBits(), 300.0);

	// A starved flow (granted 0) keeps its queue and does not backfill.
	TestFalse(TEXT("A zero allocation pauses the transfer"), Shared.AdvanceAllocated(Radio, 0.0, 2.0, 5.0));
	TestEqual(TEXT("Starved time sends no bits"), Shared.GetRemainingBits(), 400.0);
	TestFalse(TEXT("Eight more seconds at 50 bit/s finish sending but wait for latency"),
		Shared.AdvanceAllocated(Radio, 50.0, 5.0, 15.0));
	TestEqual(TEXT("All bits are now in flight"), Shared.GetRemainingBits(), 0.0);
	TestTrue(TEXT("The last bit arrives at t=16 after 3 s latency"),
		Shared.AdvanceAllocated({}, 0.0, 15.0, 16.0));
	TestTrue(TEXT("Delivered state persists"), Shared.IsDelivered());
	return true;
}

#endif
