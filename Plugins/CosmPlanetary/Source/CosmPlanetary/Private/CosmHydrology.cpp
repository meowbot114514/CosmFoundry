#include "CosmHydrology.h"

#include "Async/ParallelFor.h"
#include "CosmPlanetGeography.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/BufferArchive.h"

namespace
{
	FORCEINLINE float LerpF(float A, float B, float T)
	{
		return A + (B - A) * T;
	}

	FORCEINLINE int32 ClampIndex(int32 V, int32 MaxIndex)
	{
		return FMath::Clamp(V, 0, MaxIndex);
	}
}

void FCosmHydrologyGrid::Reset()
{
	N = 0;
	ExtentM = 0.0;
	CellM = 0.0;
	LocalBaseM = 0.0;
	WaterLevelM = 0.0;
	PlanetRadiusM = 0.0;
	Seed = 0;
	BaseHeights.Reset();
	Heights.Reset();
	WaterSurface.Reset();
	Flow.Reset();
	Flags.Reset();
	RiverField.Reset();
	RiverSurface.Reset();
	RiverCells = 0;
	LakeCells = 0;
	BuildTimeMs = 0.0;
}

bool FCosmHydrologyGrid::SaveToFile(const FString& Path) const
{
	if (!IsValid() || Path.IsEmpty())
	{
		return false;
	}
	FBufferArchive Ar;
	uint32 Magic = 0x43485944; // CHYD
	uint32 Version = 1;
	int32 NValue = N;
	int32 SeedValue = Seed;
	int32 RiverValue = RiverCells;
	int32 LakeValue = LakeCells;
	float Extent = static_cast<float>(ExtentM);
	float Cell = static_cast<float>(CellM);
	float LocalBase = static_cast<float>(LocalBaseM);
	float WaterLevel = static_cast<float>(WaterLevelM);
	float PlanetRadius = static_cast<float>(PlanetRadiusM);
	Ar << Magic << Version << NValue << SeedValue << Extent << Cell
		<< LocalBase << WaterLevel << PlanetRadius
		<< RiverValue << LakeValue;
	for (const FVector* V : { &LandingDir, &East, &North })
	{
		float X = static_cast<float>(V->X);
		float Y = static_cast<float>(V->Y);
		float Z = static_cast<float>(V->Z);
		Ar << X << Y << Z;
	}

	auto WriteFloats = [&Ar](const TArray<float>& Values)
	{
		int32 Count = Values.Num();
		Ar << Count;
		if (Count > 0)
		{
			Ar.Serialize(const_cast<float*>(Values.GetData()), Count * sizeof(float));
		}
	};
	WriteFloats(BaseHeights);
	WriteFloats(Heights);
	WriteFloats(WaterSurface);
	WriteFloats(Flow);
	WriteFloats(RiverField);
	WriteFloats(RiverSurface);
	int32 FlagCount = Flags.Num();
	Ar << FlagCount;
	if (FlagCount > 0)
	{
		Ar.Serialize(const_cast<uint8*>(Flags.GetData()), FlagCount);
	}

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	PlatformFile.CreateDirectoryTree(*FPaths::GetPath(Path));
	return FFileHelper::SaveArrayToFile(Ar, *Path);
}

bool FCosmHydrologyGrid::LoadFromFile(
	const FString& Path,
	int32 ExpectedSeed,
	const FVector& ExpectedLandingDir,
	double ExpectedExtentM,
	int32 ExpectedResolution,
	double ExpectedWaterLevelM)
{
	if (!FPaths::FileExists(Path))
	{
		return false;
	}
	TArray<uint8> Data;
	if (!FFileHelper::LoadFileToArray(Data, *Path))
	{
		return false;
	}
	FMemoryReader Ar(Data, true);
	uint32 Magic = 0;
	uint32 Version = 0;
	int32 LoadedN = 0;
	int32 LoadedSeed = 0;
	float LoadedExtent = 0.0f;
	float LoadedCell = 0.0f;
	float LoadedLocalBase = 0.0f;
	float LoadedWaterLevel = 0.0f;
	float LoadedPlanetRadius = 0.0f;
	int32 LoadedRiverCells = 0;
	int32 LoadedLakeCells = 0;
	Ar << Magic << Version << LoadedN << LoadedSeed << LoadedExtent
		<< LoadedCell << LoadedLocalBase << LoadedWaterLevel
		<< LoadedPlanetRadius << LoadedRiverCells << LoadedLakeCells;
	if (Magic != 0x43485944 || Version != 1 || LoadedN < 2
		|| LoadedSeed != ExpectedSeed
		|| FMath::Abs(LoadedExtent - ExpectedExtentM) > 1.0
		|| LoadedN != ExpectedResolution
		|| FMath::Abs(LoadedWaterLevel - ExpectedWaterLevelM) > 1.0)
	{
		return false;
	}

	FVector LoadedLanding;
	FVector LoadedEast;
	FVector LoadedNorth;
	float X = 0.0f;
	float Y = 0.0f;
	float Z = 0.0f;
	Ar << X << Y << Z;
	LoadedLanding = FVector(X, Y, Z);
	Ar << X << Y << Z;
	LoadedEast = FVector(X, Y, Z);
	Ar << X << Y << Z;
	LoadedNorth = FVector(X, Y, Z);
	if (FVector::DistSquared(LoadedLanding, ExpectedLandingDir) > 1.0e-8)
	{
		return false;
	}
	// The frame is part of the ground layer identity; do not load a tile grid
	// baked for a different orientation.
	if (FVector::DotProduct(LoadedLanding, ExpectedLandingDir) < 0.999999)
	{
		return false;
	}

	auto ReadFloats = [&Ar](TArray<float>& Values) -> bool
	{
		int32 Count = 0;
		Ar << Count;
		if (Count < 0 || Count > 2000000)
		{
			return false;
		}
		Values.SetNumUninitialized(Count);
		if (Count > 0)
		{
			Ar.Serialize(Values.GetData(), Count * sizeof(float));
		}
		return true;
	};
	const int32 ExpectedCount = LoadedN * LoadedN;
	if (!ReadFloats(BaseHeights) || BaseHeights.Num() != ExpectedCount
		|| !ReadFloats(Heights) || Heights.Num() != ExpectedCount
		|| !ReadFloats(WaterSurface) || WaterSurface.Num() != ExpectedCount
		|| !ReadFloats(Flow) || Flow.Num() != ExpectedCount
		|| !ReadFloats(RiverField) || RiverField.Num() != ExpectedCount
		|| !ReadFloats(RiverSurface) || RiverSurface.Num() != ExpectedCount)
	{
		Reset();
		return false;
	}
	int32 FlagCount = 0;
	Ar << FlagCount;
	if (FlagCount != ExpectedCount)
	{
		Reset();
		return false;
	}
	Flags.SetNumUninitialized(FlagCount);
	if (FlagCount > 0)
	{
		Ar.Serialize(Flags.GetData(), FlagCount);
	}

	N = LoadedN;
	Seed = LoadedSeed;
	ExtentM = LoadedExtent;
	CellM = LoadedCell;
	LocalBaseM = LoadedLocalBase;
	WaterLevelM = LoadedWaterLevel;
	PlanetRadiusM = LoadedPlanetRadius;
	LandingDir = LoadedLanding;
	East = LoadedEast;
	North = LoadedNorth;
	RiverCells = LoadedRiverCells;
	LakeCells = LoadedLakeCells;
	BuildTimeMs = 0.0;
	return true;
}

FVector FCosmHydrologyGrid::DirAt(double LocalX, double LocalY) const
{
	const FVector Tangent = East * LocalX + North * LocalY;
	return (LandingDir * PlanetRadiusM + Tangent).GetSafeNormal();
}

float FCosmHydrologyGrid::EdgeFade(double LocalX, double LocalY) const
{
	const double Half = ExtentM * 0.5;
	const double Edge = FMath::Min(
		FMath::Min(LocalX + Half, Half - LocalX),
		FMath::Min(LocalY + Half, Half - LocalY));
	const double FadeM = FMath::Max(CellM * 24.0, 1500.0);
	return static_cast<float>(FMath::Clamp(Edge / FadeM, 0.0, 1.0));
}

void FCosmHydrologyGrid::Build(
	const UCosmPlanetGeography* Geography,
	const FVector& InLandingDir,
	const FVector& InEast,
	const FVector& InNorth,
	double InLocalBaseM,
	double InPlanetRadiusM,
	double InExtentM,
	int32 Resolution,
	int32 InSeed,
	double InWaterLevelM,
	const TFunction<double(double, double)>& HeightSampler)
{
	Reset();

	if (!Geography || !Geography->IsInitialized() || !HeightSampler)
	{
		return;
	}

	const double StartTime = FPlatformTime::Seconds();

	N = FMath::Clamp(Resolution, 33, 1025);
	if ((N & 1) == 0)
	{
		++N;
	}
	ExtentM = FMath::Max(InExtentM, 1000.0);
	CellM = ExtentM / static_cast<double>(N - 1);
	LocalBaseM = InLocalBaseM;
	PlanetRadiusM = FMath::Max(InPlanetRadiusM, 1000.0);
	WaterLevelM = InWaterLevelM;
	Seed = InSeed;
	LandingDir = InLandingDir.GetSafeNormal();
	East = InEast.GetSafeNormal();
	North = InNorth.GetSafeNormal();
	if (LandingDir.IsNearlyZero())
	{
		LandingDir = FVector(0.0, 0.0, 1.0);
	}

	const int32 Count = N * N;
	BaseHeights.SetNumUninitialized(Count);

	// Analytic terrain, sampled in parallel. The callback is a pure function of
	// local meters; it uses the same planet geography and local noise as the
	// renderer, so the erosion input matches what the player sees.
	ParallelFor(Count, [this, &HeightSampler, Count](int32 Idx)
	{
		const int32 J = Idx / N;
		const int32 I = Idx - J * N;
		const double LocalX = -ExtentM * 0.5 + I * CellM;
		const double LocalY = -ExtentM * 0.5 + J * CellM;
		BaseHeights[Idx] = static_cast<float>(HeightSampler(LocalX, LocalY));
	});

	Heights = BaseHeights;
	WaterSurface.Init(0.0f, Count);
	Flow.Init(0.0f, Count);
	Flags.Init(0, Count);

	// 1) Thermal erosion: move material down slopes above the talus angle.
	ThermalErosion(35.0f, 3);

	// 2) Priority-flood depression filling. Boundary and ocean cells are the
	//    outlets; interior depressions fill to their lowest spill point.
	TArray<int32> SpillTo;
	TArray<uint8> Visited;
	TArray<int32> Order;
	TArray<float> Filled;
	SpillTo.Init(-1, Count);
	Visited.Init(0, Count);
	Filled = Heights;
	Order.Reserve(Count);

	TArray<int32> Heap;
	Heap.Reserve(Count);
	auto HeapLess = [&Filled](int32 A, int32 B)
	{
		return Filled[A] < Filled[B];
	};
	auto HeapPush = [&Heap, &HeapLess](int32 InIndex)
	{
		int32 At = Heap.Add(InIndex);
		while (At > 0)
		{
			const int32 Parent = (At - 1) / 2;
			if (!HeapLess(Heap[At], Heap[Parent]))
			{
				break;
			}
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
				if (Left < Heap.Num() && HeapLess(Heap[Left], Heap[Smallest]))
				{
					Smallest = Left;
				}
				if (Right < Heap.Num() && HeapLess(Heap[Right], Heap[Smallest]))
				{
					Smallest = Right;
				}
				if (Smallest == At)
				{
					break;
				}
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

	for (int32 I = 0; I < N; ++I)
	{
		AddSource(Index(I, 0));
		AddSource(Index(I, N - 1));
	}
	for (int32 J = 0; J < N; ++J)
	{
		AddSource(Index(0, J));
		AddSource(Index(N - 1, J));
	}
	for (int32 Idx = 0; Idx < Count; ++Idx)
	{
		if (Heights[Idx] <= static_cast<float>(WaterLevelM) + 0.01f)
		{
			AddSource(Idx);
		}
	}

	const int32 NeighborI[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
	const int32 NeighborJ[8] = { -1, -1, -1, 0, 0, 1, 1, 1 };

	while (Heap.Num() > 0)
	{
		const int32 Idx = HeapPop();
		Order.Add(Idx);

		const int32 J = Idx / N;
		const int32 I = Idx - J * N;
		for (int32 Dir = 0; Dir < 8; ++Dir)
		{
			const int32 NI = I + NeighborI[Dir];
			const int32 NJ = J + NeighborJ[Dir];
			if (NI < 0 || NI >= N || NJ < 0 || NJ >= N)
			{
				continue;
			}
			const int32 NIdx = Index(NI, NJ);
			if (Visited[NIdx])
			{
				continue;
			}

			Visited[NIdx] = 1;
			Filled[NIdx] = FMath::Max(Heights[NIdx], Filled[Idx]);
			SpillTo[NIdx] = Idx;
			HeapPush(NIdx);
		}
	}

	// A connected grid always floods fully, but keep a safe fallback.
	if (Order.Num() < Count)
	{
		for (int32 Idx = 0; Idx < Count; ++Idx)
		{
			if (!Visited[Idx])
			{
				Visited[Idx] = 1;
				Filled[Idx] = Heights[Idx];
				Order.Add(Idx);
			}
		}
	}

	// 3) Lakes: filled depressions below the cap become water. Deep basins are
	//    left as dry valleys (the 51 km patch boundary is artificial).
	constexpr float MaxLakeDepthM = 60.0f;
	for (int32 Idx = 0; Idx < Count; ++Idx)
	{
		if (Heights[Idx] <= static_cast<float>(WaterLevelM) + 0.5f)
		{
			continue;
		}
		const float Depth = Filled[Idx] - Heights[Idx];
		if (Depth > 2.5f && Depth <= MaxLakeDepthM)
		{
			Flags[Idx] |= 1 | 2;
			WaterSurface[Idx] = Filled[Idx];
			++LakeCells;
		}
	}

	// 4) Downstream direction. Lakes follow the spill tree (so their outflow
	//    exists); normal cells take the steepest filled descent.
	TArray<int32> Downstream;
	Downstream.Init(-1, Count);
	for (int32 Idx = 0; Idx < Count; ++Idx)
	{
		if (Heights[Idx] <= static_cast<float>(WaterLevelM) + 0.5f)
		{
			continue;
		}
		if (Flags[Idx] & 2)
		{
			Downstream[Idx] = SpillTo[Idx];
			continue;
		}

		const int32 J = Idx / N;
		const int32 I = Idx - J * N;
		int32 BestIdx = -1;
		float BestH = Filled[Idx];
		for (int32 Dir = 0; Dir < 8; ++Dir)
		{
			const int32 NI = I + NeighborI[Dir];
			const int32 NJ = J + NeighborJ[Dir];
			if (NI < 0 || NI >= N || NJ < 0 || NJ >= N)
			{
				continue;
			}
			const int32 NIdx = Index(NI, NJ);
			if (Filled[NIdx] < BestH - 0.01f)
			{
				BestH = Filled[NIdx];
				BestIdx = NIdx;
			}
		}
		Downstream[Idx] = BestIdx >= 0 ? BestIdx : SpillTo[Idx];
	}

	// 5) Flow accumulation in reverse flood order (downslope first). The
	//    priority-flood order guarantees every downstream cell comes earlier.
	Flow.Init(1.0f, Count);
	for (int32 OrderIdx = Order.Num() - 1; OrderIdx >= 0; --OrderIdx)
	{
		const int32 Idx = Order[OrderIdx];
		const int32 Down = Downstream[Idx];
		if (Down >= 0)
		{
			Flow[Down] += Flow[Idx];
		}
	}
	for (int32 Idx = 0; Idx < Count; ++Idx)
	{
		if (Heights[Idx] <= static_cast<float>(WaterLevelM) + 0.5f)
		{
			Flow[Idx] = 0.0f;
		}
	}

	// 6) Rivers: carve channels where upstream area exceeds the threshold.
	//    The water surface is the pre-carve filled height; the bed is lowered.
	constexpr float RiverThreshold = 1800.0f;
	constexpr float MaxRiverDepthM = 9.0f;
	for (int32 Idx = 0; Idx < Count; ++Idx)
	{
		if (Heights[Idx] <= static_cast<float>(WaterLevelM) + 0.5f)
		{
			continue;
		}
		if (Flags[Idx] & 2)
		{
			continue;
		}
		const float Accum = Flow[Idx];
		if (Accum < RiverThreshold)
		{
			continue;
		}

		const float Strength = FMath::Clamp(
			FMath::Log2(Accum / RiverThreshold) / 4.0f, 0.0f, 1.0f);
		const float Depth = 2.0f + MaxRiverDepthM * Strength;
		WaterSurface[Idx] = Filled[Idx];
		Heights[Idx] = FMath::Max(
			Heights[Idx] - Depth,
			static_cast<float>(WaterLevelM) - 25.0f);
		Flags[Idx] |= 1 | 4;
		++RiverCells;
	}

	// Dry land's water surface equals its terrain, so the bilinear water test
	// (water surface > terrain) cleanly distinguishes channels/lakes.
	for (int32 Idx = 0; Idx < Count; ++Idx)
	{
		if (!(Flags[Idx] & 1))
		{
			WaterSurface[Idx] = Heights[Idx];
		}
	}

	// 7) Smooth river centerlines and rasterize a sub-cell signed-distance
	//    field. D8 flow gives blocky 100 m channels; Chaikin-smoothed polylines
	//    plus bilinear field sampling produce narrow, curved rivers at 5 m tiles.
	RiverField.Init(-static_cast<float>(CellM) * 2.0f, Count);
	RiverSurface = Heights;
	TArray<float> BestRiverDist;
	BestRiverDist.Init(1.0e9f, Count);

	TArray<int32> UpstreamRiverCount;
	UpstreamRiverCount.Init(0, Count);
	for (int32 Idx = 0; Idx < Count; ++Idx)
	{
		if ((Flags[Idx] & 4) == 0)
		{
			continue;
		}
		const int32 Down = Downstream[Idx];
		if (Down >= 0 && (Flags[Down] & 4) != 0)
		{
			++UpstreamRiverCount[Down];
		}
	}

	auto RasterizeRiverSegment = [this, &BestRiverDist](
		const FVector2D& A, const FVector2D& B,
		float HalfWidthA, float HalfWidthB,
		float SurfaceA, float SurfaceB)
	{
		const FVector2D AB = B - A;
		const double LengthSq = AB.SizeSquared();
		if (LengthSq < 1.0e-6)
		{
			return;
		}

		const double Half = ExtentM * 0.5;
		const double Expand = FMath::Max(HalfWidthA, HalfWidthB) + CellM * 2.0;
		const double MinX = FMath::Min(A.X, B.X) - Expand;
		const double MaxX = FMath::Max(A.X, B.X) + Expand;
		const double MinY = FMath::Min(A.Y, B.Y) - Expand;
		const double MaxY = FMath::Max(A.Y, B.Y) + Expand;
		const int32 I0 = FMath::Clamp(
			FMath::FloorToInt32((MinX + Half) / CellM), 0, N - 1);
		const int32 I1 = FMath::Clamp(
			FMath::CeilToInt32((MaxX + Half) / CellM), 0, N - 1);
		const int32 J0 = FMath::Clamp(
			FMath::FloorToInt32((MinY + Half) / CellM), 0, N - 1);
		const int32 J1 = FMath::Clamp(
			FMath::CeilToInt32((MaxY + Half) / CellM), 0, N - 1);

		for (int32 J = J0; J <= J1; ++J)
		{
			for (int32 I = I0; I <= I1; ++I)
			{
				const FVector2D P(
					-Half + (static_cast<double>(I) + 0.5) * CellM,
					-Half + (static_cast<double>(J) + 0.5) * CellM);
				const double T = FMath::Clamp(
					FVector2D::DotProduct(P - A, AB) / LengthSq, 0.0, 1.0);
				const FVector2D Closest = A + AB * T;
				const double Dist = (P - Closest).Size();
				const float HalfWidth = static_cast<float>(
					FMath::Lerp(static_cast<double>(HalfWidthA),
						static_cast<double>(HalfWidthB), T));
				const float Value = HalfWidth - static_cast<float>(Dist);

				const int32 Idx = Index(I, J);
				if (Value > RiverField[Idx])
				{
					RiverField[Idx] = Value;
				}
				if (Dist < BestRiverDist[Idx])
				{
					BestRiverDist[Idx] = static_cast<float>(Dist);
					RiverSurface[Idx] = static_cast<float>(
						FMath::Lerp(static_cast<double>(SurfaceA),
							static_cast<double>(SurfaceB), T));
				}
			}
		}
	};

	const double HalfExtent = ExtentM * 0.5;
	for (int32 StartIdx = 0; StartIdx < Count; ++StartIdx)
	{
		if ((Flags[StartIdx] & 4) == 0 || UpstreamRiverCount[StartIdx] == 1)
		{
			continue;
		}

		TArray<FVector2D> Points;
		TArray<float> Widths;
		TArray<float> Surfaces;
		int32 Cur = StartIdx;
		int32 Steps = 0;
		while (Cur >= 0 && (Flags[Cur] & 4) != 0 && Steps < 4096)
		{
			const int32 J = Cur / N;
			const int32 I = Cur - J * N;
			Points.Add(FVector2D(
				-HalfExtent + (static_cast<double>(I) + 0.5) * CellM,
				-HalfExtent + (static_cast<double>(J) + 0.5) * CellM));
			const float Strength = FMath::Clamp(
				FMath::Log2(Flow[Cur] / RiverThreshold) / 4.0f, 0.0f, 1.0f);
			Widths.Add(20.0f + 30.0f * Strength);
			Surfaces.Add(Filled[Cur]);
			Cur = Downstream[Cur];
			++Steps;
		}
		if (Points.Num() < 2)
		{
			continue;
		}

		// Chaikin corner cutting, two passes, endpoints preserved.
		for (int32 Pass = 0; Pass < 2 && Points.Num() < 512; ++Pass)
		{
			TArray<FVector2D> NewPoints;
			TArray<float> NewWidths;
			TArray<float> NewSurfaces;
			NewPoints.Reserve(Points.Num() * 2);
			NewWidths.Reserve(Points.Num() * 2);
			NewSurfaces.Reserve(Points.Num() * 2);
			NewPoints.Add(Points[0]);
			NewWidths.Add(Widths[0]);
			NewSurfaces.Add(Surfaces[0]);
			for (int32 P = 0; P < Points.Num() - 1; ++P)
			{
				const FVector2D& P0 = Points[P];
				const FVector2D& P1 = Points[P + 1];
				NewPoints.Add(P0 * 0.75 + P1 * 0.25);
				NewWidths.Add(Widths[P] * 0.75f + Widths[P + 1] * 0.25f);
				NewSurfaces.Add(Surfaces[P] * 0.75f + Surfaces[P + 1] * 0.25f);
				NewPoints.Add(P0 * 0.25 + P1 * 0.75);
				NewWidths.Add(Widths[P] * 0.25f + Widths[P + 1] * 0.75f);
				NewSurfaces.Add(Surfaces[P] * 0.25f + Surfaces[P + 1] * 0.75f);
			}
			NewPoints.Add(Points.Last());
			NewWidths.Add(Widths.Last());
			NewSurfaces.Add(Surfaces.Last());
			Points = MoveTemp(NewPoints);
			Widths = MoveTemp(NewWidths);
			Surfaces = MoveTemp(NewSurfaces);
		}

		for (int32 P = 0; P < Points.Num() - 1; ++P)
		{
			RasterizeRiverSegment(
				Points[P], Points[P + 1],
				Widths[P], Widths[P + 1],
				Surfaces[P], Surfaces[P + 1]);
		}
	}

	BuildTimeMs = (FPlatformTime::Seconds() - StartTime) * 1000.0;
}

void FCosmHydrologyGrid::ThermalErosion(float TalusM, int32 Passes)
{
	if (!IsValid() || Passes <= 0)
	{
		return;
	}

	const int32 Count = N * N;
	TArray<float> Delta;
	Delta.SetNumZeroed(Count);

	const int32 NeighborI[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
	const int32 NeighborJ[8] = { -1, -1, -1, 0, 0, 1, 1, 1 };

	for (int32 Pass = 0; Pass < Passes; ++Pass)
	{
		FMemory::Memzero(Delta.GetData(), Count * sizeof(float));
		for (int32 J = 1; J < N - 1; ++J)
		{
			for (int32 I = 1; I < N - 1; ++I)
			{
				const int32 Idx = Index(I, J);
				if (Heights[Idx] <= static_cast<float>(WaterLevelM) + 0.1f)
				{
					continue;
				}

				int32 LowestIdx = -1;
				float LowestH = Heights[Idx];
				for (int32 Dir = 0; Dir < 8; ++Dir)
				{
					const int32 NIdx = Index(I + NeighborI[Dir], J + NeighborJ[Dir]);
					if (Heights[NIdx] < LowestH)
					{
						LowestH = Heights[NIdx];
						LowestIdx = NIdx;
					}
				}
				if (LowestIdx < 0)
				{
					continue;
				}

				const float Diff = Heights[Idx] - LowestH;
				if (Diff <= TalusM)
				{
					continue;
				}
				const float Move = FMath::Min((Diff - TalusM) * 0.35f, 25.0f);
				Delta[Idx] -= Move;
				Delta[LowestIdx] += Move;
			}
		}

		for (int32 Idx = 0; Idx < Count; ++Idx)
		{
			Heights[Idx] += Delta[Idx];
		}
	}
}

bool FCosmHydrologyGrid::Sample(double LocalX, double LocalY, FCosmHydrologySample& OutSample) const
{
	OutSample = FCosmHydrologySample();
	if (!IsValid() || !IsInside(LocalX, LocalY))
	{
		return false;
	}

	const double Half = ExtentM * 0.5;
	const double U = (LocalX + Half) / CellM;
	const double V = (LocalY + Half) / CellM;
	const int32 I0 = FMath::Clamp(FMath::FloorToInt32(U), 0, N - 2);
	const int32 J0 = FMath::Clamp(FMath::FloorToInt32(V), 0, N - 2);
	const int32 I1 = I0 + 1;
	const int32 J1 = J0 + 1;
	const float TU = static_cast<float>(FMath::Clamp(U - I0, 0.0, 1.0));
	const float TV = static_cast<float>(FMath::Clamp(V - J0, 0.0, 1.0));

	auto Bilinear = [this, I0, I1, J0, J1, TU, TV](const TArray<float>& Field)
	{
		const float A = LerpF(Field[Index(I0, J0)], Field[Index(I1, J0)], TU);
		const float B = LerpF(Field[Index(I0, J1)], Field[Index(I1, J1)], TU);
		return LerpF(A, B, TV);
	};

	const float HydroH = Bilinear(Heights);
	const float BaseH = Bilinear(BaseHeights);
	const float SurfaceH = Bilinear(WaterSurface);
	const float RiverMask = Bilinear(RiverField);
	const float RiverSurf = Bilinear(RiverSurface);
	const float Fade = EdgeFade(LocalX, LocalY);

	OutSample.HeightM = static_cast<double>(LerpF(BaseH, HydroH, Fade));
	const float Depth = FMath::Max(0.0f, SurfaceH - HydroH);
	OutSample.Flow = static_cast<double>(Bilinear(Flow));

	const int32 NearestI = ClampIndex(FMath::RoundToInt32(U), N - 1);
	const int32 NearestJ = ClampIndex(FMath::RoundToInt32(V), N - 1);
	const uint8 NearestFlags = Flags[Index(NearestI, NearestJ)];

	const bool bLake = Fade > 0.55f
		&& (NearestFlags & 2) != 0
		&& Depth > 0.12f
		&& (OutSample.HeightM + Depth * Fade) > WaterLevelM + 0.5;
	const bool bRiver = Fade > 0.55f
		&& !bLake
		&& RiverMask > 0.0f;

	OutSample.bLake = bLake;
	OutSample.bRiver = bRiver;
	OutSample.bWater = bLake || bRiver;
	if (bLake)
	{
		OutSample.WaterSurfaceM = OutSample.HeightM + Depth * Fade;
	}
	else if (bRiver)
	{
		OutSample.WaterSurfaceM = FMath::Max(
			static_cast<double>(RiverSurf), OutSample.HeightM + 0.2);
	}
	else
	{
		OutSample.WaterSurfaceM = OutSample.HeightM;
	}

	return true;
}

bool FCosmHydrologyGrid::SampleHeight(double LocalX, double LocalY, double& OutHeightM) const
{
	FCosmHydrologySample SampleData;
	if (!Sample(LocalX, LocalY, SampleData))
	{
		return false;
	}
	OutHeightM = SampleData.HeightM;
	return true;
}
