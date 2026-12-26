#include "CosmTileTerrain.h"

#include "CosmHexGrid.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetTypes.h"
#include "CosmTerrainSampler.h"

bool CosmSampleTileTerrain(
	const UPlanetDefinition& Planet,
	const UCosmTerrainSampler& Sampler,
	const UCosmPlanetGeography* Geography,
	const UCosmHexGrid& Grid,
	int32 CellIndex,
	FCosmTileTerrainSample& Out)
{
	Out = FCosmTileTerrainSample();
	if (!Grid.IsBuilt() || !Grid.GetCellCount() || CellIndex < 0 || CellIndex >= Grid.GetCellCount())
	{
		return false;
	}

	const double RadiusM = FMath::Max(Planet.RadiusMeters, 1.0);
	const FVector Center = Grid.GetCenterDir(CellIndex);
	if (Center.IsNearlyZero())
	{
		return false;
	}

	TArray<FVector> Corners;
	Grid.CopyCorners(CellIndex, Corners);

	TArray<FVector> Dirs;
	Dirs.Reserve(Corners.Num() + 1);
	Dirs.Add(Center);
	Dirs.Append(Corners);

	TArray<double> Heights;
	Heights.Reserve(Dirs.Num());
	double SumHeight = 0.0;
	double MinHeight = TNumericLimits<double>::Max();
	double MaxHeight = TNumericLimits<double>::Lowest();
	for (const FVector& Dir : Dirs)
	{
		const double HeightM = Sampler.GetHeightMeters(Dir);
		if (!FMath::IsFinite(HeightM))
		{
			return false;
		}
		Heights.Add(HeightM);
		SumHeight += HeightM;
		MinHeight = FMath::Min(MinHeight, HeightM);
		MaxHeight = FMath::Max(MaxHeight, HeightM);
	}

	const double MeanHeight = SumHeight / static_cast<double>(Dirs.Num());
	const double SeaLevel = Planet.SeaLevelMeters;
	const bool bHasOcean = Planet.bHasOcean;

	// Plane fit in the local tangent frame: z = a*x + b*y + c.
	const FVector Ref = FMath::Abs(Center.Z) > 0.9
		? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
	const FVector East = FVector::CrossProduct(Center, Ref).GetSafeNormal();
	const FVector North = FVector::CrossProduct(Center, East).GetSafeNormal();

	double SXX = 0.0, SXY = 0.0, SYY = 0.0;
	double SXZ = 0.0, SYZ = 0.0;
	for (int32 Index = 0; Index < Dirs.Num(); ++Index)
	{
		const FVector& Dir = Dirs[Index];
		const double X = FVector::DotProduct(Dir, East) * RadiusM;
		const double Y = FVector::DotProduct(Dir, North) * RadiusM;
		const double Z = Heights[Index];
		SXX += X * X; SXY += X * Y; SYY += Y * Y;
		SXZ += X * Z; SYZ += Y * Z;
	}
	const double Det = SXX * SYY - SXY * SXY;
	double SlopeDeg = 0.0;
	if (FMath::Abs(Det) > 1.0e-9)
	{
		const double A = (SXZ * SYY - SYZ * SXY) / Det;
		const double B = (SYZ * SXX - SXZ * SXY) / Det;
		SlopeDeg = FMath::RadiansToDegrees(FMath::Atan(FMath::Sqrt(A * A + B * B)));
	}

	double TempC = Planet.BaseTemperatureC;
	double Moisture = 0.5;
	const double AltitudeM = MeanHeight - SeaLevel;
	if (Geography && Geography->IsInitialized())
	{
		Geography->EvalClimate(Center, AltitudeM, TempC, Moisture);
	}
	else
	{
		Planet.EvalClimate(Center, AltitudeM, TempC, Moisture);
	}

	const UBiomeDefinition* Biome = Planet.SelectBiome(TempC, Moisture, AltitudeM);

	Out.CellIndex = CellIndex;
	Out.CenterDir = Center;
	Out.SpanM = Grid.GetSpanM(CellIndex, RadiusM);
	Out.AreaM2 = Grid.GetAreaM2(CellIndex, RadiusM);
	Out.MeanHeightM = MeanHeight;
	Out.MinHeightM = MinHeight;
	Out.MaxHeightM = MaxHeight;
	Out.MeanSlopeDeg = SlopeDeg;
	Out.bWater = bHasOcean && MeanHeight < SeaLevel;
	Out.bCoast = bHasOcean
		&& MinHeight < SeaLevel + 50.0
		&& MaxHeight > SeaLevel - 50.0
		&& !(MinHeight < SeaLevel && MaxHeight < SeaLevel);
	// The half-cover threshold of the ocean ice blend (-2 to -14 C).
	Out.bIce = TempC <= (Out.bWater ? -8.0 : -12.0);
	Out.TempC = TempC;
	Out.Moisture = Moisture;
	Out.BiomeId = Biome ? Biome->BiomeId : NAME_None;
	Out.RadiusM = RadiusM;
	return true;
}
