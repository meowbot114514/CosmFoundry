#include "CosmThermalEnvironment.h"

#include "CosmAtmosphere.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmSun.h"

FCosmThermalEnvironment FCosmThermalEnvironment::FromAir(const FCosmAirSample& Air)
{
	FCosmThermalEnvironment Result;
	if (!(Air.DensityKgM3 > 0.0) || !FMath::IsFinite(Air.TemperatureK)) { return Result; }

	// Game approximation for the fraction of the sky radiating at the air
	// temperature. Blend incoming power (T^4) so even a warm, vanishingly
	// thin upper atmosphere approaches the same background as vacuum.
	const double SkyFraction = FMath::SmoothStep(0.0, 0.1, Air.DensityKgM3);
	const double AirK = FMath::Max(Result.BackgroundK, Air.TemperatureK);
	const double SpaceK4 = FMath::Square(FMath::Square(Result.BackgroundK));
	const double AirK4 = FMath::Square(FMath::Square(AirK));
	Result.BackgroundK = FMath::Sqrt(FMath::Sqrt(FMath::Lerp(SpaceK4, AirK4, SkyFraction)));
	return Result;
}

FCosmThermalEnvironment FCosmThermalEnvironment::Sample(const UCosmOrbitSubsystem& Orbit,
	const FVector& ShipUniM, const FQuat& Attitude, double EpochSec, const FCosmAirSample& Air)
{
	FCosmThermalEnvironment Result = FromAir(Air);
	const FCosmBodyHandle Star = Orbit.GetRootBodyHandle();
	FCosmBodyInfo StarInfo;
	if (!Star.IsValid() || !FMath::IsFinite(EpochSec) || !Orbit.GetBodyInfoAtTime(Star, EpochSec, StarInfo))
	{
		return Result;
	}
	const FVector ToStar = StarInfo.UniPosM - ShipUniM;
	const double DistanceM = ToStar.Size();
	if (!(DistanceM > 1.0) || !FMath::IsFinite(DistanceM)) { return Result; }
	Result.ToSunLocal = Attitude.UnrotateVector(ToStar / DistanceM);

	// The system is compressed. Use the registered home orbit for both world
	// scales, falling back to its stock distance in systems without Foundry-1.
	static const FName ReferencePlanet(TEXT("Foundry-1"));
	double ReferenceDistanceM = 6.1925e9;
	TArray<FCosmBodyInfo> Bodies;
	Orbit.GetAllBodies(Bodies);
	TArray<CosmSun::FCosmSunOccluder> Occluders;
	Occluders.Reserve(Bodies.Num());
	for (const FCosmBodyInfo& Body : Bodies)
	{
		if (Body.Handle == Star) { continue; }
		if (Body.Name == ReferencePlanet && Body.ParentHandle == Star)
		{
			FOrbitalElements Elements;
			if (Orbit.GetBodyElements(Body.Handle, Elements) && Elements.SemiMajorAxisM > 0.0)
			{
				ReferenceDistanceM = Elements.SemiMajorAxisM;
			}
		}
		if (Body.SurfaceRadiusM <= 0.0) { continue; }
		FCosmBodyInfo AtEpoch;
		if (!Orbit.GetBodyInfoAtTime(Body.Handle, EpochSec, AtEpoch)) { continue; }
		Occluders.Add({AtEpoch.UniPosM, AtEpoch.SurfaceRadiusM});
	}
	const double Visibility = CosmSun::SunVisibility(ShipUniM, StarInfo.UniPosM, Occluders);
	// Cap close stellar passes at 16 times the reference irradiance. The
	// density proxy gives about 1 kW/m^2 at the home sea surface in full sun.
	const double DistanceScale = FMath::Min(16.0, FMath::Square(ReferenceDistanceM / DistanceM));
	const double Transmission = FMath::Exp(-0.30 * FMath::Max(0.0, Air.DensityKgM3) / 1.225);
	Result.SolarFluxWm2 = 1361.0 * DistanceScale * Visibility * Transmission;
	return Result;
}

FCosmThermalEnvironment FCosmThermalEnvironment::SampleOrbit(const UCosmOrbitSubsystem& Orbit,
	const FCosmBodyHandle& Parent, const FOrbitalElements& Elements, const FQuat& Attitude, double EpochSec)
{
	FCosmBodyInfo Body;
	CosmKepler::FOrbitalState State;
	if (!Orbit.GetBodyInfoAtTime(Parent, EpochSec, Body)
		|| !CosmKepler::SolveState(Elements, Body.GM, EpochSec, State)) { return {}; }
	return Sample(Orbit, Body.UniPosM + State.PosM, Attitude, EpochSec, {});
}
