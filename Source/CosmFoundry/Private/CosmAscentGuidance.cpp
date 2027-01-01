#include "CosmFlightControlSubsystem.h"

#include "CosmCommandAuthority.h"
#include "CosmFlightSurface.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"

namespace
{
	constexpr double G0 = 9.80665;
	/** MechJeb-style load envelope: upper stages and boosters share one cap. */
	constexpr double MaxAscentAccelG = 4.0;
	constexpr double MaxAscentDynamicPressurePa = 42000.0;
	/** Steep exponent so the dynamic-pressure cap behaves like a limiter. */
	constexpr double MaxQThrottleExponent = 4.0;
	/** Apoapsis-hold: stop burning once within this window of the target orbit. */
	constexpr double CircularizePeriapsisToleranceM = 5000.0;
	constexpr double CircularizeMaxEccentricity = 0.02;

	TAutoConsoleVariable<int32> DockEastLaunch(TEXT("cosm.Ascent.DueEast"), 0,
		TEXT("Use local east for parking orbit ascent, e.g. two launches from an equatorial docking base. 0 keeps the satellite plane."));

	// The default ascent targets the largest satellite's plane.
	FVector LaunchPlaneNormal(const UCosmOrbitSubsystem& Orbit, const FCosmBodyInfo& Body, const FVector& Up)
	{
		FVector Normal = FVector::UpVector;
		TArray<FCosmBodyInfo> Bodies;
		Orbit.GetAllBodies(Bodies);
		double LargestGM = 0.0;
		for (const FCosmBodyInfo& Moon : Bodies)
		{
			if (Moon.ParentHandle != Body.Handle || Moon.GM <= LargestGM) { continue; }
			const FVector Candidate = FVector::CrossProduct(Moon.UniPosM - Body.UniPosM, Moon.UniVelMps - Body.UniVelMps).GetSafeNormal();
			if (!Candidate.IsNearlyZero())
			{
				Normal = Candidate;
				LargestGM = Moon.GM;
			}
		}
		if (FMath::Abs(Normal | Up) > 0.95)
		{
			const FVector Reference = FMath::Abs(Up.Z) > 0.95 ? FVector::ForwardVector : FVector::UpVector;
			Normal = FVector::VectorPlaneProject(Reference, Up).GetSafeNormal();
		}
		return Normal;
	}

	/**
	 * Target parking orbit used by the planner. It sits comfortably above the
	 * atmosphere and above the rails-safe band; airless bodies get a low orbit
	 * scaled to their radius so the same planner works on moons too.
	 */
	double DefaultTargetAltitudeM(const FCosmBodyInfo& Body)
	{
		if (Body.AtmosphereTopM > 0.0)
		{
			return FMath::Max(Body.AtmosphereTopM + 50000.0, Body.SafeWarpAltitudeM + 30000.0);
		}
		return FMath::Clamp(Body.SurfaceRadiusM * 0.08, 20000.0, 150000.0);
	}

	/**
	 * MechJeb-style pitch program: returns the angle from vertical (degrees).
	 *
	 * Atmospheric bodies follow a fixed schedule over the atmospheric column:
	 * vertical through the thick lower air, then an increasing pitch-over so
	 * the stack is nearly horizontal by the time it leaves the atmosphere.
	 * Height is measured from the launch pad so high-altitude launch sites
	 * still get the same smooth gravity turn.
	 * Keeping the schedule tied to altitude (not speed) makes heavy stacks and
	 * high-thrust booster stacks follow the same efficient gravity turn; the
	 * acceleration and dynamic-pressure limiters keep either inside the load
	 * envelope.
	 */
	double PitchFromVerticalDeg(double HeightAbovePadM, double AtmoTopM, double TargetAltitudeM)
	{
		if (AtmoTopM > 0.0)
		{
			static const double Knots[][2] = {
				{0.012, 0.0}, {0.03, 8.0}, {0.06, 16.0}, {0.10, 26.0}, {0.16, 38.0},
				{0.24, 50.0}, {0.35, 62.0}, {0.50, 74.0}, {0.70, 84.0}, {0.90, 90.0}
			};
			const int32 Count = UE_ARRAY_COUNT(Knots);
			const double X = FMath::Clamp(HeightAbovePadM / FMath::Max(AtmoTopM, 1.0), 0.0, 1.0);
			if (X <= Knots[0][0]) { return Knots[0][1]; }
			for (int32 Index = 1; Index < Count; ++Index)
			{
				if (X <= Knots[Index][0])
				{
					const double Span = Knots[Index][0] - Knots[Index - 1][0];
					const double Alpha = Span > 0.0 ? (X - Knots[Index - 1][0]) / Span : 1.0;
					return FMath::Lerp(Knots[Index - 1][1], Knots[Index][1], Alpha);
				}
			}
			return 90.0;
		}
		// Airless bodies have no air to clear: pitch over quickly over the first
		// part of the climb and get horizontal for the circularization burn.
		const double TurnAltM = FMath::Max(0.35 * TargetAltitudeM, 5000.0);
		const double X = FMath::Clamp(HeightAbovePadM / TurnAltM, 0.0, 1.0);
		return 90.0 * (1.0 - FMath::Square(1.0 - X));
	}
}

bool UCosmFlightControlSubsystem::StartAscent(AVessel& Ship, FString& Error)
{
	if (!CosmCommandAuthority::CanCommand(Ship)) { Error = TEXT("No command link"); return false; }
	const auto& State = ReadState(&Ship);
	if (State.OwnsFlightControls() || State.ActiveManeuverNode.bValid || State.bWarpToTargetActive || Ship.IsDocked())
	{
		Error = TEXT("Clear the flight plan and undock before ascent");
		return false;
	}
	const auto& Orbit = *GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	FCosmBodyInfo Body;
	FVector P, V;
	if (!CosmFlightSurface::CanRecover(Ship) || !Orbit.GetBodyInfo(Ship.GetVelocityReferenceBody(), Body)
		|| !Ship.GetBodyRelativeState(Body.Handle, P, V) || Body.GM <= 0.0 || P.SizeSquared() < 1.0)
	{
		Error = TEXT("Ascent requires a safe, stationary launch site");
		return false;
	}
	if (Ship.GetCurrentStageFuelKg() <= 0.0 || Ship.MaxThrustN <= 1.05 * Ship.GetWetMassKg() * Body.GM / P.SizeSquared())
	{
		Error = TEXT("Fuelled launch stage needs thrust-to-weight above 1.05");
		return false;
	}
	auto& Program = EditState(&Ship);
	Program.Landing.Reset();
	auto& Task = Program.Ascent.Emplace();
	Task.Body = Body.Handle;
	Task.PadRadiusM = P.Size();
	Task.StartTimeSec = Ship.GetStateUniverseTimeSec();
	Task.PlaneNormal = LaunchPlaneNormal(Orbit, Body, P.GetSafeNormal());
	if (DockEastLaunch.GetValueOnGameThread() != 0)
	{
		// The ordinary lunar departure heading changes with the pad's longitude.
		// An equatorial pair instead shares the body's inertial spin plane.
		const FVector SpinAxis = Ship.GetBodyAngularVelocityRadPerSec().GetSafeNormal(1.e-20);
		const FVector EastPlane = FVector::VectorPlaneProject(SpinAxis, P.GetSafeNormal()).GetSafeNormal();
		if (!EastPlane.IsNearlyZero()) { Task.PlaneNormal = EastPlane; }
	}
	Task.Phase = ECosmAscentPhase::Climb;
	Task.Mode = ECosmAscentGuidanceMode::Vertical;
	Task.ModeStartTimeSec = Task.StartTimeSec;
	Task.TargetAltitudeM = DefaultTargetAltitudeM(Body);
	Task.LastLossTimeSec = Task.StartTimeSec;
	Task.LastProfileSampleSec = -1.0;
	Task.LastTelemetryTimeSec = -1.0e9;
	{
		FCosmAscentModeChange Event;
		Event.EpochSec = Task.StartTimeSec;
		Event.Mode = static_cast<uint8>(ECosmAscentGuidanceMode::Vertical);
		Event.Reason = TEXT("liftoff");
		Task.ModeEvents.Add(MoveTemp(Event));
	}
	Program.BumpStateVersion();
	Ship.StopRcs();
	Ship.SetSasMode(int32(ECosmVesselSasMode::Node));
	// Absolute throttle: the first stage ignites at full power and the planner
	// takes over the load-limited throttle on the next tick.
	Ship.SetAutomationCommand({P.GetSafeNormal(), 0.0f, 1.0, FVector::ZeroVector});
	if (WarpVessel.Get() == &Ship) { GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(0); }
	RefreshWarpCap();
	UE_LOG(LogTemp, Display, TEXT("CosmAscent: %s ascent started target=%.0fkm"),
		*Ship.GetName(), Task.TargetAltitudeM / 1000.0);
	return true;
}

void UCosmFlightControlSubsystem::FinishAscent(AVessel& Ship, FCosmAscentTask& Task, ECosmAscentPhase Phase, const TCHAR* Reason)
{
	Task.Phase = Phase;
	Task.Reason = Reason;
	if (Task.ModeEvents.Num() < 32)
	{
		FCosmAscentModeChange Event;
		Event.EpochSec = Ship.GetStateUniverseTimeSec();
		Event.Mode = static_cast<uint8>(Task.Mode);
		Event.Reason = FString(Reason);
		Task.ModeEvents.Add(MoveTemp(Event));
	}
	if (FCosmVesselFlightState* State = States.Find(&Ship)) { State->BumpStateVersion(); }
	Ship.SetAutomationCommand({});
	Ship.CutThrottle();
	Ship.SetSasNodeTarget(FVector::ZeroVector, false);
	Ship.SetSasMode(int32(ECosmVesselSasMode::Stability));
	if (WarpVessel.Get() == &Ship) { GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(0); }
	UE_LOG(LogTemp, Display, TEXT("CosmAscent: %s %s"), *Ship.GetName(), Reason);
}

void UCosmFlightControlSubsystem::CancelAscent(AVessel& Ship)
{
	auto* State = States.Find(&Ship);
	if (State && State->Ascent && State->Ascent->IsRunning())
	{
		FinishAscent(Ship, *State->Ascent, ECosmAscentPhase::Cancelled, TEXT("Ascent cancelled"));
		RefreshWarpCap();
	}
}

void UCosmFlightControlSubsystem::AdvanceAscent(AVessel& Ship, FCosmAscentTask& Task, double NowSec)
{
	FCosmBodyInfo Body;
	FVector P, V;
	if (Task.Body != Ship.GetVelocityReferenceBody() || Ship.IsOnRails() || !Ship.CanOperateAfterDamage() || Ship.IsDocked()
		|| !GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Task.Body, Body)
		|| !Ship.GetBodyRelativeState(Task.Body, P, V) || P.SizeSquared() < 1.0)
	{
		// One line saying which guard fired: a frame change, a rail state and a
		// damaged hull all end the ascent, and they need different fixes.
		UE_LOG(LogTemp, Warning,
			TEXT("CosmAscentDiag: %s body=%d/%d rails=%d damage=%d docked=%d info=%d state=%d radius=%.0f"),
			*Ship.GetName(), Task.Body.Handle, Ship.GetVelocityReferenceBody().Handle,
			Ship.IsOnRails() ? 1 : 0, !Ship.CanOperateAfterDamage() ? 1 : 0, Ship.IsDocked() ? 1 : 0,
			GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Task.Body, Body) ? 1 : 0,
			Ship.GetBodyRelativeState(Task.Body, P, V) ? 1 : 0, P.Size());
		FinishAscent(Ship, Task, ECosmAscentPhase::Failed, TEXT("Lost active ascent vessel or reference frame"));
		return;
	}

	const double RadiusM = P.Size();
	const double AltitudeM = RadiusM - Body.SurfaceRadiusM;
	const double RiseM = RadiusM - Task.PadRadiusM;
	const double ElapsedSec = NowSec - Task.StartTimeSec;
	if (ElapsedSec > 1800.0
		|| (Task.Mode == ECosmAscentGuidanceMode::Vertical && ElapsedSec > 12.0 && RiseM < 2.0))
	{
		FinishAscent(Ship, Task, ECosmAscentPhase::Failed, TEXT("Ascent stalled"));
		return;
	}

	const double SafeAltitudeM = FMath::Max(Body.SafeWarpAltitudeM, Body.AtmosphereTopM + 25000.0);
	FOrbitalElements Elements;
	const bool bElements = CosmKepler::StateToElements(P, V, Body.GM, NowSec, Elements);
	const bool bBound = bElements && Elements.SemiMajorAxisM > 0.0
		&& Elements.Eccentricity >= 0.0 && Elements.Eccentricity < 1.0;
	const double ApoapsisAltM = bBound
		? Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity) - Body.SurfaceRadiusM : 1.0e12;
	const double PeriapsisAltM = bBound
		? Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) - Body.SurfaceRadiusM : -1.0e12;

	const double TargetAltitudeM = Task.TargetAltitudeM > 0.0 ? Task.TargetAltitudeM : DefaultTargetAltitudeM(Body);
	Task.TargetAltitudeM = TargetAltitudeM;
	auto AddModeEvent = [&Task](double EpochSec, ECosmAscentGuidanceMode NewMode, const TCHAR* Why)
	{
		if (Task.ModeEvents.Num() < 32)
		{
			FCosmAscentModeChange Event;
			Event.EpochSec = EpochSec;
			Event.Mode = static_cast<uint8>(NewMode);
			Event.Reason = Why;
			Task.ModeEvents.Add(MoveTemp(Event));
		}
	};

	// Orbit contract shared with the mission scripts: a low-eccentricity bound
	// orbit whose periapsis clears the atmosphere and rails-safe band. While
	// the planner is still circularizing, it waits for its own target orbit so
	// the ascent does not end at the edge of the contract (Pe ~ 125 km, e ~
	// 0.06); the circularization controller converges on a near-circular orbit
	// at the target altitude with a comfortable periapsis margin.
	const bool bContractMet = RiseM > 0.0 && bBound && Elements.Eccentricity < 0.06
		&& PeriapsisAltM > SafeAltitudeM
		&& (Body.SOIRadiusM <= 0.0 || Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity) < Body.SOIRadiusM);
	const bool bPlannerTargetMet = Task.Mode != ECosmAscentGuidanceMode::Circularize
		|| (PeriapsisAltM >= TargetAltitudeM - CircularizePeriapsisToleranceM
			&& Elements.Eccentricity < CircularizeMaxEccentricity);
	if (bContractMet && bPlannerTargetMet)
	{
		Task.bHasFinalOrbit = true;
		Task.FinalPeriapsisAltM = PeriapsisAltM;
		Task.FinalApoapsisAltM = ApoapsisAltM;
		Task.FinalEccentricity = Elements.Eccentricity;
		Task.OrbitAltitudeErrorM = PeriapsisAltM - TargetAltitudeM;
		FinishAscent(Ship, Task, ECosmAscentPhase::Orbit, TEXT("Parking orbit achieved"));
		Ship.ToggleManual();
		return;
	}

	// Automatic staging: the planner consumes a stage until it is spent, then
	// lights the next one. A spent final stage is a hard failure.
	if (Ship.GetCurrentStageFuelKg() < 1.0)
	{
		const int32 Previous = Ship.GetCurrentStage();
		if (Ship.GetStageFuelKgArray().IsValidIndex(Previous + 1)) { Ship.StageVessel(); }
		if (Ship.GetCurrentStage() == Previous || Ship.GetCurrentStageFuelKg() <= 0.0)
		{
			FinishAscent(Ship, Task, ECosmAscentPhase::Failed, TEXT("No fuelled upper stage available"));
		}
		return;
	}

	const FVector Up = P / RadiusM;
	const FVector Tangent = FVector::CrossProduct(Task.PlaneNormal, Up).GetSafeNormal();
	if (Tangent.IsNearlyZero())
	{
		FinishAscent(Ship, Task, ECosmAscentPhase::Failed, TEXT("No usable thrust or orbital track"));
		return;
	}
	// The track's own normal (not the raw moon-orbit normal) is what the
	// vehicle follows; it lets the lateral channel hold the launch plane.
	const FVector Side = FVector::CrossProduct(Up, Tangent).GetSafeNormal();
	const double VerticalSpeedMps = V | Up;
	// Both along-track and cross-track motion support the orbit. From a pad
	// outside the target plane, using only V dot Tangent overestimates the
	// inward acceleration and starts the circularization burn too early.
	const double TangentSpeedMps = (V - Up * VerticalSpeedMps).Size();
	const double GM = Body.GM;
	const double MassKg = FMath::Max(Ship.GetWetMassKg(), 1.0);
	const double FullAccelMps2 = Ship.MaxThrustN / MassKg;
	if (!(FullAccelMps2 > 0.0))
	{
		FinishAscent(Ship, Task, ECosmAscentPhase::Failed, TEXT("No usable thrust or orbital track"));
		return;
	}

	// Environment and load limits (MechJeb-style MaxQ / MaxG throttle envelope).
	const double DensityKgM3 = Body.SampleAir(AltitudeM).DensityKgM3;
	// Dynamic pressure uses air-relative speed: the ground and atmosphere
	// co-rotate, so a rocket parked on the pad has zero airspeed even though
	// its inertial tangential speed is the surface rotation rate.
	const double AirSpeedMps = CosmFlightSurface::AirVelocityMps(Ship, P, V).Size();
	const double DynamicPressurePa = 0.5 * DensityKgM3 * AirSpeedMps * AirSpeedMps;
	const double MaxAccelMps2 = MaxAscentAccelG * G0;

	auto ApplyLoadLimits = [&](double Throttle)
	{
		Throttle = FMath::Clamp(Throttle, 0.0, 1.0);
		if (DynamicPressurePa > MaxAscentDynamicPressurePa && DynamicPressurePa > 0.0 && Throttle > 0.0)
		{
			Throttle = FMath::Min(Throttle, FMath::Pow(MaxAscentDynamicPressurePa / DynamicPressurePa, MaxQThrottleExponent));
		}
		if (Throttle * FullAccelMps2 > MaxAccelMps2 && FullAccelMps2 > 0.0)
		{
			Throttle = FMath::Min(Throttle, MaxAccelMps2 / FullAccelMps2);
		}
		return FMath::Clamp(Throttle, 0.0, 1.0);
	};
	auto WithLateral = [&](const FVector& InPlane, double AccelScaleMps2)
	{
		// Hold the launch plane: damp cross-track position and speed gently.
		const double CrossRangeM = P | Side;
		const double CrossSpeedMps = V | Side;
		const double LateralAccel = FMath::Clamp(-CrossRangeM * 2.0e-5 - CrossSpeedMps * 0.02, -0.6, 0.6);
		const FVector Dir = InPlane + Side * (LateralAccel / FMath::Max(AccelScaleMps2, 1.0));
		return Dir.IsNearlyZero(1.0e-9) ? InPlane.GetSafeNormal() : Dir.GetSafeNormal();
	};

	FVector CommandDir = Up;
	double Throttle = 1.0;
	double PitchDeg = 0.0;

	if (Task.Mode == ECosmAscentGuidanceMode::Vertical)
	{
		// Hold radial until the pad and the densest air are cleared.
		const bool bAtmosphere = Body.AtmosphereTopM > 0.0;
		const double ReleaseRiseM = bAtmosphere ? 500.0 : 150.0;
		const double ReleaseSpeedMps = bAtmosphere ? 50.0 : 25.0;
		CommandDir = Up;
		Throttle = ApplyLoadLimits(1.0);
		Task.Phase = ECosmAscentPhase::Climb;
		if (RiseM >= ReleaseRiseM || VerticalSpeedMps >= ReleaseSpeedMps)
		{
			Task.Mode = ECosmAscentGuidanceMode::GravityTurn;
			Task.ModeStartTimeSec = NowSec;
			AddModeEvent(NowSec, ECosmAscentGuidanceMode::GravityTurn, TEXT("pitch program"));
		}
	}
	else if (Task.Mode == ECosmAscentGuidanceMode::GravityTurn)
	{
		PitchDeg = PitchFromVerticalDeg(RiseM, Body.AtmosphereTopM, TargetAltitudeM);
		const double PitchRad = FMath::DegreesToRadians(PitchDeg);
		CommandDir = WithLateral(Up * FMath::Cos(PitchRad) + Tangent * FMath::Sin(PitchRad), FullAccelMps2);
		Throttle = ApplyLoadLimits(1.0);
		Task.Phase = ECosmAscentPhase::Climb;

		// Apoapsis target reached with the nose nearly horizontal (or the air
		// gone): cut off, coast to apoapsis, then circularize there.
		const bool bNoseFlat = PitchDeg >= 84.0;
		const bool bThinAir = Body.AtmosphereTopM <= 0.0 || AltitudeM >= 0.9 * Body.AtmosphereTopM;
		if (bBound && ApoapsisAltM >= TargetAltitudeM && VerticalSpeedMps > 0.0 && (bNoseFlat || bThinAir))
		{
			Task.Mode = ECosmAscentGuidanceMode::Coast;
			Task.ModeStartTimeSec = NowSec;
			Task.Phase = ECosmAscentPhase::Insertion;
			AddModeEvent(NowSec, ECosmAscentGuidanceMode::Coast, TEXT("apoapsis target reached"));
			CommandDir = Tangent;
			Throttle = 0.0;
			UE_LOG(LogTemp, Display,
				TEXT("CosmAscentDiag: %s cutoff t=%.1f alt=%.1fkm vr=%.0f vt=%.0f apo=%.1fkm pe=%.1fkm pitch=%.1f thr=%.0f%% q=%.1fkPa mass=%.0fkg stage=%d"),
				*Ship.GetName(), NowSec - Task.StartTimeSec, AltitudeM / 1000.0, VerticalSpeedMps, TangentSpeedMps,
				ApoapsisAltM / 1000.0, PeriapsisAltM / 1000.0, PitchDeg, Task.LastThrottle * 100.0,
				DynamicPressurePa / 1000.0, MassKg, Ship.GetCurrentStage());
		}
	}
	else if (Task.Mode == ECosmAscentGuidanceMode::Coast)
	{
		// Burn nothing while the vehicle rises to apoapsis; keep the nose on
		// the horizontal so the circularization burn starts aligned.
		Task.Phase = ECosmAscentPhase::Insertion;
		CommandDir = WithLateral(Tangent, FullAccelMps2);
		Throttle = 0.0;

		const double InwardAccel = GM / (RadiusM * RadiusM) - TangentSpeedMps * TangentSpeedMps / RadiusM;
		const double TimeToApoapsisSec = (InwardAccel > 1.0e-6 && VerticalSpeedMps > 0.0)
			? VerticalSpeedMps / InwardAccel : 0.0;
		// Prograde circularization at apoapsis: estimate the burn time so a
		// long burn on a weak upper stage starts early enough.
		double BurnTimeEstimateSec = 0.0;
		if (bBound)
		{
			const double ApoRadiusM = Body.SurfaceRadiusM + TargetAltitudeM;
			const double CircularSpeedMps = FMath::Sqrt(GM / FMath::Max(ApoRadiusM, 1.0));
			const double ApoapsisSpeedMps = FMath::Sqrt(FMath::Max(0.0, GM * (1.0 - Elements.Eccentricity) / FMath::Max(ApoRadiusM, 1.0)));
			const double DeltaVMps = FMath::Max(0.0, CircularSpeedMps - ApoapsisSpeedMps);
			const double AccelMps2 = FMath::Min(FullAccelMps2, MaxAccelMps2);
			BurnTimeEstimateSec = DeltaVMps / FMath::Max(AccelMps2, 0.1);
		}
		if (VerticalSpeedMps <= 2.0 || TimeToApoapsisSec <= FMath::Max(3.0, 0.5 * BurnTimeEstimateSec))
		{
			Task.Mode = ECosmAscentGuidanceMode::Circularize;
			Task.ModeStartTimeSec = NowSec;
			AddModeEvent(NowSec, ECosmAscentGuidanceMode::Circularize, TEXT("circularization burn"));
			UE_LOG(LogTemp, Display,
				TEXT("CosmAscentDiag: %s circularize t=%.1f alt=%.1fkm vr=%.0f vt=%.0f apo=%.1fkm pe=%.1fkm tApo=%.0fs burn=%.0fs mass=%.0fkg stage=%d"),
				*Ship.GetName(), NowSec - Task.StartTimeSec, AltitudeM / 1000.0, VerticalSpeedMps, TangentSpeedMps,
				ApoapsisAltM / 1000.0, PeriapsisAltM / 1000.0, TimeToApoapsisSec, BurnTimeEstimateSec,
				MassKg, Ship.GetCurrentStage());
		}
	}
	else // Circularize
	{
		Task.Phase = ECosmAscentPhase::Insertion;
		// Feedback-linearized altitude hold plus full tangential acceleration:
		// pitch slightly above the horizon while the orbit is still slow, then
		// flatten to horizontal as periapsis catches up to apoapsis.
		const double AccelAvailMps2 = FMath::Min(FullAccelMps2, MaxAccelMps2);
		const double DesiredClimbMps = FMath::Clamp((TargetAltitudeM - AltitudeM) * 0.02, -60.0, 60.0);
		// Required radial thrust acceleration for dvr/dt = 0.03 * (DesiredClimb - vr).
		const double RadialThrustNeed = (DesiredClimbMps - VerticalSpeedMps) * 0.03
			+ (GM / (RadiusM * RadiusM) - TangentSpeedMps * TangentSpeedMps / RadiusM);
		const double RadialFraction = FMath::Clamp(RadialThrustNeed / FMath::Max(AccelAvailMps2, 0.1), -1.0, 1.0);
		const double TangentFraction = FMath::Sqrt(FMath::Max(0.0, 1.0 - RadialFraction * RadialFraction));
		CommandDir = WithLateral(Up * RadialFraction + Tangent * TangentFraction, FMath::Max(AccelAvailMps2, 0.1));
		Throttle = FullAccelMps2 > 0.0 ? FMath::Clamp(AccelAvailMps2 / FullAccelMps2, 0.0, 1.0) : 0.0;

		// Close enough to the target orbit: stop burning. The orbit contract at
		// the top of the next tick completes the ascent as Orbit.
		if (bBound && PeriapsisAltM >= TargetAltitudeM - CircularizePeriapsisToleranceM
			&& Elements.Eccentricity < CircularizeMaxEccentricity)
		{
			Throttle = 0.0;
			CommandDir = Tangent;
		}
	}

	Task.LastThrottle = Throttle;
	if (DynamicPressurePa >= Task.MaxDynamicPressurePa)
	{
		Task.MaxDynamicPressurePa = DynamicPressurePa;
		Task.MaxDynamicPressureTimeSec = NowSec;
	}
	const double CurrentG = FullAccelMps2 * Throttle / G0;
	if (CurrentG >= Task.MaxAccelerationG)
	{
		Task.MaxAccelerationG = CurrentG;
		Task.MaxAccelerationTimeSec = NowSec;
	}
	const double AoADeg = FMath::Abs(Ship.IsOnRails() ? 0.0 : Ship.LastAero.AngleOfAttackDeg);
	const double QAlpha = DynamicPressurePa * AoADeg;
	if (AoADeg >= Task.MaxAngleOfAttackDeg)
	{
		Task.MaxAngleOfAttackDeg = AoADeg;
		Task.MaxAngleOfAttackTimeSec = NowSec;
	}
	if (QAlpha >= Task.MaxQAlphaPaDeg)
	{
		Task.MaxQAlphaPaDeg = QAlpha;
		Task.MaxQAlphaTimeSec = NowSec;
	}

	// Scalar loss decomposition along the flight path (definitions on FCosmAscentTask).
	{
		const double LossDt = FMath::Clamp(NowSec - Task.LastLossTimeSec, 0.0, 5.0);
		if (Task.LastLossTimeSec > 0.0 && LossDt > 0.0)
		{
			const FVector UpDir = P / RadiusM;
			const double SpeedMps = V.Size();
			const double SinFlightPath = SpeedMps > 10.0
				? FMath::Clamp((V | UpDir) / SpeedMps, -1.0, 1.0) : 1.0;
			const double ThrustAccel = FullAccelMps2 * FMath::Clamp(Throttle, 0.0, 1.0);
			const FVector VelocityDir = SpeedMps > 10.0 ? V / SpeedMps : UpDir;
			const double CosAlpha = FMath::Clamp(CommandDir.GetSafeNormal() | VelocityDir, -1.0, 1.0);
			const double DragAccel = Ship.IsOnRails() ? 0.0 : FMath::Max(0.0, Ship.LastAero.DragN) / MassKg;
			Task.IdealDeltaVMps += ThrustAccel * LossDt;
			Task.GravityLossMps += (GM / (RadiusM * RadiusM)) * SinFlightPath * LossDt;
			Task.DragLossMps += DragAccel * LossDt;
			Task.SteeringLossMps += ThrustAccel * (1.0 - CosAlpha) * LossDt;
		}
		Task.LastLossTimeSec = NowSec;
	}

	// Flown ascent profile, sampled once per simulated second (bounded for checkpoints).
	if ((Task.AltitudeProfile.IsEmpty() || ElapsedSec - Task.LastProfileSampleSec >= 1.0)
		&& Task.AltitudeProfile.Num() < 2048)
	{
		Task.AltitudeProfile.Add(FVector2D(ElapsedSec, AltitudeM));
		Task.SpeedProfile.Add(FVector2D(ElapsedSec, V.Size()));
		Task.LastProfileSampleSec = ElapsedSec;
	}

	// Periodic telemetry line so an ascent can be reconstructed from the log.
	if (NowSec - Task.LastTelemetryTimeSec >= 10.0)
	{
		Task.LastTelemetryTimeSec = NowSec;
		UE_LOG(LogTemp, Display,
			TEXT("CosmAscentDiag: %s t=%.0fs mode=%d phase=%d stage=%d alt=%.1fkm vr=%.0f vt=%.0f pitch=%.1f thr=%.0f%% q=%.1fkPa apo=%.1fkm pe=%.1fkm mass=%.0fkg fuel=%.0fkg"),
			*Ship.GetName(), ElapsedSec, static_cast<int32>(Task.Mode), static_cast<int32>(Task.Phase),
			Ship.GetCurrentStage(), AltitudeM / 1000.0, VerticalSpeedMps, TangentSpeedMps, PitchDeg,
			Task.LastThrottle * 100.0, DynamicPressurePa / 1000.0, ApoapsisAltM / 1000.0, PeriapsisAltM / 1000.0,
			MassKg, Ship.GetCurrentStageFuelKg());
	}

	if (Ship.GetSasMode() != ECosmVesselSasMode::Node) { Ship.SetSasMode(int32(ECosmVesselSasMode::Node)); }
	Ship.SetAutomationCommand({CommandDir, 0.0f, Throttle, FVector::ZeroVector});
}
