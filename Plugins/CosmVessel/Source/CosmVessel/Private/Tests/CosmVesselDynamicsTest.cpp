#if WITH_DEV_AUTOMATION_TESTS

#include "CosmVesselDynamics.h"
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

#endif
