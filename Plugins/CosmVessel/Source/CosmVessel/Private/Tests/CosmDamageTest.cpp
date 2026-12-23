// S27 joint damage core tests: sustained time-window envelope, impulse
// damage accumulation, per-mode capacity overrides and snapshot validation.
// Pure core: no UWorld or actor required.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmDamage.h"
#include "CosmStructure.h"

namespace
{
	constexpr EAutomationTestFlags DamageTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	CosmStructure::FCosmEdgeLoad MakeEdgeLoad(
		int32 JointIndex, double AxialN, double ShearN = 0.0,
		double BendingNm = 0.0, double TorsionNm = 0.0)
	{
		CosmStructure::FCosmEdgeLoad Edge;
		Edge.JointIndex = JointIndex;
		Edge.ChildPartIndex = JointIndex;
		Edge.Load.ChildPartIndex = JointIndex;
		Edge.Load.AxialN = AxialN;
		Edge.Load.ShearN = ShearN;
		Edge.Load.BendingNm = BendingNm;
		Edge.Load.TorsionNm = TorsionNm;
		return Edge;
	}

	CosmStructure::FCosmJointCapacity MakeCaptureCapacity(double StrengthN)
	{
		CosmStructure::FCosmJointCapacity Capacity;
		Capacity.AxialN = StrengthN;
		Capacity.ShearN = StrengthN;
		Capacity.BendingNm = StrengthN;
		Capacity.TorsionNm = StrengthN;
		return Capacity;
	}

	CosmDamage::FCosmDamageOptions MakeTestOptions()
	{
		CosmDamage::FCosmDamageOptions Options;
		Options.WindowSec = 0.12;
		Options.OverloadTimeSec = 0.20;
		Options.InstantBreakUtilization = 2.0;
		Options.ImpulseDamageGain = 0.5;
		return Options;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDamageTimeWindowTest, "CosmFoundry.Damage.TimeWindow", DamageTestFlags)
bool FCosmDamageTimeWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double Dt = 1.0 / 120.0;
	const CosmDamage::FCosmDamageOptions Options = MakeTestOptions();

	// 1. Below rated load never accumulates damage.
	{
		CosmDamage::FCosmDamageTracker Tracker;
		Tracker.Configure(Options);
		Tracker.SetJointCount(1);
		const TArray<CosmStructure::FCosmJointCapacity> Capacities{ MakeCaptureCapacity(1000.0) };
		TArray<CosmStructure::FCosmEdgeLoad> Loads{ MakeEdgeLoad(0, 800.0) };
		for (int32 StepIndex = 0; StepIndex < 120; ++StepIndex)
		{
			const CosmDamage::FCosmDamageStepResult Result = Tracker.Update(Dt, Loads, Capacities, false);
			TestTrue(TEXT("Below-rated load never fails"), Result.NewlyFailedJoints.IsEmpty());
		}
		TestEqual(TEXT("Below-rated load leaves zero damage"), Tracker.GetDamage(0), 0.0, 1.0e-15);
		TestEqual(TEXT("Below-rated envelope tracks raw utilization"), Tracker.GetEnvelope(0), 0.8, 1.0e-12);
	}

	// 2. A short single-step spike below the instant-break threshold does not
	//    break: it leaves small damage and the envelope decays below 1.
	{
		CosmDamage::FCosmDamageTracker Tracker;
		Tracker.Configure(Options);
		Tracker.SetJointCount(1);
		const TArray<CosmStructure::FCosmJointCapacity> Capacities{ MakeCaptureCapacity(1000.0) };
		TArray<CosmStructure::FCosmEdgeLoad> Spike{ MakeEdgeLoad(0, 1600.0) };
		const CosmDamage::FCosmDamageStepResult First = Tracker.Update(Dt, Spike, Capacities, false);
		const double ExpectedDamage = 0.6 * Dt / Options.OverloadTimeSec;
		AddInfo(FString::Printf(TEXT("Time-window spike: damage=%.6f envelope=%.4f expected=%.6f"),
			Tracker.GetDamage(0), Tracker.GetEnvelope(0), ExpectedDamage));
		TestTrue(TEXT("Short spike does not fail immediately"), First.NewlyFailedJoints.IsEmpty());
		TestEqual(TEXT("Short spike damage follows envelope formula"), Tracker.GetDamage(0), ExpectedDamage, 1.0e-12);
		TestEqual(TEXT("Short spike envelope equals the raw spike"), Tracker.GetEnvelope(0), 1.6, 1.0e-12);
		TArray<CosmStructure::FCosmEdgeLoad> NoLoad{ MakeEdgeLoad(0, 0.0) };
		for (int32 StepIndex = 0; StepIndex < 30; ++StepIndex)
		{
			Tracker.Update(Dt, NoLoad, Capacities, false);
		}
		const double ExpectedDecayed = 1.6 * FMath::Exp(-30.0 * Dt / Options.WindowSec);
		const double DamageAfterDecay = Tracker.GetDamage(0);
		TestEqual(TEXT("Envelope decays exponentially inside the window"), Tracker.GetEnvelope(0), ExpectedDecayed, 1.0e-9);
		TestTrue(TEXT("Decayed envelope is below 1"), Tracker.GetEnvelope(0) < 1.0);
		TestTrue(TEXT("Residual envelope above 1 adds a small amount of damage during the window"),
			DamageAfterDecay > ExpectedDamage && DamageAfterDecay < 0.15);
		for (int32 StepIndex = 0; StepIndex < 30; ++StepIndex)
		{
			Tracker.Update(Dt, NoLoad, Capacities, false);
		}
		TestEqual(TEXT("Damage stops growing once the envelope is below 1"),
			Tracker.GetDamage(0), DamageAfterDecay, 1.0e-15);
		TestFalse(TEXT("Short spike never fails"), Tracker.IsFailed(0));
	}

	// 3. Sustained 1.3x overload fails after the analytic window (~80 steps).
	{
		CosmDamage::FCosmDamageTracker Tracker;
		Tracker.Configure(Options);
		Tracker.SetJointCount(1);
		const TArray<CosmStructure::FCosmJointCapacity> Capacities{ MakeCaptureCapacity(1000.0) };
		TArray<CosmStructure::FCosmEdgeLoad> Loads{ MakeEdgeLoad(0, 1300.0) };
		int32 FailedStep = INDEX_NONE;
		for (int32 StepIndex = 1; StepIndex <= 200 && FailedStep == INDEX_NONE; ++StepIndex)
		{
			const CosmDamage::FCosmDamageStepResult Result = Tracker.Update(Dt, Loads, Capacities, false);
			if (!Result.NewlyFailedJoints.IsEmpty())
			{
				FailedStep = StepIndex;
			}
		}
		const double ExpectedDamagePerStep = 0.3 * Dt / Options.OverloadTimeSec;
		const int32 ExpectedStep = FMath::CeilToInt(1.0 / ExpectedDamagePerStep);
		AddInfo(FString::Printf(TEXT("Time-window sustained: failed step=%d expected=%d damage=%.4f envelope=%.4f"),
			FailedStep, ExpectedStep, Tracker.GetDamage(0), Tracker.GetEnvelope(0)));
		TestEqual(TEXT("Sustained overload fails at the analytic step"), FailedStep, ExpectedStep);
		TestTrue(TEXT("Sustained failure marks the joint failed"), Tracker.IsFailed(0));
		const CosmDamage::FCosmDamageStepResult After = Tracker.Update(Dt, Loads, Capacities, false);
		TestTrue(TEXT("Already failed joint is not reported twice"), After.NewlyFailedJoints.IsEmpty());
	}

	// 4. Extreme single-step utilization fails immediately even below a full
	//    overload window.
	{
		CosmDamage::FCosmDamageTracker Tracker;
		Tracker.Configure(Options);
		Tracker.SetJointCount(2);
		const TArray<CosmStructure::FCosmJointCapacity> Capacities{ MakeCaptureCapacity(1000.0), MakeCaptureCapacity(1000.0) };
		TArray<CosmStructure::FCosmEdgeLoad> Loads{
			MakeEdgeLoad(1, 2100.0),
			MakeEdgeLoad(0, 2400.0) };
		const CosmDamage::FCosmDamageStepResult Result = Tracker.Update(Dt, Loads, Capacities, false);
		TestEqual(TEXT("Both extreme overloads fail at once"), Result.NewlyFailedJoints.Num(), 2);
		if (Result.NewlyFailedJoints.Num() == 2)
		{
			TestEqual(TEXT("Newly failed joints are sorted ascending"), Result.NewlyFailedJoints[0], 0);
			TestEqual(TEXT("Newly failed joints keep ascending order"), Result.NewlyFailedJoints[1], 1);
		}
		TestEqual(TEXT("Instant break records maximum utilization"), Result.MaxUtilization, 2.4, 1.0e-12);
		TestEqual(TEXT("Instant break sets damage to 1"), Tracker.GetDamage(1), 1.0, 1.0e-12);
	}

	// 5. Disabled tracker only reports raw utilization, no damage/failure.
	{
		CosmDamage::FCosmDamageOptions Disabled = Options;
		Disabled.bEnabled = false;
		CosmDamage::FCosmDamageTracker Tracker;
		Tracker.Configure(Disabled);
		Tracker.SetJointCount(1);
		const TArray<CosmStructure::FCosmJointCapacity> Capacities{ MakeCaptureCapacity(1000.0) };
		TArray<CosmStructure::FCosmEdgeLoad> Loads{ MakeEdgeLoad(0, 5000.0) };
		const CosmDamage::FCosmDamageStepResult Result = Tracker.Update(Dt, Loads, Capacities, false);
		TestEqual(TEXT("Disabled tracker still reports max utilization"), Result.MaxUtilization, 5.0, 1.0e-12);
		TestTrue(TEXT("Disabled tracker never fails"), Result.NewlyFailedJoints.IsEmpty());
		TestEqual(TEXT("Disabled tracker leaves damage at zero"), Tracker.GetDamage(0), 0.0, 1.0e-15);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDamageImpulseTest, "CosmFoundry.Damage.ImpulseAccumulation", DamageTestFlags)
bool FCosmDamageImpulseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const CosmDamage::FCosmDamageOptions Options = MakeTestOptions();
	const TArray<CosmStructure::FCosmJointCapacity> Capacities{ MakeCaptureCapacity(1000.0) };

	// Single impulse 1.4x adds (1.4-1)*gain = 0.2 damage without breaking.
	CosmDamage::FCosmDamageTracker Tracker;
	Tracker.Configure(Options);
	Tracker.SetJointCount(1);
	TArray<CosmStructure::FCosmEdgeLoad> Impulse{ MakeEdgeLoad(0, 1400.0) };
	CosmDamage::FCosmDamageStepResult Result = Tracker.Update(0.0, Impulse, Capacities, true);
	TestTrue(TEXT("Single moderate impulse does not fail"), Result.NewlyFailedJoints.IsEmpty());
	TestEqual(TEXT("Impulse damage uses gain formula"), Tracker.GetDamage(0), 0.4 * Options.ImpulseDamageGain, 1.0e-12);
	TestEqual(TEXT("Impulse updates the envelope"), Tracker.GetEnvelope(0), 1.4, 1.0e-12);

	// Below-rated impulse does nothing and does not heal.
	TArray<CosmStructure::FCosmEdgeLoad> Below{ MakeEdgeLoad(0, 900.0) };
	Result = Tracker.Update(0.0, Below, Capacities, true);
	TestEqual(TEXT("Below-rated impulse adds no damage"), Tracker.GetDamage(0), 0.4 * Options.ImpulseDamageGain, 1.0e-12);
	TestTrue(TEXT("Below-rated impulse does not fail"), Result.NewlyFailedJoints.IsEmpty());

	// Five 1.4x impulses reach exactly 1.0 damage; the fifth fails.
	int32 FailedStep = INDEX_NONE;
	for (int32 StepIndex = 2; StepIndex <= 10 && FailedStep == INDEX_NONE; ++StepIndex)
	{
		Result = Tracker.Update(0.0, Impulse, Capacities, true);
		if (!Result.NewlyFailedJoints.IsEmpty())
		{
			FailedStep = StepIndex;
		}
	}
	AddInfo(FString::Printf(TEXT("Impulse accumulation: failed step=%d damage=%.4f"), FailedStep, Tracker.GetDamage(0)));
	TestEqual(TEXT("Repeated impulses accumulate to failure on the fifth hit"), FailedStep, 5);
	TestEqual(TEXT("Failed impulse state saturates damage at 1"), Tracker.GetDamage(0), 1.0, 1.0e-12);
	TestTrue(TEXT("Fifth impulse leaves the joint failed"), Tracker.IsFailed(0));

	// Extreme impulse breaks immediately.
	{
		CosmDamage::FCosmDamageTracker Extreme;
		Extreme.Configure(Options);
		Extreme.SetJointCount(1);
		TArray<CosmStructure::FCosmEdgeLoad> BigImpulse{ MakeEdgeLoad(0, 2500.0) };
		const CosmDamage::FCosmDamageStepResult ExtremeResult = Extreme.Update(0.0, BigImpulse, Capacities, true);
		TestEqual(TEXT("Extreme impulse fails immediately"), ExtremeResult.NewlyFailedJoints.Num(), 1);
		TestEqual(TEXT("Extreme impulse sets damage to 1"), Extreme.GetDamage(0), 1.0, 1.0e-12);
	}

	// Direct impulse helper applies the requested gain and rejects invalid input.
	{
		CosmDamage::FCosmDamageTracker Direct;
		Direct.Configure(Options);
		Direct.SetJointCount(2);
		TestTrue(TEXT("ApplyImpulseDamage accepts a valid joint"), Direct.ApplyImpulseDamage(1, 1.5, 0.4));
		TestEqual(TEXT("ApplyImpulseDamage adds excess*gain"), Direct.GetDamage(1), 0.5 * 0.4, 1.0e-12);
		TestFalse(TEXT("ApplyImpulseDamage rejects negative joint index"), Direct.ApplyImpulseDamage(-1, 1.5, 0.4));
		TestFalse(TEXT("ApplyImpulseDamage rejects non-finite input"), Direct.ApplyImpulseDamage(0, FMath::Sqrt(-1.0), 0.4));
		TestEqual(TEXT("Invalid impulse leaves the state untouched"), Direct.GetDamage(0), 0.0, 1.0e-15);
	}

	// Sustained unload after impulse damage does not heal the previous damage.
	{
		CosmDamage::FCosmDamageTracker Heal;
		Heal.Configure(Options);
		Heal.SetJointCount(1);
		Heal.Update(0.0, Impulse, Capacities, true);
		const double DamageBefore = Heal.GetDamage(0);
		TArray<CosmStructure::FCosmEdgeLoad> Low{ MakeEdgeLoad(0, 500.0) };
		for (int32 StepIndex = 0; StepIndex < 30; ++StepIndex)
		{
			Heal.Update(1.0 / 120.0, Low, Capacities, false);
		}
		const double DamageAfterDecay = Heal.GetDamage(0);
		TestTrue(TEXT("Damage never decreases while unloading"), DamageAfterDecay >= DamageBefore);
		TestTrue(TEXT("Unloading does not add major damage after the envelope drops"), DamageAfterDecay < DamageBefore + 0.05);
		TestTrue(TEXT("Unloading decays the envelope below 1"), Heal.GetEnvelope(0) < 0.6);
		for (int32 StepIndex = 0; StepIndex < 30; ++StepIndex)
		{
			Heal.Update(1.0 / 120.0, Low, Capacities, false);
		}
		TestEqual(TEXT("Impulse damage persists once unloaded"), Heal.GetDamage(0), DamageAfterDecay, 1.0e-15);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDamageSnapshotTest, "CosmFoundry.Damage.CapacityAndSnapshot", DamageTestFlags)
bool FCosmDamageSnapshotTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Per-mode capacity overrides.
	CosmStructure::FCosmJoint Joint;
	Joint.StrengthN = 1000.0;
	CosmStructure::FCosmJointCapacity Capacity = CosmStructure::JointCapacityForEdge(Joint);
	TestEqual(TEXT("Base axial capacity"), Capacity.AxialN, 1000.0, 1.0e-12);
	TestEqual(TEXT("Base shear capacity"), Capacity.ShearN, 1000.0, 1.0e-12);
	TestEqual(TEXT("Base bending capacity"), Capacity.BendingNm, 1000.0, 1.0e-12);
	TestEqual(TEXT("Base torsion capacity"), Capacity.TorsionNm, 1000.0, 1.0e-12);
	Joint.ShearStrengthN = 400.0;
	Joint.BendingStrengthNm = 250.0;
	Joint.TorsionStrengthNm = 600.0;
	Capacity = CosmStructure::JointCapacityForEdge(Joint);
	TestEqual(TEXT("Override axial stays StrengthN"), Capacity.AxialN, 1000.0, 1.0e-12);
	TestEqual(TEXT("Override shear capacity"), Capacity.ShearN, 400.0, 1.0e-12);
	TestEqual(TEXT("Override bending capacity"), Capacity.BendingNm, 250.0, 1.0e-12);
	TestEqual(TEXT("Override torsion capacity"), Capacity.TorsionNm, 600.0, 1.0e-12);
	CosmStructure::FCosmJoint Empty;
	Capacity = CosmStructure::JointCapacityForEdge(Empty, 2.0, 800.0);
	TestEqual(TEXT("Fallback strength feeds axial"), Capacity.AxialN, 800.0, 1.0e-12);
	TestEqual(TEXT("Fallback strength uses the moment arm"), Capacity.BendingNm, 1600.0, 1.0e-12);
	TestEqual(TEXT("Zero joint strength and fallback gives zero capacity"), CosmStructure::JointCapacityForEdge(Empty).AxialN, 0.0);

	// Restore validation.
	CosmDamage::FCosmDamageTracker Tracker;
	Tracker.Configure(MakeTestOptions());
	Tracker.SetJointCount(2);
	TestTrue(TEXT("Seed damage on joint 0"), Tracker.ApplyImpulseDamage(0, 1.5, 1.0));
	TestEqual(TEXT("Seed damage value"), Tracker.GetDamage(0), 0.5, 1.0e-12);
	const TArray<CosmDamage::FCosmJointDamageState> Saved = Tracker.CaptureStates();
	TestEqual(TEXT("Snapshot has one state per joint"), Saved.Num(), 2);

	TArray<CosmDamage::FCosmJointDamageState> Bad = Saved;
	Bad[0].Damage = FMath::Sqrt(-1.0);
	TestFalse(TEXT("Restore rejects NaN damage"), Tracker.RestoreStates(Bad));
	Bad = Saved;
	Bad[0].Damage = 1.5;
	Bad[0].bFailed = false;
	TestFalse(TEXT("Restore rejects damage above 1"), Tracker.RestoreStates(Bad));
	Bad = Saved;
	Bad[0].Envelope = -1.0;
	TestFalse(TEXT("Restore rejects negative envelope"), Tracker.RestoreStates(Bad));
	Bad = Saved;
	Bad[0].bFailed = true; // damage 0.5 cannot be failed
	TestFalse(TEXT("Restore rejects inconsistent failed flag"), Tracker.RestoreStates(Bad));
	TArray<CosmDamage::FCosmJointDamageState> Short = Saved;
	Short.Pop();
	TestFalse(TEXT("Restore rejects mismatched joint count"), Tracker.RestoreStates(Short));
	TestEqual(TEXT("Failed restores leave existing damage untouched"), Tracker.GetDamage(0), 0.5, 1.0e-12);

	// Valid restore into a fresh tracker.
	CosmDamage::FCosmDamageTracker Other;
	Other.Configure(MakeTestOptions());
	Other.SetJointCount(2);
	TestTrue(TEXT("Valid snapshot restores"), Other.RestoreStates(Saved));
	TestEqual(TEXT("Restored damage matches"), Other.GetDamage(0), 0.5, 1.0e-12);
	TestEqual(TEXT("Restored envelope matches"), Other.GetEnvelope(0), Saved[0].Envelope, 1.0e-12);

	// Resizing resets when the joint count changes; same count keeps states.
	Other.SetJointCount(2);
	TestEqual(TEXT("Same joint count keeps damage"), Other.GetDamage(0), 0.5, 1.0e-12);
	Other.SetJointCount(3);
	TestEqual(TEXT("Changed joint count resets damage"), Other.GetDamage(0), 0.0, 1.0e-15);
	TestEqual(TEXT("Resized tracker has the requested count"), Other.Num(), 3);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
