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
	// Aim for the largest satellite's orbital plane to reduce later transfer costs.
	// A planet without moons (or a polar launch) falls back to a local eastward track.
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
	Ship.StopRcs();
	Ship.SetSasMode(int32(ECosmVesselSasMode::Node));
	Ship.SetAutomationCommand({P.GetSafeNormal(), 1.0f});
	if (WarpVessel.Get() == &Ship) { GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->SetWarpIndex(0); }
	RefreshWarpCap();
	return true;
}

void UCosmFlightControlSubsystem::FinishAscent(AVessel& Ship, FCosmAscentTask& Task, ECosmAscentPhase Phase, const TCHAR* Reason)
{
	Task.Phase = Phase;
	Task.Reason = Reason;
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
	const double RiseM = RadiusM - Task.PadRadiusM;
	if (NowSec - Task.StartTimeSec > 1800.0 || (NowSec - Task.StartTimeSec > 12.0 && RiseM < 2.0))
	{
		FinishAscent(Ship, Task, ECosmAscentPhase::Failed, TEXT("Ascent stalled"));
		return;
	}
	const double SafeAltitudeM = FMath::Max(Body.SafeWarpAltitudeM, Body.AtmosphereTopM + 25000.0);
	FOrbitalElements Elements;
	if (RiseM > 0.0 && CosmKepler::StateToElements(P, V, Body.GM, Ship.GetStateUniverseTimeSec(), Elements)
		&& Elements.SemiMajorAxisM > 0.0 && Elements.Eccentricity < 0.06
		&& Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) > Body.SurfaceRadiusM + SafeAltitudeM
		&& (Body.SOIRadiusM <= 0.0 || Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity) < Body.SOIRadiusM))
	{
		FinishAscent(Ship, Task, ECosmAscentPhase::Orbit, TEXT("Parking orbit achieved"));
		Ship.ToggleManual();
		return;
	}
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
	const double AvailableAccel = Ship.MaxThrustN / FMath::Max(Ship.GetWetMassKg(), 1.0);
	if (AvailableAccel <= 0.0 || Tangent.IsNearlyZero())
	{
		FinishAscent(Ship, Task, ECosmAscentPhase::Failed, TEXT("No usable thrust or orbital track"));
		return;
	}
	if (Ship.GetSasMode() != ECosmVesselSasMode::Node) { Ship.SetSasMode(int32(ECosmVesselSasMode::Node)); }
	const double TurnHeightM = FMath::Clamp(Body.AtmosphereTopM * 0.42, 5000.0, 42000.0);
	// Hold the end of the turn through booster burnout on a staged launch.
	// A single-stage craft must start insertion on its launch engine.
	const bool bHasUpperStage = Ship.GetStageFuelKgArray().IsValidIndex(Ship.GetCurrentStage() + 1);
	if (Task.Phase == ECosmAscentPhase::Climb && Ship.GetCurrentStage() == 0
		&& (RiseM < TurnHeightM + 1500.0 || (bHasUpperStage && RiseM < SafeAltitudeM)))
	{
		const double PitchRad = FMath::DegreesToRadians(52.0 * FMath::Clamp((RiseM - 1500.0) / TurnHeightM, 0.0, 1.0));
		Ship.SetAutomationCommand({Up * FMath::Cos(PitchRad) + Tangent * FMath::Sin(PitchRad), 1.0f});
		return;
	}
	Task.Phase = ECosmAscentPhase::Insertion;
	const FVector CrossTrack = FVector::CrossProduct(Up, Tangent);
	const double TargetAltitudeM = FMath::Max(Body.AtmosphereTopM + 105000.0, SafeAltitudeM + 10000.0);
	const double AltitudeM = RadiusM - Body.SurfaceRadiusM;
	const double TangentTargetMps = FMath::Sqrt(FMath::Max(0.0, Body.GM / RadiusM - FMath::Square(V | CrossTrack)));
	// A critically damped climb controller plus gravity minus the existing centrifugal acceleration.
	constexpr double ResponsePerSec = 0.012;
	const double RadialAccel = (FMath::Square(TangentTargetMps) - FMath::Square(V | Tangent)) / RadiusM
		+ FMath::Square(ResponsePerSec) * (TargetAltitudeM - AltitudeM) - 2.0 * ResponsePerSec * (V | Up);
	const double TangentAccel = FMath::Clamp((TangentTargetMps - (V | Tangent)) / 12.0, -AvailableAccel, AvailableAccel);
	const double CrossAccel = FMath::Clamp(-(P | Task.PlaneNormal) * 0.00005 - (V | CrossTrack) * 0.016, -2.5, 2.5);
	const FVector Command = RadialAccel * Up + TangentAccel * Tangent + CrossAccel * CrossTrack;
	const double Throttle = FMath::Clamp(Command.Size() / AvailableAccel, 0.0, 1.0);
	Ship.SetAutomationCommand({Command.GetSafeNormal(), float(FMath::Clamp(4.0 * (Throttle - Ship.GetThrottle()), -1.0, 1.0))});
}
