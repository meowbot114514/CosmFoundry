// S24 pure rigid-body core tests: fixed-step clock, rigid-body state helpers,
// symplectic translation, gyroscopic rotation conservation and impulse maths.
// No UWorld or actor is required.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmRigidBody.h"
#include "CosmVesselDynamics.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselFixedStepClockTest, "CosmFoundry.Vessel.FixedStepClock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVesselFixedStepClockTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmVesselFixedStepClock Clock;
	TestTrue(TEXT("Default step is 1/120 s"), FMath::IsNearlyEqual(Clock.StepSec, 1.0 / 120.0, 1.0e-12));
	TestEqual(TEXT("Fresh clock has zero alpha"), Clock.GetAlpha(), 0.0);

	// 1/60 s is exactly two 1/120 s steps.
	TestEqual(TEXT("1/60 s advances two fixed steps"), Clock.Advance(1.0 / 60.0), 2);
	TestTrue(TEXT("Alpha returns to zero after exact steps"), Clock.GetAlpha() < 1.0e-6);
	TestEqual(TEXT("No time dropped for normal frames"), Clock.DroppedSec, 0.0);

	// 1/240 s needs one step every two frames; alpha tracks the fraction.
	const int32 First = Clock.Advance(1.0 / 240.0);
	TestEqual(TEXT("First quarter-step frame runs no step"), First, 0);
	TestTrue(TEXT("Alpha is half a step after the first quarter frame"), FMath::IsNearlyEqual(Clock.GetAlpha(), 0.5, 1.0e-6));
	const int32 Second = Clock.Advance(1.0 / 240.0);
	TestEqual(TEXT("Second quarter-step frame runs one step"), Second, 1);
	TestTrue(TEXT("Alpha is zero after the pair"), Clock.GetAlpha() < 1.0e-6);

	// Sum of steps over many 144 Hz frames equals floor of total elapsed time.
	Clock.Reset();
	int32 TotalSteps = 0;
	const double Frame144 = 1.0 / 144.0;
	for (int32 Frame = 0; Frame < 240; ++Frame)
	{
		TotalSteps += Clock.Advance(Frame144);
	}
	const int32 ExpectedSteps = FMath::FloorToInt((240.0 * Frame144 + 1.0e-9) * 120.0);
	TestEqual(TEXT("144 Hz frames produce the expected number of fixed steps"), TotalSteps, ExpectedSteps);
	TestTrue(TEXT("Alpha stays in range"), Clock.GetAlpha() >= 0.0 && Clock.GetAlpha() < 1.0);

	// Oversized frame deltas are clamped and reported as dropped time.
	Clock.Reset();
	const int32 HugeSteps = Clock.Advance(5.0);
	TestEqual(TEXT("Oversized frame clamps to 0.5 s (60 steps)"), HugeSteps, 60);
	TestTrue(TEXT("Dropped time is recorded"), Clock.DroppedSec > 4.0 && Clock.DroppedSec < 5.0);
	TestTrue(TEXT("Accumulator stays below one step after consuming"), Clock.GetPendingSec() < Clock.StepSec + 1.0e-9);

	// Backlog is bounded by MaxCatchupSteps.
	Clock.Reset();
	Clock.MaxFrameSec = 5.0;
	Clock.MaxCatchupSteps = 10;
	TestEqual(TEXT("Backlog caps at MaxCatchupSteps"), Clock.Advance(5.0), 10);
	TestTrue(TEXT("Backlog drop is recorded"), Clock.DroppedSec > 0.0);

	// Negative / non-finite input is ignored.
	Clock.Reset();
	TestEqual(TEXT("Negative frame delta is ignored"), Clock.Advance(-1.0), 0);
	TestEqual(TEXT("NaN frame delta is ignored"), Clock.Advance(FMath::Sqrt(-1.0)), 0);
	TestEqual(TEXT("Invalid clock step is safe"), FCosmVesselFixedStepClock{ .StepSec = 0.0 }.Advance(1.0), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselRigidBodyStateTest, "CosmFoundry.Vessel.RigidBodyState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVesselRigidBodyStateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Symplectic translation matches the legacy integrator for constant acceleration.
	{
		FCosmVesselRigidBodyState Body;
		Body.PositionM = FVector(100.0, 0.0, 0.0);
		Body.LinearVelocityMps = FVector(10.0, 0.0, 0.0);
		const FVector Accel(0.0, 9.8, 0.0);
		const double Dt = 1.0 / 120.0;
		for (int32 I = 0; I < 120; ++I)
		{
			Body.AdvanceTranslationSymplectic(Accel, Dt);
		}
		TestTrue(TEXT("Symplectic translation keeps x = x0 + v0 t"), FMath::IsNearlyEqual(Body.PositionM.X, 110.0, 1.0e-9));
		TestTrue(TEXT("Symplectic translation integrates y acceleration"), Body.PositionM.Y > 4.8 && Body.PositionM.Y < 5.0);
		TestTrue(TEXT("Velocity integrates acceleration"),
			FMath::IsNearlyEqual(Body.LinearVelocityMps.Y, 9.8, 1.0e-9) && FMath::IsNearlyEqual(Body.LinearVelocityMps.X, 10.0, 1.0e-9));
	}

	// Centre of mass / point velocity helpers.
	{
		FCosmVesselRigidBodyState Body;
		Body.PositionM = FVector(1000.0, 0.0, 0.0);
		Body.LinearVelocityMps = FVector(0.0, 10.0, 0.0);
		Body.Attitude = FQuat(FVector::UpVector, UE_DOUBLE_PI * 0.5); // rotate +X to +Y
		Body.AngularVelocityLocalRadPerSec = FVector(0.0, 0.0, 2.0);
		Body.CenterOfMassLocalM = FVector(2.0, 0.0, 0.0);
		const FVector ComPos = Body.GetCenterOfMassPositionM();
		TestTrue(TEXT("COM position rotates the local offset"), ComPos.Equals(FVector(1000.0, 2.0, 0.0), 1.0e-6));
		const FVector ComVel = Body.GetCenterOfMassVelocityMps();
		// w x c = (0,0,2) x (2,0,0) = (0,4,0) local; rotated +90deg about Z -> (-4,0,0).
		TestTrue(TEXT("COM velocity includes w x c"), ComVel.Equals(FVector(-4.0, 10.0, 0.0), 1.0e-6));
		const FVector PointVel = Body.GetPointVelocityMps(FVector(4.0, 0.0, 0.0));
		// w x r = (0,0,2)x(4,0,0) = (0,8,0) local -> rotated (-8,0,0).
		TestTrue(TEXT("Point velocity includes rigid rotation"), PointVel.Equals(FVector(-8.0, 10.0, 0.0), 1.0e-6));
	}

	// Torque-free asymmetric rigid body conserves angular momentum and energy.
	{
		FCosmVesselRigidBodyState Body;
		Body.MassKg = 1.0;
		Body.Attitude = FQuat::Identity;
		Body.AngularVelocityLocalRadPerSec = FVector(0.1, 0.5, 1.0);
		Body.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(1.0, 2.0, 3.0));
		Body.InverseInertiaLocalKgM2 = Body.InertiaLocalKgM2.Inverse();
		const FVector InitialL = Body.Attitude.RotateVector(Body.InertiaLocalKgM2.Multiply(Body.AngularVelocityLocalRadPerSec));
		const double InitialE = 0.5 * (Body.AngularVelocityLocalRadPerSec | Body.InertiaLocalKgM2.Multiply(Body.AngularVelocityLocalRadPerSec));
		const double Dt = 1.0 / 120.0;
		for (int32 I = 0; I < 1200; ++I)
		{
			Body.AdvanceRotation(FVector::ZeroVector, false, Dt);
		}
		Body.ClampAttitude();
		const FVector FinalL = Body.Attitude.RotateVector(Body.InertiaLocalKgM2.Multiply(Body.AngularVelocityLocalRadPerSec));
		const double FinalE = 0.5 * (Body.AngularVelocityLocalRadPerSec | Body.InertiaLocalKgM2.Multiply(Body.AngularVelocityLocalRadPerSec));
		const double LError = FVector::Dist(FinalL, InitialL) / FMath::Max(InitialL.Size(), 1.0e-12);
		const double EError = FMath::Abs(FinalE - InitialE) / FMath::Max(FMath::Abs(InitialE), 1.0e-12);
		TestTrue(TEXT("Attitude stays normalised"), FMath::IsNearlyEqual(Body.Attitude.Size(), 1.0, 1.0e-9));
		TestTrue(FString::Printf(TEXT("Torque-free angular momentum is conserved (rel error %.3e)"), LError), LError < 1.0e-8);
		TestTrue(FString::Printf(TEXT("Torque-free rotational energy is conserved (rel error %.3e)"), EError), EError < 1.0e-8);
	}

	// Applying an impulse at a body-local point changes COM velocity by J/m and
	// angular velocity by I^-1 ((p-c) x J).
	{
		FCosmVesselRigidBodyState Body;
		Body.MassKg = 10.0;
		Body.Attitude = FQuat(FVector::UpVector, UE_DOUBLE_PI * 0.5);
		Body.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(2.0, 4.0, 8.0));
		Body.InverseInertiaLocalKgM2 = Body.InertiaLocalKgM2.Inverse();
		Body.CenterOfMassLocalM = FVector(1.0, 0.0, 0.0);
		const FVector Impulse(0.0, 30.0, 0.0);
		const FVector Point(3.0, 0.0, 0.0);
		const FVector ExpectedDeltaOmega = Body.InverseInertiaLocalKgM2.Multiply(FVector::CrossProduct(Point - Body.CenterOfMassLocalM, Impulse));
		const FVector ExpectedDeltaVRef = Impulse / Body.MassKg - FVector::CrossProduct(ExpectedDeltaOmega, Body.CenterOfMassLocalM);
		Body.ApplyImpulseAtPointLocal(Impulse, Point);
		TestTrue(TEXT("Impulse updates reference velocity consistently"),
			FVector::Dist(Body.LinearVelocityMps, Body.Attitude.RotateVector(ExpectedDeltaVRef)) < 1.0e-9);
		TestTrue(TEXT("Impulse updates body angular velocity about the centre of mass"),
			FVector::Dist(Body.AngularVelocityLocalRadPerSec, ExpectedDeltaOmega) < 1.0e-9);
		// Arm = (2,0,0), J = (0,30,0): arm x J = (0,0,60); I^-1 = (0.5,0.25,0.125) -> (0,0,7.5).
		TestTrue(TEXT("Impulse angular velocity matches the analytic value"),
			Body.AngularVelocityLocalRadPerSec.Equals(FVector(0.0, 0.0, 7.5), 1.0e-9));
		const FVector ZeroBefore = Body.LinearVelocityMps;
		Body.ApplyImpulseAtPointLocal(FVector::ZeroVector, Point);
		TestTrue(TEXT("Zero impulse is a no-op"), Body.LinearVelocityMps.Equals(ZeroBefore, 1.0e-12));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselFixedStepFrameRateTest, "CosmFoundry.Vessel.FixedStepFrameRateIndependence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVesselFixedStepFrameRateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FResult
	{
		int32 Steps = 0;
		FVector PositionM = FVector::ZeroVector;
		FVector VelocityMps = FVector::ZeroVector;
		FQuat Attitude = FQuat::Identity;
		FVector OmegaLocal = FVector::ZeroVector;
	};
	auto RunAt = [](double FrameDeltaSec, int32 Frames)
	{
		FCosmVesselFixedStepClock Clock;
		FCosmVesselRigidBodyState Body;
		Body.MassKg = 500.0;
		Body.PositionM = FVector(120.0, -40.0, 15.0);
		Body.LinearVelocityMps = FVector(3.0, -2.0, 1.5);
		Body.Attitude = FQuat(FVector::UpVector, 0.35);
		Body.AngularVelocityLocalRadPerSec = FVector(0.12, -0.08, 0.2);
		Body.CenterOfMassLocalM = FVector(0.2, 0.0, 1.1);
		Body.InertiaLocalKgM2 = FCosmInertiaTensor::FromDiagonal(FVector(40.0, 55.0, 80.0));
		Body.InverseInertiaLocalKgM2 = Body.InertiaLocalKgM2.Inverse();
		const FVector Accel(1.25, -0.5, 0.25);
		const FVector Torque(12.0, -7.0, 4.0);
		FResult Result;
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			const int32 NewSteps = Clock.Advance(FrameDeltaSec);
			for (int32 Step = 0; Step < NewSteps; ++Step)
			{
				// This is the same fixed step the vessel Tick feeds IntegrateManualFlight.
				Body.AdvanceTranslationSymplectic(Accel, Clock.StepSec);
				Body.AdvanceRotation(Torque, false, Clock.StepSec);
				++Result.Steps;
			}
		}
		Result.PositionM = Body.PositionM;
		Result.VelocityMps = Body.LinearVelocityMps;
		Result.Attitude = Body.Attitude;
		Result.OmegaLocal = Body.AngularVelocityLocalRadPerSec;
		return Result;
	};

	constexpr double DurationSec = 2.0;
	const FResult Ref30 = RunAt(1.0 / 30.0, FMath::RoundToInt32(DurationSec * 30.0));
	const FResult Ref60 = RunAt(1.0 / 60.0, FMath::RoundToInt32(DurationSec * 60.0));
	const FResult Ref144 = RunAt(1.0 / 144.0, FMath::RoundToInt32(DurationSec * 144.0));
	const FResult Ref240 = RunAt(1.0 / 240.0, FMath::RoundToInt32(DurationSec * 240.0));
	const int32 ExpectedSteps = FMath::RoundToInt32(DurationSec / (1.0 / 120.0));
	AddInfo(FString::Printf(TEXT("Fixed-step frame-rate trajectories: %d steps at 30/60/144/240 FPS"),
		ExpectedSteps));
	for (const FResult* R : { &Ref30, &Ref60, &Ref144, &Ref240 })
	{
		TestEqual(TEXT("Every frame rate runs the same number of fixed steps"), R->Steps, ExpectedSteps);
		TestTrue(TEXT("Curved trajectory positions agree across frame rates"), R->PositionM.Equals(Ref30.PositionM, 1.0e-9));
		TestTrue(TEXT("Velocities agree across frame rates"), R->VelocityMps.Equals(Ref30.VelocityMps, 1.0e-9));
		TestTrue(TEXT("Angular velocities agree across frame rates"), R->OmegaLocal.Equals(Ref30.OmegaLocal, 1.0e-9));
		TestTrue(TEXT("Attitudes agree across frame rates"), R->Attitude.Equals(Ref30.Attitude, 1.0e-9));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselFixedStepInterpolationTest, "CosmFoundry.Vessel.FixedStepInterpolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVesselFixedStepInterpolationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmVesselPose Previous;
	Previous.PositionM = FVector(10.0, 0.0, -2.0);
	Previous.Attitude = FQuat(FVector::UpVector, 0.2);
	FCosmVesselPose Current;
	Current.PositionM = FVector(14.0, 8.0, -2.0);
	Current.Attitude = FQuat(FVector::UpVector, 1.0);

	const FCosmVesselPose AtStart = CosmInterpolatePose(Previous, Current, 0.0);
	const FCosmVesselPose AtEnd = CosmInterpolatePose(Previous, Current, 1.0);
	const FCosmVesselPose AtHalf = CosmInterpolatePose(Previous, Current, 0.5);
	TestTrue(TEXT("Alpha 0 returns the previous position"), AtStart.PositionM.Equals(Previous.PositionM, 1.0e-12));
	TestTrue(TEXT("Alpha 1 returns the current position"), AtEnd.PositionM.Equals(Current.PositionM, 1.0e-12));
	TestTrue(TEXT("Position lerps to the midpoint"),
		AtHalf.PositionM.Equals(FVector(12.0, 4.0, -2.0), 1.0e-12));
	TestTrue(TEXT("Alpha 0 returns the previous rotation"),
		AtStart.Attitude.AngularDistance(Previous.Attitude.GetNormalized()) < 1.0e-9);
	TestTrue(TEXT("Alpha 1 returns the current rotation"),
		AtEnd.Attitude.AngularDistance(Current.Attitude.GetNormalized()) < 1.0e-9);
	TestTrue(TEXT("Alpha 0.5 slerps to the half-angle rotation"),
		AtHalf.Attitude.AngularDistance(FQuat(FVector::UpVector, 0.6)) < 1.0e-9);

	// Slerp takes the shortest path across a rotation larger than 180 degrees.
	FCosmVesselPose LongA;
	FCosmVesselPose LongB;
	LongA.Attitude = FQuat(FVector::UpVector, 0.0);
	LongB.Attitude = FQuat(FVector::UpVector, 1.5 * UE_DOUBLE_PI);
	const FCosmVesselPose LongHalf = CosmInterpolatePose(LongA, LongB, 0.5);
	const FQuat ExpectedShortHalf(FVector::UpVector, -0.25 * UE_DOUBLE_PI);
	TestTrue(TEXT("Slerp follows the shortest arc for >180 degree rotations"),
		LongHalf.Attitude.AngularDistance(ExpectedShortHalf) < 1.0e-9);
	TestTrue(TEXT("Interpolated quaternion stays normalized"), FMath::IsNearlyEqual(LongHalf.Attitude.Size(), 1.0, 1.0e-9));

	// Non-normalized input rotations are normalized; out-of-range alpha clamps;
	// non-finite alpha selects the previous pose; non-finite positions are safe.
	FCosmVesselPose UnnormalizedPrevious;
	FCosmVesselPose UnnormalizedCurrent;
	UnnormalizedPrevious.Attitude = FQuat(0.0, 0.0, 0.0, 2.0);
	UnnormalizedCurrent.Attitude = FQuat(0.0, 0.0, 0.0, 4.0);
	const FCosmVesselPose UnnormalizedMid = CosmInterpolatePose(UnnormalizedPrevious, UnnormalizedCurrent, 0.5);
	TestTrue(TEXT("Non-normalized input rotations are normalized"),
		FMath::IsNearlyEqual(UnnormalizedMid.Attitude.Size(), 1.0, 1.0e-9));
	TestTrue(TEXT("Out-of-range alpha clamps low"),
		CosmInterpolatePose(Previous, Current, -3.0).PositionM.Equals(Previous.PositionM, 1.0e-12));
	TestTrue(TEXT("Out-of-range alpha clamps high"),
		CosmInterpolatePose(Previous, Current, 3.0).PositionM.Equals(Current.PositionM, 1.0e-12));
	const FCosmVesselPose NaNAccum = CosmInterpolatePose(Previous, Current, FMath::Sqrt(-1.0));
	TestTrue(TEXT("Non-finite alpha falls back to the previous pose"),
		NaNAccum.PositionM.Equals(Previous.PositionM, 1.0e-12));
	FCosmVesselPose Fut = Previous;
	Fut.PositionM = FVector(FMath::Sqrt(-1.0), FMath::Sqrt(-1.0), FMath::Sqrt(-1.0));
	const FCosmVesselPose Sanitized = CosmInterpolatePose(Fut, Current, 0.5);
	TestTrue(TEXT("Non-finite position is sanitized to zero"), Sanitized.PositionM.Equals(FVector(7.0, 4.0, -1.0), 1.0e-12));
	AddInfo(FString::Printf(TEXT("RBTest:Vessel:RB-T08 midPos=(%.3f,%.3f,%.3f) midAngle=%.6f longHalfErr=%.3e alphaClampErr=%.3e"),
		AtHalf.PositionM.X, AtHalf.PositionM.Y, AtHalf.PositionM.Z, AtHalf.Attitude.GetAngle(),
		LongHalf.Attitude.AngularDistance(ExpectedShortHalf),
		CosmInterpolatePose(Previous, Current, -3.0).PositionM.Equals(Previous.PositionM, 1.0e-12) ? 0.0 : 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselRigidBodyLegacyParityTest, "CosmFoundry.Vessel.RigidBodyLegacyParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVesselRigidBodyLegacyParityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double Dt = 1.0 / 120.0;
	const FVector Accel(0.4, -1.1, 9.8);
	const FVector Torque(50.0, -20.0, 10.0);
	const FVector InitialPos(1200.0, -1600.0, 12.0);
	const FVector InitialVel(0.3, -1.0, 4.0);
	const FVector InitialOmega(0.1, 0.2, -0.05);
	const FQuat InitialAttitude(FVector::UpVector, 0.4);
	const FCosmInertiaTensor Inertia = FCosmInertiaTensor::FromDiagonal(FVector(850.0, 780.0, 500.0));
	const FCosmInertiaTensor Inverse = Inertia.Inverse();

	FCosmVesselRigidBodyState Body;
	Body.PositionM = InitialPos;
	Body.LinearVelocityMps = InitialVel;
	Body.Attitude = InitialAttitude;
	Body.AngularVelocityLocalRadPerSec = InitialOmega;
	Body.InertiaLocalKgM2 = Inertia;
	Body.InverseInertiaLocalKgM2 = Inverse;

	FVector LegacyPos = InitialPos;
	FVector LegacyVel = InitialVel;
	FVector LegacyOmega = InitialOmega;
	FQuat LegacyAttitude = InitialAttitude;
	bool bDamping = false;
	for (int32 Step = 0; Step < 240; ++Step)
	{
		// Alternate damping on/off so both branches of the legacy RK4 step are covered.
		bDamping = (Step / 60) % 2 == 1;
		FCosmVesselDynamics::AdvanceTranslation(LegacyPos, LegacyVel, Accel, Dt);
		Body.AdvanceTranslationSymplectic(Accel, Dt);
		const TOptional<FQuat> LegacyDelta = FCosmVesselDynamics::AdvanceRotation(
			LegacyOmega, Torque, Inertia, Inverse, bDamping, Dt);
		LegacyAttitude = (LegacyAttitude * LegacyDelta.Get(FQuat::Identity)).GetNormalized();
		Body.AdvanceRotation(Torque, bDamping, Dt);
	}
	TestTrue(TEXT("New core translation matches legacy Dynamics"), Body.PositionM.Equals(LegacyPos, 1.0e-10)
		&& Body.LinearVelocityMps.Equals(LegacyVel, 1.0e-10));
	TestTrue(TEXT("New core rotation matches legacy Dynamics"), Body.AngularVelocityLocalRadPerSec.Equals(LegacyOmega, 1.0e-10)
		&& Body.Attitude.Equals(LegacyAttitude, 1.0e-10));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
