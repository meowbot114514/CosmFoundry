#include "CosmPlanetRecipe.h"

#include "CosmPlanetTypes.h"
#include "CosmLayerNoise.h"

TConstArrayView<FCosmPlanetParameter> FCosmPlanetRecipe::Parameters()
{
	static const FCosmPlanetParameter List[] = {
		{TEXT("noiseSeed"), TEXT("Master"), TEXT("Seeds"), EKind::Legacy, &FCosmPlanetRecipe::NoiseSeed, 1, 999999999, 1, true},
		{TEXT("landSeed"), TEXT("Foundation"), TEXT("Seeds"), EKind::Legacy, &FCosmPlanetRecipe::LandSeed, 0, 999999999, 1, false},
		{TEXT("coastSeed"), TEXT("Coast / maria"), TEXT("Seeds"), EKind::Legacy, &FCosmPlanetRecipe::CoastSeed, 0, 999999999, 1, false},
		{TEXT("rangeSeed"), TEXT("Ranges / basins"), TEXT("Seeds"), EKind::Legacy, &FCosmPlanetRecipe::RangeSeed, 0, 999999999, 1, false},
		{TEXT("hillSeed"), TEXT("Hills / craters"), TEXT("Seeds"), EKind::Legacy, &FCosmPlanetRecipe::HillSeed, 0, 999999999, 1, false},
		{TEXT("detailSeed"), TEXT("Fine relief"), TEXT("Seeds"), EKind::Legacy, &FCosmPlanetRecipe::DetailSeed, 0, 999999999, 1, false},
		{TEXT("tintSeed"), TEXT("Surface tint"), TEXT("Seeds"), EKind::Legacy, &FCosmPlanetRecipe::TintSeed, 0, 999999999, 1, false},
		{TEXT("oceanFraction"), TEXT("Ocean share"), TEXT("Continents"), EKind::Earth, &FCosmPlanetRecipe::OceanFraction, 0.05, 0.95, 0.01, true},
		{TEXT("tectonicPlates"), TEXT("Plate count"), TEXT("Continents"), EKind::Earth, &FCosmPlanetRecipe::TectonicPlates, 4, 64, 1, true},
		{TEXT("continentalFraction"), TEXT("Land plate odds"), TEXT("Continents"), EKind::Earth, &FCosmPlanetRecipe::ContinentalFraction, 0.05, 0.95, 0.01, true},
		{TEXT("clustering"), TEXT("Clustering"), TEXT("Continents"), EKind::Earth, &FCosmPlanetRecipe::Clustering, 0, 1, 0.01, false},
		{TEXT("coastWarp"), TEXT("Coast complexity"), TEXT("Continents"), EKind::Earth, &FCosmPlanetRecipe::CoastWarp, 0, 1.6, 0.01, false},
		{TEXT("islands"), TEXT("Island abundance"), TEXT("Continents"), EKind::Earth, &FCosmPlanetRecipe::Islands, 0, 1, 0.01, false},
		{TEXT("islandSize"), TEXT("Island scale"), TEXT("Continents"), EKind::Earth, &FCosmPlanetRecipe::IslandSize, 0.3, 3, 0.05, false},
		{TEXT("shelf"), TEXT("Shelf width"), TEXT("Continents"), EKind::Earth, &FCosmPlanetRecipe::Shelf, 0.1, 3, 0.05, false},
		{TEXT("mountainM"), TEXT("Mountain lift (m)"), TEXT("Landforms"), EKind::Earth, &FCosmPlanetRecipe::MountainM, 0, 12000, 50, false},
		{TEXT("beltWidth"), TEXT("Belt width"), TEXT("Landforms"), EKind::Earth, &FCosmPlanetRecipe::BeltWidth, 0.2, 3, 0.05, false},
		{TEXT("ranges"), TEXT("Range coverage"), TEXT("Landforms"), EKind::Earth, &FCosmPlanetRecipe::Ranges, 0, 1, 0.01, false},
		{TEXT("sharpness"), TEXT("Peak sharpness"), TEXT("Landforms"), EKind::Earth, &FCosmPlanetRecipe::Sharpness, 0.5, 4, 0.05, false},
		{TEXT("plateau"), TEXT("Plateau lift"), TEXT("Landforms"), EKind::Earth, &FCosmPlanetRecipe::Plateau, 0, 1, 0.01, false},
		{TEXT("plains"), TEXT("Lowland extent"), TEXT("Landforms"), EKind::Earth, &FCosmPlanetRecipe::Plains, 0, 1, 0.01, false},
		{TEXT("hillM"), TEXT("Hill relief (m)"), TEXT("Landforms"), EKind::Earth, &FCosmPlanetRecipe::HillM, 0, 1200, 5, false},
		{TEXT("maria"), TEXT("Dark plains"), TEXT("Highlands"), EKind::Moon, &FCosmPlanetRecipe::Maria, 0, 1, 0.01, false},
		{TEXT("highlandM"), TEXT("Highlands (m)"), TEXT("Highlands"), EKind::Moon, &FCosmPlanetRecipe::HighlandM, 0, 4000, 25, false},
		{TEXT("mareTint"), TEXT("Basalt darkness"), TEXT("Highlands"), EKind::Moon, &FCosmPlanetRecipe::MareTint, 0, 0.9, 0.01, false},
		{TEXT("basins"), TEXT("Basin density"), TEXT("Impacts"), EKind::Moon, &FCosmPlanetRecipe::Basins, 0, 1, 0.01, false},
		{TEXT("craters"), TEXT("Crater density"), TEXT("Impacts"), EKind::Moon, &FCosmPlanetRecipe::Craters, 0, 1, 0.01, false},
		{TEXT("pits"), TEXT("Pit density"), TEXT("Impacts"), EKind::Moon, &FCosmPlanetRecipe::Pits, 0, 1, 0.01, false},
		{TEXT("diameter"), TEXT("Diameter scale"), TEXT("Impacts"), EKind::Moon, &FCosmPlanetRecipe::Diameter, 0.5, 2, 0.05, false},
		{TEXT("depth"), TEXT("Depth scale"), TEXT("Impacts"), EKind::Moon, &FCosmPlanetRecipe::Depth, 0, 2, 0.05, false},
		{TEXT("rim"), TEXT("Rim lift"), TEXT("Impacts"), EKind::Moon, &FCosmPlanetRecipe::Rim, 0, 2, 0.05, false},
		{TEXT("age"), TEXT("Erosion"), TEXT("Impacts"), EKind::Moon, &FCosmPlanetRecipe::Age, 0, 1, 0.01, false},
		{TEXT("roughness"), TEXT("Roughness"), TEXT("Detail"), EKind::Legacy, &FCosmPlanetRecipe::Roughness, 0, 3, 0.05, false},
		{TEXT("baseTemperature"), TEXT("Equator (C)"), TEXT("Climate"), EKind::Earth, &FCosmPlanetRecipe::BaseTemperature, -40, 65, 1, true},
		{TEXT("polarDrop"), TEXT("Polar drop (C)"), TEXT("Climate"), EKind::Earth, &FCosmPlanetRecipe::PolarDrop, 0, 100, 1, false},
		{TEXT("humidity"), TEXT("Humidity bias"), TEXT("Climate"), EKind::Earth, &FCosmPlanetRecipe::Humidity, -0.8, 0.8, 0.01, false},
		{TEXT("windStrength"), TEXT("Wind strength"), TEXT("Climate"), EKind::Earth, &FCosmPlanetRecipe::WindStrength, 0.2, 2, 0.05, false, true, 1},
		{TEXT("oceanEvaporation"), TEXT("Ocean evaporation"), TEXT("Climate"), EKind::Earth, &FCosmPlanetRecipe::OceanEvaporation, 0.2, 2, 0.05, false, true, 1},
		{TEXT("rainShadow"), TEXT("Rain shadow"), TEXT("Climate"), EKind::Earth, &FCosmPlanetRecipe::RainShadow, 0.2, 2, 0.05, false, true, 1},
		{TEXT("snowLine"), TEXT("Snow line (m)"), TEXT("Climate"), EKind::Earth, &FCosmPlanetRecipe::SnowLine, 500, 10500, 50, true},
		{TEXT("vegetation"), TEXT("Vegetation cover"), TEXT("Climate"), EKind::Earth, &FCosmPlanetRecipe::Vegetation, 0, 1, 0.01, false},
		{TEXT("aridity"), TEXT("Desert tint"), TEXT("Climate"), EKind::Earth, &FCosmPlanetRecipe::Aridity, 0, 1, 0.01, false},
		{TEXT("wetlandBias"), TEXT("Wetland cover"), TEXT("Hydrology"), EKind::Earth, &FCosmPlanetRecipe::WetlandBias, 0, 2, 0.05, false, true, 1},
		{TEXT("riverDensity"), TEXT("River density"), TEXT("Hydrology"), EKind::Earth, &FCosmPlanetRecipe::RiverDensity, 0.25, 3, 0.05, false, true, 1},
		{TEXT("lakeAbundance"), TEXT("Lake abundance"), TEXT("Hydrology"), EKind::Earth, &FCosmPlanetRecipe::LakeAbundance, 0.25, 3, 0.05, false, true, 1},
		{TEXT("seaHue"), TEXT("Sea hue shift"), TEXT("Palette"), EKind::Earth, &FCosmPlanetRecipe::SeaHue, -180, 180, 1, false},
		{TEXT("beachHue"), TEXT("Beach hue shift"), TEXT("Palette"), EKind::Earth, &FCosmPlanetRecipe::BeachHue, -180, 180, 1, false},
		{TEXT("rockHue"), TEXT("Rock hue shift"), TEXT("Palette"), EKind::Earth, &FCosmPlanetRecipe::RockHue, -180, 180, 1, false},
		{TEXT("greenHue"), TEXT("Plant hue shift"), TEXT("Palette"), EKind::Earth, &FCosmPlanetRecipe::GreenHue, -180, 180, 1, false},
		{TEXT("snowTint"), TEXT("Ice warmth"), TEXT("Palette"), EKind::Earth, &FCosmPlanetRecipe::SnowTint, -1, 1, 0.01, false},
		{TEXT("albedo"), TEXT("Brightness"), TEXT("Palette"), EKind::Legacy, &FCosmPlanetRecipe::Albedo, 0.35, 1.8, 0.01, false},
		{TEXT("tintStrength"), TEXT("Grain"), TEXT("Palette"), EKind::Legacy, &FCosmPlanetRecipe::TintStrength, 0, 2, 0.05, false},
		{TEXT("frequency"), TEXT("Detail frequency"), TEXT("Advanced"), EKind::Legacy, &FCosmPlanetRecipe::Frequency, 12, 300, 1, false},
		{TEXT("octaves"), TEXT("Octaves"), TEXT("Advanced"), EKind::Legacy, &FCosmPlanetRecipe::Octaves, 1, 7, 1, false},
		{TEXT("gain"), TEXT("Gain"), TEXT("Advanced"), EKind::Legacy, &FCosmPlanetRecipe::Gain, 0.1, 0.8, 0.01, false},
		{TEXT("lacunarity"), TEXT("Lacunarity"), TEXT("Advanced"), EKind::Legacy, &FCosmPlanetRecipe::Lacunarity, 1.1, 2.6, 0.05, false},
		{TEXT("warp"), TEXT("Detail warp"), TEXT("Advanced"), EKind::Legacy, &FCosmPlanetRecipe::Warp, 0, 1, 0.01, false},
		{TEXT("seaLevel"), TEXT("Sea datum (m)"), TEXT("Advanced"), EKind::Earth, &FCosmPlanetRecipe::SeaLevel, -8000, 8000, 10, true},
	};
	return MakeArrayView(List);
}

void FCosmPlanetRecipe::Apply(UPlanetDefinition& Planet) const
{
	Planet.Recipe = *this;
	if (Planet.Shape) { Planet.Shape->BaseSeed = int64(NoiseSeed); }
	if (!IsMoon())
	{
		Planet.OceanFraction = OceanFraction;
		Planet.TectonicPlateCount = int32(TectonicPlates);
		Planet.ContinentalPlateFraction = ContinentalFraction;
		Planet.SeaLevelMeters = SeaLevel;
		Planet.BaseTemperatureC = BaseTemperature;
		Planet.SnowLineMeters = SnowLine;
	}
}

FString FCosmPlanetRecipe::CacheKey() const
{
	if (!IsLayered()) { return {}; }
	FString Result = FString::Printf(TEXT("|gen%d.%d.r3"), Version, int32(Kind));
	for (const auto& P : Parameters())
	{
		if (!P.Supports(*this)) { continue; }
		if (P.bOptional && (this->*P.Field) == P.Default) { continue; }
		Result += FString::Printf(TEXT("|%s=%.17g"), P.Key, this->*P.Field);
	}
	return Result;
}

double FCosmPlanetRecipe::Detail(const FVector& Up) const
{
	const int32 Seed = Resolve(DetailSeed) + 701;
	FVector P = Up * Frequency;
	P += FVector(CosmLayerNoise::Sample(P.X, P.Y, P.Z, Seed),
		CosmLayerNoise::Sample(P.X, P.Y, P.Z, Seed + 1),
		CosmLayerNoise::Sample(P.X, P.Y, P.Z, Seed + 2)) * Warp;
	return Roughness * CosmLayerNoise::Fractal(P, int32(Octaves), Lacunarity, Gain, Seed + 3);
}

double FCosmPlanetRecipe::MareField(const FVector& Up) const
{
	return CosmLayerNoise::Fractal(Up * 2.7, 4, 2.1, 0.46, Resolve(CoastSeed) + 911);
}

double FCosmPlanetRecipe::MareWeight(const FVector& Up) const
{
	const double Field = MareField(Up);
	const double Threshold = 1.18 - 2.36 * Maria;
	return FMath::SmoothStep(Threshold - 0.18, Threshold + 0.18, Field);
}

double FCosmPlanetRecipe::LunarElevationM(const FVector& Up, double RadiusM) const
{
	const double Mare = MareWeight(Up);
	const int32 Seed = Resolve(LandSeed);
	const double Bed = HighlandM * (0.35 + CosmLayerNoise::Fractal(Up * 3.2, 5, 2.0, 0.52, Seed + 55));
	// Grid spacing follows radius. Diameter and fill probability are separate controls.
	auto Impacts = [&](double Cells, double Density, double Ratio, int32 LayerSeed)
	{
		return CosmNoise::ImpactReliefM(Up, RadiusM, Cells / Diameter, Density,
			Ratio * Depth, Rim, Age, LayerSeed);
	};
	const double Basin = Impacts(4.0, Basins, 0.021, Resolve(RangeSeed) + 71);
	const double Medium = Impacts(20.0, Craters, 0.052, Resolve(HillSeed) + 93);
	const double Small = Impacts(230.0, Pits, 0.095, Resolve(DetailSeed) + 108);
	return FMath::Lerp(Bed + Basin, -540.0 + 0.06 * Bed, Mare)
		+ (Medium + Small) * (1.0 - 0.64 * Mare) + Detail(Up) * (125.0 - 96.0 * Mare);
}
