#if WITH_DEV_AUTOMATION_TESTS

#include "CosmAtmosphere.h"
#include "CosmStructure.h"
#include "CosmThermalEnvironment.h"
#include "CosmVesselAero.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselThermal.h"
#include "CosmVesselTypes.h"
#include "Misc/AutomationTest.h"

namespace CosmThermalNetworkTests
{
	struct FAssembly
	{
		UVesselDefinition* Design = NewObject<UVesselDefinition>();
		TArray<FCosmAeroPart> Parts;
		CosmStructure::FCosmGraph Graph;

		void Mount(FName Type, const FVector& PositionM)
		{
			auto& M = Design->Parts.AddDefaulted_GetRef();
			M.Part = CosmPartCatalog::CreatePart(Design, Type);
			M.RelTransform = FTransform(FQuat::Identity, PositionM * 100.0);
			M.Links.InstanceId = FGuid::NewGuid();
			if (Design->Parts.Num() > 1) { M.Links.ParentId = Design->Parts[0].Links.InstanceId; }
		}

		bool Build()
		{
			CosmVesselAero::BuildParts(*Design, 0, Parts);
			Graph = CosmStructure::BuildGraph(*Design);
			return Parts.Num() == Design->Parts.Num() && Graph.Joints.Num() == Parts.Num() - 1;
		}

		FCosmVesselThermal At(double TemperatureK) const
		{
			FCosmVesselThermal Model;
			Model.Configure(*Design, Parts, {}, TemperatureK);
			return Model;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmThermalNetworkCoastTest, "CosmFoundry.Vessel.ThermalNetwork.Coast",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmThermalNetworkCoastTest::RunTest(const FString&)
{
	CosmThermalNetworkTests::FAssembly Hull;
	Hull.Mount(TEXT("pod_mk1"), FVector::ZeroVector);
	Hull.Mount(TEXT("heat_shield_m"), FVector(0.0, 0.0, -1.1));
	if (!TestTrue(TEXT("Stock pod and shield share a weld"), Hull.Build())) { return false; }

	for (int32 Hot = 0; Hot < 2; ++Hot)
	{
		FCosmVesselSystemsState Background;
		Background.ThermalParts = Hull.At(300.0).Parts();
		Background.ThermalParts[Hot].TemperatureK = 1400.0;
		Background.AblatedMassKg = 2.0;
		Background.ThermalParts[1].AblatedKg = Background.AblatedMassKg;
		FCosmVesselThermal Initial;
		Initial.Configure(*Hull.Design, Hull.Parts, Background.ThermalParts);
		auto Simulate = [&](int32 Steps)
		{
			auto Model = Initial;
			for (int32 I = 0; I < Steps; ++I)
			{
				Model.StepFlow(Hull.Parts, Hull.Graph, {}, {}, {}, 600.0 / Steps);
			}
			return Model;
		};
		const auto Reference = Simulate(600 * 120);
		const auto TwoSeconds = Simulate(300);
		const auto LongStep = Simulate(1);
		auto Isolated = Initial;
		Isolated.StepFlow(Hull.Parts, {}, {}, {}, {}, 600.0);
		TestTrue(TEXT("The cooler part receives energy through its weld on a long coast"),
			LongStep.TemperatureK(1 - Hot) > Isolated.TemperatureK(1 - Hot) + 1.0);

		Background.ThermalParts.Swap(0, 1);
		FCosmVesselThermal::Coast(Background, *Hull.Design, 0, 600.0);
		if (!TestTrue(TEXT("Background state is valid"), Background.IsValid() && Background.ThermalParts.Num() == 2))
		{
			return false;
		}
		for (int32 I = 0; I < 2; ++I)
		{
			const auto& Expected = Reference.Parts()[I];
			const auto* Saved = Background.ThermalParts.FindByPredicate([&](const FCosmPartHeat& Row)
			{
				return Row.InstanceId == Expected.InstanceId;
			});
			if (!TestNotNull(TEXT("Mount identity survives reordered records"), Saved)) { return false; }
			const auto Check = [&](const TCHAR* Mode, const FCosmPartHeat& Actual)
			{
				const FString Label = FString::Printf(TEXT("%s hot=%d mount=%d: %.4f K vs 120 Hz %.4f K"),
					Mode, Hot, I, Actual.TemperatureK, Expected.TemperatureK);
				TestTrue(*Label, FMath::Abs(Actual.TemperatureK - Expected.TemperatureK) < 1.0
					&& FMath::Abs(Actual.CoreTemperatureK - Expected.CoreTemperatureK) < 1.0);
			};
			Check(TEXT("2 s"), TwoSeconds.Parts()[I]);
			Check(TEXT("600 s"), LongStep.Parts()[I]);
			Check(TEXT("Background"), *Saved);
			TestEqual(TEXT("The spent coating stays on the shield"), Saved->AblatedKg, I == 1 ? 2.0 : 0.0);
		}
		TestEqual(TEXT("Background selects the same critical temperature"), Background.HullTemperatureK,
			Reference.CriticalK, 1.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmThermalNetworkRotationTest, "CosmFoundry.Vessel.ThermalNetwork.Rotation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmThermalNetworkRotationTest::RunTest(const FString&)
{
	// Equal sensors on either side of the axis. Offset the entire assembly
	// from the flight root so using the root as the pivot fails this test.
	CosmThermalNetworkTests::FAssembly Arm;
	const FVector Pivot(3.0, 0.0, 0.0);
	Arm.Mount(TEXT("thermo"), Pivot);
	Arm.Mount(TEXT("thermo"), Pivot + FVector(10.0, 0.0, 0.0));
	Arm.Mount(TEXT("thermo"), Pivot - FVector(10.0, 0.0, 0.0));
	if (!TestTrue(TEXT("Three stock sensors mounted"), Arm.Build())) { return false; }
	FCosmAirSample Air;
	Air.TemperatureK = 300.0;
	Air.DensityKgM3 = 1.225;
	const auto Sky = FCosmThermalEnvironment::FromAir(Air);
	FCosmAeroFlow Spin;
	Spin.DensityKgM3 = Air.DensityKgM3;
	Spin.CenterM = Pivot;
	Spin.AngularRadPerSec = FVector(0.0, 0.0, 100.0);
	auto Rotating = Arm.At(300.0);
	Rotating.StepFlow(Arm.Parts, Arm.Graph, Air, Spin, Sky, 0.1);
	TestTrue(TEXT("Pure rotation heats the tips while the axis stays at ambient"),
		Rotating.TemperatureK(1) > 300.1 && Rotating.TemperatureK(2) > 300.1
		&& FMath::IsNearlyEqual(Rotating.TemperatureK(0), 300.0, 1.e-4));
	for (int32 Tip : {1, 2})
	{
		FCosmAeroFlow Linear;
		Linear.DensityKgM3 = Air.DensityKgM3;
		Linear.VelocityMps = Spin.VelocityAtMps(Arm.Parts[Tip].RelPosM);
		TestEqual(TEXT("Tip speed from aero kinematics"), Linear.VelocityMps.Size(), 1000.0, 1.e-8);
		auto Translating = Arm.At(300.0);
		Translating.StepFlow(Arm.Parts, Arm.Graph, Air, Linear, Sky, 0.1);
		TestEqual(TEXT("Rotating tip sees its own local airspeed"), Rotating.TemperatureK(Tip),
			Translating.TemperatureK(Tip), 1.e-4);
		TestEqual(TEXT("The thermal peak includes rotational airspeed"), Rotating.PeakFluxWm2,
			Translating.PeakFluxWm2, 1.e-5);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmThermalNetworkSolarTest, "CosmFoundry.Vessel.ThermalNetwork.Solar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmThermalNetworkSolarTest::RunTest(const FString&)
{
	CosmThermalNetworkTests::FAssembly Plate;
	Plate.Mount(TEXT("heat_shield_m"), FVector::ZeroVector);
	if (!TestTrue(TEXT("Passive stock shield mounted"), Plate.Build())) { return false; }
	FCosmThermalEnvironment Sun;
	Sun.ToSunLocal = FVector::UpVector;
	Sun.SolarFluxWm2 = 1361.0;
	constexpr double StefanBoltzmannWm2K4 = 5.670374419e-8;
	// With identical absorptivity and emissivity the two cancel at equilibrium.
	const double EquilibriumK = FMath::Pow(FMath::Square(FMath::Square(Sun.BackgroundK))
		+ 0.25 * Sun.SolarFluxWm2 * Plate.Parts[0].Exposure(Sun.ToSunLocal) / StefanBoltzmannWm2K4, 0.25);
	auto Balanced = Plate.At(EquilibriumK);
	Balanced.StepFlow(Plate.Parts, Plate.Graph, {}, {}, Sun, 600.0);
	TestEqual(TEXT("Constant sun balances longwave losses"), Balanced.TemperatureK(0), EquilibriumK, 0.01);

	auto Lit = Plate.At(230.0);
	auto Dark = Lit;
	auto Mixed = Lit;
	auto Reference = Lit;
	Lit.StepFlow(Plate.Parts, Plate.Graph, {}, {}, Sun, 300.0);
	Dark.StepFlow(Plate.Parts, Plate.Graph, {}, {}, {}, 300.0);
	TestTrue(TEXT("A cold shield warms in sunlight and cools in eclipse"),
		Lit.TemperatureK(0) > 230.0 && Dark.TemperatureK(0) < 230.0);

	constexpr double StartSec = 43210.0;
	TArray<double> Samples;
	Mixed.AdvanceOrbit(Plate.Parts, Plate.Graph, StartSec, 300.0, {}, [&](double EpochSec)
	{
		const double OffsetSec = EpochSec - StartSec;
		Samples.Add(OffsetSec);
		return OffsetSec >= 90.0 && OffsetSec < 210.0 ? FCosmThermalEnvironment{} : Sun;
	});
	if (!TestEqual(TEXT("A 300 s orbit interval samples 30 slices"), Samples.Num(), 30)) { return false; }
	for (int32 I = 0; I < Samples.Num(); ++I)
	{
		TestEqual(TEXT("Sample at the absolute midpoint of each slice"), Samples[I], 10.0 * I + 5.0, 1.e-9);
	}
	Reference.StepFlow(Plate.Parts, Plate.Graph, {}, {}, Sun, 90.0);
	Reference.StepFlow(Plate.Parts, Plate.Graph, {}, {}, {}, 120.0);
	Reference.StepFlow(Plate.Parts, Plate.Graph, {}, {}, Sun, 90.0);
	TestEqual(TEXT("Lit endpoints still include the entire intervening eclipse"),
		Mixed.TemperatureK(0), Reference.TemperatureK(0), 1.e-5);
	TestTrue(TEXT("Partial sunlight lies between the two steady cases"),
		Mixed.TemperatureK(0) > Dark.TemperatureK(0) && Mixed.TemperatureK(0) < Lit.TemperatureK(0));

	// A second plate blocks the first in +Z. Both skins start at the same
	// temperature, so the first integration step has no contact heat.
	Plate.Mount(TEXT("heat_shield_m"), FVector(0.0, 0.0, 0.5));
	if (!TestTrue(TEXT("Two coaxial shields mounted"), Plate.Build())) { return false; }
	auto Stack = Plate.At(230.0);
	Stack.StepFlow(Plate.Parts, Plate.Graph, {}, {}, Sun, 1.0);
	TestTrue(TEXT("Only the sunward face heats behind a fully opaque disk"),
		Plate.Parts[0].Exposure(Sun.ToSunLocal) < 0.1 && Stack.TemperatureK(0) < 230.0
		&& Stack.TemperatureK(1) > 230.0);
	return true;
}

#endif
