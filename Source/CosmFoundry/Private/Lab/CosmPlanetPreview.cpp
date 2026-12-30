#include "CosmPlanetPreview.h"

#include "Async/ParallelFor.h"
#include "CosmEcology.h"
#include "CosmLaunchFootprint.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetVisual.h"
#include "CosmTileTerrain.h"

namespace
{
	bool SameTerrain(const FCosmPlanetRecipe& A, const FCosmPlanetRecipe& B)
	{
		if (A.Kind != B.Kind) { return false; }
		for (const auto& P : FCosmPlanetRecipe::Parameters())
		{
			if (A.*P.Field == B.*P.Field) { continue; }
			if (FCString::Strcmp(P.Group, TEXT("Palette")) == 0 || P.Field == &FCosmPlanetRecipe::MareTint
				|| P.Field == &FCosmPlanetRecipe::TintSeed || P.Field == &FCosmPlanetRecipe::Vegetation
				|| P.Field == &FCosmPlanetRecipe::Aridity || P.Field == &FCosmPlanetRecipe::SnowLine) { continue; }
			return false;
		}
		return true;
	}
}

void FCosmPlanetPreview::Prepare(UPlanetDefinition* Source, const FCosmPlanetRecipe& Recipe, const FCosmPlanetPreview* Prior)
{
	check(IsInGameThread());
	Started = FPlatformTime::Seconds();
	Planet.Reset(DuplicateObject<UPlanetDefinition>(Source, GetTransientPackage()));
	Planet->Shape = NewObject<UCosmNoiseStackDef>(Planet.Get());
	Recipe.Apply(*Planet);
	if (Prior && Prior->Pass != ECosmLabPass::Quick && Pass != ECosmLabPass::Full
		&& Prior->HalfSpanM == HalfSpanM && (HalfSpanM == 0 || Prior->Anchor == Anchor)
		&& FMath::IsNearlyEqual(Prior->ReliefExaggeration, ReliefExaggeration)
		&& SameTerrain(Recipe, Prior->Planet->Recipe))
	{
		// No height resampling for palette sliders, relighting and diagnostic layers.
		Pass = ECosmLabPass::Fine;
		bRecolor = true;
		Samples = Prior->Samples;
		Stats = Prior->Stats;
		if (Prior->Pass == ECosmLabPass::Full && Prior->Sun == Sun
			&& Recipe.CacheKey() == Prior->Planet->Recipe.CacheKey())
		{
			// A diagnostic overlay does not invalidate site or district results.
			Pass = ECosmLabPass::Full;
			Grid.Reset(Prior->Grid.Get());
			Rules.Reset(Prior->Rules.Get());
		}
		else { Stats.Sites = 0; }
		Sampler.Reset(Prior->Sampler.Get());
		Ecology = Prior->Ecology;
		Vertices = Prior->Vertices;
		Triangles = Prior->Triangles;
		return;
	}
	auto* Geo = NewObject<UCosmPlanetGeography>(Planet.Get());
	Geo->InitializeForPlanet(*Planet, Pass == ECosmLabPass::Quick);
	Ecology = Geo->EnsureEcologyField(
		Pass == ECosmLabPass::Quick ? 112 : (Pass == ECosmLabPass::Fine ? 256 : 0));
	Sampler.Reset(CreateNoiseTerrainSamplerForPlanet(Planet.Get(), Planet.Get(), Geo));
	if (Pass == ECosmLabPass::Full)
	{
		Grid.Reset(NewObject<UCosmHexGrid>());
		Grid->Build(UCosmHexGrid::ComputeFrequency(Planet->RadiusMeters, Planet->ColonyTileSpanM));
		Rules.Reset(UCosmTileRuleset::CreateStockVariant(Planet.Get(), Planet->ColonyRulesetId));
	}
}

FVector FCosmPlanetPreview::Direction(double LatDeg, double LonDeg)
{
	return FRotator(LatDeg, LonDeg, 0).Vector();
}

bool FCosmPlanetPreview::SampleEcology(const FVector& Dir, FCosmEcologySample& Out) const
{
	return Ecology.IsValid() && Ecology->SampleDir(Dir, Out);
}

FLinearColor FCosmPlanetPreview::Shade(const FSample& Sample) const
{
	const FVector& Dir = Sample.Dir;
	const double H = Sample.AboveSeaM;
	const auto* Geo = Sampler->Geography.Get();
	const bool Sea = Planet->bHasOcean && H < 0;
	const auto& Recipe = Planet->Recipe;
	if (Layer == ECosmLabLayer::Height)
	{
		const float T = FMath::Clamp(float(H / (Recipe.IsMoon() ? 3200 : 7600)), -1.f, 1.f);
		return T < 0 ? FMath::Lerp(FLinearColor(0.06f, 0.38f, 0.55f), FLinearColor(0.01f, 0.01f, 0.06f), -T)
			: FMath::Lerp(FLinearColor(0.08f, 0.27f, 0.12f), FLinearColor(1.f, 0.82f, 0.53f), FMath::Sqrt(T));
	}
	if (Layer == ECosmLabLayer::Structure)
	{
		if (Recipe.IsMoon()) { return FLinearColor::White * float(1.0 - Recipe.MareWeight(Dir) * 0.9); }
		return FLinearColor::MakeFromHSV8(uint8(Geo->PlateIndex(Dir) * 97), 180, Sea ? 115 : 225);
	}
	if (Layer == ECosmLabLayer::Water || Layer == ECosmLabLayer::Heat)
	{
		double Temp, Moist;
		Geo->EvalClimate(Dir, H, Temp, Moist);
		return Layer == ECosmLabLayer::Water
			? FMath::Lerp(FLinearColor(0.54f, 0.26f, 0.04f), FLinearColor(0.02f, 0.45f, 0.91f), float(Moist))
			: FMath::Lerp(FLinearColor(0.025f, 0.26f, 0.95f), FLinearColor(1.f, 0.13f, 0.025f),
				FMath::Clamp(float((Temp + 40) / 80), 0.f, 1.f));
	}
	if (Layer == ECosmLabLayer::Biome)
	{
		return CosmPlanetVisual::SampleBiomeTint(*Planet, Dir, H, Geo);
	}
	if (Layer == ECosmLabLayer::Rainfall)
	{
		FCosmEcologySample Eco;
		if (!SampleEcology(Dir, Eco)) { return FLinearColor(0.02f, 0.025f, 0.03f, 1.f); }
		const float P = FMath::Clamp(float(Eco.Precipitation01), 0.f, 1.f);
		const float M = FMath::Clamp(float(Eco.Moisture01), 0.f, 1.f);
		const FLinearColor Dry(0.38f, 0.20f, 0.07f, 1.f);
		const FLinearColor Wet(0.025f, 0.34f, 0.72f, 1.f);
		FLinearColor C = FMath::Lerp(Dry, Wet, FMath::Sqrt(P));
		return FMath::Lerp(C, FLinearColor(0.02f, 0.02f, 0.06f, 1.f), FMath::Clamp(-H / 4000.0, 0.0, 1.0) * 0.55f)
			* (0.85f + 0.15f * M);
	}
	if (Layer == ECosmLabLayer::Hydrology)
	{
		FCosmEcologySample Eco;
		const bool bEco = SampleEcology(Dir, Eco);
		if (Sea) { return FLinearColor(0.012f, 0.045f, 0.12f, 1.f); }
		if (!bEco) { return FLinearColor(0.05f, 0.05f, 0.05f, 1.f); }
		const float River = FMath::Clamp(float(Eco.River01), 0.f, 1.f);
		const float Lake = FMath::Clamp(float(Eco.Lake01), 0.f, 1.f);
		const float Flow = FMath::Clamp(float(Eco.Flow01), 0.f, 1.f);
		FLinearColor C = FMath::Lerp(FLinearColor(0.24f, 0.22f, 0.19f, 1.f),
			FLinearColor(0.55f, 0.68f, 0.52f, 1.f), Flow * 0.55f);
		C = FMath::Lerp(C, FLinearColor(0.02f, 0.36f, 0.78f, 1.f), FMath::SmoothStep(0.12f, 0.75f, River));
		C = FMath::Lerp(C, FLinearColor(0.05f, 0.16f, 0.48f, 1.f), FMath::SmoothStep(0.10f, 0.70f, Lake));
		return C;
	}
	if (Layer == ECosmLabLayer::Biomass)
	{
		if (Sea) { return FLinearColor(0.01f, 0.035f, 0.09f, 1.f); }
		FCosmEcologySample Eco;
		if (!SampleEcology(Dir, Eco)) { return FLinearColor(0.08f, 0.07f, 0.06f, 1.f); }
		const auto Habitat = CosmEcology::Evaluate(*Planet, Dir * Planet->RadiusMeters,
			H, Eco.TempC, Eco.Moisture01, Eco.Slope01, &Eco);
		FLinearColor C(0.36f, 0.28f, 0.17f, 1.f);
		C = FMath::Lerp(C, FLinearColor(0.32f, 0.42f, 0.12f, 1.f), FMath::Clamp(Habitat.Grass * 1.15f, 0.f, 1.f));
		C = FMath::Lerp(C, FLinearColor(0.035f, 0.17f, 0.06f, 1.f), FMath::Clamp(Habitat.Trees * 1.2f, 0.f, 1.f));
		C = FMath::Lerp(C, FLinearColor(0.03f, 0.26f, 0.20f, 1.f), FMath::Clamp(Habitat.Wetland * 1.1f, 0.f, 1.f));
		C = FMath::Lerp(C, FLinearColor(0.72f, 0.78f, 0.82f, 1.f), FMath::Clamp(Habitat.Cold * 0.55f, 0.f, 0.55f));
		return C;
	}
	const FVector& N = Sample.Normal;
	const double Slope = FMath::Clamp(1.0 - (N | Dir), 0.0, 1.0);
	if (Layer == ECosmLabLayer::Slope)
	{
		if (Sea) { return FLinearColor(0.02f, 0.07f, 0.16f); }
		const double Degrees = FMath::RadiansToDegrees(FMath::Acos(1.0 - Slope));
		return FMath::Lerp(FLinearColor(0.04f, 0.46f, 0.30f), FLinearColor(1.f, 0.08f, 0.02f),
			FMath::Clamp(float(Degrees / 30.0), 0.f, 1.f));
	}
	const auto Natural = CosmPlanetVisual::ResolveSurfaceColor(*Planet, Dir, H, Slope, Geo);
	const double Light = bFlatLight ? 1.0 : 0.17 + 1.04 * FMath::Max(0.0, N | Sun);
	FLinearColor Color = CosmPlanetVisual::HabitatTint(*Planet, Geo, Dir, H, Slope, Natural.Color) * float(Light);
	Color.A = 1;
	return Color;
}

void FCosmPlanetPreview::Generate()
{
	if (bRecolor)
	{
		Colors.SetNumUninitialized(Samples->Num());
		ParallelFor(Colors.Num(), [this](int32 I)
		{
			Colors[I] = Shade((*Samples)[I]);
			Colors[I].A = 1;
		});
		bValid = true;
		ElapsedMs = 1000 * (FPlatformTime::Seconds() - Started);
		return;
	}
	const int32 Rows = Pass == ECosmLabPass::Quick ? 64 : (Pass == ECosmLabPass::Fine ? 256 : 480);
	const bool Local = HalfSpanM > 0;
	const int32 Cols = Local ? Rows : Rows * 2;
	const int32 Stride = Cols + 1;
	const double Radius = Planet->RadiusMeters;
	const FVector East = FRotator(0, Anchor.Rotation().Yaw + 90.0, 0).Vector();
	const FVector North = Anchor ^ East;
	const double ReliefScale = FMath::Clamp(ReliefExaggeration, 1.0, 32.0);
	auto VisualHeightM = [this, ReliefScale](double RawHeightM) -> double
	{
		if (Planet->bHasOcean)
		{
			// Keep the sea surface at its true datum and exaggerate land relief.
			return Planet->SeaLevelMeters
				+ FMath::Max(0.0, RawHeightM - Planet->SeaLevelMeters) * ReliefScale;
		}
		return RawHeightM * ReliefScale;
	};
	const double Center = Sampler->GetHeightMeters(Anchor);
	const double CenterM = VisualHeightM(Center);
	Vertices.SetNumUninitialized(Stride * (Rows + 1));
	Samples = MakeShared<TArray<FSample>>();
	Samples->SetNumUninitialized(Vertices.Num());
	Colors.SetNumUninitialized(Vertices.Num());
	Triangles.SetNumUninitialized(Cols * Rows * 6);
	ParallelFor(Rows + 1, [&](int32 Y)
	{
		const double V = 2.0 * Y / Rows - 1.0;
		for (int32 X = 0; X <= Cols; ++X)
		{
			const double U = 2.0 * X / Cols - 1.0;
			const FVector D = Local ? (Anchor + (East * U + North * V) * (HalfSpanM / Radius)).GetSafeNormal()
				: Direction(90 * V, 180 * U);
			const int32 I = X + Y * Stride;
			const double H = Sampler->GetHeightMeters(D);
			const double TopM = VisualHeightM(H);
			if (Local)
			{
				const FVector DeltaM = D * (Radius + TopM) - Anchor * (Radius + CenterM);
				Vertices[I] = FVector(DeltaM | East, DeltaM | North, DeltaM | Anchor) * (1000.0 / HalfSpanM);
			}
			else { Vertices[I] = D * (1000.0 * (1.0 + TopM / Radius)); }
			FSample& Point = (*Samples)[I];
			Point.Dir = D;
			Point.AboveSeaM = H - Planet->SeaLevelMeters;
			Point.Normal = Pass == ECosmLabPass::Quick || (Planet->bHasOcean && Point.AboveSeaM < 0)
				? D : CosmPlanetVisual::TerrainNormal(*Sampler, D);
			Colors[I] = Shade(Point);
			Colors[I].A = 1;
			if (X < Cols && Y < Rows)
			{
				int32* T = Triangles.GetData() + (Y * Cols + X) * 6;
				// ProceduralMeshComponent culls the counter-clockwise side in UE.
				T[0] = I; T[1] = I + Stride; T[2] = I + 1;
				T[3] = I + 1; T[4] = I + Stride; T[5] = I + 1 + Stride;
			}
		}
	});
	if (Pass != ECosmLabPass::Quick) { Analyze(); }
	bValid = !Vertices.ContainsByPredicate([](const FVector& V) { return V.ContainsNaN(); });
	ElapsedMs = 1000 * (FPlatformTime::Seconds() - Started);
}

bool FCosmPlanetPreview::District(const FVector& Dir, double& Slope, double& Area) const
{
	if (!Grid.IsValid() || !Rules.IsValid()) { return false; }
	FCosmTileContext Context;
	Context.Planet = Planet.Get();
	Context.Ruleset = Rules.Get();
	Context.PlanetSeed = int32(Planet->Recipe.NoiseSeed);
	if (!CosmSampleTileTerrain(*Planet, *Sampler, Sampler->Geography, *Grid, Grid->FindCellAtDir(Dir), Context.Terrain))
	{
		return false;
	}
	FCosmTileAttributes Tile;
	Rules->Evaluate(Context, Tile);
	Slope = Context.Terrain.MeanSlopeDeg;
	Area = 0.6 * Context.Terrain.AreaM2 * Tile.BuildableFraction;
	return Tile.Terrain != ECosmTileTerrain::Ocean && Area >= 1200;
}

void FCosmPlanetPreview::Analyze()
{
	const int32 Count = Pass == ECosmLabPass::Full ? 32768 : 4096;
	int32 Land = 0;
	for (int32 I = 0; I < Count; ++I)
	{
		const double Z = 1.0 - 2.0 * (I + 0.5) / Count;
		const double R = FMath::Sqrt(1.0 - Z * Z);
		const double A = I * 2.399963229728653 + 0.74;
		const FVector D(R * FMath::Cos(A), R * FMath::Sin(A), Z);
		const double H = Sampler->GetHeightMeters(D) - Planet->SeaLevelMeters;
		Stats.LowM = FMath::Min(Stats.LowM, H);
		Stats.HighM = FMath::Max(Stats.HighM, H);
		if (Planet->bHasOcean && H < 0) { continue; }
		++Land;
		const double Slope = FMath::RadiansToDegrees(FMath::Acos(CosmPlanetVisual::TerrainNormal(*Sampler, D) | D));
		++Stats.SlopeBins[Slope < 5 ? 0 : (Slope < 15 ? 1 : (Slope < 30 ? 2 : 3))];
		if (Slope > Stats.MaxSlopeDeg) { Stats.Steepest = D; Stats.MaxSlopeDeg = Slope; }
	}
	Stats.Ocean = 1.0 - double(Land) / Count;
	for (double& Bin : Stats.SlopeBins) { Bin = 100.0 * Bin / FMath::Max(1, Land); }
	if (Ecology.IsValid())
	{
		const FCosmEcologyFieldStats& ES = Ecology->GetStats();
		Stats.ForestFraction = ES.ForestFraction;
		Stats.WetlandFraction = ES.WetlandFraction;
		Stats.RiverFraction = ES.RiverCellFraction;
	}

	if (Pass != ECosmLabPass::Full || !Planet->bHasOcean) { return; }
	// Same four latitude rings as the VAB. The lab uses the preview sun,
	// not an orbital epoch, so this is a suitability test, not a reserved pad.
	double Best = DBL_MAX;
	for (int32 Lat : {0, 2, -2, 4})
	{
		for (int32 Lon = -74; Lon <= 74; Lon += 2)
		{
			const FVector D = Direction(Lat, Sun.Rotation().Yaw + Lon);
			double Height, Mean, Area;
			if (!CosmLaunchFootprint(*Planet, *Sampler, D, 4200, Height) || !District(D, Mean, Area)) { continue; }
			++Stats.Sites;
			const double Score = FMath::Abs(Lon) + Height / 50.0;
			if (Score < Best) { Stats.Launch = D; Best = Score; }
		}
	}
}

FString FCosmPlanetPreview::Probe(const FVector& Dir) const
{
	const double H = Sampler->GetHeightMeters(Dir) - Planet->SeaLevelMeters;
	double Temp, Moist, Rain;
	Sampler->Geography->EvalClimate(Dir, H, Temp, Moist, &Rain);
	const auto* Biome = Planet->SelectBiome(Temp, Moist, H);
	const double Slope = FMath::RadiansToDegrees(FMath::Acos(CosmPlanetVisual::TerrainNormal(*Sampler, Dir) | Dir));
	FString Out = FString::Printf(TEXT("Elevation    %+.1f m\nSlope (8 m)    %.2f deg\nClimate    %.1f C   /   %.0f%%\nRain index    %.2f\nSurface    %s"),
		H, Slope, Temp, 100 * Moist, Rain, Biome ? *Biome->BiomeId.ToString() : TEXT("Unclassified"));
	FCosmEcologySample Eco;
	if (SampleEcology(Dir, Eco))
	{
		const auto Habitat = CosmEcology::Evaluate(*Planet, Dir * Planet->RadiusMeters,
			H, Eco.TempC, Eco.Moisture01, Eco.Slope01, &Eco);
		Out += FString::Printf(TEXT("\nPrecip field  %.0f%%\nSoil moisture %.0f%%\nRiver / lake  %.2f / %.2f\nBiomass  trees %.0f%%  grass %.0f%%"),
			100.0 * Eco.Precipitation01, 100.0 * Eco.Moisture01,
			Eco.River01, Eco.Lake01, 100.0 * Habitat.Trees, 100.0 * Habitat.Grass);
	}
	if (Grid.IsValid())
	{
		double Mean = 0, Area = 0;
		const bool Suitable = District(Dir, Mean, Area);
		Out += FString::Printf(TEXT("\n\nDistrict slope   %.2f deg\nBuildable    %.2f km2\nBase area   %s"),
			Mean, Area / 1.e6, Suitable ? TEXT("OK") : TEXT("Limited"));
	}
	return Out;
}
