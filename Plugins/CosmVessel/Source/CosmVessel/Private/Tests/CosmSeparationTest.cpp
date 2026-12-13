// Separation direction and state conservation (handoff 2026-12-13, S4a).
//
// A radial decoupler pushes its hardware away from the stack axis; a stack
// decoupler keeps the along-axis push. Whatever the direction, staging must
// conserve parts, mass and propellant between the parent and the child.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "CosmVesselActor.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselTypes.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"

namespace
{
	constexpr EAutomationTestFlags SeparationTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	UPartDefinition* MakePart(UObject* Outer, FName Id, double DryMassKg, bool bDecoupler = false)
	{
		UPartDefinition* Part = NewObject<UPartDefinition>(Outer);
		Part->PartId = Id;
		Part->DisplayName = FText::FromName(Id);
		Part->Physics.DryMassKg = DryMassKg;
		Part->Physics.SizeM = FVector(1.0, 1.0, 2.0);
		Part->Visual.MeshScaleM = Part->Physics.SizeM;
		Part->bDecoupler = bDecoupler;
		Part->bConfigMigrated = true;
		return Part;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSeparationDirectionTest,
	"CosmFoundry.Part.SeparationDirection",
	SeparationTestFlags)

bool FCosmSeparationDirectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UVesselDefinition* Stack = NewObject<UVesselDefinition>(GetTransientPackage());
	UVesselDefinition* Radial = NewObject<UVesselDefinition>(GetTransientPackage());
	for (UVesselDefinition* Craft : {Stack, Radial})
	{
		FCosmVesselPartInstance& Pod = Craft->Parts.AddDefaulted_GetRef();
		Pod.Part = MakePart(Craft, TEXT("pod"), 300.0);
		Pod.Stage = 1;
		Pod.RelTransform = FTransform(FQuat::Identity, FVector(0.0, 0.0, 200.0), Pod.Part->GetVisualScaleM());
	}
	FCosmVesselPartInstance& StackRing = Stack->Parts.AddDefaulted_GetRef();
	StackRing.Part = MakePart(Stack, TEXT("decoupler_stack"), 20.0, true);
	StackRing.Stage = 0;
	StackRing.RelTransform = FTransform(FQuat::Identity, FVector::ZeroVector, StackRing.Part->GetVisualScaleM());
	FCosmVesselPartInstance& RadialRing = Radial->Parts.AddDefaulted_GetRef();
	RadialRing.Part = MakePart(Radial, TEXT("decoupler_radial"), 20.0, true);
	RadialRing.Stage = 0;
	RadialRing.RelTransform = FTransform(FQuat::Identity, FVector(250.0, 0.0, 0.0), RadialRing.Part->GetVisualScaleM());

	const FCosmDecouplerLink StackLink = CosmVesselAssembler::BuildDecouplerLinks(*Stack)[0];
	const FCosmDecouplerLink RadialLink = CosmVesselAssembler::BuildDecouplerLinks(*Radial)[0];
	AddInfo(FString::Printf(TEXT("Stack impulse (%.2f, %.2f, %.2f), radial impulse (%.2f, %.2f, %.2f)"),
		StackLink.SeparationImpulseMps.X, StackLink.SeparationImpulseMps.Y, StackLink.SeparationImpulseMps.Z,
		RadialLink.SeparationImpulseMps.X, RadialLink.SeparationImpulseMps.Y, RadialLink.SeparationImpulseMps.Z));
	TestTrue(TEXT("A stack decoupler keeps the historical -Z push"),
		StackLink.SeparationImpulseMps.Equals(FVector(0.0, 0.0, -1.5), 1.0e-9));
	TestTrue(TEXT("A radial decoupler pushes outward along its mount offset"),
		RadialLink.SeparationImpulseMps.Equals(FVector(1.5, 0.0, 0.0), 1.0e-9));

	FCosmDecouplerLink StageLink;
	if (TestTrue(TEXT("The staging path resolves the radial link"),
		CosmVesselAssembler::FindStageDecouplerLink(*Radial, 0, StageLink)))
	{
		TestTrue(TEXT("FindStageDecouplerLink agrees with BuildDecouplerLinks"),
			StageLink.SeparationImpulseMps.Equals(RadialLink.SeparationImpulseMps, 1.0e-9));
	}

	// A slightly off-axis stack mount still counts as radial.
	FCosmVesselPartInstance& OffsetRing = Stack->Parts.AddDefaulted_GetRef();
	OffsetRing.Part = MakePart(Stack, TEXT("decoupler_offset"), 20.0, true);
	OffsetRing.Stage = 2;
	OffsetRing.RelTransform = FTransform(FQuat::Identity, FVector(5.0, 0.0, 0.0), OffsetRing.Part->GetVisualScaleM());
	const TArray<FCosmDecouplerLink> Links = CosmVesselAssembler::BuildDecouplerLinks(*Stack);
	const FCosmDecouplerLink* OffsetLink = Links.FindByPredicate([](const FCosmDecouplerLink& Link)
	{
		return Link.DecouplerPartId == TEXT("decoupler_offset");
	});
	TestTrue(TEXT("A 5 cm mount offset counts as radial"), OffsetLink && OffsetLink->SeparationImpulseMps.X > 1.4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSeparationConservationTest,
	"CosmFoundry.Part.SeparationConservation",
	SeparationTestFlags)

bool FCosmSeparationConservationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	AVessel* Parent = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Parent vessel"), Parent))
	{
		return false;
	}
	UVesselDefinition* Craft = NewObject<UVesselDefinition>(Parent);
	UPartDefinition* StageTank = MakePart(Craft, TEXT("stage0_tank"), 100.0);
	StageTank->Tank.CapacityKg = 1000.0;
	UPartDefinition* StageEngine = MakePart(Craft, TEXT("stage0_engine"), 50.0);
	StageEngine->Engine.MaxThrustN = 1000.0;
	UPartDefinition* Decoupler = MakePart(Craft, TEXT("decoupler"), 20.0, true);
	UPartDefinition* UpperTank = MakePart(Craft, TEXT("stage1_tank"), 200.0);
	UpperTank->Tank.CapacityKg = 500.0;
	UPartDefinition* Pod = MakePart(Craft, TEXT("pod"), 300.0);

	auto Add = [Craft](UPartDefinition* Part, int32 Stage, const FVector& OffsetM)
	{
		FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(FQuat::Identity, OffsetM * 100.0, Part->GetVisualScaleM());
	};
	Add(StageTank, 0, FVector(0.0, 0.0, 0.0));
	Add(StageEngine, 0, FVector(0.0, 0.0, -2.0));
	Add(Decoupler, 0, FVector(2.5, 0.0, 0.0));
	Add(UpperTank, 1, FVector(0.0, 0.0, 2.0));
	Add(Pod, 1, FVector(0.0, 0.0, 5.0));

	Parent->ApplyCraftDefinition(Craft);
	Parent->RestoreStageFuelState(0, {600.0, 200.0});
	const FRotator Rotation(10.0, 20.0, 0.0);
	Parent->SetActorRotation(Rotation);
	const FVector InitialVelocity(120.0, 30.0, 20.0);
	Parent->InitializeInUniverse(FVector(100.0, 150.0, 0.0), InitialVelocity, 0.0);

	const double MassBefore = Parent->GetWetMassKg();
	const double FuelBefore = Parent->GetFuelKg();
	const int32 PartsBefore = Parent->Stats.PartCount;
	const FVector VelocityBefore = Parent->GetUniverseVelMps();
	const FVector AngularBefore = Parent->GetAngularVelocityLocalRad();
	const FQuat RotationBefore = Parent->GetActorQuat();
	const FCosmInertiaTensor InertiaBefore = Parent->GetInertiaTensorLocalKgM2();
	AddInfo(FString::Printf(TEXT("Before staging: %.1f kg, %.1f kg fuel, %d parts"),
		MassBefore, FuelBefore, PartsBefore));
	TestTrue(TEXT("Fixture starts with two stages"), PartsBefore == 5);

	Parent->StageVessel();

	AVessel* Child = nullptr;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (*It != Parent)
		{
			Child = *It;
			break;
		}
	}
	if (!TestNotNull(TEXT("Staging releases one child vessel"), Child))
	{
		return false;
	}

	const double MassAfter = Parent->GetWetMassKg() + Child->GetWetMassKg();
	const double FuelAfter = Parent->GetFuelKg() + Child->GetFuelKg();
	AddInfo(FString::Printf(TEXT("After staging: parent %.1f kg + child %.1f kg = %.1f kg, fuel %.1f kg"),
		Parent->GetWetMassKg(), Child->GetWetMassKg(), MassAfter, FuelAfter));
	TestTrue(TEXT("Mass is conserved across the separation"), FMath::IsNearlyEqual(MassAfter, MassBefore, 1.0e-6));
	TestTrue(TEXT("Propellant is conserved across the separation"), FMath::IsNearlyEqual(FuelAfter, FuelBefore, 1.0e-6));
	TestEqual(TEXT("Parts are conserved across the separation"),
		Parent->Stats.PartCount + Child->Stats.PartCount, PartsBefore);
	TestEqual(TEXT("The released stage arrives intact"), Child->Stats.PartCount, 3);
	TestTrue(TEXT("The child inherits the release attitude"), Child->GetActorQuat().Equals(RotationBefore, 1.0e-9));
	// The child starts from the parent rate plus the separation torque about
	// its own centre of mass; the angular-momentum check below pins the pair.

	// A radial decoupler leaves along the mount offset, rotated by the craft.
	const FVector ExpectedImpulse = RotationBefore.RotateVector(FVector(1.5, 0.0, 0.0));
	const FVector ChildDelta = Child->GetUniverseVelMps() - VelocityBefore;
	const FVector ParentDelta = Parent->GetUniverseVelMps() - VelocityBefore;
	const double ParentMassKg = Parent->GetWetMassKg();
	const double ChildMassKg = Child->GetWetMassKg();
	AddInfo(FString::Printf(TEXT("Child delta v: (%.3f, %.3f, %.3f), parent delta v: (%.3f, %.3f, %.3f)"),
		ChildDelta.X, ChildDelta.Y, ChildDelta.Z, ParentDelta.X, ParentDelta.Y, ParentDelta.Z));
	TestTrue(TEXT("The child leaves along the radial decoupler direction"),
		ChildDelta.Equals(ExpectedImpulse, 1.0e-6));

	// The authored impulse is the child's relative gain; the parent recoils.
	const FVector ExpectedParentDelta = -ExpectedImpulse * (ChildMassKg / ParentMassKg);
	TestTrue(TEXT("The parent recoils with the equal and opposite momentum"),
		ParentDelta.Equals(ExpectedParentDelta, 1.0e-6));
	const FVector MomentumBefore = VelocityBefore * (ParentMassKg + ChildMassKg);
	const FVector MomentumAfter = Parent->GetUniverseVelMps() * ParentMassKg
		+ Child->GetUniverseVelMps() * ChildMassKg;
	AddInfo(FString::Printf(TEXT("Linear momentum before (%.2f, %.2f, %.2f), after (%.2f, %.2f, %.2f)"),
		MomentumBefore.X, MomentumBefore.Y, MomentumBefore.Z,
		MomentumAfter.X, MomentumAfter.Y, MomentumAfter.Z));
	TestTrue(TEXT("Total linear momentum is conserved"),
		MomentumAfter.Equals(MomentumBefore, 1.0e-6));

	// Angular momentum about the separated system centre of mass: body spin
	// plus the orbital term of each centre. A point impulse at the decoupler
	// must leave the total unchanged.
	auto LocalVelocity = [&RotationBefore](const AVessel& Vessel)
	{
		return RotationBefore.UnrotateVector(Vessel.GetUniverseVelMps());
	};
	const FVector ParentCoM = Parent->CenterOfMassLocalM;
	const FVector ChildCoM = Child->CenterOfMassLocalM;
	const FVector SystemCoM = (ParentCoM * ParentMassKg + ChildCoM * ChildMassKg)
		/ (ParentMassKg + ChildMassKg);
	auto AngularMomentum = [&LocalVelocity, &SystemCoM](const AVessel& Vessel, const FVector& CoM, double MassKg)
	{
		return Vessel.GetInertiaTensorLocalKgM2().Multiply(Vessel.GetAngularVelocityLocalRad())
			+ FVector::CrossProduct(CoM - SystemCoM, LocalVelocity(Vessel) * MassKg);
	};
	const FVector AngularAfter = AngularMomentum(*Parent, ParentCoM, ParentMassKg)
		+ AngularMomentum(*Child, ChildCoM, ChildMassKg);
	const FVector AngularMomentumBefore = InertiaBefore.Multiply(AngularBefore);
	AddInfo(FString::Printf(TEXT("Angular momentum before (%.3f, %.3f, %.3f), after (%.4f, %.4f, %.4f)"),
		AngularMomentumBefore.X, AngularMomentumBefore.Y, AngularMomentumBefore.Z,
		AngularAfter.X, AngularAfter.Y, AngularAfter.Z));
	TestTrue(TEXT("Total angular momentum about the system centre is conserved"),
		AngularAfter.Equals(AngularMomentumBefore, 1.0e-3));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS