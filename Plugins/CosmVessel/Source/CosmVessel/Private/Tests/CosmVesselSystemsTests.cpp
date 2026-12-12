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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselPartialSunTest, "CosmFoundry.Vessel.PartialSunGeneration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmVesselPartialSunTest::RunTest(const FString& Parameters)
{
	auto* Design = NewObject<UVesselDefinition>();
	for (FName Id : {FName(TEXT("battery_s")), FName(TEXT("probe_octo")), FName(TEXT("solar_s"))})
	{
		auto& Mount = Design->Parts.AddDefaulted_GetRef();
		Mount.Part = CosmPartCatalog::CreatePart(Design, Id);
		Mount.Stage = Id == TEXT("battery_s") ? 0 : 1;
	}

	FCosmElectricalBus Bus;
	Bus.Configure(*Design, 0, 0.0);
	Bus.Advance(10.0, 0.75, false, 0.0);
	TestEqual(TEXT("75% visibility scales generation"), Bus.GenerationECPerSec, Bus.SolarECPerSec * 0.75, 1.e-9);
	TestEqual(TEXT("Ten seconds at 75% visibility adds 75% of the solar charge"),
		Bus.ChargeEC, Bus.SolarECPerSec * 0.75 * 10.0 - Bus.StandbyECPerSec * 10.0, 1.e-6);

	// Fully shadowed and fully lit are the two ends of the same rule.
	Bus.Advance(10.0, 0.0, false, 0.0);
	TestEqual(TEXT("No visibility generates nothing"), Bus.GenerationECPerSec, 0.0, 1.e-12);
	Bus.Advance(10.0, 1.0, false, 0.0);
	TestEqual(TEXT("Full visibility generates the rated amount"), Bus.GenerationECPerSec, Bus.SolarECPerSec, 1.e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselSolarIntervalTest, "CosmFoundry.Vessel.SolarIntervalSegmentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmVesselSolarIntervalTest::RunTest(const FString& Parameters)
{
	auto* Design = NewObject<UVesselDefinition>();
	for (FName Id : {FName(TEXT("battery_s")), FName(TEXT("probe_octo")), FName(TEXT("solar_s"))})
	{
		auto& Mount = Design->Parts.AddDefaulted_GetRef();
		Mount.Part = CosmPartCatalog::CreatePart(Design, Id);
		Mount.Stage = Id == TEXT("battery_s") ? 0 : 1;
	}

	FCosmElectricalBus Bus;
	Bus.Configure(*Design, 0, 0.0);
	const double Start = Bus.ChargeEC;

	// 300 s: 90 lit, 120 in full shadow, 90 lit. A single endpoint sample
	// would settle the whole interval as lit; the segmented loop must not.
	// Keep it below the battery capacity so the comparison is not clamped.
	for (int32 Slice = 0; Slice < 30; ++Slice)
	{
		const double Visibility = (Slice >= 9 && Slice < 21) ? 0.0 : 1.0;
		Bus.Advance(10.0, Visibility, false, 0.0);
	}
	const double Expected = Start
		+ Bus.SolarECPerSec * 180.0
		- Bus.StandbyECPerSec * 300.0;
	TestEqual(TEXT("Shadowed 120 s is excluded from generation"), Bus.ChargeEC, Expected, 1.0e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselSolarOrbitTest, "CosmFoundry.Vessel.SolarOrbitSettlement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmVesselSolarOrbitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Synthetic scenario from the fix list: planet at the origin (R = 2.0e6 m),
	// star on +X at 1e11 m, ship on a 2.1e6 m circle with a 3000 s period.
	constexpr double OrbitRadiusM = 2.1e6;
	constexpr double PeriodSec = 3000.0;
	constexpr double Omega = 2.0 * UE_DOUBLE_PI / PeriodSec;

	auto ShipAt = [](double MidSec) -> FVector
	{
		return FVector(OrbitRadiusM * FMath::Cos(Omega * MidSec),
			OrbitRadiusM * FMath::Sin(Omega * MidSec), 0.0);
	};
	auto OccludersAt = [](double, const FVector&, FVector& OutStarUniM,
		TArray<CosmSun::FCosmSunOccluder>& OutOccluders) -> bool
	{
		OutStarUniM = FVector(1.0e11, 0.0, 0.0);
		OutOccluders.Add({FVector::ZeroVector, 2.0e6});
		return true;
	};

	FCosmElectricalBus Bus;
	Bus.CapacityEC = 1.0e6;
	Bus.ChargeEC = 0.0;
	Bus.SolarECPerSec = 10.0;
	Bus.StandbyECPerSec = 0.0;
	CosmSolarSettlement::SettleSampled(Bus, 0.0, PeriodSec, false, 0.0, ShipAt, OccludersAt);

	// The ship starts and ends in sunlight; sampling only the endpoints gives
	// the full 30000 EC and misses the eclipse in between.
	TestTrue(TEXT("Orbit settlement reports less than full generation"), Bus.ChargeEC < 29000.0);
	TestEqual(TEXT("Orbit settlement matches the 10 s reference"), Bus.ChargeEC, 19634.45, 196.0);

	FCosmElectricalBus Fixed;
	Fixed.CapacityEC = 1.0e6;
	Fixed.ChargeEC = 0.0;
	Fixed.SolarECPerSec = 10.0;
	Fixed.StandbyECPerSec = 0.0;
	auto FixedAt = [](double) -> FVector { return FVector(OrbitRadiusM, 0.0, 0.0); };
	CosmSolarSettlement::SettleSampled(Fixed, 0.0, PeriodSec, false, 0.0, FixedAt, OccludersAt);
	TestEqual(TEXT("A fixed sunlit position generates the full amount"), Fixed.ChargeEC, 30000.0, 30.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselLinearSamplerTest, "CosmFoundry.Vessel.LinearIntervalSampler",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmVesselLinearSamplerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Constant-velocity fixture: x goes 0 -> 10 m over 1 s; the midpoint must
	// be 5 m, and samples outside the interval clamp to the endpoints.
	const auto Sampler = CosmSolarSettlement::MakeLinearIntervalSampler(
		FVector(0.0, 0.0, 0.0), FVector(10.0, 0.0, 0.0), 100.0, 101.0);
	TestTrue(TEXT("Midpoint is 5 m"), Sampler(100.5).Equals(FVector(5.0, 0.0, 0.0), 1.e-9));
	TestTrue(TEXT("Start clamps to the start"), Sampler(100.0).Equals(FVector(0.0, 0.0, 0.0), 1.e-9));
	TestTrue(TEXT("End clamps to the end"), Sampler(101.0).Equals(FVector(10.0, 0.0, 0.0), 1.e-9));
	TestTrue(TEXT("Outside the interval clamps"), Sampler(200.0).Equals(FVector(10.0, 0.0, 0.0), 1.e-9));
	return true;
}

#endif
