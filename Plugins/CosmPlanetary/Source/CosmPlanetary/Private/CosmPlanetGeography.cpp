#include "CosmPlanetGeography.h"

#include "Async/ParallelFor.h"
#include "CosmNoise.h"
#include "CosmPlanetTypes.h"
#include "CosmLayerNoise.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"

void UCosmPlanetGeography::Initialize(
	int32 InSeed,
	int32 InPlateCount,
	double InContinentalFraction,
	double InRadiusM,
	double InSeaLevelM,
	double InBaseTemperatureC,
	bool bInHasOcean,
	double InOceanFraction,
	const FCosmPlanetRecipe& InRecipe,
	bool bQuick,
	bool bSkipClimate)
{
	Recipe = InRecipe;
	SourcePlanet.Reset();
	EcologyField.Reset();
	Seed = Recipe.IsLayered() ? Recipe.Resolve(Recipe.LandSeed) : InSeed;
	PlateCount = FMath::Clamp(InPlateCount, 4, 64);
	ContinentalFraction = FMath::Clamp(InContinentalFraction, 0.05, 0.95);
	RadiusM = FMath::Max(InRadiusM, 1000.0);
	SeaLevelM = InSeaLevelM;
	BaseTemperatureC = InBaseTemperatureC;
	bHasOcean = bInHasOcean;
	OceanFraction = bHasOcean ? FMath::Clamp(InOceanFraction, 0.05, 0.95) : 0.0;

	Plates.Reset();
	BuildPlates();
	bInitialized = Plates.Num() >= 2;

	SortedLandRawM.Reset();
	SortedLandTargetM.Reset();
	if (bInitialized)
	{
		if (!Recipe.IsMoon()) { BuildElevationDistribution(); }
		if (bSkipClimate)
		{
			bClimateReady = false;
			ClimateLon = 0;
			ClimateLat = 0;
			ClimateSeaTempC.Reset();
			ClimateMoisture.Reset();
			ClimateRain.Reset();
		}
		else { BuildClimateGrid(bQuick); }
	}
}

bool UCosmPlanetGeography::IsFoundationOcean(const FVector& LocalUnitDir) const
{
	if (!bInitialized || !bHasOcean || Recipe.IsMoon()) { return false; }
	if (Recipe.IsLayered()) { return RegionAt(LocalUnitDir).BaseM < RawSeaLevelM; }
	return IsOcean(LocalUnitDir);
}

TSharedPtr<FCosmPlanetEcologyField> UCosmPlanetGeography::EnsureEcologyField(int32 PreferredWidth) const
{
	if (!bInitialized || Recipe.Kind != FCosmPlanetRecipe::EKind::Earth)
	{
		return nullptr;
	}
	const int32 Derived = FMath::Clamp(FMath::RoundToInt(RadiusM / 4000.0), 64, 512) & ~1;
	const int32 Want = PreferredWidth > 0
		? (FMath::Clamp(PreferredWidth, 64, 512) & ~1) : Derived;
	if (EcologyField.IsValid() && EcologyField->GetWidth() >= Want)
	{
		return EcologyField;
	}
	const FString FieldKey = FString::Printf(
		TEXT("v%d|%s|R=%.17g|sea=%.17g|base=%.17g|seed=%d|plates=%d|cont=%.17g|ocean=%d|frac=%.17g"),
		FCosmPlanetEcologyField::CacheFormatVersion, *Recipe.CacheKey(),
		RadiusM, SeaLevelM, BaseTemperatureC, Seed, PlateCount,
		ContinentalFraction, bHasOcean ? 1 : 0, OceanFraction);
	const FString CachePath = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("CosmPlanetAssets"),
		FString::Printf(TEXT("Ecology_%08x_%dx%d.ecofield"),
			FCrc::StrCrc32(*FieldKey), Want, FMath::Max(Want / 2, 32)));
	if (Want >= 192)
	{
		TSharedPtr<FCosmPlanetEcologyField> Loaded = MakeShared<FCosmPlanetEcologyField>();
		if (Loaded->LoadFromFile(CachePath, FieldKey))
		{
			EcologyField = Loaded;
			return EcologyField;
		}
	}
	TSharedPtr<FCosmPlanetEcologyField> Built = MakeShared<FCosmPlanetEcologyField>();
	if (Built->Build(*this, SourcePlanet.Get(), Want))
	{
		if (Want >= 192)
		{
			Built->SaveToFile(CachePath, FieldKey);
		}
		EcologyField = Built;
		return EcologyField;
	}
	return nullptr;
}

void UCosmPlanetGeography::InitializeReliefFrom(
	const UCosmPlanetGeography& Foundation, const FCosmPlanetRecipe& NewRecipe)
{
	Plates = Foundation.Plates;
	Recipe = NewRecipe;
	EcologyField.Reset();
	Seed = Foundation.Seed;
	PlateCount = Foundation.PlateCount;
	ContinentalFraction = Foundation.ContinentalFraction;
	RadiusM = Foundation.RadiusM;
	SeaLevelM = Foundation.SeaLevelM;
	BaseTemperatureC = Foundation.BaseTemperatureC;
	bHasOcean = Foundation.bHasOcean;
	OceanFraction = Foundation.OceanFraction;
	RawSeaLevelM = Foundation.RawSeaLevelM;
	SortedLandRawM = Foundation.SortedLandRawM;
	SortedLandTargetM = Foundation.SortedLandTargetM;
	bInitialized = Foundation.bInitialized;
	bClimateReady = false;
	ClimateLon = 0;
	ClimateLat = 0;
	ClimateSeaTempC.Reset();
	ClimateMoisture.Reset();
	ClimateRain.Reset();
}

double UCosmPlanetGeography::EarthHypsometry(double Rank01)
{
	// Earth-like strongly left-skewed land distribution: most land is low,
	// mountains occupy only the top few percent.
	static const double Ranks[] = { 0.0, 0.33, 0.66, 0.82, 0.93, 0.98, 1.0 };
	static const double Elevs[] = { 0.0, 200.0, 500.0, 1000.0, 2000.0, 4000.0, 8848.0 };
	constexpr int32 Count = UE_ARRAY_COUNT(Ranks);

	const double R = FMath::Clamp(Rank01, 0.0, 1.0);
	double TargetM = Elevs[Count - 1];
	for (int32 Index = 0; Index < Count - 1; ++Index)
	{
		if (R <= Ranks[Index + 1])
		{
			const double Span = FMath::Max(Ranks[Index + 1] - Ranks[Index], 1.0e-6);
			const double T = (R - Ranks[Index]) / Span;
			TargetM = FMath::Lerp(Elevs[Index], Elevs[Index + 1], T);
			break;
		}
	}

	// Mild gamma lifts the low/mid land a little so the map is not a dead-flat
	// plain, while keeping the peak at 8848 m.
	const double Rel = FMath::Clamp(TargetM / 8848.0, 0.0, 1.0);
	return 8848.0 * FMath::Pow(Rel, 0.85);
}

void UCosmPlanetGeography::BuildElevationDistribution()
{
	const int32 SampleCount = Recipe.IsLayered() ? 16384 : 4096;
	const double GoldenAngle = UE_DOUBLE_PI * (3.0 - FMath::Sqrt(5.0));

	TArray<double> RawSamples;
	RawSamples.Reserve(SampleCount);
	for (int32 Index = 0; Index < SampleCount; ++Index)
	{
		const double Z = 1.0 - 2.0 * (static_cast<double>(Index) + 0.5) / SampleCount;
		const double Ring = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const double Theta = GoldenAngle * Index;
		const FVector Dir(Ring * FMath::Cos(Theta), Ring * FMath::Sin(Theta), Z);
		RawSamples.Add(Recipe.IsLayered() ? RegionAt(Dir).BaseM : GetRawElevationMeters(Dir));
	}
	RawSamples.Sort();

	const double LandFraction = bHasOcean
		? FMath::Clamp(1.0 - OceanFraction, 0.0, 1.0)
		: 1.0;
	const int32 SeaIndex = FMath::Clamp(
		FMath::FloorToInt32((1.0 - LandFraction) * SampleCount),
		0, SampleCount - 1);
	RawSeaLevelM = RawSamples[SeaIndex];
	if (Recipe.IsLayered()) { return; }

	for (const double Raw : RawSamples)
	{
		if (Raw > RawSeaLevelM)
		{
			SortedLandRawM.Add(Raw);
		}
	}

	const int32 LandCount = SortedLandRawM.Num();
	SortedLandTargetM.Reserve(LandCount);
	for (int32 Index = 0; Index < LandCount; ++Index)
	{
		const double Rank = LandCount > 1
			? static_cast<double>(Index) / static_cast<double>(LandCount - 1)
			: 0.0;
		SortedLandTargetM.Add(EarthHypsometry(Rank));
	}
}

double UCosmPlanetGeography::GetElevationMeters(const FVector& LocalUnitDir) const
{
	if (Recipe.IsMoon()) { return Recipe.LunarElevationM(LocalUnitDir, RadiusM); }
	if (Recipe.IsLayered()) { return Sculpt(LocalUnitDir, RegionAt(LocalUnitDir)); }
	const double Raw = GetRawElevationMeters(LocalUnitDir);

	if (!bHasOcean || Raw <= RawSeaLevelM)
	{
		return Raw - RawSeaLevelM;
	}

	if (SortedLandRawM.IsEmpty())
	{
		return Raw - RawSeaLevelM;
	}

	// Monotonic rank -> Earth hypsometry mapping. Coastlines and mountain belts
	// stay where the raw field put them; only the elevation distribution changes.
	int32 Low = 0;
	int32 High = SortedLandRawM.Num() - 1;
	if (Raw <= SortedLandRawM[Low])
	{
		return SortedLandTargetM[Low];
	}
	if (Raw >= SortedLandRawM[High])
	{
		return SortedLandTargetM[High];
	}
	while (Low + 1 < High)
	{
		const int32 Mid = (Low + High) / 2;
		if (SortedLandRawM[Mid] <= Raw)
		{
			Low = Mid;
		}
		else
		{
			High = Mid;
		}
	}
	const double Span = FMath::Max(SortedLandRawM[High] - SortedLandRawM[Low], 1.0e-6);
	const double T = FMath::Clamp((Raw - SortedLandRawM[Low]) / Span, 0.0, 1.0);
	return FMath::Lerp(SortedLandTargetM[Low], SortedLandTargetM[High], T);
}

void UCosmPlanetGeography::BuildPlates()
{
	Plates.Reserve(PlateCount);

	FRandomStream Rng(Seed);
	const double GoldenAngle = UE_DOUBLE_PI * (3.0 - FMath::Sqrt(5.0));

	for (int32 Index = 0; Index < PlateCount; ++Index)
	{
		const double Z = 1.0 - 2.0 * (static_cast<double>(Index) + 0.5) / PlateCount;
		const double Ring = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const double Theta = GoldenAngle * Index;

		FVector Center(
			Ring * FMath::Cos(Theta),
			Ring * FMath::Sin(Theta),
			Z);

		// Jitter the Fibonacci sphere so plates are not perfectly regular.
		Center += FVector(
			Rng.FRandRange(-0.10, 0.10),
			Rng.FRandRange(-0.10, 0.10),
			Rng.FRandRange(-0.10, 0.10));
		Center = Center.GetSafeNormal();

		FPlate& Plate = Plates.AddDefaulted_GetRef();
		Plate.Center = Center;
		double Draw = Rng.FRand();
		if (Recipe.IsLayered())
		{
			const double Group = 0.5 + 0.65 * CosmNoise::Simplex3(Center.X * 0.63,
				Center.Y * 0.63, Center.Z * 0.63, Seed + 305);
			Draw = FMath::Lerp(Draw, Group, Recipe.Clustering);
		}
		Plate.bContinental = Draw < ContinentalFraction;
		Plate.BaseElevationM = Plate.bContinental
			? Rng.FRandRange(420.0, 1150.0)
			: Rng.FRandRange(-4200.0, -2600.0);
	}

	// Guarantee both plate families exist.
	bool bAnyContinental = false;
	bool bAnyOceanic = false;
	for (const FPlate& Plate : Plates)
	{
		bAnyContinental |= Plate.bContinental;
		bAnyOceanic |= !Plate.bContinental;
	}
	if (!bAnyContinental && Plates.Num() > 0)
	{
		Plates[0].bContinental = true;
		Plates[0].BaseElevationM = 700.0;
	}
	if (!bAnyOceanic && Plates.Num() > 1)
	{
		Plates[1].bContinental = false;
		Plates[1].BaseElevationM = -3200.0;
	}
}

double UCosmPlanetGeography::GetRawElevationMeters(const FVector& LocalUnitDir) const
{
	if (!bInitialized || Plates.Num() < 2)
	{
		return 0.0;
	}

	// Domain warp: bend the plate Voronoi boundaries into organic coastlines.
	const FVector Warp(
		CosmNoise::Simplex3(
			LocalUnitDir.X * 1.7 + 11.3,
			LocalUnitDir.Y * 1.7 + 17.7,
			LocalUnitDir.Z * 1.7 + 23.1,
			Seed + 401),
		CosmNoise::Simplex3(
			LocalUnitDir.X * 1.7 + 41.2,
			LocalUnitDir.Y * 1.7 + 13.9,
			LocalUnitDir.Z * 1.7 + 19.3,
			Seed + 402),
		CosmNoise::Simplex3(
			LocalUnitDir.X * 1.7 + 71.6,
			LocalUnitDir.Y * 1.7 + 53.4,
			LocalUnitDir.Z * 1.7 + 37.8,
			Seed + 403));

	const FVector Dir = (LocalUnitDir + Warp * 0.09).GetSafeNormal();

	// Nearest two spherical Voronoi cells.
	int32 PlateA = 0;
	int32 PlateB = 0;
	double DotA = -2.0;
	double DotB = -2.0;
	double WeightedBase = 0.0;
	double WeightSum = 0.0;
	constexpr double BaseBlendSigmaRad = 0.10;

	for (int32 Index = 0; Index < Plates.Num(); ++Index)
	{
		const double Dot = FVector::DotProduct(Dir, Plates[Index].Center);

		// Continuous base elevation: every plate contributes with a Gaussian
		// angular weight. This removes the elevation step that a hard nearest-
		// Voronoi assignment produces at plate boundaries.
		const double Theta = FMath::Acos(FMath::Clamp(Dot, -1.0, 1.0));
		const double W = FMath::Exp(
			-(Theta * Theta) / (BaseBlendSigmaRad * BaseBlendSigmaRad));
		WeightedBase += Plates[Index].BaseElevationM * W;
		WeightSum += W;

		if (Dot > DotA)
		{
			DotB = DotA;
			PlateB = PlateA;
			DotA = Dot;
			PlateA = Index;
		}
		else if (Dot > DotB)
		{
			DotB = Dot;
			PlateB = Index;
		}
	}

	const FPlate& A = Plates[PlateA];
	const FPlate& B = Plates[PlateB];
	const double BoundaryDelta = FMath::Max(DotA - DotB, 0.0);
	const double BoundaryMask = 1.0 - FMath::SmoothStep(0.0, 0.055, BoundaryDelta);

	const double BlendedBase = WeightSum > 1.0e-9
		? WeightedBase / WeightSum : A.BaseElevationM;
	double Height = BlendedBase;

	// Continental / oceanic interior variation.
	Height += UCosmNoiseStackDef::FBM3(Dir * 3.0, 5, 2.0, 0.5, Seed + 211) * 500.0;
	Height += UCosmNoiseStackDef::FBM3(Dir * 11.0, 4, 2.0, 0.5, Seed + 212) * 170.0;

	if (BoundaryMask > 0.001)
	{
		if (A.bContinental && B.bContinental)
		{
			// Continental collision: broad fold mountains.
			const double Mountain = CosmNoise::Ridged3(Dir * 9.0, 5, 2.0, 0.5, Seed + 301);
			Height += (1400.0 + 3600.0 * Mountain) * BoundaryMask;
		}
		else if (!A.bContinental && !B.bContinental)
		{
			// Divergent oceanic boundary: mid-ocean ridge.
			const double Ridge = CosmNoise::Ridged3(Dir * 15.0, 3, 2.0, 0.5, Seed + 302);
			Height += (500.0 + 900.0 * Ridge) * BoundaryMask;
		}
		else
		{
			// Subduction: trench on the oceanic side, coastal range on land.
			Height -= 2100.0 * BoundaryMask;
			if (A.bContinental)
			{
				const double CoastRange = CosmNoise::Ridged3(Dir * 12.0, 3, 2.0, 0.5, Seed + 303);
				Height += (350.0 + 850.0 * CoastRange) * BoundaryMask;
			}
		}
	}

	return FMath::Clamp(Height, -7000.0, 9500.0);
}

void UCosmPlanetGeography::BuildClimateGrid(bool bQuick)
{
	bClimateReady = false;
	ClimateLon = 0;
	ClimateLat = 0;
	ClimateSeaTempC.Reset();
	ClimateMoisture.Reset();
	ClimateRain.Reset();

	if (!bInitialized)
	{
		return;
	}

	// Roughly 0.7 deg cells on the home world; small moons use fewer cells.
	ClimateLon = FMath::Clamp(
		FMath::RoundToInt32(RadiusM / 4000.0), 64, 512);
	if (bQuick) { ClimateLon = FMath::Min(ClimateLon, 112); }
	ClimateLon = FMath::Max(ClimateLon - (ClimateLon & 1), 64);
	ClimateLat = FMath::Max(ClimateLon / 2, 32);

	const int32 Count = ClimateLon * ClimateLat;
	TArray<float> Elevations;
	Elevations.SetNumUninitialized(Count);
	ClimateSeaTempC.SetNumUninitialized(Count);
	ClimateMoisture.SetNumUninitialized(Count);
	ClimateRain.Init(0.f, Count);

	ParallelFor(Count, [this, &Elevations](int32 Idx)
	{
		const int32 J = Idx / ClimateLon;
		const int32 I = Idx - J * ClimateLon;
		const double Lat = -UE_DOUBLE_PI * 0.5
			+ (static_cast<double>(J) + 0.5) * UE_DOUBLE_PI / ClimateLat;
		const double Lon = -UE_DOUBLE_PI
			+ (static_cast<double>(I) + 0.5) * 2.0 * UE_DOUBLE_PI / ClimateLon;
		const double CosLat = FMath::Cos(Lat);
		const FVector Dir(
			CosLat * FMath::Cos(Lon),
			CosLat * FMath::Sin(Lon),
			FMath::Sin(Lat));

		const double ElevationM = GetElevationMeters(Dir);
		Elevations[Idx] = static_cast<float>(ElevationM);

		const double LatFactor = FMath::Pow(FMath::Abs(FMath::Sin(Lat)), 2.0);
		const double Anomaly = CosmNoise::Simplex3(
			Dir.X * 1.3 + 3.1, Dir.Y * 1.3 + 7.7, Dir.Z * 1.3 + 5.3,
			Seed + 505) * 2.6;
		ClimateSeaTempC[Idx] = static_cast<float>(
			BaseTemperatureC - Recipe.PolarDrop * LatFactor + Anomaly);
	});

	// Two prevailing-wind seasons. Blend their precipitation continuously
	// across the trades, westerlies and polar cells rather than changing
	// direction abruptly at 30 / 60 degrees. Amounts are dimensionless.
	const double OceanEvapScale = FMath::Clamp(Recipe.OceanEvaporation, 0.2, 2.0);
	const double RainShadowScale = FMath::Clamp(Recipe.RainShadow, 0.2, 2.0);
	ParallelFor(ClimateLat, [this, &Elevations, OceanEvapScale, RainShadowScale](int32 J)
	{
		const double Lat = UE_DOUBLE_PI * ((J + 0.5) / ClimateLat - 0.5);
		const double Degrees = FMath::Abs(FMath::RadiansToDegrees(Lat));
		const double East = 0.12 + 0.76 * FMath::SmoothStep(21.0, 39.0, Degrees)
			* (1.0 - FMath::SmoothStep(54.0, 68.0, Degrees));
		const double Trades = 1.0 - FMath::SmoothStep(2.0, 26.0, Degrees);
		const double Fronts = FMath::SmoothStep(27.0, 44.0, Degrees)
			* (1.0 - FMath::SmoothStep(54.0, 74.0, Degrees));
		const double Step = FMath::Max(0.05, 2.0 * UE_DOUBLE_PI * RadiusM
			* FMath::Cos(Lat) / (ClimateLon * 25000.0)); // 25 km reference path
		const int32 Row = J * ClimateLon;
		for (const int32 Sign : { -1, 1 })
		{
			const double Weight = Sign > 0 ? East : 1.0 - East;
			// Vapour out = a * vapour in + b. Solve the periodic initial
			// condition for the entire row, then accumulate both seasons'
			// actual rainout. There is no artificial upwind map boundary.
			double A = 1.0, B = 0.0;
			double Vapour = 0.0;
			for (int32 Lap = 0; Lap < 2; ++Lap)
			{
				for (int32 K = 0; K < ClimateLon; ++K)
				{
					const int32 I = Sign > 0 ? K : ClimateLon - 1 - K;
					const int32 Idx = Row + I;
					const double Height = Elevations[Idx];
					const double Prev = Elevations[Row + (I - Sign + ClimateLon) % ClimateLon];
					const double Warmth = FMath::SmoothStep(-20.0, 22.0, double(ClimateSeaTempC[Idx]));
					const bool Water = bHasOcean && Height < 0;
					const double Lift = FMath::Max(0.0, Height - FMath::Max(0.0, Prev));
					const double Forced = FMath::Min(Lift / 2400.0 * RainShadowScale, 2.0);
					const double Wet = 0.006 + 0.041 * Trades + 0.027 * Fronts;
					const double Loss = 1.0 - FMath::Exp(-Wet * Step - Forced);
					const double Source = !bHasOcean ? 0.0 : Water ?
						(0.015 + 0.25 * Warmth) * OceanEvapScale : (0.002 + 0.006 * Warmth);
					const double Recharge = 1.0 - FMath::Exp(-Source * Step);
					const double Carry = (1.0 - Loss) * (1.0 - Recharge);
					if (Lap == 0)
					{
						A *= Carry;
						B = Carry * B + Recharge;
					}
					else
					{
						// Deposited water per unit path, with a bounded
						// orographic contribution on abrupt mountain walls.
						ClimateRain[Idx] += float(Weight * FMath::Min(1.6, Vapour * Loss * 22.0 / Step));
						Vapour = Carry * Vapour + Recharge;
					}
				}
				Vapour = B / FMath::Max(1.e-9, 1.0 - A);
			}
		}
	});

	const double WindStrength = FMath::Clamp(Recipe.WindStrength, 0.2, 2.0);
	if (WindStrength != 1.0)
	{
		for (float& R : ClimateRain)
		{
			R = FMath::Min(1.6f, R * static_cast<float>(WindStrength));
		}
	}

	// Light 3x3 relaxation removes single-cell biome speckle without erasing
	// the wind-band/rain-shadow structure. Longitude wraps; latitude clamps.
	auto BlurField = [this](TArray<float>& Field, int32 Passes)
	{
		TArray<float> Scratch = Field;
		for (int32 Pass = 0; Pass < Passes; ++Pass)
		{
			for (int32 J = 0; J < ClimateLat; ++J)
			{
				for (int32 I = 0; I < ClimateLon; ++I)
				{
					float Sum = 0.0f;
					for (int32 DJ = -1; DJ <= 1; ++DJ)
					{
						const int32 JJ = FMath::Clamp(J + DJ, 0, ClimateLat - 1);
						for (int32 DI = -1; DI <= 1; ++DI)
						{
							const int32 II = (I + DI + ClimateLon) % ClimateLon;
							Sum += Field[JJ * ClimateLon + II];
						}
					}
					Scratch[J * ClimateLon + I] = Sum / 9.0f;
				}
			}
			Field = Scratch;
		}
	};
	BlurField(ClimateRain, 2);
	BlurField(ClimateSeaTempC, 1);

	// Soil water availability differs from precipitation. Cold slopes
	// retain water longer; warm subtropical lowlands lose it rapidly.
	for (int32 Idx = 0; Idx < Count; ++Idx)
	{
		const double Temperature = ClimateSeaTempC[Idx] - 0.0065 * FMath::Max(0.f, Elevations[Idx]);
		const double Demand = 0.58 + 0.65 * FMath::SmoothStep(-7.0, 28.0, Temperature);
		const double Water = ClimateRain[Idx] / Demand;
		ClimateRain[Idx] = FMath::Min(1.f, ClimateRain[Idx]);
		ClimateMoisture[Idx] = float(FMath::Clamp(Water, 0.0, 1.0));
	}

	// Longitude is undefined at a pole. Make the end caps single-valued.
	for (TArray<float>* Field : { &ClimateSeaTempC, &ClimateRain, &ClimateMoisture })
	{
		for (int32 Row : { 0, Count - ClimateLon })
		{
			double Mean = 0.0;
			for (int32 I = 0; I < ClimateLon; ++I) { Mean += (*Field)[Row + I]; }
			for (int32 I = 0; I < ClimateLon; ++I) { (*Field)[Row + I] = float(Mean / ClimateLon); }
		}
	}

	bClimateReady = true;
}

void UCosmPlanetGeography::EvalClimate(
	const FVector& LocalUnitDir,
	double AltitudeAboveSeaM,
	double& OutTempC,
	double& OutMoisture,
	double* OutRainIndex) const
{
	if (bClimateReady && SampleClimateGrid(
		LocalUnitDir, AltitudeAboveSeaM, OutTempC, OutMoisture, OutRainIndex))
	{
		return;
	}

	// No simulated precipitation without the global transport solution.
	if (OutRainIndex) { *OutRainIndex = 0.0; }
	// Fallback for bodies/tools built before the climate grid exists.
	const double Lat = FMath::Asin(FMath::Clamp(LocalUnitDir.Z, -1.0, 1.0));
	const double LatFactor = FMath::Pow(FMath::Abs(FMath::Sin(Lat)), 2.0);

	const int32 NoiseSeed = Seed;
	const double TempNoise = UCosmNoiseStackDef::FBM3(
		LocalUnitDir * 0.9, 3, 2.0, 0.5, NoiseSeed + 505);
	const double MoistNoise = UCosmNoiseStackDef::FBM3(
		LocalUnitDir * 1.7, 3, 2.0, 0.5, NoiseSeed + 909);

	OutTempC = BaseTemperatureC - 55.0 * LatFactor
		- FMath::Max(AltitudeAboveSeaM, 0.0) * 0.0065
		+ TempNoise * 4.0;
	OutMoisture = FMath::Clamp(0.55 + 0.45 * MoistNoise, 0.0, 1.0);
}

bool UCosmPlanetGeography::SampleClimateGrid(
	const FVector& LocalUnitDir,
	double AltitudeAboveSeaM,
	double& OutTempC,
	double& OutMoisture,
	double* OutRainIndex) const
{
	if (!bClimateReady || ClimateLon <= 0 || ClimateLat <= 0)
	{
		return false;
	}

	const FVector Dir = LocalUnitDir.GetSafeNormal();
	if (Dir.IsNearlyZero())
	{
		return false;
	}

	const double Lat = FMath::Asin(FMath::Clamp(Dir.Z, -1.0, 1.0));
	const double Lon = FMath::Atan2(Dir.Y, Dir.X);
	double U = (Lon + UE_DOUBLE_PI) / (2.0 * UE_DOUBLE_PI)
		* static_cast<double>(ClimateLon) - 0.5;
	U = FMath::Fmod(U, static_cast<double>(ClimateLon));
	if (U < 0.0)
	{
		U += static_cast<double>(ClimateLon);
	}
	const int32 I0 = FMath::FloorToInt32(U) % ClimateLon;
	const int32 I1 = (I0 + 1) % ClimateLon;
	const float TU = static_cast<float>(U - FMath::FloorToInt32(U));

	double V = (Lat + UE_DOUBLE_PI * 0.5) / UE_DOUBLE_PI
		* static_cast<double>(ClimateLat) - 0.5;
	V = FMath::Clamp(V, 0.0, static_cast<double>(ClimateLat) - 1.0001);
	const int32 J0 = FMath::FloorToInt32(V);
	const int32 J1 = FMath::Min(J0 + 1, ClimateLat - 1);
	const float TV = static_cast<float>(V - J0);

	auto Bilinear = [this, I0, I1, J0, J1, TU, TV](const TArray<float>& Field)
	{
		const float A = FMath::Lerp(Field[J0 * ClimateLon + I0], Field[J0 * ClimateLon + I1], TU);
		const float B = FMath::Lerp(Field[J1 * ClimateLon + I0], Field[J1 * ClimateLon + I1], TU);
		return FMath::Lerp(A, B, TV);
	};

	const float SeaTemp = Bilinear(ClimateSeaTempC);
	const float Moisture = Bilinear(ClimateMoisture);
	if (OutRainIndex) { *OutRainIndex = Bilinear(ClimateRain); }
	OutTempC = static_cast<double>(SeaTemp)
		- FMath::Max(AltitudeAboveSeaM, 0.0) * 0.0065;
	OutMoisture = static_cast<double>(Moisture)
		* (1.0 - 0.15 * FMath::Clamp(AltitudeAboveSeaM / 7000.0, 0.0, 1.0));
	OutMoisture = FMath::Clamp(OutMoisture + Recipe.Humidity, 0.0, 1.0);
	return true;
}

bool UCosmPlanetGeography::IsOcean(const FVector& LocalUnitDir) const
{
	return bHasOcean && GetElevationMeters(LocalUnitDir) < 0.0;
}

void UCosmPlanetGeography::InitializeForPlanet(const UPlanetDefinition& Planet, bool bQuick, bool bSkipClimate)
{
	const int32 SourceSeed = Planet.Shape ? int32(Planet.Shape->BaseSeed)
		: int32(FCrc::StrCrc32(*Planet.DisplayName.ToString()) & 0x7fffffff);
	Initialize(SourceSeed, Planet.TectonicPlateCount, Planet.ContinentalPlateFraction,
		Planet.RadiusMeters, Planet.SeaLevelMeters, Planet.BaseTemperatureC,
		Planet.bHasOcean, Planet.OceanFraction, Planet.Recipe, bQuick, bSkipClimate);
	SourcePlanet = const_cast<UPlanetDefinition*>(&Planet);
}

int32 UCosmPlanetGeography::PlateIndex(const FVector& LocalUnitDir) const
{
	return RegionAt(LocalUnitDir).Nearest;
}

UCosmPlanetGeography::FRegion UCosmPlanetGeography::RegionAt(const FVector& Up) const
{
	const int32 Coast = Recipe.Resolve(Recipe.CoastSeed);
	const FVector P = Up * 2.35;
	const FVector Warp(CosmLayerNoise::Sample(P.X, P.Y, P.Z, Coast + 11),
		CosmLayerNoise::Sample(P.X, P.Y, P.Z, Coast + 12),
		CosmLayerNoise::Sample(P.X, P.Y, P.Z, Coast + 13));
	const FVector Dir = (Up + Warp * (0.16 * Recipe.CoastWarp)).GetSafeNormal();

	// Blend by chord distance. Subtracting the nearest dot keeps weights
	// well-conditioned even between widely spaced cells on four-plate worlds.
	FRegion Region;
	double First = -2.0, Second = -2.0;
	for (int32 I = 0; I < Plates.Num(); ++I)
	{
		const double Dot = Dir | Plates[I].Center;
		if (Dot > First) { Second = First; First = Dot; Region.Nearest = I; }
		else if (Dot > Second) { Second = Dot; }
	}
	Region.Gap = (First - Second) * PlateCount / 24.0;
	double Weight = 0.0;
	for (const FPlate& Plate : Plates)
	{
		const double T = FMath::Max(0.0, 1.0 - (First - (Dir | Plate.Center)) * PlateCount / 5.8);
		const double W = T * T * T;
		Region.BaseM += W * Plate.BaseElevationM;
		Region.Continental += Plate.bContinental ? W : 0.0;
		Weight += W;
	}
	Region.Continental /= Weight;
	Region.BaseM /= Weight;
	Region.BaseM = Region.BaseM * 0.78
		+ 2260.0 * CosmLayerNoise::Fractal(Dir * 2.1, 5, 2.0, 0.52, Seed + 211);
	Region.BaseM += Recipe.CoastWarp * 1150.0 * CosmLayerNoise::Fractal(Up * 9.5, 5, 2.05, 0.56, Coast + 212);
	const double Island = CosmLayerNoise::Fractal(Up * (24.0 / Recipe.IslandSize), 3, 2.1, 0.48, Coast + 303);
	// Cluster islands into archipelagos instead of scattering sharp peaks over every ocean.
	const double Chain = CosmLayerNoise::Fractal(Up * 4.0, 3, 2.0, 0.5, Coast + 304);
	const double IslandMask = FMath::SmoothStep(0.44 - 0.54 * Recipe.Islands, 0.80, Island);
	Region.BaseM += (1.0 - FMath::SmoothStep(-1800.0, 800.0, Region.BaseM))
		* Recipe.Islands * 3950.0 * IslandMask * FMath::SmoothStep(-0.08, 0.46, Chain);
	return Region;
}

double UCosmPlanetGeography::Sculpt(const FVector& Up, const FRegion& Region) const
{
	const double Base = Region.BaseM - RawSeaLevelM;
	const double Mixed = 4.0 * Region.Continental * (1.0 - Region.Continental);
	if (Base <= 0.0)
	{
		const double Deep = FMath::SmoothStep(0.0, 1500.0 * Recipe.Shelf, -Base);
		const double Edge = 1.0 - FMath::SmoothStep(0.0, 0.045, Region.Gap);
		return Base * (0.20 + 0.85 * Deep)
			+ Deep * Edge * (740.0 - 2250.0 * Mixed) * FMath::Min(1.0, -Base / 2200.0);
	}

	// Relief never crosses the waterline. Changing a mountain or detail seed
	// therefore cannot open a strait or move a launch site out to sea.
	const int32 Mountains = Recipe.Resolve(Recipe.RangeSeed);
	const int32 Hills = Recipe.Resolve(Recipe.HillSeed);
	const double Inland = FMath::SmoothStep(0.0, 1300.0, Base);
	const double Belt = 1.0 - FMath::SmoothStep(0.0, 0.075 * Recipe.BeltWidth, Region.Gap);
	const double Uplift = CosmLayerNoise::Fractal(Up * 2.6, 3, 2.0, 0.51, Mountains + 86);
	const double Active = FMath::SmoothStep(0.0, 0.32, Recipe.Ranges * 1.52 - 0.61 + Uplift);
	const double Crust = FMath::SmoothStep(0.25, 0.90, Region.Continental);
	const double Mountain = Belt * Active * (0.05 + 0.95 * Crust);
	const double HillNoise = CosmLayerNoise::Fractal(Up * 4.9, 3, 2.0, 0.52, Hills + 97);
	const double Rough = FMath::SmoothStep(-0.52, 0.45, HillNoise + 0.5 - Recipe.Plains);
	const double PlainM = 0.22 * Base + Inland * 750.0 * (1.0 - Recipe.Plains) * Rough;
	double ReliefM = Recipe.Plateau * 2800.0 * FMath::SmoothStep(0.10, 0.48, Uplift);
	if (Mountain > 0.0)
	{
		const double Spine = CosmLayerNoise::Fractal(Up * 11.0, 5, 2.1, 0.53, Mountains + 421);
		const double Ridge = FMath::Max(0.0, 1.0 - FMath::Sqrt(Spine * Spine + 0.001));
		ReliefM += Recipe.MountainM * Mountain * FMath::Pow(Ridge, Recipe.Sharpness);
	}
	ReliefM += Recipe.HillM * Rough * (0.65 + CosmLayerNoise::Fractal(Up * 39.0, 4, 2.0, 0.50, Hills + 196));
	ReliefM += (9.0 + 85.0 * Rough + 150.0 * Mountain) * Recipe.Detail(Up);
	return FMath::Max(0.035 * Base, PlainM + Inland * ReliefM);
}
