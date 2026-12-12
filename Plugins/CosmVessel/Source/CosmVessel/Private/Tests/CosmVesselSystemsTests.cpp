#if WITH_DEV_AUTOMATION_TESTS

#include "CosmVesselSystems.h"
#include "CosmDocking.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselElectricalTest, "CosmFoundry.Vessel.ElectricalBus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmVesselElectricalTest::RunTest(const FString& Parameters)
{
	auto* Design = NewObject<UVesselDefinition>();
	for (FName Id : {FName(TEXT("battery_s")), FName(TEXT("probe_octo")), FName(TEXT("solar_s"))})
	{
		auto& Mount = Design->Parts.AddDefaulted_GetRef();
		Mount.Part = CosmPartCatalog::CreatePart(Design, Id);
		Mount.Stage = Id == TEXT("battery_s") ? 0 : 1;
	}

	FCosmElectricalBus Bus;
	TestTrue(TEXT("Legacy design has no power gate"), Bus.IsPowered());
	Bus.Configure(*Design, 0, 0.25);
	TestEqual(TEXT("All connected batteries"), Bus.CapacityEC, 500.0);
	TestEqual(TEXT("Initial charge"), Bus.ChargeEC, 125.0);
	Bus.Configure(*Design, 1, Bus.FillFraction());
	TestEqual(TEXT("Separation retains the charge fraction"), Bus.ChargeEC, 25.0);
	Bus.Advance(1.0, false, true, 0.25);
	TestTrue(TEXT("Standby, SAS and a quarter-second RCS pulse consume energy"), Bus.ChargeEC < 24.95);
	Bus.Advance(1.e6, false, false, 0.0);
	TestFalse(TEXT("Extended eclipse exhausts the battery"), Bus.IsPowered());
	TestEqual(TEXT("No negative energy"), Bus.ChargeEC, 0.0);
	Bus.Advance(100.0, true, false, 0.0);
	TestEqual(TEXT("Sunlight recharges up to capacity"), Bus.ChargeEC, 100.0);
	Bus.Advance(-5.0, false, false, 0.0);
	TestEqual(TEXT("A backwards clock never discharges"), Bus.ChargeEC, 100.0);
	Bus.Configure(*Design, 2, Bus.FillFraction());
	TestFalse(TEXT("Dropping the last power source leaves the electrical bus unpowered"), Bus.IsPowered());
	const FVector Ship(10.0, 20.0, 0.0), Star(110.0, 20.0, 0.0);
	TestTrue(TEXT("Body blocks incoming light"), CosmVesselSystems::OccludesStar(Ship, Star, FVector(30, 21, 0), 2.0));
	TestFalse(TEXT("Body behind the star"), CosmVesselSystems::OccludesStar(Ship, Star, FVector(130, 20, 0), 2.0));
	TestFalse(TEXT("Body behind the ship"), CosmVesselSystems::OccludesStar(Ship, Star, FVector(0, 20, 0), 2.0));
	TestFalse(TEXT("Clear line of sight"), CosmVesselSystems::OccludesStar(Ship, Star, FVector(50, 30, 0), 2.0));
	FCosmVesselSystemsState Snapshot;
	TestTrue(TEXT("Legacy defaults restore"), Snapshot.IsValid());
	Snapshot.GroundContactRadiusM = -1.0;
	TestFalse(TEXT("Invalid terrain contact radius rejected"), Snapshot.IsValid());
	Snapshot.GroundContactRadiusM.Reset();
	Snapshot.ChargeEC = -0.5;
	TestFalse(TEXT("Malformed charge rejected"), Snapshot.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmStationTopologyTest, "CosmFoundry.Vessel.StationTopology",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmStationTopologyTest::RunTest(const FString& Parameters)
{
	FCosmDockingJoint First;
	First.HostId = FGuid::NewGuid();
	First.GuestId = FGuid::NewGuid();
	First.HostPort = 1;
	First.GuestPort = 2;
	auto Second = First;
	Second.HostPort = 3;
	Second.GuestId = FGuid::NewGuid();
	FString Error;
	TestTrue(TEXT("Two guests on separate ports"), CosmDocking::ValidateTopology({First, Second}, Error));
	auto Invalid = Second;
	Invalid.HostPort = First.HostPort;
	TestFalse(TEXT("One guest per port"), CosmDocking::ValidateTopology({First, Invalid}, Error));
	Invalid = Second;
	Invalid.GuestId = First.GuestId;
	TestFalse(TEXT("Single host connection per guest"), CosmDocking::ValidateTopology({First, Invalid}, Error));
	Invalid = Second;
	Invalid.HostId = First.GuestId;
	TestFalse(TEXT("Guests cannot be hosts"), CosmDocking::ValidateTopology({First, Invalid}, Error));
	TestFalse(TEXT("Validation is independent of edge order"), CosmDocking::ValidateTopology({Invalid, First}, Error));
	Invalid.GuestId = First.HostId;
	TestFalse(TEXT("No circular dependencies"), CosmDocking::ValidateTopology({First, Invalid}, Error));

	double TankA = 7.0, TankB = 3.0;
	TestEqual(TEXT("Receiver clips by remaining room"), CosmVesselSystems::Transfer(TankA, TankB, 5.0, 9.0), 2.0);
	TestEqual(TEXT("No material created"), TankA + TankB, 10.0);
	TestEqual(TEXT("Donor clips by remaining supply"), CosmVesselSystems::Transfer(TankA, TankB, 15.0, 12.0), 5.0);
	TestEqual(TEXT("Self transfer ignored"), CosmVesselSystems::Transfer(TankB, TankB, 20.0, 1.0), 0.0);
	TestEqual(TEXT("No negative transfer"), CosmVesselSystems::Transfer(TankB, TankA, 10.0, -1.0), 0.0);
	TestEqual(TEXT("No material lost"), TankB, 10.0);
	return true;
}

#endif
