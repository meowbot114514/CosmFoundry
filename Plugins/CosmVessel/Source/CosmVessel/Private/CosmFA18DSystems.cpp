#include "CosmVesselActor.h"
#include "CosmCheats.h"
#include "CosmFA18DArticulation.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

namespace
{
	constexpr double FA18D_FlapHalfDeg = 30.0;
	constexpr double FA18D_FlapFullDeg = 39.0;
	constexpr double FA18D_SlatMaxDeg = 19.0;
	constexpr double FA18D_DroopHalfDeg = 15.0;
	constexpr double FA18D_DroopFullDeg = 24.0;
	constexpr double FA18D_SpeedBrakeMaxDeg = 54.0;
	constexpr double FA18D_WingFoldMaxDeg = 93.0;
	constexpr double FA18D_StabTeUpLimitDeg = -24.0;
	constexpr double FA18D_StabTeDownLimitDeg = 20.0;
	constexpr double FA18D_AileronTeUpLimitDeg = -25.0;
	constexpr double FA18D_AileronTeDownLimitDeg = 42.0;
	constexpr double FA18D_RudderLimitDeg = 25.0;

	double MoveToward(double Value, double Target, double MaxStep)
	{
		if (Value < Target) { return FMath::Min(Value + MaxStep, Target); }
		if (Value > Target) { return FMath::Max(Value - MaxStep, Target); }
		return Value;
	}

	double Smooth01(double X)
	{
		const double C = FMath::Clamp(X, 0.0, 1.0);
		return C * C * (3.0 - 2.0 * C);
	}

	FString FlapModeLabel(int32 Mode)
	{
		switch (Mode)
		{
		case 0: return TEXT("AUTO");
		case 1: return TEXT("HALF");
		default: return TEXT("FULL");
		}
	}
}

void AVessel::ResetAircraftSystemsState()
{
	AircraftSys = FCosmAirframeSystemState();
	AircraftSys.bInstalled = bAircraftFCS;
	AircraftSys.FlapMode = 1;              // HALF: normal takeoff/approach configuration
	AircraftSys.bGearCommandDown = true;
	AircraftSys.GearPosition = 1.0;
	AircraftSys.DoorMain = 0.0;
	AircraftSys.DoorNose = 0.0;
	AircraftSys.PreDoorMain = 0.0;
	AircraftSys.PreDoorNose = 0.0;
	AircraftSys.LaunchBarExtend01 = 1.0;
	AircraftControl = FCosmAirframeControlState();
	AircraftControl.GearDeployment = 1.0;
	if (bArticulatedAircraft)
	{
		for (double& V : AircraftArticulationApplied) { V = TNumericLimits<double>::Max(); }
		UpdateAircraftArticulationVisuals();
	}
}

bool AVessel::AreAircraftWheelsUsable() const
{
	if (!bAircraftGear) { return false; }
	if (!bAircraftFCS) { return true; }
	// Wheels carry load only when fully extended and the handle is still DOWN.
	return AircraftSys.GearPosition >= 0.98 && AircraftSys.bGearCommandDown;
}

void AVessel::CommandAircraftPrimaryControls(const FVector& DesiredTorqueNm, double DeltaSeconds, double PitchGate)
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return; }
	const FCosmPartAircraftSpec* Spec = nullptr;
	for (const FCosmAeroPart& P : AeroParts)
	{
		if (P.bAircraft) { Spec = &P.Aircraft; break; }
	}
	if (!Spec || !VesselDefinition) { return; }
	double S = 1.0, Span = 1.0, MAC = 1.0;
	for (const FCosmAeroPart& P : AeroParts)
	{
		if (P.bAircraft)
		{
			S = FMath::Max(P.WingAreaM2, 1.0);
			Span = FMath::Max(P.DimsM.Y, 0.1);
			MAC = Spec->MACM > 0.0 ? Spec->MACM : FMath::Max(S / Span, 0.1);
			break;
		}
	}
	const double Q = FMath::Max(AircraftSys.LastDynamicPressurePa, 0.0);
	// Surfaces take over from the reaction wheels as dynamic pressure builds;
	// below ~1.5 kPa the residual wheel torque rotates the aircraft on the ground.
	const double AuthorityGate = Smooth01(Q / 1500.0);
	const double FoldDeg = AircraftSys.WingFold01 * FA18D_WingFoldMaxDeg;
	const double FoldLock = 1.0 - FMath::Clamp((FoldDeg - 2.0) / 10.0, 0.0, 1.0);
	const double Gate = AuthorityGate * FoldLock;
	const double PitchMax = Q * S * MAC * 0.45;
	const double RollMax = Q * S * Span * 0.05;
	const double YawMax = Q * S * Span * 0.07;
	// Pilot stick feed-forward keeps the surfaces visibly and physically
	// deflected at a held command; the rate-tracking residual is supplied by
	// the reaction wheels / trim loop, so there is no steady-state wind-up.
	const double PilotPitch = FMath::Clamp(static_cast<double>(PitchInput) + VirtualPitchInput, -1.0, 1.0);
	const double PilotRoll = FMath::Clamp(static_cast<double>(RollInput) + VirtualRollInput, -1.0, 1.0);
	const double PilotYaw = FMath::Clamp(static_cast<double>(YawInput) + VirtualYawInput, -1.0, 1.0);
	const double PitchGateClamped = FMath::Clamp(PitchGate, 0.0, 1.0);
	const double TorquePitch = FMath::IsNearlyZero(PitchMax, 1.0e-6) ? 0.0
		: FMath::Clamp(DesiredTorqueNm.Y / PitchMax, -1.0, 1.0) * Gate * PitchGateClamped;
	const double TorqueRoll = FMath::IsNearlyZero(RollMax, 1.0e-6) ? 0.0
		: FMath::Clamp(DesiredTorqueNm.Z / RollMax, -1.0, 1.0) * Gate;
	const double TorqueYaw = FMath::IsNearlyZero(YawMax, 1.0e-6) ? 0.0
		: FMath::Clamp(DesiredTorqueNm.X / YawMax, -1.0, 1.0) * Gate;
	const double UPitch = FMath::Clamp(TorquePitch + PilotPitch * 0.65 * Gate * PitchGateClamped, -1.0, 1.0);
	const double URoll = FMath::Clamp(TorqueRoll + PilotRoll * 0.65 * Gate, -1.0, 1.0);
	// Aileron-rudder interconnect (ARI): a roll command also drives a small
	// coordinated rudder deflection so the fins visibly yaw into the turn.
	const double CoordinatedYaw = PilotYaw * 0.55 + PilotRoll * 0.12;
	const double UYaw = FMath::Clamp(TorqueYaw + CoordinatedYaw * Gate, -1.0, 1.0);
	// Positive UPitch (+Y nose-up torque) needs stabilator TE-up (negative TE-down).
	// Positive URoll (+Z right-roll torque) uses left aileron/stabilator TE-down.
	// Positive UYaw (+X torque) uses both rudders TE-right.
	AircraftSys.TargetStabL = FMath::Clamp(-UPitch * 24.0 + URoll * 8.0, FA18D_StabTeUpLimitDeg, FA18D_StabTeDownLimitDeg);
	AircraftSys.TargetStabR = FMath::Clamp(-UPitch * 24.0 - URoll * 8.0, FA18D_StabTeUpLimitDeg, FA18D_StabTeDownLimitDeg);
	AircraftSys.TargetAileronRollL = FMath::Clamp(URoll * 21.0, -25.0, 42.0);
	AircraftSys.TargetAileronRollR = FMath::Clamp(-URoll * 21.0, -25.0, 42.0);
	AircraftSys.TargetRudderL = FMath::Clamp(UYaw * FA18D_RudderLimitDeg, -FA18D_RudderLimitDeg, FA18D_RudderLimitDeg);
	AircraftSys.TargetRudderR = FMath::Clamp(UYaw * FA18D_RudderLimitDeg, -FA18D_RudderLimitDeg, FA18D_RudderLimitDeg);
}

void AVessel::UpdateAircraftSystems(double DeltaSeconds)
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return; }
	const double Dt = FMath::Clamp(DeltaSeconds, 0.0, 0.1);
	if (Dt <= 0.0) { return; }
	FCosmAirframeSystemState& S = AircraftSys;

	// Environment / wheel-speed signals. LastAero.SpeedMps is the air-relative
	// speed from the most recent aero solve (equals ground speed on a calm runway).
	const bool bGearOnGround = bAircraftGearOnGround || (bLandedSleep && AreAircraftWheelsUsable());
	const double AirSpeedMps = bLandedSleep ? 0.0 : FMath::Max(LastAero.SpeedMps, 0.0);
	const double Mach = bLandedSleep ? 0.0 : LastAero.Mach;
	const double AoADeg = bLandedSleep ? 0.0 : LastAero.AngleOfAttackDeg;
	S.LastAirSpeedMps = AirSpeedMps;
	S.LastMach = Mach;
	S.LastDynamicPressurePa = LastAero.DynamicPressurePa;
	const double SpeedKts = AirSpeedMps * 1.9438444924406;
	const bool bFastOnGround = AirSpeedMps > 2.5;

	// ---- landing gear sequence -------------------------------------------------
	if (S.GearStage == 0)
	{
		const double Target = S.bGearCommandDown ? 1.0 : 0.0;
		if (FMath::Abs(S.GearPosition - Target) > 0.001)
		{
			S.GearStage = 1;
			S.GearStageTime = 0.0;
			S.GearMoveFrom = S.GearPosition;
			S.GearMoveTo = Target;
		}
	}
	if (S.GearStage == 1)
	{
		S.GearStageTime += Dt;
		const double U = FMath::Clamp(S.GearStageTime / 0.70, 0.0, 1.0);
		S.PreDoorMain = Smooth01(U / 0.55);
		S.PreDoorNose = Smooth01(U / 0.55);
		S.DoorMain = Smooth01((U - 0.15) / 0.85);
		S.DoorNose = Smooth01((U - 0.15) / 0.85);
		if (U >= 1.0)
		{
			S.GearStage = 2;
			S.GearStageTime = 0.0;
		}
	}
	else if (S.GearStage == 2)
	{
		S.GearStageTime += Dt;
		const double U = FMath::Clamp(S.GearStageTime / 2.20, 0.0, 1.0);
		S.GearPosition = S.GearMoveFrom + (S.GearMoveTo - S.GearMoveFrom) * Smooth01(U);
		S.PreDoorMain = 1.0; S.PreDoorNose = 1.0;
		S.DoorMain = 1.0; S.DoorNose = 1.0;
		if (U >= 1.0)
		{
			S.GearPosition = S.GearMoveTo;
			S.GearStage = 3;
			S.GearStageTime = 0.0;
		}
	}
	else if (S.GearStage == 3)
	{
		S.GearStageTime += Dt;
		const double U = FMath::Clamp(S.GearStageTime / 0.70, 0.0, 1.0);
		S.DoorMain = 1.0 - Smooth01(U / 0.72);
		S.DoorNose = 1.0 - Smooth01(U / 0.72);
		S.PreDoorMain = 1.0 - Smooth01((U - 0.20) / 0.80);
		S.PreDoorNose = 1.0 - Smooth01((U - 0.20) / 0.80);
		if (U >= 1.0)
		{
			S.DoorMain = S.DoorNose = S.PreDoorMain = S.PreDoorNose = 0.0;
			S.GearStage = 0;
			S.GearStageTime = 0.0;
		}
	}

	// ---- canopy / boarding ladder ---------------------------------------------
	if (bGearOnGround && !AreAircraftWheelsUsable()) { /* sit on the belly, keep systems available */ }
	if (S.bCanopyOpen && (!bGearOnGround || AirSpeedMps > 25.0)) { S.bCanopyOpen = false; }
	if (S.bLadderDown && (!bGearOnGround || bFastOnGround)) { S.bLadderDown = false; }
	S.Canopy01 = MoveToward(S.Canopy01, S.bCanopyOpen ? 1.0 : 0.0, Dt / 3.5);
	S.Ladder01 = MoveToward(S.Ladder01, (S.bLadderDown && S.Canopy01 > 0.92) ? 1.0 : 0.0, Dt / 2.2);

	// ---- arrestor hook / wing fold / speed brake -------------------------------
	S.Hook01 = MoveToward(S.Hook01, S.bHookDown ? 1.0 : 0.0, Dt / 1.5);
	if (bGearOnGround && S.bWingsFolded && AirSpeedMps > 2.5)
	{
		// A rolling aircraft cannot fold; leave already-folded wings alone until stopped.
	}
	S.WingFold01 = MoveToward(S.WingFold01, S.bWingsFolded ? 1.0 : 0.0, Dt / 7.0);
	if (bGearOnGround) { S.bSpeedBrake = false; } // speed brake retracts with weight on wheels
	S.SpeedBrake01 = MoveToward(S.SpeedBrake01, S.bSpeedBrake ? 1.0 : 0.0, Dt / 1.8);

	// ---- high-lift devices (NATOPS flap switch schedules) ----------------------
	double FlapTarget = 0.0, DroopTarget = 0.0, SlatTarget = 0.0;
	const double AoaSlat = FMath::Clamp((AoADeg - 4.0) / 13.0, 0.0, 1.0) * FA18D_SlatMaxDeg;
	if (S.FlapMode == 0)
	{
		// AUTO: the FCS schedules both trailing-edge flaps and leading-edge
		// slats with airspeed and AoA (clean at 250 kn+, 30-39 deg of flap and
		// 12-19 deg of slat when slow / high AoA), retracted with WOW.
		if (bGearOnGround)
		{
			FlapTarget = 0.0; DroopTarget = 0.0; SlatTarget = 0.0;
		}
		else if (Mach > 1.2)
		{
			FlapTarget = 0.0; DroopTarget = 0.0; SlatTarget = 0.0;
		}
		else
		{
			const double SpeedBlend = FMath::Clamp((250.0 - SpeedKts) / (250.0 - 135.0), 0.0, 1.0);
			const double AoaBlend = FMath::Clamp((AoADeg - 8.0) / 12.0, 0.0, 1.0);
			FlapTarget = FMath::Clamp(30.0 * SpeedBlend + 9.0 * AoaBlend * SpeedBlend, 0.0, FA18D_FlapFullDeg);
			DroopTarget = FMath::Clamp(15.0 * SpeedBlend, 0.0, FA18D_DroopFullDeg);
			SlatTarget = FMath::Clamp(FMath::Max(12.0 * SpeedBlend, AoaSlat), 0.0, FA18D_SlatMaxDeg);
		}
	}
	else
	{
		const double MaxFlap = S.FlapMode == 1 ? FA18D_FlapHalfDeg : FA18D_FlapFullDeg;
		const double MaxDroop = S.FlapMode == 1 ? FA18D_DroopHalfDeg : FA18D_DroopFullDeg;
		if (Mach < 1.0)
		{
			const double SpeedBlend = bGearOnGround ? 1.0 : FMath::Clamp((250.0 - SpeedKts) / (250.0 - 135.0), 0.0, 1.0);
			FlapTarget = MaxFlap * SpeedBlend;
			DroopTarget = MaxDroop * SpeedBlend;
		}
		if (S.WingFold01 > 0.02) { DroopTarget = 0.0; } // aileron droop is zero with wings unlocked
		if (bGearOnGround) { SlatTarget = 12.0; }
		else if (Mach > 1.2) { SlatTarget = 0.0; }
		else
		{
			const double BaseSlat = (S.FlapMode == 1 ? 10.0 : 14.0)
				* FMath::Clamp((250.0 - SpeedKts) / 110.0, 0.0, 1.0);
			SlatTarget = FMath::Clamp(FMath::Max(BaseSlat, AoaSlat), 0.0, FA18D_SlatMaxDeg);
		}
	}
	S.FlapL = MoveToward(S.FlapL, FlapTarget, 20.0 * Dt);
	S.FlapR = MoveToward(S.FlapR, FlapTarget, 20.0 * Dt);
	S.Slat = MoveToward(S.Slat, SlatTarget, 25.0 * Dt);
	S.AileronDroop = MoveToward(S.AileronDroop, DroopTarget, 18.0 * Dt);

	// ---- primary flight-control actuators (targets come from the FBW law) -------
	S.StabL = MoveToward(S.StabL, S.TargetStabL, 60.0 * Dt);
	S.StabR = MoveToward(S.StabR, S.TargetStabR, 60.0 * Dt);
	S.AileronRollL = MoveToward(S.AileronRollL, S.TargetAileronRollL, 80.0 * Dt);
	S.AileronRollR = MoveToward(S.AileronRollR, S.TargetAileronRollR, 80.0 * Dt);
	S.RudderL = MoveToward(S.RudderL, S.TargetRudderL, 50.0 * Dt);
	S.RudderR = MoveToward(S.RudderR, S.TargetRudderR, 50.0 * Dt);

	// ---- oleo compression, nose-wheel steering, launch bar ----------------------
	const double WheelRadiusM = FMath::Clamp(AircraftGearWheelRadiusM, 0.1, 1.0);
	const bool bWheelsDown = AreAircraftWheelsUsable();
	const double OleoTarget = (bGearOnGround && bWheelsDown) ? 0.58 : 0.0;
	S.OleoCompression = MoveToward(S.OleoCompression, OleoTarget, 6.0 * Dt);
	const double EffectiveYaw = FMath::Clamp(static_cast<double>(YawInput) + VirtualYawInput, -1.0, 1.0);
	const double SteerTarget = (bGearOnGround && bWheelsDown)
		? EffectiveYaw * 24.0 * FMath::Clamp((18.0 - AirSpeedMps) / 18.0, 0.25, 1.0) : 0.0;
	S.NoseSteerDeg = MoveToward(S.NoseSteerDeg, SteerTarget, 60.0 * Dt);
	const double BarTarget = (bGearOnGround && bWheelsDown && AirSpeedMps < 3.0) ? 1.0 : 0.0;
	S.LaunchBarExtend01 = MoveToward(S.LaunchBarExtend01, BarTarget, 0.8 * Dt);

	// ---- engine nozzle schedule, rotors, wheels ---------------------------------
	const bool bFueled = CosmCheats::bInfiniteFuel || GetCurrentStageFuelKg() > 0.0;
	const double ThrottleForVisuals = (bFueled && CanOperateAfterDamage()) ? FMath::Clamp(Throttle, 0.0, 1.0) : 0.0;
	S.Nozzle01 = MoveToward(S.Nozzle01, FMath::Clamp((ThrottleForVisuals - 0.05) / 0.95, 0.0, 1.0), 4.0 * Dt);
	const double N1Frac = bFueled ? (0.12 + 0.88 * ThrottleForVisuals) : FMath::Max(0.0, S.Nozzle01 * 0.2);
	S.RotorDeg = FMath::Fmod(S.RotorDeg + N1Frac * 360.0 * 2.2 * Dt, 360.0);
	if (bGearOnGround && bWheelsDown && AirSpeedMps > 0.0)
	{
		S.WheelDeg = FMath::Fmod(S.WheelDeg + (AirSpeedMps / WheelRadiusM) * (180.0 / UE_DOUBLE_PI) * Dt, 360.0);
	}

	// ---- publish the aerodynamic + visual surface state ------------------------
	AircraftControl.StabilatorL = FMath::Clamp(S.StabL, FA18D_StabTeUpLimitDeg, FA18D_StabTeDownLimitDeg);
	AircraftControl.StabilatorR = FMath::Clamp(S.StabR, FA18D_StabTeUpLimitDeg, FA18D_StabTeDownLimitDeg);
	AircraftControl.AileronL = FMath::Clamp(S.AileronRollL + S.AileronDroop, FA18D_AileronTeUpLimitDeg, FA18D_AileronTeDownLimitDeg);
	AircraftControl.AileronR = FMath::Clamp(S.AileronRollR + S.AileronDroop, FA18D_AileronTeUpLimitDeg, FA18D_AileronTeDownLimitDeg);
	AircraftControl.FlapL = FMath::Clamp(S.FlapL, 0.0, 45.0);
	AircraftControl.FlapR = FMath::Clamp(S.FlapR, 0.0, 45.0);
	AircraftControl.SlatL = FMath::Clamp(S.Slat, 0.0, FA18D_SlatMaxDeg);
	AircraftControl.SlatR = FMath::Clamp(S.Slat, 0.0, FA18D_SlatMaxDeg);
	AircraftControl.RudderL = FMath::Clamp(S.RudderL, -FA18D_RudderLimitDeg, FA18D_RudderLimitDeg);
	AircraftControl.RudderR = FMath::Clamp(S.RudderR, -FA18D_RudderLimitDeg, FA18D_RudderLimitDeg);
	AircraftControl.SpeedBrakeDeg = FA18D_SpeedBrakeMaxDeg * S.SpeedBrake01;
	AircraftControl.GearDeployment = S.GearPosition;
	AircraftControl.HookDeployment = S.Hook01;
	AircraftControl.WingFoldDeg = FA18D_WingFoldMaxDeg * S.WingFold01;
}

bool AVessel::ToggleAircraftLandingGear()
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return false; }
	if (AircraftSys.GearStage != 0) { return false; }
	const bool bGround = bAircraftGearOnGround || bLandedSleep;
	if (AircraftSys.bGearCommandDown && bGround)
	{
		if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange, TEXT("GEAR: weight on wheels - cannot retract")); }
		return false;
	}
	AircraftSys.bGearCommandDown = !AircraftSys.bGearCommandDown;
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Cyan,
			AircraftSys.bGearCommandDown ? TEXT("GEAR DOWN") : TEXT("GEAR UP"));
	}
	return true;
}

void AVessel::CycleAircraftFlaps()
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return; }
	SetAircraftFlapMode((AircraftSys.FlapMode + 1) % 3);
}

void AVessel::SetAircraftFlapMode(int32 Mode)
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return; }
	AircraftSys.FlapMode = FMath::Clamp(Mode, 0, 2);
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Cyan,
			FString::Printf(TEXT("FLAPS %s"), *FlapModeLabel(AircraftSys.FlapMode)));
	}
}

int32 AVessel::GetAircraftFlapMode() const
{
	return AircraftSys.FlapMode;
}

bool AVessel::ToggleAircraftSpeedBrake()
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return false; }
	if (bAircraftGearOnGround || bLandedSleep)
	{
		if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange, TEXT("SPEED BRAKE: inhibited on the ground")); }
		return false;
	}
	AircraftSys.bSpeedBrake = !AircraftSys.bSpeedBrake;
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Cyan,
			AircraftSys.bSpeedBrake ? TEXT("SPEED BRAKE OUT") : TEXT("SPEED BRAKE IN"));
	}
	return true;
}

bool AVessel::ToggleAircraftArrestingHook()
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return false; }
	AircraftSys.bHookDown = !AircraftSys.bHookDown;
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Cyan,
			AircraftSys.bHookDown ? TEXT("ARRESTING HOOK DOWN") : TEXT("ARRESTING HOOK UP"));
	}
	return true;
}

bool AVessel::ToggleAircraftCanopy()
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return false; }
	const bool bGround = bAircraftGearOnGround || bLandedSleep;
	if (!AircraftSys.bCanopyOpen && (!bGround || LastAero.SpeedMps > 25.0))
	{
		if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange, TEXT("CANOPY: slow to a stop on the ground first")); }
		return false;
	}
	AircraftSys.bCanopyOpen = !AircraftSys.bCanopyOpen;
	if (!AircraftSys.bCanopyOpen) { AircraftSys.bLadderDown = false; }
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Cyan,
			AircraftSys.bCanopyOpen ? TEXT("CANOPY OPENING") : TEXT("CANOPY CLOSING"));
	}
	return true;
}

bool AVessel::ToggleAircraftBoardingLadder()
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return false; }
	const bool bGround = bAircraftGearOnGround || bLandedSleep;
	if (!AircraftSys.bLadderDown)
	{
		if (!bGround || LastAero.SpeedMps > 2.5)
		{
			if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange, TEXT("LADDER: stop on the ground first")); }
			return false;
		}
		if (!AircraftSys.bCanopyOpen || AircraftSys.Canopy01 < 0.85)
		{
			if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange, TEXT("LADDER: open the canopy first")); }
			return false;
		}
	}
	AircraftSys.bLadderDown = !AircraftSys.bLadderDown;
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Cyan,
			AircraftSys.bLadderDown ? TEXT("BOARDING LADDER DOWN") : TEXT("BOARDING LADDER STOWED"));
	}
	return true;
}

bool AVessel::ToggleAircraftWingFold()
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return false; }
	const bool bGround = bAircraftGearOnGround || bLandedSleep;
	if (AircraftSys.GearStage != 0 || !bGround || LastAero.SpeedMps > 2.5)
	{
		if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange, TEXT("WING FOLD: only while stopped on the ground")); }
		return false;
	}
	if (!AircraftSys.bWingsFolded && Throttle > 0.02)
	{
		if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Orange, TEXT("WING FOLD: throttle to idle first")); }
		return false;
	}
	AircraftSys.bWingsFolded = !AircraftSys.bWingsFolded;
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 2.5f, FColor::Cyan,
			AircraftSys.bWingsFolded ? TEXT("WINGS FOLDING") : TEXT("WINGS SPREADING"));
	}
	return true;
}

double AVessel::GetAircraftGearPosition() const { return AircraftSys.GearPosition; }
bool AVessel::IsAircraftGearCommandDown() const { return AircraftSys.bGearCommandDown; }
bool AVessel::IsAircraftSpeedBrakeDeployed() const { return AircraftSys.bSpeedBrake; }
bool AVessel::IsAircraftHookDown() const { return AircraftSys.bHookDown; }
bool AVessel::IsAircraftCanopyOpen() const { return AircraftSys.bCanopyOpen; }
bool AVessel::IsAircraftLadderDown() const { return AircraftSys.bLadderDown; }
bool AVessel::IsAircraftWingsFolded() const { return AircraftSys.bWingsFolded; }

FString AVessel::GetAircraftSystemSummary() const
{
	if (!bAircraftFCS || !AircraftSys.bInstalled) { return FString(); }
	const FCosmAirframeSystemState& S = AircraftSys;
	const TCHAR* Gear = S.GearStage != 0 ? TEXT("TRANSIT")
		: (S.GearPosition >= 0.98 ? TEXT("DOWN") : (S.GearPosition <= 0.02 ? TEXT("UP") : TEXT("TRANSIT")));
	return FString::Printf(TEXT("GEAR %s | FLAPS %s %.0f | SLATS %.0f | BRAKE %s | HOOK %s | CANOPY %s | LADDER %s | WINGS %s"),
		Gear, *FlapModeLabel(S.FlapMode), S.FlapL,
		S.Slat,
		S.SpeedBrake01 > 0.02 ? TEXT("OUT") : TEXT("IN"),
		S.Hook01 > 0.5 ? TEXT("DOWN") : TEXT("UP"),
		S.Canopy01 > 0.5 ? TEXT("OPEN") : TEXT("CLOSED"),
		S.Ladder01 > 0.5 ? TEXT("DOWN") : TEXT("STOWED"),
		S.WingFold01 > 0.02 ? TEXT("FOLDED") : TEXT("SPREAD"));
}
