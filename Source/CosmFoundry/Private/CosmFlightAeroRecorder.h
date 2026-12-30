#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmVesselAero.h"
#include "CosmFlightAeroRecorder.generated.h"

class AVessel;
struct FCosmSimulationStep;

/** One real-time flight aerodynamic sample (one CSV row). */
struct FCosmFlightAeroSample
{
	double UniverseTimeSec = 0.0;
	FString Body;
	FString VesselName;
	FString VesselGuid;
	int32 Stage = 0;
	double AltitudeM = 0.0;
	double DensityKgM3 = 0.0;
	double PressurePa = 0.0;
	double TemperatureK = 0.0;
	double SoundSpeedMps = 0.0;
	double SpeedMps = 0.0;
	double Mach = 0.0;
	double DynamicPressurePa = 0.0;
	double AoaDeg = 0.0;
	double SlipDeg = 0.0;
	double MassKg = 0.0;
	double FuelKg = 0.0;
	double Throttle = 0.0;
	double ThrustN = 0.0;
	double DragN = 0.0;
	double LiftN = 0.0;
	double InducedDragN = 0.0;
	double LoadN = 0.0;
	FVector TorqueNm = FVector::ZeroVector;
	FVector CenterOfPressureM = FVector::ZeroVector;
	double Cd = 0.0;
	double Cl = 0.0;
	double Cm = 0.0;
	double RefAreaM2 = 0.0;
	double RefDiameterM = 0.0;
	bool bLimited = false;
	double RawForceN = 0.0;
	double RawTorqueNm = 0.0;
	double AppliedScale = 1.0;

	// Attitude and real force vectors from LastAero (vessel-local axes).
	FVector AngularVelocityLocalRad = FVector::ZeroVector;
	FVector DragDirLocal = FVector::ZeroVector;
	FVector LiftDirLocal = FVector::ZeroVector;
	FVector DragForceLocalN = FVector::ZeroVector;
	FVector LiftForceLocalN = FVector::ZeroVector;

	// Osculating orbit, vertical speed, stage propellant and mass distribution.
	double VerticalSpeedMps = 0.0;
	double ApoapsisM = -1.0;
	double PeriapsisM = -1.0;
	double Eccentricity = -1.0;
	double InclinationDeg = 0.0;
	bool bOrbitBound = false;
	double CurrentStageFuelKg = 0.0;
	double CurrentStageFuelCapacityKg = 0.0;
	TArray<double> StageFuelKg;
	double MassNonFuelKg = 0.0;
	double PayloadMassKg = 0.0;

	// Thermal summary (GetThermal).
	double HottestShieldK = 0.0;
	double PeakFluxWm2 = 0.0;
	double TotalLossKg = 0.0;
	double AblatorFraction = 0.0;
	double ShieldCoverage = 0.0;
	double CriticalK = 300.0;
	double LimitK = 1500.0;
	double CriticalShieldProtection01 = 0.0;
	FString CriticalPartId;
	bool bChuteTooHot = false;
	double HeatFluxWm2 = 0.0;
	double HeatTempK = 300.0;

	// Structure and per-part state, all parallel to Vessel.AeroParts order.
	double MinJointStrengthN = 0.0;
	double JointUtilization = 0.0;
	int32 DamagedJointCount = 0;
	TArray<FString> PartIds;
	TArray<double> PartTemperatureK;
	TArray<double> PartAblatedKg;
	TArray<double> PartLimitK;
	TArray<double> PartCoreK;
	TArray<double> PartMassKg;
	TArray<double> PartFuelKg;
	TArray<FVector> PartForcesN;
	TArray<FVector> PartPointsM;

	// Distributed airframe component loads (single-piece aircraft), vessel-local.
	TArray<FString> AircraftCompNames;
	TArray<FVector> AircraftCompForcesN;
	TArray<FVector> AircraftCompPointsM;
	TArray<double> AircraftCompCl;
};

/**
 * Real-time flight aerodynamic recorder.
 *
 * While enabled (cosm.AeroRecord, default 1) it samples the controlled vessel at
 * cosm.AeroRecordHz simulated hertz (default 10, clamped 1..120) from the latest
 * flight aero evaluation and appends rows to Saved/AeroLab/Flight/flight-aero-*.csv.
 * Rows are flushed at least twice a second so the file stays live; on-rails samples
 * and frames without a controlled vessel are skipped. Coefficients use the same
 * reference area / diameter as Aero Lab (Cd = Drag/(q A), Cl = Lift/(q A),
 * Cm = body-Y torque/(q A D)).
 *
 * The first 35 columns are the original aero contract. Appended columns add
 * attitude/force vectors, orbit and propellant, thermal/structure summaries and
 * pipe-separated per-part arrays in AeroParts order.
 */
UCLASS()
class UCosmFlightAeroRecorder : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static FString CsvHeader();
	static FString FormatCsvRow(const FCosmFlightAeroSample& Sample);
	/** Geometry sidecar CSV (same stem + ".parts.csv"): one row per active aero part per vessel stage. */
	static FString PartsCsvHeader();
	static FString FormatPartRow(int32 VesselStage, const FVector& ComM, const FCosmAeroPart& Part, const FString& PartName);
	/** One modeled airframe component row (same stage/com, parent_name links to the part row). */
	static FString FormatComponentRow(int32 VesselStage, const FVector& ComM,
		const FCosmAeroPart& Part, const FCosmAirframeComponent& Component, const FString& ParentName, int32 ComponentIndex);
	static FString FormatPartsRows(const AVessel& Vessel, int32 VesselStage);
	/** Fill a sample from the vessel's current state and latest aero result. */
	static bool BuildSample(const AVessel& Vessel, FCosmFlightAeroSample& Out);
	/** Reference area and diameter matching Aero Lab (non-wing max diameter else wing area). */
	static void MeasureReference(const TArray<FCosmAeroPart>& Parts, double& OutAreaM2, double& OutDiameterM);

	/** Record one sample for the vessel immediately (used by the step callback and diagnostics). */
	bool Record(const AVessel& Vessel);
	/** Queue buffered rows onto the worker thread (never blocks the game thread). */
	void Flush();
	const FString& GetOutputPath() const { return OutputPath; }
	const FString& GetPartsPath() const { return PartsPath; }
	int64 GetRowsWritten() const { return RowsWritten; }

private:
	void OnStep(const FCosmSimulationStep& Step);
	bool EnsureFile();
	bool WriteGeometry(const AVessel& Vessel, int32 Stage, bool bRewrite);
	void FlushAndWait();
	static uint32 ComputeGeometrySignature(const AVessel& Vessel);

	FString OutputPath;
	FString PartsPath;
	FString Pending;
	TFuture<void> WriteTask;
	int64 RowsWritten = 0;
	int32 GeometryVesselStage = INDEX_NONE;
	uint32 GeometrySignature = 0;
	double LastSampleEpoch = -1.0e9;
	double LastFlushWall = 0.0;
};
