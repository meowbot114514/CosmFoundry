#include "CosmActuators.h"

namespace
{
	FVector ClampPerAxis(const FVector& Value, const FVector& Limit)
	{
		return FVector(
			FMath::Clamp(Value.X, -FMath::Abs(Limit.X), FMath::Abs(Limit.X)),
			FMath::Clamp(Value.Y, -FMath::Abs(Limit.Y), FMath::Abs(Limit.Y)),
			FMath::Clamp(Value.Z, -FMath::Abs(Limit.Z), FMath::Abs(Limit.Z)));
	}
}

FCosmActuatorAuthority CosmActuators::ComputeAuthority(const FCosmActuatorInputs& Inputs)
{
	FCosmActuatorAuthority Out;
	Out.bPowered = Inputs.bPowered;

	for (int32 Stage = Inputs.CurrentStage; Stage < Inputs.StageFuelKg.Num(); ++Stage)
	{
		if (Inputs.StageFuelKg[Stage] > 0.0)
		{
			Out.bHasFuel = true;
			break;
		}
	}

	// Gimbal: a thrust vector tilt of theta makes a side force F*sin(theta) at
	// the thrust arm. The per-axis bound uses the two arm components that can
	// produce a moment about that axis.
	if (Inputs.ThrustN > 0.0 && Inputs.GimbalRangeRad > 0.0 && Out.bHasFuel)
	{
		const FVector ArmM = Inputs.ThrustArmM.GetAbs();
		const double SideN = Inputs.ThrustN * FMath::Sin(Inputs.GimbalRangeRad);
		Out.GimbalTorqueNm = FVector(
			SideN * (ArmM.Y + ArmM.Z),
			SideN * (ArmM.X + ArmM.Z),
			SideN * (ArmM.X + ArmM.Y));
	}

	// RCS: absolute per-axis moment of every powered jet that still has fuel.
	if (Out.bPowered && Out.bHasFuel)
	{
		for (const FCosmRcsJet& Jet : Inputs.Jets)
		{
			if (!Inputs.StageFuelKg.IsValidIndex(Jet.Stage) || Inputs.StageFuelKg[Jet.Stage] <= 0.0)
			{
				continue;
			}
			const FVector Torque = FVector::CrossProduct(Jet.PositionM - Inputs.CenterOfMassM, Jet.ForceN);
			Out.RcsTorqueNm += Torque.GetAbs();
		}
	}

	// Reaction wheel: power-bound, and loses authority as its stored momentum
	// approaches the capacity (no free torque after saturation).
	if (Out.bPowered && Inputs.WheelTorqueNm > 0.0 && Inputs.WheelMomentumCapacityNms > 0.0)
	{
		const FVector Momentum = Inputs.WheelMomentumNms;
		Out.WheelSaturation01 = FVector(
			FMath::Clamp(FMath::Abs(Momentum.X) / Inputs.WheelMomentumCapacityNms, 0.0, 1.0),
			FMath::Clamp(FMath::Abs(Momentum.Y) / Inputs.WheelMomentumCapacityNms, 0.0, 1.0),
			FMath::Clamp(FMath::Abs(Momentum.Z) / Inputs.WheelMomentumCapacityNms, 0.0, 1.0));
		const FVector Free = FVector(1.0, 1.0, 1.0) - Out.WheelSaturation01;
		Out.WheelTorqueNm = FVector(
			Inputs.WheelTorqueNm * Free.X,
			Inputs.WheelTorqueNm * Free.Y,
			Inputs.WheelTorqueNm * Free.Z);
	}

	Out.MaxTorqueNm = Out.GimbalTorqueNm + Out.RcsTorqueNm + Out.WheelTorqueNm;
	return Out;
}

void CosmActuators::AllowWheelBraking(FCosmActuatorAuthority& Authority, const FVector& Momentum,
	const FVector& RequestedDirection, double RatedTorqueNm)
{
	if (!Authority.bPowered || RatedTorqueNm <= 0.0) { return; }
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (Momentum[Axis] * RequestedDirection[Axis] < 0.0)
		{
			Authority.MaxTorqueNm[Axis] += RatedTorqueNm - Authority.WheelTorqueNm[Axis];
			Authority.WheelTorqueNm[Axis] = RatedTorqueNm;
		}
	}
}

FVector CosmActuators::ClampTorque(
	const FCosmActuatorAuthority& Authority, const FVector& RequestedNm,
	FVector& OutWheelTorqueNm)
{
	OutWheelTorqueNm = ClampPerAxis(RequestedNm, Authority.WheelTorqueNm);
	return ClampPerAxis(RequestedNm, Authority.MaxTorqueNm);
}

FVector CosmActuators::IntegrateWheelMomentum(
	const FVector& MomentumNms, const FVector& WheelTorqueNm,
	double CapacityNms, double DtSec)
{
	if (CapacityNms <= 0.0 || DtSec <= 0.0)
	{
		return FVector::ZeroVector;
	}
	FVector Momentum = MomentumNms + WheelTorqueNm * DtSec;
	// Idle wheels bleed momentum slowly (magnetic desaturation / drag); the
	// exact desaturation mechanism is a content decision for later.
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (FMath::Abs(WheelTorqueNm[Axis]) <= 1.0e-6)
		{
			Momentum[Axis] *= FMath::Exp(-0.1 * DtSec);
		}
	}
	return FVector(
		FMath::Clamp(Momentum.X, -CapacityNms, CapacityNms),
		FMath::Clamp(Momentum.Y, -CapacityNms, CapacityNms),
		FMath::Clamp(Momentum.Z, -CapacityNms, CapacityNms));
}