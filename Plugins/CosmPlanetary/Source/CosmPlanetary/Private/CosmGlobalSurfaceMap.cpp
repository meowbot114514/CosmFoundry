#include "CosmGlobalSurfaceMap.h"

#include "CosmArchTrace.h"

#include "Async/ParallelFor.h"
#include "Algo/Reverse.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/BufferArchive.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetVisual.h"
#include "CosmTerrainQuad.h"

namespace
{
	struct FHexDualCell
	{
		FVector Center = FVector(0.0, 0.0, 1.0);
		TArray<FVector> Corners;
	};

	bool BuildGeodesicDual(int32 Frequency, TArray<FHexDualCell>& OutCells)
	{
		if (Frequency < 2)
		{
			return false;
		}

		const double Phi = (1.0 + FMath::Sqrt(5.0)) * 0.5;
		TArray<FVector> Ico;
		Ico.Reserve(12);
		const double Raw[12][3] =
		{
			{-1.0, Phi, 0.0}, {1.0, Phi, 0.0}, {-1.0, -Phi, 0.0}, {1.0, -Phi, 0.0},
			{0.0, -1.0, Phi}, {0.0, 1.0, Phi}, {0.0, -1.0, -Phi}, {0.0, 1.0, -Phi},
			{Phi, 0.0, -1.0}, {Phi, 0.0, 1.0}, {-Phi, 0.0, -1.0}, {-Phi, 0.0, 1.0}
		};
		for (const auto& V : Raw)
		{
			Ico.Add(FVector(V[0], V[1], V[2]).GetSafeNormal());
		}

		static const int32 Faces[20][3] =
		{
			{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
			{1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
			{3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9},
			{4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}
		};

		TArray<FVector> Verts;
		Verts.Reserve(10 * Frequency * Frequency + 2);
		TMap<FIntVector, int32> VertMap;
		TArray<FIntVector> Tris;
		Tris.Reserve(20 * Frequency * Frequency * 2);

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

		for (int32 FaceIndex = 0; FaceIndex < 20; ++FaceIndex)
		{
			const FVector A = Ico[Faces[FaceIndex][0]];
			const FVector B = Ico[Faces[FaceIndex][1]];
			const FVector C = Ico[Faces[FaceIndex][2]];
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

		OutCells.Reset();
		OutCells.Reserve(Verts.Num());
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

			FHexDualCell Cell;
			Cell.Center = Center;
			Cell.Corners.Reserve(Around.Num());
			for (const TPair<double, FVector>& Pair : Around)
			{
				Cell.Corners.Add(Pair.Value);
			}

			const FVector PolyNormal = FVector::CrossProduct(
				Cell.Corners[1] - Cell.Corners[0],
				Cell.Corners[2] - Cell.Corners[0]);
			if (FVector::DotProduct(PolyNormal, Center) < 0.0)
			{
				Algo::Reverse(Cell.Corners);
			}
			OutCells.Add(MoveTemp(Cell));
		}
		return OutCells.Num() > 0;
	}

	FString SanitizeAssetName(const FString& Name)
	{
		FString Out;
		Out.Reserve(Name.Len());
		for (const TCHAR Ch : Name)
		{
			Out.AppendChar(FChar::IsAlnum(Ch) ? Ch : TEXT('_'));
		}
		return Out.IsEmpty() ? FString(TEXT("Planet")) : Out;
	}

	FString ResolvePlanetAssetPath(
		const FString& PlanetName, int32 Frequency, bool bForWrite)
	{
		const FString FileName = FString::Printf(
			TEXT("%s_hex%d.cosmplanet"),
			*SanitizeAssetName(PlanetName), Frequency);
		const FString ContentPath = FPaths::Combine(
			FPaths::ProjectContentDir(), TEXT("CosmPlanetAssets"), FileName);
		if (!bForWrite && FPaths::FileExists(ContentPath))
		{
			return ContentPath;
		}
		const FString SavedPath = FPaths::Combine(
			FPaths::ProjectSavedDir(), TEXT("CosmPlanetAssets"), FileName);
		if (!bForWrite && FPaths::FileExists(SavedPath))
		{
			return SavedPath;
		}
		return bForWrite ? ContentPath : SavedPath;
	}

	uint32 ComputePlanetBakeHash(const UPlanetDefinition& Planet, int32 Frequency)
	{
		const int32 Seed = Planet.Shape
			? static_cast<int32>(Planet.Shape->BaseSeed)
			: static_cast<int32>(FCrc::StrCrc32(*Planet.DisplayName.ToString()));
		// Surface-profile styles change the height field and palette, so their
		// whole parameter set participates in the bake hash. Tuning a planet
		// JSON then automatically invalidates an old shell instead of loading
		// geometry from a different world.
		FString ProfileKey;
		const FCosmPlanetSurfaceProfile& Profile = Planet.SurfaceProfile;
		if (Profile.bEnabled)
		{
			ProfileKey = FString::Printf(
				TEXT("|profile=%s|relief=%.3f|seaSphere=%d|layers=%d"),
				*Profile.StyleId.ToString(), Profile.ReliefMeters,
				Profile.bUseOceanSphere ? 1 : 0, Profile.Layers.Num());
			for (const FCosmProfileNoiseLayer& Layer : Profile.Layers)
			{
				ProfileKey += FString::Printf(
					TEXT("|L%d,%.5f,%.5f,%d,%.3f,%.3f,%.3f,%.3f,%d"),
					static_cast<int32>(Layer.Type), Layer.Frequency,
					Layer.AmplitudeFraction, Layer.Octaves, Layer.Lacunarity,
					Layer.Gain, Layer.WarpAmount, Layer.OffsetFraction,
					Layer.SeedOffset);
			}
			for (const FCosmHeightColorStop& Stop : Profile.HeightColors)
			{
				ProfileKey += FString::Printf(TEXT("|C%.1f,%.3f,%.3f,%.3f"),
					Stop.HeightMeters, Stop.Color.R, Stop.Color.G, Stop.Color.B);
			}
		}

		const FString Key = FString::Printf(
			TEXT("v6|detail=1|%s|R=%.3f|seed=%d|plates=%d|cont=%.5f|sea=%.3f|temp=%.3f|ocean=%d|frac=%.5f|freq=%d%s"),
			*Planet.DisplayName.ToString(), Planet.RadiusMeters, Seed,
			Planet.TectonicPlateCount, Planet.ContinentalPlateFraction,
			Planet.SeaLevelMeters, Planet.BaseTemperatureC,
			Planet.bHasOcean ? 1 : 0, Planet.OceanFraction, Frequency,
			*ProfileKey);
		return FCrc::StrCrc32(*Key);
	}

	void WriteVec3(FArchive& Ar, const FVector& V)
	{
		float X = static_cast<float>(V.X);
		float Y = static_cast<float>(V.Y);
		float Z = static_cast<float>(V.Z);
		Ar << X << Y << Z;
	}

	FVector ReadVec3(FArchive& Ar)
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Z = 0.0f;
		Ar << X << Y << Z;
		return FVector(X, Y, Z);
	}
}

bool UCosmGlobalSurfaceMap::Build(ACosmPlanetActor* InPlanet, int32 InFaceResolution)
{
	bReady = false;
	PlanetActor = InPlanet;
	HeightsM.Reset();
	Colors.Reset();
	WaterFlags.Reset();
	HexCells.Reset();
	HexMeshDirs.Reset();
	HexMeshHeightsM.Reset();
	HexMeshColors.Reset();
	HexMeshTriangles.Reset();
	HexFrequency = 0;
	Landmarks.Reset();

	if (!InPlanet || !InPlanet->GetPlanetDefinition() || !InPlanet->GetSampler())
	{
		UE_LOG(LogTemp, Error, TEXT("CosmSurfaceMap: missing planet/sampler"));
		return false;
	}

	const UPlanetDefinition& Planet = *InPlanet->GetPlanetDefinition();
	const UCosmTerrainSampler& Sampler = *InPlanet->GetSampler();
	const UCosmPlanetGeography* Geography = InPlanet->GetGeography();

	FaceResolution = FMath::Clamp(InFaceResolution, 4, 512);
	const int32 VC = FaceResolution + 1;
	const int32 FaceVertexCount = VC * VC;
	const int32 Total = 6 * FaceVertexCount;
	HeightsM.SetNumUninitialized(Total);
	Colors.SetNumUninitialized(Total);
	WaterFlags.SetNumUninitialized(Total);

	const double StartTime = FPlatformTime::Seconds();
	const double SeaLevel = Planet.SeaLevelMeters;

	ParallelFor(Total, [&](int32 Index)
	{
		const int32 Face = Index / FaceVertexCount;
		const int32 Rem = Index - Face * FaceVertexCount;
		const int32 IY = Rem / VC;
		const int32 IX = Rem - IY * VC;
		const double U = static_cast<double>(IX) / FaceResolution;
		const double V = static_cast<double>(IY) / FaceResolution;
		const FVector Dir = CosmQuadDir(static_cast<uint8>(Face), U, V);

		const double RawHeightM = Sampler.GetHeightMeters(Dir);
		const bool bWater = Planet.bHasOcean && RawHeightM < SeaLevel;
		const double RenderHeightM = bWater ? SeaLevel : RawHeightM;
		const CosmPlanetVisual::FCosmSurfaceColor Surface =
			CosmPlanetVisual::ResolveSurfaceColor(
				Planet, Dir, RawHeightM - SeaLevel, 0.0, Geography);

		HeightsM[Index] = static_cast<float>(RenderHeightM);
		Colors[Index] = Surface.Color;
		WaterFlags[Index] = bWater ? 1 : 0;
	});

	int32 WaterCount = 0;
	int32 InvalidCount = 0;
	float MinHeight = TNumericLimits<float>::Max();
	float MaxHeight = TNumericLimits<float>::Lowest();
	for (int32 Index = 0; Index < Total; ++Index)
	{
		const float Height = HeightsM[Index];
		if (!FMath::IsFinite(Height))
		{
			++InvalidCount;
			continue;
		}
		MinHeight = FMath::Min(MinHeight, Height);
		MaxHeight = FMath::Max(MaxHeight, Height);
		WaterCount += WaterFlags[Index] != 0 ? 1 : 0;
	}

	const double BuildMs = (FPlatformTime::Seconds() - StartTime) * 1000.0;
	const double WaterFraction = Total > 0
		? static_cast<double>(WaterCount) / static_cast<double>(Total) : 0.0;

	UE_LOG(LogTemp, Display,
		TEXT("CosmSurfaceMap: %s complete map ready - 6x%d^2 = %d vertices, ocean=%.1f%%, height=[%.0f..%.0f] m, invalid=%d, build=%.0f ms"),
		*Planet.DisplayName.ToString(), FaceResolution, Total,
		WaterFraction * 100.0, MinHeight, MaxHeight, InvalidCount, BuildMs);

	if (InvalidCount > 0)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmSurfaceMap: %d invalid height vertices; shell will fall back to sampler"),
			InvalidCount);
		return false;
	}

	bReady = true;
	return true;
}

bool UCosmGlobalSurfaceMap::BuildHex(ACosmPlanetActor* InPlanet, int32 Frequency)
{
	COSM_ARCH_SCOPE_CAT(TEXT("BuildHex"), TEXT("Planet"));
	bReady = false;
	PlanetActor = InPlanet;
	FaceResolution = 0;
	HeightsM.Reset();
	Colors.Reset();
	WaterFlags.Reset();
	HexCells.Reset();
	HexMeshDirs.Reset();
	HexMeshHeightsM.Reset();
	HexMeshColors.Reset();
	HexMeshTriangles.Reset();
	HexFrequency = 0;
	Landmarks.Reset();

	if (!InPlanet || !InPlanet->GetPlanetDefinition() || !InPlanet->GetSampler())
	{
		UE_LOG(LogTemp, Error, TEXT("CosmHexMap: missing planet/sampler"));
		return false;
	}

	const UPlanetDefinition& Planet = *InPlanet->GetPlanetDefinition();
	const UCosmTerrainSampler& Sampler = *InPlanet->GetSampler();
	const UCosmPlanetGeography* Geography = InPlanet->GetGeography();
	const double SeaLevel = Planet.SeaLevelMeters;
	const int32 HexFreq = FMath::Clamp(Frequency, 4, 96);

	const double CoarseStart = FPlatformTime::Seconds();
	TArray<FHexDualCell> DualCells;
	if (!BuildGeodesicDual(HexFreq, DualCells))
	{
		UE_LOG(LogTemp, Error, TEXT("CosmHexMap: geodesic dual generation failed"));
		return false;
	}

	HexFrequency = HexFreq;
	HexCells.Reserve(DualCells.Num());
	int32 OceanCells = 0;
	int32 PentagonCells = 0;
	int32 InvalidCells = 0;
	float MinHeight = TNumericLimits<float>::Max();
	float MaxHeight = TNumericLimits<float>::Lowest();

	for (int32 CellIndex = 0; CellIndex < DualCells.Num(); ++CellIndex)
	{
		const FHexDualCell& Dual = DualCells[CellIndex];
		const FVector Center = Dual.Center.GetSafeNormal();
		const double RawHeightM = Sampler.GetHeightMeters(Center);
		const bool bWater = Planet.bHasOcean && RawHeightM < SeaLevel;
		const double RenderHeightM = bWater ? SeaLevel : RawHeightM;
		const CosmPlanetVisual::FCosmSurfaceColor Surface =
			CosmPlanetVisual::ResolveSurfaceColor(
				Planet, Center, RawHeightM - SeaLevel, 0.0, Geography);

		FCosmHexCell Cell;
		Cell.Name = FString::Printf(TEXT("H%d"), CellIndex);
		Cell.Center = Center;
		Cell.Corners = Dual.Corners;
		Cell.bWater = bWater;
		Cell.HeightM = RenderHeightM;
		Cell.Color = Surface.Color;
		HexCells.Add(MoveTemp(Cell));

		if (!FMath::IsFinite(RenderHeightM))
		{
			++InvalidCells;
		}
		else
		{
			MinHeight = FMath::Min(MinHeight, static_cast<float>(RenderHeightM));
			MaxHeight = FMath::Max(MaxHeight, static_cast<float>(RenderHeightM));
		}
		OceanCells += bWater ? 1 : 0;
		PentagonCells += Dual.Corners.Num() == 5 ? 1 : 0;
	}

	const double CoarseMs = (FPlatformTime::Seconds() - CoarseStart) * 1000.0;
	UE_LOG(LogTemp, Display,
		TEXT("CosmHexMap: %s coarse hex sphere f=%d cells=%d (pentagons=%d) ocean=%.1f%% height=[%.0f..%.0f] invalid=%d build=%.0f ms"),
		*Planet.DisplayName.ToString(), HexFreq, HexCells.Num(), PentagonCells,
		HexCells.Num() > 0
			? 100.0 * static_cast<double>(OceanCells) / HexCells.Num() : 0.0,
		MinHeight, MaxHeight, InvalidCells, CoarseMs);

	if (InvalidCells > 0 || HexCells.Num() == 0)
	{
		return false;
	}

	// Phase 2: subdivide landform cells into the accurate orbit mesh; ocean
	// cells use a coarse fan. The shell consumes this finished mesh.
	const double DetailStart = FPlatformTime::Seconds();
	int32 LandDetailCells = 0;
	HexMeshDirs.Reserve(HexCells.Num() * 32);
	HexMeshHeightsM.Reserve(HexCells.Num() * 32);
	HexMeshColors.Reserve(HexCells.Num() * 32);
	HexMeshTriangles.Reserve(HexCells.Num() * 120);

	auto AddDetailVertex = [&](const FVector& Dir) -> int32
	{
		const FVector D = Dir.GetSafeNormal();
		const double RawHeightM = Sampler.GetHeightMeters(D);
		const bool bWater = Planet.bHasOcean && RawHeightM < SeaLevel;
		const double RenderHeightM = bWater ? SeaLevel : RawHeightM;
		const CosmPlanetVisual::FCosmSurfaceColor Surface =
			CosmPlanetVisual::ResolveSurfaceColor(
				Planet, D, RawHeightM - SeaLevel, 0.0, Geography);
		const int32 Index = HexMeshDirs.Add(D);
		HexMeshHeightsM.Add(static_cast<float>(RenderHeightM));
		HexMeshColors.Add(Surface.Color);
		return Index;
	};

	auto AddDetailTriangle = [this](int32 A, int32 B, int32 C)
	{
		if (A == B || B == C || A == C)
		{
			return;
		}
		const FVector N = FVector::CrossProduct(
			HexMeshDirs[B] - HexMeshDirs[A],
			HexMeshDirs[C] - HexMeshDirs[A]);
		if (FVector::DotProduct(
			N, HexMeshDirs[A] + HexMeshDirs[B] + HexMeshDirs[C]) < 0.0)
		{
			Swap(B, C);
		}
		HexMeshTriangles.Add(A);
		HexMeshTriangles.Add(B);
		HexMeshTriangles.Add(C);
	};

	for (const FCosmHexCell& Cell : HexCells)
	{
		const int32 CornerCount = Cell.Corners.Num();
		if (CornerCount < 3)
		{
			continue;
		}
		const int32 Subdiv = Cell.bWater ? 1 : 3;
		LandDetailCells += Cell.bWater ? 0 : 1;
		const int32 CellVertexStart = HexMeshDirs.Num();
		const float CellShade = 0.995f + 0.01f
			* (static_cast<float>(GetTypeHash(Cell.Name) & 0xffu) / 255.0f);

		for (int32 CornerIndex = 0; CornerIndex < CornerCount; ++CornerIndex)
		{
			// ... fan ...
			const FVector A = Cell.Corners[CornerIndex];
			const FVector B = Cell.Corners[(CornerIndex + 1) % CornerCount];
			TArray<int32> Grid;
			Grid.SetNumZeroed((Subdiv + 1) * (Subdiv + 1));

			for (int32 U = 0; U <= Subdiv; ++U)
			{
				for (int32 V = 0; V <= Subdiv - U; ++V)
				{
					const double WC = static_cast<double>(Subdiv - U - V) / Subdiv;
					const double WA = static_cast<double>(U) / Subdiv;
					const double WB = static_cast<double>(V) / Subdiv;
					const FVector Dir =
						(Cell.Center * WC + A * WA + B * WB).GetSafeNormal();
					Grid[U * (Subdiv + 1) + V] = AddDetailVertex(Dir);
				}
			}

			// The shell should read as one continuous surface, not a honeycomb.
			// Keep only a very slight perimeter tint so the hex geometry still
			// has a little definition without a visible wireframe.
			for (int32 U = 0; U <= Subdiv; ++U)
			{
				const int32 V = Subdiv - U;
				const int32 Index = Grid[U * (Subdiv + 1) + V];
				if (HexMeshColors.IsValidIndex(Index))
				{
					FLinearColor& Color = HexMeshColors[Index];
					Color.R *= 0.97f;
					Color.G *= 0.97f;
					Color.B *= 0.97f;
				}
			}

			for (int32 U = 0; U < Subdiv; ++U)
			{
				for (int32 V = 0; V < Subdiv - U; ++V)
				{
					const int32 V0 = Grid[U * (Subdiv + 1) + V];
					const int32 V1 = Grid[(U + 1) * (Subdiv + 1) + V];
					const int32 V2 = Grid[U * (Subdiv + 1) + V + 1];
					AddDetailTriangle(V0, V1, V2);
					if (U + V < Subdiv - 1)
					{
						const int32 V3 = Grid[(U + 1) * (Subdiv + 1) + V + 1];
						AddDetailTriangle(V1, V3, V2);
					}
				}
			}
		}

		// Subtle per-hex shade makes the coarse hex tiling readable without a
		// wireframe overlay; the local ground tile remains color-accurate.
		for (int32 Index = CellVertexStart; Index < HexMeshColors.Num(); ++Index)
		{
			FLinearColor& Color = HexMeshColors[Index];
			Color.R *= CellShade;
			Color.G *= CellShade;
			Color.B *= CellShade;
		}
	}

	const double DetailMs = (FPlatformTime::Seconds() - DetailStart) * 1000.0;
	bReady = HexMeshDirs.Num() > 0 && HexMeshTriangles.Num() > 0;
	UE_LOG(LogTemp, Display,
		TEXT("CosmHexMap: %s landform subdivision landCells=%d verts=%d tris=%d build=%.0f ms; full mesh ready=%d"),
		*Planet.DisplayName.ToString(), LandDetailCells,
		HexMeshDirs.Num(), HexMeshTriangles.Num() / 3, DetailMs,
		bReady ? 1 : 0);
	return bReady;
}

bool UCosmGlobalSurfaceMap::LoadHexAsset(ACosmPlanetActor* InPlanet, int32 Frequency)
{
	if (!InPlanet || !InPlanet->GetPlanetDefinition())
	{
		return false;
	}
	const UPlanetDefinition& Planet = *InPlanet->GetPlanetDefinition();
	const FString Path = ResolvePlanetAssetPath(
		Planet.DisplayName.ToString(), Frequency, false);
	if (!FPaths::FileExists(Path))
	{
		return false;
	}

	const double StartTime = FPlatformTime::Seconds();
	TArray<uint8> Data;
	if (!FFileHelper::LoadFileToArray(Data, *Path))
	{
		return false;
	}
	FMemoryReader Ar(Data, true);
	uint32 Magic = 0;
	uint32 Version = 0;
	uint32 Hash = 0;
	int32 FileFrequency = 0;
	FString PlanetName;
	Ar << Magic << Version << Hash << FileFrequency << PlanetName;
	const uint32 ExpectedHash = ComputePlanetBakeHash(Planet, Frequency);
	if (Magic != 0x434F534D || Version != 5
		|| FileFrequency != Frequency || Hash != ExpectedHash
		|| PlanetName != Planet.DisplayName.ToString())
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmHexMap: baked asset mismatch at %s (magic=%u version=%u hash=%u/%u f=%d)"),
			*Path, Magic, Version, Hash, ExpectedHash, FileFrequency);
		return false;
	}

	int32 CellCount = 0;
	int32 VertexCount = 0;
	int32 IndexCount = 0;
	Ar << CellCount << VertexCount << IndexCount;
	if (CellCount <= 0 || CellCount > 200000
		|| VertexCount <= 0 || VertexCount > 10000000
		|| IndexCount <= 0 || IndexCount > 30000000
		|| IndexCount % 3 != 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("CosmHexMap: baked asset count validation failed"));
		return false;
	}

	HexCells.Reset();
	HexCells.Reserve(CellCount);
	for (int32 CellIndex = 0; CellIndex < CellCount; ++CellIndex)
	{
		FCosmHexCell Cell;
		int32 CornerCount = 0;
		uint8 Water = 0;
		float HeightM = 0.0f;
		FColor Color;
		Ar << Cell.Name << CornerCount;
		Cell.Center = ReadVec3(Ar);
		if (CornerCount < 3 || CornerCount > 8)
		{
			return false;
		}
		Cell.Corners.Reserve(CornerCount);
		for (int32 CornerIndex = 0; CornerIndex < CornerCount; ++CornerIndex)
		{
			Cell.Corners.Add(ReadVec3(Ar));
		}
		Ar << Water << HeightM << Color;
		Cell.bWater = Water != 0;
		Cell.HeightM = HeightM;
		Cell.Color = FLinearColor(Color);
		HexCells.Add(MoveTemp(Cell));
	}

	HexMeshDirs.Reset();
	HexMeshHeightsM.Reset();
	HexMeshColors.Reset();
	HexMeshTriangles.Reset();
	HexMeshDirs.SetNumUninitialized(VertexCount);
	HexMeshHeightsM.SetNumUninitialized(VertexCount);
	HexMeshColors.SetNumUninitialized(VertexCount);
	for (int32 Index = 0; Index < VertexCount; ++Index)
	{
		HexMeshDirs[Index] = ReadVec3(Ar).GetSafeNormal();
		float HeightM = 0.0f;
		FColor Color;
		Ar << HeightM << Color;
		HexMeshHeightsM[Index] = HeightM;
		HexMeshColors[Index] = FLinearColor(Color);
	}
	HexMeshTriangles.SetNumUninitialized(IndexCount);
	for (int32 Index = 0; Index < IndexCount; ++Index)
	{
		int32 VertexIndex = 0;
		Ar << VertexIndex;
		if (VertexIndex < 0 || VertexIndex >= VertexCount)
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmHexMap: baked asset has invalid index"));
			return false;
		}
		HexMeshTriangles[Index] = VertexIndex;
	}

	HexFrequency = Frequency;
	FaceResolution = 0;
	PlanetActor = InPlanet;
	Landmarks.Reset();
	bLoadedFromBakedAsset = true;
	BakeAssetPath = Path;
	bReady = true;
	const double LoadMs = (FPlatformTime::Seconds() - StartTime) * 1000.0;
	UE_LOG(LogTemp, Display,
		TEXT("CosmHexMap: %s loaded baked planet asset %s - cells=%d verts=%d tris=%d load=%.0f ms (procedural build skipped)"),
		*Planet.DisplayName.ToString(),
		*FPaths::GetCleanFilename(Path), HexCells.Num(),
		HexMeshDirs.Num(), HexMeshTriangles.Num() / 3, LoadMs);
	return true;
}

bool UCosmGlobalSurfaceMap::SaveHexAsset(ACosmPlanetActor* InPlanet, int32 Frequency)
{
	if (!InPlanet || !InPlanet->GetPlanetDefinition()
		|| HexCells.IsEmpty() || HexMeshDirs.IsEmpty())
	{
		return false;
	}
	const UPlanetDefinition& Planet = *InPlanet->GetPlanetDefinition();
	FString Path = ResolvePlanetAssetPath(
		Planet.DisplayName.ToString(), Frequency, true);

	const double StartTime = FPlatformTime::Seconds();
	FBufferArchive Ar;
	uint32 Magic = 0x434F534D;
	uint32 Version = 5;
	uint32 Hash = ComputePlanetBakeHash(Planet, Frequency);
	int32 FileFrequency = Frequency;
	FString PlanetName = Planet.DisplayName.ToString();
	Ar << Magic << Version << Hash << FileFrequency << PlanetName;
	int32 CellCount = HexCells.Num();
	int32 VertexCount = HexMeshDirs.Num();
	int32 IndexCount = HexMeshTriangles.Num();
	Ar << CellCount << VertexCount << IndexCount;

	for (const FCosmHexCell& Cell : HexCells)
	{
		FString CellName = Cell.Name;
		int32 CornerCount = Cell.Corners.Num();
		uint8 Water = Cell.bWater ? 1 : 0;
		float HeightM = static_cast<float>(Cell.HeightM);
		FColor Color = Cell.Color.ToFColor(false);
		Ar << CellName << CornerCount;
		WriteVec3(Ar, Cell.Center);
		for (const FVector& Corner : Cell.Corners)
		{
			WriteVec3(Ar, Corner);
		}
		Ar << Water << HeightM << Color;
	}
	for (int32 Index = 0; Index < VertexCount; ++Index)
	{
		WriteVec3(Ar, HexMeshDirs[Index]);
		float HeightM = HexMeshHeightsM[Index];
		FColor Color = HexMeshColors[Index].ToFColor(false);
		Ar << HeightM << Color;
	}
	for (const int32 VertexIndex : HexMeshTriangles)
	{
		int32 Value = VertexIndex;
		Ar << Value;
	}

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	PlatformFile.CreateDirectoryTree(*FPaths::GetPath(Path));
	bool bSaved = FFileHelper::SaveArrayToFile(Ar, *Path);
	if (!bSaved)
	{
		Path = ResolvePlanetAssetPath(
			Planet.DisplayName.ToString(), Frequency, false);
		PlatformFile.CreateDirectoryTree(*FPaths::GetPath(Path));
		bSaved = FFileHelper::SaveArrayToFile(Ar, *Path);
	}
	if (!bSaved)
	{
		UE_LOG(LogTemp, Warning, TEXT("CosmHexMap: could not save baked planet asset"));
		return false;
	}

	BakeAssetPath = Path;
	const double SaveMs = (FPlatformTime::Seconds() - StartTime) * 1000.0;
	UE_LOG(LogTemp, Display,
		TEXT("CosmHexMap: %s saved baked planet asset %s (%.1f MB, %d cells, %d verts, %.0f ms)"),
		*Planet.DisplayName.ToString(), *FPaths::GetCleanFilename(Path),
		static_cast<double>(Ar.Num()) / (1024.0 * 1024.0),
		HexCells.Num(), HexMeshDirs.Num(), SaveMs);
	return true;
}

bool UCosmGlobalSurfaceMap::BuildHexCached(ACosmPlanetActor* InPlanet, int32 Frequency)
{
	COSM_ARCH_SCOPE_CAT(TEXT("BuildHexCached"), TEXT("Planet"));
	bLoadedFromBakedAsset = false;
	BakeAssetPath.Reset();
	const bool bForceRebake = FParse::Param(
		FCommandLine::Get(), TEXT("CosmRebakePlanets"));
	if (!bForceRebake && LoadHexAsset(InPlanet, Frequency))
	{
		return true;
	}
	if (bForceRebake)
	{
		UE_LOG(LogTemp, Display,
			TEXT("CosmHexMap: -CosmRebakePlanets active, rebuilding procedural planet"));
	}
	if (!BuildHex(InPlanet, Frequency))
	{
		return false;
	}
	SaveHexAsset(InPlanet, Frequency);
	return true;
}

FString UCosmGlobalSurfaceMap::FindHexCellNameAtDir(const FVector& Direction) const
{
	const int32 Index = FindHexCellIndexAtDir(Direction);
	return HexCells.IsValidIndex(Index) ? HexCells[Index].Name : FString();
}

int32 UCosmGlobalSurfaceMap::FindHexCellIndexAtDir(const FVector& Direction) const
{
	if (HexCells.IsEmpty())
	{
		return INDEX_NONE;
	}
	const FVector Dir = Direction.GetSafeNormal();
	int32 BestIndex = INDEX_NONE;
	double BestDot = -2.0;
	for (int32 Index = 0; Index < HexCells.Num(); ++Index)
	{
		const double Dot = FVector::DotProduct(HexCells[Index].Center, Dir);
		if (Dot > BestDot)
		{
			BestDot = Dot;
			BestIndex = Index;
		}
	}
	return BestIndex;
}

float UCosmGlobalSurfaceMap::GetHeightMeters(uint8 Face, int32 IX, int32 IY) const
{
	if (!HeightsM.IsValidIndex(IndexOf(Face, IX, IY)))
	{
		return 0.0f;
	}
	return HeightsM[IndexOf(Face, IX, IY)];
}

FLinearColor UCosmGlobalSurfaceMap::GetColor(uint8 Face, int32 IX, int32 IY) const
{
	if (!Colors.IsValidIndex(IndexOf(Face, IX, IY)))
	{
		return FLinearColor(0.5f, 0.5f, 0.5f, 1.0f);
	}
	return Colors[IndexOf(Face, IX, IY)];
}

bool UCosmGlobalSurfaceMap::IsWaterVertex(uint8 Face, int32 IX, int32 IY) const
{
	if (!WaterFlags.IsValidIndex(IndexOf(Face, IX, IY)))
	{
		return false;
	}
	return WaterFlags[IndexOf(Face, IX, IY)] != 0;
}

FCosmSurfaceLandmark UCosmGlobalSurfaceMap::MakeLandmark(
	const FString& Name, const FVector& Direction) const
{
	FCosmSurfaceLandmark Landmark;
	Landmark.Name = Name;
	Landmark.Direction = Direction.GetSafeNormal();
	if (Landmark.Direction.IsNearlyZero())
	{
		Landmark.Direction = FVector(0.0, 0.0, 1.0);
	}

	const FCosmQuadId Tile = CosmSurfaceTiles::FindQuadForDir(
		Landmark.Direction, CosmSurfaceTiles::DefaultLevel);
	Landmark.TileFace = Tile.Face;
	Landmark.TileLevel = Tile.Level;
	Landmark.TileX = static_cast<int32>(Tile.X);
	Landmark.TileY = static_cast<int32>(Tile.Y);
	Landmark.TileName = CosmSurfaceTiles::QuadName(Tile);

	const int32 HexIndex = FindHexCellIndexAtDir(Landmark.Direction);
	if (HexCells.IsValidIndex(HexIndex))
	{
		Landmark.HexCellIndex = HexIndex;
		Landmark.HexCellName = HexCells[HexIndex].Name;
	}

	if (PlanetActor && PlanetActor->GetPlanetDefinition())
	{
		const UPlanetDefinition& Planet = *PlanetActor->GetPlanetDefinition();
		Landmark.ElevationM = PlanetActor->GetHeightAtDirMeters(Landmark.Direction)
			- Planet.SeaLevelMeters;
	}
	return Landmark;
}

void UCosmGlobalSurfaceMap::AddLandmark(
	const FString& Name, const FVector& Direction)
{
	const FCosmSurfaceLandmark Landmark = MakeLandmark(Name, Direction);
	Landmarks.Add(Landmark);
	UE_LOG(LogTemp, Display,
		TEXT("CosmSurfaceMap: landmark '%s' mapped to %s / hex %s, elevation=%.0f m"),
		*Landmark.Name, *Landmark.TileName, *Landmark.HexCellName,
		Landmark.ElevationM);
}
