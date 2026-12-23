#include "CosmRecovery.h"

namespace
{
	/** Canopy drag coefficient, folded into the rated area. */
	constexpr double ChuteCd = 1.2;
	/** Lowest descent rate that still counts as a deployment request. */
	constexpr double MinDescentMps = 5.0;
	/** Chutes open below this altitude above ground level. */
	constexpr double MaxDeployAltitudeM = 2500.0;
	/** Above this dynamic pressure the canopy would be torn away. */
	constexpr double MaxDeployDynamicPressurePa = CosmRecovery::MaxChuteDynamicPressurePa;
	/** A shield covering the whole cross-section removes part of the heat. */
	constexpr double MaxShieldHeatReduction = 0.65;
	/** Drogue still needs a real descent to be worth opening. */
	constexpr double MinDrogueDescentMps = 5.0;
	/** The main opens on a softer descent; the drogue already slowed the hull. */
	constexpr double MinMainDescentMps = 3.0;
}

bool CosmRecovery::ShouldDeployParachutes(
	double AltitudeAglM, double VerticalSpeedMps, double DynamicPressurePa)
{
	return VerticalSpeedMps < -MinDescentMps
		&& AltitudeAglM > 0.0
		&& AltitudeAglM < MaxDeployAltitudeM
		&& DynamicPressurePa < MaxDeployDynamicPressurePa;
}

CosmRecovery::ECosmChutePhase CosmRecovery::NextChutePhase(
	ECosmChutePhase Current, double AltitudeAglM, double VerticalSpeedMps,
	double DynamicPressurePa, double SecondsInPhase)
{
	if (AltitudeAglM <= 0.0 || DynamicPressurePa > MaxDeployDynamicPressurePa)
	{
		return Current;
	}
	if (Current == ECosmChutePhase::Stowed)
	{
		if (VerticalSpeedMps < -MinDrogueDescentMps && AltitudeAglM <= DrogueDeployAltitudeM)
		{
			return ECosmChutePhase::Drogue;
		}
		return Current;
	}
	if (Current == ECosmChutePhase::Drogue)
	{
		// The main may not chase the drogue: the hull has to settle first or the
		// two openings stack into one shock.
		if (SecondsInPhase >= DrogueSettleSec
			&& VerticalSpeedMps < -MinMainDescentMps
			&& AltitudeAglM <= MainDeployAltitudeM)
		{
			return ECosmChutePhase::Main;
		}
		return Current;
	}
	return Current;
}

double CosmRecovery::ChuteAreaM2(
	ECosmChutePhase Phase, double RatedAreaM2, double SecondsInPhase)
{
	if (Phase == ECosmChutePhase::Stowed || RatedAreaM2 <= 0.0)
	{
		return 0.0;
	}
	const double Ramp = FMath::Clamp(
		FMath::Max(SecondsInPhase, 0.0) / ChuteInflationSec, 0.0, 1.0);
	const double DrogueM2 = RatedAreaM2 * DrogueAreaFraction;
	if (Phase == ECosmChutePhase::Drogue)
	{
		return DrogueM2 * Ramp;
	}
	// The drogue stays out under the main, so the area grows instead of jumping.
	return DrogueM2 + (RatedAreaM2 - DrogueM2) * Ramp;
}

double CosmRecovery::ChuteOpeningFactor(double SecondsInPhase)
{
	if (SecondsInPhase <= 0.0 || SecondsInPhase >= ChuteInflationSec)
	{
		// Nothing extra before the canopy starts filling or after it is full.
		return 1.0;
	}
	// A hump that peaks halfway through inflation and returns to the steady
	// force once the canopy is open: 4u(1-u) is 0 at both ends and 1 at u=0.5.
	const double U = FMath::Clamp(SecondsInPhase / ChuteInflationSec, 0.0, 1.0);
	return 1.0 + ChuteOpeningPeakFraction * (4.0 * U * (1.0 - U));
}

double CosmRecovery::ChuteDragN(double DensityKgM3, double SpeedMps, double AreaM2){
	if (!FMath::IsFinite(DensityKgM3) || !FMath::IsFinite(SpeedMps) || !FMath::IsFinite(AreaM2)
		|| DensityKgM3 <= 0.0 || SpeedMps <= 0.0 || AreaM2 <= 0.0)
	{
		return 0.0;
	}
	return 0.5 * DensityKgM3 * SpeedMps * SpeedMps * AreaM2 * ChuteCd;
}

double CosmRecovery::HeatFluxScale(double ShieldCoverage01)
{
	const double Coverage = FMath::Clamp(ShieldCoverage01, 0.0, 1.0);
	return 1.0 - MaxShieldHeatReduction * Coverage;
}

double CosmRecovery::LegContactAccelMps2(
	double PenetrationM, double ClosingSpeedMps, double StrokeM,
	double StiffnessPerLeg, double DampingPerLeg)
{
	if (PenetrationM <= 0.0 || StrokeM <= 0.0)
	{
		return 0.0;
	}
	// A positive closing speed increases the reaction. During rebound the
	// damper unloads the foot, but the ground cannot pull the leg down.
	const double Compression = FMath::Min(PenetrationM, StrokeM);
	const double Overtravel = PenetrationM - Compression;
	const double Accel = StiffnessPerLeg * (Compression + 10.0 * Overtravel)
		+ DampingPerLeg * ClosingSpeedMps;
	return FMath::Max(Accel, 0.0);
}

CosmRecovery::FGearReaction CosmRecovery::SolveGear(TConstArrayView<FVector> TipsM,
	const FVector& CenterM, const FVector& PlaneUp, double RootHeightM, const FVector& VelocityOverGroundMps,
	const FVector& RelativeSpinRad, double MassKg, double Dt, TConstArrayView<FGearSupport> Supports)
{
	check(Supports.IsEmpty() || Supports.Num() == TipsM.Num());
	FGearReaction Result;
	if (TipsM.IsEmpty() || Dt <= 0.0 || MassKg <= 0.0) { return Result; }
	const double Share = 1.0 / TipsM.Num();
	Result.Feet.Reserve(TipsM.Num());
	for (int32 FootIndex = 0; FootIndex < TipsM.Num(); ++FootIndex)
	{
		const FVector& Tip = TipsM[FootIndex];
		FGearFootContact Foot;
		Foot.FootIndex = FootIndex;
		Foot.PointM = Tip;
		const FGearSupport* Support = Supports.IsEmpty() ? nullptr : &Supports[FootIndex];
		const FVector& Up = Support ? Support->Normal : PlaneUp;
		const double Depth = Support ? Support->DepthM : -RootHeightM - (Tip | Up);
		Foot.CompressionM = Depth;
		Result.DeepestM = FMath::Max(Result.DeepestM, Depth);
		if (Depth <= 0.0) { Result.Feet.Add(Foot); continue; }
		const FVector Arm = Tip - CenterM;
		const FVector Velocity = (Support ? Support->RelativeVelocityMps : VelocityOverGroundMps)
			+ FVector::CrossProduct(RelativeSpinRad, Arm);
		const double Closing = -(Velocity | Up);
		Foot.bContact = true;
		Foot.ClosingMps = Closing;
		++Result.Contacts;
		if (Result.ImpactFoot == INDEX_NONE || Closing > Result.Feet[Result.ImpactFoot].ClosingMps)
		{
			Result.ImpactFoot = FootIndex;
			Result.IncomingMps = Velocity;
		}
		const double NormalN = MassKg * LegContactAccelMps2(Depth, Closing, LegStrokeM,
			60.0 * LegSpringScale(true) * Share, 15.5 * LegDampingScale(true) * Share);
		// Dissipative tangential reaction, capped by both Coulomb friction and
		// this leg's share of the impulse needed to stop sliding in one step.
		const FVector Slip = Velocity + Closing * Up;
		const FVector FrictionN = (-Slip * (MassKg * Share * FMath::Min(6.0, 1.0 / Dt))).GetClampedToMaxSize(0.8 * NormalN);
		const FVector Force = Up * NormalN + FrictionN;
		Result.NormalForceN += NormalN;
		Foot.ForceN = Force;
		Result.Feet.Add(Foot);
		Result.ForceN += Force;
		Result.TorqueNm += FVector::CrossProduct(Arm, Force);
	}
	return Result;
}

double CosmRecovery::AblationFractionPerSec(double HeatFluxWm2){
	if (!FMath::IsFinite(HeatFluxWm2) || HeatFluxWm2 <= AblationThresholdWm2)
	{
		return 0.0;
	}
	return (HeatFluxWm2 - AblationThresholdWm2) * AblationGainPerWm2;
}

double CosmRecovery::LegSpringScale(bool bHasLegs){
	// Gear spreads the impact over a longer stroke, so the spring is softer.
	return bHasLegs ? 0.45 : 1.0;
}

double CosmRecovery::LegDampingScale(bool bHasLegs)
{
	// ... and the damper has to remove more energy to avoid a bounce.
	return bHasLegs ? 1.35 : 1.0;
}