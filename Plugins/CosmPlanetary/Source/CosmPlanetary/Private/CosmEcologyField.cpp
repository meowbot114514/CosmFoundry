#include "CosmEcologyField.h"

#include "Async/ParallelFor.h"
#include "CosmEcology.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetTypes.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/MemoryReader.h"

namespace
{
	constexpr uint32 EcologyFieldMagic = 0x45434632u; // "ECF2"

	template <typename T>
	void WritePod(FArchive& Ar, const T& Value)
	{
		Ar.Serialize(const_cast<T*>(&Value), sizeof(T));
	}

	template <typename T>
	void ReadPod(FArchive& Ar, T& Value)
	{
		Ar.Serialize(&Value, sizeof(T));
	}
}

void FCosmPlanetEcologyField::Reset()
{
	Width = 0;
	Height = 0;
	Stats = FCosmEcologyFieldStats();
	HeightsM.Reset();
	TempsC.Reset();
	Slopes01.Reset();
	Rain01.Reset();
	Moisture01.Reset();
	Flow01.Reset();
	River01.Reset();
	Lake01.Reset();
	LakeDepthM.Reset();
}

bool FCosmPlanetEcologyField::SaveToFile(const FString& Path, const FString& CacheKey) const
{
	if (!IsValid())
	{
		return false;
	}
	FBufferArchive Ar;
	uint32 Magic = EcologyFieldMagic;
	int32 Version = CacheFormatVersion;
	FString KeyCopy = CacheKey;
	WritePod(Ar, Magic);
	WritePod(Ar, Version);
	Ar << KeyCopy;
	WritePod(Ar, Width);
	WritePod(Ar, Height);
	WritePod(Ar, Stats.LandFraction);
	WritePod(Ar, Stats.WaterFraction);
	WritePod(Ar, Stats.ForestFraction);
	WritePod(Ar, Stats.GrassFraction);
	WritePod(Ar, Stats.WetlandFraction);
	WritePod(Ar, Stats.RiverCellFraction);
	WritePod(Ar, Stats.LakeCellFraction);
	WritePod(Ar, Stats.MeanRain01);
	WritePod(Ar, Stats.MeanMoisture01);
	WritePod(Ar, Stats.MaxFlowCells);
	WritePod(Ar, Stats.BuildMs);
	auto WriteArray = [&Ar](const TArray<float>& Values)
	{
		const int32 Count = Values.Num();
		WritePod(Ar, Count);
		if (Count > 0)
		{
			Ar.Serialize(const_cast<float*>(Values.GetData()), Count * sizeof(float));
		}
	};
	WriteArray(HeightsM);
	WriteArray(TempsC);
	WriteArray(Slopes01);
	WriteArray(Rain01);
	WriteArray(Moisture01);
	WriteArray(Flow01);
	WriteArray(River01);
	WriteArray(Lake01);
	WriteArray(LakeDepthM);

	const FString Directory = FPaths::GetPath(Path);
	if (!Directory.IsEmpty())
	{
		IFileManager::Get().MakeDirectory(*Directory, true);
	}
	return FFileHelper::SaveArrayToFile(Ar, *Path);
}

bool FCosmPlanetEcologyField::LoadFromFile(const FString& Path, const FString& ExpectedCacheKey)
{
	TArray<uint8> Data;
	if (!FFileHelper::LoadFileToArray(Data, *Path) || Data.Num() < 16)
	{
		return false;
	}
	FMemoryReader Ar(Data, true);
	uint32 Magic = 0;
	int32 Version = 0;
	FString Key;
	int32 InWidth = 0, InHeight = 0;
	ReadPod(Ar, Magic);
	ReadPod(Ar, Version);
	Ar << Key;
	ReadPod(Ar, InWidth);
	ReadPod(Ar, InHeight);
	if (Ar.IsError() || Magic != EcologyFieldMagic || Version != CacheFormatVersion
		|| Key != ExpectedCacheKey || InWidth < 64 || InWidth > 512 || InHeight < 32
		|| InHeight > 256 || InWidth * InHeight <= 0)
	{
		return false;
	}
	FCosmEcologyFieldStats InStats;
	ReadPod(Ar, InStats.LandFraction);
	ReadPod(Ar, InStats.WaterFraction);
	ReadPod(Ar, InStats.ForestFraction);
	ReadPod(Ar, InStats.GrassFraction);
	ReadPod(Ar, InStats.WetlandFraction);
	ReadPod(Ar, InStats.RiverCellFraction);
	ReadPod(Ar, InStats.LakeCellFraction);
	ReadPod(Ar, InStats.MeanRain01);
	ReadPod(Ar, InStats.MeanMoisture01);
	ReadPod(Ar, InStats.MaxFlowCells);
	ReadPod(Ar, InStats.BuildMs);
	const int32 Count = InWidth * InHeight;
	auto ReadArray = [&Ar, Count](TArray<float>& Out)
	{
		int32 N = 0;
		ReadPod(Ar, N);
		if (N != Count || N < 0 || Ar.IsError())
		{
			return false;
		}
		Out.SetNumUninitialized(N);
		if (N > 0)
		{
			Ar.Serialize(Out.GetData(), N * sizeof(float));
		}
		return !Ar.IsError();
	};
	TArray<float> InHeights, InTemps, InSlopes, InRain, InMoist, InFlow, InRiver, InLake, InDepth;
	if (!ReadArray(InHeights) || !ReadArray(InTemps) || !ReadArray(InSlopes)
		|| !ReadArray(InRain) || !ReadArray(InMoist) || !ReadArray(InFlow)
		|| !ReadArray(InRiver) || !ReadArray(InLake) || !ReadArray(InDepth))
	{
		return false;
	}
	Reset();
	Width = InWidth;
	Height = InHeight;
	InStats.Width = Width;
	InStats.Height = Height;
	Stats = InStats;
	HeightsM = MoveTemp(InHeights);
	TempsC = MoveTemp(InTemps);
	Slopes01 = MoveTemp(InSlopes);
	Rain01 = MoveTemp(InRain);
	Moisture01 = MoveTemp(InMoist);
	Flow01 = MoveTemp(InFlow);
	River01 = MoveTemp(InRiver);
	Lake01 = MoveTemp(InLake);
	LakeDepthM = MoveTemp(InDepth);
	return IsValid();
}

bool FCosmPlanetEcologyField::SampleDir(const FVector& LocalUnitDir, FCosmEcologySample& OutSample) const
{
	OutSample = FCosmEcologySample();
	if (!IsValid() || LocalUnitDir.IsNearlyZero())
	{
		return false;
	}
	const FVector D = LocalUnitDir.GetSafeNormal();
	const double Lat = FMath::Asin(FMath::Clamp(D.Z, -1.0, 1.0));
	const double Lon = FMath::Atan2(D.Y, D.X);

	double U = (Lon + UE_DOUBLE_PI) / (2.0 * UE_DOUBLE_PI) * Width - 0.5;
	U = FMath::Fmod(U, static_cast<double>(Width));
	if (U < 0.0) { U += Width; }
	const int32 X0 = FMath::Clamp(FMath::FloorToInt32(U), 0, Width - 1);
	const int32 X1 = (X0 + 1) % Width;
	const float TX = static_cast<float>(U - FMath::FloorToInt32(U));

	double V = (Lat + UE_DOUBLE_PI * 0.5) / UE_DOUBLE_PI * Height - 0.5;
	V = FMath::Clamp(V, 0.0, static_cast<double>(Height) - 1.0001);
	const int32 Y0 = FMath::FloorToInt32(V);
	const int32 Y1 = FMath::Min(Y0 + 1, Height - 1);
	const float TY = static_cast<float>(V - Y0);

	auto Bilinear = [this, X0, X1, Y0, Y1, TX, TY](const TArray<float>& Field)
	{
		const float A = FMath::Lerp(Field[Index(X0, Y0)], Field[Index(X1, Y0)], TX);
		const float B = FMath::Lerp(Field[Index(X0, Y1)], Field[Index(X1, Y1)], TX);
		return static_cast<double>(FMath::Lerp(A, B, TY));
	};

	OutSample.HeightM = Bilinear(HeightsM);
	OutSample.TempC = Bilinear(TempsC);
	OutSample.Precipitation01 = Bilinear(Rain01);
	OutSample.Moisture01 = Bilinear(Moisture01);
	OutSample.Flow01 = Bilinear(Flow01);
	OutSample.River01 = Bilinear(River01);
	OutSample.Lake01 = Bilinear(Lake01);
	OutSample.LakeDepthM = Bilinear(LakeDepthM);
	OutSample.Slope01 = Bilinear(Slopes01);
	OutSample.Aridity01 = FMath::Clamp(1.0 - OutSample.Moisture01, 0.0, 1.0);
	return true;
}

bool FCosmPlanetEcologyField::Build(const UCosmPlanetGeography& Geography, const UPlanetDefinition* Planet, int32 PreferredWidth)
{
	Reset();
	if (!Geography.IsInitialized())
	{
		return false;
	}
	const double StartTime = FPlatformTime::Seconds();

	int32 W = PreferredWidth;
	if (W <= 0)
	{
		W = FMath::Clamp(FMath::RoundToInt(Geography.GetRadiusM() / 4000.0), 64, 512);
	}
	W = FMath::Clamp(W, 64, 512);
	W &= ~1;
	if (W < 64) { W = 64; }
	Width = W;
	Height = FMath::Max(W / 2, 32);
	const int32 Count = Width * Height;
	const double RadiusM = FMath::Max(Geography.GetRadiusM(), 1000.0);
	const FCosmPlanetRecipe& Recipe = Geography.GetRecipe();
	const double LakeDepthThreshold = FMath::Max(2.0, 8.0 / FMath::Clamp(Recipe.LakeAbundance, 0.25, 3.0));
	const double RiverDensityScale = FMath::Clamp(Recipe.RiverDensity, 0.25, 3.0);
	const double WetlandScale = FMath::Clamp(Recipe.WetlandBias, 0.0, 2.0);

	HeightsM.SetNumUninitialized(Count);
	TempsC.SetNumUninitialized(Count);
	Slopes01.Init(0.0f, Count);
	Rain01.Init(0.0f, Count);
	Moisture01.Init(0.0f, Count);
	Flow01.Init(0.0f, Count);
	River01.Init(0.0f, Count);
	Lake01.Init(0.0f, Count);
	LakeDepthM.Init(0.0f, Count);
	TArray<float> ClimateMoisture;
	ClimateMoisture.SetNumUninitialized(Count);

	// 1) Height + baseline climate sampled from the same geography the terrain
	//    and mesh use. EvalClimate already contains the two-season wind belt,
	//    rainout and orographic lift; hydrology below turns that into runoff.
	ParallelFor(Count, [this, &Geography, &ClimateMoisture, Count](int32 Idx)
	{
		const int32 J = Idx / Width;
		const int32 I = Idx - J * Width;
		const double Lat = -UE_DOUBLE_PI * 0.5 + (static_cast<double>(J) + 0.5) * UE_DOUBLE_PI / Height;
		const double Lon = -UE_DOUBLE_PI + (static_cast<double>(I) + 0.5) * 2.0 * UE_DOUBLE_PI / Width;
		const double CosLat = FMath::Cos(Lat);
		const FVector Dir(CosLat * FMath::Cos(Lon), CosLat * FMath::Sin(Lon), FMath::Sin(Lat));
		const double H = Geography.GetElevationMeters(Dir);
		HeightsM[Idx] = static_cast<float>(H);
		double Temp = 0.0, Moist = 0.0, Rain = 0.0;
		Geography.EvalClimate(Dir, FMath::Max(H, 0.0), Temp, Moist, &Rain);
		TempsC[Idx] = static_cast<float>(Temp);
		Rain01[Idx] = static_cast<float>(FMath::Clamp(Rain, 0.0, 1.0));
		ClimateMoisture[Idx] = static_cast<float>(FMath::Clamp(Moist, 0.0, 1.0));
	});

	// 2) Slope metric from the coarse height grid (accurate enough for biome
	//    masks; PQS/local still uses the analytic sampler for exact normals).
	for (int32 J = 0; J < Height; ++J)
	{
		const double Lat = -UE_DOUBLE_PI * 0.5 + (static_cast<double>(J) + 0.5) * UE_DOUBLE_PI / Height;
		const double CosLat = FMath::Max(FMath::Cos(Lat), 0.05);
		const double CellLonM = 2.0 * UE_DOUBLE_PI * RadiusM * CosLat / Width;
		const double CellLatM = UE_DOUBLE_PI * RadiusM / Height;
		const int32 J0 = FMath::Max(J - 1, 0);
		const int32 J1 = FMath::Min(J + 1, Height - 1);
		for (int32 I = 0; I < Width; ++I)
		{
			const int32 I0 = (I - 1 + Width) % Width;
			const int32 I1 = (I + 1) % Width;
			const double Gx = (HeightsM[Index(I1, J)] - HeightsM[Index(I0, J)])
				/ FMath::Max(2.0 * CellLonM, 1.0);
			const double Gy = (HeightsM[Index(I, J1)] - HeightsM[Index(I, J0)])
				/ FMath::Max(CellLatM * (J1 - J0), 1.0);
			const double Grad2 = Gx * Gx + Gy * Gy;
			Slopes01[Index(I, J)] = static_cast<float>(FMath::Clamp(1.0 - 1.0 / FMath::Sqrt(1.0 + Grad2), 0.0, 1.0));
		}
	}

	// 3) Global flow/hydrology for ocean-bearing Earth-like worlds.
	const bool bHydrology = Geography.HasOcean()
		&& Geography.GetRecipe().Kind == FCosmPlanetRecipe::EKind::Earth;
	if (bHydrology)
	{
		// Priority-flood: ocean cells and pole rows are outlets; interior
		// depressions fill to their spill height. Longitude wraps.
		TArray<float> Filled = HeightsM;
		TArray<int32> SpillTo;
		TArray<uint8> Visited;
		SpillTo.Init(-1, Count);
		Visited.Init(0, Count);

		TArray<int32> Heap;
		Heap.Reserve(Count);
		auto HeapLess = [&Filled](int32 A, int32 B)
		{
			return Filled[A] != Filled[B] ? Filled[A] < Filled[B] : A < B;
		};
		auto HeapPush = [&Heap, &HeapLess](int32 InIndex)
		{
			int32 At = Heap.Add(InIndex);
			while (At > 0)
			{
				const int32 Parent = (At - 1) / 2;
				if (!HeapLess(Heap[At], Heap[Parent])) { break; }
				Swap(Heap[At], Heap[Parent]);
				At = Parent;
			}
		};
		auto HeapPop = [&Heap, &HeapLess]()
		{
			const int32 Result = Heap[0];
			const int32 Last = Heap.Pop();
			if (Heap.Num() > 0)
			{
				Heap[0] = Last;
				int32 At = 0;
				for (;;)
				{
					const int32 Left = At * 2 + 1;
					const int32 Right = Left + 1;
					int32 Smallest = At;
					if (Left < Heap.Num() && HeapLess(Heap[Left], Heap[Smallest])) { Smallest = Left; }
					if (Right < Heap.Num() && HeapLess(Heap[Right], Heap[Smallest])) { Smallest = Right; }
					if (Smallest == At) { break; }
					Swap(Heap[At], Heap[Smallest]);
					At = Smallest;
				}
			}
			return Result;
		};
		auto AddSource = [&Visited, &HeapPush](int32 Idx)
		{
			if (!Visited[Idx])
			{
				Visited[Idx] = 1;
				HeapPush(Idx);
			}
		};
		for (int32 I = 0; I < Width; ++I)
		{
			AddSource(Index(I, 0));
			AddSource(Index(I, Height - 1));
		}
		for (int32 Idx = 0; Idx < Count; ++Idx)
		{
			if (HeightsM[Idx] <= 0.0f) { AddSource(Idx); }
		}
		const int32 DI[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
		const int32 DJ[8] = { -1, -1, -1, 0, 0, 1, 1, 1 };
		while (Heap.Num() > 0)
		{
			const int32 Idx = HeapPop();
			const int32 J = Idx / Width;
			const int32 I = Idx - J * Width;
			for (int32 Dir = 0; Dir < 8; ++Dir)
			{
				const int32 NJ = J + DJ[Dir];
				if (NJ < 0 || NJ >= Height) { continue; }
				const int32 NI = (I + DI[Dir] + Width) % Width;
				const int32 NIdx = Index(NI, NJ);
				if (Visited[NIdx]) { continue; }
				Visited[NIdx] = 1;
				Filled[NIdx] = FMath::Max(HeightsM[NIdx], Filled[Idx]);
				SpillTo[NIdx] = Idx;
				HeapPush(NIdx);
			}
		}

		// Mark lakes and compute downstream directions. Flat filled depressions
		// are terminal lake cells; ordinary land routes down steepest height.
		TArray<int32> Down;
		TArray<uint8> bLakeCell;
		Down.Init(-1, Count);
		bLakeCell.Init(0, Count);
		for (int32 J = 0; J < Height; ++J)
		{
			for (int32 I = 0; I < Width; ++I)
			{
				const int32 Idx = Index(I, J);
				const double Depth = FMath::Max(0.0, static_cast<double>(Filled[Idx]) - static_cast<double>(HeightsM[Idx]));
				LakeDepthM[Idx] = static_cast<float>(Depth);
				if (HeightsM[Idx] > 0.0f && Depth > LakeDepthThreshold)
				{
					bLakeCell[Idx] = 1;
					continue;
				}
				if (HeightsM[Idx] <= 0.0f) { continue; }
				int32 Best = -1;
				float BestHeight = HeightsM[Idx];
				for (int32 Dir = 0; Dir < 8; ++Dir)
				{
					const int32 NJ = J + DJ[Dir];
					if (NJ < 0 || NJ >= Height) { continue; }
					const int32 NI = (I + DI[Dir] + Width) % Width;
					const int32 NIdx = Index(NI, NJ);
					if (HeightsM[NIdx] < BestHeight)
					{
						BestHeight = HeightsM[NIdx];
						Best = NIdx;
					}
				}
				if (Best < 0 && SpillTo.IsValidIndex(Idx) && SpillTo[Idx] >= 0 && SpillTo[Idx] != Idx)
				{
					Best = SpillTo[Idx];
				}
				Down[Idx] = Best;
			}
		}

		TArray<float> FlowAcc;
		FlowAcc.Init(0.0f, Count);
		TArray<int32> Order;
		Order.Reserve(Count);
		for (int32 Idx = 0; Idx < Count; ++Idx)
		{
			if (HeightsM[Idx] > 0.0f && !bLakeCell[Idx])
			{
				FlowAcc[Idx] = 1.0f;
				Order.Add(Idx);
			}
			else if (bLakeCell[Idx])
			{
				FlowAcc[Idx] = 1.0f;
			}
		}
		Order.Sort([&Filled](int32 A, int32 B)
		{
			return Filled[A] != Filled[B] ? Filled[A] > Filled[B] : A < B;
		});
		double MaxFlow = 1.0;
		for (const int32 Idx : Order)
		{
			const int32 To = Down[Idx];
			if (To >= 0 && HeightsM[To] > 0.0f)
			{
				FlowAcc[To] += FlowAcc[Idx];
			}
		}
		for (int32 Idx = 0; Idx < Count; ++Idx)
		{
			if (HeightsM[Idx] > 0.0f && !bLakeCell[Idx])
			{
				MaxFlow = FMath::Max(MaxFlow, static_cast<double>(FlowAcc[Idx]));
			}
		}
		const double LogMax = FMath::Loge(1.0 + MaxFlow);
		const double RiverThreshold = FMath::Max(12.0, 22.0 * FMath::Sqrt(static_cast<double>(Count) / 16384.0))
			/ RiverDensityScale;
		for (int32 Idx = 0; Idx < Count; ++Idx)
		{
			const float H = HeightsM[Idx];
			if (H <= 0.0f)
			{
				Moisture01[Idx] = 1.0f;
				Flow01[Idx] = 0.0f;
				River01[Idx] = 0.0f;
				Lake01[Idx] = 0.0f;
				LakeDepthM[Idx] = 0.0f;
				continue;
			}
			const double Flow = static_cast<double>(FlowAcc[Idx]);
			Flow01[Idx] = static_cast<float>(FMath::Clamp(FMath::Loge(1.0 + Flow) / FMath::Max(LogMax, 1.0e-6), 0.0, 1.0));
			if (bLakeCell[Idx])
			{
				Lake01[Idx] = static_cast<float>(FMath::SmoothStep(
					LakeDepthThreshold, LakeDepthThreshold + 112.0, static_cast<double>(LakeDepthM[Idx])));
				River01[Idx] = 0.0f;
				Moisture01[Idx] = 1.0f;
				continue;
			}
			Lake01[Idx] = 0.0f;
			LakeDepthM[Idx] = 0.0f;
			River01[Idx] = static_cast<float>(
				FMath::SmoothStep(RiverThreshold * 0.80, RiverThreshold * 2.4, Flow));
			const double Riparian = FMath::Clamp(
				0.65 * River01[Idx] + 0.35 * Flow01[Idx], 0.0, 1.0);
			const double BaseMoist = FMath::Clamp(
				0.55 * static_cast<double>(ClimateMoisture[Idx])
				+ 0.45 * static_cast<double>(Rain01[Idx]), 0.0, 1.0);
			Moisture01[Idx] = static_cast<float>(FMath::Clamp(
				0.78 * BaseMoist + 0.45 * WetlandScale * Riparian + 0.25 * River01[Idx]
				+ 0.10 * (WetlandScale - 1.0), 0.0, 1.0));
		}
		Stats.MaxFlowCells = MaxFlow;
	}
	else
	{
		for (int32 Idx = 0; Idx < Count; ++Idx)
		{
			Moisture01[Idx] = ClimateMoisture[Idx];
			if (HeightsM[Idx] <= 0.0f) { Moisture01[Idx] = 1.0f; }
		}
	}

	// 4) Summary statistics + optional habitat coverage using the same
	//    Evaluate() the runtime vegetation and vertex tints call.
	Stats.Width = Width;
	Stats.Height = Height;
	const bool bEvalHabitat = Planet && CosmEcology::Enabled(*Planet);
	int32 Land = 0, Water = 0, Forest = 0, Grass = 0, Wetland = 0, RiverCells = 0, LakeCells = 0;
	double SumRain = 0.0, SumMoist = 0.0;
	for (int32 J = 0; J < Height; ++J)
	{
		const double Lat = -UE_DOUBLE_PI * 0.5 + (static_cast<double>(J) + 0.5) * UE_DOUBLE_PI / Height;
		const double CosLat = FMath::Cos(Lat);
		for (int32 I = 0; I < Width; ++I)
		{
			const int32 Idx = Index(I, J);
			const double Lon = -UE_DOUBLE_PI + (static_cast<double>(I) + 0.5) * 2.0 * UE_DOUBLE_PI / Width;
			const FVector Dir(CosLat * FMath::Cos(Lon), CosLat * FMath::Sin(Lon), FMath::Sin(Lat));
			SumRain += Rain01[Idx];
			SumMoist += Moisture01[Idx];
			if (HeightsM[Idx] <= 0.0f) { ++Water; continue; }
			++Land;
			if (River01[Idx] >= 0.35f) { ++RiverCells; }
			if (Lake01[Idx] >= 0.25f) { ++LakeCells; }
			if (bEvalHabitat)
			{
				FCosmEcologySample Sample;
				Sample.HeightM = HeightsM[Idx];
				Sample.TempC = TempsC[Idx];
				Sample.Precipitation01 = Rain01[Idx];
				Sample.Moisture01 = Moisture01[Idx];
				Sample.Flow01 = Flow01[Idx];
				Sample.River01 = River01[Idx];
				Sample.Lake01 = Lake01[Idx];
				Sample.LakeDepthM = LakeDepthM[Idx];
				Sample.Slope01 = Slopes01[Idx];
				Sample.Aridity01 = 1.0 - Sample.Moisture01;
				const FCosmHabitat H = CosmEcology::Evaluate(
					*Planet, Dir * RadiusM, Sample.HeightM, Sample.TempC,
					Sample.Moisture01, Sample.Slope01, &Sample);
				if (H.Trees > 0.20f) { ++Forest; }
				if (H.Grass > 0.20f || H.Trees > 0.20f) { ++Grass; }
				if (H.Wetland > 0.20f) { ++Wetland; }
			}
		}
	}
	Stats.LandFraction = static_cast<double>(Land) / Count;
	Stats.WaterFraction = static_cast<double>(Water) / Count;
	Stats.RiverCellFraction = static_cast<double>(RiverCells) / Count;
	Stats.LakeCellFraction = static_cast<double>(LakeCells) / Count;
	Stats.MeanRain01 = SumRain / Count;
	Stats.MeanMoisture01 = SumMoist / Count;
	if (Land > 0)
	{
		Stats.ForestFraction = static_cast<double>(Forest) / Land;
		Stats.GrassFraction = static_cast<double>(Grass) / Land;
		Stats.WetlandFraction = static_cast<double>(Wetland) / Land;
	}
	Stats.BuildMs = 1000.0 * (FPlatformTime::Seconds() - StartTime);
	return IsValid();
}
