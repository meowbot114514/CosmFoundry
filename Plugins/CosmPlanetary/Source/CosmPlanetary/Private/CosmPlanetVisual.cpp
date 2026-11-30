#include "CosmPlanetVisual.h"

#include "CosmPlanetGeography.h"
#include "Materials/MaterialInterface.h"

namespace
{
	UMaterialInterface* LoadCached(const TCHAR* Path, TWeakObjectPtr<UMaterialInterface>& Cache)
	{
		if (Cache.IsValid())
		{
			return Cache.Get();
		}
		if (UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, Path))
		{
			Cache = Material;
			return Material;
		}
		return nullptr;
	}
}

FLinearColor CosmPlanetVisual::SampleBiomeTint(
	const UPlanetDefinition& Planet,
	const FVector& UnitDir,
	double AltitudeAboveSeaM,
	const UCosmPlanetGeography* Geography)
{
	double TempC = 0.0;
	double Moisture = 0.0;
	if (Geography && Geography->IsInitialized())
	{
		Geography->EvalClimate(UnitDir, AltitudeAboveSeaM, TempC, Moisture);
	}
	else
	{
		Planet.EvalClimate(UnitDir, AltitudeAboveSeaM, TempC, Moisture);
	}

	if (const UBiomeDefinition* Biome = Planet.SelectBiome(TempC, Moisture, AltitudeAboveSeaM))
	{
		// Style seam: modest brightness lift so dark forest/grass tints remain
		// readable under the compact system's lighting. Replace with a real
		// terrain material/RVT pass later.
		FLinearColor Tint = Biome->TerrainTint;
		Tint.R = FMath::Clamp(Tint.R * 1.15f, 0.0f, 1.0f);
		Tint.G = FMath::Clamp(Tint.G * 1.15f, 0.0f, 1.0f);
		Tint.B = FMath::Clamp(Tint.B * 1.15f, 0.0f, 1.0f);
		Tint.A = 1.0f;
		return Tint;
	}
	return FLinearColor(0.5f, 0.5f, 0.5f, 1.0f);
}

CosmPlanetVisual::FCosmSurfaceColor CosmPlanetVisual::ResolveSurfaceColor(
	const UPlanetDefinition& Planet,
	const FVector& UnitDir,
	double AltitudeAboveSeaM,
	double Slope,
	const UCosmPlanetGeography* Geography)
{
	FCosmSurfaceColor Result;

	if (Planet.bHasOcean && AltitudeAboveSeaM < 0.0)
	{
		const double DepthM = FMath::Max(-AltitudeAboveSeaM, 0.0);
		FLinearColor Ocean = Planet.OceanColor;

		// Shallow continental shelves read lighter than deep basins.
		if (DepthM < 700.0)
		{
			const double ShelfT = 1.0 - DepthM / 700.0;
			Ocean = FMath::Lerp(Ocean, FLinearColor(0.035f, 0.22f, 0.36f, 1.0f), ShelfT * 0.65f);
		}

		// Frozen seas / polar ocean ice.
		double OceanTempC = 0.0;
		double OceanMoisture = 0.0;
		if (Geography && Geography->IsInitialized())
		{
			Geography->EvalClimate(UnitDir, 0.0, OceanTempC, OceanMoisture);
		}
		else
		{
			Planet.EvalClimate(UnitDir, 0.0, OceanTempC, OceanMoisture);
		}
		if (OceanTempC < -2.0)
		{
			const double IceT = FMath::Clamp((-2.0 - OceanTempC) / 12.0, 0.0, 1.0);
			Ocean = FMath::Lerp(Ocean, Planet.SnowColor, 0.55f + 0.35f * IceT);
		}

		Result.Color = Ocean;
		Result.bWater = true;
		Result.WaterWeight = 1.0f;
		return Result;
	}

	// New style: terrain color is a pure height ramp. This is used by the
	// Earth-like profile and can be reused by other planets with their own
	// height palette without touching geography/biome code.
	if (Planet.SurfaceProfile.bEnabled
		&& Planet.SurfaceProfile.HeightColors.Num() > 0)
	{
		const TArray<FCosmHeightColorStop>& Stops =
			Planet.SurfaceProfile.HeightColors;
		FLinearColor Color = Stops[0].Color;
		if (AltitudeAboveSeaM >= Stops.Last().HeightMeters)
		{
			Color = Stops.Last().Color;
		}
		else if (AltitudeAboveSeaM > Stops[0].HeightMeters)
		{
			for (int32 Index = 0; Index + 1 < Stops.Num(); ++Index)
			{
				const FCosmHeightColorStop& A = Stops[Index];
				const FCosmHeightColorStop& B = Stops[Index + 1];
				if (AltitudeAboveSeaM >= A.HeightMeters
					&& AltitudeAboveSeaM <= B.HeightMeters)
				{
					const double Span = FMath::Max(
						B.HeightMeters - A.HeightMeters, 1.0);
					const float T = static_cast<float>(
						FMath::Clamp((AltitudeAboveSeaM - A.HeightMeters) / Span,
							0.0, 1.0));
					Color = FMath::Lerp(A.Color, B.Color, T);
					break;
				}
			}
		}

		Result.Color = Color;
		Result.bWater = false;
		const float Rock = static_cast<float>(
			FMath::Clamp((AltitudeAboveSeaM - 2600.0) / 2600.0, 0.0, 1.0));
		const float Snow = static_cast<float>(
			FMath::Clamp((AltitudeAboveSeaM - 5800.0) / 1400.0, 0.0, 1.0));
		Result.RockWeight = Rock;
		Result.SnowWeight = Snow;
		Result.GrassWeight = FMath::Clamp(1.0f - Rock - Snow, 0.0f, 1.0f);
		return Result;
	}

	FLinearColor Color = SampleBiomeTint(Planet, UnitDir, AltitudeAboveSeaM, Geography);

	auto Blend = [](const FLinearColor& From, const FLinearColor& To, double Alpha)
	{
		const float T = static_cast<float>(FMath::Clamp(Alpha, 0.0, 1.0));
		return From * (1.0f - T) + To * T;
	};

	// Sandy coastal band on gentle slopes.
	if (Planet.BeachHeightMeters > 0.0 && AltitudeAboveSeaM >= 0.0 && AltitudeAboveSeaM < Planet.BeachHeightMeters)
	{
		const double HeightT = 1.0 - AltitudeAboveSeaM / Planet.BeachHeightMeters;
		const double SlopeT = 1.0 - FMath::Clamp(Slope / 0.30, 0.0, 1.0);
		Color = Blend(Color, Planet.BeachColor, HeightT * SlopeT * 0.75);
	}

	// Rock on steep slopes.
	if (Slope > Planet.RockSlopeThreshold)
	{
		const double T = (Slope - Planet.RockSlopeThreshold) / FMath::Max(1.0 - Planet.RockSlopeThreshold, 0.001);
		Color = Blend(Color, Planet.RockColor, FMath::Clamp(T, 0.0, 1.0) * 0.85);
	}

	// Snow above the snow line (soft 1.5km transition).
	if (Planet.SnowLineMeters > 0.0 && AltitudeAboveSeaM > Planet.SnowLineMeters)
	{
		const double T = (AltitudeAboveSeaM - Planet.SnowLineMeters) / 1500.0;
		Color = Blend(Color, Planet.SnowColor, FMath::Clamp(T, 0.0, 1.0) * 0.9);
	}

	Result.Color = Color;

	// Material-independent weights. These are the same slope/snow/beach rules
	// used for the vertex tint, so a weight material can replace the tint
	// without changing where rock/snow/grass/water appear.
	double RockW = 0.0;
	if (Planet.RockSlopeThreshold < 1.0)
	{
		RockW = FMath::Clamp(
			(Slope - Planet.RockSlopeThreshold)
				/ FMath::Max(1.0 - Planet.RockSlopeThreshold, 0.001),
			0.0, 1.0);
	}
	double SnowW = 0.0;
	if (Planet.SnowLineMeters > 0.0 && AltitudeAboveSeaM > Planet.SnowLineMeters)
	{
		SnowW = FMath::Clamp(
			(AltitudeAboveSeaM - Planet.SnowLineMeters) / 1500.0, 0.0, 1.0);
	}
	Result.RockWeight = static_cast<float>(RockW);
	Result.SnowWeight = static_cast<float>(SnowW);
	Result.WaterWeight = 0.0f;
	Result.GrassWeight = static_cast<float>(
		FMath::Max(0.0, 1.0 - FMath::Max(RockW, SnowW)));
	return Result;
}

UMaterialInterface* CosmPlanetVisual::ResolveSurfaceMaterial(const UPlanetDefinition* Planet)
{
	if (Planet && !Planet->WeightMaterial.IsNull())
	{
		if (UMaterialInterface* WeightMat = Planet->WeightMaterial.LoadSynchronous())
		{
			return WeightMat;
		}
	}
	if (Planet && !Planet->TerrainMaterial.IsNull())
	{
		if (UMaterialInterface* Override = Planet->TerrainMaterial.LoadSynchronous())
		{
			return Override;
		}
	}

	// Engine debug material that reads mesh vertex colors (the biome tint).
	// Much closer to "terrain" than DebugMeshMaterial's white grid.
	static TWeakObjectPtr<UMaterialInterface> VertexColor;
	if (UMaterialInterface* Material = LoadCached(
		TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"), VertexColor))
	{
		return Material;
	}

	static TWeakObjectPtr<UMaterialInterface> Default;
	return LoadCached(TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial"), Default);
}

UMaterialInterface* CosmPlanetVisual::ResolveUnlitVertexColorMaterial()
{
	static TWeakObjectPtr<UMaterialInterface> ColorOnly;
	if (UMaterialInterface* Material = LoadCached(
		TEXT("/Engine/EngineDebugMaterials/VertexColorViewMode_ColorOnly.VertexColorViewMode_ColorOnly"), ColorOnly))
	{
		return Material;
	}

	return ResolveSurfaceMaterial(nullptr);
}
