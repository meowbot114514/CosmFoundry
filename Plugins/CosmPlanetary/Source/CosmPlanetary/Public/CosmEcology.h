#pragma once
#include "CoreMinimal.h"
#include "CosmEcologyField.h"
#include "CosmPlanetTypes.h"

// Densities in [0,1]. This is a deterministic potential habitat, not saved simulation state.
struct FCosmHabitat
{
	float Trees = 0, Grass = 0, Marsh = 0, Cold = 0;
	/** Riparian corridor strength (river/lake proximity), 0..1. */
	float Riparian = 0;
	/** Low-drainage wet ground (marsh/bog/lake shore), 0..1. */
	float Wetland = 0;
	/** Dryness complement of soil moisture, 0..1. */
	float Arid = 0;
};

namespace CosmEcology
{
	inline bool Enabled(const UPlanetDefinition& P)
	{
		return P.Recipe.Kind == FCosmPlanetRecipe::EKind::Earth && P.Recipe.Vegetation > 0
			&& P.Atmosphere.bHasAtmosphere && P.Atmosphere.SeaLevelDensity > 0;
	}

	// Hash only the fixed cell and master seed. Never use chunk IDs, frame time or global RNG.
	inline uint32 CellSeed(int32 Seed, FIntVector Cell)
	{
		uint32 V = uint32(Seed) ^ uint32(Cell.X)*73856093u ^ uint32(Cell.Y)*19349663u ^ uint32(Cell.Z)*83492791u;
		V = (V ^ (V >> 16)) * 0x7feb352du;
		V = (V ^ (V >> 15)) * 0x846ca68bu;
		return V ^ (V >> 16);
	}

	// Position in body-fixed datum metres. Slope is 1-dot(normal,radial).
	inline FCosmHabitat Evaluate(const UPlanetDefinition& P, FVector PositionM, double HeightM,
		double TempC, double Moisture, double Slope)
	{
		FCosmHabitat H;
		if (!Enabled(P) || (P.bHasOcean && HeightM <= 0)) { return H; }
		const uint32 S = CellSeed(P.Recipe.Resolve(0), FIntVector::ZeroValue);
		const FVector Offset(S & 255u, (S >> 8) & 255u, (S >> 16) & 255u);
		const float Patch = .65f*FMath::PerlinNoise3D(PositionM/3700.0 + Offset)
			+ .35f*FMath::PerlinNoise3D(PositionM/140.0 - Offset);
		const double M = Moisture + .2*Patch;
		const double Grow = FMath::SmoothStep(-11., 6., TempC)*(1-FMath::SmoothStep(36., 53., TempC))
			*(1-FMath::SmoothStep(.05, .23, Slope))*FMath::Clamp(P.Recipe.Vegetation, 0., 1.)
			*(P.bHasOcean ? FMath::SmoothStep(1., 16., HeightM) : 1.);
		H.Cold = 1-FMath::SmoothStep(2., 13., TempC);
		H.Marsh = Grow*FMath::SmoothStep(.66,.9,M)*(1-FMath::SmoothStep(25.,180.,HeightM));
		H.Trees = Grow*FMath::SmoothStep(.36,.72,M)*FMath::SmoothStep(-6.,4.,TempC)
			*(1-FMath::SmoothStep(.025,.12,Slope))*(1-.8*H.Marsh);
		H.Grass = Grow*FMath::SmoothStep(.14,.44,M)*(1-H.Trees);
		return H;
	}

	/**
	 * Field-aware variant used when the coarse ecology/hydrology bake exists.
	 * Adds river/lake riparian moisture, catchment wetness and explicit wetland
	 * and aridity signals on top of the climate envelope. Passing nullptr keeps
	 * the legacy analytic behaviour (used by standalone tests/tools).
	 */
	inline FCosmHabitat Evaluate(const UPlanetDefinition& P, FVector PositionM, double HeightM,
		double TempC, double Moisture, double Slope, const FCosmEcologySample* Eco)
	{
		if (!Eco) { return Evaluate(P, PositionM, HeightM, TempC, Moisture, Slope); }
		FCosmHabitat H;
		if (!Enabled(P) || (P.bHasOcean && HeightM <= 0.0)
			|| (P.bHasOcean && Eco->HeightM <= 0.0) || Eco->HeightM < -1.0)
		{
			return H;
		}
		const uint32 S = CellSeed(P.Recipe.Resolve(0), FIntVector::ZeroValue);
		const FVector Offset(S & 255u, (S >> 8) & 255u, (S >> 16) & 255u);
		const float Patch = .65f*FMath::PerlinNoise3D(PositionM/3700.0 + Offset)
			+ .35f*FMath::PerlinNoise3D(PositionM/140.0 - Offset);
		const double Precip = FMath::Clamp(Eco->Precipitation01, 0.0, 1.0);
		const double Soil = FMath::Clamp(Eco->Moisture01, 0.0, 1.0);
		const double Rip = FMath::Clamp(0.55*Eco->River01 + 0.35*Eco->Flow01
			+ 0.75*Eco->Lake01, 0.0, 1.0);
		const double M = FMath::Clamp(0.68*Soil + 0.34*Precip + 0.55*Rip + 0.10*Patch, 0.0, 1.0);
		const double Grow = FMath::SmoothStep(-11., 6., TempC)*(1-FMath::SmoothStep(36., 53., TempC))
			*(1-FMath::SmoothStep(.05, .23, Slope))*FMath::Clamp(P.Recipe.Vegetation, 0., 1.)
			*(P.bHasOcean ? FMath::SmoothStep(1., 16., HeightM) : 1.);
		const double LakeCut = 1.0 - 0.90*FMath::SmoothStep(0.35, 0.80, Eco->Lake01);
		H.Cold = 1-FMath::SmoothStep(2., 13., TempC);
		H.Riparian = static_cast<float>(Rip);
		H.Arid = static_cast<float>(FMath::Clamp(1.0 - M*1.18, 0.0, 1.0));
		const double WetlandBias = FMath::Clamp(P.Recipe.WetlandBias, 0.0, 2.0);
		H.Wetland = static_cast<float>(FMath::Clamp(Grow*FMath::SmoothStep(.48,.82,M)
			*(1-FMath::SmoothStep(.06,.20,Slope))*(0.35+0.65*Rip)*LakeCut
			* (0.55 + 0.45*WetlandBias), 0.0, 1.0));
		H.Marsh = H.Wetland;
		H.Trees = Grow*FMath::SmoothStep(.24,.58,M)*FMath::SmoothStep(-8.,3.,TempC)
			*(1-FMath::SmoothStep(.03,.14,Slope))*(1-.65*H.Wetland)*LakeCut
			*(0.80+0.35*Rip);
		H.Grass = Grow*FMath::SmoothStep(.07,.34,M)*(1-H.Trees)*LakeCut;
		return H;
	}
}
