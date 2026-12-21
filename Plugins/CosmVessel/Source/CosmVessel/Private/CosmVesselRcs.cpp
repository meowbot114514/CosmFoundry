#include "CosmVesselActor.h"

#include "CosmCheats.h"
#include "CosmTimeSubsystem.h"
#include "Engine/World.h"

bool AVessel::RequestRcsPulse(const FVector& LocalTranslation, double DurationSec, bool bBalance)
{
	if (LocalTranslation.ContainsNaN() || !FMath::IsFinite(DurationSec) || DurationSec <= 0.0
		|| !CanOperateAfterDamage() || !HasRcs() || !HasElectricalPower() || DockHost.IsValid()) { return false; }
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
	if (!HasElectricalPower() || DockHost.IsValid()) { return 0.0; }
	const FVector Local = GetActorQuat().UnrotateVector(Direction.GetSafeNormal());
	const FCosmRcsSolution Output = CosmRcs::Allocate(RcsJets, CenterOfMassLocalM, Local, StageFuelKg, true);
	return FMath::Max(0.0, Output.ForceLocalN | Local) / GetWetMassKg();
}

void AVessel::IntegrateRcs(double SimSec, const FVector& WetCenterM, double MassKg, FVector& AccelMps2, FVector& TorqueLocalNm)
{
	if (RcsRemainingSec <= 0.0 || SimSec <= 0.0) { return; }
	LastRcsOutput = CosmRcs::Allocate(RcsJets, WetCenterM, RcsTranslation, StageFuelKg, bBalanceRcs);
	const double PulseSec = FMath::Min(SimSec, RcsRemainingSec);
	RcsRemainingSec = FMath::Max(0.0, RcsRemainingSec - PulseSec);
	if (LastRcsOutput.ForceLocalN.IsNearlyZero()) { StopRcs(); return; }
	double PoweredSec = PulseSec;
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
	PoweredRcsSec += PoweredSec;
	const double Fraction = PoweredSec / SimSec;
	for (int32 I = 0; I < LastRcsOutput.JetFractions.Num(); ++I)
	{
		const auto& Jet = RcsJets[I];
		RecordStepForce(Jet.PartIndex, CosmStructure::ECosmLoadSource::Rcs, Jet.PositionM,
			Jet.ForceN * (Fraction * LastRcsOutput.JetFractions[I]));
	}
	AccelMps2 += GetActorQuat().RotateVector(LastRcsOutput.ForceLocalN) * (Fraction / MassKg);
	TorqueLocalNm += LastRcsOutput.TorqueLocalNm * Fraction;
}
