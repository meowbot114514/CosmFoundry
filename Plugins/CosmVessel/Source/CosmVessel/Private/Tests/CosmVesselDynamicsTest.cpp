#if WITH_DEV_AUTOMATION_TESTS

#include "CosmVesselDynamics.h"
#include "CosmInertia.h"
#include "CosmRecovery.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmManualDynamicsParityTest, "CosmFoundry.Part.ManualDynamicsParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmManualDynamicsParityTest::RunTest(const FString& Parameters)
{
	const FCosmVesselIntegrationSlice ContactSlice = FCosmVesselDynamics::MakeManualSlice(1.0, true);
	const FCosmVesselIntegrationSlice OpenSlice = FCosmVesselDynamics::MakeManualSlice(1.0, false);
	const FCosmVesselIntegrationSlice ShortSlice = FCosmVesselDynamics::MakeManualSlice(0.02, true);
	TestEqual(TEXT("A long ground-contact slice retains sixteen 120 Hz translation substeps"),
		ContactSlice.TranslationSubsteps, 16);
	TestEqual(TEXT("A ground-contact substep is still capped at 1/120 s"),
		ContactSlice.GetTranslationSubstepSec(), 1.0 / 120.0);
	TestEqual(TEXT("A long free-flight slice retains the half-second cap"), OpenSlice.DurationSec, 0.5);
	TestEqual(TEXT("Free flight also retains its maximum translation substep count"), OpenSlice.TranslationSubsteps, 16);
	TestEqual(TEXT("A fractional ground-contact slice rounds up the translation substep count"),
		ShortSlice.TranslationSubsteps, 3);

	const FVector InitialPositionM(1200.0, -1600.0, 12.0);
	const FVector InitialVelocityMps(0.3, -1.0, 4.0);
	const FVector AccelerationMps2(0.45, -1.1, 0.35);
	const FVector InitialAngularVelocityRadPerSec(0.0, 0.12, 0.0);
	const FVector InertiaDiagonalKgM2(850.0, 780.0, 500.0);
	const FVector TorqueNm(0.0, 60.0, 0.0);
	const double AngularAccelerationRadPerSecSquared = TorqueNm.Y / InertiaDiagonalKgM2.Y;
	const FQuat InitialAttitude(FVector::UpVector, 0.4);
	FVector PositionM = InitialPositionM;
	FVector VelocityMps = InitialVelocityMps;
	FVector AngularVelocityRadPerSec = InitialAngularVelocityRadPerSec;
	FQuat Attitude = InitialAttitude;
	double ElapsedSec = 0.0;
	double SumSquaredSubstepsSec2 = 0.0;

	// Over ten seconds, exercise whole 120 Hz steps and the fractional slices
	// left at the end of a frame. Check the discrete Euler solution at each frame.
	const double StepDurationsSec[] = {1.0 / 120.0, 1.0 / 240.0, 1.0 / 240.0};
	for (int32 Frame = 0; Frame < 600; ++Frame)
	{
		for (const double SliceDurationSec : StepDurationsSec)
		{
			const FCosmVesselIntegrationSlice Slice = FCosmVesselDynamics::MakeManualSlice(SliceDurationSec, false);
			FCosmVesselDynamics::AdvanceTranslation(PositionM, VelocityMps, AccelerationMps2, Slice.GetTranslationSubstepSec());
			const TOptional<FQuat> LocalRotation = FCosmVesselDynamics::AdvanceRotation(
				AngularVelocityRadPerSec, TorqueNm, InertiaDiagonalKgM2, false, Slice.DurationSec);
			Attitude = Attitude * LocalRotation.Get(FQuat::Identity);
			ElapsedSec += SliceDurationSec;
			SumSquaredSubstepsSec2 += SliceDurationSec * SliceDurationSec;
		}
		const double EulerDisplacementFactorSec2 = 0.5 * (FMath::Square(ElapsedSec) + SumSquaredSubstepsSec2);
		const FVector ExpectedPositionM = InitialPositionM + InitialVelocityMps * ElapsedSec
			+ AccelerationMps2 * EulerDisplacementFactorSec2;
		const FVector ExpectedVelocityMps = InitialVelocityMps + AccelerationMps2 * ElapsedSec;
		const double ExpectedAngleRad = InitialAngularVelocityRadPerSec.Y * ElapsedSec
			+ AngularAccelerationRadPerSecSquared * EulerDisplacementFactorSec2;
		const FQuat ExpectedAttitude = InitialAttitude * FQuat(FVector::RightVector, ExpectedAngleRad);
		if (!PositionM.Equals(ExpectedPositionM, 1.0e-8)
			|| !VelocityMps.Equals(ExpectedVelocityMps, 1.0e-9)
			|| !FMath::IsNearlyEqual(AngularVelocityRadPerSec.Y,
				InitialAngularVelocityRadPerSec.Y + AngularAccelerationRadPerSecSquared * ElapsedSec, 1.0e-9)
			|| !Attitude.Equals(ExpectedAttitude, 1.0e-9))
		{
			AddError(FString::Printf(TEXT("Manual dynamics diverged from the legacy Euler solution at frame %d"), Frame + 1));
			return false;
		}
	}
	TestEqual(TEXT("The parity trajectory spans ten seconds"), ElapsedSec, 10.0, 1.0e-9);

	FVector RestAngularVelocity = FVector::ZeroVector;
	TestFalse(TEXT("A resting craft emits no local rotation"),
		FCosmVesselDynamics::AdvanceRotation(RestAngularVelocity, FVector::ZeroVector, InertiaDiagonalKgM2, false, 0.01).IsSet());
	FVector DampedSpin(0.0, 1.0, 0.0);
	FCosmVesselDynamics::AdvanceRotation(DampedSpin, TorqueNm, InertiaDiagonalKgM2, true, 0.1);
	TestEqual(TEXT("Aerodynamic damping is applied after the local torque step"),
		DampedSpin.Y, (1.0 + AngularAccelerationRadPerSecSquared * 0.1) * FMath::Exp(-0.14), 1.0e-9);
	FVector CappedSpin(0.0, 2.0, 0.0);
	FCosmVesselDynamics::AdvanceRotation(CappedSpin, TorqueNm, InertiaDiagonalKgM2, false, 0.1);
	TestEqual(TEXT("Angular speed still caps at 1.8 rad/s"), CappedSpin.Size(), 1.8, 1.0e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselRigidBodyGyroTest, "CosmFoundry.Vessel.RigidBodyGyroscopic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVesselRigidBodyGyroTest::RunTest(const FString& Parameters)
{
	// A torque-free asymmetric body must keep its inertial angular momentum and
	// kinetic energy. The old torque-only step had no w x (I w) term and drifted
	// by about one percent over this interval.
	const FCosmInertiaTensor Inertia = FCosmInertiaTensor::FromDiagonal(FVector(1.0, 2.0, 3.0));
	const FCosmInertiaTensor Inverse = Inertia.Inverse();
	const FVector InitialSpin(0.1, 0.5, 1.0);
	const FVector InitialMomentum = Inertia.Multiply(InitialSpin);
	const double InitialMomentumMag = InitialMomentum.Size();
	const double InitialEnergy = 0.5 * (InitialMomentum | InitialSpin);
	const double DurationSec = 10.0;
	auto IntegrateFreeSpin = [&](int32 Hz, double& OutMomentumError, double& OutEnergyError, FVector& OutFinalSpin)
	{
		FVector Spin = InitialSpin;
		FQuat Attitude = FQuat::Identity;
		const double Dt = 1.0 / Hz;
		const int32 Steps = FMath::RoundToInt32(DurationSec * Hz);
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			const TOptional<FQuat> Delta = FCosmVesselDynamics::AdvanceRotation(
				Spin, FVector::ZeroVector, Inertia, Inverse, false, Dt);
			Attitude = (Attitude * Delta.Get(FQuat::Identity)).GetNormalized();
		}
		const FVector FinalMomentum = Attitude.RotateVector(Inertia.Multiply(Spin));
		OutMomentumError = (FinalMomentum - InitialMomentum).Size() / InitialMomentumMag;
		const double FinalEnergy = 0.5 * (Inertia.Multiply(Spin) | Spin);
		OutEnergyError = FMath::Abs(FinalEnergy - InitialEnergy) / InitialEnergy;
		OutFinalSpin = Spin;
	};
	double Momentum120 = 0.0, Energy120 = 0.0, Momentum240 = 0.0, Energy240 = 0.0;
	FVector Final120, Final240;
	IntegrateFreeSpin(120, Momentum120, Energy120, Final120);
	IntegrateFreeSpin(240, Momentum240, Energy240, Final240);
	AddInfo(FString::Printf(TEXT("Torque-free asymmetric spin: 120 Hz dL=%.3e dE=%.3e, 240 Hz dL=%.3e dE=%.3e"),
		Momentum120, Energy120, Momentum240, Energy240));
	TestTrue(TEXT("120 Hz keeps inertial angular momentum"), Momentum120 < 1.0e-8);
	TestTrue(TEXT("120 Hz keeps rotational kinetic energy"), Energy120 < 1.0e-8);
	TestTrue(TEXT("240 Hz keeps inertial angular momentum"), Momentum240 < 1.0e-8);
	TestTrue(TEXT("240 Hz keeps rotational kinetic energy"), Energy240 < 1.0e-8);
	TestTrue(TEXT("120 and 240 Hz converge on the same final spin"), Final120.Equals(Final240, 1.0e-5));

	// A principal-axis spin has no gyroscopic term; the result must match the
	// analytic angular acceleration and the integrated angle.
	const FCosmInertiaTensor Symmetric = FCosmInertiaTensor::FromDiagonal(FVector(1000.0, 1000.0, 800.0));
	const FCosmInertiaTensor SymmetricInverse = Symmetric.Inverse();
	const FVector Torque(0.0, 50.0, 0.0);
	FVector Spin(0.0, 0.2, 0.0);
	FQuat Attitude = FQuat::Identity;
	const double Dt = 1.0 / 120.0;
	for (int32 Step = 0; Step < 120; ++Step)
	{
		const TOptional<FQuat> Delta = FCosmVesselDynamics::AdvanceRotation(
			Spin, Torque, Symmetric, SymmetricInverse, false, Dt);
		Attitude = (Attitude * Delta.Get(FQuat::Identity)).GetNormalized();
	}
	TestEqual(TEXT("Constant torque integrates to the analytic angular velocity"), Spin.Y, 0.25, 1.0e-9);
	const double ExpectedAngleRad = 0.5 * (0.2 + 0.25) * 1.0;
	TestEqual(TEXT("Attitude follows the average angular velocity"), Attitude.GetAngle(), ExpectedAngleRad, 1.0e-6);

	// Damping and the speed cap still live at the end of the step.
	FVector DampedSpin(0.0, 1.0, 0.0);
	FCosmVesselDynamics::AdvanceRotation(DampedSpin, FVector::ZeroVector, Symmetric, SymmetricInverse, true, 0.1);
	TestEqual(TEXT("Aero damping multiplies the spin by exp(-1.4 dt)"), DampedSpin.Y, FMath::Exp(-0.14), 1.0e-9);
	FVector FastSpin(0.0, 2.0, 0.0);
	FCosmVesselDynamics::AdvanceRotation(FastSpin, FVector::ZeroVector, Symmetric, SymmetricInverse, false, 0.1);
	TestEqual(TEXT("Angular speed stays capped at 1.8 rad/s"), FastSpin.Size(), 1.8, 1.0e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselContactConvergenceTest, "CosmFoundry.Vessel.ContactConvergence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVesselContactConvergenceTest::RunTest(const FString& Parameters)
{
	// A four-legged pod dropped under gravity with a small tilt: translation and
	// rotation are integrated together from the same per-foot reactions. 120 Hz
	// and 240 Hz must agree on peak compression and total normal impulse within
	// two percent, which is the S12 convergence target.
	struct FDropResult
	{
		double PeakCompressionM = 0.0;
		double NormalImpulseNs = 0.0;
		double FinalHeightM = 0.0;
		double FinalTiltRad = 0.0;
	};
	const double MassKg = 1000.0;
	const double GravityMps2 = 9.80665;
	const FVector Up(0.0, 0.0, 1.0);
	const FCosmInertiaTensor Inertia = FCosmInertiaTensor::FromDiagonal(FVector(800.0, 800.0, 1400.0));
	const FCosmInertiaTensor Inverse = Inertia.Inverse();
	const TArray<FVector> Tips = {FVector(1.0, 1.0, -1.0), FVector(1.0, -1.0, -1.0),
		FVector(-1.0, 1.0, -1.0), FVector(-1.0, -1.0, -1.0)};
	auto Drop = [&](double Hz)
	{
		const double Dt = 1.0 / Hz;
		FVector Position(0.0, 0.0, 2.0);
		FVector Velocity(0.0, 0.0, -1.0);
		FVector Omega = FVector::ZeroVector;
		FQuat Attitude(FQuat(FVector::RightVector, 0.05)); // a slight initial lean
		FDropResult Result;
		const int32 Steps = FMath::RoundToInt32(4.0 * Hz);
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			const FVector LocalUp = Attitude.UnrotateVector(Up);
			const CosmRecovery::FGearReaction Gear = CosmRecovery::SolveGear(Tips, FVector::ZeroVector,
				LocalUp, Position.Z, Attitude.UnrotateVector(Velocity), Omega, MassKg, Dt);
			Result.PeakCompressionM = FMath::Max(Result.PeakCompressionM, Gear.DeepestM);
			const FVector ContactWorldN = Attitude.RotateVector(Gear.ForceN);
			Result.NormalImpulseNs += FMath::Max(0.0, FVector::DotProduct(ContactWorldN, Up)) * Dt;
			const FVector Acceleration = (ContactWorldN / MassKg) - Up * GravityMps2;
			FCosmVesselDynamics::AdvanceTranslation(Position, Velocity, Acceleration, Dt);
			const TOptional<FQuat> Delta = FCosmVesselDynamics::AdvanceRotation(
				Omega, Gear.TorqueNm, Inertia, Inverse, false, Dt);
			Attitude = (Attitude * Delta.Get(FQuat::Identity)).GetNormalized();
		}
		Result.FinalHeightM = Position.Z;
		Result.FinalTiltRad = Attitude.GetAngle();
		return Result;
	};
	const FDropResult Coarse = Drop(120.0);
	const FDropResult Fine = Drop(240.0);
	AddInfo(FString::Printf(TEXT("Pod drop: 120 Hz comp=%.4f m impulse=%.1f Ns h=%.4f tilt=%.4f; 240 Hz comp=%.4f m impulse=%.1f Ns h=%.4f tilt=%.4f"),
		Coarse.PeakCompressionM, Coarse.NormalImpulseNs, Coarse.FinalHeightM, Coarse.FinalTiltRad,
		Fine.PeakCompressionM, Fine.NormalImpulseNs, Fine.FinalHeightM, Fine.FinalTiltRad));
	TestTrue(TEXT("The pod actually lands on its feet"), Fine.PeakCompressionM > 0.1 && Fine.PeakCompressionM < CosmRecovery::LegStrokeM);
	TestTrue(TEXT("Peak compression converges within 2%"),
		FMath::Abs(Coarse.PeakCompressionM - Fine.PeakCompressionM) < 0.02 * Fine.PeakCompressionM);
	TestTrue(TEXT("Normal impulse converges within 2%"),
		FMath::Abs(Coarse.NormalImpulseNs - Fine.NormalImpulseNs) < 0.02 * Fine.NormalImpulseNs);
	TestTrue(TEXT("The pod does not tip over"), Fine.FinalTiltRad < 0.5);
	return true;
}

#endif
