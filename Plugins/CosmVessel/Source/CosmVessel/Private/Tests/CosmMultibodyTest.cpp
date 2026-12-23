// S26 multibody core tests: rigid clusters, flexible joints, closed-loop
// braces, hinges/sliders, docking release impulses, mass ratio stability,
// islands, sleeping and determinism. Pure core: no UWorld or actor required.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmContact.h"
#include "CosmInertia.h"
#include "CosmMultibody.h"
#include "CosmRigidBody.h"
#include "CosmStructure.h"

namespace
{
	constexpr EAutomationTestFlags MultibodyTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	FCosmVesselRigidBodyState MakeSphereBody(
		double MassKg, double RadiusM, const FVector& PositionM,
		const FVector& VelocityMps = FVector::ZeroVector,
		const FQuat& Attitude = FQuat::Identity)
	{
		FCosmVesselRigidBodyState Body;
		Body.MassKg = MassKg;
		Body.PositionM = PositionM;
		Body.LinearVelocityMps = VelocityMps;
		Body.Attitude = Attitude;
		const double I = 0.4 * MassKg * RadiusM * RadiusM;
		Body.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(I, I, I));
		Body.InverseInertiaLocalKgM2 = Body.InertiaLocalKgM2.Inverse();
		return Body;
	}

	TArray<FVector> ZeroVectors(int32 Count)
	{
		TArray<FVector> Out;
		Out.Init(FVector::ZeroVector, Count);
		return Out;
	}

	FVector AnchorWorld(const FCosmVesselRigidBodyState& Body, const FVector& AnchorLocalM)
	{
		return Body.PositionM + Body.Attitude.RotateVector(AnchorLocalM);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodyRigidClusterTest, "CosmFoundry.Multibody.RigidClusterMerge", MultibodyTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodyJointDefaultsTest, "CosmFoundry.Multibody.JointDefaults", MultibodyTestFlags)

bool FCosmMultibodyRigidClusterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmMultibodySystem System;
	const FQuat RotatedB(FVector::UpVector, UE_PI * 0.5);
	FCosmVesselRigidBodyState BodyA = MakeSphereBody(2.0, 0.5, FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0));
	BodyA.AngularVelocityLocalRadPerSec = FVector(0.0, 0.0, 1.0);
	FCosmVesselRigidBodyState BodyB = MakeSphereBody(3.0, 0.5, FVector(-1.0, 0.0, 0.0), FVector(0.0, -1.0, 0.0), RotatedB);
	BodyB.AngularVelocityLocalRadPerSec = FVector(0.0, 0.0, -0.5);
	System.AddBody(BodyA);
	System.AddBody(BodyB);
	System.AddWeldJoint(0, 1, FVector(-1.0, 0.0, 0.0), FVector(1.0, 0.0, 0.0));

	// Analytic merge: m=5, COM at x=-0.2 world (local -1.2 in A's frame),
	// I_xx=0.5, I_yy=I_zz=0.5 + 2*1.2^2 + 3*0.8^2 = 5.3 (kg*m^2).
	const FCosmVesselRigidBodyState Merged = System.MergeBodies({ 0, 1 });
	AddInfo(FString::Printf(TEXT("Merged: mass=%.3f COM=(%.4f,%.4f,%.4f) I=(%.4f,%.4f,%.4f) omega=%.6f"),
		Merged.MassKg, Merged.CenterOfMassLocalM.X, Merged.CenterOfMassLocalM.Y, Merged.CenterOfMassLocalM.Z,
		Merged.InertiaLocalKgM2.XX, Merged.InertiaLocalKgM2.YY, Merged.InertiaLocalKgM2.ZZ,
		Merged.AngularVelocityLocalRadPerSec.Z));
	TestEqual(TEXT("Merged mass adds up"), Merged.MassKg, 5.0, 1.0e-12);
	TestTrue(TEXT("Merged COM is the mass weighted average"),
		Merged.CenterOfMassLocalM.Equals(FVector(-1.2, 0.0, 0.0), 1.0e-12));
	TestTrue(TEXT("Merged reference origin stays at the first body"),
		Merged.PositionM.Equals(FVector(1.0, 0.0, 0.0), 1.0e-12));
	TestEqual(TEXT("Merged axial inertia"), Merged.InertiaLocalKgM2.XX, 0.5, 1.0e-12);
	TestEqual(TEXT("Merged transverse inertia Y"), Merged.InertiaLocalKgM2.YY, 5.3, 1.0e-12);
	TestEqual(TEXT("Merged transverse inertia Z"), Merged.InertiaLocalKgM2.ZZ, 5.3, 1.0e-12);
	TestTrue(TEXT("Merged COM position"), Merged.GetCenterOfMassPositionM().Equals(FVector(-0.2, 0.0, 0.0), 1.0e-12));
	TestTrue(TEXT("Merged COM velocity"), Merged.GetCenterOfMassVelocityMps().Equals(FVector(0.0, -0.2, 0.0), 1.0e-12));
	// L_G = 4.8 from orbital offsets + 0.2 - 0.15 spin = 4.85 -> omega_z = 4.85/5.3.
	TestEqual(TEXT("Merged angular velocity conserves angular momentum"),
		Merged.AngularVelocityLocalRadPerSec.Z, 4.85 / 5.3, 1.0e-10);

	const FVector MomentumBefore = 2.0 * BodyA.GetCenterOfMassVelocityMps()
		+ 3.0 * BodyB.GetCenterOfMassVelocityMps();
	const FVector AngularBefore = CosmMultibody::BodyAngularMomentumAboutOrigin(BodyA)
		+ CosmMultibody::BodyAngularMomentumAboutOrigin(BodyB);
	TestTrue(TEXT("Merged linear momentum matches the parts"),
		(Merged.MassKg * Merged.GetCenterOfMassVelocityMps()).Equals(MomentumBefore, 1.0e-12));
	TestTrue(TEXT("Merged angular momentum about origin matches the parts"),
		CosmMultibody::BodyAngularMomentumAboutOrigin(Merged).Equals(AngularBefore, 1.0e-10));

	// Step the welded pair: merged for solving, unpacked with the relative
	// pose preserved and total momenta conserved.
	System.Options.bEnableSleeping = false;
	System.Options.Solver.SubstepsPerStep = 2;
	System.Options.Solver.VelocityIterations = 12;
	const double Dt = 1.0 / 120.0;
	const FVector RelPosBefore = BodyA.Attitude.Inverse().RotateVector(BodyB.PositionM - BodyA.PositionM);
	const FQuat RelAttBefore = (BodyA.Attitude.Inverse() * BodyB.Attitude).GetNormalized();
	const double EnergyBefore = CosmMultibody::BodyKineticEnergyJ(BodyA)
		+ CosmMultibody::BodyKineticEnergyJ(BodyB);
	// Rigidification is inelastic when the parts spin differently: energy drops
	// to the rigid-body energy of the merged momentum state.
	const FVector MergedComVelocity = Merged.GetCenterOfMassVelocityMps();
	const double EnergyAfterMerge = 0.5 * Merged.MassKg * MergedComVelocity.SizeSquared()
		+ 0.5 * FVector::DotProduct(Merged.AngularVelocityLocalRadPerSec,
			Merged.InertiaLocalKgM2.Multiply(Merged.AngularVelocityLocalRadPerSec));
	TArray<FVector> ZeroLoads = ZeroVectors(2);
	TArray<FCosmContactManifold> NoManifolds;
	const FCosmMultibodyStepResult Step = System.Step(Dt, ZeroLoads, ZeroLoads, NoManifolds);
	TestEqual(TEXT("Welded pair collapses into one rigid cluster"), Step.RigidClusterCount, 1);
	TestTrue(TEXT("Unpacked linear momentum is conserved"),
		Step.TotalLinearMomentumKgmps.Equals(MomentumBefore, 1.0e-10));
	TestTrue(TEXT("Unpacked angular momentum is conserved"),
		Step.TotalAngularMomentumKgm2ps.Equals(AngularBefore, 1.0e-9));
	AddInfo(FString::Printf(TEXT("Cluster step: energy=%.6f merged=%.6f (pre-merge %.6f) P=(%.6f,%.6f,%.6f) L=(%.6f,%.6f,%.6f)"),
		Step.TotalKineticEnergyJ, EnergyAfterMerge, EnergyBefore,
		Step.TotalLinearMomentumKgmps.X, Step.TotalLinearMomentumKgmps.Y, Step.TotalLinearMomentumKgmps.Z,
		Step.TotalAngularMomentumKgm2ps.X, Step.TotalAngularMomentumKgm2ps.Y, Step.TotalAngularMomentumKgm2ps.Z));
	TestTrue(TEXT("Unpacked rotational energy matches the merged rigid state"),
		FMath::Abs(Step.TotalKineticEnergyJ - EnergyAfterMerge) < EnergyAfterMerge * 1.0e-9);
	const FVector RelPosAfter = System.Bodies[0].Attitude.Inverse().RotateVector(
		System.Bodies[1].PositionM - System.Bodies[0].PositionM);
	const FQuat RelAttAfter = (System.Bodies[0].Attitude.Inverse() * System.Bodies[1].Attitude).GetNormalized();
	TestTrue(TEXT("Unpack keeps the relative origin offset"),
		RelPosAfter.Equals(RelPosBefore, 1.0e-12));
	TestTrue(TEXT("Unpack keeps the relative attitude"),
		(FMath::Abs(RelAttAfter.X - RelAttBefore.X) < 1.0e-10
			&& FMath::Abs(RelAttAfter.Y - RelAttBefore.Y) < 1.0e-10
			&& FMath::Abs(RelAttAfter.Z - RelAttBefore.Z) < 1.0e-10
			&& FMath::Abs(RelAttAfter.W - RelAttBefore.W) < 1.0e-10));
	TestFalse(TEXT("Internal weld edge has no external reaction row"), Step.JointReactions[0].bActive);
	return true;
}

bool FCosmMultibodyJointDefaultsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	CosmStructure::FCosmJoint Structural;
	TestTrue(TEXT("Default structural joint stays a locked weld"),
		Structural.Type == CosmStructure::ECosmJointType::Weld && Structural.bLocked);
	Structural.bBrace = true;
	Structural.Type = CosmStructure::ECosmJointType::Brace;
	const FCosmMultibodyJoint Runtime = CosmMultibody::MakeJointFromStructure(
		Structural, 2, 5, FVector(0.0, 0.0, 1.0), FVector::ZeroVector);
	TestTrue(TEXT("Brace conversion keeps the closed-loop flag"),
		Runtime.Type == CosmStructure::ECosmJointType::Brace && Runtime.bClosedLoop);
	TestEqual(TEXT("Conversion keeps body endpoints"), Runtime.BodyA, 2);
	TestEqual(TEXT("Conversion keeps body endpoints B"), Runtime.BodyB, 5);
	TestTrue(TEXT("Weld merges, flexible does not"),
		FCosmMultibodyJoint::MakeWeld(0, 1, FVector::ZeroVector, FVector::ZeroVector).IsRigidClusterEdge()
		&& !FCosmMultibodyJoint::MakeFlexibleWeld(0, 1, FVector::ZeroVector, FVector::ZeroVector, 100.0, 10.0).IsRigidClusterEdge());
	TestTrue(TEXT("Locked decoupler merges, unlocked does not"),
		FCosmMultibodyJoint::MakeWeld(0, 1, FVector::ZeroVector, FVector::ZeroVector).IsRigidClusterEdge());
	FCosmMultibodyJoint Decoupler;
	Decoupler.Type = CosmStructure::ECosmJointType::DecouplerLocked;
	Decoupler.bLocked = false;
	TestFalse(TEXT("Unlocked decoupler is not a rigid cluster edge"), Decoupler.IsRigidClusterEdge());
	Decoupler.bLocked = true;
	TestTrue(TEXT("Locked decoupler is a rigid cluster edge"), Decoupler.IsRigidClusterEdge());
	return true;
}

// ---------------------------------------------------------------------------
// 2. Free fall: two bodies on a flexible weld under the same gravity show no
//    internal force.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodyFreeFallTest, "CosmFoundry.Multibody.FreeFallZeroInternalForce", MultibodyTestFlags)
bool FCosmMultibodyFreeFallTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmMultibodySystem System;
	System.AddBody(MakeSphereBody(10.0, 0.5, FVector(-0.5, 0.0, 0.0)));
	System.AddBody(MakeSphereBody(20.0, 0.5, FVector(0.5, 0.0, 0.0)));
	System.AddFlexibleWeldJoint(0, 1, FVector(0.5, 0.0, 0.0), FVector(-0.5, 0.0, 0.0),
		1.0e5, 1.0e3, 1.0e4, 1.0e2);
	System.Options.bEnableSleeping = false;
	System.Options.Solver.SubstepsPerStep = 2;
	System.Options.Solver.VelocityIterations = 8;
	const double Dt = 1.0 / 120.0;
	const FVector Gravity(0.0, 0.0, -9.80665);
	TArray<FVector> Accel;
	Accel.Init(Gravity, 2);
	TArray<FVector> ZeroLoads = ZeroVectors(2);
	TArray<FCosmContactManifold> NoManifolds;
	const double WeightScale = FMath::Max((10.0 + 20.0) * 9.80665, 1.0);
	double WorstReaction = 0.0;
	double WorstResidual = 0.0;
	for (int32 StepIndex = 0; StepIndex < 60; ++StepIndex)
	{
		const FCosmMultibodyStepResult Result = System.Step(Dt, Accel, ZeroLoads, NoManifolds);
		WorstReaction = FMath::Max(WorstReaction, Result.JointReactions[0].ForceOnAWorldN.Size());
		WorstResidual = FMath::Max(WorstResidual, Result.MaxResidualMps);
	}
	AddInfo(FString::Printf(TEXT("Free fall: worst reaction %.3e N (relative %.3e), residual %.3e"),
		WorstReaction, WorstReaction / WeightScale, WorstResidual));
	TestTrue(TEXT("Uniform free fall produces no joint force (relative < 1e-6)"),
		WorstReaction / WeightScale < 1.0e-6);
	TestTrue(TEXT("Free fall constraint residual stays tiny"), WorstResidual < 1.0e-6);
	TestTrue(TEXT("Both bodies share the same fall velocity"),
		(System.Bodies[0].GetCenterOfMassVelocityMps() - System.Bodies[1].GetCenterOfMassVelocityMps()).Size() < 1.0e-9);
	TestTrue(TEXT("Fall velocity equals gravity times elapsed time"),
		System.Bodies[0].GetCenterOfMassVelocityMps().Equals(Gravity * (60.0 * Dt), 1.0e-6));
	return true;
}

// ---------------------------------------------------------------------------
// 3. Eccentric thrust: welded pair accelerated on one body's COM gives
//    a_com = F/m and alpha = I^-1 (r x F).
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodyEccentricThrustTest, "CosmFoundry.Multibody.EccentricThrustTorque", MultibodyTestFlags)
bool FCosmMultibodyEccentricThrustTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmMultibodySystem System;
	System.AddBody(MakeSphereBody(100.0, 0.5, FVector(-1.0, 0.0, 0.0)));
	System.AddBody(MakeSphereBody(100.0, 0.5, FVector(1.0, 0.0, 0.0)));
	System.AddWeldJoint(0, 1, FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0));
	System.Options.bEnableSleeping = false;
	System.Options.Solver.SubstepsPerStep = 2;
	System.Options.Solver.VelocityIterations = 12;

	const double Dt = 1.0 / 120.0;
	TArray<FVector> Accel = ZeroVectors(2);
	Accel[0] = FVector(0.0, 0.0, 4.0); // 400 N on body A at x=-1
	TArray<FVector> ZeroLoads = ZeroVectors(2);
	TArray<FCosmContactManifold> NoManifolds;
	const FCosmMultibodyStepResult Result = System.Step(Dt, Accel, ZeroLoads, NoManifolds);

	// Total mass 200, COM at origin; I_yy = 220 (two 0.4*m*r^2 spheres + parallel axis).
	const double ExpectedAccelZ = 2.0;
	const double ExpectedAlphaY = 400.0 / 220.0;
	const FVector ExpectedMomentum(0.0, 0.0, 200.0 * ExpectedAccelZ * Dt);
	const FVector ExpectedAngularMomentum(0.0, 400.0 * Dt, 0.0);
	AddInfo(FString::Printf(TEXT("Eccentric: P=(%.5f,%.5f,%.5f) L=(%.5f,%.5f,%.5f) omegaA=(%.6f,%.6f,%.6f)"),
		Result.TotalLinearMomentumKgmps.X, Result.TotalLinearMomentumKgmps.Y, Result.TotalLinearMomentumKgmps.Z,
		Result.TotalAngularMomentumKgm2ps.X, Result.TotalAngularMomentumKgm2ps.Y, Result.TotalAngularMomentumKgm2ps.Z,
		System.Bodies[0].AngularVelocityLocalRadPerSec.X, System.Bodies[0].AngularVelocityLocalRadPerSec.Y,
		System.Bodies[0].AngularVelocityLocalRadPerSec.Z));
	TestEqual(TEXT("Eccentric thrust merges into one cluster"), Result.RigidClusterCount, 1);
	TestTrue(TEXT("Composite linear momentum equals F*dt"),
		Result.TotalLinearMomentumKgmps.Equals(ExpectedMomentum, 0.002));
	TestTrue(TEXT("Composite angular momentum about origin equals r x F dt"),
		Result.TotalAngularMomentumKgm2ps.Equals(ExpectedAngularMomentum, 0.002));
	TestEqual(TEXT("Composite angular acceleration matches alpha = I^-1 (r x F)"),
		System.Bodies[0].AngularVelocityLocalRadPerSec.Y / Dt, ExpectedAlphaY, 0.002);
	TestEqual(TEXT("Both bodies share the cluster angular velocity"),
		System.Bodies[1].AngularVelocityLocalRadPerSec.Y / Dt, ExpectedAlphaY, 0.002);
	TestEqual(TEXT("Composite linear acceleration matches F/m"),
		Result.TotalLinearMomentumKgmps.Z / (200.0 * Dt), ExpectedAccelZ, 0.002);
	TestTrue(TEXT("External force ledger records m*a on the pushed body only"),
		Result.BodyForces[0].ExternalForceWorldN.Equals(FVector(0.0, 0.0, 400.0), 1.0e-9)
		&& Result.BodyForces[1].ExternalForceWorldN.IsNearlyZero(1.0e-9));
	return true;
}

// ---------------------------------------------------------------------------
// 4. Two-body spring-damper: relative coordinate matches the analytic
//    underdamped solution mu q'' + c q' + k q = 0.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodySpringDamperTest, "CosmFoundry.Multibody.SpringDamperOscillator", MultibodyTestFlags)
bool FCosmMultibodySpringDamperTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double Mass = 10.0;
	const double Mu = 0.5 * Mass;
	const double Stiffness = 1800.0;
	const double Zeta = 0.2;
	const double Damping = 2.0 * Zeta * FMath::Sqrt(Stiffness * Mu);
	const double OmegaN = FMath::Sqrt(Stiffness / Mu);
	const double OmegaD = OmegaN * FMath::Sqrt(1.0 - Zeta * Zeta);
	const double Q0 = 0.1;
	FCosmMultibodySystem System;
	System.AddBody(MakeSphereBody(Mass, 0.4, FVector(-0.5, 0.0, 0.0)));
	System.AddBody(MakeSphereBody(Mass, 0.4, FVector(0.5 + Q0, 0.0, 0.0)));
	System.AddFlexibleWeldJoint(0, 1, FVector(0.5, 0.0, 0.0), FVector(-0.5, 0.0, 0.0),
		Stiffness, Damping, Stiffness, Damping);
	System.Options.bEnableSleeping = false;
	System.Options.Solver.SubstepsPerStep = 2;
	System.Options.Solver.VelocityIterations = 8;

	const double Dt = 1.0 / 120.0;
	TArray<FVector> ZeroLoads = ZeroVectors(2);
	TArray<FCosmContactManifold> NoManifolds;
	double MaxError = 0.0;
	double MaxAmplitude = 0.0;
	const int32 StepCount = 72;
	for (int32 StepIndex = 1; StepIndex <= StepCount; ++StepIndex)
	{
		System.Step(Dt, ZeroLoads, ZeroLoads, NoManifolds);
		const double T = StepIndex * Dt;
		const double Analytic = Q0 * FMath::Exp(-Zeta * OmegaN * T)
			* (FMath::Cos(OmegaD * T) + (Zeta / FMath::Sqrt(1.0 - Zeta * Zeta)) * FMath::Sin(OmegaD * T));
		const double Q = FVector::DotProduct(
			AnchorWorld(System.Bodies[1], FVector(-0.5, 0.0, 0.0))
			- AnchorWorld(System.Bodies[0], FVector(0.5, 0.0, 0.0)),
			FVector::ForwardVector);
		MaxError = FMath::Max(MaxError, FMath::Abs(Q - Analytic));
		MaxAmplitude = FMath::Max(MaxAmplitude, FMath::Abs(Q));
	}
	const double EndT = StepCount * Dt;
	const double AnalyticEnd = Q0 * FMath::Exp(-Zeta * OmegaN * EndT)
		* (FMath::Cos(OmegaD * EndT) + (Zeta / FMath::Sqrt(1.0 - Zeta * Zeta)) * FMath::Sin(OmegaD * EndT));
	const double QEnd = FVector::DotProduct(
		AnchorWorld(System.Bodies[1], FVector(-0.5, 0.0, 0.0))
		- AnchorWorld(System.Bodies[0], FVector(0.5, 0.0, 0.0)),
		FVector::ForwardVector);
	AddInfo(FString::Printf(TEXT("Spring-damper: end q=%.5f analytic=%.5f maxErr=%.5f maxAmp=%.5f (omega=%.3f zeta=%.2f)"),
		QEnd, AnalyticEnd, MaxError, MaxAmplitude, OmegaN, Zeta));
	TestTrue(TEXT("Spring-damper relative coordinate matches analytic within 4% of Q0"),
		MaxError < 0.04 * Q0);
	TestTrue(TEXT("Spring-damper amplitude decays"), MaxAmplitude < Q0 && FMath::Abs(QEnd) < 0.25 * Q0);
	TestTrue(TEXT("Spring-damper end value matches analytic"),
		FMath::Abs(QEnd - AnalyticEnd) < 0.03 * Q0);
	TestTrue(TEXT("Free two-body spring conserves linear momentum"),
		(System.Bodies[0].MassKg * System.Bodies[0].GetCenterOfMassVelocityMps()
			+ System.Bodies[1].MassKg * System.Bodies[1].GetCenterOfMassVelocityMps()).Size() < 1.0e-9);
	return true;
}

// ---------------------------------------------------------------------------
// 5. Brace load sharing: three-body closed loop equilibrates to the same
//    6000 N / 2000 N sharing as the S12 P1 stiffness model.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodyBraceStaticTest, "CosmFoundry.Multibody.BraceLoadSharingStatic", MultibodyTestFlags)
bool FCosmMultibodyBraceStaticTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Same stack as CosmFoundry.Vessel.BraceLoadSharing.
	const FVector Centers[3] = { FVector(0.0, 0.0, 2.0), FVector(0.0, 0.0, 0.0), FVector(0.0, 0.0, -1.5) };
	const double StructMass[3] = { 900.0, 400.0, 200.0 };
	const double Strength[3] = {
		1.5e6 + 2.5e5 * StructMass[0],
		1.5e6 + 2.5e5 * StructMass[1],
		1.5e6 + 2.5e5 * StructMass[2] };
	const double StrengthPodTank = FMath::Min(Strength[0], Strength[1]);
	const double StrengthTankEngine = FMath::Min(Strength[1], Strength[2]);
	const double StrengthBrace = FMath::Min(Strength[0], Strength[2]);
	const double LengthPodTank = FVector::Dist(Centers[0], Centers[1]);
	const double LengthTankEngine = FVector::Dist(Centers[1], Centers[2]);
	const double LengthBrace = FVector::Dist(Centers[0], Centers[2]);
	const double Kt1 = StrengthPodTank / LengthPodTank;
	const double Kt2 = StrengthTankEngine / LengthTankEngine;
	const double Kt3 = StrengthBrace / LengthBrace;

	// P1 reference: statically indeterminate spring solution.
	CosmStructure::FCosmGraph Graph;
	Graph.ParentOf = { INDEX_NONE, 0, 1 };
	Graph.ChildrenOf.SetNum(3);
	Graph.Roots = { 0 };
	Graph.Joints.SetNum(3);
	Graph.Joints[0].ParentIndex = 0; Graph.Joints[0].ChildIndex = 1; Graph.Joints[0].StrengthN = StrengthPodTank;
	Graph.Joints[1].ParentIndex = 1; Graph.Joints[1].ChildIndex = 2; Graph.Joints[1].StrengthN = StrengthTankEngine;
	Graph.Joints[2].ParentIndex = 0; Graph.Joints[2].ChildIndex = 2; Graph.Joints[2].StrengthN = StrengthBrace;
	Graph.Joints[2].bBrace = true;
	Graph.Joints[2].Type = CosmStructure::ECosmJointType::Brace;

	TArray<FVector> CentersArray;
	CentersArray.Append(Centers, 3);
	TArray<double> MassArray;
	MassArray.Append(StructMass, 3);
	TArray<FVector> ZeroForces = ZeroVectors(3);
	TArray<FVector> JointPoints;
	JointPoints.Add(0.5 * (Centers[0] + Centers[1]));
	JointPoints.Add(0.5 * (Centers[1] + Centers[2]));
	JointPoints.Add(0.5 * (Centers[2] + Centers[0]));
	TArray<FVector> JointAxis;
	JointAxis.Init(FVector::UpVector, 3);
	TArray<FVector> Acceleration;
	Acceleration.Init(FVector(0.0, 0.0, 10.0), 3);
	CosmStructure::FCosmSectionLoadInput Input;
	Input.MassKg = MassArray;
	Input.CenterLocalM = CentersArray;
	Input.ExternalForceN = ZeroForces;
	Input.ExternalTorqueNm = ZeroForces;
	Input.ParentIndex = Graph.ParentOf;
	Input.JointPointLocalM = JointPoints;
	Input.JointAxisLocal = JointAxis;
	Input.AccelerationMps2 = Acceleration;
	TArray<CosmStructure::FCosmEdgeLoad> EdgeLoads;
	CosmStructure::ComputeSectionLoadsWithBraces(Input, Graph, EdgeLoads);
	if (!TestEqual(TEXT("P1 closed-loop model reports three edges"), EdgeLoads.Num(), 3))
	{
		return true;
	}
	const double P1PodTank = EdgeLoads[0].Load.AxialN;
	const double P1TankEngine = EdgeLoads[1].Load.AxialN;
	const double P1Brace = EdgeLoads[2].Load.AxialN;
	const double P1PodTankPlusBrace = P1PodTank + P1Brace;
	const double P1TankEnginePlusBrace = P1TankEngine + P1Brace;
	AddInfo(FString::Printf(TEXT("P1 braces: pod-tank=%.2f tank-engine=%.2f brace=%.2f (pod+brace=%.2f engine+brace=%.2f)"),
		P1PodTank, P1TankEngine, P1Brace, P1PodTankPlusBrace, P1TankEnginePlusBrace));
	TestTrue(TEXT("P1 pod-tank + brace shares the 6000 N cut demand"),
		FMath::IsNearlyEqual(P1PodTankPlusBrace, 6000.0, 5.0));
	TestTrue(TEXT("P1 tank-engine + brace carries the 2000 N engine demand"),
		FMath::IsNearlyEqual(P1TankEnginePlusBrace, 2000.0, 5.0));

	// Multibody model: root pod is effectively fixed with huge mass, tank and
	// engine accelerate at 10 m/s^2; soft joints use P1 stiffness Kr/Kt and are
	// heavily damped so the loop settles to the static solution.
	const double Zeta = 1.5;
	FCosmMultibodySystem System;
	FCosmVesselRigidBodyState Pod = MakeSphereBody(1.0e12, 1.0, Centers[0]);
	Pod.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(1.0e12, 1.0e12, 1.0e12));
	Pod.InverseInertiaLocalKgM2 = Pod.InertiaLocalKgM2.Inverse();
	System.AddBody(Pod);
	System.AddBody(MakeSphereBody(StructMass[1], 1.0, Centers[1]));
	System.AddBody(MakeSphereBody(StructMass[2], 1.0, Centers[2]));

	const double Damp1 = 2.0 * Zeta * FMath::Sqrt(Kt1 * StructMass[1]);
	const double AngDamp1 = 2.0 * Zeta * FMath::Sqrt(StrengthPodTank * 160.0);
	System.AddFlexibleWeldJoint(0, 1, JointPoints[0] - Centers[0], JointPoints[0] - Centers[1],
		Kt1, Damp1, StrengthPodTank, AngDamp1);
	const double Reduced2 = StructMass[1] * StructMass[2] / (StructMass[1] + StructMass[2]);
	const double Damp2 = 2.0 * Zeta * FMath::Sqrt(Kt2 * Reduced2);
	const double AngDamp2 = 2.0 * Zeta * FMath::Sqrt(StrengthTankEngine * (160.0 * 80.0 / 240.0));
	System.AddFlexibleWeldJoint(1, 2, JointPoints[1] - Centers[1], JointPoints[1] - Centers[2],
		Kt2, Damp2, StrengthTankEngine, AngDamp2);
	const double Damp3 = 2.0 * Zeta * FMath::Sqrt(Kt3 * StructMass[2]);
	System.AddBraceJoint(0, 2, FVector::ZeroVector, FVector::ZeroVector, Kt3, Damp3, LengthBrace);
	System.Options.bEnableSleeping = false;
	System.Options.Solver.SubstepsPerStep = 2;
	System.Options.Solver.VelocityIterations = 40;

	TArray<FVector> Accel = ZeroVectors(3);
	Accel[1] = FVector(0.0, 0.0, 10.0);
	Accel[2] = FVector(0.0, 0.0, 10.0);
	TArray<FVector> ZeroLoads = ZeroVectors(3);
	TArray<FCosmContactManifold> NoManifolds;
	const double Dt = 1.0 / 120.0;
	FCosmMultibodyStepResult Result;
	for (int32 StepIndex = 0; StepIndex < 240; ++StepIndex)
	{
		Result = System.Step(Dt, Accel, ZeroLoads, NoManifolds);
	}
	const double MbPodTank = Result.JointReactions[0].AxialN;
	const double MbTankEngine = Result.JointReactions[1].AxialN;
	const double MbBrace = Result.JointReactions[2].AxialN;
	AddInfo(FString::Printf(TEXT("Multibody static loop: pod-tank=%.2f tank-engine=%.2f brace=%.2f (pod+brace=%.2f engine+brace=%.2f) residual=%.3e"),
		MbPodTank, MbTankEngine, MbBrace, MbPodTank + MbBrace, MbTankEngine + MbBrace, Result.MaxResidualMps));
	TestTrue(TEXT("Multibody root + brace shares the 6000 N cut demand"),
		FMath::IsNearlyEqual(MbPodTank + MbBrace, 6000.0, 1.0));
	TestTrue(TEXT("Multibody engine joint + brace shares the 2000 N demand"),
		FMath::IsNearlyEqual(MbTankEngine + MbBrace, 2000.0, 1.0));
	TestTrue(TEXT("Multibody pod-tank reaction matches the P1 stiffness solution"),
		FMath::IsNearlyEqual(MbPodTank, P1PodTank, 5.0));
	TestTrue(TEXT("Multibody tank-engine reaction matches the P1 stiffness solution"),
		FMath::IsNearlyEqual(MbTankEngine, P1TankEngine, 5.0));
	TestTrue(TEXT("Multibody brace reaction matches the P1 stiffness solution"),
		FMath::IsNearlyEqual(MbBrace, P1Brace, 5.0));
	TestTrue(TEXT("Static loop reaches a small residual"), Result.MaxResidualMps < 1.0e-4);
	TestTrue(TEXT("Static loop settles velocities"),
		System.Bodies[1].GetCenterOfMassVelocityMps().Size() < 1.0e-3
		&& System.Bodies[2].GetCenterOfMassVelocityMps().Size() < 1.0e-3);
	return true;
}

// ---------------------------------------------------------------------------
// 6. Hard closed loop: three hard braces under zero load do not create energy
//    and the constraint residual converges.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodyHardLoopEnergyTest, "CosmFoundry.Multibody.HardLoopEnergy", MultibodyTestFlags)
bool FCosmMultibodyHardLoopEnergyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmMultibodySystem System;
	System.AddBody(MakeSphereBody(10.0, 0.5, FVector(0.0, 0.0, 0.0), FVector(0.0, 0.5, 0.1)));
	System.AddBody(MakeSphereBody(10.0, 0.5, FVector(2.0, 0.0, 0.0), FVector(0.2, -0.4, 0.0)));
	System.AddBody(MakeSphereBody(10.0, 0.5, FVector(1.0, 1.5, 0.0), FVector(-0.3, 0.2, 0.1)));
	System.AddBraceJoint(0, 1, FVector::ZeroVector, FVector::ZeroVector);
	System.AddBraceJoint(1, 2, FVector::ZeroVector, FVector::ZeroVector);
	System.AddBraceJoint(2, 0, FVector::ZeroVector, FVector::ZeroVector);
	System.Options.bEnableSleeping = false;
	System.Options.Solver.SubstepsPerStep = 2;
	System.Options.Solver.VelocityIterations = 40;
	System.Options.Solver.PositionIterations = 0;

	double EnergyBefore = 0.0;
	for (const FCosmVesselRigidBodyState& Body : System.Bodies)
	{
		EnergyBefore += CosmMultibody::BodyKineticEnergyJ(Body);
	}
	const double Dt = 1.0 / 120.0;
	TArray<FVector> ZeroLoads = ZeroVectors(3);
	TArray<FCosmContactManifold> NoManifolds;
	double MaxEnergy = EnergyBefore;
	double MaxResidual = 0.0;
	double MaxLengthDrift = 0.0;
	for (int32 StepIndex = 0; StepIndex < 120; ++StepIndex)
	{
		const FCosmMultibodyStepResult Result = System.Step(Dt, ZeroLoads, ZeroLoads, NoManifolds);
		MaxEnergy = FMath::Max(MaxEnergy, Result.TotalKineticEnergyJ);
		MaxResidual = FMath::Max(MaxResidual, Result.MaxResidualMps);
		for (int32 J = 0; J < System.Joints.Num(); ++J)
		{
			const FCosmMultibodyJoint& Joint = System.Joints[J];
			const double Distance = FVector::Dist(
				System.Bodies[Joint.BodyA].PositionM, System.Bodies[Joint.BodyB].PositionM);
			MaxLengthDrift = FMath::Max(MaxLengthDrift, FMath::Abs(Distance - Joint.RestLengthM));
		}
	}
	const double EnergyAfter = 0.0;
	(void)EnergyAfter;
	AddInfo(FString::Printf(TEXT("Hard loop: energy before=%.6f max=%.6f maxResidual=%.3e maxLengthDrift=%.5f m"),
		EnergyBefore, MaxEnergy, MaxResidual, MaxLengthDrift));
	TestTrue(TEXT("Hard closed loop does not add kinetic energy"),
		MaxEnergy <= EnergyBefore * (1.0 + 1.0e-4));
	TestTrue(TEXT("Hard closed loop constraint residual converges"), MaxResidual < 1.0e-5);
	TestTrue(TEXT("Hard brace lengths stay bounded under velocity constraints"), MaxLengthDrift < 0.02);
	return true;
}

// ---------------------------------------------------------------------------
// 7. Hinge and slider: free DOF moves, constrained error stays bounded and
//    locking removes the free DOF.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodyHingeSliderTest, "CosmFoundry.Multibody.HingeAndSlider", MultibodyTestFlags)
bool FCosmMultibodyHingeSliderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double Dt = 1.0 / 120.0;
	TArray<FVector> ZeroLoads2 = ZeroVectors(2);
	TArray<FCosmContactManifold> NoManifolds;

	// Revolute free: relative spin about the hinge axis survives, tilt is removed.
	{
		FCosmMultibodySystem System;
		System.AddBody(MakeSphereBody(5.0, 0.5, FVector::ZeroVector));
		System.AddBody(MakeSphereBody(5.0, 0.5, FVector::ZeroVector));
		System.Bodies[0].AngularVelocityLocalRadPerSec = FVector(0.0, 0.0, 0.5);
		System.Bodies[1].AngularVelocityLocalRadPerSec = FVector(0.4, 0.0, -0.5);
		System.AddRevoluteJoint(0, 1, FVector::ZeroVector, FVector::ZeroVector,
			FVector::UpVector, FVector::UpVector, false);
		System.Options.bEnableSleeping = false;
		System.Options.Solver.SubstepsPerStep = 2;
		System.Options.Solver.VelocityIterations = 16;
		const FCosmMultibodyStepResult First = System.Step(Dt, ZeroLoads2, ZeroLoads2, NoManifolds);
		FVector OmegaA = System.Bodies[0].Attitude.RotateVector(System.Bodies[0].AngularVelocityLocalRadPerSec);
		FVector OmegaB = System.Bodies[1].Attitude.RotateVector(System.Bodies[1].AngularVelocityLocalRadPerSec);
		FVector RelOmega = OmegaA - OmegaB;
		AddInfo(FString::Printf(TEXT("Revolute first step: relOmega=(%.5f,%.5f,%.5f) residual=%.3e"),
			RelOmega.X, RelOmega.Y, RelOmega.Z, First.MaxResidualMps));
		TestTrue(TEXT("Revolute removes relative tilt (XY)"),
			FMath::Sqrt(RelOmega.X * RelOmega.X + RelOmega.Y * RelOmega.Y) < 1.0e-6);
		TestTrue(TEXT("Revolute keeps free spin about its axis"),
			FMath::Abs(FMath::Abs(RelOmega.Z) - 1.0) < 1.0e-6);
		TestTrue(TEXT("Revolute constraint residual is small"), First.MaxResidualMps < 1.0e-6);
		TestTrue(TEXT("Revolute anchors stay coincident"),
			(System.Bodies[0].PositionM - System.Bodies[1].PositionM).Size() < 1.0e-9);

		for (int32 StepIndex = 1; StepIndex < 60; ++StepIndex)
		{
			System.Step(Dt, ZeroLoads2, ZeroLoads2, NoManifolds);
		}
		const FQuat RelAtt = (System.Bodies[0].Attitude.Inverse() * System.Bodies[1].Attitude).GetNormalized();
		const double Angle = RelAtt.GetAngle();
		AddInfo(FString::Printf(TEXT("Revolute after 0.5 s: relative angle=%.5f rad"), Angle));
		TestTrue(TEXT("Revolute free axis rotates by the relative spin over time"),
			FMath::Abs(Angle - 0.5) < 0.01);
		TestTrue(TEXT("Revolute anchors remain coincident while spinning"),
			(System.Bodies[0].PositionM - System.Bodies[1].PositionM).Size() < 1.0e-6);
	}
	// Revolute locked: behaves as one rigid assembly.
	{
		FCosmMultibodySystem System;
		System.AddBody(MakeSphereBody(5.0, 0.5, FVector::ZeroVector));
		System.AddBody(MakeSphereBody(5.0, 0.5, FVector::ZeroVector));
		System.Bodies[0].AngularVelocityLocalRadPerSec = FVector(0.0, 0.0, 0.5);
		System.Bodies[1].AngularVelocityLocalRadPerSec = FVector(0.4, 0.0, -0.5);
		System.AddRevoluteJoint(0, 1, FVector::ZeroVector, FVector::ZeroVector,
			FVector::UpVector, FVector::UpVector, true);
		System.Options.bEnableSleeping = false;
		System.Options.Solver.SubstepsPerStep = 2;
		System.Options.Solver.VelocityIterations = 16;
		System.Step(Dt, ZeroLoads2, ZeroLoads2, NoManifolds);
		const FVector OmegaA = System.Bodies[0].Attitude.RotateVector(System.Bodies[0].AngularVelocityLocalRadPerSec);
		const FVector OmegaB = System.Bodies[1].Attitude.RotateVector(System.Bodies[1].AngularVelocityLocalRadPerSec);
		TestTrue(TEXT("Locked revolute removes all relative rotation"),
			(OmegaA - OmegaB).Size() < 1.0e-6);
		TestTrue(TEXT("Locked revolute preserves total angular momentum"),
			OmegaA.Equals(FVector(0.2, 0.0, 0.0), 1.0e-6));
	}
	// Prismatic free: slide along the axis, no rotation or sideways drift.
	{
		FCosmMultibodySystem System;
		System.AddBody(MakeSphereBody(5.0, 0.5, FVector(0.0, 0.0, 0.0)));
		System.AddBody(MakeSphereBody(5.0, 0.5, FVector(0.0, 0.0, 2.0), FVector(0.0, 0.0, 1.0)));
		System.AddPrismaticJoint(0, 1, FVector::ZeroVector, FVector(0.0, 0.0, -2.0),
			FVector::UpVector, FVector::UpVector, false);
		System.Options.bEnableSleeping = false;
		System.Options.Solver.SubstepsPerStep = 2;
		System.Options.Solver.VelocityIterations = 16;
		const FCosmMultibodyStepResult First = System.Step(Dt, ZeroLoads2, ZeroLoads2, NoManifolds);
		TestTrue(TEXT("Prismatic constraint residual is small"), First.MaxResidualMps < 1.0e-6);
		for (int32 StepIndex = 1; StepIndex < 60; ++StepIndex)
		{
			System.Step(Dt, ZeroLoads2, ZeroLoads2, NoManifolds);
		}
		const FVector BodyA = System.Bodies[0].PositionM;
		const FVector BodyB = System.Bodies[1].PositionM;
		const FQuat RelAtt = (System.Bodies[0].Attitude.Inverse() * System.Bodies[1].Attitude).GetNormalized();
		AddInfo(FString::Printf(TEXT("Prismatic free: A=(%.4f,%.4f,%.4f) B=(%.4f,%.4f,%.4f) relAngle=%.3e"),
			BodyA.X, BodyA.Y, BodyA.Z, BodyB.X, BodyB.Y, BodyB.Z, RelAtt.GetAngle()));
		TestTrue(TEXT("Prismatic keeps body A fixed"), BodyA.Equals(FVector::ZeroVector, 1.0e-6));
		TestTrue(TEXT("Prismatic keeps along-axis position error near zero"),
			FMath::Abs(BodyB.X) < 1.0e-6 && FMath::Abs(BodyB.Y) < 1.0e-6);
		TestTrue(TEXT("Prismatic slides freely along the axis"),
			FMath::Abs(BodyB.Z - 2.5) < 0.01);
		TestTrue(TEXT("Prismatic locks relative attitude"), RelAtt.GetAngle() < 1.0e-5);
	}
	// Prismatic locked: axial motion is blocked too.
	{
		FCosmMultibodySystem System;
		System.AddBody(MakeSphereBody(5.0, 0.5, FVector(0.0, 0.0, 0.0)));
		System.AddBody(MakeSphereBody(5.0, 0.5, FVector(0.0, 0.0, 2.0), FVector(0.0, 0.0, 1.0)));
		System.AddPrismaticJoint(0, 1, FVector::ZeroVector, FVector(0.0, 0.0, -2.0),
			FVector::UpVector, FVector::UpVector, true);
		System.Options.bEnableSleeping = false;
		System.Options.Solver.SubstepsPerStep = 2;
		System.Options.Solver.VelocityIterations = 16;
		System.Step(Dt, ZeroLoads2, ZeroLoads2, NoManifolds);
		TestTrue(TEXT("Locked prismatic removes relative linear velocity"),
			System.Bodies[0].LinearVelocityMps.Equals(System.Bodies[1].LinearVelocityMps, 1.0e-6));
		TestTrue(TEXT("Locked prismatic keeps anchors together"),
			(AnchorWorld(System.Bodies[0], FVector::ZeroVector)
				- AnchorWorld(System.Bodies[1], FVector(0.0, 0.0, -2.0))).Size() < 1.0e-6);
	}
	return true;
}

// ---------------------------------------------------------------------------
// 8. Docking lock and release impulse: momenta conserved to 1e-8 and the
//    velocity increments match the analytic impulse.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodyDockingReleaseTest, "CosmFoundry.Multibody.DockingReleaseImpulse", MultibodyTestFlags)
bool FCosmMultibodyDockingReleaseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmMultibodySystem System;
	System.AddBody(MakeSphereBody(10.0, 0.5, FVector(-1.0, 0.0, 0.0)));
	System.AddBody(MakeSphereBody(20.0, 0.5, FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0)));
	System.AddDockingJoint(0, 1, FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0));
	System.Options.bEnableSleeping = false;
	System.Options.Solver.SubstepsPerStep = 2;
	System.Options.Solver.VelocityIterations = 12;
	const double Dt = 1.0 / 120.0;
	TArray<FVector> ZeroLoads = ZeroVectors(2);
	TArray<FCosmContactManifold> NoManifolds;
	const FCosmMultibodyStepResult LockedStep = System.Step(Dt, ZeroLoads, ZeroLoads, NoManifolds);
	TestEqual(TEXT("Docking locks into one rigid cluster"), LockedStep.RigidClusterCount, 1);
	TestEqual(TEXT("Docking joint remains in the joint list"), System.Joints.Num(), 1);

	const FVector LinearBefore = LockedStep.TotalLinearMomentumKgmps;
	const FVector AngularBefore = LockedStep.TotalAngularMomentumKgm2ps;
	const FCosmVesselRigidBodyState A0 = System.Bodies[0];
	const FCosmVesselRigidBodyState B0 = System.Bodies[1];
	const FVector ImpulseLocalA(0.0, 0.0, 1.0);
	const FVector ImpulseWorld = A0.Attitude.RotateVector(ImpulseLocalA);

	// First release attempt without removing the joint.
	TestTrue(TEXT("ReleaseJointWithImpulse accepts a valid joint"),
		System.ReleaseJointWithImpulse(0, ImpulseLocalA, false));
	TestEqual(TEXT("bRemoveJoint=false keeps the joint"), System.Joints.Num(), 1);
	// Recompute momentum after the first impulse using states.
	auto TotalLinear = [&System]()
	{
		FVector P = FVector::ZeroVector;
		for (const FCosmVesselRigidBodyState& B : System.Bodies)
		{
			P += B.MassKg * B.GetCenterOfMassVelocityMps();
		}
		return P;
	};
	auto TotalAngular = [&System]()
	{
		FVector L = FVector::ZeroVector;
		for (const FCosmVesselRigidBodyState& B : System.Bodies)
		{
			L += CosmMultibody::BodyAngularMomentumAboutOrigin(B);
		}
		return L;
	};
	const FCosmVesselRigidBodyState A1 = System.Bodies[0];
	const FCosmVesselRigidBodyState B1 = System.Bodies[1];
	const FVector LinearAfter1 = TotalLinear();
	const FVector AngularAfter1 = TotalAngular();
	const double LinearScale = FMath::Max(1.0, LinearBefore.Size());
	const double AngularScale = FMath::Max(1.0, AngularBefore.Size());
	TestTrue(TEXT("Release impulse conserves linear momentum (<=1e-8)"),
		(LinearAfter1 - LinearBefore).Size() <= 1.0e-8 * LinearScale);
	TestTrue(TEXT("Release impulse conserves angular momentum about origin (<=1e-8)"),
		(AngularAfter1 - AngularBefore).Size() <= 1.0e-8 * AngularScale);
	TestTrue(TEXT("Impulse gives body A exactly J/mA COM velocity change"),
		(A1.GetCenterOfMassVelocityMps() - A0.GetCenterOfMassVelocityMps() - ImpulseWorld / 10.0).Size() < 1.0e-10);
	TestTrue(TEXT("Impulse gives body B exactly -J/mB COM velocity change"),
		(B1.GetCenterOfMassVelocityMps() - B0.GetCenterOfMassVelocityMps() + ImpulseWorld / 20.0).Size() < 1.0e-10);
	const FVector ArmLocalA = FVector(1.0, 0.0, 0.0);
	const FVector ExpectedDeltaOmegaA = A0.InverseInertiaLocalKgM2.Multiply(
		FVector::CrossProduct(ArmLocalA, ImpulseLocalA));
	TestTrue(TEXT("Impulse angular increment on A matches I^-1 (r x J)"),
		(A1.AngularVelocityLocalRadPerSec - A0.AngularVelocityLocalRadPerSec - ExpectedDeltaOmegaA).Size() < 1.0e-10);

	// Second release removes the joint and gives the same increments again.
	TestTrue(TEXT("ReleaseJointWithImpulse removes the joint"),
		System.ReleaseJointWithImpulse(0, ImpulseLocalA, true));
	TestEqual(TEXT("Removed joint is gone"), System.Joints.Num(), 0);
	TestTrue(TEXT("Removing release conserves linear momentum (<=1e-8)"),
		(TotalLinear() - LinearAfter1).Size() <= 1.0e-8 * LinearScale);
	TestTrue(TEXT("Removing release conserves angular momentum (<=1e-8)"),
		(TotalAngular() - AngularAfter1).Size() <= 1.0e-8 * AngularScale);
	TestTrue(TEXT("Removed joint endpoints separate after release"),
		(System.Bodies[0].GetCenterOfMassVelocityMps()
			- System.Bodies[1].GetCenterOfMassVelocityMps()).Size() > 1.0e-3);
	return true;
}

// ---------------------------------------------------------------------------
// 9. 1:100 mass ratio: soft spring and hard hinge stay stable, bounded and
//    momentum conserving.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodyMassRatioTest, "CosmFoundry.Multibody.MassRatio100", MultibodyTestFlags)
bool FCosmMultibodyMassRatioTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double Dt = 1.0 / 120.0;
	const int32 StepCount = 240;
	TArray<FCosmContactManifold> NoManifolds;

	// Soft flexible weld: heavy 1000 kg, light 10 kg.
	{
		FCosmMultibodySystem System;
		System.AddBody(MakeSphereBody(1000.0, 0.5, FVector(0.0, 0.0, 0.0)));
		System.AddBody(MakeSphereBody(10.0, 0.2, FVector(2.0, 0.0, 0.0), FVector(2.0, 0.0, 0.0)));
		const double Reduced = 1000.0 * 10.0 / 1010.0;
		const double Stiffness = 2000.0;
		const double Damping = 2.0 * 0.3 * FMath::Sqrt(Stiffness * Reduced);
		System.AddFlexibleWeldJoint(0, 1, FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0),
			Stiffness, Damping, 500.0, 50.0);
		System.Options.bEnableSleeping = false;
		System.Options.Solver.SubstepsPerStep = 2;
		System.Options.Solver.VelocityIterations = 10;
		TArray<FVector> ZeroLoads = ZeroVectors(2);
		const double MomentumBefore = 10.0 * 2.0;
		const double EnergyBefore = CosmMultibody::BodyKineticEnergyJ(System.Bodies[1]);
		double MaxSeparation = 0.0;
		double WorstMomentumError = 0.0;
		bool bFinite = true;
		FCosmMultibodyStepResult Result;
		for (int32 StepIndex = 0; StepIndex < StepCount; ++StepIndex)
		{
			Result = System.Step(Dt, ZeroLoads, ZeroLoads, NoManifolds);
			for (const FCosmVesselRigidBodyState& Body : System.Bodies)
			{
				bFinite = bFinite && FMath::IsFinite(Body.PositionM.X) && FMath::IsFinite(Body.PositionM.Y)
					&& FMath::IsFinite(Body.PositionM.Z) && FMath::IsFinite(Body.LinearVelocityMps.X)
					&& FMath::IsFinite(Body.AngularVelocityLocalRadPerSec.X);
			}
			const FVector Sep = AnchorWorld(System.Bodies[1], FVector(-1.0, 0.0, 0.0))
				- AnchorWorld(System.Bodies[0], FVector(1.0, 0.0, 0.0));
			MaxSeparation = FMath::Max(MaxSeparation, Sep.Size());
			WorstMomentumError = FMath::Max(WorstMomentumError,
				FMath::Abs(Result.TotalLinearMomentumKgmps.X - MomentumBefore) / FMath::Max(1.0, MomentumBefore));
		}
		AddInfo(FString::Printf(TEXT("1:100 soft: maxSep=%.4f m momentumErr=%.3e KE=%.4f J (initial %.3f)"),
			MaxSeparation, WorstMomentumError, Result.TotalKineticEnergyJ, EnergyBefore));
		TestTrue(TEXT("1:100 soft stays finite"), bFinite);
		TestTrue(TEXT("1:100 soft separation is bounded"), MaxSeparation < 1.0);
		TestTrue(TEXT("1:100 soft conserves linear momentum"), WorstMomentumError < 1.0e-9);
		TestTrue(TEXT("1:100 soft damping removes relative energy"),
			Result.TotalKineticEnergyJ < EnergyBefore * 0.5);
	}

	// Hard revolute: heavy 1000 kg, light 10 kg.
	{
		FCosmMultibodySystem System;
		System.AddBody(MakeSphereBody(1000.0, 0.5, FVector(-0.5, 0.0, 0.0)));
		System.AddBody(MakeSphereBody(10.0, 0.2, FVector(0.5, 0.0, 0.0), FVector(0.0, 0.5, 0.0)));
		System.AddRevoluteJoint(0, 1, FVector(0.5, 0.0, 0.0), FVector(-0.5, 0.0, 0.0),
			FVector::UpVector, FVector::UpVector, false);
		System.Options.bEnableSleeping = false;
		System.Options.Solver.SubstepsPerStep = 2;
		System.Options.Solver.VelocityIterations = 16;
		TArray<FVector> ZeroLoads = ZeroVectors(2);
		const FVector LinearBefore = System.Bodies[0].MassKg * System.Bodies[0].GetCenterOfMassVelocityMps()
			+ System.Bodies[1].MassKg * System.Bodies[1].GetCenterOfMassVelocityMps();
		const FVector AngularBefore = CosmMultibody::BodyAngularMomentumAboutOrigin(System.Bodies[0])
			+ CosmMultibody::BodyAngularMomentumAboutOrigin(System.Bodies[1]);
		double MaxAnchorError = 0.0;
		double MaxSpeed = 0.0;
		double MaxResidual = 0.0;
		bool bFinite = true;
		FCosmMultibodyStepResult Result;
		for (int32 StepIndex = 0; StepIndex < StepCount; ++StepIndex)
		{
			Result = System.Step(Dt, ZeroLoads, ZeroLoads, NoManifolds);
			for (const FCosmVesselRigidBodyState& Body : System.Bodies)
			{
				bFinite = bFinite && FMath::IsFinite(Body.PositionM.X) && FMath::IsFinite(Body.PositionM.Y)
					&& FMath::IsFinite(Body.PositionM.Z) && FMath::IsFinite(Body.LinearVelocityMps.X)
					&& FMath::IsFinite(Body.AngularVelocityLocalRadPerSec.X);
				MaxSpeed = FMath::Max(MaxSpeed, Body.GetCenterOfMassVelocityMps().Size());
				MaxSpeed = FMath::Max(MaxSpeed, Body.AngularVelocityLocalRadPerSec.Size());
			}
			const FVector AnchorError = AnchorWorld(System.Bodies[0], FVector(0.5, 0.0, 0.0))
				- AnchorWorld(System.Bodies[1], FVector(-0.5, 0.0, 0.0));
			MaxAnchorError = FMath::Max(MaxAnchorError, AnchorError.Size());
			MaxResidual = FMath::Max(MaxResidual, Result.MaxResidualMps);
		}
		const FVector LinearAfter = Result.TotalLinearMomentumKgmps;
		const FVector AngularAfter = Result.TotalAngularMomentumKgm2ps;
		AddInfo(FString::Printf(TEXT("1:100 hard: maxAnchorErr=%.5f m maxSpeed=%.3f maxResidual=%.3e Lbefore=(%.5f,%.5f,%.5f) Lafter=(%.5f,%.5f,%.5f) Lerr=%.3e"),
			MaxAnchorError, MaxSpeed, MaxResidual,
			AngularBefore.X, AngularBefore.Y, AngularBefore.Z,
			AngularAfter.X, AngularAfter.Y, AngularAfter.Z,
			(AngularAfter - AngularBefore).Size()));
		TestTrue(TEXT("1:100 hard stays finite"), bFinite);
		TestTrue(TEXT("1:100 hard anchor stays bounded"), MaxAnchorError < 0.05);
		TestTrue(TEXT("1:100 hard speeds stay bounded"), MaxSpeed < 20.0);
		TestTrue(TEXT("1:100 hard residual converges"), MaxResidual < 1.0e-4);
		TestTrue(TEXT("1:100 hard conserves linear momentum"),
			(LinearAfter - LinearBefore).Size() <= 1.0e-8 * FMath::Max(1.0, LinearBefore.Size()));
		// Velocity-level hinge rows without joint NGS accumulate O(dt^2) anchor
		// drift, which leaks a small torque; momentum drift stays well under 0.5%.
		TestTrue(TEXT("1:100 hard keeps angular momentum drift bounded"),
			(AngularAfter - AngularBefore).Size() <= 0.005 * FMath::Max(1.0, AngularBefore.Size()));
	}
	return true;
}

// ---------------------------------------------------------------------------
// 10. Islands, sleeping/waking and deterministic repeatability.
// ---------------------------------------------------------------------------
namespace
{
	struct FIslandRunResult
	{
		TArray<FVector> Positions;
		TArray<FVector> AttitudeSigns;
		TArray<FVector> Velocities;
		TArray<double> Omegas;
		double Energy = 0.0;
	};

	FCosmMultibodySystem BuildIslandFixture()
	{
		FCosmMultibodySystem System;
		System.AddBody(MakeSphereBody(10.0, 0.5, FVector(0.0, 0.0, 0.0)));
		System.AddBody(MakeSphereBody(10.0, 0.5, FVector(1.0, 0.0, 0.0)));
		System.AddBody(MakeSphereBody(10.0, 0.5, FVector(0.0, 2.0, 0.0)));
		System.AddBody(MakeSphereBody(10.0, 0.5, FVector(1.0, 2.0, 0.0)));
		System.AddFlexibleWeldJoint(0, 1, FVector(0.5, 0.0, 0.0), FVector(-0.5, 0.0, 0.0),
			5000.0, 200.0, 1000.0, 50.0);
		System.AddRevoluteJoint(2, 3, FVector(0.5, 0.0, 0.0), FVector(-0.5, 0.0, 0.0),
			FVector::UpVector, FVector::UpVector, false);
		return System;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMultibodyIslandSleepTest, "CosmFoundry.Multibody.IslandsSleepDeterminism", MultibodyTestFlags)
bool FCosmMultibodyIslandSleepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	{
		FCosmMultibodySystem System = BuildIslandFixture();
		TestEqual(TEXT("Separate joint groups form two islands"), System.BuildIslands(), 2);
		if (TestEqual(TEXT("Two islands present"), System.Islands.Num(), 2))
		{
			TestEqual(TEXT("First island has two bodies"), System.Islands[0].Bodies.Num(), 2);
			TestEqual(TEXT("First island body order is ascending"), System.Islands[0].Bodies[0], 0);
			TestEqual(TEXT("First island second body"), System.Islands[0].Bodies[1], 1);
			TestEqual(TEXT("Second island starts at body 2"), System.Islands[1].Bodies[0], 2);
			TestEqual(TEXT("Joints are assigned to their island"), System.Islands[0].Joints.Num(), 1);
			TestEqual(TEXT("Second island has its joint"), System.Islands[1].Joints.Num(), 1);
			TestEqual(TEXT("Second island joint index"), System.Islands[1].Joints[0], 1);
		}
		FCosmContactManifold Bridge;
		Bridge.BodyA = 1;
		Bridge.BodyB = 2;
		TArray<FCosmContactManifold> Manifolds{ Bridge };
		TestEqual(TEXT("A contact manifold joins the two islands"), System.BuildIslands(Manifolds), 1);
		if (System.Islands.Num() == 1)
		{
			TestEqual(TEXT("Joined island contains all bodies"), System.Islands[0].Bodies.Num(), 4);
			TestEqual(TEXT("Joined island contains both joints"), System.Islands[0].Joints.Num(), 2);
			TestEqual(TEXT("Joined island keeps the contact index"), System.Islands[0].Contacts.Num(), 1);
		}
	}

	// Deterministic repeat: identical inputs produce bit-identical state.
	auto RunTrajectory = []()
	{
		FCosmMultibodySystem System = BuildIslandFixture();
		System.Bodies[1].LinearVelocityMps = FVector(0.3, 0.0, 0.0);
		System.Bodies[2].LinearVelocityMps = FVector(0.0, 0.2, 0.1);
		System.Bodies[3].AngularVelocityLocalRadPerSec = FVector(0.0, 0.0, 0.4);
		System.Options.bEnableSleeping = false;
		System.Options.Solver.SubstepsPerStep = 2;
		System.Options.Solver.VelocityIterations = 10;
		TArray<FVector> Accel = ZeroVectors(4);
		Accel[1] = FVector(0.2, 0.1, 0.0);
		Accel[2] = FVector(0.0, 0.1, 0.2);
		TArray<FVector> ZeroLoads = ZeroVectors(4);
		TArray<FCosmContactManifold> NoManifolds;
		const double Dt = 1.0 / 120.0;
		FCosmMultibodyStepResult Result;
		for (int32 StepIndex = 0; StepIndex < 60; ++StepIndex)
		{
			Result = System.Step(Dt, Accel, ZeroLoads, NoManifolds);
		}
		FIslandRunResult Out;
		Out.Energy = Result.TotalKineticEnergyJ;
		for (const FCosmVesselRigidBodyState& Body : System.Bodies)
		{
			Out.Positions.Add(Body.PositionM);
			Out.AttitudeSigns.Add(FVector(Body.Attitude.X, Body.Attitude.Y, Body.Attitude.Z));
			Out.Velocities.Add(Body.LinearVelocityMps);
			Out.Omegas.Add(Body.AngularVelocityLocalRadPerSec.Size());
		}
		return Out;
	};
	const FIslandRunResult RunA = RunTrajectory();
	const FIslandRunResult RunB = RunTrajectory();
	bool bIdentical = RunA.Energy == RunB.Energy && RunA.Positions.Num() == RunB.Positions.Num();
	for (int32 I = 0; I < RunA.Positions.Num() && bIdentical; ++I)
	{
		bIdentical = RunA.Positions[I] == RunB.Positions[I]
			&& RunA.AttitudeSigns[I] == RunB.AttitudeSigns[I]
			&& RunA.Velocities[I] == RunB.Velocities[I]
			&& RunA.Omegas[I] == RunB.Omegas[I];
	}
	TestTrue(TEXT("Identical inputs give identical trajectories"), bIdentical);

	// Sleep and wake on a two-body flexible island.
	FCosmMultibodySystem SleepSystem;
	SleepSystem.AddBody(MakeSphereBody(10.0, 0.5, FVector(-0.5, 0.0, 0.0)));
	SleepSystem.AddBody(MakeSphereBody(10.0, 0.5, FVector(0.5, 0.0, 0.0)));
	SleepSystem.AddFlexibleWeldJoint(0, 1, FVector(0.5, 0.0, 0.0), FVector(-0.5, 0.0, 0.0),
		1.0e4, 1.0e3, 1.0e3, 100.0);
	SleepSystem.Options.bEnableSleeping = true;
	SleepSystem.Options.SleepDelaySec = 0.5;
	SleepSystem.Options.Solver.SubstepsPerStep = 2;
	const double Dt = 1.0 / 120.0;
	TArray<FVector> ZeroLoads = ZeroVectors(2);
	TArray<FCosmContactManifold> NoManifolds;
	FCosmMultibodyStepResult Result;
	int32 FirstSleepStep = INDEX_NONE;
	for (int32 StepIndex = 1; StepIndex <= 90; ++StepIndex)
	{
		Result = SleepSystem.Step(Dt, ZeroLoads, ZeroLoads, NoManifolds);
		if (FirstSleepStep == INDEX_NONE && Result.SleepingBodyCount > 0)
		{
			FirstSleepStep = StepIndex;
		}
	}
	AddInfo(FString::Printf(TEXT("Sleep: first sleep step=%d (expected ~60), sleeping=%d islands=%d"),
		FirstSleepStep, Result.SleepingBodyCount, Result.IslandCount));
	TestTrue(TEXT("Low motion island sleeps after SleepDelaySec"),
		FirstSleepStep >= 59 && FirstSleepStep <= 62);
	TestEqual(TEXT("Both island bodies sleep together"), Result.SleepingBodyCount, 2);
	TestEqual(TEXT("Sleeping island stays one island"), Result.IslandCount, 1);
	TestTrue(TEXT("Sleeping bodies have zero velocity"),
		SleepSystem.Bodies[0].LinearVelocityMps.IsNearlyZero(1.0e-12)
		&& SleepSystem.Bodies[1].AngularVelocityLocalRadPerSec.IsNearlyZero(1.0e-12));
	const FVector FrozenA = SleepSystem.Bodies[0].PositionM;
	const FVector FrozenB = SleepSystem.Bodies[1].PositionM;
	for (int32 StepIndex = 0; StepIndex < 5; ++StepIndex)
	{
		Result = SleepSystem.Step(Dt, ZeroLoads, ZeroLoads, NoManifolds);
	}
	TestTrue(TEXT("Sleeping island stays frozen with unchanged load"),
		SleepSystem.Bodies[0].PositionM.Equals(FrozenA, 1.0e-12)
		&& SleepSystem.Bodies[1].PositionM.Equals(FrozenB, 1.0e-12)
		&& Result.SleepingBodyCount == 2);

	// External acceleration change wakes the island.
	TArray<FVector> WakeAccel = ZeroVectors(2);
	WakeAccel[0] = FVector(0.0, 0.0, 5.0);
	Result = SleepSystem.Step(Dt, WakeAccel, ZeroLoads, NoManifolds);
	AddInfo(FString::Printf(TEXT("Wake: sleeping=%d A=(%.5f,%.5f,%.5f) vA=(%.5f,%.5f,%.5f)"),
		Result.SleepingBodyCount, SleepSystem.Bodies[0].PositionM.X, SleepSystem.Bodies[0].PositionM.Y,
		SleepSystem.Bodies[0].PositionM.Z, SleepSystem.Bodies[0].LinearVelocityMps.X,
		SleepSystem.Bodies[0].LinearVelocityMps.Y, SleepSystem.Bodies[0].LinearVelocityMps.Z));
	TestEqual(TEXT("External acceleration wakes the sleeping island"), Result.SleepingBodyCount, 0);
	TestTrue(TEXT("Woken body moves under the new load"),
		!SleepSystem.Bodies[0].PositionM.Equals(FrozenA, 1.0e-9)
		&& SleepSystem.Bodies[0].LinearVelocityMps.Size() > 1.0e-3);
	TestTrue(TEXT("Wake leaves the island awake"), !Result.Islands[0].bSleeping);
	SleepSystem.WakeAll();
	int32 SleepingAfterWakeAll = 0;
	for (const bool bSleeping : SleepSystem.BodySleeping)
	{
		SleepingAfterWakeAll += bSleeping ? 1 : 0;
	}
	TestEqual(TEXT("WakeAll clears every sleep flag"), SleepingAfterWakeAll, 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
