#include "CosmFlightControlSubsystem.h"

#include "CosmCareerSubsystem.h"
#include "CosmCommandAuthority.h"
#include "HAL/IConsoleManager.h"
#include "CosmFlightSurface.h"
#include "CosmOrbitOperation.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmBodyRotation.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

namespace
{
	/** Per-second descent telemetry, off by default (cosm.LandingTrace=1). */
	static TAutoConsoleVariable<int32> CVarLandingTrace(
		TEXT("cosm.LandingTrace"), 0,
		TEXT("Log fuel/height/alignment once per simulated second while a landing runs."),
		ECVF_Default);

	constexpr double LandingRadiusM = 15.0;

	double AvailableAcceleration(const AVessel& Ship)
	{
		return Ship.GetCurrentStageFuelKg() > 0.0 ? Ship.MaxThrustN / Ship.GetWetMassKg() : 0.0;
	}
}

bool UCosmFlightControlSubsystem::StartDeorbit(AVessel& Ship, FString& Result)
{
	if (!CosmCommandAuthority::CanCommand(Ship)) { Result = TEXT("No command link"); return false; }
	FCosmBodyHandle Parent;
	FOrbitalElements Orbit;
	FCosmBodyInfo Body;
	if (Ship.IsDocked() || !Ship.CanOperateAfterDamage() || !Ship.GetOrbitElements(Orbit, Parent)
		|| !GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Parent, Body)
		|| Body.AtmosphereTopM <= 0.0 || Orbit.SemiMajorAxisM <= 0.0
		|| Orbit.SemiMajorAxisM * (1.0 - Orbit.Eccentricity) <= Body.SurfaceRadiusM + Body.AtmosphereTopM)
	{
		Result = TEXT("Deorbit requires an intact, undocked ship in a bound orbit above the atmosphere");
		return false;
	}
	auto& State = EditState(&Ship);
	if (State.OwnsFlightControls() || State.ActiveManeuverNode.bValid || Ship.GetCurrentStageFuelKg() <= 0.0)
	{
		Result = TEXT("Clear the flight plan and select a fuelled stage");
		return false;
	}
	const double EntryPeriapsisM = 0.35 * Body.AtmosphereTopM;
	if (!QueueOrbitOperation(Ship, ECosmOrbitOperation::SetPeriapsis, EntryPeriapsisM, Result)) { return false; }
	double BurnSec = 0.0;
	if (!BeginNodeBurn(Ship, State.ActiveManeuverNode, true, true, {}, BurnSec, Result))
	{
		State.ActiveManeuverNode = {};
		return false;
	}
	RefreshWarpCap();
	Result = FString::Printf(TEXT("Deorbit burn %.1f s to Pe %.1f km. Monitor heating and arm landing during descent."),
		BurnSec, EntryPeriapsisM / 1000.0);
	return true;
}

bool UCosmFlightControlSubsystem::RecoverFlight(AVessel& Ship, FString& Result)
{
	auto* Career = GetWorld()->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
	if (!Career || !Career->IsEnabled()) { Result = TEXT("Crew and sample recovery requires a career"); return false; }
	FCosmBodyInfo Body;
	if (!GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Ship.GetVelocityReferenceBody(), Body)
		|| Body.Name != TEXT("Foundry-1") || !CosmFlightSurface::CanRecover(Ship) || ReadState(&Ship).OwnsFlightControls())
	{
		Result = TEXT("Recovery requires a safe landing on Foundry-1 with flight guidance stopped");
		return false;
	}
	if (!Career->RecoverFlight(Ship))
	{
		Result = TEXT("No recoverable crew or samples, or no room at the base");
		return false;
	}
	Result = TEXT("Recovery complete. The ship remains at the landing site.");
	return true;
}

void UCosmFlightControlSubsystem::FinishLanding(AVessel& Ship, FCosmLandingTask& Task, ECosmLandingPhase Phase, const TCHAR* Reason)
{
	Ship.OnTerrainContact.RemoveAll(this);
	Task.Phase = Phase;
	Task.Reason = Reason;
	Ship.SetAutomationCommand({});
	Ship.CutThrottle();
	Ship.SetSasNodeTarget(FVector::ZeroVector, false);
	Ship.SetSasMode(int32(ECosmVesselSasMode::Stability));
}

void UCosmFlightControlSubsystem::OnLandingContact(AVessel& Ship, FCosmBodyHandle Body, const FVector& SiteRelM, const FVector& IncomingRelMps)
{
	auto* State = States.Find(&Ship);
	if (!State || !State->Landing || !State->Landing->IsRunning() || State->Landing->Body != Body) { return; }
	auto& Task = *State->Landing;
	const FVector Up = SiteRelM.GetSafeNormal();
	const double Arc = FMath::Atan2(FVector::CrossProduct(Up, Task.TargetDirection).Size(), Up | Task.TargetDirection);
	Task.MissDistanceM = SiteRelM.Size() * Arc;
	// Touchdown is judged against the surface: a co-rotating ground is not a
	// horizontal impact even though the inertial velocity is large. The stored
	// contact velocity stays the raw reported one so callers can compare it with
	// the terrain integrator's own number.
	const FVector OmegaRad = Ship.GetBodyAngularVelocityRadPerSec();
	const FVector ContactIncoming = OmegaRad.SizeSquared() > 0.0
		? IncomingRelMps - FVector::CrossProduct(OmegaRad, SiteRelM)
		: IncomingRelMps;
	Task.ContactVelocityMps = IncomingRelMps;
	const double Vertical = Up | ContactIncoming;
	const double Horizontal = (ContactIncoming - Up * Vertical).Size();
	const bool bSoft = Task.MissDistanceM <= LandingRadiusM && CosmFlightSurface::IsSoftContact(Up, ContactIncoming) && !Ship.HasImpactDamage();
	FCosmBodyInfo Info;
	GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Body, Info);
	UE_LOG(LogTemp, Display, TEXT("CosmLanding: %s on %s miss=%.2f m vertical=%.2f m/s horizontal=%.2f m/s"),
		*Ship.GetName(), *Info.Name.ToString(), Task.MissDistanceM, Vertical, Horizontal);
	FinishLanding(Ship, Task, bSoft ? ECosmLandingPhase::Landed : ECosmLandingPhase::Failed,
		bSoft ? TEXT("Touchdown") : TEXT("Contact outside landing tolerances"));
}

bool UCosmFlightControlSubsystem::StartLanding(AVessel& Ship, const FVector& TargetDirection, FString& Error)
{
	if (!CosmCommandAuthority::CanCommand(Ship)) { Error = TEXT("No command link"); return false; }
	if (!Ship.CanOperateAfterDamage() || Ship.IsDocked()) { Error = TEXT("Select a controllable, undocked vessel"); return false; }
	const auto& State = ReadState(&Ship);
	if (State.HasGuidanceTask() || State.HasRunningScript() || State.bNodeBurnActive || State.bAutoTransferActive
		|| State.bWarpToTargetActive || State.ActiveManeuverNode.bValid || State.bMissionMoonEnroute || State.bMissionReturnEnroute)
	{
		Error = TEXT("Finish or clear the current flight program before landing");
		return false;
	}
	FCosmLandingTask Task;
	Task.Body = Ship.GetVelocityReferenceBody();
	Task.TargetDirection = TargetDirection;
	Task.BodyFixedTargetDirection = TargetDirection;
	auto* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	const auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Task.Body);
	FCosmBodyInfo Body;
	FVector P, V;
	if (!TargetDirection.IsNormalized() || TargetDirection.ContainsNaN() || !Planet || !Orbit->GetBodyInfo(Task.Body, Body)
		|| !Body.bHasSurface || Body.SurfaceRadiusM < 1.0 || Body.GM <= 0.0 || !Ship.GetBodyRelativeState(Task.Body, P, V))
	{
		Error = TEXT("Select a site on the present surface body");
		return false;
	}
	const double Accel = AvailableAcceleration(Ship);
	const double Gravity = Body.GM / FMath::Square(Body.SurfaceRadiusM);
	if (Accel <= Gravity * 1.05) { Error = TEXT("Current fueled stage needs a surface TWR above 1.05"); return false; }
	if (Ship.IsRestingOnGround(Body)) { Error = TEXT("Vessel is already on the ground"); return false; }
	const double Epoch = Ship.GetStateUniverseTimeSec();
	// The caller hands over a direction in universe axes; store it body-fixed so
	// the guidance can follow the terrain as the body turns. The capture epoch
	// matters: rotating by the current quaternion alone would rotate twice.
	if (Ship.GetBodyAngularVelocityRadPerSec().SizeSquared() > 0.0)
	{
		Task.BodyFixedTargetDirection = FCosmBodyRotation::Evaluate(
			Body.RotationPeriodSec, Body.AxialTiltDeg, Epoch).Inverse()
			.RotateVector(TargetDirection);
	}
	FCosmSurfaceSample Site;
	if (!CosmFlightSurface::SampleContact(*Planet, Task.Body, Epoch, TargetDirection * Body.SurfaceRadiusM, Site))
	{
		Error = TEXT("Landing site terrain unavailable");
		return false;
	}
	Task.SiteRadiusM = Site.DatumRadiusM + Site.GetSurfaceHeightM();
	Task.bBrakingFromOrbit = FVector::VectorPlaneProject(V, P.GetSafeNormal()).SizeSquared() > FMath::Square(80.0);
	FOrbitalElements E;
	if (CosmKepler::StateToElements(P, V, Body.GM, Epoch, E) && E.SemiMajorAxisM > 0.0
		&& E.SemiMajorAxisM * (1.0 - E.Eccentricity) > Body.SurfaceRadiusM + FMath::Max(Body.AtmosphereTopM, 10000.0))
	{
		const FVector Normal = FVector::CrossProduct(P, V).GetSafeNormal();
		const double LeadRad = FMath::Clamp((V.SizeSquared() / (2.0 * Accel * 0.65) + 5.0 * V.Size()) / P.Size(), 0.001, 1.0);
		const FVector StartDirection = FQuat(Normal, -LeadRad).RotateVector(TargetDirection);
		if (FMath::Abs(Normal | TargetDirection) > 0.15 || !CosmKepler::NextDirectionTime(E, Body.GM, StartDirection, Epoch, Task.ApproachTimeSec))
		{
			Error = TEXT("Site is outside this ground track; adjust orbital inclination first");
			return false;
		}
		Task.Phase = ECosmLandingPhase::Coast;
	}
	else if ((P.GetSafeNormal() | TargetDirection) < 0.85)
	{
		Error = TEXT("Site is beyond powered approach range on this descent");
		return false;
	}
	Ship.CutThrottle();
	Ship.StopRcs();
	EditState(&Ship).Ascent.Reset();
	auto& Stored = EditState(&Ship).Landing;
	Stored = MoveTemp(Task);
	Ship.OnTerrainContact.AddUObject(this, &ThisClass::OnLandingContact);
	AdvanceLanding(Ship, *Stored, Epoch);
	if (Stored->Phase == ECosmLandingPhase::Coast && WarpVessel.Get() == &Ship)
	{
		GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(UCosmTimeSubsystem::GetWarpRates().Num() - 1);
	}
	RefreshWarpCap();
	return true;
}

void UCosmFlightControlSubsystem::CancelLanding(AVessel& Ship)
{
	auto* State = States.Find(&Ship);
	if (State && State->Landing && State->Landing->IsRunning())
	{
		FinishLanding(Ship, *State->Landing, ECosmLandingPhase::Cancelled, TEXT("Manual control"));
		if (WarpVessel.Get() == &Ship) { GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(0); }
		RefreshWarpCap();
	}
}

void UCosmFlightControlSubsystem::AdvanceLanding(AVessel& Ship, FCosmLandingTask& Task, double NowSec)
{
	if (Task.Body != Ship.GetVelocityReferenceBody()) { FinishLanding(Ship, Task, ECosmLandingPhase::Failed, TEXT("Reference body changed")); return; }
	if (Task.Phase == ECosmLandingPhase::Coast)
	{
		if (NowSec < Task.ApproachTimeSec) { return; }
		Task.Phase = ECosmLandingPhase::Approach;
		if (WarpVessel.Get() == &Ship) { GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(0); }
	}
	if (Ship.IsOnRails()) { Ship.ToggleManual(); }
	const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Task.Body);
	FCosmBodyInfo Body;
	FVector P, V;
	FCosmSurfaceSample Surface;
	const double Epoch = Ship.GetStateUniverseTimeSec();
	if (!Planet || !GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfoAtTime(Task.Body, Epoch, Body)
		|| !Ship.GetBodyRelativeState(Task.Body, P, V) || !CosmFlightSurface::SampleContact(*Planet, Task.Body, Epoch, P, Surface))
	{
		FinishLanding(Ship, Task, ECosmLandingPhase::Failed, TEXT("Surface unavailable"));
		return;
	}
	const FVector Up = P.GetSafeNormal();
	// A site on a spinning body moves: re-derive the live direction from the
	// body-fixed one before anything compares the ship against it.
	const FVector OmegaRad = Ship.GetBodyAngularVelocityRadPerSec();
	if (OmegaRad.SizeSquared() > 0.0)
	{
		Task.TargetDirection = FCosmBodyRotation::Evaluate(
			Body.RotationPeriodSec, Body.AxialTiltDeg, Epoch)
			.RotateVector(Task.BodyFixedTargetDirection);
	}
	const double GroundRadius = Surface.DatumRadiusM + Surface.GetSurfaceHeightM();
	const double Height = P.Size() - GroundRadius - Ship.GetGroundContactReachM();
	const double Arc = FMath::Atan2(FVector::CrossProduct(Up, Task.TargetDirection).Size(), Up | Task.TargetDirection);
	const double Distance = GroundRadius * Arc;
	// Land relative to the ground, not relative to the universe. On a spinning
	// body the ground itself moves at omega x r, so a vessel that zeroes its
	// body-relative velocity still arrives at the surface sideways. The control
	// law therefore works on the surface-relative velocity; the effective spin is
	// the vessel's, which is zero while the planet-rotation switch is off.
	const FVector SpinRad = Ship.GetBodyAngularVelocityRadPerSec();
	const FVector SurfaceV = SpinRad.SizeSquared() > 0.0
		? V - FVector::CrossProduct(SpinRad, P) : V;
	const double Vertical = Up | SurfaceV;
	const FVector Horizontal = SurfaceV - Vertical * Up;
	Ship.SetGroundContact(Task.Body, GroundRadius, Ship.GetGroundContactClearanceM());
	const double Accel = AvailableAcceleration(Ship);
	const double Gravity = Body.GM / P.SizeSquared();
	if (Accel <= Gravity)
	{
		// Diagnostic: distinguish "out of propellant" from "TWR below 1" so a
		// failed landing says which one it was.
		UE_LOG(LogTemp, Warning,
			TEXT("CosmLanding: insufficient thrust - stage fuel %.1f kg, thrust %.0f N, mass %.0f kg, accel %.2f vs gravity %.2f m/s^2"),
			Ship.GetCurrentStageFuelKg(), Ship.MaxThrustN, Ship.GetWetMassKg(), Accel, Gravity);
		FinishLanding(Ship, Task, ECosmLandingPhase::Failed, TEXT("Insufficient fueled thrust for landing"));
		return;
	}
	if (CVarLandingTrace.GetValueOnGameThread() != 0)
	{
		// One line per simulated second: enough to see which phase eats the tank
		// without flooding the log of a multi-minute descent.
		static double NextTraceSec = 0.0;
		if (NowSec >= NextTraceSec)
		{
			NextTraceSec = NowSec + 1.0;
			UE_LOG(LogTemp, Warning,
				TEXT("CosmLandingTrace: phase=%d h=%.0f dist=%.0f v=%.1f fuel=%.0f align=%.2f thr=%.2f brake=%d"),
				static_cast<int32>(Task.Phase), Height, Distance, Vertical,
				Ship.GetCurrentStageFuelKg(), Ship.GetPhysicsUpVector() | Up,
				Ship.GetThrottle(), Task.bBrakingFromOrbit ? 1 : 0);
		}
	}
	if (Ship.GetSasMode() != ECosmVesselSasMode::Node) { Ship.SetSasMode(int32(ECosmVesselSasMode::Node)); }
	if (Task.bBrakingFromOrbit && Horizontal.SizeSquared() <= FMath::Square(12.0)) { Task.bBrakingFromOrbit = false; }
	if (Task.bBrakingFromOrbit && Height > 250.0)
	{
		// At orbital speed the first burn removes horizontal motion. Reserve vertical authority as
		// the orbit stops supporting the vehicle, before handing over to the near-ground controller.
		const double Lift = FMath::Clamp(Gravity - Horizontal.SizeSquared() / P.Size() + (-8.0 - Vertical) * 0.65, 0.0, Accel * 0.9);
		const double Brake = 0.78 * FMath::Sqrt(FMath::Max(0.0, Accel * Accel - Lift * Lift));
		const FVector Command = Lift * Up - Horizontal.GetSafeNormal() * Brake;
		const FVector Direction = Command.GetSafeNormal();
		const double Alignment = Ship.GetPhysicsUpVector() | Direction;
		// Same lesson as the terminal descent: a binary "aligned enough or cut the
		// engine" gate turns a slow slew into extra orbital velocity that the
		// later burn has to pay for. Scale the penalty instead of zeroing thrust.
		const double EffectiveAlign = FMath::Max(Alignment, 0.6);
		const double BrakeThrottle = FMath::Clamp(Command.Size() / (Accel * EffectiveAlign), 0.0, 1.0);
		Ship.SetAutomationCommand({Direction, 0.0f, BrakeThrottle, FVector::UpVector});
		return;
	}
	// Keep enough height to brake and translate before committing to the final descent.
	const double AltitudeFloor = FMath::Max(0.0, Task.SiteRadiusM - GroundRadius) + FMath::Min(Distance * 0.5, GroundRadius * 0.02);
	const double DescentHeight = FMath::Max(0.0, Height - AltitudeFloor);
	const double BrakingAccel = FMath::Min(0.12 * (Accel - Gravity), Gravity * 0.5);
	const double DesiredDown = FMath::Min3(FMath::Sqrt(2.0 * BrakingAccel * DescentHeight),
		0.35 + DescentHeight * 0.12, 85.0);
	const double DesiredVertical = Height < AltitudeFloor && Distance > LandingRadiusM
		? FMath::Min((AltitudeFloor - Height) * 0.35, 40.0) : -FMath::Max(DesiredDown, 0.35);
	const FVector TowardSite = FVector::VectorPlaneProject(Task.TargetDirection * GroundRadius, Up).GetSafeNormal();
	const double HorizontalBudget = FMath::Min(0.65 * FMath::Sqrt(FMath::Max(0.0, Accel * Accel - Gravity * Gravity)),
		FMath::Max(1.0, Gravity * 0.55));
	const double CruiseSpeed = FMath::Min(0.35 * Distance, FMath::Sqrt(HorizontalBudget * Distance));
	const FVector DesiredHorizontalAccel = ((TowardSite * CruiseSpeed - Horizontal) * 0.8).GetClampedToMaxSize(HorizontalBudget);
	const double Mass = Ship.GetWetMassKg();
	const FVector Aero = Ship.SampleAeroAcceleration(Body, P.Size() - Body.SurfaceRadiusM,
		CosmFlightSurface::AirVelocityMps(Ship, P, V), Mass);
	const double LiftAccel = Gravity - Horizontal.SizeSquared() / P.Size() + (DesiredVertical - Vertical) * 0.9;
	// Keep room for attitude slew. During descent the engines can coast; directing them into the ground
	// to acquire the desired down-speed leaves no time to turn the vehicle upright for the flare.
	const double VerticalLift = FMath::Clamp(LiftAccel - (Aero | Up), Gravity * 0.08, Accel);
	const FVector Side = (DesiredHorizontalAccel - FVector::VectorPlaneProject(Aero, Up)).GetClampedToMaxSize(VerticalLift * 0.65);
	const FVector Command = Up * VerticalLift + Side;
	const FVector Direction = Command.GetSafeNormal(UE_SMALL_NUMBER, Up);
	const double NoseUp = Ship.GetPhysicsUpVector() | Up;
	// Thrust must not be cut just because the stack is still slewing. The old
	// "NoseUp > 0.25 else 0" gate let a slow-tracking vessel free-fall during the
	// attitude transient and then spend the whole tank on the recovery burn.
	// Keep delivering the demanded vertical component with a bounded penalty for
	// misalignment instead of dropping to zero throttle.
	const double EffectiveAlignment = FMath::Max(NoseUp, 0.35);
	// Deliver the full command magnitude, not only its vertical part: when
	// the craft is tilted for lateral correction, dividing by VerticalLift
	// alone loses a cos(tilt) factor of vertical thrust and hardens touchdown.
	const double Throttle = FMath::Clamp(Command.Size() / (Accel * EffectiveAlignment), 0.0, 1.0);
	Ship.SetSasNodeTarget(Direction, true);
	Ship.SetAutomationCommand({Direction, 0.0f, Throttle, FVector::UpVector});
}
