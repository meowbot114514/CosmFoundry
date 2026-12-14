// W3 power parts (handoff 2026-12-13, S6b).
//
// The battery and solar array are plain catalogs values, but the electrical bus
// must actually pick them up: capacity, generation and the initial fill.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmVesselPartCatalog.h"
#include "CosmVesselSystems.h"
#include "CosmVesselTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVesselW3PowerTest,
	"CosmFoundry.Part.W3Power",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVesselW3PowerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UObject* Outer = GetTransientPackage();
	const UPartDefinition* Battery = CosmPartCatalog::CreatePart(Outer, TEXT("battery_l"));
	const UPartDefinition* Solar = CosmPartCatalog::CreatePart(Outer, TEXT("solar_l"));
	if (!TestTrue(TEXT("Both W3 parts resolve"), Battery && Solar))
	{
		return false;
	}
	TestTrue(TEXT("The Z-2000 stores 2000 EC"),
		FMath::IsNearlyEqual(Battery->BatteryEC, 2000.0) && FMath::IsNearlyZero(Battery->SolarECPerSec));
	TestTrue(TEXT("The OX-4 generates 6 EC/s"),
		FMath::IsNearlyEqual(Solar->SolarECPerSec, 6.0) && FMath::IsNearlyZero(Solar->BatteryEC));

	// A craft with both parts must expose them through the electrical bus.
	UVesselDefinition* Craft = NewObject<UVesselDefinition>(Outer);
	auto Add = [Craft](const UPartDefinition* Part, int32 Stage)
	{
		if (!Part)
		{
			return false;
		}
		FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
		Instance.Part = const_cast<UPartDefinition*>(Part);
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(FQuat::Identity, FVector::ZeroVector, Part->GetVisualScaleM());
		return true;
	};
	const UPartDefinition* Probe = CosmPartCatalog::CreatePart(Outer, TEXT("probe_octo"));
	if (!TestTrue(TEXT("The power fixture builds"),
		Add(Battery, 0) && Add(Solar, 0) && Add(Probe, 0)))
	{
		return false;
	}

	FCosmElectricalBus Bus;
	Bus.Configure(*Craft, 0, 0.5);
	AddInfo(FString::Printf(TEXT("Bus: %.0f EC capacity, %.0f EC charge, +%.1f EC/s"),
		Bus.CapacityEC, Bus.ChargeEC, Bus.SolarECPerSec));
	// The probe core also carries 100 EC, so 2000 + 100 is the expected total.
	TestTrue(TEXT("The battery and probe set the bus capacity"), FMath::IsNearlyEqual(Bus.CapacityEC, 2100.0));
	TestTrue(TEXT("The array sets the solar generation"), FMath::IsNearlyEqual(Bus.SolarECPerSec, 6.0));
	TestTrue(TEXT("The bus starts half full"), FMath::IsNearlyEqual(Bus.ChargeEC, 1050.0));

	Bus.Advance(10.0, 1.0, false, 0.0);
	TestTrue(TEXT("Sunlight recharges the bus"), Bus.ChargeEC > 1050.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS