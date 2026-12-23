// T1/T2 rigid body gameplay tests: real AVessel fixed-step render
// interpolation/extrapolation and frame-rate independence.
#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmRigidBody.h"
#include "CosmTimeSubsystem.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFixedStepRenderPoseTest, "CosmFoundry.Flight.FixedStepRenderPose", GameplayFlags)
bool FCosmFixedStepRenderPoseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("driving manual fixed-step frames and checking rendered poses"), [this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		if (!TestTrue(TEXT("Time, orbit and origin subsystems are available"), Time && Orbit && Origin))
		{
			return true;
		}

		const double StartSec = 1000.0;
		const double FixedDt = 1.0 / 120.0;
		const double RadiusM = Home.SurfaceRadiusM + FMath::Max(200000.0, Home.AtmosphereTopM + 50000.0);
		const FVector InitialRelPos(RadiusM, 0.0, 0.0);
		const FVector InitialRelVel(0.0, FMath::Sqrt(Home.GM / RadiusM), 0.0);
		const FQuat InitialAttitude = FQuat(FVector::UpVector, 0.35);
		const FVector InitialSpin(0.05, 0.12, 0.2);

		auto ResetShip = [&]()
		{
			Time->SetUniverseTime(StartSec);
			Ship.CutThrottle();
			Ship.StopRcs();
			Ship.SetSasMode(0);
			Ship.SetAutomationCommand({});
			auto Steering = Ship.CaptureSteeringState();
			Steering.Throttle = 0.0;
			Steering.SasMode = 0;
			Steering.ManualAngularVelocityLocalRad = InitialSpin;
			Steering.GuidanceDirection = FVector::ZeroVector;
			Steering.GuidanceThrottleAxis = 0.0f;
			Steering.GuidanceThrottleTarget.Reset();
			Steering.GuidanceAlignmentAxis = FVector::ZeroVector;
			Steering.EngineDeltaVMps = FVector::ZeroVector;
			Steering.RcsTranslation = FVector::ZeroVector;
			Steering.RcsRemainingSec = 0.0;
			Ship.RestoreSteeringState(Steering);
			Ship.SetActorRotation(InitialAttitude);
			Ship.SetBodyRelativeState(Home.Handle, InitialRelPos, InitialRelVel);
		};

		auto ExpectedRenderPose = [&](bool& bOk, FVector& OutUniPos, FQuat& OutAttitude)
		{
			bOk = false;
			const double Alpha = Ship.GetManualRenderAlpha();
			FCosmVesselPose CurrentPose;
			CurrentPose.PositionM = Ship.GetManualRelPosM();
			CurrentPose.Attitude = Ship.GetManualAttitude();
			FCosmVesselPose PreviousPose;
			PreviousPose.PositionM = Ship.GetManualPreviousRelPosM();
			PreviousPose.Attitude = Ship.GetManualPreviousAttitude();
			// S24 fixed-step rendering extrapolates the last completed step to
			// the render epoch: next = current + (current - previous).
			FCosmVesselPose NextPose;
			NextPose.PositionM = CurrentPose.PositionM + (CurrentPose.PositionM - PreviousPose.PositionM);
			const FQuat StepDelta = (PreviousPose.Attitude.Inverse() * CurrentPose.Attitude).GetNormalized();
			NextPose.Attitude = (CurrentPose.Attitude * StepDelta).GetNormalized();
			const FCosmVesselPose RenderPose = CosmInterpolatePose(CurrentPose, NextPose, Alpha);
			FCosmBodyInfo RenderBody;
			const double RenderEpochSec = Ship.GetStateUniverseTimeSec() + Alpha * FixedDt;
			if (!Orbit->GetBodyInfoAtTime(Home.Handle, RenderEpochSec, RenderBody))
			{
				return;
			}
			OutUniPos = RenderBody.UniPosM + RenderPose.PositionM;
			OutAttitude = RenderPose.Attitude;
			bOk = true;
		};

		auto CheckRenderPose = [&](const TCHAR* Label, double& OutPosErr, double& OutAttErr)
		{
			bool bOk = false;
			FVector ExpectedUniPos = FVector::ZeroVector;
			FQuat ExpectedAttitude = FQuat::Identity;
			ExpectedRenderPose(bOk, ExpectedUniPos, ExpectedAttitude);
			if (!bOk) { AddError(FString::Printf(TEXT("%s: render body info unavailable"), Label)); return; }
			const FVector ActorUniPos = Origin->ToUniverseM(Ship.GetActorLocation());
			OutPosErr = (ActorUniPos - ExpectedUniPos).Size();
			OutAttErr = Ship.GetActorQuat().AngularDistance(ExpectedAttitude);
			AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-T09 %s alpha=%.6f posErr=%.3e attErr=%.3e"), Label,
				Ship.GetManualRenderAlpha(), OutPosErr, OutAttErr));
			TestTrue(FString::Printf(TEXT("%s actor location matches the fixed-step render pose"), Label), OutPosErr < 1.0e-3);
			TestTrue(FString::Printf(TEXT("%s actor rotation matches the fixed-step render pose"), Label), OutAttErr < 1.0e-4);
		};

		ResetShip();
		const double Frame60 = 1.0 / 60.0;
		for (int32 Frame = 1; Frame <= 10; ++Frame)
		{
			Time->SetUniverseTime(StartSec + Frame * Frame60);
			Ship.Tick(static_cast<float>(Frame60));
		}
		const double StateTimeAfterTenFrames = Ship.GetStateUniverseTimeSec();
		TestTrue(TEXT("Ten 1/60 s frames run twenty 1/120 s fixed steps"),
			FMath::Abs((StateTimeAfterTenFrames - StartSec) - 20.0 * FixedDt) < 1.0e-6);
		TestTrue(TEXT("Vessel stays in manual flight above the atmosphere"), !Ship.IsOnRails());
		TestTrue(TEXT("Quarter-second render remainder returns to zero"),
			FMath::Abs(Ship.GetManualRenderAlpha()) < 1.0e-5);
		double PosErr0 = 0.0, AttErr0 = 0.0;
		CheckRenderPose(TEXT("alpha0"), PosErr0, AttErr0);

		// Sample alpha 0.5 and 0.99 by advancing the universe clock by partial
		// fixed steps without crossing a step boundary.
		Time->SetUniverseTime(Time->GetUniverseTime() + 0.5 * FixedDt);
		Ship.Tick(static_cast<float>(0.5 * FixedDt));
		TestTrue(TEXT("Alpha reaches 0.5 after half a fixed step"),
			FMath::Abs(Ship.GetManualRenderAlpha() - 0.5) < 1.0e-4);
		double PosErrHalf = 0.0, AttErrHalf = 0.0;
		CheckRenderPose(TEXT("alpha0.5"), PosErrHalf, AttErrHalf);

		Time->SetUniverseTime(Time->GetUniverseTime() + 0.49 * FixedDt);
		Ship.Tick(static_cast<float>(0.49 * FixedDt));
		TestTrue(TEXT("Alpha reaches 0.99 after another partial fixed step"),
			FMath::Abs(Ship.GetManualRenderAlpha() - 0.99) < 1.0e-4);
		double PosErr99 = 0.0, AttErr99 = 0.0;
		CheckRenderPose(TEXT("alpha0.99"), PosErr99, AttErr99);

		const double StateTimeBeforeStep = Ship.GetStateUniverseTimeSec();
		Time->SetUniverseTime(Time->GetUniverseTime() + 0.02 * FixedDt);
		Ship.Tick(static_cast<float>(0.02 * FixedDt));
		TestTrue(TEXT("Crossing the next boundary runs exactly one fixed step"),
			FMath::Abs((Ship.GetStateUniverseTimeSec() - StateTimeBeforeStep) - FixedDt) < 1.0e-7);

		// Frame-rate independence over the same two seconds of simulated time.
		const double DurationSec = 2.0;
		TArray<FVector> EndPositions;
		TArray<FQuat> EndAttitudes;
		TArray<FVector> EndVelocities;
		const int32 Rates[] = { 30, 60, 144, 240 };
		for (const int32 Fps : Rates)
		{
			ResetShip();
			const int32 FrameCount = FMath::RoundToInt(static_cast<double>(Fps) * DurationSec);
			const double FrameDt = DurationSec / static_cast<double>(FrameCount);
			for (int32 Frame = 1; Frame <= FrameCount; ++Frame)
			{
				Time->SetUniverseTime(StartSec + static_cast<double>(Frame) * FrameDt);
				Ship.Tick(static_cast<float>(FrameDt));
			}
			AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-T09 fps=%d stateDt=%.6f alpha=%.3e pos=(%.3f,%.3f,%.3f)"),
				Fps, Ship.GetStateUniverseTimeSec() - StartSec, Ship.GetManualRenderAlpha(),
				Ship.GetUniversePosMeters().X, Ship.GetUniversePosMeters().Y, Ship.GetUniversePosMeters().Z));
			TestTrue(FString::Printf(TEXT("%d FPS runs the same 240 fixed steps"), Fps),
				FMath::Abs((Ship.GetStateUniverseTimeSec() - StartSec) - DurationSec) < 1.0e-5);
			EndPositions.Add(Ship.GetUniversePosMeters());
			EndAttitudes.Add(Ship.GetPhysicsAttitude());
			EndVelocities.Add(Ship.GetUniverseVelMps());
		}
		double MaxPosDiff = 0.0;
		double MaxAttDiff = 0.0;
		double MaxVelDiff = 0.0;
		for (int32 Index = 0; Index < EndPositions.Num(); ++Index)
		{
			MaxPosDiff = FMath::Max(MaxPosDiff, (EndPositions[Index] - EndPositions.Last()).Size());
			MaxAttDiff = FMath::Max(MaxAttDiff, EndAttitudes[Index].AngularDistance(EndAttitudes.Last()));
			MaxVelDiff = FMath::Max(MaxVelDiff, (EndVelocities[Index] - EndVelocities.Last()).Size());
		}
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-T09 rates=4 maxPosDiff=%.3e maxAttDiff=%.3e maxVelDiff=%.3e"),
			MaxPosDiff, MaxAttDiff, MaxVelDiff));
		TestTrue(TEXT("30/60/144/240 FPS trajectories agree in position (1e-5 m)"), MaxPosDiff < 1.0e-5);
		TestTrue(TEXT("30/60/144/240 FPS trajectories agree in attitude (1e-5 rad)"), MaxAttDiff < 1.0e-5);
		TestTrue(TEXT("30/60/144/240 FPS trajectories agree in velocity (1e-5 m/s)"), MaxVelDiff < 1.0e-5);
		return true;
	}, 60.0);
	AddCommand(Scenario);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
