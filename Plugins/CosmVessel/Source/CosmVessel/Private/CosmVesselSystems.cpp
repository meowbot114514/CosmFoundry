#include "CosmVesselSystems.h"

#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"

bool FCosmVesselSystemsState::IsValid() const
{
	return FMath::IsFinite(ChargeEC) && (ChargeEC == -1.0 || ChargeEC >= 0.0)
		&& FMath::IsFinite(HullTemperatureK) && HullTemperatureK >= 0.0 && HullTemperatureK <= 3000.0
		&& FMath::IsFinite(ImpactSpeedMps) && ImpactSpeedMps >= 0.0
		&& (!GroundContactRadiusM || (FMath::IsFinite(*GroundContactRadiusM) && *GroundContactRadiusM > 0.0))
		&& FMath::IsFinite(GroundContactOffsetM)
		&& (!TerrainContactMps || !TerrainContactMps->ContainsNaN());
}

void FCosmElectricalBus::Configure(const UVesselDefinition& Definition, int32 FirstStage, double Fill)
{
	const bool bPreviouslyRequiredPower = bRequiresPower;
	*this = {};
	bRequiresPower = bPreviouslyRequiredPower;
	for (const auto& Mount : Definition.Parts)
	{
		const UPartDefinition* Part = Mount.Part;
		if (!Part) { continue; }
		bRequiresPower |= Part->BatteryEC > 0.0 || Part->SolarECPerSec > 0.0;
		if (Mount.Stage < FirstStage) { continue; }
		CapacityEC += FMath::Max(0.0, Part->BatteryEC);
		SolarECPerSec += FMath::Max(0.0, Part->SolarECPerSec);
		if (Part->bIsCommand) { StandbyECPerSec += 0.004; }
		// Standby electronics scale with transmitter rating. The signal module owns link state.
		if (Part->HasAntenna()) { StandbyECPerSec += 0.00005 * Part->Antenna.TxPowerW; }
	}
	ChargeEC = CapacityEC * FMath::Clamp(Fill, 0.0, 1.0);
}

void FCosmElectricalBus::Advance(double ElapsedSec, bool bSunlit, bool bSas, double RcsPulseSec)
{
	if (!FMath::IsFinite(ElapsedSec) || ElapsedSec < 0.0 || !IsInstalled()) { return; }
	GenerationECPerSec = bSunlit ? SolarECPerSec : 0.0;
	DrawECPerSec = StandbyECPerSec + (bSas ? 0.002 : 0.0);
	if (ElapsedSec > 0.0 && RcsPulseSec > 0.0)
	{
		DrawECPerSec += 0.2 * FMath::Min(RcsPulseSec, ElapsedSec) / ElapsedSec;
	}
	ChargeEC = FMath::Clamp(ChargeEC + (GenerationECPerSec - DrawECPerSec) * ElapsedSec, 0.0, CapacityEC);
}

bool CosmVesselSystems::OccludesStar(const FVector& ShipM, const FVector& StarM, const FVector& CentreM, double RadiusM)
{
	const FVector Beam = StarM - ShipM;
	const double LengthSquared = Beam.SizeSquared();
	if (RadiusM <= 0.0 || LengthSquared <= UE_DOUBLE_SMALL_NUMBER) { return false; }
	const FVector ToCentre = CentreM - ShipM;
	const double Along = (ToCentre | Beam) / LengthSquared;
	return Along > 0.0 && Along < 1.0 && (ToCentre - Along * Beam).SizeSquared() < RadiusM * RadiusM;
}

double CosmVesselSystems::Transfer(double& From, double& To, double Capacity, double Requested)
{
	if (&From == &To || !FMath::IsFinite(From) || !FMath::IsFinite(To) || !FMath::IsFinite(Capacity)
		|| !FMath::IsFinite(Requested) || Requested <= 0.0 || From <= 0.0 || To < 0.0 || To >= Capacity)
	{
		return 0.0;
	}
	const double Moved = FMath::Min3(From, Capacity - To, Requested);
	From -= Moved;
	To += Moved;
	return Moved;
}

FCosmVesselSystemsState AVessel::CaptureSystemsState() const
{
	FCosmVesselSystemsState State;
	State.ChargeEC = ElectricalBus.ChargeEC;
	State.bRequiresElectricalPower = ElectricalBus.bRequiresPower;
	State.bPowerUnavailable = !HasElectricalPower();
	State.bImpactDamage = bImpactDamage;
	State.bStructureLost = bStructuralFailure;
	State.HullTemperatureK = HeatTempK;
	State.ImpactSpeedMps = ImpactSpeedMps;
	State.TerrainContactMps = LastTerrainContactMps;
	if (bGroundContactValid && GroundContactBody == ManualBody)
	{
		State.GroundContactRadiusM = GroundContactRadiusM;
		State.GroundContactOffsetM = GroundContactOffsetM;
		State.bHasLaunchPadSupport = bHasLaunchPadSupport;
	}
	return State;
}

void AVessel::RestoreSystemsState(const FCosmVesselSystemsState& State)
{
	if (!State.IsValid()) { return; }
	ElectricalBus.ChargeEC = State.ChargeEC < 0.0 ? ElectricalBus.CapacityEC : FMath::Min(State.ChargeEC, ElectricalBus.CapacityEC);
	ElectricalBus.bRequiresPower |= State.bRequiresElectricalPower;
	const auto* Time = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	LastElectricalEpochSec = Time ? Time->GetUniverseTime() : -1.0;
	PoweredRcsSec = 0.0;
	bImpactDamage = State.bImpactDamage;
	bStructuralFailure = State.bStructureLost || bImpactDamage;
	HeatTempK = State.HullTemperatureK;
	ImpactSpeedMps = State.ImpactSpeedMps;
	if (!bOnRails && ManualBody.IsValid() && State.GroundContactRadiusM)
	{
		if (State.bHasLaunchPadSupport) { SetLaunchPadContact(ManualBody, *State.GroundContactRadiusM); }
		else { SetGroundContact(ManualBody, *State.GroundContactRadiusM, State.GroundContactOffsetM); }
	}
	LastTerrainContactMps = State.TerrainContactMps;
	bTouchingTerrain = LastTerrainContactMps.IsSet();
	if (bImpactDamage) { CutThrottle(); StopRcs(); }
}

void AVessel::ResetHullSystems()
{
	UndockAll();
	ElectricalBus = {};
	ClearGroundContact();
	RestoreSystemsState({});
}

void AVessel::AdvanceElectricalBus(double UniverseTimeSec)
{
	const double PulseSec = PoweredRcsSec;
	PoweredRcsSec = 0.0;
	if (!ElectricalBus.IsInstalled() || HasImpactDamage()) { return; }
	const double ElapsedSec = LastElectricalEpochSec < 0.0 ? 0.0 : FMath::Max(0.0, UniverseTimeSec - LastElectricalEpochSec);
	LastElectricalEpochSec = UniverseTimeSec;
	bool bSunlit = false;
	if (ElectricalBus.SolarECPerSec > 0.0)
	{
		const auto& Orbit = *GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
		const auto Star = Orbit.GetRootBodyHandle();
		FVector StarM;
		if (Orbit.GetBodyPosition(Star, StarM))
		{
			TArray<FCosmBodyInfo> Bodies;
			Orbit.GetAllBodies(Bodies);
			bSunlit = !Bodies.ContainsByPredicate([&](const FCosmBodyInfo& Body)
			{
				return Body.Handle != Star && CosmVesselSystems::OccludesStar(UniPosM, StarM, Body.UniPosM, Body.SurfaceRadiusM);
			});
		}
	}
	ElectricalBus.Advance(ElapsedSec, bSunlit, IsSasEnabled(), PulseSec);
	if (!HasElectricalPower()) { StopRcs(); }
}

double AVessel::TransferFuelTo(AVessel& Destination, int32 SourceStage, int32 DestinationStage, double RequestedKg)
{
	if (GetDockControlVessel() != Destination.GetDockControlVessel() || HasImpactDamage() || Destination.HasImpactDamage()
		|| SourceStage < CurrentStage || DestinationStage < Destination.CurrentStage
		|| !StageFuelKg.IsValidIndex(SourceStage) || !Destination.StageFuelKg.IsValidIndex(DestinationStage)
		|| !Destination.Stats.StageFuelCapacityKg.IsValidIndex(DestinationStage))
	{
		return 0.0;
	}
	const double Moved = CosmVesselSystems::Transfer(StageFuelKg[SourceStage], Destination.StageFuelKg[DestinationStage],
		Destination.Stats.StageFuelCapacityKg[DestinationStage], RequestedKg);
	if (Moved > 0.0)
	{
		FuelKg = GetTotalActiveFuelKg();
		Destination.FuelKg = Destination.GetTotalActiveFuelKg();
		// Rebuild passive inertia first, then fold every attached hull into the host.
		if (DockHost.IsValid()) { UpdatePhysicsMass(); }
		if (&Destination != this && Destination.DockHost.IsValid()) { Destination.UpdatePhysicsMass(); }
		GetDockControlVessel()->UpdatePhysicsMass();
	}
	return Moved;
}

double AVessel::TransferChargeTo(AVessel& Destination, double RequestedEC)
{
	if (GetDockControlVessel() != Destination.GetDockControlVessel() || HasImpactDamage() || Destination.HasImpactDamage()) { return 0.0; }
	return CosmVesselSystems::Transfer(ElectricalBus.ChargeEC, Destination.ElectricalBus.ChargeEC,
		Destination.ElectricalBus.CapacityEC, RequestedEC);
}
