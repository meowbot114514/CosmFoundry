#pragma once

#include "CoreMinimal.h"
#include "CosmVesselSystems.h"
#include "CosmThermalEnvironment.h"

struct FCosmAeroPart;
struct FCosmAeroFlow;
struct FCosmAirSample;
namespace CosmStructure { struct FCosmGraph; }

/** Active nodes follow the same ordering as AeroParts. Rebuild only on assembly or restore. */
struct COSMVESSEL_API FCosmVesselThermal
{
	void Configure(const UVesselDefinition& Definition, const TArray<FCosmAeroPart>& Geometry,
		const TArray<FCosmPartHeat>& Saved, double LegacyK = 300.0, double LegacyLossKg = 0.0);
	/** Air-relative velocity in vessel axes, m/s. Time is elapsed universe seconds. */
	void Step(const TArray<FCosmAeroPart>& Geometry, const CosmStructure::FCosmGraph& Graph,
		const FCosmAirSample& Air, const FVector& AirRelativeLocalMps, double ElapsedSec);
	/** Shared flight and coast integrator. Flow describes COM air velocity and relative rotation. */
	void StepFlow(const TArray<FCosmAeroPart>& Geometry, const CosmStructure::FCosmGraph& Graph,
		const FCosmAirSample& Air, const FCosmAeroFlow& Flow, const FCosmThermalEnvironment& Environment,
		double ElapsedSec, TConstArrayView<double> StageFuelKg = {});
	/** Sample light along the conic in universe metres at each interval midpoint. */
	void AdvanceOrbit(const TArray<FCosmAeroPart>& Geometry, const CosmStructure::FCosmGraph& Graph,
		double StartSec, double ElapsedSec, TConstArrayView<double> StageFuelKg,
		TFunctionRef<FCosmThermalEnvironment(double)> EnvironmentAt);
	/** Explicit bench pulse on every shield, preserving the legacy recovery interface. */
	void Ablate(double FluxWm2, double ElapsedSec);

	const TArray<FCosmPartHeat>& Parts() const { return States; }
	double LostKg(int32 DefinitionIndex) const;
	double TemperatureK(int32 DefinitionIndex) const;
	double AblatorFraction() const;
	/** Legacy material-weighted area relative to the widest part, independent of airflow. */
	double ShieldCoverage() const;
	/** Fraction of the critical part's incident heat blocked by upstream shields in the last step. */
	double CriticalShieldProtection01 = 0.0;
	double TotalLossKg = 0.0;
	double CriticalK = 300.0;
	double LimitK = 1500.0;
	double HottestShieldK = 0.0;
	double PeakFluxWm2 = 0.0;
	FName CriticalPartId;
	int32 CriticalIndex = INDEX_NONE;
	bool bChuteTooHot = false;

	/** Cooling of one skin during an analytic coast. Capacity is J/(m² K). */
	static double CoastK(double TemperatureK, double CapacityPerArea, double Emissivity, double ElapsedSec);
	static void Coast(FCosmVesselSystemsState& State, const UVesselDefinition& Definition, int32 FirstStage,
		double ElapsedSec, TConstArrayView<double> StageFuelKg = {},
		const TFunction<FCosmThermalEnvironment(double)>& EnvironmentAtOffset = {});

private:
	struct FNode
	{
		int32 DefinitionIndex = INDEX_NONE;
		double LimitK = 0.0;
		double CapacityJPerM2K = 0.0;
		double AreaM2 = 0.0;
		double Emissivity = 0.0;
		double InvSqrtRadius = 0.0;
		double AblatorKg = 0.0;
		double DeltaK = 0.0;
		double CoreCapacityJPerK = 0.0;
		double CoreConductanceWPerK = 0.0;
		double FuelShare = 0.0;
		double InternalHeatW = 0.0;
		double EngineHeatW = 0.0;
		double JointRatePerSec = 0.0;
		double ShieldProtection01 = 0.0;
		int32 NextInCell = INDEX_NONE;
		bool bChute = false;
		bool bShield = false;
	};

	TArray<FCosmPartHeat> States;
	TArray<FNode> Nodes;
	TArray<int32> ByDefinition;
	TArray<int32> Shields;
	double CapacityKg = 0.0;
	double RemainingKg = 0.0;
	double CrossSectionM2 = 0.0;
	double CoveredM2 = 0.0;
	double StageThrustN = 0.0;
	void Integrate(const TArray<FCosmAeroPart>& Geometry, const CosmStructure::FCosmGraph& Graph,
		const FCosmAirSample& Air, const FCosmAeroFlow& Flow, const FCosmThermalEnvironment& Environment,
		double ElapsedSec, TConstArrayView<double> StageFuelKg);
	void Summarize();
};
