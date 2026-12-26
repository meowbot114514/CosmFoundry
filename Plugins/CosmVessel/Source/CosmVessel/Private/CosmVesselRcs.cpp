#include "CosmVesselActor.h"

#include "CosmCheats.h"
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

void AVessel::IntegrateRcs(double SimSec, const FVector& WetCenterM)
{
	LastRcsStepFraction = 0.0;
	if (SimSec <= 0.0) { return; }
	const bool bManual = !RcsTranslationInput.IsNearlyZero();
	const bool bPulse = RcsRemainingSec > 0.0;
	if (!bManual && !bPulse) { return; }
	if (!bRcsEnabled || !CanOperateAfterDamage() || !HasRcs() || !HasElectricalPower() || DockHost.IsValid())
	{
		// RCS master switch, power or dock gate. Held input is transient and simply
		// produces no output while gated; a timed pulse is cancelled.
		if (bPulse) { StopRcs(); }
		LastRcsOutput = {};
		return;
	}
	const FVector Command = bManual ? RcsTranslationInput : RcsTranslation;
	const bool bBalance = bManual ? bBalanceRcsInput : bBalanceRcs;
	// A held pilot command fires for the whole step; a timed pulse only for its
	// remaining duration. Forces are scaled by the powered share of the step.
	const double ActiveSec = bManual ? SimSec : FMath::Min(SimSec, RcsRemainingSec);
	LastRcsOutput = CosmRcs::Allocate(RcsJets, WetCenterM, Command, StageFuelKg, bBalance);
	if (!bManual) { RcsRemainingSec = FMath::Max(0.0, RcsRemainingSec - ActiveSec); }
	if (LastRcsOutput.ForceLocalN.IsNearlyZero())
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
	for (int32 I = 0; I < LastRcsOutput.JetFractions.Num(); ++I)
	{
		const auto& Jet = RcsJets[I];
		const double JetFraction = LastRcsOutput.JetFractions[I];
		const double JetFlowKgPerSec = CosmCheats::bInfiniteFuel ? 0.0 : Jet.FuelKgPerSec * Fraction * JetFraction;
		RecordStepForce(Jet.PartIndex, CosmStructure::ECosmLoadSource::Rcs, Jet.PositionM,
			Jet.ForceN * (Fraction * JetFraction), JetFlowKgPerSec);
	}
}
