// Structural topology regression (handoff 2026-12-13, S4).
//
// The vessel definition stores transforms only. This suite pins the inferred
// contact graph that fracture, joint loads and any future subtree release rely
// on: one root per connected stack, every part reachable, and a subtree cut that
// takes exactly the branch above a failed joint.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmStructure.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselTypes.h"

namespace
{
	constexpr EAutomationTestFlags StructureTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	struct FStackPart
	{
		FName Id;
		double ZCm = 0.0;
		double SizeZM = 2.0;
		double RadiusM = 1.0;
		double DryMassKg = 100.0;
		bool bCommand = false;
	};

	UPartDefinition* MakePart(UObject* Outer, const FStackPart& Spec)
	{
		UPartDefinition* Part = NewObject<UPartDefinition>(Outer);
		Part->PartId = Spec.Id;
		Part->DisplayName = FText::FromName(Spec.Id);
		Part->Physics.DryMassKg = Spec.DryMassKg;
		Part->Physics.SizeM = FVector(Spec.RadiusM * 2.0, Spec.RadiusM * 2.0, Spec.SizeZM);
		Part->Visual.Shape = ECosmPartShape::Cylinder;
		Part->Visual.MeshScaleM = Part->Physics.SizeM;
		Part->bIsCommand = Spec.bCommand;
		return Part;
	}

	void AddStackPart(UVesselDefinition& Definition, UObject* Outer, const FStackPart& Spec, int32 Stage)
	{
		FCosmVesselPartInstance& Instance = Definition.Parts.AddDefaulted_GetRef();
		Instance.Part = MakePart(Outer, Spec);
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(FQuat::Identity, FVector(0.0, 0.0, Spec.ZCm), FVector::OneVector);
	}

	/**
	 * Three parts bolted end to end: pod on top, tank in the middle, engine at
	 * the bottom. Each cap meets the next exactly, which is what welding looks
	 * like to the contact search.
	 */
	UVesselDefinition* MakeStack(UObject* Outer)
	{
		UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
		AddStackPart(*Definition, Outer, { TEXT("pod"), 200.0, 2.0, 1.0, 900.0, true }, 1);
		AddStackPart(*Definition, Outer, { TEXT("tank"), 0.0, 2.0, 1.2, 400.0, false }, 1);
		AddStackPart(*Definition, Outer, { TEXT("engine"), -150.0, 1.0, 0.7, 200.0, false }, 1);
		return Definition;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmConservationTest,
	"CosmFoundry.Vessel.FractureConservation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmConservationTest::RunTest(const FString& Parameters)
{
	// Splitting a hull must keep its mass and momentum: the survivor plus every piece
	// has to add up to what was there before the cut.
	CosmStructure::FCosmMomentumSum Before;
	Before.AddPiece(1000.0, FVector(0.0, 0.0, 100.0));
	Before.AddPiece(500.0, FVector(0.0, 0.0, 100.0));

	CosmStructure::FCosmMomentumSum Same;
	Same.AddPiece(1200.0, FVector(0.0, 0.0, 100.0));
	Same.AddPiece(300.0, FVector(0.0, 0.0, 100.0));
	const CosmStructure::FCosmConservationError Exact =
		CosmStructure::CompareConservation(Before, Same);
	TestTrue(TEXT("Same pieces keep the mass"), Exact.bMassOk);
	TestTrue(TEXT("Same pieces keep the momentum"), Exact.bMomentumOk);
	TestEqual(TEXT("Mass error is zero"), Exact.MassFraction, 0.0, 1.e-9);

	CosmStructure::FCosmMomentumSum Missing;
	Missing.AddPiece(1200.0, FVector(0.0, 0.0, 100.0));
	const CosmStructure::FCosmConservationError Dropped =
		CosmStructure::CompareConservation(Before, Missing);
	TestFalse(TEXT("A missing piece is caught"), Dropped.bMassOk);

	CosmStructure::FCosmMomentumSum Slower;
	Slower.AddPiece(1500.0, FVector(0.0, 0.0, 50.0));
	const CosmStructure::FCosmConservationError Changed =
		CosmStructure::CompareConservation(Before, Slower);
	TestTrue(TEXT("Mass still adds up"), Changed.bMassOk);
	TestFalse(TEXT("A velocity change is caught"), Changed.bMomentumOk);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSurvivorCapsTest,
	"CosmFoundry.Vessel.SurvivorCapabilities",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmSurvivorCapsTest::RunTest(const FString& Parameters)
{
	// What is left after a crash decides what the hull can do. A pod with no engine can
	// still be flown, a stack with no command module cannot, and released stages do not
	// count towards either.
	auto MakePart = [](bool bCommand, double ThrustN, double RcsN) {
		UPartDefinition* Part = NewObject<UPartDefinition>(GetTransientPackage());
		Part->bIsCommand = bCommand;
		Part->Engine.MaxThrustN = ThrustN;
		Part->RcsThrustN = RcsN;
		return Part;
	};
	auto MakeInstance = [](UPartDefinition* Part, int32 Stage) {
		FCosmVesselPartInstance Instance;
		Instance.Part = Part;
		Instance.Stage = Stage;
		return Instance;
	};

	TArray<FCosmVesselPartInstance> PodOnly;
	PodOnly.Add(MakeInstance(MakePart(true, 0.0, 0.0), 0));
	const CosmStructure::FCosmSurvivorCapabilities Pod =
		CosmStructure::EvaluateSurvivorCapabilities(PodOnly, 0);
	TestTrue(TEXT("A pod alone can still be flown"), Pod.CanFly());
	TestFalse(TEXT("A pod alone cannot steer without RCS or thrust"), Pod.CanSteer());

	TArray<FCosmVesselPartInstance> PodWithRcs;
	PodWithRcs.Add(MakeInstance(MakePart(true, 0.0, 500.0), 0));
	const CosmStructure::FCosmSurvivorCapabilities PodRcs =
		CosmStructure::EvaluateSurvivorCapabilities(PodWithRcs, 0);
	TestTrue(TEXT("RCS gives the pod control"), PodRcs.CanSteer());

	TArray<FCosmVesselPartInstance> NoCommand;
	NoCommand.Add(MakeInstance(MakePart(false, 160000.0, 500.0), 0));
	const CosmStructure::FCosmSurvivorCapabilities Headless =
		CosmStructure::EvaluateSurvivorCapabilities(NoCommand, 0);
	TestFalse(TEXT("No command module means no control"), Headless.CanFly());
	TestTrue(TEXT("But the engine is still counted"), Headless.EngineParts == 1);

	// A released stage is gone: its engine must not count.
	TArray<FCosmVesselPartInstance> WithReleasedStage;
	WithReleasedStage.Add(MakeInstance(MakePart(true, 0.0, 0.0), 1));
	WithReleasedStage.Add(MakeInstance(MakePart(false, 160000.0, 0.0), 0));
	const CosmStructure::FCosmSurvivorCapabilities Cut =
		CosmStructure::EvaluateSurvivorCapabilities(WithReleasedStage, 1);
	TestFalse(TEXT("A released engine no longer counts"), Cut.bHasThrust);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSectionLoadTest,
	"CosmFoundry.Vessel.SectionLoads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmSectionLoadTest::RunTest(const FString& Parameters)
{
	{
		const double Mass[] = { 1.0, 3.0 };
		const int32 Parents[] = { INDEX_NONE, 0 };
		const FVector Centers[] = { FVector::ZeroVector, FVector(1,0,0) };
		const FVector Gravity(1.2, -0.4, -2.3);
		const FVector Acc[] = { Gravity, Gravity };
		const FVector Force[] = { Gravity, Gravity * 3.0 };
		const FVector Couple[] = { FVector::ZeroVector, FVector(0,0,15) };
		CosmStructure::FCosmSectionLoadInput Input;
		Input.MassKg = Mass;
		Input.ParentIndex = Parents;
		Input.CenterLocalM = Centers;
		Input.AccelerationMps2 = Acc;
		Input.ExternalForceN = Force;
		Input.ExternalTorqueNm = Couple;
		TArray<CosmStructure::FCosmSectionLoad> Loads;
		CosmStructure::ComputeSectionLoads(Input, Loads);
		if (!TestEqual(TEXT("One free-falling section"), Loads.Num(), 1)) { return false; }
		TestEqual(TEXT("Uniform gravity creates no internal force"), Loads[0].ForceMagnitudeN, 0.0, 1.e-8);
		TestEqual(TEXT("Reaction opposes applied couple"), Loads[0].TorsionNm, -15.0, 1.e-8);
	}
	// Two cases the handoff asks for: a body falling freely under uniform gravity must
	// carry no internal load, and a cantilever tip load must produce F*L bending.
	const FVector Gravity(0.0, 0.0, -9.81);

	// Free fall: every part accelerates at g with no external force, so nothing is left
	// for the joints to supply.
	{
		const double Mass[2] = { 1000.0, 500.0 };
		const FVector Center[2] = { FVector(0.0, 0.0, 0.0), FVector(0.0, 0.0, 2.0) };
		// Gravity is an external force in this model, so free fall is m*g against a = g.
		const FVector External[2] = { Mass[0] * Gravity, Mass[1] * Gravity };
		const FVector ExternalTorque[2] = { FVector::ZeroVector, FVector::ZeroVector };
		const int32 Parent[2] = { INDEX_NONE, 0 };
		const FVector Joint[2] = { FVector::ZeroVector, FVector(0.0, 0.0, 1.0) };
		const FVector Axis[2] = { FVector::UpVector, FVector::UpVector };
		const FVector Accel[2] = { Gravity, Gravity };
		CosmStructure::FCosmSectionLoadInput Input;
		Input.MassKg = Mass;
		Input.CenterLocalM = Center;
		Input.ExternalForceN = External;
		Input.ExternalTorqueNm = ExternalTorque;
		Input.ParentIndex = Parent;
		Input.JointPointLocalM = Joint;
		Input.JointAxisLocal = Axis;
		Input.AccelerationMps2 = Accel;
		TArray<CosmStructure::FCosmSectionLoad> Loads;
		CosmStructure::ComputeSectionLoads(Input, Loads);
		TestEqual(TEXT("One joint for two parts"), Loads.Num(), 1);
		if (Loads.Num() == 1)
		{
			TestEqual(TEXT("Free fall carries no axial load"), Loads[0].AxialN, 0.0, 1.e-6);
			TestEqual(TEXT("Free fall carries no shear"), Loads[0].ShearN, 0.0, 1.e-6);
			TestEqual(TEXT("Free fall carries no bending"), Loads[0].BendingNm, 0.0, 1.e-6);
		}
	}

	// Cantilever: the upper part is held at the joint, gravity acts down, and a 1 kN
	// side load pushes its centre 2 m above the joint. Bending must be 2000 N*m and the
	// shear must be the applied side load.
	{
		const double Mass[2] = { 1000.0, 500.0 };
		const FVector Center[2] = { FVector(0.0, 0.0, 0.0), FVector(0.0, 0.0, 2.0) };
		const FVector External[2] = { FVector::ZeroVector, FVector(1000.0, 0.0, 0.0) };
		const FVector ExternalTorque[2] = { FVector::ZeroVector, FVector::ZeroVector };
		const int32 Parent[2] = { INDEX_NONE, 0 };
		const FVector Joint[2] = { FVector::ZeroVector, FVector(0.0, 0.0, 0.0) };
		const FVector Axis[2] = { FVector::UpVector, FVector::UpVector };
		// Static: no acceleration, so the joint carries gravity plus the applied load.
		const FVector Accel[2] = { FVector::ZeroVector, FVector::ZeroVector };
		CosmStructure::FCosmSectionLoadInput Input;
		Input.MassKg = Mass;
		Input.CenterLocalM = Center;
		Input.ExternalForceN = External;
		Input.ExternalTorqueNm = ExternalTorque;
		Input.ParentIndex = Parent;
		Input.JointPointLocalM = Joint;
		Input.JointAxisLocal = Axis;
		Input.AccelerationMps2 = Accel;
		TArray<CosmStructure::FCosmSectionLoad> Loads;
		CosmStructure::ComputeSectionLoads(Input, Loads);
		TestEqual(TEXT("One joint for two parts"), Loads.Num(), 1);
		if (Loads.Num() == 1)
		{
			// No gravity in the acceleration input, so the demand is minus the side load:
			// 1000 N of shear and 1000 N * 2 m of bending at the joint.
			TestEqual(TEXT("Cantilever shear equals the applied load"), Loads[0].ShearN, 1000.0, 1.e-6);
			TestEqual(TEXT("Cantilever bending equals F times the lever arm"), Loads[0].BendingNm, 2000.0, 1.e-6);
			TestEqual(TEXT("A side load puts no tension on the joint"), Loads[0].AxialN, 0.0, 1.e-6);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPartForceSumTest,
	"CosmFoundry.Vessel.PartForceSum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmPartForceSumTest::RunTest(const FString& Parameters)
{
	// Symmetric thrust about the centre must produce no moment, and an engine mounted
	// off-centre must produce exactly F times its lever arm. This is the arithmetic the
	// structural pass will lean on, so it is tested on its own.
	TArray<CosmStructure::FCosmPartForceRecord> Records;
	CosmStructure::FCosmPartForceRecord Left;
	Left.PartIndex = 0;
	Left.Source = CosmStructure::ECosmLoadSource::Engine;
	Left.PointLocalM = FVector(-2.0, 0.0, 0.0);
	Left.ForceLocalN = FVector(0.0, 0.0, 40000.0);
	Left.MassKg = 1000.0;
	CosmStructure::FCosmPartForceRecord Right = Left;
	Right.PartIndex = 1;
	Right.PointLocalM = FVector(2.0, 0.0, 0.0);
	Records.Add(Left);
	Records.Add(Right);

	const CosmStructure::FCosmPartLoadSum Balanced =
		CosmStructure::SumPartForces(Records, FVector::ZeroVector);
	TestEqual(TEXT("Symmetric thrust adds up"), Balanced.ForceN.Z, 80000.0, 1.e-6);
	TestEqual(TEXT("Symmetric thrust leaves no moment"), Balanced.TorqueNm.Size(), 0.0, 1.e-6);

	// One engine only: moment about the origin is r x F, here 2 m along X with 40 kN up.
	const CosmStructure::FCosmPartLoadSum Single =
		CosmStructure::SumPartForces(MakeArrayView(&Right, 1), FVector::ZeroVector);
	TestEqual(TEXT("Off-centre thrust keeps its lever arm"), Single.TorqueNm.Y, -80000.0, 1.e-6);

	// A pure couple contributes no force.
	CosmStructure::FCosmPartForceRecord Wheel;
	Wheel.TorqueLocalNm = FVector(0.0, 0.0, 500.0);
	const CosmStructure::FCosmPartLoadSum Coupled =
		CosmStructure::SumPartForces(MakeArrayView(&Wheel, 1), FVector::ZeroVector);
	TestEqual(TEXT("A pure couple adds no force"), Coupled.ForceN.Size(), 0.0, 1.e-9);
	TestEqual(TEXT("A pure couple carries through"), Coupled.TorqueNm.Z, 500.0, 1.e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmForceLedgerTest,
	"CosmFoundry.Vessel.ForceLedger",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmForceLedgerTest::RunTest(const FString& Parameters)
{
	using CosmStructure::ECosmLoadSource;
	CosmStructure::FCosmForceLedger Ledger;
	const FGuid LeftId = FGuid::NewGuid();
	const FGuid RightId = FGuid::NewGuid();
	const FVector CenterOfMass(0.0, 0.0, 0.5);
	// Two engines above the centre of mass, symmetric left/right: forces add,
	// moments cancel. Their shared point is 0.5 m below the centre of mass.
	Ledger.Add(0, LeftId, ECosmLoadSource::Engine, FVector(-2.0, 0.0, 0.0),
		FVector(0.0, 0.0, 40000.0), FVector::ZeroVector, 1000.0, FVector(-2.0, 0.0, 0.5), 12.5);
	Ledger.Add(1, RightId, ECosmLoadSource::Engine, FVector(2.0, 0.0, 0.0),
		FVector(0.0, 0.0, 40000.0), FVector::ZeroVector, 1000.0, FVector(2.0, 0.0, 0.5));
	// Hull-level gravity and a pure control couple carry no part mass.
	Ledger.Add(INDEX_NONE, FGuid(), ECosmLoadSource::Gravity, CenterOfMass,
		FVector(0.0, 0.0, -9810.0), FVector::ZeroVector, 0.0, CenterOfMass);
	Ledger.Add(INDEX_NONE, FGuid(), ECosmLoadSource::Control, CenterOfMass,
		FVector::ZeroVector, FVector(0.0, 120.0, 0.0), 0.0, CenterOfMass);

	TestEqual(TEXT("Ledger keeps every row"), Ledger.Rows.Num(), 4);
	const CosmStructure::FCosmPartLoadSum Sum = Ledger.SumAbout(CenterOfMass);
	TestEqual(TEXT("Symmetric thrust and gravity add linearly"), Sum.ForceN.Z, 70190.0, 1.0e-9);
	TestEqual(TEXT("Symmetric thrust adds no horizontal force"), Sum.ForceN.X, 0.0, 1.0e-9);
	TestEqual(TEXT("Symmetric thrust about the centre of mass has no moment"), Sum.TorqueNm.Size(), 120.0, 1.0e-9);
	TestTrue(TEXT("Pure couple carries through unchanged"),
		Sum.TorqueNm.Equals(FVector(0.0, 120.0, 0.0), 1.0e-9));

	// An eccentric single engine has a 0.5 m arm to the centre of mass.
	Ledger.Rows.RemoveAt(1);
	const CosmStructure::FCosmPartLoadSum Eccentric = Ledger.SumAbout(CenterOfMass);
	// r = (-2, 0, -0.5), F = (0, 0, 40000) -> r x F = (0, 80000, 0).
	TestTrue(TEXT("Eccentric thrust produces r cross F plus the control couple"),
		Eccentric.TorqueNm.Equals(FVector(0.0, 80120.0, 0.0), 1.0e-9));
	TestEqual(TEXT("Part rows keep their instance identity"), Ledger.Rows[0].InstanceId, LeftId);
	TestEqual(TEXT("Propellant flow stays on the part that produced it"), Ledger.Rows[0].MassFlowKgPerSec, 12.5, 1.0e-12);
	TestEqual(TEXT("Hull rows carry no part index"), Ledger.Rows[1].PartIndex, INDEX_NONE);
	TestEqual(TEXT("Hull rows do not inflate part mass"), Eccentric.MassKg, 1000.0, 1.0e-9);

	Ledger.Reset();
	TestTrue(TEXT("Reset empties the ledger"), Ledger.Rows.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmJointUtilizationTest,
	"CosmFoundry.Vessel.JointUtilization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmJointUtilizationTest::RunTest(const FString& Parameters)
{
	// Each mode is judged against its own rating; the worst mode is the joint
	// utilization. Bending and torsion share the equivalent force times the arm.
	const CosmStructure::FCosmJointCapacity Capacity = CosmStructure::JointCapacityN(1.0e6, 1.0);
	TestEqual(TEXT("Axial rating is the equivalent force"), Capacity.AxialN, 1.0e6, 1.0e-9);
	TestEqual(TEXT("Bending rating is force times arm"), Capacity.BendingNm, 1.0e6, 1.0e-9);
	TestEqual(TEXT("Torsion rating shares the same arm"), Capacity.TorsionNm, 1.0e6, 1.0e-9);

	CosmStructure::FCosmSectionLoad Load;
	Load.ChildPartIndex = 1;
	Load.AxialN = 0.5e6;
	Load.ShearN = -1.5e6;
	Load.BendingNm = 2.0e6;
	Load.TorsionNm = 0.25e6;
	const CosmStructure::FCosmJointUtilization Mixed = CosmStructure::EvaluateJointUtilization(Load, Capacity);
	AddInfo(FString::Printf(TEXT("Joint utilization: axial %.2f shear %.2f bending %.2f torsion %.2f max %.2f"),
		Mixed.Axial, Mixed.Shear, Mixed.Bending, Mixed.Torsion, Mixed.Max));
	TestEqual(TEXT("Axial utilization"), Mixed.Axial, 0.5, 1.0e-9);
	TestEqual(TEXT("Shear uses its magnitude"), Mixed.Shear, 1.5, 1.0e-9);
	TestEqual(TEXT("Bending utilization"), Mixed.Bending, 2.0, 1.0e-9);
	TestEqual(TEXT("Torsion uses its magnitude"), Mixed.Torsion, 0.25, 1.0e-9);
	TestEqual(TEXT("The worst mode governs, not their sum"), Mixed.Max, 2.0, 1.0e-9);
	TestTrue(TEXT("A joint above rating reports overloaded"), Mixed.IsOverloaded());

	CosmStructure::FCosmSectionLoad Slack;
	Slack.AxialN = 1.0e6;
	Slack.ShearN = 1.0e6;
	Slack.BendingNm = 1.0e6;
	Slack.TorsionNm = 1.0e6;
	const CosmStructure::FCosmJointUtilization AtLimit = CosmStructure::EvaluateJointUtilization(Slack, Capacity);
	TestTrue(TEXT("Exactly at every rating is overloaded"), AtLimit.IsOverloaded());
	TestFalse(TEXT("Below every rating is not overloaded"),
		CosmStructure::EvaluateJointUtilization(CosmStructure::FCosmSectionLoad(), Capacity).IsOverloaded());

	// Unrated joints do not divide by zero and never fail by themselves.
	const CosmStructure::FCosmJointUtilization Unrated =
		CosmStructure::EvaluateJointUtilization(Load, CosmStructure::FCosmJointCapacity());
	TestEqual(TEXT("An unrated joint reports zero utilization"), Unrated.Max, 0.0);

	// Root joints carry no load: FindFailedPrimaryJoints ignores stray entries.
	UVesselDefinition* Definition = MakeStack(GetTransientPackage());
	const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Definition);
	TArray<CosmStructure::FCosmSectionLoad> Loads;
	for (int32 Child = 0; Child < 3; ++Child)
	{
		CosmStructure::FCosmSectionLoad Entry;
		Entry.ChildPartIndex = Child;
		Entry.AxialN = Child == 2 ? 2.0e6 : 0.2e6;
		Loads.Add(Entry);
	}
	TArray<CosmStructure::FCosmJointCapacity> CapacityByChild;
	CapacityByChild.Init(CosmStructure::JointCapacityN(1.0e6), 3);
	TArray<int32> Failed;
	CosmStructure::FindFailedPrimaryJoints(Loads, Graph, CapacityByChild, 1.0, Failed);
	TestEqual(TEXT("Only the overloaded non-root joint fails"), Failed.Num(), 1);
	if (Failed.Num() == 1)
	{
		TestEqual(TEXT("The failing joint is the loaded engine mount"), Failed[0], 2);
	}
	// Two overloaded siblings fail together so a single cut cannot hide one.
	Loads[1].AxialN = 1.5e6;
	CosmStructure::FindFailedPrimaryJoints(Loads, Graph, CapacityByChild, 1.0, Failed);
	TestEqual(TEXT("Simultaneous joint failures are all reported"), Failed.Num(), 2);
	if (Failed.Num() == 2)
	{
		TestTrue(TEXT("Failed children are sorted by index"), Failed[0] == 1 && Failed[1] == 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVesselBraceLoadSharingTest,
	"CosmFoundry.Vessel.BraceLoadSharing",
	StructureTestFlags)
bool FCosmVesselBraceLoadSharingTest::RunTest(const FString& Parameters)
{
	UVesselDefinition* Definition = MakeStack(GetTransientPackage());
	CosmStructure::MaterializeLegacy(*Definition);
	// Add a brace from the pod to the engine, spanning both primary joints.
	Definition->Parts[2].Links.Braces.Add(Definition->Parts[0].Links.InstanceId);
	const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Definition, 5.0, 0);
	TestEqual(TEXT("Two primary joints plus one brace edge"), Graph.Joints.Num(), 3);
	TestTrue(TEXT("Explicit edges carry the lower endpoint rating"),
		Graph.Joints[0].StrengthN > 0.0 && Graph.Joints[1].StrengthN > 0.0);

	const double Mass[] = { 900.0, 400.0, 200.0 };
	const FVector Centers[] = { FVector(0, 0, 2.0), FVector(0, 0, 0.0), FVector(0, 0, -1.5) };
	TArray<FVector> CentersArray;
	CentersArray.Append(Centers, 3);
	TArray<FVector> Joints;
	TArray<FVector> Axes;
	for (int32 I = 0; I < 3; ++I)
	{
		Joints.Add(0.5 * (Centers[I] + (Graph.ParentOf[I] != INDEX_NONE ? Centers[Graph.ParentOf[I]] : Centers[I])));
		Axes.Add(FVector::UpVector);
	}
	TArray<double> MassArray; MassArray.Append(Mass, 3);
	TArray<FVector> ZeroForces; ZeroForces.Init(FVector::ZeroVector, 3);
	TArray<FVector> Acceleration; Acceleration.Init(FVector(0, 0, 10.0), 3);
	CosmStructure::FCosmSectionLoadInput Input;
	Input.MassKg = MassArray;
	Input.CenterLocalM = CentersArray;
	Input.ExternalForceN = ZeroForces;
	Input.ExternalTorqueNm = ZeroForces;
	Input.ParentIndex = Graph.ParentOf;
	Input.JointPointLocalM = Joints;
	Input.JointAxisLocal = Axes;
	Input.AccelerationMps2 = Acceleration;

	TArray<CosmStructure::FCosmSectionLoad> TreeLoads;
	CosmStructure::ComputeSectionLoads(Input, TreeLoads);
	const CosmStructure::FCosmSectionLoad* TreeRoot = TreeLoads.FindByPredicate(
		[](const CosmStructure::FCosmSectionLoad& L) { return L.ChildPartIndex == 1; });
	if (!TestNotNull(TEXT("Tree passes the tank joint load to the root"), TreeRoot)) { return true; }
	const double TreeRootAxial = TreeRoot->AxialN;
	TestTrue(TEXT("Tree root joint carries the whole tank and engine demand"),
		FMath::IsNearlyEqual(TreeRootAxial, 6000.0, 1.0));

	TArray<CosmStructure::FCosmEdgeLoad> Edges;
	CosmStructure::ComputeSectionLoadsWithBraces(Input, Graph, Edges);
	TestEqual(TEXT("Every graph edge reports a load"), Edges.Num(), 3);
	const CosmStructure::FCosmEdgeLoad* Brace = Edges.FindByPredicate(
		[](const CosmStructure::FCosmEdgeLoad& E) { return E.bBrace; });
	const CosmStructure::FCosmEdgeLoad* PodTank = Edges.FindByPredicate(
		[](const CosmStructure::FCosmEdgeLoad& E) { return !E.bBrace && E.ChildPartIndex == 1; });
	const CosmStructure::FCosmEdgeLoad* TankEngine = Edges.FindByPredicate(
		[](const CosmStructure::FCosmEdgeLoad& E) { return !E.bBrace && E.ChildPartIndex == 2; });
	if (!TestNotNull(TEXT("Brace edge present"), Brace) || !TestNotNull(TEXT("Pod-tank edge present"), PodTank)
		|| !TestNotNull(TEXT("Tank-engine edge present"), TankEngine)) { return true; }
	AddInfo(FString::Printf(TEXT("Brace sharing: tree root %.1f N, shared root %.1f N, brace %.1f N, engine joint %.1f N"),
		TreeRootAxial, PodTank->Load.AxialN, Brace->Load.AxialN, TankEngine->Load.AxialN));
	TestTrue(TEXT("Brace carries a share of the load"), Brace->Load.AxialN > 100.0);
	TestTrue(TEXT("Primary root joint load drops when the brace shares it"),
		PodTank->Load.AxialN > 0.0 && PodTank->Load.AxialN < TreeRootAxial - 100.0);
	TestTrue(TEXT("Primary root joint plus brace equals the cut demand"),
		FMath::IsNearlyEqual(PodTank->Load.AxialN + Brace->Load.AxialN, TreeRootAxial, 5.0));
	TestTrue(TEXT("Engine joint plus brace carries the engine demand"),
		FMath::IsNearlyEqual(TankEngine->Load.AxialN + Brace->Load.AxialN, 2000.0, 5.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmAppliedLoadsSnapshotTest,
	"CosmFoundry.Vessel.AppliedLoadsSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmAppliedLoadsSnapshotTest::RunTest(const FString& Parameters)
{
	// Failure handling cuts the throttle before it reads the load, so the load has to
	// come from the step that produced it. This models that sequence: capture at sixty
	// percent, cut the throttle, then compare against a recomputation from it.
	constexpr double MaxThrustN = 160000.0;
	constexpr double MassKg = 9320.0;
	const double AppliedN = MaxThrustN * 0.6;
	const CosmStructure::FCosmAppliedStepLoads Snapshot =
		CosmStructure::CaptureAppliedStepLoads(AppliedN, FVector(0.0, 0.0, 1200.0), MassKg, 42.0);

	const double ThrottleAfterCut = 0.0;
	const double RecomputedAccel = MaxThrustN * ThrottleAfterCut / MassKg;
	const double SnapshotAccel = Snapshot.AccelLocalMps2().Z;
	const double ExpectedAccel = AppliedN / MassKg;

	TestTrue(TEXT("Snapshot keeps the thrust the step applied"),
		Snapshot.bValid && Snapshot.ThrustN == AppliedN);
	TestEqual(TEXT("Acceleration matches the applied thrust"), SnapshotAccel, ExpectedAccel, 1.e-9);
	TestNotEqual(TEXT("Recomputing from the cut throttle would report nothing"),
		RecomputedAccel, SnapshotAccel);
	TestEqual(TEXT("Torque is carried through"), Snapshot.TorqueLocalNm.Z, 1200.0, 1.e-9);

	// A step with no thrust must not invent a load, and mass is clamped away from zero.
	const CosmStructure::FCosmAppliedStepLoads Idle =
		CosmStructure::CaptureAppliedStepLoads(0.0, FVector::ZeroVector, 0.0, 43.0);
	TestEqual(TEXT("No thrust means no acceleration"), Idle.AccelLocalMps2().Size(), 0.0, 1.e-12);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmExplicitLinksTest, "CosmFoundry.Vessel.StructureExplicitLinks", StructureTestFlags)
bool FCosmExplicitLinksTest::RunTest(const FString& Parameters)
{
	auto* Craft = MakeStack(GetTransientPackage());
	auto& Parts = Craft->Parts;
	CosmStructure::MaterializeLegacy(*Craft);
	const FGuid Pod = Parts[0].Links.InstanceId;
	const FGuid Tank = Parts[1].Links.InstanceId;
	const FGuid End = Parts[2].Links.InstanceId;
	TestTrue(TEXT("Migrated identity"), Pod.IsValid() && Tank.IsValid() && End.IsValid());
	Parts[2].Part = Parts[1].Part;
	Parts[2].RelTransform.SetLocation(FVector(200000,0,0));
	CosmStructure::MaterializeLegacy(*Craft);
	TestTrue(TEXT("Repeated types have distinct stable instances"), End != Tank && Parts[2].Links.InstanceId == End);
	TestEqual(TEXT("Changing the visual placement cannot drop a mount"), CosmStructure::BuildGraph(*Craft).ParentOf[2], 1);
	Parts[0].Links.Braces.Add(End);
	Parts[2].Stage = 0;
	TestEqual(TEXT("Released stage leaves no active joint or support"), CosmStructure::BuildGraph(*Craft, 5.0, 1).Joints.Num(), 1);
	Parts[2].Stage = 1;
	TestEqual(TEXT("Redundant brace recorded"), CosmStructure::BuildGraph(*Craft).Joints.Num(), 3);
	TestTrue(TEXT("Brace retains branch after primary failure"), CosmStructure::RerouteAfterCut(*Craft, 1, 0));
	const auto Rewired = CosmStructure::BuildGraph(*Craft);
	TestEqual(TEXT("Former brace is now load bearing"), Rewired.ParentOf[2], 0);
	TestEqual(TEXT("Branch remains intact"), Rewired.ParentOf[1], 2);
	TestFalse(TEXT("No second alternate support"), CosmStructure::RerouteAfterCut(*Craft, 2, 0));
	int32 MinStage = INDEX_NONE;
	auto* Child = CosmVesselAssembler::BuildSubVesselDefinition(*Craft, {2,1}, Craft, MinStage);
	if (!TestNotNull(TEXT("Child definition"), Child)) { return false; }
	TestTrue(TEXT("Child drops outside links and retains identities"), !Child->Parts[0].Links.ParentId.IsValid()
		&& Child->Parts[1].Links.ParentId == End && Child->Parts[1].Links.InstanceId == Tank);
	Parts[2].Links.ParentId.Invalidate();
	Parts[2].RelTransform = Parts[0].RelTransform;
	TestEqual(TEXT("Nearby broken parts stay detached"), CosmStructure::BuildGraph(*Craft).Roots.Num(), 2);
	Parts[2].Links.ParentId = Tank;
	TestFalse(TEXT("Parent cycle rejected"), CosmStructure::ValidateLinks(*Craft));
	Parts[2].Links.ParentId = Pod;
	Parts[2].Links.Braces.Add(FGuid::NewGuid());
	TestFalse(TEXT("Missing brace endpoint rejected"), CosmStructure::ValidateLinks(*Craft));
	Parts[2].Links.Braces.Reset();
	Parts[2].Links.InstanceId = Tank;
	TestFalse(TEXT("Duplicate identity rejected"), CosmStructure::ValidateLinks(*Craft));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmStructureGraphTest,
	"CosmFoundry.Vessel.StructureGraph",
	StructureTestFlags)

bool FCosmStructureGraphTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UVesselDefinition* Definition = MakeStack(GetTransientPackage());
	const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Definition);

	TestEqual(TEXT("One node per part"), Graph.NumParts(), 3);
	TestTrue(TEXT("Graph is a forest"), Graph.IsForest());
	TestEqual(TEXT("A bolted stack has one root"), Graph.Roots.Num(), 1);
	TestEqual(TEXT("Root is the command part"), Graph.Roots[0], 0);
	TestEqual(TEXT("Two joints for three parts"), Graph.Joints.Num(), 2);
	TestEqual(TEXT("Tank hangs off the pod"), Graph.ParentOf[1], 0);
	TestEqual(TEXT("Engine hangs off the tank"), Graph.ParentOf[2], 1);

	TArray<int32> Subtree;
	TestEqual(TEXT("Whole stack is below the pod"), Graph.Subtree(0, Subtree), 3);
	TestEqual(TEXT("Subtree of the tank holds two parts"), Graph.Subtree(1, Subtree), 2);
	TestEqual(TEXT("Subtree is emitted root first"), Subtree[0], 1);
	TestEqual(TEXT("Engine is the only leaf"), Graph.Subtree(2, Subtree), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmStructureDisconnectedTest,
	"CosmFoundry.Vessel.StructureDisconnected",
	StructureTestFlags)

bool FCosmStructureDisconnectedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UObject* Outer = GetTransientPackage();
	UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
	AddStackPart(*Definition, Outer, { TEXT("pod"), 200.0, 2.0, 1.0, 900.0, true }, 1);
	AddStackPart(*Definition, Outer, { TEXT("tank"), 0.0, 2.0, 1.2, 400.0, false }, 1);
	// A separate piece floating 50 m away: still part of the definition, but not
	// bolted to anything, so it becomes its own tree instead of a bogus child.
	AddStackPart(*Definition, Outer, { TEXT("floating"), 5000.0, 1.0, 0.5, 50.0, false }, 0);

	const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Definition);
	TestEqual(TEXT("Two disconnected pieces give two roots"), Graph.Roots.Num(), 2);
	TestEqual(TEXT("The floating part has no parent"), Graph.ParentOf[2], INDEX_NONE);
	TestTrue(TEXT("Disconnected parts are still a forest"), Graph.IsForest());

	TArray<int32> Subtree;
	TestEqual(TEXT("The stack is unaffected"), Graph.Subtree(0, Subtree), 2);
	TestEqual(TEXT("The floating part is its own subtree"), Graph.Subtree(2, Subtree), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmStructureDemoRocketTest,
	"CosmFoundry.Vessel.StructureDemoRocket",
	StructureTestFlags)

bool FCosmStructureDemoRocketTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UVesselDefinition* Definition = CosmVesselAssembler::CreateDemoRocket(GetTransientPackage());
	if (!TestNotNull(TEXT("The demo rocket builds"), Definition))
	{
		return true;
	}
	const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Definition);
	AddInfo(FString::Printf(TEXT("demo rocket: %d parts, %d roots, %d joints"),
		Graph.NumParts(), Graph.Roots.Num(), Graph.Joints.Num()));
	TArray<int32> Subtree;
	for (const int32 Root : Graph.Roots)
	{
		AddInfo(FString::Printf(TEXT("root %d (%s) carries %d part(s)"),
			Root, *Definition->Parts[Root].Part->PartId.ToString(), Graph.Subtree(Root, Subtree)));
	}
	TestTrue(TEXT("The demo rocket is a forest"), Graph.IsForest());
	TestEqual(TEXT("Every part is a node"), Graph.NumParts(), Definition->Parts.Num());
	TestEqual(TEXT("The demo rocket is one bolted stack"), Graph.Roots.Num(), 1);
	int32 LandingLegs = 0;
	for (const FCosmVesselPartInstance& Instance : Definition->Parts)
	{
		if (Instance.Part && Instance.Part->bLandingLeg)
		{
			++LandingLegs;
			TestEqual(TEXT("Landing legs belong to the booster stage"), Instance.Stage, 0);
		}
	}
	TestEqual(TEXT("The demo rocket carries four landing legs"), LandingLegs, 4);
	TestEqual(TEXT("The demo rocket has sixteen parts"), Definition->Parts.Num(), 16);
	Subtree.Reset();
	TestEqual(TEXT("The root carries every part"), Graph.Subtree(Graph.Roots[0], Subtree), Definition->Parts.Num());
	TestEqual(TEXT("A part count of n gives n-1 joints"), Graph.Joints.Num(), Definition->Parts.Num() - 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmStructureJointLoadTest,
	"CosmFoundry.Vessel.StructureJointLoad",
	StructureTestFlags)

bool FCosmStructureJointLoadTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UVesselDefinition* Definition = MakeStack(GetTransientPackage());
	const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Definition);
	const TArray<double> Masses = { 900.0, 400.0, 200.0 };

	TestTrue(TEXT("Subtree mass of the whole stack"),
		FMath::IsNearlyEqual(CosmStructure::SubtreeMassKg(Graph, Masses, 0), 1500.0, 1.0e-6));
	TestTrue(TEXT("Subtree mass of the tank branch"),
		FMath::IsNearlyEqual(CosmStructure::SubtreeMassKg(Graph, Masses, 1), 600.0, 1.0e-6));
	// The joint above the tank carries the tank plus its engine at 10 m/s^2.
	TestTrue(TEXT("Joint load is subtree mass times acceleration"),
		FMath::IsNearlyEqual(CosmStructure::JointLoadN(Graph, Masses, 1, 10.0), 6000.0, 1.0e-6));
	TestTrue(TEXT("A root carries no joint load"),
		FMath::IsNearlyEqual(CosmStructure::JointLoadN(Graph, Masses, 0, 10.0), 0.0, 1.0e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmStructureJointMomentTest,
	"CosmFoundry.Vessel.StructureJointMoment",
	StructureTestFlags)

bool FCosmStructureJointMomentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UVesselDefinition* Definition = MakeStack(GetTransientPackage());
	const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Definition);
	const TArray<double> Masses = { 900.0, 400.0, 200.0 };
	// The tank joint carries the tank and its engine: 600 kg at 10 m/s^2.
	const int32 TankIndex = 1;

	CosmStructure::FCosmLoadState State;
	State.LinearAccelLocalMps2 = FVector(0.0, 0.0, 10.0);
	CosmStructure::FCosmJointLoad Load = CosmStructure::ComputeJointLoad(
		Graph, Definition->Parts, Masses, TankIndex, State);
	TestTrue(TEXT("Thrust along the stack loads the joint axially"),
		FMath::IsNearlyEqual(Load.AxialN, 6000.0, 1.0));
	TestTrue(TEXT("A purely axial push leaves no shear"),
		FMath::IsNearlyEqual(Load.ShearN, 0.0, 1.0));
	TestTrue(TEXT("A purely axial push leaves no bending"),
		FMath::IsNearlyEqual(Load.MomentNm, 0.0, 1.0));

	State.LinearAccelLocalMps2 = FVector(10.0, 0.0, 0.0);
	Load = CosmStructure::ComputeJointLoad(Graph, Definition->Parts, Masses, TankIndex, State);
	TestTrue(TEXT("Lateral acceleration shows up as shear"),
		FMath::IsNearlyEqual(Load.ShearN, 6000.0, 1.0));
	TestTrue(TEXT("Lateral acceleration leaves no axial load"),
		FMath::IsNearlyEqual(Load.AxialN, 0.0, 1.0));
	// The branch centre of mass sits 1.5 m below the joint, so the same force
	// also bends it: 6000 N x 1.5 m.
	TestTrue(TEXT("An offset branch bends the joint"),
		FMath::IsNearlyEqual(Load.MomentNm, 9000.0, 50.0));
	TestTrue(TEXT("The equivalent force includes the bending term"),
		Load.EquivalentN > Load.ShearN);

	// A vessel turning about its own axis loads the joints through inertia.
	CosmStructure::FCosmLoadState Spin;
	Spin.AngularAccelLocalRadPerSec2 = FVector(2.0, 0.0, 0.0);
	Load = CosmStructure::ComputeJointLoad(Graph, Definition->Parts, Masses, TankIndex, Spin);
	TestTrue(TEXT("Angular acceleration alone still loads the joint"), Load.MomentNm > 0.0);

	TestTrue(TEXT("The root carries no joint load"),
		FMath::IsNearlyEqual(CosmStructure::ComputeJointLoad(
			Graph, Definition->Parts, Masses, 0, Spin).EquivalentN, 0.0, 1.0e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmStructureStrutTest,
	"CosmFoundry.Vessel.StructureStrut",
	StructureTestFlags)

bool FCosmStructureStrutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UObject* Outer = GetTransientPackage();
	UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
	AddStackPart(*Definition, Outer, { TEXT("pod"), 200.0, 2.0, 1.0, 900.0, true }, 1);
	AddStackPart(*Definition, Outer, { TEXT("tank"), 0.0, 2.0, 1.2, 400.0, false }, 1);
	UPartDefinition* Strut = MakePart(Outer, { TEXT("strut"), 0.0, 1.2, 1.2, 20.0, false });
	Strut->bStrut = true;
	FCosmVesselPartInstance& Mount = Definition->Parts.AddDefaulted_GetRef();
	Mount.Part = Strut;
	Mount.Stage = 1;
	Mount.RelTransform = FTransform(FQuat::Identity, FVector(120.0, 0.0, 100.0), FVector::OneVector);

	const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Definition);
	const int32 StrutJoints = Graph.Joints.FilterByPredicate(
		[](const CosmStructure::FCosmJoint& Candidate) { return Candidate.bStrut; }).Num();
	TestEqual(TEXT("The strut edge is marked, and only it"), StrutJoints, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmStructureReleaseSetTest,
	"CosmFoundry.Vessel.StructureReleaseSet",
	StructureTestFlags)

bool FCosmStructureReleaseSetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UObject* Outer = GetTransientPackage();
	UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
	// A decoupler ring between two tanks, plus one stage-0 part that is actually
	// mounted on the surviving stack above the interface.
	AddStackPart(*Definition, Outer, { TEXT("tank_low"), -300.0, 2.0, 1.2, 400.0, false }, 0);
	AddStackPart(*Definition, Outer, { TEXT("tank_mid"), -100.0, 2.0, 1.2, 400.0, false }, 0);
	AddStackPart(*Definition, Outer, { TEXT("decoupler"), 0.0, 1.0, 1.2, 40.0, false }, 0);
	Definition->Parts.Last().Part->bDecoupler = true;
	AddStackPart(*Definition, Outer, { TEXT("stray_monitor"), 200.0, 1.0, 0.4, 20.0, false }, 0);

	const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Definition);
	TArray<int32> Released;
	const int32 Count = CosmStructure::DecouplerReleaseSet(Graph, Definition->Parts, 2, 0, Released);
	TestEqual(TEXT("The dropped side holds the two tanks and the ring"), Count, 3);
	TestFalse(TEXT("A stage part mounted above the interface stays behind"),
		Released.Contains(3));
	TestTrue(TEXT("Everything below the interface leaves"), Released.Contains(0) && Released.Contains(1));

	// A decoupler sitting in the middle of its own stage cannot split it, so the
	// caller's stage list has to be used instead of a guessed side.
	Released.Reset();
	TestEqual(TEXT("An ambiguous interface reports nothing"),
		CosmStructure::DecouplerReleaseSet(Graph, Definition->Parts, 2, 1, Released), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
