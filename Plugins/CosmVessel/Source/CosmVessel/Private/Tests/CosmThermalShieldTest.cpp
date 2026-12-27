#if WITH_DEV_AUTOMATION_TESTS

#include "CosmAtmosphere.h"
#include "CosmStructure.h"
#include "CosmThermalEnvironment.h"
#include "CosmVesselAero.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselThermal.h"
#include "CosmVesselTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmThermalShieldProtectionTest, "CosmFoundry.Vessel.ThermalShieldProtection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmThermalShieldProtectionTest::RunTest(const FString&)
{
	auto* Craft = NewObject<UVesselDefinition>();
	auto* Pod = CosmPartCatalog::CreatePart(Craft, TEXT("pod_mk1"));
	auto* Shield = CosmPartCatalog::CreatePart(Craft, TEXT("heat_shield_m"));
	if (!TestNotNull(TEXT("Pod"), Pod) || !TestNotNull(TEXT("Shield"), Shield)) { return false; }
	const double CoatingKg = Shield->Physics.DryMassKg * Shield->AblatorFraction;
	FCosmAirSample Air;
	Air.TemperatureK = 300.0;
	Air.DensityKgM3 = 0.005;
	FCosmAeroFlow Flow;
	Flow.DensityKgM3 = Air.DensityKgM3;
	Flow.VelocityMps = FVector(0, 0, -1000.0); // Below the ablation threshold.
	const CosmStructure::FCosmGraph Graph;
	TArray<FCosmAeroPart> Geometry;
	auto Mount = [&](UPartDefinition* Part, FVector PosM, FQuat Rotation = FQuat::Identity)
	{
		auto& M = Craft->Parts.AddDefaulted_GetRef();
		M.Links.InstanceId = FGuid(1, 2, 3, Craft->Parts.Num());
		M.Part = Part;
		M.RelTransform = FTransform(Rotation, PosM * 100.0);
	};
	auto Pulse = [&](int32 SpentIndex = INDEX_NONE, double LostFraction = 1.0)
	{
		CosmVesselAero::BuildParts(*Craft, 0, Geometry);
		FCosmVesselThermal Model;
		Model.Configure(*Craft, Geometry, {});
		if (SpentIndex != INDEX_NONE)
		{
			auto Saved = Model.Parts();
			Saved[SpentIndex].AblatedKg = LostFraction * CoatingKg;
			Model.Configure(*Craft, Geometry, Saved);
		}
		Model.StepFlow(Geometry, Graph, Air, Flow, FCosmThermalEnvironment::FromAir(Air), 0.1);
		return Model;
	};

	Mount(Pod, FVector::ZeroVector);
	Mount(Shield, FVector(0, 0, -1.1));
	auto Aligned = Pulse();
	TestEqual(TEXT("The pod is the limiting mount"), Aligned.CriticalIndex, 0);
	TestEqual(TEXT("A full aligned shield blocks 97 percent"), Aligned.CriticalShieldProtection01, 0.97, 1.e-9);
	const auto Worn = Pulse(1, 0.9);
	TestEqual(TEXT("One tenth of the coating remains"), Worn.AblatorFraction(), 0.1, 1.e-9);
	TestEqual(TEXT("At half the fade threshold the shield blocks half as much"),
		Worn.CriticalShieldProtection01, 0.485, 1.e-9);
	Aligned.Step(Geometry, Graph, FCosmAirSample(), Flow.VelocityMps, 0.1);
	TestEqual(TEXT("Vacuum clears the aerodynamic protection reading"), Aligned.CriticalShieldProtection01, 0.0);

	Craft->Parts[1].RelTransform.SetRotation(FQuat(FVector::RightVector, UE_DOUBLE_PI));
	const auto Reversed = Pulse();
	TestEqual(TEXT("Reversing a shield preserves its material area"), Reversed.ShieldCoverage(), 1.0, 1.e-9);
	TestEqual(TEXT("Reversed shield gives no protection"), Reversed.CriticalShieldProtection01, 0.0);
	Craft->Parts[1].RelTransform = FTransform(FQuat::Identity, FVector(300, 0, -110));
	const auto Offset = Pulse();
	TestEqual(TEXT("Offset material is still installed"), Offset.AblatorFraction(), 1.0, 1.e-9);
	TestEqual(TEXT("Offset shield gives no protection"), Offset.CriticalShieldProtection01, 0.0);

	// Two coaxial layers and ten distant disks. The leading disk is spent.
	Craft->Parts[1].RelTransform.SetLocation(FVector(0, 0, -110));
	Mount(Shield, FVector(0, 0, -1.6));
	for (int32 I = 1; I <= 10; ++I) { Mount(Shield, FVector(0, I * 4.0, -1.1)); }
	const auto Twelve = Pulse(2);
	Mount(Shield, FVector(0, 44, -1.1));
	const auto Thirteen = Pulse(2);
	TestEqual(TEXT("An intact second layer still protects the pod"), Twelve.CriticalShieldProtection01, 0.97, 1.e-9);
	TestEqual(TEXT("Grid keeps both layers"), Thirteen.CriticalShieldProtection01, Twelve.CriticalShieldProtection01, 1.e-9);
	TestEqual(TEXT("A distant thirteenth shield cannot alter local heating"),
		Thirteen.TemperatureK(0), Twelve.TemperatureK(0), 1.e-9);

	// The pod's local air velocity is (200,0,-1000). The disk is over two grid
	// cells away in the COM projection, but centered on the actual local ray.
	Craft->Parts.SetNum(1);
	Mount(Shield, FVector(6, 0, -30));
	for (int32 I = 1; I <= 31; ++I) { Mount(Shield, FVector(0, I * 4.0, -1.1)); }
	Flow.CenterM = FVector(0, 0, -20);
	Flow.AngularRadPerSec = FVector(0, 10, 0);
	const auto Rotating = Pulse();
	TestEqual(TEXT("Grid follows the local velocity through adjacent cells"),
		Rotating.CriticalShieldProtection01, 0.97 / FMath::Sqrt(1.04), 1.e-9);
	return true;
}

#endif
