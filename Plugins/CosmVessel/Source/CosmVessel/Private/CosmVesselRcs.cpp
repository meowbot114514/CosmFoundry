#include "CosmVesselActor.h"

#include "CosmCheats.h"
#include "Components/StaticMeshComponent.h"
#include "CosmTimeSubsystem.h"
#include "Engine/World.h"

void AVessel::SetRcsEnabled(bool bEnabled)
{
	if (bRcsEnabled == bEnabled) { return; }
	bRcsEnabled = bEnabled;
	if (!bRcsEnabled)
	{
		// The master switch is a cutoff: release both timed pulses and held input.
		StopRcs();
		RcsPlumes.Reset();
		RcsGlow.Reset();
		LastRcsOutput = {};
	}
}

bool AVessel::SetRcsTranslationInput(const FVector& LocalTranslation, bool bBalance)
{
	if (!bRcsEnabled || !CanOperateAfterDamage() || !HasRcs() || !HasElectricalPower() || DockHost.IsValid()
		|| LocalTranslation.ContainsNaN())
	{
		RcsTranslationInput = FVector::ZeroVector;
		return false;
	}
	const bool bWasActive = !RcsTranslationInput.IsNearlyZero();
	RcsTranslationInput = LocalTranslation.GetClampedToMaxSize(1.0);
	if (RcsTranslationInput.SizeSquared() < 1.0e-12)
	{
		RcsTranslationInput = FVector::ZeroVector;
	}
	bBalanceRcsInput = bBalance;
	const bool bNowActive = !RcsTranslationInput.IsNearlyZero();
	if (bNowActive && !bWasActive)
	{
		if (IsPlayerControlled())
		{
			if (UCosmTimeSubsystem* Time = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr)
			{
				Time->SetWarpIndex(0);
			}
		}
		if (bOnRails) { LeaveRailsNow(); }
	}
	return bNowActive;
}

bool AVessel::RequestRcsPulse(const FVector& LocalTranslation, double DurationSec, bool bBalance)
{
	if (LocalTranslation.ContainsNaN() || !FMath::IsFinite(DurationSec) || DurationSec <= 0.0
		|| !bRcsEnabled || !CanOperateAfterDamage() || !HasRcs() || !HasElectricalPower() || DockHost.IsValid()) { return false; }
	const FVector Command = LocalTranslation.GetClampedToMaxSize(1.0);
	if (Command.IsNearlyZero()) { StopRcs(); return true; }
	const FCosmRcsSolution Available = CosmRcs::Allocate(RcsJets, CenterOfMassLocalM, Command, StageFuelKg, bBalance);
	if ((Available.ForceLocalN | Command) <= 1.e-6) { return false; }
	RcsTranslation = Command;
	RcsRemainingSec = DurationSec;
	bBalanceRcs = bBalance;
	if (IsPlayerControlled()) { GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(0); }
	if (bOnRails) { LeaveRailsNow(); }
	return true;
}

double AVessel::GetRcsAuthority(const FVector& Direction) const
{
	if (!bRcsEnabled || !CanOperateAfterDamage() || !HasElectricalPower() || DockHost.IsValid()) { return 0.0; }
	const FVector Local = GetPhysicsAttitude().UnrotateVector(Direction.GetSafeNormal());
	// Report the same raw authority the held translation keys command.
	const FCosmRcsSolution Output = CosmRcs::Allocate(RcsJets, CenterOfMassLocalM, Local, StageFuelKg, false);
	return FMath::Max(0.0, Output.ForceLocalN | Local) / GetWetMassKg();
}

void AVessel::IntegrateRcs(double SimSec, const FVector& WetCenterM, const FVector& TorqueNm)
{
	LastRcsStepFraction = 0.0;
	if (SimSec <= 0.0) { return; }
	// Preserve sub-frame firings through a render tick, without adding impulse.
	for (float& Glow : RcsGlow) { Glow = FMath::Max(0.f, Glow - float(SimSec / 0.095)); }
	const bool bManual = !RcsTranslationInput.IsNearlyZero();
	const bool bPulse = RcsRemainingSec > 0.0;
	const bool bTurn = !TorqueNm.IsNearlyZero();
	if (!bManual && !bPulse && !bTurn) { return; }
	if (!bRcsEnabled || !CanOperateAfterDamage() || !HasRcs() || !HasElectricalPower() || DockHost.IsValid())
	{
		// RCS master switch, power or dock gate. Held input is transient and simply
		// produces no output while gated; a timed pulse is cancelled.
		if (bPulse) { StopRcs(); }
		LastRcsOutput = {};
		return;
	}
	const double PulseSec = FMath::Min(SimSec, RcsRemainingSec);
	const FVector Command = bManual ? RcsTranslationInput : RcsTranslation * (bTurn ? PulseSec / SimSec : 1.0);
	const bool bBalance = bManual ? bBalanceRcsInput : bBalanceRcs;
	// A held pilot command fires for the whole step; a timed pulse only for its
	// remaining duration. Forces are scaled by the powered share of the step.
	const double ActiveSec = (bManual || bTurn) ? SimSec : PulseSec;
	LastRcsOutput = CosmRcs::Allocate(RcsJets, WetCenterM, Command, StageFuelKg, bBalance, TorqueNm);
	if (!bManual) { RcsRemainingSec = FMath::Max(0.0, RcsRemainingSec - ActiveSec); }
	if (LastRcsOutput.ForceLocalN.IsNearlyZero() && LastRcsOutput.TorqueLocalNm.IsNearlyZero())
	{
		if (!bManual) { StopRcs(); }
		return;
	}
	double PoweredSec = ActiveSec;
	if (!CosmCheats::bInfiniteFuel)
	{
		for (int32 Stage = CurrentStage; Stage < LastRcsOutput.FuelKgPerSec.Num(); ++Stage)
		{
			const double Rate = LastRcsOutput.FuelKgPerSec[Stage];
			if (Rate > 0.0) { PoweredSec = FMath::Min(PoweredSec, StageFuelKg[Stage] / Rate); }
		}
		for (int32 Stage = CurrentStage; Stage < LastRcsOutput.FuelKgPerSec.Num(); ++Stage)
		{
			StageFuelKg[Stage] = FMath::Max(0.0, StageFuelKg[Stage] - PoweredSec * LastRcsOutput.FuelKgPerSec[Stage]);
		}
		FuelKg = GetTotalActiveFuelKg();
		UpdatePhysicsMass();
	}
	if (PoweredSec <= 0.0) { return; }
	PoweredRcsSec += PoweredSec;
	const double Fraction = PoweredSec / SimSec;
	LastRcsStepFraction = Fraction;
	RcsGlow.SetNumZeroed(RcsJets.Num());
	for (int32 I = 0; I < LastRcsOutput.JetFractions.Num(); ++I)
	{
		const auto& Jet = RcsJets[I];
		const double JetFraction = LastRcsOutput.JetFractions[I];
		if (JetFraction * Fraction > 0.001)
		{
			RcsGlow[I] = FMath::Max(RcsGlow[I], float(FMath::Sqrt(JetFraction * Fraction)));
		}
		const double JetFlowKgPerSec = CosmCheats::bInfiniteFuel ? 0.0 : Jet.FuelKgPerSec * Fraction * JetFraction;
		RecordStepForce(Jet.PartIndex, CosmStructure::ECosmLoadSource::Rcs, Jet.PositionM,
			Jet.ForceN * (Fraction * JetFraction), JetFlowKgPerSec);
	}
}

void AVessel::UpdateRcsVisuals(double TimeSec)
{
	if (!bRcsEnabled || !BodyMesh || !VesselDefinition || bOnRails || bFirstPersonCamera
		|| bDeepSpacePointMass || RcsGlow.IsEmpty() || !HasElectricalPower() || !CanOperateAfterDamage())
	{
		RcsPlumes.Reset();
		return;
	}
	TArray<CosmRocketFx::FExhaust, TInlineAllocator<16>> Streams;
	for (int32 I = 0; I < RcsJets.Num() && I < RcsGlow.Num(); ++I)
	{
		const FCosmRcsJet& Jet = RcsJets[I];
		const double Duty = RcsGlow[I];
		if (Duty < 0.001 || !VesselDefinition->Parts.IsValidIndex(Jet.PartIndex)) { continue; }
		const auto& Mount = VesselDefinition->Parts[Jet.PartIndex];
		if (!Mount.Part || Mount.Stage < CurrentStage) { continue; }
		const FVector Out = -Jet.ForceN.GetSafeNormal();
		const FVector Axis = Mount.RelTransform.GetRotation().UnrotateVector(Out);
		const FVector Half = Mount.Part->Physics.SizeM * 0.5;
		double Reach = TNumericLimits<double>::Max();
		for (int32 K = 0; K < 3; ++K)
		{
			if (FMath::Abs(Axis[K]) > 1.e-6) { Reach = FMath::Min(Reach, Half[K] / FMath::Abs(Axis[K])); }
		}
		const double Width = FMath::Clamp(0.20 * FMath::Sqrt(Jet.ForceN.Size() / 1000.0), 0.14, 0.36);
		Streams.Add({(Jet.PositionM + Out * Reach) * 100.0, Jet.ForceN * Duty, Jet.ForceN.Size(), Width});
	}
	if (Streams.IsEmpty()) { RcsGlow.Reset(); }
	RcsPlumes.Update(*BodyMesh, Streams, TimeSec, true);
}
