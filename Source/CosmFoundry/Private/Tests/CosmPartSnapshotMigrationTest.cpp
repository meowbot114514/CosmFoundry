// Part snapshot compatibility (handoff 2026-12-13, S1).
//
// UCosmSaveSubsystem snapshots generated part definitions with
// FJsonObjectConverter (transient properties skipped). Schema <= 6 snapshots
// carry the flat fields (dryMassKg/meshScaleM/shape/tint/...); current
// snapshots carry the visual/physics split. Both must load into a part whose
// flight data is intact.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmVesselTypes.h"
#include "JsonObjectConverter.h"

#include <initializer_list>

namespace
{
	FString MakeJson(std::initializer_list<TPair<const TCHAR*, FString>> Fields)
	{
		FString Body;
		for (const TPair<const TCHAR*, FString>& Field : Fields)
		{
			if (!Body.IsEmpty())
			{
				Body += TEXT(",");
			}
			Body += FString::Printf(TEXT("\"%s\":%s"), Field.Key, *Field.Value);
		}
		return FString::Printf(TEXT("{%s}"), *Body);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPartSnapshotMigrationTest,
	"CosmFoundry.Vessel.PartSnapshotMigration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPartSnapshotMigrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// A schema <= 6 snapshot from CapturedParts before the split.
	const FString OldSnapshot = MakeJson({
		{ TEXT("partId"), TEXT("\"tank_legacy\"") },
		{ TEXT("displayName"), TEXT("\"Legacy Tank\"") },
		{ TEXT("category"), TEXT("\"FuelTank\"") },
		{ TEXT("dryMassKg"), TEXT("777.0") },
		{ TEXT("meshScaleM"), TEXT("{\"x\":3.0,\"y\":3.0,\"z\":6.0}") },
		{ TEXT("shape"), TEXT("\"Wing\"") },
		{ TEXT("wingAreaM2"), TEXT("4.5") },
		{ TEXT("liftCoefficient"), TEXT("0.25") },
		{ TEXT("tint"), TEXT("{\"r\":0.1,\"g\":0.2,\"b\":0.3,\"a\":1.0}") }
	});

	UPartDefinition* Legacy = NewObject<UPartDefinition>(GetTransientPackage());
	if (!TestTrue(TEXT("Old snapshot parses into the part"),
		FJsonObjectConverter::JsonObjectStringToUStruct(OldSnapshot, Legacy, 0, 0)))
	{
		return false;
	}
	TestFalse(TEXT("Old snapshot is not marked as migrated"), Legacy->bConfigMigrated);
	TestEqual(TEXT("Old snapshot keeps its legacy mass"), Legacy->DryMassKg, 777.0);

	Legacy->MigrateLegacyConfig();
	TestEqual(TEXT("Migrated part keeps the flight mass"), Legacy->Physics.DryMassKg, 777.0);
	TestTrue(TEXT("Migrated part keeps the physics size"),
		Legacy->Physics.SizeM.Equals(FVector(3.0, 3.0, 6.0)));
	TestTrue(TEXT("Migrated part keeps the aero shape"),
		Legacy->Physics.AeroShape == ECosmPartShape::Wing);
	TestEqual(TEXT("Migrated part keeps the wing area"), Legacy->Physics.WingAreaM2, 4.5);
	TestTrue(TEXT("Migrated part keeps the visual scale"),
		Legacy->Visual.MeshScaleM.Equals(FVector(3.0, 3.0, 6.0)));

	// A current snapshot carries the split blocks and the migrated marker.
	Legacy->Physics.CenterOfMassM = FVector(0.0, 0.0, -1.25);
	Legacy->Physics.InertiaDiagKgM2 = FVector(10.0, 20.0, 30.0);
	FString NewSnapshot;
	if (!TestTrue(TEXT("Configured part serializes"),
		FJsonObjectConverter::UStructToJsonObjectString(*Legacy, NewSnapshot, 0, CPF_Transient)))
	{
		return false;
	}
	TestTrue(TEXT("Current snapshot carries the migrated flag"), NewSnapshot.Contains(TEXT("bConfigMigrated")));
	TestTrue(TEXT("Current snapshot carries the physics block"), NewSnapshot.Contains(TEXT("Physics")));
	TestTrue(TEXT("Current snapshot carries the visual block"), NewSnapshot.Contains(TEXT("Visual")));
	// The legacy flat fields are kept as a compatibility mirror; the migrated
	// flag, not their absence, decides whether they are ever applied.
	TestTrue(TEXT("Current snapshot keeps the legacy mirror readable"), NewSnapshot.Contains(TEXT("dryMassKg")));

	UPartDefinition* Reloaded = NewObject<UPartDefinition>(GetTransientPackage());
	if (!TestTrue(TEXT("Current snapshot parses back"),
		FJsonObjectConverter::JsonObjectStringToUStruct(NewSnapshot, Reloaded, 0, 0)))
	{
		return false;
	}
	TestTrue(TEXT("Current snapshot keeps the migrated flag"), Reloaded->bConfigMigrated);
	TestEqual(TEXT("Current snapshot keeps the mass"), Reloaded->Physics.DryMassKg, 777.0);
	TestTrue(TEXT("Current snapshot keeps the centre of mass"),
		Reloaded->Physics.CenterOfMassM.Equals(FVector(0.0, 0.0, -1.25)));
	TestTrue(TEXT("Current snapshot keeps the inertia"),
		Reloaded->Physics.InertiaDiagKgM2.Equals(FVector(10.0, 20.0, 30.0)));
	// A loaded current snapshot must never be re-migrated from the stale mirror.
	Reloaded->MigrateLegacyConfig();
	TestEqual(TEXT("Reloading a current snapshot keeps its authored mass"), Reloaded->Physics.DryMassKg, 777.0);
	TestTrue(TEXT("Reloading a current snapshot keeps its authored inertia"),
		Reloaded->Physics.InertiaDiagKgM2.Equals(FVector(10.0, 20.0, 30.0)));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS