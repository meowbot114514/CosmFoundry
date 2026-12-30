#include "CosmPlanetVisual.h"
#include "CosmEcology.h"
#include "CosmTerrainSampler.h"

#include "CosmPlanetGeography.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	// PBR masters live in /Game/Cosm/Materials/Planet; 0 keeps the unlit
	// one-sided vertex-colour fallback for comparisons and troubleshooting.
	TAutoConsoleVariable<int32> CVarPlanetPbrMaterial(
		TEXT("cosm.Planet.PbrMaterial"), 1,
		TEXT("Use /Game/Cosm/Materials/Planet PBR masters when the assets are present (0 = unlit vertex-colour fallback)."));
}

bool CosmPlanetVisual::UsesPqsWater(const UPlanetDefinition& Planet)
{
	// Keep the old sphere and exposed seabed available for controlled comparisons.
	// Immutable for the process lifetime so cached chunks never mix conventions.
	static const bool bLegacy = FParse::Param(FCommandLine::Get(), TEXT("CosmLegacyOceanSphere"));
	static const bool bExposeBed = FParse::Param(FCommandLine::Get(), TEXT("CosmNoOcean"));
	return Planet.bHasOcean && (!Planet.SurfaceProfile.bUseOceanSphere || (!bLegacy && !bExposeBed));
}

namespace
{
	// Keep the data-driven precedence of SelectBiome. The first matching
	// window dominates away from its edge. Across an ecotone pass the
	// remaining weight to subsequent windows without per-sample allocations.
	FLinearColor BlendLand(const UPlanetDefinition& Planet, double TempC, double Moisture,
		double HeightM, const FLinearColor& Fallback)
	{
		FLinearColor Result = FLinearColor::Transparent;
		float Remaining = 1.f;
		for (const UBiomeDefinition* Biome : Planet.Biomes)
		{
			if (!Biome) { continue; }
			const FCosmClimateWindow& W = Biome->ClimateWindow;
			if (W.AltitudeMaxM < 0.0) { continue; }
			const double SpanM = W.AltitudeMaxM < 300.0 ? 12.0 : 180.0;
			const double Height = FMath::SmoothStep(-SpanM, SpanM, HeightM - W.AltitudeMinM)
				* FMath::SmoothStep(-SpanM, SpanM, W.AltitudeMaxM - HeightM);
			const double Warm = FMath::SmoothStep(-2.0, 2.0, TempC - W.TempMinC)
				* FMath::SmoothStep(-2.0, 2.0, W.TempMaxC - TempC);
			if (Height * Warm == 0.0) { continue; }
			const double Wet = (W.MoistureMin <= 0.0 ? 1.0 :
				FMath::SmoothStep(-0.09, 0.09, Moisture - W.MoistureMin))
				* (W.MoistureMax >= 1.0 ? 1.0 :
				FMath::SmoothStep(-0.09, 0.09, W.MoistureMax - Moisture));
			const float Weight = Remaining * float(Height * Warm * Wet);
			Result += Biome->TerrainTint * Weight;
			Remaining -= Weight;
			if (Remaining < 0.0001f) { break; }
		}
		return Result + Fallback * Remaining;
	}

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

FLinearColor CosmPlanetVisual::HabitatTint(const UPlanetDefinition& Planet, const UCosmPlanetGeography* Geography,
	FVector Dir, double AltitudeM, double Slope, FLinearColor Base)
{
	if (!Geography || !CosmEcology::Enabled(Planet) || (Planet.bHasOcean && AltitudeM <= 0)) { return Base; }
	double C, M;
	Geography->EvalClimate(Dir, AltitudeM, C, M);
	FCosmEcologySample EcoSample;
	const FCosmPlanetEcologyField* Field = Geography->GetEcologyField();
	const bool bEco = Field && Field->SampleDir(Dir, EcoSample);
	const auto H = CosmEcology::Evaluate(Planet, Dir*Planet.RadiusMeters, AltitudeM, C, M, Slope,
		bEco ? &EcoSample : nullptr);
	const float Snow = FMath::SmoothStep(.27f, .62f, FMath::Min3(Base.R,Base.G,Base.B));
	const FLinearColor Grass = FMath::Lerp(FLinearColor(.31f,.22f,.09f), FLinearColor(.13f,.18f,.065f), float(M));
	const FLinearColor Tree = FMath::Lerp(FLinearColor(.03f,.084f,.034f),FLinearColor(.024f,.064f,.052f),H.Cold);
	FLinearColor Soil = FMath::Lerp(Base, Grass, H.Grass*.8f);
	Soil = FMath::Lerp(Soil, Tree, FMath::Min(1.f,H.Trees*1.32f));
	Soil = FMath::Lerp(Soil,FLinearColor(.038f,.11f,.07f),H.Marsh);
	if (bEco)
	{
		// Riparian greenery cuts visibly through otherwise dry lowlands; wet
		// ground darkens slightly without replacing the biome base colour.
		Soil = FMath::Lerp(Soil, FLinearColor(.045f,.16f,.065f), H.Riparian * 0.35f * (1.f - Snow));
		Soil = FMath::Lerp(Soil, FLinearColor(.32f,.24f,.15f), H.Arid * 0.18f * (1.f - Snow));
	}
	return FMath::Lerp(Soil,Base,Snow);
}

CosmPlanetVisual::FCosmSurfaceColor CosmPlanetVisual::ResolveSurfaceColor(
	const UPlanetDefinition& Planet,
	const FVector& UnitDir,
	double AltitudeAboveSeaM,
	double Slope,
	const UCosmPlanetGeography* Geography)
{
	FCosmSurfaceColor Result;
	const auto& R = Planet.Recipe;
	auto Shift = [](FLinearColor Color, double Hue)
	{
		if (Hue == 0.0) { return Color; }
		FLinearColor HSV = Color.LinearRGBToHSV();
		HSV.R = FMath::Fmod(HSV.R + float(Hue) + 360.f, 360.f);
		return HSV.HSVToLinearRGB();
	};
	const FLinearColor Ice = Planet.SnowColor * FLinearColor(1.f + 0.25f * R.SnowTint, 1.f, 1.f - 0.25f * R.SnowTint);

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

		Ocean = Shift(Ocean, R.SeaHue);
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
			const float Cover = R.IsLayered() ? 0.94f * FMath::SmoothStep(0.f, 1.f, float(IceT))
				: 0.55f + 0.35f * float(IceT);
			Ocean = FMath::Lerp(Ocean, Ice, Cover);
		}

		Result.Color = Ocean * float(R.Albedo);
		Result.Color.A = 1.f;
		Result.bWater = true;
		Result.WaterWeight = 1.0f;
		return Result;
	}

	// Profile relief is unchanged. Derive colour from body-fixed coordinates
	// and slope, never from camera distance, time or chunk-local coordinates.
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

		float Rock = FMath::Clamp(float((AltitudeAboveSeaM - 2600.0) / 2600.0), 0.f, 1.f);
		float Snow = FMath::Clamp(float((AltitudeAboveSeaM - 5800.0) / 1400.0), 0.f, 1.f);
		const bool Moon = Planet.SurfaceProfile.StyleId == TEXT("regolith");
		if (Moon || Planet.SurfaceProfile.StyleId == TEXT("earthlike"))
		{
			const double Phase = R.IsLayered() ? (R.Resolve(R.TintSeed) % 10007) * 13.0 : 0.0;
			const FVector P = UnitDir * Planet.RadiusMeters + FVector(Phase, -Phase, Phase);
			const float Macro = FMath::PerlinNoise3D(P / 3400.0);
			const float Grain = FMath::PerlinNoise3D(P / 85.0);
			const float Cliff = FMath::SmoothStep(0.010f, 0.110f, float(Slope));
			if (Moon)
			{
				// Cool basalt on the floor/plains, warm bright exposed rock and
				// crater rims; low-angle crater walls catch the bright tint.
				const float Rim = FMath::SmoothStep(-480.f, 520.f, float(AltitudeAboveSeaM) + 250.f * Macro);
				const float Exposed = FMath::Max(Rim, Cliff);
				Color *= FMath::Lerp(FLinearColor(0.79f,0.85f,1.f), FLinearColor(1.24f,1.13f,0.98f), Exposed);
				Color *= 1.f + float(R.TintStrength) * (0.22f * Macro + 0.13f * Grain);
				if (R.IsMoon())
				{
					const float Facing = FMath::SmoothStep(0.001f, 0.026f, float(Slope));
					const float Basalt = float(R.MareWeight(UnitDir));
					Color *= float(1.0 - R.MareTint * Basalt);
					Color = FMath::Lerp(Color, FLinearColor(0.65f, 0.61f, 0.56f), 0.43f * Facing * (1.f - Basalt));
				}
				Rock = 1.f;
				Snow = 0.f;
			}
			else
			{
				if (R.IsLayered() && Geography)
				{
					double TempC, Moisture;
					Geography->EvalClimate(UnitDir, AltitudeAboveSeaM, TempC, Moisture);
					// The same windows as the colony, survey and Lab. Small
					// variations affect coverage alone, never climate or relief.
					Color = BlendLand(Planet, TempC, Moisture, AltitudeAboveSeaM, Color);
					const float Warm = FMath::SmoothStep(-5.f, 10.f, float(TempC));
					const float Wetness = FMath::SmoothStep(0.24f, 0.72f, float(Moisture));
					const float Vegetated = FMath::SmoothStep(0.0f, 0.065f, Color.G - Color.R);
					const float Canopy = FMath::Clamp(float(R.Vegetation)
						* (0.62f + 0.28f * Macro + 0.16f * Grain), 0.f, 1.f);
					const FLinearColor Soil(0.24f, 0.16f, 0.08f);
					const FLinearColor Plant = FMath::Lerp(Soil, Shift(Color, R.GreenHue),
						FMath::Min(1.f, 0.37f + Canopy * 1.35f));
					Color = FMath::Lerp(Color, Plant, Vegetated);
					Color = FMath::Lerp(Color, FLinearColor(0.66f, 0.385f, 0.138f),
						Warm * (1.f - Wetness) * float(R.Aridity) * 0.44f);
					// Local sea-level temperature depresses the snow line
					// toward the poles. Exposed slopes retain less snow.
					const double SeaTemp = TempC + AltitudeAboveSeaM * 0.0065;
					const double Line = Planet.SnowLineMeters + (SeaTemp - 22.0) * 125.0
						+ 285.0 * (0.5 - Moisture) + 110.0 * Macro + 60.0 * Grain;
					const double Alpine = FMath::SmoothStep(Line - 530.0, Line + 530.0, AltitudeAboveSeaM);
					const double Cap = 1.0 - FMath::SmoothStep(-24.0, -10.0, SeaTemp);
					Snow = float(FMath::Max(Alpine, Cap));
				}
				const float Coast = 1.f - FMath::SmoothStep(12.f, R.IsLayered()
					? FMath::Clamp(float(Planet.BeachHeightMeters), 13.f, 72.f) : 230.f, float(AltitudeAboveSeaM));
				const float Wet = 1.f - FMath::SmoothStep(0.f, 24.f, float(AltitudeAboveSeaM));
				const FLinearColor Sand = FMath::Lerp(Shift(Planet.BeachColor, R.BeachHue), FLinearColor(0.26f,0.19f,0.11f), Wet);
				Color = FMath::Lerp(Color, Sand, 0.58f * Coast * (1.f - Cliff) * (1.f - Snow));
				const float Talus = FMath::SmoothStep(0.002f, 0.046f, float(Slope)) * (1.f - Cliff);
				const FLinearColor Stone = FMath::Lerp(FLinearColor(0.29f,0.23f,0.16f), Shift(Planet.RockColor, R.RockHue), Cliff);
				const float Exposure = FMath::Clamp(0.46f * Talus + 0.90f * Cliff, 0.f, 1.f);
				Color = FMath::Lerp(Color, Stone, Exposure);
				Color *= 1.f + float(R.TintStrength) * (0.21f * Macro + 0.13f * Grain);
				Rock = FMath::Max(Rock, Exposure);
				Snow *= 1.f - 0.8f * Cliff;
				if (R.IsLayered()) { Color = FMath::Lerp(Color, Ice, Snow); }
			}
			Color *= float(R.Albedo);
			Color.A = 1.f;
		}
		Result.Color = Color;
		Result.bWater = false;
		Result.RockWeight = Rock * (1.0f - Snow);
		Result.SnowWeight = Snow;
		Result.GrassWeight = (1.0f - Rock) * (1.0f - Snow);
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
	Result.RockWeight = static_cast<float>(RockW * (1.0 - SnowW));
	Result.SnowWeight = static_cast<float>(SnowW);
	Result.WaterWeight = 0.0f;
	Result.GrassWeight = static_cast<float>(
		(1.0 - RockW) * (1.0 - SnowW));
	return Result;
}

UMaterialInterface* CosmPlanetVisual::ResolveSurfaceMaterial(
	const UPlanetDefinition* Planet, bool* OutWeights, bool* OutGeometryDetail)
{
	if (OutWeights) { *OutWeights = false; }
	if (OutGeometryDetail) { *OutGeometryDetail = false; }
	if (Planet && !Planet->WeightMaterial.IsNull())
	{
		if (UMaterialInterface* WeightMat = Planet->WeightMaterial.LoadSynchronous())
		{
			if (OutWeights) { *OutWeights = true; }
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

	// Stock PBR terrain master: vertex colour stays the biome/relief tint and
	// UV1..UV3 carry body-fixed detail coordinates + relief masks.
	if (CVarPlanetPbrMaterial.GetValueOnGameThread() != 0)
	{
		static TWeakObjectPtr<UMaterialInterface> PbrTerrain;
		if (UMaterialInterface* Material = LoadCached(
			TEXT("/Game/Cosm/Materials/Planet/M_Cosm_Terrain_Blend.M_Cosm_Terrain_Blend"),
			PbrTerrain))
		{
			if (OutGeometryDetail) { *OutGeometryDetail = true; }
			return Material;
		}
	}

	// One-sided unlit vertex colours (the biome tint). The engine debug material
	// is two-sided and let the inner far shell veil the sky, so prefer the
	// project master and keep the engine asset only as a last resort.
	static TWeakObjectPtr<UMaterialInterface> VertexColorFallback;
	if (UMaterialInterface* Material = LoadCached(
		TEXT("/Game/Cosm/Materials/Planet/M_Cosm_Terrain_VertexColor.M_Cosm_Terrain_VertexColor"),
		VertexColorFallback))
	{
		return Material;
	}
	static TWeakObjectPtr<UMaterialInterface> VertexColor;
	if (UMaterialInterface* Material = LoadCached(
		TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"), VertexColor))
	{
		return Material;
	}

	static TWeakObjectPtr<UMaterialInterface> Default;
	return LoadCached(TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial"), Default);
}

UMaterialInterface* CosmPlanetVisual::ResolveOceanMaterial(
	const UPlanetDefinition* Planet, bool* OutWeights)
{
	if (OutWeights) { *OutWeights = false; }
	if (Planet && (!Planet->WeightMaterial.IsNull() || !Planet->TerrainMaterial.IsNull()))
	{
		// Explicit per-planet overrides keep their existing contract.
		return ResolveSurfaceMaterial(Planet, OutWeights);
	}
	if (CVarPlanetPbrMaterial.GetValueOnGameThread() != 0)
	{
		static TWeakObjectPtr<UMaterialInterface> PbrOcean;
		if (UMaterialInterface* Material = LoadCached(
			TEXT("/Game/Cosm/Materials/Planet/M_Cosm_Ocean.M_Cosm_Ocean"), PbrOcean))
		{
			return Material;
		}
	}
	return ResolveSurfaceMaterial(Planet, OutWeights);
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

FVector CosmPlanetVisual::TerrainNormal(const UCosmTerrainSampler& Sampler, const FVector& Up)
{
	const double R = Sampler.GetDatumRadiusMeters();
	// Continuous tangent frame away from the south pole, with no latitude switch.
	const FQuat Frame = FQuat::FindBetweenNormals(FVector::UpVector, Up);
	const FVector East = Frame.GetAxisX();
	const FVector North = Frame.GetAxisY();
	constexpr double StepM = 8.0;
	const double Ang = StepM / FMath::Max(R, 1.0);
	auto SampleH = [&Sampler](const FVector& Dir)
	{
		return Sampler.GetHeightMeters(Dir.GetSafeNormal());
	};
	const double Hx1 = SampleH(Up + East * Ang);
	const double Hx0 = SampleH(Up - East * Ang);
	const double Hy1 = SampleH(Up + North * Ang);
	const double Hy0 = SampleH(Up - North * Ang);
	return (Up
		- East * ((Hx1 - Hx0) / (2.0 * StepM))
		- North * ((Hy1 - Hy0) / (2.0 * StepM))).GetSafeNormal();
}

double CosmPlanetVisual::ShellSlope(const UPlanetDefinition& Planet, const UCosmTerrainSampler& Sampler,
	const FVector& Up, bool bWater)
{
	if (bWater) { return 0.0; }
	const auto& Profile = Planet.SurfaceProfile;
	if (Profile.bEnabled && !Profile.HeightColors.IsEmpty()
		&& Profile.StyleId != TEXT("earthlike") && Profile.StyleId != TEXT("regolith")) { return 0.0; }
	return 1.0 - (TerrainNormal(Sampler, Up) | Up);
}
