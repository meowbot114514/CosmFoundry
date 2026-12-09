#include "CosmHexGrid.h"

#include "Algo/Reverse.h"

namespace
{
	constexpr int32 IcoFaceCount = 20;

	const int32 IcoFaces[IcoFaceCount][3] =
	{
		{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
		{1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
		{3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9},
		{4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}
	};

	void BuildIcosahedron(TArray<FVector>& OutVerts)
	{
		const double Phi = (1.0 + FMath::Sqrt(5.0)) * 0.5;
		const double Raw[12][3] =
		{
			{-1.0, Phi, 0.0}, {1.0, Phi, 0.0}, {-1.0, -Phi, 0.0}, {1.0, -Phi, 0.0},
			{0.0, -1.0, Phi}, {0.0, 1.0, Phi}, {0.0, -1.0, -Phi}, {0.0, 1.0, -Phi},
			{Phi, 0.0, -1.0}, {Phi, 0.0, 1.0}, {-Phi, 0.0, -1.0}, {-Phi, 0.0, 1.0}
		};

		OutVerts.Reset(12);
		for (const auto& V : Raw)
		{
			OutVerts.Add(FVector(V[0], V[1], V[2]).GetSafeNormal());
		}
	}
}

void UCosmHexGrid::Build(int32 InFrequency)
{
	Frequency = FMath::Clamp(InFrequency, 4, 96);
	bBuilt = false;

	Centers.Reset();
	CornerDirs.Reset();
	CornerOffsets.Reset();
	NeighborIndices.Reset();
	NeighborOffsets.Reset();
	LookupBuckets.Reset();

	TArray<FVector> Ico;
	BuildIcosahedron(Ico);

	TArray<FVector> Verts;
	Verts.Reserve(10 * Frequency * Frequency + 2);
	TMap<FIntVector, int32> VertMap;
	TArray<FIntVector> Tris;
	Tris.Reserve(IcoFaceCount * Frequency * Frequency * 2);

	auto AddVertex = [&Verts, &VertMap](const FVector& Dir) -> int32
	{
		const FVector D = Dir.GetSafeNormal();
		const FIntVector Key(
			FMath::RoundToInt(D.X * 1000000.0),
			FMath::RoundToInt(D.Y * 1000000.0),
			FMath::RoundToInt(D.Z * 1000000.0));
		if (const int32* Found = VertMap.Find(Key))
		{
			return *Found;
		}
		const int32 Index = Verts.Add(D);
		VertMap.Add(Key, Index);
		return Index;
	};

	auto AddTriangle = [&Tris, &Verts](int32 A, int32 B, int32 C)
	{
		if (A == B || B == C || A == C)
		{
			return;
		}
		const FVector N = FVector::CrossProduct(Verts[B] - Verts[A], Verts[C] - Verts[A]);
		if (FVector::DotProduct(N, Verts[A] + Verts[B] + Verts[C]) < 0.0)
		{
			Swap(B, C);
		}
		Tris.Add(FIntVector(A, B, C));
	};

	for (int32 FaceIndex = 0; FaceIndex < IcoFaceCount; ++FaceIndex)
	{
		const FVector A = Ico[IcoFaces[FaceIndex][0]];
		const FVector B = Ico[IcoFaces[FaceIndex][1]];
		const FVector C = Ico[IcoFaces[FaceIndex][2]];
		const int32 Stride = Frequency + 1;
		TArray<int32> Grid;
		Grid.SetNumZeroed(Stride * Stride);

		for (int32 I = 0; I <= Frequency; ++I)
		{
			for (int32 J = 0; J <= Frequency - I; ++J)
			{
				const double WA = static_cast<double>(Frequency - I - J) / Frequency;
				const double WB = static_cast<double>(I) / Frequency;
				const double WC = static_cast<double>(J) / Frequency;
				const FVector Dir = (A * WA + B * WB + C * WC).GetSafeNormal();
				Grid[I * Stride + J] = AddVertex(Dir);
			}
		}

		for (int32 I = 0; I < Frequency; ++I)
		{
			for (int32 J = 0; J < Frequency - I; ++J)
			{
				const int32 V0 = Grid[I * Stride + J];
				const int32 V1 = Grid[(I + 1) * Stride + J];
				const int32 V2 = Grid[I * Stride + J + 1];
				AddTriangle(V0, V1, V2);
				if (I + J < Frequency - 1)
				{
					const int32 V3 = Grid[(I + 1) * Stride + J + 1];
					AddTriangle(V1, V3, V2);
				}
			}
		}
	}

	TArray<TArray<int32>> VertexFaces;
	VertexFaces.SetNum(Verts.Num());
	for (int32 TriIndex = 0; TriIndex < Tris.Num(); ++TriIndex)
	{
		const FIntVector& T = Tris[TriIndex];
		VertexFaces[T.X].Add(TriIndex);
		VertexFaces[T.Y].Add(TriIndex);
		VertexFaces[T.Z].Add(TriIndex);
	}

	TArray<int32> CellOfVertex;
	CellOfVertex.Init(INDEX_NONE, Verts.Num());
	TArray<int32> CellVertexIndex;

	CornerOffsets.Add(0);
	Centers.Reserve(Verts.Num());
	CellVertexIndex.Reserve(Verts.Num());

	for (int32 VertexIndex = 0; VertexIndex < Verts.Num(); ++VertexIndex)
	{
		const FVector Center = Verts[VertexIndex];
		const FVector Ref = FMath::Abs(Center.Z) > 0.9
			? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
		const FVector E1 = FVector::CrossProduct(Center, Ref).GetSafeNormal();
		const FVector E2 = FVector::CrossProduct(Center, E1).GetSafeNormal();

		TArray<TPair<double, FVector>> Around;
		Around.Reserve(VertexFaces[VertexIndex].Num());
		for (const int32 TriIndex : VertexFaces[VertexIndex])
		{
			const FIntVector& T = Tris[TriIndex];
			const FVector FaceCenter =
				(Verts[T.X] + Verts[T.Y] + Verts[T.Z]).GetSafeNormal();
			const double Angle = FMath::Atan2(
				FVector::DotProduct(FaceCenter, E2),
				FVector::DotProduct(FaceCenter, E1));
			Around.Add(TPair<double, FVector>(Angle, FaceCenter));
		}
		Around.Sort([](const TPair<double, FVector>& L, const TPair<double, FVector>& R)
		{
			return L.Key < R.Key;
		});

		if (Around.Num() < 3)
		{
			continue;
		}

		TArray<FVector> Corners;
		Corners.Reserve(Around.Num());
		for (const TPair<double, FVector>& Pair : Around)
		{
			Corners.Add(Pair.Value);
		}

		const FVector PolyNormal = FVector::CrossProduct(
			Corners[1] - Corners[0],
			Corners[2] - Corners[0]);
		if (FVector::DotProduct(PolyNormal, Center) < 0.0)
		{
			Algo::Reverse(Corners);
		}

		const int32 CellIndex = Centers.Add(Center);
		CellOfVertex[VertexIndex] = CellIndex;
		CellVertexIndex.Add(VertexIndex);
		CornerDirs.Append(Corners);
		CornerOffsets.Add(CornerDirs.Num());
	}

	if (Centers.IsEmpty())
	{
		CornerOffsets.Reset();
		return;
	}

	// Adjacency: two cells share an edge when their icosphere vertices share a triangle.
	TArray<TArray<int32>> VertexAdj;
	VertexAdj.SetNum(Verts.Num());
	for (const FIntVector& T : Tris)
	{
		VertexAdj[T.X].Add(T.Y); VertexAdj[T.X].Add(T.Z);
		VertexAdj[T.Y].Add(T.X); VertexAdj[T.Y].Add(T.Z);
		VertexAdj[T.Z].Add(T.X); VertexAdj[T.Z].Add(T.Y);
	}

	NeighborOffsets.Add(0);
	for (int32 CellIndex = 0; CellIndex < Centers.Num(); ++CellIndex)
	{
		const int32 VertexIndex = CellVertexIndex[CellIndex];
		TArray<int32> Mapped;
		Mapped.Reserve(VertexAdj[VertexIndex].Num());
		for (const int32 OtherVertex : VertexAdj[VertexIndex])
		{
			const int32 OtherCell = CellOfVertex[OtherVertex];
			if (OtherCell != INDEX_NONE)
			{
				Mapped.Add(OtherCell);
			}
		}
		Mapped.Sort();
		for (int32 Index = Mapped.Num() - 1; Index > 0; --Index)
		{
			if (Mapped[Index] == Mapped[Index - 1])
			{
				Mapped.RemoveAt(Index);
			}
		}
		NeighborIndices.Append(Mapped);
		NeighborOffsets.Add(NeighborIndices.Num());
	}

	BuildLookupBuckets();
	bBuilt = Centers.Num() > 0 && NeighborOffsets.Num() == Centers.Num() + 1;
}

int32 UCosmHexGrid::MakeLookupKey(const FVector& Dir) const
{
	const double Scale = LookupResolution * 0.5;
	const int32 IX = FMath::Clamp(
		FMath::FloorToInt((Dir.X + 1.0) * Scale), 0, LookupResolution - 1);
	const int32 IY = FMath::Clamp(
		FMath::FloorToInt((Dir.Y + 1.0) * Scale), 0, LookupResolution - 1);
	const int32 IZ = FMath::Clamp(
		FMath::FloorToInt((Dir.Z + 1.0) * Scale), 0, LookupResolution - 1);
	return (IX * LookupResolution + IY) * LookupResolution + IZ;
}

void UCosmHexGrid::BuildLookupBuckets()
{
	LookupBuckets.Reset();
	LookupBuckets.SetNum(LookupResolution * LookupResolution * LookupResolution);
	for (int32 CellIndex = 0; CellIndex < Centers.Num(); ++CellIndex)
	{
		LookupBuckets[MakeLookupKey(Centers[CellIndex])].Add(CellIndex);
	}
}

const FVector& UCosmHexGrid::GetCenterDir(int32 CellIndex) const
{
	static const FVector Fallback(0.0, 0.0, 1.0);
	return Centers.IsValidIndex(CellIndex) ? Centers[CellIndex] : Fallback;
}

int32 UCosmHexGrid::GetCornerCount(int32 CellIndex) const
{
	if (!CornerOffsets.IsValidIndex(CellIndex) || !CornerOffsets.IsValidIndex(CellIndex + 1))
	{
		return 0;
	}
	return CornerOffsets[CellIndex + 1] - CornerOffsets[CellIndex];
}

void UCosmHexGrid::CopyCorners(int32 CellIndex, TArray<FVector>& OutCorners) const
{
	OutCorners.Reset();
	const int32 Count = GetCornerCount(CellIndex);
	if (Count <= 0)
	{
		return;
	}
	OutCorners.Reserve(Count);
	const int32 Start = CornerOffsets[CellIndex];
	for (int32 Offset = 0; Offset < Count; ++Offset)
	{
		OutCorners.Add(CornerDirs[Start + Offset]);
	}
}

int32 UCosmHexGrid::GetNeighborCount(int32 CellIndex) const
{
	if (!NeighborOffsets.IsValidIndex(CellIndex) || !NeighborOffsets.IsValidIndex(CellIndex + 1))
	{
		return 0;
	}
	return NeighborOffsets[CellIndex + 1] - NeighborOffsets[CellIndex];
}

int32 UCosmHexGrid::GetNeighbor(int32 CellIndex, int32 NeighborSlot) const
{
	const int32 Count = GetNeighborCount(CellIndex);
	if (NeighborSlot < 0 || NeighborSlot >= Count)
	{
		return INDEX_NONE;
	}
	return NeighborIndices[NeighborOffsets[CellIndex] + NeighborSlot];
}

int32 UCosmHexGrid::FindCellAtDir(const FVector& PlanetLocalUnitDir) const
{
	if (Centers.IsEmpty())
	{
		return INDEX_NONE;
	}

	FVector Dir = PlanetLocalUnitDir;
	if (!Dir.Normalize())
	{
		return INDEX_NONE;
	}

	int32 Best = INDEX_NONE;
	double BestDot = -2.0;
	auto Consider = [this, &Dir, &Best, &BestDot](int32 CellIndex)
	{
		const double Dot = FVector::DotProduct(Centers[CellIndex], Dir);
		if (Dot > BestDot)
		{
			BestDot = Dot;
			Best = CellIndex;
		}
	};

	if (LookupBuckets.Num() == LookupResolution * LookupResolution * LookupResolution)
	{
		const double Scale = LookupResolution * 0.5;
		const int32 CenterX = FMath::Clamp(
			FMath::FloorToInt((Dir.X + 1.0) * Scale), 0, LookupResolution - 1);
		const int32 CenterY = FMath::Clamp(
			FMath::FloorToInt((Dir.Y + 1.0) * Scale), 0, LookupResolution - 1);
		const int32 CenterZ = FMath::Clamp(
			FMath::FloorToInt((Dir.Z + 1.0) * Scale), 0, LookupResolution - 1);

		for (int32 DZ = -2; DZ <= 2; ++DZ)
		{
			const int32 CZ = CenterZ + DZ;
			if (CZ < 0 || CZ >= LookupResolution)
			{
				continue;
			}
			for (int32 DY = -2; DY <= 2; ++DY)
			{
				const int32 CY = CenterY + DY;
				if (CY < 0 || CY >= LookupResolution)
				{
					continue;
				}
				for (int32 DX = -2; DX <= 2; ++DX)
				{
					const int32 CX = CenterX + DX;
					if (CX < 0 || CX >= LookupResolution)
					{
						continue;
					}
					const int32 BucketKey =
						(CX * LookupResolution + CY) * LookupResolution + CZ;
					for (const int32 CellIndex : LookupBuckets[BucketKey])
					{
						Consider(CellIndex);
					}
				}
			}
		}
	}

	// Sparse/low-frequency grids can have a nearest center outside the probe
	// volume; fall back to an exact scan. Same for bucket borders.
	if (Best == INDEX_NONE || BestDot < 0.9)
	{
		for (int32 CellIndex = 0; CellIndex < Centers.Num(); ++CellIndex)
		{
			Consider(CellIndex);
		}
	}

	return Best;
}

double UCosmHexGrid::GetSpanM(int32 CellIndex, double RadiusM) const
{
	const int32 Count = GetCornerCount(CellIndex);
	if (Count <= 0)
	{
		return 0.0;
	}

	const FVector& Center = Centers[CellIndex];
	double MaxAngle = 0.0;
	for (int32 Offset = 0; Offset < Count; ++Offset)
	{
		const FVector& Corner = CornerDirs[CornerOffsets[CellIndex] + Offset];
		const double Dot = FMath::Clamp(FVector::DotProduct(Center, Corner), -1.0, 1.0);
		MaxAngle = FMath::Max(MaxAngle, FMath::Acos(Dot));
	}
	return 2.0 * MaxAngle * RadiusM;
}

double UCosmHexGrid::GetAreaM2(int32 CellIndex, double RadiusM) const
{
	const int32 Count = GetCornerCount(CellIndex);
	if (Count < 3)
	{
		return 0.0;
	}

	const FVector& Center = Centers[CellIndex];
	const int32 Start = CornerOffsets[CellIndex];
	double SolidAngle = 0.0;
	for (int32 Offset = 0; Offset < Count; ++Offset)
	{
		const FVector& B = CornerDirs[Start + Offset];
		const FVector& C = CornerDirs[Start + (Offset + 1) % Count];
		const double Det = FVector::DotProduct(Center, FVector::CrossProduct(B, C));
		const double Denom = 1.0
			+ FVector::DotProduct(Center, B)
			+ FVector::DotProduct(B, C)
			+ FVector::DotProduct(C, Center);
		if (Denom > -1.0e-12)
		{
			SolidAngle += 2.0 * FMath::Atan2(FMath::Abs(Det), Denom);
		}
	}
	return FMath::Max(SolidAngle, 0.0) * RadiusM * RadiusM;
}

int32 UCosmHexGrid::ComputeFrequency(double RadiusM, double TargetSpanM)
{
	if (RadiusM <= 0.0 || TargetSpanM <= 0.0)
	{
		return 64;
	}
	const int32 FrequencyFromSpan = FMath::RoundToInt(1.214 * RadiusM / TargetSpanM);
	return FMath::Clamp(FrequencyFromSpan, 4, 96);
}