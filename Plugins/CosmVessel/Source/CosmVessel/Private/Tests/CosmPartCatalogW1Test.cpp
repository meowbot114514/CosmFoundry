// W1 part roster closure (handoff 2026-12-13, S5a).
//
// The roster adds 21 structure/power parts to the 48 stock parts. This test
// pins that every W1 id resolves with the intended category and capability,
// and that a reference 3.75 m heavy stack can be built and aggregated from
// catalog parts alone.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"

namespace
{
	const TCHAR* const W1Ids[] = {
		TEXT("probe_mini"), TEXT("pod_mk3"),
		TEXT("tank_tiny"), TEXT("tank_m_short"), TEXT("tank_m_long"), TEXT("tank_l_short"),
		TEXT("engine_mite"), TEXT("engine_vac_m"), TEXT("engine_heavy"), TEXT("engine_vac_xl"),
		TEXT("nose_cone_s"), TEXT("nose_cone_xl"), TEXT("adapter_s"), TEXT("adapter_l"),
		TEXT("decoupler_tiny"), TEXT("decoupler_xl"), TEXT("fairing_xl"),
		TEXT("radial_decoupler"), TEXT("fin_large"),
		TEXT("docking_l"), TEXT("rcs_thruster_l")
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmW1CatalogTest,
	"CosmFoundry.Part.W1Catalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmW1CatalogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UObject* Outer = GetTransientPackage();
	TestEqual(TEXT("The roster contributes 21 parts"), static_cast<int32>(UE_ARRAY_COUNT(W1Ids)), 21);

	TSet<FName> Seen;
	for (const TCHAR* Id : W1Ids)
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Outer, FName(Id));
		if (!TestNotNull(*FString::Printf(TEXT("Catalog creates %s"), Id), Part))
		{
			continue;
		}
		TestEqual(*FString::Printf(TEXT("%s keeps its id"), Id), Part->PartId, FName(Id));
		TestTrue(*FString::Printf(TEXT("%s has mass and volume"), Id),
			Part->Physics.DryMassKg > 0.0 && Part->Physics.SizeM.GetAbsMax() > 0.0);
		TestTrue(*FString::Printf(TEXT("%s is a configured part"), Id), Part->bConfigMigrated);
		Seen.Add(Part->PartId);
	}
	TestEqual(TEXT("Every W1 id is distinct"), Seen.Num(), 21);
	TestTrue(TEXT("Unknown ids still return null"),
		CosmPartCatalog::CreatePart(Outer, TEXT("w1_missing")) == nullptr);

	// Command pods: crew, battery and a reaction wheel for the coast phase.
	const UPartDefinition* Probe = CosmPartCatalog::CreatePart(Outer, TEXT("probe_mini"));
	const UPartDefinition* PodMk3 = CosmPartCatalog::CreatePart(Outer, TEXT("pod_mk3"));
	TestTrue(TEXT("The micro probe is an uncrewed 60 EC core"),
		Probe && Probe->bIsCommand && Probe->CrewCapacity == 0 && FMath::IsNearlyEqual(Probe->BatteryEC, 60.0));
	TestTrue(TEXT("The Mk3 pod seats four with 300 EC"),
		PodMk3 && PodMk3->bIsCommand && PodMk3->CrewCapacity == 4 && FMath::IsNearlyEqual(PodMk3->BatteryEC, 300.0));
	TestTrue(TEXT("Command parts carry reaction-wheel authority"),
		Probe->ReactionWheelTorqueNm > 0.0 && PodMk3->ReactionWheelTorqueNm > Probe->ReactionWheelTorqueNm);

	// Engines: thrust, Isp and a gimbal range for the torque model.
	struct FEngineExpect { const TCHAR* Id; double ThrustN; double IspSec; };
	const FEngineExpect Engines[] = {
		{TEXT("engine_mite"), 22000.0, 315.0},
		{TEXT("engine_vac_m"), 1500000.0, 376.0},
		{TEXT("engine_heavy"), 6000000.0, 326.0},
		{TEXT("engine_vac_xl"), 3600000.0, 384.0}
	};
	for (const FEngineExpect& Expected : Engines)
	{
		const UPartDefinition* Engine = CosmPartCatalog::CreatePart(Outer, FName(Expected.Id));
		TestTrue(*FString::Printf(TEXT("%s thrust and Isp match the roster"), Expected.Id),
			Engine && FMath::IsNearlyEqual(Engine->Engine.MaxThrustN, Expected.ThrustN)
			&& FMath::IsNearlyEqual(Engine->Engine.IspSec, Expected.IspSec));
		TestTrue(*FString::Printf(TEXT("%s has a gimbal range and rate"), Expected.Id),
			Engine && Engine->Engine.GimbalRangeDeg > 0.0 && Engine->Engine.GimbalRateDegPerSec > 0.0);
	}

	// Tanks: capacity follows the roster.
	const UPartDefinition* TankTiny = CosmPartCatalog::CreatePart(Outer, TEXT("tank_tiny"));
	const UPartDefinition* TankLShort = CosmPartCatalog::CreatePart(Outer, TEXT("tank_l_short"));
	TestTrue(TEXT("Tank capacities follow the real-scale roster"),
		TankTiny && TankLShort
		&& FMath::IsNearlyEqual(TankTiny->Tank.CapacityKg, 342.0)
		&& FMath::IsNearlyEqual(TankLShort->Tank.CapacityKg, 46221.0));

	// Structural specials.
	const UPartDefinition* Fairing = CosmPartCatalog::CreatePart(Outer, TEXT("fairing_xl"));
	const UPartDefinition* DecouplerXl = CosmPartCatalog::CreatePart(Outer, TEXT("decoupler_xl"));
	const UPartDefinition* Radial = CosmPartCatalog::CreatePart(Outer, TEXT("radial_decoupler"));
	const UPartDefinition* Docking = CosmPartCatalog::CreatePart(Outer, TEXT("docking_l"));
	const UPartDefinition* RcsXl = CosmPartCatalog::CreatePart(Outer, TEXT("rcs_thruster_l"));
	const UPartDefinition* FinLarge = CosmPartCatalog::CreatePart(Outer, TEXT("fin_large"));
	TestTrue(TEXT("The XL fairing is flagged as a shroud"), Fairing && Fairing->bFairing);
	TestTrue(TEXT("Both stack decouplers are flagged"), DecouplerXl && DecouplerXl->bDecoupler
		&& Radial && Radial->bDecoupler);
	TestTrue(TEXT("The radial decoupler has no stack width"), Radial && Radial->Physics.SizeM.X < 0.5);
	TestTrue(TEXT("The large port exposes a matching docking size"),
		Docking && Docking->DockingSize == FName(TEXT("docking_l"))
		&& Docking->DockingOffsetM.Z > 0.0);
	TestTrue(TEXT("The XL RCS block doubles the stock thrust"), RcsXl && FMath::IsNearlyEqual(RcsXl->RcsThrustN, 2000.0));
	TestTrue(TEXT("The heavy fin is a wing part with 8 m2"),
		FinLarge && FinLarge->Category == EPartCategory::Wing
		&& FMath::IsNearlyEqual(FinLarge->Physics.WingAreaM2, 8.0)
		&& FMath::IsNearlyEqual(FinLarge->Physics.LiftCoefficient, 0.25));

	// Reference heavy stack: L-4 + Anvil -> TD-37 + M-9 + Vesta -> Mk3 pod.
	UVesselDefinition* Craft = NewObject<UVesselDefinition>(Outer);
	auto Add = [Craft](const TCHAR* Id, int32 Stage, const FVector& OffsetM)
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Craft, FName(Id));
		if (!Part)
		{
			return false;
		}
		FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(FQuat::Identity, OffsetM * 100.0, Part->GetVisualScaleM());
		return true;
	};
	bool bBuilt = Add(TEXT("tank_l_short"), 0, FVector(0.0, 0.0, 0.0));
	bBuilt &= Add(TEXT("engine_heavy"), 0, FVector(0.0, 0.0, -4.25));
	bBuilt &= Add(TEXT("decoupler_xl"), 1, FVector(0.0, 0.0, 2.75));
	bBuilt &= Add(TEXT("tank_m_long"), 1, FVector(0.0, 0.0, 8.0));
	bBuilt &= Add(TEXT("engine_vac_m"), 1, FVector(0.0, 0.0, -6.5));
	bBuilt &= Add(TEXT("pod_mk3"), 2, FVector(0.0, 0.0, 13.25));
	if (!TestTrue(TEXT("The reference heavy stack builds from catalog parts"), bBuilt))
	{
		return false;
	}

	const FCosmVesselStats Stats = CosmVesselAssembler::ComputeStats(*Craft, 0);
	AddInfo(FString::Printf(
		TEXT("Heavy stack: %d parts, %d stages, dry %.0f kg, wet %.0f kg, thrust %.0f kN, TWR %.2f, dV %.0f m/s"),
		Stats.PartCount, Stats.StageCount, Stats.DryMassKg, Stats.WetMassKg,
		Stats.MaxThrustN / 1000.0, Stats.LaunchTWR, Stats.DeltaVMps));
	TestEqual(TEXT("The heavy stack keeps its six parts"), Stats.PartCount, 6);
	TestEqual(TEXT("The heavy stack keeps its three stages"), Stats.StageCount, 3);
	TestTrue(TEXT("The heavy stack lifts off"), Stats.LaunchTWR > 1.0 && Stats.MaxThrustN >= 6.0e6);
	TestTrue(TEXT("The heavy stack clears the orbital budget"), Stats.DeltaVMps > 7400.0);
	TestTrue(TEXT("Stage fuel follows the real-scale M/L tanks"),
		FMath::IsNearlyEqual(Stats.StageFuelCapacityKg[0], 46221.0)
		&& FMath::IsNearlyEqual(Stats.StageFuelCapacityKg[1], 41086.0));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS