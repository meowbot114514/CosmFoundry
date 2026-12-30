#include "CosmVesselSystems.h"
#include "Performance/CosmLive.h"
#include "CosmResources.h"
#include "CosmSolarBatch.h"
#include "CosmSun.h"

#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"

bool FCosmVesselSystemsState::IsValid() const
{
	if (!FMath::IsFinite(AblatedMassKg) || AblatedMassKg < 0.0
		|| !FMath::IsFinite(ThermalFailureDelaySec) || ThermalFailureDelaySec < 0.0 || ThermalFailureDelaySec > 1.0)
	{
		return false;
	}
	TSet<FGuid> Mounts;
	double LossKg = 0.0;
	for (const auto& S : ThermalParts)
	{
		if (!S.InstanceId.IsValid() || Mounts.Contains(S.InstanceId)
			|| !FMath::IsFinite(S.TemperatureK) || S.TemperatureK < 0.0 || S.TemperatureK > 3000.0
			|| !FMath::IsFinite(S.CoreTemperatureK) || S.CoreTemperatureK > 3000.0
			|| (S.CoreTemperatureK < 0.0 && S.CoreTemperatureK != -1.0)
			|| !FMath::IsFinite(S.AblatedKg) || S.AblatedKg < 0.0) { return false; }
		Mounts.Add(S.InstanceId);
		LossKg += S.AblatedKg;
	}
	if (!ThermalParts.IsEmpty() && !FMath::IsNearlyEqual(LossKg, AblatedMassKg, 1.e-5)) { return false; }
	return FMath::IsFinite(ChargeEC) && (ChargeEC == -1.0 || ChargeEC >= 0.0)
		&& FMath::IsFinite(HullTemperatureK) && HullTemperatureK >= 0.0 && HullTemperatureK <= 3000.0
		&& FMath::IsFinite(ImpactSpeedMps) && ImpactSpeedMps >= 0.0
		&& (!GroundContactRadiusM || (FMath::IsFinite(*GroundContactRadiusM) && *GroundContactRadiusM > 0.0))
		&& FMath::IsFinite(GroundContactOffsetM)
		&& (!TerrainContactMps || !TerrainContactMps->ContainsNaN())
		&& JointDamage.Num() == JointDamageEnvelope.Num()
		&& !JointDamage.ContainsByPredicate([](double Value) { return !FMath::IsFinite(Value) || Value < 0.0 || Value > 1.0; })
		&& !JointDamageEnvelope.ContainsByPredicate([](double Value) { return !FMath::IsFinite(Value) || Value < 0.0; });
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
		// An engine that is running drives its own alternator; the scale by throttle
		// happens in Advance, so a coasting stage still relies on its battery.
		GeneratorECPerSec += FMath::Max(0.0, Part->Engine.GeneratorECPerSec);
		if (Part->bIsCommand) { StandbyECPerSec += 0.004; }
		// Standby electronics scale with transmitter rating. The signal module owns link state.
		if (Part->HasAntenna()) { StandbyECPerSec += 0.00005 * Part->Antenna.TxPowerW; }
	}
	ChargeEC = CapacityEC * FMath::Clamp(Fill, 0.0, 1.0);
}

void FCosmElectricalBus::Advance(double ElapsedSec, double SunVisibility, bool bSas, double RcsPulseSec, double Throttle)
{
	if (!FMath::IsFinite(ElapsedSec) || ElapsedSec < 0.0 || !IsInstalled()) { return; }
	GenerationECPerSec = SolarECPerSec * FMath::Clamp(SunVisibility, 0.0, 1.0)
		+ GeneratorECPerSec * FMath::Clamp(Throttle, 0.0, 1.0);
	DrawECPerSec = StandbyECPerSec + (bSas ? 0.002 : 0.0);
	if (ElapsedSec > 0.0 && RcsPulseSec > 0.0)
	{
		DrawECPerSec += 0.2 * FMath::Min(RcsPulseSec, ElapsedSec) / ElapsedSec;
	}
	ChargeEC = FMath::Clamp(ChargeEC + (GenerationECPerSec - DrawECPerSec) * ElapsedSec, 0.0, CapacityEC);
}

bool CosmVesselSystems::OccludesStar(const FVector& ShipM, const FVector& StarM, const FVector& CentreM, double RadiusM)
{
	// One eclipse model for the electrical bus and the render lighting:
	// CosmSun::EclipseFraction is the shared implementation (CosmCore).
	return CosmSun::EclipseFraction(ShipM, StarM, CentreM, RadiusM) > 0.5;
}

double CosmVesselSystems::Transfer(double& From, double& To, double Capacity, double Requested)
{
	if (&From == &To || !FMath::IsFinite(From) || !FMath::IsFinite(To) || !FMath::IsFinite(Capacity)
		|| !FMath::IsFinite(Requested) || Requested <= 0.0 || From <= 0.0 || To < 0.0 || To >= Capacity)
	{
		return 0.0;
	}
	// The clamp-and-move math lives in the shared resource container so fuel and
	// charge transfers cannot drift from the container implementation.
	double NewFrom = From;
	double NewTo = To;
	const double Moved = CosmResources::TransferAmount(From, To, Capacity, Requested, NewFrom, NewTo);
	From = NewFrom;
	To = NewTo;
	return Moved;
}

void AVessel::GetResourceContainers(TArray<FCosmResourceContainer>& Out) const
{
	Out.Reset();
	for (int32 Stage = CurrentStage; Stage < StageFuelKg.Num(); ++Stage)
	{
		const double Capacity = Stats.StageFuelCapacityKg.IsValidIndex(Stage)
			? Stats.StageFuelCapacityKg[Stage] : 0.0;
		Out.Add(CosmResources::MakeContainer(CosmResources::LFO(), Capacity,
			StageFuelKg.IsValidIndex(Stage) ? StageFuelKg[Stage] : 0.0));
	}
	if (ElectricalBus.IsInstalled())
	{
		Out.Add(CosmResources::MakeContainer(CosmResources::EC(),
			ElectricalBus.CapacityEC, ElectricalBus.ChargeEC));
	}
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
	State.bParachutesDeployed = AreParachutesDeployed();
	State.ChutePhase = static_cast<int32>(ChutePhase);
	State.AblatedMassKg = AblatedMassKg;
	State.ThermalParts = Thermal.Parts();
	State.ThermalFailureDelaySec = ThermalFailureDelaySec;
	State.bBurnedOut = bBurnedOut;
	State.JointDamage = CaptureJointDamageArray();
	State.JointDamageEnvelope = CaptureJointDamageEnvelopeArray();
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
	PendingImpactFeedback.Reset();
	LastSplitError.Reset();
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
	// Old saves only recorded "a canopy is out"; treat that as a fully open main
	// so a restored hull keeps the drag it had.
	if (State.ChutePhase > 0)
	{
		ChutePhase = static_cast<CosmRecovery::ECosmChutePhase>(FMath::Clamp(State.ChutePhase, 0, 2));
	}
	else
	{
		ChutePhase = State.bParachutesDeployed && ParachuteAreaM2 > 0.0
			? CosmRecovery::ECosmChutePhase::Main : CosmRecovery::ECosmChutePhase::Stowed;
	}
	ChutePhaseSec = AreParachutesDeployed() ? CosmRecovery::ChuteInflationSec : 0.0;
	ThermalFailureDelaySec = State.ThermalFailureDelaySec;
	bBurnedOut = State.bBurnedOut;
	if (bBurnedOut) { ChutePhase = CosmRecovery::ECosmChutePhase::Stowed; }
	RestoreThermal(State.ThermalParts, State.HullTemperatureK, State.AblatedMassKg);
	// S27 optional joint damage: restore only when the saved arrays match the
	// current joint topology and pass finiteness/range checks; old saves and
	// mismatched/corrupt arrays fall back to an undamaged tracker.
	EnsureJointDamageTopology();
	if (State.JointDamage.IsEmpty() && State.JointDamageEnvelope.IsEmpty())
	{
		const int32 JointCount = JointDamageTracker.Num();
		JointDamageTracker.Reset();
		JointDamageTracker.SetJointCount(JointCount);
		LastJointDamageStep = {};
	}
	else if (!RestoreJointDamageArrays(State.JointDamage, State.JointDamageEnvelope))
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmDamage: %s ignored saved joint damage (arrays %d/%d, joints %d)"),
			*GetName(), State.JointDamage.Num(), State.JointDamageEnvelope.Num(), JointDamageTracker.Num());
	}
	if (!CanOperateAfterDamage()) { CutThrottle(); StopRcs(); SetAutomationCommand({}); }
}

void AVessel::ResetHullSystems()
{
	UndockAll();
	ElectricalBus = {};
	ClearGroundContact();
	JointDamageTracker.Reset();
	JointDamageTopologyHash = 0;
	LastJointDamageStep = {};
	RestoreSystemsState({});
	Thermal = {};
	RefreshThermalGauges();
}

void AVessel::AdvanceElectricalBus(double UniverseTimeSec)
{
	const double PulseSec = PoweredRcsSec;
	PoweredRcsSec = 0.0;
	if (!ElectricalBus.IsInstalled()) { return; }
	const double StartEpochSec = LastElectricalEpochSec;
	const double ElapsedSec = StartEpochSec < 0.0 ? 0.0 : FMath::Max(0.0, UniverseTimeSec - StartEpochSec);
	LastElectricalEpochSec = UniverseTimeSec;
	const auto& Orbit = *GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	const double StartSec = StartEpochSec < 0.0 ? UniverseTimeSec : StartEpochSec;

	// Re-evaluate the ship position per slice: a coast can pass through an
	// eclipse while both endpoints are lit.
	CosmSolarSettlement::FShipPositionSampler ShipAt;
	FOrbitalElements RailElements;
	FCosmBodyHandle RailParent;
	if (IsOnRails() && GetOrbitElements(RailElements, RailParent))
	{
		ShipAt = [&Orbit, RailElements, RailParent](double MidSec) -> FVector
		{
			FCosmBodyInfo ParentInfo;
			CosmKepler::FOrbitalState State;
			if (Orbit.GetBodyInfoAtTime(RailParent, MidSec, ParentInfo)
				&& CosmKepler::SolveState(RailElements, ParentInfo.GM, MidSec, State))
			{
				return ParentInfo.UniPosM + State.PosM;
			}
			return FVector::ZeroVector;
		};
	}
	else
	{
		// Manual flight already integrated this interval; interpolate between
		// the previous settled position and the current one instead of
		// extrapolating the current position forward again.
		const FVector StartPos = bHasElectricalPos ? LastElectricalPosM : UniPosM;
		ShipAt = CosmSolarSettlement::MakeLinearIntervalSampler(
			StartPos, UniPosM, StartSec, StartSec + ElapsedSec);
	}
	CosmSolarSettlement::Settle(ElectricalBus, StartSec, ElapsedSec,
		IsSasEnabled(), PulseSec, Orbit, ShipAt);
	LastElectricalPosM = UniPosM;
	bHasElectricalPos = true;
	if (!HasElectricalPower()) { StopRcs(); }
}

double AVessel::TransferFuelTo(AVessel& Destination, int32 SourceStage, int32 DestinationStage, double RequestedKg)
{
	if (GetDockControlVessel() != Destination.GetDockControlVessel()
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
		// Count only the mass that crossed a direct docking interface. Burns,
		// internal stage transfers and a different guest cannot satisfy delivery.
		if (&Destination != this)
		{
			OnManifestFuelTransfer.ExecuteIfBound(-Moved);
			Destination.OnManifestFuelTransfer.ExecuteIfBound(Moved);
			AVessel* Host = GetDockControlVessel();
			for (FDockedHull& Hull : Host->DockedHulls)
			{
				if (this == Host && Hull.Guest.Get() == &Destination) { Hull.Joint.NetFuelToGuestKg += Moved; }
				if (&Destination == Host && Hull.Guest.Get() == this) { Hull.Joint.NetFuelToGuestKg -= Moved; }
			}
		}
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
	if (GetDockControlVessel() != Destination.GetDockControlVessel()) { return 0.0; }
	return CosmVesselSystems::Transfer(ElectricalBus.ChargeEC, Destination.ElectricalBus.ChargeEC,
		Destination.ElectricalBus.CapacityEC, RequestedEC);
}

void CosmSolarSettlement::Settle(FCosmElectricalBus& Bus, const FVector& ShipUniM,
	double StartEpochSec, double TotalSec, bool bSas, double RcsPulseSec,
	const UCosmOrbitSubsystem& Orbit)
{
	Settle(Bus, StartEpochSec, TotalSec, bSas, RcsPulseSec, Orbit,
		[&ShipUniM](double) { return ShipUniM; });
}

namespace
{
	bool SampleSolarFrame(const UCosmOrbitSubsystem& Orbit, FCosmBodyHandle Star,
		TConstArrayView<FCosmBodyInfo> Bodies, double MidSec, FVector& StarUniM,
		TArray<CosmSun::FCosmSunOccluder>& Occluders)
	{
		FCosmBodyInfo StarInfo;
		if (!Star.IsValid() || !Orbit.GetBodyInfoAtTime(Star, MidSec, StarInfo)) { return false; }
		StarUniM = StarInfo.UniPosM;
		Occluders.Reset(Bodies.Num());
		for (const FCosmBodyInfo& Body : Bodies)
		{
			FCosmBodyInfo Info;
			if (Body.Handle != Star && Orbit.GetBodyInfoAtTime(Body.Handle, MidSec, Info) && Info.SurfaceRadiusM > 0.0)
			{
				Occluders.Add({Info.UniPosM, Info.SurfaceRadiusM});
			}
		}
		return true;
	}

	void SettleVisibility(FCosmElectricalBus& Bus, double StartEpochSec, double TotalSec,
		bool bSas, double RcsPulseSec, TFunctionRef<double(double)> VisibilityAt)
	{
		COSM_LIVE(Solar);
		if (!FMath::IsFinite(TotalSec) || TotalSec <= 0.0)
		{
			Bus.Advance(FMath::Max(TotalSec, 0.0), 0.0, bSas, RcsPulseSec);
			return;
		}
		const int32 Slices = FMath::Clamp(FMath::CeilToInt(TotalSec / 10.0), 1, 4096);
		const double Slice = TotalSec / Slices;
		for (int32 Index = 0; Index < Slices; ++Index)
		{
			const double MidSec = StartEpochSec + (Index + 0.5) * Slice;
			Bus.Advance(Slice, VisibilityAt(MidSec), bSas, Index == 0 ? RcsPulseSec : 0.0);
		}
	}
}

FCosmSolarBatch::FCosmSolarBatch(const UCosmOrbitSubsystem& InOrbit, TConstArrayView<FCosmBodyInfo> InBodies)
	: Orbit(InOrbit), Bodies(InBodies), Star(InOrbit.GetRootBodyHandle())
{
}

void FCosmSolarBatch::Settle(FCosmElectricalBus& Bus, double StartEpochSec, double ElapsedSec,
	bool bSas, TFunctionRef<FVector(double)> ShipAtSec)
{
	// No quantisation of epochs, even when a craft starts part-way through a warp.
	// Bound both snapshot count and total occluders. Rare excess epochs use the scratch frame.
	const int32 Limit = FMath::Min(4096, 65536 / FMath::Max(Bodies.Num(), 1));
	SettleVisibility(Bus, StartEpochSec, ElapsedSec, bSas, 0.0, [&](double MidSec)
	{
		const FVector ShipUniM = ShipAtSec(MidSec);
		FSnapshot* Frame = Snapshots.Find(MidSec);
		if (!Frame)
		{
			Frame = Snapshots.Num() < Limit ? &Snapshots.Add(MidSec) : &Scratch;
			Frame->bValid = SampleSolarFrame(Orbit, Star, Bodies, MidSec, Frame->StarUniM, Frame->Occluders);
		}
		return Frame->bValid ? CosmSun::SunVisibility(ShipUniM, Frame->StarUniM, Frame->Occluders) : 1.0;
	});
}

void CosmSolarSettlement::Settle(FCosmElectricalBus& Bus,
	double StartEpochSec, double TotalSec, bool bSas, double RcsPulseSec,
	const UCosmOrbitSubsystem& Orbit, const FShipPositionSampler& ShipAtSec)
{
	const FCosmBodyHandle Star = Orbit.GetRootBodyHandle();
	TArray<FCosmBodyInfo> Bodies;
	Orbit.GetAllBodies(Bodies);
	SettleSampled(Bus, StartEpochSec, TotalSec, bSas, RcsPulseSec, ShipAtSec,
		[&](double MidSec, const FVector&, FVector& StarUniM, TArray<CosmSun::FCosmSunOccluder>& Occluders)
		{
			return SampleSolarFrame(Orbit, Star, Bodies, MidSec, StarUniM, Occluders);
		});
}

void CosmSolarSettlement::SettleSampled(FCosmElectricalBus& Bus,
	double StartEpochSec, double TotalSec, bool bSas, double RcsPulseSec,
	const FShipPositionSampler& ShipAtSec, const FOccluderSampler& OccludersAtSec)
{
	TArray<CosmSun::FCosmSunOccluder> Occluders;
	SettleVisibility(Bus, StartEpochSec, TotalSec, bSas, RcsPulseSec, [&](double MidSec)
	{
		const FVector ShipUniM = ShipAtSec(MidSec);
		FVector StarUniM;
		Occluders.Reset();
		return OccludersAtSec(MidSec, ShipUniM, StarUniM, Occluders)
			? CosmSun::SunVisibility(ShipUniM, StarUniM, Occluders) : 1.0;
	});
}
CosmSolarSettlement::FShipPositionSampler CosmSolarSettlement::MakeLinearIntervalSampler(
	const FVector& StartPosM, const FVector& EndPosM, double StartSec, double EndSec)
{
	const double SpanSec = EndSec - StartSec;
	return [StartPosM, EndPosM, StartSec, SpanSec](double MidSec) -> FVector
	{
		const double Alpha = SpanSec > 1.0e-6
			? FMath::Clamp((MidSec - StartSec) / SpanSec, 0.0, 1.0) : 1.0;
		return StartPosM + (EndPosM - StartPosM) * Alpha;
	};
}