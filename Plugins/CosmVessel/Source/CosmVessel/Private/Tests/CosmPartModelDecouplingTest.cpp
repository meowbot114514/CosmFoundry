// Part model decoupling regression (handoff 2026-12-13, S1).
//
// Visual configuration (mesh, material, rendered scale, pivot, tint, primitive
// shape) and physics configuration (mass, size, centre of mass, inertia,
// collision proxy, aero shape, wing data) are separate. Replacing the visual
// model must leave mass, inertia, attach points and ground clearance intact.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmVesselAssembler.h"
#include "CosmVesselTypes.h"

namespace
{
	constexpr EAutomationTestFlags PartModelTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	UPartDefinition* MakePart(
		UObject* Outer, FName Id, double MassKg, const FVector& SizeM,
		ECosmPartShape VisualShape, const FVector& VisualScaleM,
		const FVector& PivotM, const FLinearColor& Tint)
	{
		UPartDefinition* Part = NewObject<UPartDefinition>(Outer);
		Part->PartId = Id;
		Part->DisplayName = FText::FromName(Id);
		Part->Category = EPartCategory::FuelTank;
		Part->Physics.DryMassKg = MassKg;
		Part->Physics.SizeM = SizeM;
		Part->Physics.AeroShape = ECosmPartShape::Cylinder;
		Part->Physics.WingAreaM2 = 3.0;
		Part->Physics.LiftCoefficient = 0.4;
		Part->Visual.Shape = VisualShape;
		Part->Visual.MeshScaleM = VisualScaleM;
		Part->Visual.PivotOffsetM = PivotM;
		Part->Visual.Tint = Tint;
		Part->bConfigMigrated = true;

		FCosmAttachNode Top;
		Top.NodeId = TEXT("top");
		Top.RelativePosM = FVector(0.0, 0.0, SizeM.Z * 0.5);
		Top.Direction = FVector(0.0, 0.0, 1.0);
		FCosmAttachNode Bottom;
		Bottom.NodeId = TEXT("bottom");
		Bottom.RelativePosM = FVector(0.0, 0.0, -SizeM.Z * 0.5);
		Bottom.Direction = FVector(0.0, 0.0, -1.0);
		Part->AttachNodes = {Top, Bottom};
		return Part;
	}

	UVesselDefinition* MakeDefinition(UObject* Outer, UPartDefinition* Root, UPartDefinition* Stacked)
	{
		UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
		FCosmVesselPartInstance& First = Definition->Parts.AddDefaulted_GetRef();
		First.Part = Root;
		First.Stage = 0;
		First.RelTransform = FTransform(FQuat::Identity, FVector(0.0, 0.0, 200.0), Root->GetVisualScaleM());
		FCosmVesselPartInstance& Second = Definition->Parts.AddDefaulted_GetRef();
		Second.Part = Stacked;
		Second.Stage = 1;
		Second.RelTransform = FTransform(FQuat::Identity, FVector(0.0, 0.0, 450.0), Stacked->GetVisualScaleM());
		return Definition;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPartModelDecouplingTest,
	"CosmFoundry.Vessel.PartModelDecoupling",
	PartModelTestFlags)

bool FCosmPartModelDecouplingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UObject* Outer = GetTransientPackage();
	const FVector PhysicsSizeM(2.0, 2.0, 6.0);
	const double PhysicsMassKg = 1250.0;

	// Same part id, same physics, two very different appearances.
	UPartDefinition* Compact = MakePart(Outer, TEXT("tank_test_compact"), PhysicsMassKg, PhysicsSizeM,
		ECosmPartShape::Cylinder, PhysicsSizeM, FVector::ZeroVector,
		FLinearColor(0.4f, 0.6f, 0.9f, 1.0f));
	UPartDefinition* Oversized = MakePart(Outer, TEXT("tank_test_oversized"), PhysicsMassKg, PhysicsSizeM,
		ECosmPartShape::Cube, FVector(9.0, 9.0, 21.0), FVector(0.0, 0.0, 2.5),
		FLinearColor(0.9f, 0.2f, 0.1f, 1.0f));
	UPartDefinition* Engine = MakePart(Outer, TEXT("engine_test"), 300.0, FVector(1.2, 1.2, 2.0),
		ECosmPartShape::Cone, FVector(1.2, 1.2, 2.0), FVector::ZeroVector, FLinearColor::White);
	Compact->Tank.CapacityKg = 4000.0;
	Oversized->Tank.CapacityKg = 4000.0;
	Engine->Engine.MaxThrustN = 60000.0;
	Engine->Engine.IspSec = 310.0;

	if (!TestTrue(TEXT("Both visual variants share the authored physics"),
		Compact->Physics.SizeM.Equals(PhysicsSizeM)
		&& Oversized->Physics.SizeM.Equals(PhysicsSizeM)
		&& FMath::IsNearlyEqual(Compact->Physics.DryMassKg, PhysicsMassKg)
		&& FMath::IsNearlyEqual(Oversized->Physics.DryMassKg, PhysicsMassKg)))
	{
		return false;
	}
	TestTrue(TEXT("The two variants really look different"),
		!Compact->GetVisualScaleM().Equals(Oversized->GetVisualScaleM())
		&& Compact->Visual.Shape != Oversized->Visual.Shape
		&& !Compact->Visual.PivotOffsetM.Equals(Oversized->Visual.PivotOffsetM));

	UVesselDefinition* CompactCraft = MakeDefinition(Outer, Compact, Engine);
	UVesselDefinition* OversizedCraft = MakeDefinition(Outer, Oversized, Engine);

	const FCosmVesselStats CompactStats = CosmVesselAssembler::ComputeStats(*CompactCraft, 0);
	const FCosmVesselStats OversizedStats = CosmVesselAssembler::ComputeStats(*OversizedCraft, 0);
	AddInfo(FString::Printf(TEXT("Compact visual: dry %.1f kg, wet %.1f kg, dV %.1f m/s"),
		CompactStats.DryMassKg, CompactStats.WetMassKg, CompactStats.DeltaVMps));
	AddInfo(FString::Printf(TEXT("Oversized visual: dry %.1f kg, wet %.1f kg, dV %.1f m/s"),
		OversizedStats.DryMassKg, OversizedStats.WetMassKg, OversizedStats.DeltaVMps));
	TestEqual(TEXT("Swapping the model keeps the dry mass"), OversizedStats.DryMassKg, CompactStats.DryMassKg);
	TestEqual(TEXT("Swapping the model keeps the wet mass"), OversizedStats.WetMassKg, CompactStats.WetMassKg);
	TestEqual(TEXT("Swapping the model keeps the part count"), OversizedStats.PartCount, CompactStats.PartCount);
	TestEqual(TEXT("Swapping the model keeps delta-v"), OversizedStats.DeltaVMps, CompactStats.DeltaVMps);
	TestEqual(TEXT("Swapping the model keeps the wing area"), OversizedStats.WingAreaM2, CompactStats.WingAreaM2);
	TestEqual(TEXT("Swapping the model keeps the lift coefficient"),
		OversizedStats.LiftCoefficient, CompactStats.LiftCoefficient);

	const double CompactClearance = CosmVesselAssembler::ComputeGroundContactClearanceM(*CompactCraft, 0);
	const double OversizedClearance = CosmVesselAssembler::ComputeGroundContactClearanceM(*OversizedCraft, 0);
	AddInfo(FString::Printf(TEXT("Ground clearance: compact %.2f m, oversized %.2f m"),
		CompactClearance, OversizedClearance));
	TestEqual(TEXT("Swapping the model keeps the ground clearance"), OversizedClearance, CompactClearance);
	// The tank is the lowest part, so its proxy (z = -1 m below the root frame)
	// decides the contact plane; a 21 m tall visual must not move it.
	TestEqual(TEXT("Clearance follows the tank collision proxy"), CompactClearance, 1.5);

	TestEqual(TEXT("Attach node count is physics data"), Oversized->AttachNodes.Num(), Compact->AttachNodes.Num());
	for (int32 Index = 0; Index < FMath::Min(Oversized->AttachNodes.Num(), Compact->AttachNodes.Num()); ++Index)
	{
		TestTrue(TEXT("Attach points stay in the same part coordinates"),
			Oversized->AttachNodes[Index].RelativePosM.Equals(Compact->AttachNodes[Index].RelativePosM)
			&& Oversized->AttachNodes[Index].NodeId == Compact->AttachNodes[Index].NodeId);
	}

	TestTrue(TEXT("Default inertia is derived from the physics size"),
		Compact->Physics.GetInertiaDiagKgM2().Equals(
			Oversized->Physics.GetInertiaDiagKgM2()));
	const FVector ExpectedIxx(PhysicsMassKg * (PhysicsSizeM.Y * PhysicsSizeM.Y + PhysicsSizeM.Z * PhysicsSizeM.Z) / 12.0,
		PhysicsMassKg * (PhysicsSizeM.X * PhysicsSizeM.X + PhysicsSizeM.Z * PhysicsSizeM.Z) / 12.0,
		PhysicsMassKg * (PhysicsSizeM.X * PhysicsSizeM.X + PhysicsSizeM.Y * PhysicsSizeM.Y) / 12.0);
	TestTrue(TEXT("Derived inertia is the solid-box tensor of the physics size"),
		Compact->Physics.GetInertiaDiagKgM2().Equals(ExpectedIxx, 1.0e-6));

	// Explicit inertia and centre of mass stay under physics control.
	UPartDefinition* Tuned = MakePart(Outer, TEXT("tank_tuned"), PhysicsMassKg, PhysicsSizeM,
		ECosmPartShape::Sphere, FVector(1.0, 1.0, 1.0), FVector::ZeroVector, FLinearColor::Green);
	Tuned->Physics.CenterOfMassM = FVector(0.0, 0.0, -0.75);
	Tuned->Physics.InertiaDiagKgM2 = FVector(100.0, 200.0, 300.0);
	Tuned->Physics.CollisionProxy = ECosmCollisionProxy::Capsule;
	Tuned->Physics.CollisionProxyExtentM = FVector(0.5, 0.5, 1.5);
	TestTrue(TEXT("Explicit inertia wins over the derived box"),
		Tuned->Physics.GetInertiaDiagKgM2().Equals(FVector(100.0, 200.0, 300.0)));
	TestTrue(TEXT("Explicit proxy extent wins over half the size"),
		Tuned->Physics.GetProxyExtentM().Equals(FVector(0.5, 0.5, 1.5)));
	TestTrue(TEXT("Centre of mass is stored in the part frame"),
		Tuned->Physics.CenterOfMassM.Equals(FVector(0.0, 0.0, -0.75)));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPartLegacyMigrationTest,
	"CosmFoundry.Vessel.PartLegacyMigration",
	PartModelTestFlags)

bool FCosmPartLegacyMigrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// A schema <= 6 snapshot only carries the flat fields.
	UPartDefinition* Legacy = NewObject<UPartDefinition>(GetTransientPackage());
	Legacy->PartId = TEXT("tank_legacy");
	Legacy->DryMassKg = 777.0;
	Legacy->MeshScaleM = FVector(3.0, 3.0, 6.0);
	Legacy->Shape = ECosmPartShape::Wing;
	Legacy->WingAreaM2 = 4.5;
	Legacy->LiftCoefficient = 0.25;
	Legacy->Tint = FLinearColor(0.1f, 0.2f, 0.3f, 1.0f);
	if (!TestFalse(TEXT("A fresh legacy part is not migrated yet"), Legacy->bConfigMigrated))
	{
		return false;
	}

	Legacy->MigrateLegacyConfig();
	TestTrue(TEXT("Migration marks the part as configured"), Legacy->bConfigMigrated);
	TestEqual(TEXT("Legacy mass reaches the physics configuration"),
		Legacy->Physics.DryMassKg, Legacy->DryMassKg);
	TestTrue(TEXT("Legacy size reaches the physics configuration"),
		Legacy->Physics.SizeM.Equals(FVector(3.0, 3.0, 6.0)));
	TestTrue(TEXT("Legacy aero shape reaches the physics configuration"),
		Legacy->Physics.AeroShape == ECosmPartShape::Wing);
	TestEqual(TEXT("Legacy wing area reaches the physics configuration"),
		Legacy->Physics.WingAreaM2, 4.5);
	TestEqual(TEXT("Legacy lift coefficient reaches the physics configuration"),
		Legacy->Physics.LiftCoefficient, 0.25);
	TestTrue(TEXT("Legacy visual scale reaches the visual configuration"),
		Legacy->Visual.MeshScaleM.Equals(FVector(3.0, 3.0, 6.0)));
	TestTrue(TEXT("Legacy visual shape reaches the visual configuration"),
		Legacy->Visual.Shape == ECosmPartShape::Wing);
	TestTrue(TEXT("Legacy tint reaches the visual configuration"),
		Legacy->Visual.Tint.Equals(FLinearColor(0.1f, 0.2f, 0.3f, 1.0f)));

	// A configured part is never overwritten by a second migration pass.
	Legacy->Physics.DryMassKg = 42.0;
	Legacy->MigrateLegacyConfig();
	TestEqual(TEXT("Migration does not clobber an authored part"), Legacy->Physics.DryMassKg, 42.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS