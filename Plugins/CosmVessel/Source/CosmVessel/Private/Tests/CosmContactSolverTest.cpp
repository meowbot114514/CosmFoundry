// S25 pure contact and constraint solver tests: analytic narrow phase,
// restitution, slope friction, hard stacking and soft landing convergence.
// No UWorld or actor is required.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmConstraintSolver.h"
#include "CosmContact.h"
#include "CosmInertia.h"
#include "CosmSurfaceContact.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselTypes.h"

namespace
{
	FCosmVesselRigidBodyState MakeContactTestSphereBody(double MassKg, double RadiusM, const FVector& PositionM, const FVector& VelocityMps = FVector::ZeroVector)
	{
		FCosmVesselRigidBodyState Body;
		Body.MassKg = MassKg;
		Body.PositionM = PositionM;
		Body.LinearVelocityMps = VelocityMps;
		Body.Attitude = FQuat::Identity;
		const double I = 0.4 * MassKg * RadiusM * RadiusM;
		Body.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(I, I, I));
		Body.InverseInertiaLocalKgM2 = Body.InertiaLocalKgM2.Inverse();
		return Body;
	}

	FCosmVesselRigidBodyState MakeContactTestBoxBody(double MassKg, const FVector& HalfExtentM, const FVector& PositionM, const FQuat& Attitude = FQuat::Identity)
	{
		FCosmVesselRigidBodyState Body;
		Body.MassKg = MassKg;
		Body.PositionM = PositionM;
		Body.Attitude = Attitude;
		const double Ix = MassKg / 3.0 * (HalfExtentM.Y * HalfExtentM.Y + HalfExtentM.Z * HalfExtentM.Z);
		const double Iy = MassKg / 3.0 * (HalfExtentM.X * HalfExtentM.X + HalfExtentM.Z * HalfExtentM.Z);
		const double Iz = MassKg / 3.0 * (HalfExtentM.X * HalfExtentM.X + HalfExtentM.Y * HalfExtentM.Y);
		Body.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(Ix, Iy, Iz));
		Body.InverseInertiaLocalKgM2 = Body.InertiaLocalKgM2.Inverse();
		return Body;
	}

	FCosmContactMaterial HardMaterial(double Friction, double Restitution = 0.0)
	{
		FCosmContactMaterial Material;
		Material.FrictionStatic = Friction;
		Material.FrictionDynamic = Friction;
		Material.Restitution = Restitution;
		return Material;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContactNarrowPhaseTest, "CosmFoundry.Contact.NarrowPhase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContactNarrowPhaseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FCosmContactMaterial Material = HardMaterial(0.6, 0.1);
	const FCosmPlane Plane{FVector::UpVector, 0.0};

	// Sphere-plane.
	{
		const FCosmContactManifold Sphere = CosmContact::MakeSpherePlaneManifold(
			0, FVector(0.0, 0.0, 0.48), FQuat::Identity, 0.5, Plane, Material, 10);
		TestEqual(TEXT("Sphere touching a plane yields one contact"), Sphere.Points.Num(), 1);
		if (Sphere.Points.Num() == 1)
		{
			const FCosmContactPoint& Point = Sphere.Points[0];
			TestEqual(TEXT("Sphere-plane separation is signed penetration"), Point.InitialSeparationM, -0.02, 1.0e-9);
			TestTrue(TEXT("Sphere-plane normal is the plane normal"), Sphere.Normal.Equals(FVector::UpVector, 1.0e-9));
			TestTrue(TEXT("Sphere contact anchor is on the lower surface"), Point.PointLocalM.Equals(FVector(0.0, 0.0, -0.5), 1.0e-9));
			TestEqual(TEXT("Sphere feature id follows the requested base"), Point.FeatureId, 10);
		}
		const FCosmContactManifold Clear = CosmContact::MakeSpherePlaneManifold(
			0, FVector(0.0, 0.0, 0.6), FQuat::Identity, 0.5, Plane, Material);
		TestEqual(TEXT("Separated sphere has no manifold"), Clear.Points.Num(), 0);
	}

	// Box-plane: a flat box has four touching bottom vertices.
	{
		const FCosmContactManifold Box = CosmContact::MakeBoxPlaneManifold(
			0, FVector(0.0, 0.0, 0.20), FQuat::Identity, FVector(0.5, 0.5, 0.25), Plane, Material, 100);
		TestEqual(TEXT("Flat box-plane manifold keeps four points"), Box.Points.Num(), 4);
		TSet<int32> Features;
		for (const FCosmContactPoint& Point : Box.Points)
		{
			TestEqual(TEXT("Box bottom face separation"), Point.InitialSeparationM, -0.05, 1.0e-9);
			TestEqual(TEXT("Box contact point is on the bottom face"), Point.PointLocalM.Z, -0.25, 1.0e-9);
			Features.Add(Point.FeatureId);
		}
		TestEqual(TEXT("Box feature ids are distinct"), Features.Num(), 4);
		const FCosmContactManifold BoxClear = CosmContact::MakeBoxPlaneManifold(
			0, FVector(0.0, 0.0, 0.30), FQuat::Identity, FVector(0.5, 0.5, 0.25), Plane, Material);
		TestEqual(TEXT("Separated box has no manifold"), BoxClear.Points.Num(), 0);

		// A tilted box keeps at most four deepest corners.
		const FCosmContactManifold Tilted = CosmContact::MakeBoxPlaneManifold(
			0, FVector(0.0, 0.0, 0.45), FQuat(FVector::RightVector, 0.5), FVector(0.5, 0.5, 0.25), Plane, Material);
		TestTrue(TEXT("Tilted box manifold is capped at four points"), Tilted.Points.Num() >= 1 && Tilted.Points.Num() <= 4);
		for (int32 I = 1; I < Tilted.Points.Num(); ++I)
		{
			TestTrue(TEXT("Tilted box points are sorted deepest first"),
				Tilted.Points[I - 1].InitialSeparationM <= Tilted.Points[I].InitialSeparationM + 1.0e-12);
		}
	}

	// Sphere-sphere.
	{
		const FCosmContactManifold Pair = CosmContact::MakeSphereSphereManifold(
			0, FVector(0.0, 0.0, 1.0), FQuat::Identity, 0.5,
			1, FVector(0.0, 0.0, 0.2), FQuat::Identity, 0.5, Material, 30);
		TestEqual(TEXT("Sphere-sphere touching pair yields one point"), Pair.Points.Num(), 1);
		if (Pair.Points.Num() == 1)
		{
			TestTrue(TEXT("Sphere-sphere normal points from B to A"), Pair.Normal.Equals(FVector::UpVector, 1.0e-9));
			TestEqual(TEXT("Sphere-sphere separation"), Pair.Points[0].InitialSeparationM, -0.2, 1.0e-9);
			TestTrue(TEXT("Sphere-sphere anchor on A faces B"), Pair.Points[0].PointLocalM.Equals(FVector(0.0, 0.0, -0.5), 1.0e-9));
			TestTrue(TEXT("Sphere-sphere anchor on B faces A"), Pair.Points[0].PointLocalBM.Equals(FVector(0.0, 0.0, 0.5), 1.0e-9));
		}
	}

	// Sphere-box.
	{
		const FCosmContactManifold Hit = CosmContact::MakeSphereBoxManifold(
			0, FVector(1.4, 0.0, 0.0), FQuat::Identity, 0.5,
			1, FVector::ZeroVector, FQuat::Identity, FVector(1.0, 1.0, 1.0), Material, 50);
		TestEqual(TEXT("Sphere-box overlap yields one point"), Hit.Points.Num(), 1);
		if (Hit.Points.Num() == 1)
		{
			TestTrue(TEXT("Sphere-box normal points out of the +X face"), Hit.Normal.Equals(FVector::ForwardVector, 1.0e-9));
			TestEqual(TEXT("Sphere-box separation"), Hit.Points[0].InitialSeparationM, -0.1, 1.0e-9);
			TestTrue(TEXT("Sphere-box box anchor on face"), Hit.Points[0].PointLocalBM.Equals(FVector(1.0, 0.0, 0.0), 1.0e-9));
			TestTrue(TEXT("Sphere-box sphere anchor on near side"), Hit.Points[0].PointLocalM.Equals(FVector(-0.5, 0.0, 0.0), 1.0e-9));
		}
		const FCosmContactManifold Miss = CosmContact::MakeSphereBoxManifold(
			0, FVector(2.0, 0.0, 0.0), FQuat::Identity, 0.5,
			1, FVector::ZeroVector, FQuat::Identity, FVector(1.0, 1.0, 1.0), Material);
		TestEqual(TEXT("Separated sphere-box has no manifold"), Miss.Points.Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContactRestitutionTest, "CosmFoundry.Contact.Restitution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContactRestitutionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double RadiusM = 0.5;
	const double MassKg = 2.0;
	const double Dt = 1.0 / 120.0;
	const FCosmPlane Plane{FVector::UpVector, 0.0};
	const FCosmContactMaterial Material = HardMaterial(0.0, 0.5);

	auto Bounce = [&](double Restitution, double IncomingMps)
	{
		FCosmConstraintSolver Solver;
		FCosmConstraintSolverOptions Options;
		Options.SubstepsPerStep = 1;
		Options.VelocityIterations = 4;
		Options.PositionIterations = 0;
		Options.bWarmStart = false;
		Options.RestitutionVelocityThresholdMps = 0.5;
		Solver.SetOptions(Options);

		FCosmContactMaterial LocalMaterial = Material;
		LocalMaterial.Restitution = Restitution;
		FCosmVesselRigidBodyState Body = MakeContactTestSphereBody(MassKg, RadiusM, FVector(0.0, 0.0, RadiusM - 0.01), FVector(0.0, 0.0, IncomingMps));
		TArray<FCosmVesselRigidBodyState*> Bodies{ &Body };
		TArray<FCosmContactManifold> Manifolds;
		Manifolds.Add(CosmContact::MakeSpherePlaneManifold(0, Body.PositionM, Body.Attitude, RadiusM, Plane, LocalMaterial));
		const TArray<FVector> Accel = { FVector::ZeroVector };
		const TArray<FVector> Torque = { FVector::ZeroVector };
		const TArray<bool> Damping = { false };
		const FCosmContactStepResult Result = Solver.Step(Dt, Bodies, Manifolds, Accel, Torque, Damping, nullptr);
		TestEqual(TEXT("Bounce scenario registers one active contact"), Result.ActiveContactPoints, 1);
		return Body.LinearVelocityMps.Z;
	};

	const double OutgoingHalf = Bounce(0.5, -10.0);
	TestTrue(TEXT("Restitution 0.5 reflects -10 m/s to +5 m/s"), FMath::IsNearlyEqual(OutgoingHalf, 5.0, 1.0e-9));
	const double OutgoingRest = Bounce(0.0, -10.0);
	TestTrue(TEXT("Restitution 0 absorbs the normal approach"), FMath::IsNearlyEqual(OutgoingRest, 0.0, 1.0e-9));
	const double OutgoingSlow = Bounce(0.5, -0.1);
	TestTrue(TEXT("Below the restitution threshold the contact does not bounce"), FMath::IsNearlyEqual(OutgoingSlow, 0.0, 1.0e-9));
	TestTrue(TEXT("Restitution never adds kinetic energy"), FMath::Abs(OutgoingHalf) <= 10.0 + 1.0e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContactInclineFrictionTest, "CosmFoundry.Contact.InclineFriction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContactInclineFrictionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr double MassKg = 5.0;
	const double Gravity = 9.80665;
	const FVector HalfExtent(0.35, 0.35, 0.10);
	const FVector GravityAccel(0.0, 0.0, -Gravity);
	const double Dt = 1.0 / 120.0;

	auto RunSlope = [&](double AngleRad, double MuStatic, double MuDynamic, int32 Steps)
	{
		FCosmConstraintSolver Solver;
		FCosmConstraintSolverOptions Options;
		Options.SubstepsPerStep = 2;
		Options.VelocityIterations = 8;
		Options.PositionIterations = 2;
		Options.PenetrationSlopM = 0.005;
		Options.bWarmStart = true;
		Solver.SetOptions(Options);

		const FVector Normal = FVector(FMath::Sin(AngleRad), 0.0, FMath::Cos(AngleRad));
		const FVector Downhill = FVector(FMath::Cos(AngleRad), 0.0, -FMath::Sin(AngleRad));
		const FQuat Attitude(FVector::RightVector, AngleRad);
		FCosmVesselRigidBodyState Body = MakeContactTestBoxBody(MassKg, HalfExtent, Normal * HalfExtent.Z, Attitude);
		const FVector InitialCenter = Body.GetCenterOfMassPositionM();

		FCosmContactMaterial Material;
		Material.FrictionStatic = MuStatic;
		Material.FrictionDynamic = MuDynamic;
		const FCosmPlane Plane{ Normal, 0.0 };
		TArray<FCosmVesselRigidBodyState*> Bodies{ &Body };
		const TArray<FVector> Accel = { GravityAccel };
		const TArray<FVector> Torque = { FVector::ZeroVector };
		const TArray<bool> Damping = { false };
		FCosmConstraintSolverCache Cache;
		double MaxPenetration = 0.0;
		for (int32 StepIndex = 0; StepIndex < Steps; ++StepIndex)
		{
			TArray<FCosmContactManifold> Manifolds;
			Manifolds.Add(CosmContact::MakeBoxPlaneManifold(
				0, Body.PositionM, Body.Attitude, HalfExtent, Plane, Material, 0));
			const FCosmContactStepResult StepResult = Solver.Step(
				Dt, Bodies, Manifolds, Accel, Torque, Damping, &Cache);
			MaxPenetration = FMath::Max(MaxPenetration, StepResult.MaxPenetrationM);
		}
		return TPair<FCosmVesselRigidBodyState, double>(Body, MaxPenetration);
	};

	// Static friction: tan(20 deg) = 0.364 < mu_s = 0.5, so the block stays put.
	{
		const double Angle = FMath::DegreesToRadians(20.0);
		const TPair<FCosmVesselRigidBodyState, double> Result = RunSlope(Angle, 0.5, 0.3, 120);
		const FVector Normal(FMath::Sin(Angle), 0.0, FMath::Cos(Angle));
		const FVector Downhill(FMath::Cos(Angle), 0.0, -FMath::Sin(Angle));
		const double SlideDistance = FVector::DotProduct(Result.Key.PositionM - Normal * 0.10, Downhill);
		AddInfo(FString::Printf(TEXT("Incline static: slide=%.5f m speed=%.5f m/s vel=%s pos=%s"), SlideDistance, Result.Key.LinearVelocityMps.Size(), *Result.Key.LinearVelocityMps.ToString(), *Result.Key.PositionM.ToString()));
		TestTrue(TEXT("Static friction keeps the block on the 20 degree slope"),
			FMath::Abs(SlideDistance) < 0.05 && Result.Key.LinearVelocityMps.Size() < 0.05);
	}

	// Kinetic friction: tan(35 deg) = 0.700 > mu_s, sliding acceleration uses mu_d = 0.3.
	{
		const double Angle = FMath::DegreesToRadians(35.0);
		constexpr int32 Steps = 120;
		const TPair<FCosmVesselRigidBodyState, double> Result = RunSlope(Angle, 0.5, 0.3, Steps);
		const FVector Downhill(FMath::Cos(Angle), 0.0, -FMath::Sin(Angle));
		const double TimeSec = Steps * Dt;
		const double ExpectedAccel = Gravity * (FMath::Sin(Angle) - 0.3 * FMath::Cos(Angle));
		const double SlidingSpeed = FVector::DotProduct(Result.Key.LinearVelocityMps, Downhill);
		TestTrue(FString::Printf(TEXT("Kinetic slope speed follows g(sin - mu_d cos): %.3f vs %.3f"), SlidingSpeed, ExpectedAccel * TimeSec),
			FMath::Abs(SlidingSpeed - ExpectedAccel * TimeSec) < 0.08 * ExpectedAccel * TimeSec);
		TestTrue(TEXT("Hard slope contact does not blow through the plane"), Result.Value < 0.03);
		const double Tilt = Result.Key.Attitude.AngularDistance(FQuat(FVector::RightVector, Angle));
		TestTrue(TEXT("Box does not tip while sliding"), Tilt < 0.25);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContactSphereStackTest, "CosmFoundry.Contact.SphereStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContactSphereStackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr double Gravity = 9.80665;
	const double RadiusM = 0.5;
	const double Dt = 1.0 / 120.0;
	const FCosmContactMaterial Material = HardMaterial(0.8, 0.0);
	const FCosmPlane Plane{FVector::UpVector, 0.0};

	FCosmVesselRigidBodyState Bottom = MakeContactTestSphereBody(4.0, RadiusM, FVector(0.0, 0.0, RadiusM));
	FCosmVesselRigidBodyState Top = MakeContactTestSphereBody(1.0, RadiusM, FVector(0.0, 0.0, 3.0 * RadiusM));
	TArray<FCosmVesselRigidBodyState*> Bodies{ &Bottom, &Top };

	FCosmConstraintSolver Solver;
	FCosmConstraintSolverOptions Options;
	Options.SubstepsPerStep = 2;
	Options.VelocityIterations = 10;
	Options.PositionIterations = 3;
	Options.PenetrationSlopM = 0.002;
	Options.PositionCorrectionBeta = 0.25;
	Options.bWarmStart = true;
	Solver.SetOptions(Options);

	FCosmConstraintSolverCache Cache;
	const TArray<FVector> Accel = { FVector(0.0, 0.0, -Gravity), FVector(0.0, 0.0, -Gravity) };
	const TArray<FVector> Torque = { FVector::ZeroVector, FVector::ZeroVector };
	const TArray<bool> Damping = { false, false };
	const FVector InitialBottom = Bottom.PositionM;
	const FVector InitialTop = Top.PositionM;
	double MaxPenetration = 0.0;
	constexpr int32 Steps = 1200; // 10 seconds at 120 Hz
	for (int32 StepIndex = 0; StepIndex < Steps; ++StepIndex)
	{
		TArray<FCosmContactManifold> Manifolds;
		Manifolds.Add(CosmContact::MakeSpherePlaneManifold(
			0, Bottom.PositionM, Bottom.Attitude, RadiusM, Plane, Material, 0));
		Manifolds.Add(CosmContact::MakeSphereSphereManifold(
			1, Top.PositionM, Top.Attitude, RadiusM,
			0, Bottom.PositionM, Bottom.Attitude, RadiusM, Material, 100));
		const FCosmContactStepResult StepResult = Solver.Step(
			Dt, Bodies, Manifolds, Accel, Torque, Damping, &Cache);
		MaxPenetration = FMath::Max(MaxPenetration, StepResult.MaxPenetrationM);
	}
	AddInfo(FString::Printf(TEXT("Sphere stack after 10 s: bottom=%s top=%s vBot=%.4f vTop=%.4f maxPen=%.4f"),
		*Bottom.PositionM.ToString(), *Top.PositionM.ToString(),
		Bottom.LinearVelocityMps.Size(), Top.LinearVelocityMps.Size(), MaxPenetration));
	TestTrue(TEXT("Bottom sphere stays near its resting height"), FMath::Abs(Bottom.PositionM.Z - RadiusM) < 0.03);
	TestTrue(TEXT("Top sphere stays stacked near its resting height"), FMath::Abs(Top.PositionM.Z - 3.0 * RadiusM) < 0.05);
	TestTrue(TEXT("Spheres do not slide sideways"), FVector2D(Bottom.PositionM.X - InitialBottom.X, Bottom.PositionM.Y - InitialBottom.Y).Size() < 0.02
		&& FVector2D(Top.PositionM.X - InitialTop.X, Top.PositionM.Y - InitialTop.Y).Size() < 0.05);
	TestTrue(TEXT("Stack settles without residual velocity"), Bottom.LinearVelocityMps.Size() < 0.05 && Top.LinearVelocityMps.Size() < 0.05);
	TestTrue(TEXT("Hard contact penetration stays bounded"), MaxPenetration < 0.04);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContactSoftPodConvergenceTest, "CosmFoundry.Contact.SoftPodConvergence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContactSoftPodConvergenceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr double MassKg = 1000.0;
	constexpr double Gravity = 9.80665;
	const double Dt = 1.0 / 120.0;
	const FVector Up(0.0, 0.0, 1.0);
	const TArray<FVector> Feet = {
		FVector(1.0, 1.0, -1.0), FVector(1.0, -1.0, -1.0),
		FVector(-1.0, 1.0, -1.0), FVector(-1.0, -1.0, -1.0) };
	const FCosmPlane Plane{Up, 0.0};
	const FCosmContactMaterial BaseMaterial = HardMaterial(0.8, 0.0);

	struct FResult
	{
		double PeakCompressionM = 0.0;
		double TotalNormalImpulseNs = 0.0;
		double FinalAverageCompressionM = 0.0;
		double FinalTiltRad = 0.0;
	};
	auto Drop = [&](int32 Substeps)
	{
		FCosmVesselRigidBodyState Body;
		Body.MassKg = MassKg;
		Body.PositionM = FVector(0.0, 0.0, 2.0);
		Body.LinearVelocityMps = FVector(0.0, 0.0, -1.0);
		Body.Attitude = FQuat(FVector::RightVector, 0.05);
		Body.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(800.0, 800.0, 1400.0));
		Body.InverseInertiaLocalKgM2 = Body.InertiaLocalKgM2.Inverse();

		FCosmConstraintSolver Solver;
		FCosmConstraintSolverOptions Options;
		Options.SubstepsPerStep = Substeps;
		Options.VelocityIterations = 8;
		Options.PositionIterations = 0;
		Options.bWarmStart = true;
		Solver.SetOptions(Options);

		FCosmContactMaterial Soft = BaseMaterial;
		Soft.StiffnessNPerM = MassKg * 60.0 * 0.45 / static_cast<double>(Feet.Num());
		Soft.DampingNsPerM = MassKg * 15.5 * 1.35 / static_cast<double>(Feet.Num());
		FCosmContactManifold Contacts;
		Contacts.BodyA = 0;
		Contacts.BodyB = INDEX_NONE;
		Contacts.Normal = Up;
		Contacts.PlaneOffset = Plane.Offset;
		Contacts.Material = Soft;
		for (int32 FootIndex = 0; FootIndex < Feet.Num(); ++FootIndex)
		{
			FCosmContactPoint Point;
			Point.FeatureId = FootIndex;
			Point.PointLocalM = Feet[FootIndex];
			Contacts.Points.Add(Point);
		}

		TArray<FCosmVesselRigidBodyState*> Bodies{ &Body };
		TArray<FCosmContactManifold> Manifolds{ Contacts };
		const TArray<FVector> Accel = { FVector(0.0, 0.0, -Gravity) };
		const TArray<FVector> Torque = { FVector::ZeroVector };
		const TArray<bool> Damping = { false };
		FCosmConstraintSolverCache Cache;

		FResult Out;
		constexpr int32 Steps = 4 * 120;
		double CompressionSum = 0.0;
		int32 CompressionSamples = 0;
		for (int32 StepIndex = 0; StepIndex < Steps; ++StepIndex)
		{
			const FCosmContactStepResult StepResult = Solver.Step(
				Dt, Bodies, Manifolds, Accel, Torque, Damping, &Cache);
			Out.TotalNormalImpulseNs += StepResult.TotalNormalImpulseNs;
			double Deepest = 0.0;
			double Average = 0.0;
			for (const FVector& Foot : Feet)
			{
				const FVector WorldFoot = Body.PositionM + Body.Attitude.RotateVector(Foot);
				const double Depth = -(FVector::DotProduct(WorldFoot, Up) - Plane.Offset);
				Deepest = FMath::Max(Deepest, Depth);
				Average += Depth / static_cast<double>(Feet.Num());
			}
			Out.PeakCompressionM = FMath::Max(Out.PeakCompressionM, Deepest);
			if (StepIndex >= Steps - 120)
			{
				CompressionSum += Average;
				++CompressionSamples;
			}
		}
		Out.FinalAverageCompressionM = CompressionSum / FMath::Max(CompressionSamples, 1);
		Out.FinalTiltRad = Body.Attitude.AngularDistance(FQuat::Identity);
		return Out;
	};

	const FResult Coarse = Drop(1);
	const FResult Fine = Drop(2);
	const double ExpectedCompression = Gravity / (60.0 * 0.45);
	AddInfo(FString::Printf(TEXT("Soft pod: 120 Hz peak=%.5f m impulse=%.1f Ns final=%.4f m; 240 Hz peak=%.5f m impulse=%.1f Ns final=%.4f m; expected=%.4f m"),
		Coarse.PeakCompressionM, Coarse.TotalNormalImpulseNs, Coarse.FinalAverageCompressionM,
		Fine.PeakCompressionM, Fine.TotalNormalImpulseNs, Fine.FinalAverageCompressionM, ExpectedCompression));
	TestTrue(TEXT("Soft pod compresses and settles"),
		Fine.PeakCompressionM > 0.2 && Fine.PeakCompressionM < 0.6);
	TestTrue(TEXT("Peak compression converges within 2% between 120 and 240 Hz"),
		FMath::Abs(Coarse.PeakCompressionM - Fine.PeakCompressionM) < 0.02 * Fine.PeakCompressionM);
	TestTrue(TEXT("Normal impulse converges within 2% between 120 and 240 Hz"),
		FMath::Abs(Coarse.TotalNormalImpulseNs - Fine.TotalNormalImpulseNs) < 0.02 * Fine.TotalNormalImpulseNs);
	TestTrue(TEXT("Equilibrium compression matches g / (60 * LegSpringScale)"),
		FMath::Abs(Fine.FinalAverageCompressionM - ExpectedCompression) < 0.03);
	TestTrue(TEXT("Soft four-foot pod does not tip over"), Fine.FinalTiltRad < 0.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSampledFootTest, "CosmFoundry.Contact.SampledFoot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSampledFootTest::RunTest(const FString& Parameters)
{
	const FVector Drift(0, 100, 0);
	auto Body = MakeContactTestSphereBody(1000, 1, FVector::ZeroVector, Drift);
	FCosmContactManifold Feet;
	Feet.BodyA = 0;
	Feet.Material.StiffnessNPerM = 30000;
	Feet.Material.DampingNsPerM = 6000;
	Feet.Points.AddDefaulted(2);
	Feet.Points[0].PointLocalM = FVector(-1, 0, 0);
	Feet.Points[1].PointLocalM = FVector(1, 0, 0);
	Feet.Points[1].FeatureId = 1;
	const FVector Slope(0.6, 0, 0.8);
	int32 Queries = 0;
	double LastTime = 0;
	Feet.SampleFloor = [&](const FVector& Tip, double Time, FVector& Point, FVector& Normal, FVector& Velocity)
	{
		++Queries;
		LastTime = Time;
		Normal = Slope;
		Point = FVector(-1, 0, 0.1);
		Velocity = Drift;
		return true;
	};
	FCosmConstraintSolver Solver;
	FCosmConstraintSolverOptions Options;
	Options.SubstepsPerStep = 2;
	Solver.SetOptions(Options);
	TArray<FCosmVesselRigidBodyState*> Bodies{ &Body };
	TArray<FCosmContactManifold> Manifolds{ Feet };
	TArray<FVector> Zero{ FVector::ZeroVector };
	TArray<bool> Damping{ false };
	const auto Result = Solver.Step(0.01, Bodies, Manifolds, Zero, Zero, Damping, nullptr);
	TestEqual(TEXT("One query per tip per substep"), Queries, 4);
	TestEqual(TEXT("Second sample epoch"), LastTime, 0.005, 1.e-9);
	if (!TestEqual(TEXT("Only uphill foot strikes"), Result.Events.Num(), 1)) { return false; }
	TestTrue(TEXT("Co-moving impact has no slip"), Result.Events[0].RelativeVelocityWorldMps.IsNearlyZero());
	TestTrue(TEXT("Normal impulse follows sampled slope"), Result.PointResults[0].TotalNormalImpulseWorldNs.GetSafeNormal().Equals(Slope));
	TestFalse(TEXT("Downhill foot carries no load"), Result.PointResults[1].bHadContact);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContactSoftEquilibriumNgsTest, "CosmFoundry.Contact.SoftEquilibriumAndNgs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContactSoftEquilibriumNgsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr double MassKg = 10.0;
	constexpr double Gravity = 9.80665;
	const double Dt = 1.0 / 120.0;

	// Soft single-DOF equilibrium: implicit spring/damper settles at delta = mg/k.
	{
		FCosmVesselRigidBodyState Body = MakeContactTestSphereBody(MassKg, 0.1, FVector::ZeroVector);
		// Use a point anchor at the reference origin so the expected penetration
		// is directly g / (k/m), independent of the sphere radius.
		Body.CenterOfMassLocalM = FVector::ZeroVector;
		FCosmContactMaterial Soft;
		Soft.FrictionStatic = 0.8;
		Soft.FrictionDynamic = 0.8;
		Soft.StiffnessNPerM = MassKg * 60.0;
		Soft.DampingNsPerM = MassKg * 15.5;
		FCosmContactManifold Contact;
		Contact.BodyA = 0;
		Contact.BodyB = INDEX_NONE;
		Contact.Normal = FVector::UpVector;
		Contact.PlaneOffset = 0.0;
		Contact.Material = Soft;
		FCosmContactPoint Point;
		Point.FeatureId = 0;
		Point.PointLocalM = FVector::ZeroVector;
		Contact.Points.Add(Point);

		FCosmConstraintSolver Solver;
		FCosmConstraintSolverOptions Options;
		Options.SubstepsPerStep = 2;
		Options.VelocityIterations = 6;
		Options.PositionIterations = 0;
		Options.bWarmStart = true;
		Solver.SetOptions(Options);
		FCosmConstraintSolverCache Cache;
		TArray<FCosmVesselRigidBodyState*> Bodies{ &Body };
		TArray<FCosmContactManifold> Manifolds{ Contact };
		const TArray<FVector> Accel = { FVector(0.0, 0.0, -Gravity) };
		const TArray<FVector> Torque = { FVector::ZeroVector };
		const TArray<bool> Damping = { false };
		for (int32 StepIndex = 0; StepIndex < 720; ++StepIndex) // 6 s
		{
			Solver.Step(Dt, Bodies, Manifolds, Accel, Torque, Damping, &Cache);
		}
		const double ExpectedCompression = Gravity / 60.0;
		AddInfo(FString::Printf(TEXT("Soft SDOF equilibrium: z=%.5f m v=%.5f m/s expected=%.5f m"),
			Body.PositionM.Z, Body.LinearVelocityMps.Z, -ExpectedCompression));
		TestTrue(TEXT("Soft contact settles at mg/k compression"),
			FMath::Abs(Body.PositionM.Z + ExpectedCompression) < 0.005);
		TestTrue(TEXT("Soft contact comes to rest"), Body.LinearVelocityMps.Size() < 0.02);
	}

	// Hard-contact NGS position correction reduces penetration without adding
	// physical velocity (split-impulse style).
	{
		const double InitialPenetration = 0.05;
		FCosmVesselRigidBodyState Body = MakeContactTestSphereBody(MassKg, 0.1, FVector(0.0, 0.0, -InitialPenetration));
		Body.CenterOfMassLocalM = FVector::ZeroVector;
		FCosmContactManifold Contact;
		Contact.BodyA = 0;
		Contact.BodyB = INDEX_NONE;
		Contact.Normal = FVector::UpVector;
		Contact.PlaneOffset = 0.0;
		Contact.Material = HardMaterial(0.8, 0.0);
		FCosmContactPoint Point;
		Point.FeatureId = 0;
		Point.PointLocalM = FVector::ZeroVector;
		Contact.Points.Add(Point);

		FCosmConstraintSolver Solver;
		FCosmConstraintSolverOptions Options;
		Options.SubstepsPerStep = 1;
		Options.VelocityIterations = 4;
		Options.PositionIterations = 4;
		Options.PenetrationSlopM = 0.005;
		Options.PositionCorrectionBeta = 0.8;
		Options.MaxPositionCorrectionM = 0.2;
		Solver.SetOptions(Options);
		TArray<FCosmVesselRigidBodyState*> Bodies{ &Body };
		TArray<FCosmContactManifold> Manifolds{ Contact };
		const TArray<FVector> Accel = { FVector::ZeroVector };
		const TArray<FVector> Torque = { FVector::ZeroVector };
		const TArray<bool> Damping = { false };
		const FCosmContactStepResult Result = Solver.Step(
			Dt, Bodies, Manifolds, Accel, Torque, Damping, nullptr);
		AddInfo(FString::Printf(TEXT("NGS hard contact: z=%.5f m vel=%.3e residual=%.3e"), Body.PositionM.Z,
			Body.LinearVelocityMps.Size(), Result.MaxResidualMps));
		TestTrue(TEXT("NGS leaves penetration within the slop bound"),
			Body.PositionM.Z > -0.01 && Body.PositionM.Z < 0.0);
		TestTrue(TEXT("NGS position correction does not inject linear velocity"),
			Body.LinearVelocityMps.Size() < 1.0e-12);
		TestTrue(TEXT("NGS position correction does not inject angular velocity"),
			Body.AngularVelocityLocalRadPerSec.Size() < 1.0e-12);
	}

	// Six-DOF fixed-joint rows (S26 foundation): two bodies with coincident
	// offset anchors close relative anchor velocity under linear rows and close
	// relative angular velocity under angular rows.
	{
		FCosmVesselRigidBodyState A = MakeContactTestSphereBody(2.0, 0.5, FVector(-1.0, 0.0, 0.0), FVector(0.0, 2.0, 0.0));
		FCosmVesselRigidBodyState B = MakeContactTestSphereBody(1.0, 0.5, FVector(1.0, 0.0, 0.0), FVector(0.0, -1.0, 0.0));
		TArray<FCosmVesselRigidBodyState*> Bodies{ &A, &B };
		TArray<FCosmConstraintRow> Rows;
		CosmAddFixedJointRows(Rows, 0, 1, FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0));
		FCosmConstraintSolver Solver;
		FCosmConstraintSolverOptions Options;
		Options.SubstepsPerStep = 2;
		Options.VelocityIterations = 12;
		Options.PositionIterations = 0;
		Options.bWarmStart = false;
		Solver.SetOptions(Options);
		TArray<FCosmContactManifold> NoContacts;
		const TArray<FVector> Accel = { FVector::ZeroVector, FVector::ZeroVector };
		const TArray<FVector> Torque = { FVector::ZeroVector, FVector::ZeroVector };
		const TArray<bool> Damping = { false, false };
		const FCosmContactStepResult StepResult = Solver.Step(
			Dt, Bodies, NoContacts, Accel, Torque, Damping, nullptr, &Rows);
		const FVector RelLinear = A.GetPointVelocityMps(FVector(1.0, 0.0, 0.0))
			- B.GetPointVelocityMps(FVector(-1.0, 0.0, 0.0));
		AddInfo(FString::Printf(TEXT("Fixed joint rows: residual=%.3e relLinear=%s mag=%.3e"),
			StepResult.MaxResidualMps, *RelLinear.ToString(), RelLinear.Size()));
		TestTrue(TEXT("Fixed-joint linear/angular rows converge to zero residual"),
			StepResult.MaxResidualMps < 1.0e-6);
		TestTrue(TEXT("Fixed-joint rows keep post-step anchor drift small"), RelLinear.Size() < 0.05);

		A = MakeContactTestSphereBody(2.0, 0.5, FVector::ZeroVector);
		B = MakeContactTestSphereBody(1.0, 0.5, FVector::ZeroVector);
		A.AngularVelocityLocalRadPerSec = FVector(0.0, 0.0, 0.5);
		B.AngularVelocityLocalRadPerSec = FVector(0.0, 0.0, -0.5);
		Bodies = { &A, &B };
		Rows.Reset();
		CosmAddFixedJointRows(Rows, 0, 1, FVector::ZeroVector, FVector::ZeroVector);
		Solver.Step(Dt, Bodies, NoContacts, Accel, Torque, Damping, nullptr, &Rows);
		const FVector RelAngular = A.AngularVelocityLocalRadPerSec - B.AngularVelocityLocalRadPerSec;
		TestTrue(TEXT("Fixed-joint angular rows close relative angular velocity"), RelAngular.Size() < 1.0e-6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContactRotatingSurfaceTest, "CosmFoundry.Contact.RotatingSurface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContactRotatingSurfaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double Dt = 1.0 / 120.0;
	const double Gravity = 9.80665;
	const FCosmContactMaterial Material = HardMaterial(0.8, 0.0);
	const FCosmPlane Plane{ FVector::UpVector, 0.0 };

	auto Run = [&](const FVector& SurfaceAngularVelocity, FCosmVesselRigidBodyState& OutBody,
		double& OutMaxPenetration, double& OutNormalImpulse)
	{
		FCosmVesselRigidBodyState Body = MakeContactTestSphereBody(1.0, 0.5, FVector(2.0, 0.0, 0.5));
		TArray<FCosmVesselRigidBodyState*> Bodies{ &Body };
		TArray<FCosmContactManifold> Manifolds;
		Manifolds.AddDefaulted();
		const TArray<FVector> Accel = { FVector(0.0, 0.0, -Gravity) };
		const TArray<FVector> Torque = { FVector::ZeroVector };
		const TArray<bool> Damping = { false };
		FCosmConstraintSolver Solver;
		FCosmConstraintSolverOptions Options;
		Options.SubstepsPerStep = 2;
		Options.VelocityIterations = 10;
		Options.PositionIterations = 2;
		Options.bWarmStart = true;
		Solver.SetOptions(Options);
		FCosmConstraintSolverCache Cache;
		OutMaxPenetration = 0.0;
		OutNormalImpulse = 0.0;
		for (int32 StepIndex = 0; StepIndex < 60; ++StepIndex)
		{
			// Rebuild the sphere-plane manifold from the current pose, matching
			// the per-step narrow phase contract for a rolling contact.
			Manifolds[0] = CosmContact::MakeSpherePlaneManifold(
				0, Body.PositionM, Body.Attitude, 0.5, Plane, Material, 7);
			Manifolds[0].StaticSurfaceAngularVelocity = SurfaceAngularVelocity;
			if (Manifolds[0].Points.IsEmpty())
			{
				continue;
			}
			const FCosmContactStepResult Result = Solver.Step(
				Dt, Bodies, Manifolds, Accel, Torque, Damping, &Cache);
			OutMaxPenetration = FMath::Max(OutMaxPenetration, Result.MaxPenetrationM);
			OutNormalImpulse += Result.TotalNormalImpulseNs;
		}
		OutBody = Body;
	};

	// Static plane: friction holds the resting sphere in place.
	FCosmVesselRigidBodyState StaticBody;
	double StaticPenetration = 0.0;
	double StaticNormalImpulse = 0.0;
	Run(FVector::ZeroVector, StaticBody, StaticPenetration, StaticNormalImpulse);
	AddInfo(FString::Printf(TEXT("RBTest:Contact:RB-C08 static pos=(%.4f,%.4f,%.4f) vel=(%.4f,%.4f,%.4f) normalNs=%.3f maxPen=%.4f"),
		StaticBody.PositionM.X, StaticBody.PositionM.Y, StaticBody.PositionM.Z,
		StaticBody.LinearVelocityMps.X, StaticBody.LinearVelocityMps.Y, StaticBody.LinearVelocityMps.Z,
		StaticNormalImpulse, StaticPenetration));
	TestTrue(TEXT("Static plane leaves the resting sphere in place"), StaticBody.PositionM.Y < 1.0e-4
		&& FMath::Abs(StaticBody.PositionM.Y) < 1.0e-4
		&& StaticBody.LinearVelocityMps.Size() < 1.0e-3);
	TestTrue(TEXT("Static plane supports the sphere without penetration blowup"), StaticPenetration < 0.02);

	// Rotating plane: the tangential surface velocity carries the sphere along
	// omega x r = +Y at the initial contact (2, 0, 0) with omega = +Z.
	FCosmVesselRigidBodyState RotatingBody;
	double RotatingPenetration = 0.0;
	double RotatingNormalImpulse = 0.0;
	Run(FVector(0.0, 0.0, 1.0), RotatingBody, RotatingPenetration, RotatingNormalImpulse);
	const double KineticEnergy = 0.5 * RotatingBody.LinearVelocityMps.SizeSquared()
		+ 0.5 * RotatingBody.AngularVelocityLocalRadPerSec.SizeSquared() * 0.1;
	AddInfo(FString::Printf(TEXT("RBTest:Contact:RB-C08 rotating pos=(%.4f,%.4f,%.4f) vel=(%.4f,%.4f,%.4f) omega=(%.4f,%.4f,%.4f) KE=%.4f normalNs=%.3f maxPen=%.4f"),
		RotatingBody.PositionM.X, RotatingBody.PositionM.Y, RotatingBody.PositionM.Z,
		RotatingBody.LinearVelocityMps.X, RotatingBody.LinearVelocityMps.Y, RotatingBody.LinearVelocityMps.Z,
		RotatingBody.AngularVelocityLocalRadPerSec.X, RotatingBody.AngularVelocityLocalRadPerSec.Y,
		RotatingBody.AngularVelocityLocalRadPerSec.Z, KineticEnergy, RotatingNormalImpulse, RotatingPenetration));
	TestTrue(TEXT("Rotating surface accelerates the sphere along omega x r (+Y)"),
		RotatingBody.PositionM.Y > 0.15 && RotatingBody.LinearVelocityMps.Y > 0.3);
	TestTrue(TEXT("Rotating surface friction spins the sphere about +X"),
		RotatingBody.AngularVelocityLocalRadPerSec.X > 1.0);
	TestTrue(TEXT("Rotating surface contact stays supported without penetration blowup"),
		RotatingNormalImpulse > StaticNormalImpulse * 0.9 && RotatingPenetration < 0.02);
	TestTrue(TEXT("Rotating surface does no non-physical sideways drift"),
		FMath::Abs(RotatingBody.PositionM.X - 2.0) < 0.4);
	TestTrue(TEXT("Rotating surface transfers energy through friction"), KineticEnergy > 0.05);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContactCacheResetTest, "CosmFoundry.Contact.CacheReset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContactCacheResetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double Dt = 1.0 / 120.0;
	const FCosmContactMaterial Material = HardMaterial(0.8, 0.0);
	const FCosmPlane Plane{ FVector::UpVector, 0.0 };
	auto MakeManifold = [&](int32 FeatureId)
	{
		return CosmContact::MakeSpherePlaneManifold(
			0, FVector(0.0, 0.0, 0.5), FQuat::Identity, 0.5, Plane, Material, FeatureId);
	};
	FCosmConstraintSolver Solver;
	FCosmConstraintSolverOptions Options;
	Options.SubstepsPerStep = 2;
	Options.VelocityIterations = 8;
	Options.PositionIterations = 2;
	Options.bWarmStart = true;
	Solver.SetOptions(Options);
	const TArray<FVector> Accel = { FVector(0.0, 0.0, -9.80665) };
	const TArray<FVector> Torque = { FVector::ZeroVector };
	const TArray<bool> Damping = { false };

	auto StepOnce = [&](FCosmVesselRigidBodyState& Body, int32 FeatureId, FCosmConstraintSolverCache* Cache)
	{
		TArray<FCosmVesselRigidBodyState*> Bodies{ &Body };
		TArray<FCosmContactManifold> Manifolds{ MakeManifold(FeatureId) };
		return Solver.Step(Dt, Bodies, Manifolds, Accel, Torque, Damping, Cache);
	};

	FCosmVesselRigidBodyState Body = MakeContactTestSphereBody(1.0, 0.5, FVector(0.0, 0.0, 0.5));
	FCosmConstraintSolverCache Cache;
	for (int32 StepIndex = 0; StepIndex < 6; ++StepIndex)
	{
		StepOnce(Body, 7, &Cache);
	}
	const FCosmCachedContactImpulse* Cached = Cache.Find(7);
	if (!TestNotNull(TEXT("Warm-start cache stores the active contact feature"), Cached)) { return true; }
	TestTrue(TEXT("Warm-start normal impulse is positive"), Cached->NormalImpulseNs > 0.0);
	const FCosmCachedContactImpulse SavedEntry = *Cached;
	Cache.Reset();
	TestTrue(TEXT("Cache Reset drops every feature"), Cache.Find(7) == nullptr);
	TestEqual(TEXT("Cache Reset leaves an empty list"), Cache.Contacts.Num(), 0);

	// Reset cache must behave exactly like a cold solve.
	const FCosmVesselRigidBodyState Before = Body;
	FCosmVesselRigidBodyState ColdBody = Before;
	StepOnce(ColdBody, 7, nullptr);
	FCosmVesselRigidBodyState ResetBody = Before;
	StepOnce(ResetBody, 7, &Cache);
	TestTrue(TEXT("Reset cache matches a cold solve position"),
		ResetBody.PositionM.Equals(ColdBody.PositionM, 1.0e-12));
	TestTrue(TEXT("Reset cache matches a cold solve velocity"),
		ResetBody.LinearVelocityMps.Equals(ColdBody.LinearVelocityMps, 1.0e-12));
	TestTrue(TEXT("Reset cache matches a cold solve angular velocity"),
		ResetBody.AngularVelocityLocalRadPerSec.Equals(ColdBody.AngularVelocityLocalRadPerSec, 1.0e-12));

	// A cached impulse for an old FeatureId must not be reused after the
	// feature id changes (topology/geometry cache invalidation contract).
	FCosmConstraintSolverCache OldFeatureCache;
	OldFeatureCache.Set(7, SavedEntry.NormalImpulseNs, SavedEntry.TangentImpulseWorldNs);
	FCosmVesselRigidBodyState NewFeatureBody = Before;
	StepOnce(NewFeatureBody, 99, &OldFeatureCache);
	FCosmVesselRigidBodyState ColdFeatureBody = Before;
	StepOnce(ColdFeatureBody, 99, nullptr);
	TestTrue(TEXT("Stale feature cache is not applied to the new feature id"),
		NewFeatureBody.LinearVelocityMps.Equals(ColdFeatureBody.LinearVelocityMps, 1.0e-12)
		&& NewFeatureBody.PositionM.Equals(ColdFeatureBody.PositionM, 1.0e-12));
	TestTrue(TEXT("New feature id is cached after the step"), OldFeatureCache.Find(99) != nullptr);
	AddInfo(FString::Printf(TEXT("RBTest:Contact:RB-C09 feature=7 normalNs=%.4f resetColdPosErr=%.3e resetColdVelErr=%.3e staleFeatureVelErr=%.3e"),
		SavedEntry.NormalImpulseNs,
		(ResetBody.PositionM - ColdBody.PositionM).Size(),
		(ResetBody.LinearVelocityMps - ColdBody.LinearVelocityMps).Size(),
		(NewFeatureBody.LinearVelocityMps - ColdFeatureBody.LinearVelocityMps).Size()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContactEnergyAuditTest, "CosmFoundry.Contact.EnergyAudit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmContactEnergyAuditTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double Dt = 1.0 / 120.0;
	const double Gravity = 9.80665;
	const FCosmPlane Plane{ FVector::UpVector, 0.0 };

	// Hard inelastic drop (e=0, frictionless): mechanical energy must never
	// exceed the release energy and the sphere must settle on the plane.
	{
		const double Mass = 2.0;
		const double Radius = 0.5;
		const FCosmContactMaterial Material = HardMaterial(0.0, 0.0);
		FCosmVesselRigidBodyState Body = MakeContactTestSphereBody(Mass, Radius, FVector(0.0, 0.0, 3.0));
		TArray<FCosmVesselRigidBodyState*> Bodies{ &Body };
		TArray<FCosmContactManifold> Manifolds;
		Manifolds.AddDefaulted();
		const TArray<FVector> Accel = { FVector(0.0, 0.0, -Gravity) };
		const TArray<FVector> Torque = { FVector::ZeroVector };
		const TArray<bool> Damping = { false };
		FCosmConstraintSolver Solver;
		FCosmConstraintSolverOptions Options;
		Options.SubstepsPerStep = 2;
		Options.VelocityIterations = 10;
		Options.PositionIterations = 2;
		Options.bWarmStart = true;
		Solver.SetOptions(Options);
		FCosmConstraintSolverCache Cache;
		const double InitialEnergy = 0.5 * Mass * Body.LinearVelocityMps.SizeSquared()
			+ Mass * Gravity * FMath::Max(0.0, Body.PositionM.Z - Radius);
		double MaxEnergy = InitialEnergy;
		for (int32 StepIndex = 0; StepIndex < 150; ++StepIndex)
		{
			Manifolds[0] = CosmContact::MakeSpherePlaneManifold(
				0, Body.PositionM, Body.Attitude, Radius, Plane, Material, 3);
			if (!Manifolds[0].Points.IsEmpty())
			{
				Solver.Step(Dt, Bodies, Manifolds, Accel, Torque, Damping, &Cache);
			}
			else
			{
				// No contact yet: integrate free fall with the same symplectic step.
				for (int32 Sub = 0; Sub < 2; ++Sub)
				{
					const double H = Dt * 0.5;
					Body.LinearVelocityMps += Accel[0] * H;
					Body.PositionM += Body.LinearVelocityMps * H;
				}
			}
			const double Energy = 0.5 * Mass * Body.LinearVelocityMps.SizeSquared()
				+ Mass * Gravity * FMath::Max(0.0, Body.PositionM.Z - Radius);
			MaxEnergy = FMath::Max(MaxEnergy, Energy);
		}
		AddInfo(FString::Printf(TEXT("RBTest:Contact:RB-C10 inelasticDrop initial=%.4f max=%.4f final=%.6f z=%.4f v=%.4f"),
			InitialEnergy, MaxEnergy, 0.5 * Mass * Body.LinearVelocityMps.SizeSquared()
				+ Mass * Gravity * FMath::Max(0.0, Body.PositionM.Z - Radius),
			Body.PositionM.Z, Body.LinearVelocityMps.Size()));
		// Position-level NGS correction (split impulse) lifts the sphere out of
		// penetration without changing velocity, so potential energy can rise by
		// at most m*g*depth during impact (~3 cm); velocity/kinetic energy must
		// not gain, and the sphere must settle with zero energy.
		const double MaxPositionCorrectionEnergy = Mass * Gravity * 0.05;
		TestTrue(TEXT("Inelastic hard contact does not create unbounded mechanical energy"),
			MaxEnergy <= InitialEnergy + MaxPositionCorrectionEnergy + 1.0e-9);
		TestTrue(TEXT("Sphere settles on the plane"), FMath::Abs(Body.PositionM.Z - Radius) < 0.02);
		TestTrue(TEXT("Sphere comes to rest"), Body.LinearVelocityMps.Size() < 0.05);

		// Zero-gravity hard impact (e=0): kinetic energy never increases.
		const double IncomingSpeed = 5.0;
		FCosmVesselRigidBodyState ImpactBody = MakeContactTestSphereBody(
			Mass, Radius, FVector(0.0, 0.0, Radius), FVector(0.0, 0.0, -IncomingSpeed));
		TArray<FCosmVesselRigidBodyState*> ImpactBodies{ &ImpactBody };
		TArray<FCosmContactManifold> ImpactManifolds{ CosmContact::MakeSpherePlaneManifold(
			0, ImpactBody.PositionM, ImpactBody.Attitude, Radius, Plane, Material, 3) };
		const TArray<FVector> ZeroAccel = { FVector::ZeroVector };
		const TArray<FVector> ZeroTorque = { FVector::ZeroVector };
		const double ImpactEnergyBefore = 0.5 * Mass * ImpactBody.LinearVelocityMps.SizeSquared();
		Solver.Step(Dt, ImpactBodies, ImpactManifolds, ZeroAccel, ZeroTorque, Damping, nullptr);
		const double ImpactEnergyAfter = 0.5 * Mass * ImpactBody.LinearVelocityMps.SizeSquared();
		TestTrue(TEXT("Zero-gravity inelastic impact never adds kinetic energy"),
			ImpactEnergyAfter <= ImpactEnergyBefore * (1.0 + 1.0e-9) + 1.0e-12);
		TestTrue(TEXT("Zero-gravity e=0 impact removes normal velocity"),
			FMath::Abs(ImpactBody.LinearVelocityMps.Z) < 1.0e-6);
	}

	// Elastic bounce (e=0.5): outgoing kinetic energy is e^2 of incoming.
	{
		const double Mass = 2.0;
		const double Radius = 0.5;
		const double IncomingSpeed = 5.0;
		const FCosmContactMaterial Material = HardMaterial(0.0, 0.5);
		FCosmVesselRigidBodyState Body = MakeContactTestSphereBody(
			Mass, Radius, FVector(0.0, 0.0, Radius), FVector(0.0, 0.0, -IncomingSpeed));
		TArray<FCosmVesselRigidBodyState*> Bodies{ &Body };
		TArray<FCosmContactManifold> Manifolds{ CosmContact::MakeSpherePlaneManifold(
			0, Body.PositionM, Body.Attitude, Radius, Plane, Material, 4) };
		const TArray<FVector> ZeroAccel = { FVector::ZeroVector };
		const TArray<FVector> ZeroTorque = { FVector::ZeroVector };
		const TArray<bool> Damping = { false };
		FCosmConstraintSolver Solver;
		FCosmConstraintSolverOptions Options;
		Options.SubstepsPerStep = 1;
		Options.VelocityIterations = 6;
		Options.PositionIterations = 0;
		Options.bWarmStart = false;
		Solver.SetOptions(Options);
		const double EnergyBefore = 0.5 * Mass * IncomingSpeed * IncomingSpeed;
		Solver.Step(Dt, Bodies, Manifolds, ZeroAccel, ZeroTorque, Damping, nullptr);
		const double EnergyAfter = 0.5 * Mass * Body.LinearVelocityMps.SizeSquared();
		AddInfo(FString::Printf(TEXT("RBTest:Contact:RB-C10 restitution05 before=%.4f after=%.4f ratio=%.6f vz=%.4f"),
			EnergyBefore, EnergyAfter, EnergyAfter / FMath::Max(EnergyBefore, 1.0e-12),
			Body.LinearVelocityMps.Z));
		TestTrue(TEXT("Restitution 0.5 leaves 25% of kinetic energy"),
			FMath::Abs(EnergyAfter / EnergyBefore - 0.25) < 1.0e-6);
		TestTrue(TEXT("Restitution never adds energy"), EnergyAfter <= EnergyBefore + 1.0e-9);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMovingSurfaceTest, "CosmFoundry.Contact.MovingSurface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmMovingSurfaceTest::RunTest(const FString& Parameters)
{
	using namespace CosmSurfaceContact;
	const FVector RootMps(0.0, 110.0, 0.0);
	const FVector Omega(0.0, 1.0, 0.0);
	const FVector Arm(0.0, 0.0, 10.0);
	const FVector ComMps = VelocityAtOffset(RootMps, Omega, Arm);
	TestTrue(TEXT("Chaos receives rotating COM velocity"), ComMps.Equals(FVector(10.0, 110.0, 0.0)));
	TestTrue(TEXT("Exit restores reference velocity"), VelocityAtOffset(ComMps, Omega, -Arm).Equals(RootMps));

	auto* Craft = NewObject<UVesselDefinition>();
	auto& Mount = Craft->Parts.AddDefaulted_GetRef();
	Mount.Part = NewObject<UPartDefinition>(Craft);
	Mount.Part->Physics.SizeM = FVector(4.0, 2.0, 1.0);
	Mount.RelTransform = FTransform(FQuat(FVector::RightVector, UE_DOUBLE_PI * 0.5), FVector(0.0, 0.0, 500.0));
	TestTrue(TEXT("A rotated upper stage entirely above the old root retains signed reach"),
		FMath::IsNearlyEqual(CosmVesselAssembler::ComputeGroundContactClearanceM(*Craft, 0), -2.5));

	const FCosmInertiaTensor Inverse = FCosmInertiaTensor::FromDiagonal(FVector(0.01));
	FSupport Point;
	Point.LoadN = 1000.0;
	Point.Material.FrictionStatic = 0.8;
	Point.Material.FrictionDynamic = 0.4;
	auto Solve = [&](FVector Velocity, FVector Spin = FVector::ZeroVector)
	{
		Point.TangentImpulseNs = FVector::ZeroVector;
		SolveFriction(MakeArrayView(&Point, 1), 0.01, 100.0, FQuat::Identity, Inverse, Velocity, Spin);
		return Point.TangentImpulseNs;
	};
	TestTrue(TEXT("Static friction arrests slow motion without reversal"),
		Solve(FVector(0.06, 0.0, -2.0)).Equals(FVector(-6.0, 0.0, 0.0), 1.e-8));
	TestTrue(TEXT("Sliding impulse equals mu_d N dt, independent of iterations"),
		Solve(FVector(2.0, 0.0, -5.0)).Equals(FVector(-4.0, 0.0, 0.0), 1.e-8));
	Point.ArmM = FVector(0.0, 0.0, -1.0);
	TestTrue(TEXT("Rolling without slip has zero friction"), Solve(FVector::ForwardVector, Omega).IsNearlyZero());
	TestTrue(TEXT("Pure spin drags the foot and yields a restoring torque"),
		Solve(FVector::ZeroVector, Omega).Equals(FVector(4.0, 0.0, 0.0)));
	Point.Normal = FVector(0.6, 0.0, 0.8);
	const FVector OnSlope = Solve(FVector::ForwardVector);
	TestTrue(TEXT("Slope friction tangent to local face"), !OnSlope.IsNearlyZero() && FMath::Abs(Point.Normal | OnSlope) < 1.e-8);
	Point.LoadN = 0.0;
	TestTrue(TEXT("Thrust unloading the contact removes friction"), Solve(FVector::ForwardVector).IsNearlyZero());

	FSupport Feet[4];
	for (int32 Index = 0; Index < 4; ++Index)
	{
		Feet[Index].ArmM = FVector(Index & 1 ? 1.0 : -1.0, Index & 2 ? 1.0 : -1.0, -10.0);
		Feet[Index].LoadN = 250.0;
	}
	SolveFriction(MakeArrayView(Feet), 0.01, 100.0, FQuat::Identity, Inverse,
		FVector::ZeroVector, FVector(0.001, -0.001, 0.0));
	for (const FSupport& Foot : Feet)
	{
		TestTrue(TEXT("Small solver tilt corrections cannot propel a four-foot stance"), Foot.TangentImpulseNs.IsNearlyZero());
	}
	SolveFriction(MakeArrayView(Feet), 0.01, 100.0, FQuat::Identity, Inverse,
		FVector::ZeroVector, FVector(0.0, 0.0, 0.1));
	FVector AngularImpulse = FVector::ZeroVector;
	for (const FSupport& Foot : Feet)
	{
		AngularImpulse += Foot.ArmM ^ Foot.TangentImpulseNs;
	}
	TestTrue(TEXT("Loaded feet still resist yaw"), AngularImpulse.Z < 0.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
