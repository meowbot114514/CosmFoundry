// Actuator authority regression (handoff 2026-12-13, S3).
//
// SAS torque must come from something the ship actually has: a gimballing
// engine while it burns, RCS jets, or a reaction wheel. Each source is bound by
// propellant, electrical power and its own torque/momentum limit.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmActuators.h"

namespace
{
	constexpr EAutomationTestFlags ActuatorTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	bool Near(double A, double B, double Tolerance = 1.0e-6)
	{
		return FMath::IsNearlyEqual(A, B, Tolerance);
	}

	FCosmActuatorInputs MakeInputs(TConstArrayView<double> Fuel)
	{
		FCosmActuatorInputs Inputs;
		Inputs.bPowered = true;
		Inputs.StageFuelKg = Fuel;
		Inputs.CurrentStage = 0;
		return Inputs;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmActuatorAuthorityTest,
	"CosmFoundry.Vessel.ActuatorAuthority",
	ActuatorTestFlags)

bool FCosmActuatorAuthorityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// --- Gimbal: F * sin(range) at the thrust arm ---
	TArray<double> FuelFull{1000.0};
	TArray<double> FuelEmpty{0.0};
	FCosmActuatorInputs Gimbal = MakeInputs(FuelFull);
	Gimbal.ThrustN = 100000.0;
	Gimbal.ThrustArmM = FVector(0.0, 0.0, 2.0);
	Gimbal.GimbalRangeRad = FMath::DegreesToRadians(5.0);
	FCosmActuatorAuthority Authority = CosmActuators::ComputeAuthority(Gimbal);
	const double SideN = 100000.0 * FMath::Sin(FMath::DegreesToRadians(5.0));
	AddInfo(FString::Printf(TEXT("Gimbal authority: %.1f / %.1f / %.1f Nm"),
		Authority.GimbalTorqueNm.X, Authority.GimbalTorqueNm.Y, Authority.GimbalTorqueNm.Z));
	TestTrue(TEXT("Gimbal torque scales with thrust, range and arm"),
		Near(Authority.GimbalTorqueNm.X, SideN * 2.0)
		&& Near(Authority.GimbalTorqueNm.Y, SideN * 2.0));
	TestTrue(TEXT("A centred engine makes no torque about its own axis"),
		Near(Authority.GimbalTorqueNm.Z, 0.0));

	Gimbal.ThrustN = 0.0;
	TestTrue(TEXT("No thrust means no gimbal authority"),
		CosmActuators::ComputeAuthority(Gimbal).GimbalTorqueNm.IsNearlyZero());

	// --- Propellant gate ---
	FCosmActuatorInputs Dry = MakeInputs(FuelEmpty);
	Dry.ThrustN = 100000.0;
	Dry.ThrustArmM = FVector(0.0, 0.0, 2.0);
	Dry.GimbalRangeRad = FMath::DegreesToRadians(5.0);
	Authority = CosmActuators::ComputeAuthority(Dry);
	TestFalse(TEXT("Empty tanks report no propellant"), Authority.bHasFuel);
	TestTrue(TEXT("Empty tanks remove gimbal authority"), Authority.GimbalTorqueNm.IsNearlyZero());

	// --- RCS: perpendicular arms produce pure torque ---
	FCosmActuatorInputs Rcs = MakeInputs(FuelFull);
	const FCosmRcsJet Jets[] = {
		{ FVector(0.0, 1.0, 0.0), FVector(1000.0, 0.0, 0.0), 0, 0.0 },
		{ FVector(0.0, -1.0, 0.0), FVector(-1000.0, 0.0, 0.0), 0, 0.0 }
	};
	Rcs.Jets = MakeArrayView(Jets);
	Authority = CosmActuators::ComputeAuthority(Rcs);
	AddInfo(FString::Printf(TEXT("RCS authority: %.1f / %.1f / %.1f Nm"),
		Authority.RcsTorqueNm.X, Authority.RcsTorqueNm.Y, Authority.RcsTorqueNm.Z));
	TestTrue(TEXT("Paired jets add up about the torque axis"),
		Near(Authority.RcsTorqueNm.Z, 2000.0));
	TestTrue(TEXT("A symmetric pair produces no lateral torque"),
		Near(Authority.RcsTorqueNm.X, 0.0) && Near(Authority.RcsTorqueNm.Y, 0.0));

	Rcs.bPowered = false;
	TestTrue(TEXT("Unpowered RCS provides no torque"),
		CosmActuators::ComputeAuthority(Rcs).RcsTorqueNm.IsNearlyZero());

	// --- Reaction wheel: torque limited by stored momentum ---
	FCosmActuatorInputs Wheel = MakeInputs(FuelFull);
	Wheel.WheelTorqueNm = 5000.0;
	Wheel.WheelMomentumCapacityNms = 500.0;
	Authority = CosmActuators::ComputeAuthority(Wheel);
	TestTrue(TEXT("A fresh reaction wheel delivers its full torque"),
		Near(Authority.WheelTorqueNm.X, 5000.0));
	Wheel.WheelMomentumNms = FVector(250.0, 0.0, 0.0);
	Authority = CosmActuators::ComputeAuthority(Wheel);
	AddInfo(FString::Printf(TEXT("Half-saturated wheel: %.1f Nm, sat %.2f"),
		Authority.WheelTorqueNm.X, Authority.WheelSaturation01.X));
	TestTrue(TEXT("Half the momentum capacity halves the available torque"),
		Near(Authority.WheelTorqueNm.X, 2500.0) && Near(Authority.WheelSaturation01.X, 0.5));
	Wheel.WheelMomentumNms = FVector(500.0, 0.0, 0.0);
	const FCosmActuatorAuthority Saturated = CosmActuators::ComputeAuthority(Wheel);
	TestTrue(TEXT("A saturated axis provides no torque"), Near(Saturated.WheelTorqueNm.X, 0.0));
	TestTrue(TEXT("Unsaturated axes keep their authority"),
		Near(Saturated.WheelTorqueNm.Y, 5000.0) && Near(Saturated.WheelTorqueNm.Z, 5000.0));
	auto Braking = Saturated;
	CosmActuators::AllowWheelBraking(Braking, Wheel.WheelMomentumNms, FVector(1,0,0), Wheel.WheelTorqueNm);
	TestTrue(TEXT("Full wheel cannot add more momentum"), Near(Braking.WheelTorqueNm.X, 0.0));
	CosmActuators::AllowWheelBraking(Braking, Wheel.WheelMomentumNms, FVector(-1,0,0), Wheel.WheelTorqueNm);
	TestTrue(TEXT("Full wheel can brake"), Near(Braking.WheelTorqueNm.X, 5000.0));
	const FVector Mixed = CosmActuators::IntegrateWheelMomentum(FVector(100,0,0), FVector(0,10,0), 100, 0.1);
	TestTrue(TEXT("An active Y wheel cannot prevent idle X unloading"), Mixed.X < 100.0 && Near(Mixed.Y, 1.0));
	Wheel.WheelMomentumNms = FVector::ZeroVector;
	Wheel.bPowered = false;
	TestTrue(TEXT("An unpowered wheel provides no torque"),
		CosmActuators::ComputeAuthority(Wheel).WheelTorqueNm.IsNearlyZero());

	// --- Allocation clamps per axis and reports the wheel share ---
	FCosmActuatorAuthority Limits;
	Limits.MaxTorqueNm = FVector(100.0, 200.0, 300.0);
	Limits.WheelTorqueNm = FVector(50.0, 50.0, 50.0);
	FVector WheelShare;
	const FVector Applied = CosmActuators::ClampTorque(Limits, FVector(1000.0, -1000.0, 150.0), WheelShare);
	AddInfo(FString::Printf(TEXT("Clamped torque: %.0f / %.0f / %.0f, wheel %.0f / %.0f / %.0f"),
		Applied.X, Applied.Y, Applied.Z, WheelShare.X, WheelShare.Y, WheelShare.Z));
	TestTrue(TEXT("Requests above the axis limit are clamped"),
		Near(Applied.X, 100.0) && Near(Applied.Y, -200.0));
	TestTrue(TEXT("Requests inside the limit pass through"), Near(Applied.Z, 150.0));
	TestTrue(TEXT("The wheel share never exceeds its own torque"),
		Near(WheelShare.X, 50.0) && Near(WheelShare.Y, -50.0) && Near(WheelShare.Z, 50.0));

	// --- Momentum bookkeeping ---
	FVector Momentum = CosmActuators::IntegrateWheelMomentum(FVector::ZeroVector,
		FVector(1000.0, 0.0, 0.0), 100.0, 0.02);
	TestTrue(TEXT("Wheel momentum integrates torque over time"), Near(Momentum.X, 20.0));
	Momentum = CosmActuators::IntegrateWheelMomentum(Momentum,
		FVector(1000.0, 0.0, 0.0), 100.0, 1.0);
	TestTrue(TEXT("Wheel momentum saturates at its capacity"), Near(Momentum.X, 100.0));
	const FVector Bleed = CosmActuators::IntegrateWheelMomentum(Momentum,
		FVector::ZeroVector, 100.0, 1.0);
	AddInfo(FString::Printf(TEXT("Idle wheel momentum: %.2f Nms"), Bleed.X));
	TestTrue(TEXT("An idle wheel bleeds stored momentum"), Bleed.X < 100.0 && Bleed.X > 0.0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS