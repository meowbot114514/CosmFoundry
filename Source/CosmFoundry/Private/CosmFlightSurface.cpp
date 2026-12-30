#include "CosmFlightSurface.h"

#include "CosmOrbitSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmVabHangar.h"
#include "EngineUtils.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

FVector CosmFlightSurface::AirVelocityMps(const AVessel& Ship, const FVector& P, const FVector& V)
{
	static const IConsoleVariable* Corotation = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.SurfaceCorotation"));
	return Corotation && !Corotation->GetInt() ? V : V - FVector::CrossProduct(Ship.GetBodyAngularVelocityRadPerSec(), P);
}

bool CosmFlightSurface::IsSoftContact(const FVector& RadialUp, const FVector& IncomingRelMps)
{
	constexpr double SoftContactMps = 1.5;
	if (RadialUp.ContainsNaN() || !RadialUp.IsNormalized() || IncomingRelMps.ContainsNaN()) { return false; }
	const double Vertical = RadialUp | IncomingRelMps;
	return FMath::Abs(Vertical) <= SoftContactMps
		&& (IncomingRelMps - Vertical * RadialUp).SizeSquared() <= FMath::Square(SoftContactMps);
}

bool CosmFlightSurface::CanRecover(const AVessel& Ship)
{
	const UWorld* World = Ship.GetWorld();
	const auto* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	FCosmBodyInfo Body;
	if (!Orbit || Ship.HasImpactDamage() || Ship.IsOnRails()
		|| !Orbit->GetBodyInfoAtTime(Ship.GetVelocityReferenceBody(), Ship.GetStateUniverseTimeSec(), Body)
		|| !Ship.IsRestingOnGround(Body)) { return false; }
	const auto& Incoming = Ship.GetLastSurfaceContactMps();
	if (!Incoming) { return Ship.IsLandedSleeping(); }
	return IsSoftContact((Ship.GetUniversePosMeters() - Body.UniPosM).GetSafeNormal(), *Incoming);
}

bool CosmFlightSurface::SampleFloor(const ACosmPlanetActor& Planet, FCosmBodyHandle Body, double EpochSec,
	const FVector& RelativeM, FCosmSurfaceSample& Out, FVector* OutNormal)
{
	if (!Planet.SampleSurface(Body, EpochSec, RelativeM, Out)) { return false; }
	if (Planet.GetWorld())
	{
		for (TActorIterator<ACosmVabHangar> It(Planet.GetWorld()); It; ++It)
		{
			double DeckRadiusM;
			FVector DeckNormal;
			if (It->PadRadiusAt(Body, Out.BodyToInertial, Out.GetRadialUp(), DeckRadiusM, &DeckNormal))
			{
				if (!Out.DeckHeightM || DeckRadiusM - Out.DatumRadiusM > *Out.DeckHeightM)
				{
					Out.DeckHeightM = DeckRadiusM - Out.DatumRadiusM;
					if (OutNormal) { *OutNormal = DeckNormal; }
				}
			}
			if (It->RunwayRadiusAt(Body, Out.BodyToInertial, Out.GetRadialUp(), DeckRadiusM, &DeckNormal))
			{
				if (!Out.DeckHeightM || DeckRadiusM - Out.DatumRadiusM > *Out.DeckHeightM)
				{
					Out.DeckHeightM = DeckRadiusM - Out.DatumRadiusM;
					if (OutNormal) { *OutNormal = DeckNormal; }
				}
			}
		}
	}
	if (OutNormal && (!Out.DeckHeightM || *Out.DeckHeightM < Out.GetNaturalHeightM()))
	{
		*OutNormal = Planet.NaturalNormal(Out);
	}
	return true;
}

bool CosmFlightSurface::SampleContact(const ACosmPlanetActor& Planet, FCosmBodyHandle Body, double EpochSec,
	const FVector& RelativeM, FCosmSurfaceSample& Out)
{
	return SampleFloor(Planet, Body, EpochSec, RelativeM, Out);
}

static bool SampleRisk(const ACosmPlanetActor& Planet, FCosmBodyHandle Body, double EpochSec,
	const FVector& RelativeM, FCosmSurfaceSample& Out)
{
	if (!CosmFlightSurface::SampleFloor(Planet, Body, EpochSec, RelativeM, Out)) { return false; }
	if (RelativeM.Size() - Out.DatumRadiusM < 5000.0)
	{
		// Build the legacy guard in body axes so the ring turns with the terrain.
		const FVector Up = Out.BodyFixedDir;
		const FVector Ref = FMath::Abs(Up.Z) > 0.9 ? FVector::ForwardVector : FVector::UpVector;
		const FVector T1 = FVector::CrossProduct(Up, Ref).GetSafeNormal();
		const FVector T2 = FVector::CrossProduct(Up, T1);
		for (int32 I = 0; I < 8; ++I)
		{
			const double Angle = UE_DOUBLE_TWO_PI * I / 8.0;
			const FVector Direction = (Up + (T1 * FMath::Cos(Angle) + T2 * FMath::Sin(Angle)) * 0.00006).GetSafeNormal();
			Out.ClearanceGuardM = FMath::Max(Out.GetSurfaceHeightM(), Planet.GetHeightAtDirMeters(Direction));
		}
	}
	return true;
}

bool CosmFlightSurface::PredictCoast(const AVessel& Ship, FCoastContact& Out, FString& Error)
{
	const double StartSec = Ship.GetStateUniverseTimeSec();
	const auto* Orbit = Ship.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	const FCosmBodyHandle Body = Ship.GetVelocityReferenceBody();
	const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(Ship.GetWorld(), Body);
	FCosmBodyInfo Info;
	FVector Position, Velocity;
	if (!Planet || !Orbit->GetBodyInfoAtTime(Body, StartSec, Info) || !Info.bHasSurface || Info.GM <= 0.0
		|| !Ship.GetBodyRelativeState(Body, Position, Velocity))
	{
		Error = TEXT("No surface for this reference body");
		return false;
	}
	const double Mass = Ship.GetWetMassKg();
	auto Acceleration = [&](const FVector& P, const FVector& V)
	{
		const double R = FMath::Max(P.Size(), 1.0);
		// Air co-rotates with the surface exactly as in IntegrateManualFlight;
		// without this the forecast sees the planet's spin as extra airspeed.
		const FVector AirVel = AirVelocityMps(Ship, P, V);
		return -P * (Info.GM / (R * R * R)) + Ship.SampleAeroAcceleration(Info, R - Info.SurfaceRadiusM, AirVel, Mass);
	};
	auto MeasureClearance = [&](const FVector& P, double Time, double& HeightM)
	{
		FCosmSurfaceSample Sample;
		if (P.ContainsNaN() || !SampleRisk(*Planet, Body, Time, P, Sample))
		{
			Error = TEXT("Terrain unavailable along this coast");
			return false;
		}
		HeightM = P.Size() - Sample.DatumRadiusM - Sample.GetSurfaceHeightM() - Ship.GetGroundContactReachM();
		return true;
	};
	const double PeriodScale = UE_DOUBLE_TWO_PI * FMath::Sqrt(FMath::Pow(Position.Size(), 3.0) / Info.GM);
	double EndSec = StartSec + FMath::Clamp(PeriodScale * 1.5, 600.0, 3.0 * 86400.0);
	FOrbitalElements Elements;
	if (CosmKepler::StateToElements(Position, Velocity, Info.GM, StartSec, Elements) && Elements.SemiMajorAxisM > 0.0)
	{
		EndSec = StartSec + FMath::Clamp(UE_DOUBLE_TWO_PI * FMath::Sqrt(FMath::Pow(Elements.SemiMajorAxisM, 3.0) / Info.GM) * 1.2, 600.0, 3.0 * 86400.0);
	}
	double Time = StartSec;
	double Height;
	if (!MeasureClearance(Position, Time, Height)) { return false; }
	for (int32 Step = 0; Step < 8192 && Time < EndSec; ++Step)
	{
		if (Height <= 0.0) { Out = {Time, Position, Velocity}; return true; }
		const FVector A = Acceleration(Position, Velocity);
		const double RadialSpeed = FMath::Abs(Position.GetSafeNormal() | Velocity);
		const double MaxStep = Position.Size() - Info.SurfaceRadiusM < Info.AtmosphereTopM ? 2.0 : 60.0;
		const double Dt = FMath::Min3(FMath::Clamp(0.2 * Height / FMath::Max(RadialSpeed, 10.0), 0.05, MaxStep),
			FMath::Max(0.05, 0.025 * FMath::Sqrt(Position.SizeSquared() * Position.Size() / Info.GM)), EndSec - Time);
		const FVector MidVel = Velocity + A * (Dt * 0.5);
		const FVector NextPos = Position + MidVel * Dt;
		const FVector NextVel = Velocity + Acceleration(Position + Velocity * (Dt * 0.5), MidVel) * Dt;
		double NextHeight;
		if (!MeasureClearance(NextPos, Time + Dt, NextHeight)) { return false; }
		if (NextHeight <= 0.0)
		{
			const double Fraction = Height / (Height - NextHeight);
			Out = {Time + Dt * Fraction, FMath::Lerp(Position, NextPos, Fraction), FMath::Lerp(Velocity, NextVel, Fraction)};
			return true;
		}
		if (Info.SOIRadiusM > 0.0 && NextPos.SizeSquared() > FMath::Square(Info.SOIRadiusM)) { break; }
		Position = NextPos;
		Velocity = NextVel;
		Height = NextHeight;
		Time += Dt;
	}
	Error = TEXT("No surface contact within the coast forecast");
	return false;
}
