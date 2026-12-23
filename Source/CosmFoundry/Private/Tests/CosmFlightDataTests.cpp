#if WITH_DEV_AUTOMATION_TESTS

#include "CosmFlightCheckpoint.h"
#include "CosmFlightLog.h"
#include "CosmKepler.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRecorderBuffer, "CosmFoundry.FlightData.RecorderBuffer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmRecorderBuffer::RunTest(const FString& Parameters)
{
	FCosmFlightLog Log;
	TestEqual(TEXT("No history to browse before first measurement"), Log.FindSample(10), INDEX_NONE);
	FCosmFlightSample Value;
	for (int32 I = 0; I < FCosmFlightLog::Capacity + 17; ++I)
	{
		Value.EpochSec = 2.0 * I;
		Log.Append(Value);
	}
	const double Last = Value.EpochSec;
	Log.Append(Value);
	Value.EpochSec -= 1.0;
	Log.Append(Value);
	TestEqual(TEXT("Fixed retention after wrap"), Log.Samples.Num(), FCosmFlightLog::Capacity);
	TestEqual(TEXT("Oldest retained epoch"), Log.Sample(0).EpochSec, 34.0);
	TestEqual(TEXT("Duplicate and past epochs leave last sample intact"), Log.Sample(Log.Samples.Num() - 1).EpochSec, Last);
	TestEqual(TEXT("Expired history clamps to the oldest sample"), Log.FindSample(0.0), 0);
	TestEqual(TEXT("Fractional history near the middle"), Log.Sample(Log.FindSample(4111.5)).EpochSec, 4110.0);
	TestEqual(TEXT("Future history clamps to last recorded entry"), Log.Sample(Log.FindSample(Last + 1.0)).EpochSec, Last);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmProgramReferences, "CosmFoundry.FlightData.ProgramReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmProgramReferences::RunTest(const FString& Parameters)
{
	FCosmFlightCheckpoint Save;
	Save.VesselId = FGuid::NewGuid();
	Save.BodyNames = {TEXT("Moon"), TEXT("Home")};
	auto& Program = Save.Program;
	Program.bAutoTransferActive = true;
	Program.AutoTransferTarget.Handle = 1;
	FCosmTransferRouteStep& Leg = Program.ActiveRoute.AddDefaulted_GetRef();
	Leg.CenterBody.Handle = Leg.OriginBody.Handle = 2;
	Leg.TargetBody.Handle = 1;
	TMap<FName, FCosmBodyHandle> Bodies;
	Bodies.FindOrAdd(TEXT("Moon")).Handle = 42;
	Bodies.FindOrAdd(TEXT("Home")).Handle = 19;
	FString Error;
	FCosmVesselFlightState Resolved;
	if (TestTrue(TEXT("Resolve after a different body registration order"), Save.Resolve(Bodies, Resolved, Error)))
	{
		TestEqual(TEXT("Destination follows its name"), Resolved.AutoTransferTarget.Handle, 42);
		TestEqual(TEXT("Route center follows its name"), Resolved.ActiveRoute[0].CenterBody.Handle, 19);
		TestEqual(TEXT("Shared stable reference is resolved in every field"), Resolved.ActiveRoute[0].TargetBody.Handle, 42);
	}
	Leg.Kind = static_cast<ECosmTransferLegKind>(200);
	TestFalse(TEXT("Unknown route action is rejected before execution"), Save.Resolve(Bodies, Resolved, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCheckpointJointDamageTest, "CosmFoundry.FlightData.CheckpointJointDamage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmCheckpointJointDamageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCosmFlightCheckpoint Save;
	Save.VesselId = FGuid::NewGuid();
	Save.Steering.Throttle = 0.5;
	Save.JointDamage = { 0.0, 0.25, 1.0 };
	Save.JointDamageEnvelope = { 0.8, 1.2, 2.0 };
	TestTrue(TEXT("Valid joint damage arrays pass validation"),
		FCosmFlightCheckpoint::ValidJointDamage(Save.JointDamage, Save.JointDamageEnvelope));
	TestTrue(TEXT("Empty arrays are valid for old saves"),
		FCosmFlightCheckpoint::ValidJointDamage(TArray<double>(), TArray<double>()));

	TMap<FName, FCosmBodyHandle> Bodies;
	FString Error;
	FCosmVesselFlightState Resolved;
	TestTrue(TEXT("Checkpoint with joint damage resolves"), Save.Resolve(Bodies, Resolved, Error));
	TestEqual(TEXT("Resolved checkpoint keeps per-edge damage"), Save.JointDamage.Num(), 3);
	TestEqual(TEXT("Resolved checkpoint keeps damage value"), Save.JointDamage[1], 0.25, 1.0e-12);
	TestEqual(TEXT("Resolved checkpoint keeps envelope value"), Save.JointDamageEnvelope[1], 1.2, 1.0e-12);

	// Old checkpoint without the optional fields resolves and stays empty.
	FCosmFlightCheckpoint Legacy;
	Legacy.VesselId = FGuid::NewGuid();
	Legacy.Steering.Throttle = 0.5;
	TestTrue(TEXT("Legacy checkpoint without joint damage resolves"), Legacy.Resolve(Bodies, Resolved, Error));
	TestTrue(TEXT("Legacy checkpoint defaults to empty arrays"),
		Legacy.JointDamage.IsEmpty() && Legacy.JointDamageEnvelope.IsEmpty());

	// Invalid combinations are rejected.
	FCosmFlightCheckpoint Bad = Save;
	Bad.JointDamageEnvelope.Pop();
	TestFalse(TEXT("Mismatched damage/envelope lengths rejected"), Bad.Resolve(Bodies, Resolved, Error));
	Bad = Save;
	Bad.JointDamage[0] = FMath::Sqrt(-1.0);
	TestFalse(TEXT("NaN damage rejected"), Bad.Resolve(Bodies, Resolved, Error));
	Bad = Save;
	Bad.JointDamage[0] = 1.25;
	TestFalse(TEXT("Damage above one rejected"), Bad.Resolve(Bodies, Resolved, Error));
	Bad = Save;
	Bad.JointDamageEnvelope[0] = -0.5;
	TestFalse(TEXT("Negative envelope rejected"), Bad.Resolve(Bodies, Resolved, Error));
	Bad = Save;
	Bad.JointDamageEnvelope[0] = FMath::Sqrt(-1.0);
	TestFalse(TEXT("NaN envelope rejected"), Bad.Resolve(Bodies, Resolved, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLongCoast183DaysTest, "CosmFoundry.FlightData.LongCoast183Days",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmLongCoast183DaysTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Eccentric two-body coast: 183 days is over 90 orbits of this test orbit.
	constexpr double GM = 4.0e13;
	constexpr double SemiMajorM = 3.0e7;
	constexpr double Eccentricity = 0.25;
	constexpr double SecondsPerDay = 86400.0;
	const double Days = 183.0;
	const double SpanSec = Days * SecondsPerDay;
	FOrbitalElements Elements;
	Elements.SemiMajorAxisM = SemiMajorM;
	Elements.Eccentricity = Eccentricity;
	Elements.InclinationDeg = 28.5;
	Elements.AscendingNodeDeg = 40.0;
	Elements.ArgPeriapsisDeg = 15.0;
	Elements.MeanAnomalyAtEpoch = 0.3;
	Elements.EpochTimeSec = 1234.0;

	CosmKepler::FOrbitalState Initial;
	CosmKepler::FOrbitalState Final;
	CosmKepler::FOrbitalState OnePeriodLater;
	const double PeriodSec = 2.0 * UE_DOUBLE_PI * FMath::Sqrt(SemiMajorM * SemiMajorM * SemiMajorM / GM);
	if (!TestTrue(TEXT("Initial state solves"), CosmKepler::SolveState(Elements, GM, Elements.EpochTimeSec, Initial))
		|| !TestTrue(TEXT("183-day state solves"), CosmKepler::SolveState(Elements, GM, Elements.EpochTimeSec + SpanSec, Final)))
	{
		return true;
	}
	const double FinalPlusPeriod = Elements.EpochTimeSec + SpanSec + PeriodSec;
	TestTrue(TEXT("Period-wrapped state solves"), CosmKepler::SolveState(Elements, GM, FinalPlusPeriod, OnePeriodLater));

	const double SpecificEnergyInitial = 0.5 * Initial.VelMps.SizeSquared() - GM / Initial.PosM.Size();
	const double SpecificEnergyFinal = 0.5 * Final.VelMps.SizeSquared() - GM / Final.PosM.Size();
	const FVector AngularMomentumInitial = FVector::CrossProduct(Initial.PosM, Initial.VelMps);
	const FVector AngularMomentumFinal = FVector::CrossProduct(Final.PosM, Final.VelMps);
	const double ExpectedEnergy = -GM / (2.0 * SemiMajorM);
	const double ExpectedAngularMomentum = FMath::Sqrt(GM * SemiMajorM * (1.0 - Eccentricity * Eccentricity));
	AddInfo(FString::Printf(TEXT("183-day coast: period=%.1f s orbits=%.1f energyErr=%.3e hErr=%.3e perimeter=%.1f m"),
		PeriodSec, SpanSec / PeriodSec,
		FMath::Abs(SpecificEnergyFinal - ExpectedEnergy) / FMath::Abs(ExpectedEnergy),
		FMath::Abs(AngularMomentumFinal.Size() - ExpectedAngularMomentum) / ExpectedAngularMomentum,
		Final.PosM.Size()));
	TestTrue(TEXT("Initial state finite at epoch"), !Initial.PosM.ContainsNaN() && !Initial.VelMps.ContainsNaN());
	TestTrue(TEXT("183-day state finite"), !Final.PosM.ContainsNaN() && !Final.VelMps.ContainsNaN());
	TestTrue(TEXT("Specific energy matches the analytic two-body value"),
		FMath::Abs(SpecificEnergyFinal - ExpectedEnergy) / FMath::Abs(ExpectedEnergy) < 1.0e-8);
	TestTrue(TEXT("Specific angular momentum matches the analytic value"),
		FMath::Abs(AngularMomentumFinal.Size() - ExpectedAngularMomentum) / ExpectedAngularMomentum < 1.0e-8);
	TestTrue(TEXT("183 days is many complete revolutions"), SpanSec / PeriodSec > 90.0);
	TestTrue(TEXT("State repeats after exactly one orbital period"),
		(Final.PosM - OnePeriodLater.PosM).Size() < 1.0e-3 * SemiMajorM
		&& (Final.VelMps - OnePeriodLater.VelMps).Size() < 1.0e-2);
	TestTrue(TEXT("Apoapsis/periapsis remain bounded by the conic"),
		Final.PosM.Size() <= SemiMajorM * (1.0 + Eccentricity) + 1.0
		&& Final.PosM.Size() >= SemiMajorM * (1.0 - Eccentricity) - 1.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
