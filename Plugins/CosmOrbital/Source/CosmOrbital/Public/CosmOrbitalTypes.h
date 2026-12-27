#pragma once

#include "CoreMinimal.h"
#include "CosmTypes.h"
#include "CosmAtmosphere.h"
#include "CosmOrbitalTypes.generated.h"

/**
 * CosmOrbital: SOI / patched-conics orbital mechanics.
 *
 * v1 scope (decided 2026-11): elliptical two-body conics, bodies on rails as
 * analytic functions of universe time, monodirectional gravity from the
 * deepest SOI containing a point. n-body can later be added as an
 * alternative IGravitySolver without touching the consumers.
 */

/** Keplerian elements relative to the parent body. */
USTRUCT(BlueprintType)
struct FOrbitalElements
{
	GENERATED_BODY()

	/**
	 * Semi-major axis (m). Positive for ellipses; negative for hyperbolas
	 * (a = -mu / (2 * specific energy)).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
	double SemiMajorAxisM = 1.0e9;

	/**
	 * Eccentricity. < 1 for ellipses, > 1 for hyperbolas. Vessel flyby
	 * elements can therefore be hyperbolic while body elements stay elliptic.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
	double Eccentricity = 0.01;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
	double InclinationDeg = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
	double AscendingNodeDeg = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
	double ArgPeriapsisDeg = 0.0;

	/** Mean anomaly at epoch (rad). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
	double MeanAnomalyAtEpoch = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
	double EpochTimeSec = 0.0;
};

/** Registration payload for UCosmOrbitSubsystem::RegisterBody. */
USTRUCT(BlueprintType)
struct FCosmBodySpec
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	FName BodyName = TEXT("Body");

	/** Parent handle; invalid = this is the root (star), fixed at universe origin. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	FCosmBodyHandle Parent;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	FOrbitalElements Elements;

	/** Standard gravitational parameter in m^3/s^2, resolved by world setup. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double GM = 0.0;

	/** m. 0 = KSP-style auto: a * (mu/mu_parent)^0.4. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double SOIRadiusOverrideM = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	bool bHasSurface = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double SurfaceRadiusM = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double AtmosphereTopM = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double AtmosphereDensityKgM3 = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double AtmosphereScaleHeightM = 8500.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double SeaTemperatureK = 288.15;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double SeaLevelM = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double MaxSettledGroundWarpRate = 1000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double MaxAtmosphereWarpRate = 4.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double MaxSpaceWarpRate = 100000.0;

	/** Altitude in metres; zero selects the default for a surface body. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double SafeWarpAltitudeM = 0.0;

	/** Map view tint. Presentation hint carried along by sim data (v1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	FColor MapColor = FColor::White;

	/** Visual radius (m) for bodies rendered as spheres from space (stars). 0 = none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double VisualRadiusM = 0.0;

	/** Sidereal rotation period (s). 0 = does not spin. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double RotationPeriodSec = 0.0;

	/** Axial tilt (deg) about local +X, matching FCosmBodyRotation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	double AxialTiltDeg = 0.0;
};

/** Read-only snapshot for UI / queries. */
USTRUCT(BlueprintType)
struct FCosmBodyInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	FName Name;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	FCosmBodyHandle Handle;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	FVector UniPosM = FVector::ZeroVector;

	/** Absolute universe velocity (m/s) of the body, including its parent chain. */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	FVector UniVelMps = FVector::ZeroVector;

	/** Universe epoch in seconds shared by UniPosM and UniVelMps. */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double UniverseTimeSec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double GM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double SOIRadiusM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double SurfaceRadiusM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	bool bHasSurface = false;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	FCosmBodyHandle ParentHandle;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	FColor MapColor = FColor::White;

	/** Atmosphere top altitude (m) for surface bodies; 0 = airless. */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double AtmosphereTopM = 0.0;

	/** Legacy datum atmospheric density (kg/m^3); 0 = airless. */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double AtmosphereDensityKgM3 = 0.0;

	/** Pressure scale height at sea level (m). */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double AtmosphereScaleHeightM = 8500.0;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double SeaTemperatureK = 288.15;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double SeaLevelM = 0.0;

	/** Static air at radial altitude above the datum sphere, in metres. */
	FCosmAirSample SampleAir(double DatumAltitudeM) const
	{
		return CosmAtmosphere::Sample(DatumAltitudeM, AtmosphereTopM, AtmosphereDensityKgM3,
			AtmosphereScaleHeightM, SeaLevelM, SeaTemperatureK);
	}

	/** Per-body warp policy, copied from UPlanetDefinition. */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double MaxSettledGroundWarpRate = 1000.0;

	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double MaxAtmosphereWarpRate = 4.0;

	/** Star/airless bodies default to deep-space rates when no definition exists. */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double MaxSpaceWarpRate = 100000.0;

	/** Resolved safe altitude above the surface for high warp (m). */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double SafeWarpAltitudeM = 0.0;

	/** Visual radius (m) for star billboards/spheres; 0 = not rendered as a disk. */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double VisualRadiusM = 0.0;

	/** Sidereal rotation period (s); 0 = static. */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double RotationPeriodSec = 0.0;

	/** Axial tilt (deg) about local +X. */
	UPROPERTY(BlueprintReadOnly, Category = "Body")
	double AxialTiltDeg = 0.0;
};
