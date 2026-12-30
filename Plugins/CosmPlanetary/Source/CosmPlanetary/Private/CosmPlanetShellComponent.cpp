#include "CosmPlanetShellComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "CosmPlanetScreenLod.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

#include "CosmGlobalSurfaceMap.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetVisual.h"
#include "CosmTerrainQuad.h"
#include "Materials/MaterialInterface.h"

UCosmPlanetShellComponent::UCosmPlanetShellComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
	bUseAsyncCooking = false;

	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCastShadow(false);
	SetReceivesDecals(false);
}

double UCosmPlanetShellComponent::ComputeShellOffsetMeters(
	double MinRenderedHeightM, bool bHasAtmosphere, double InsetMeters)
{
	const double DesiredInset = -FMath::Max(InsetMeters, 0.0);
	if (!bHasAtmosphere || !FMath::IsFinite(MinRenderedHeightM))
	{
		return DesiredInset;
	}
	// Keep the lowest vertex 50 m above the atmosphere ground sphere, but
	// apply the correction uniformly so mountains/valleys keep their relative
	// offsets instead of being clipped flat at the datum.
	const double DatumOffset = 50.0 - MinRenderedHeightM;
	return FMath::Max(DesiredInset, DatumOffset);
}

void UCosmPlanetShellComponent::BuildShell(
	ACosmPlanetActor* InPlanet, UCosmGlobalSurfaceMap* InSurfaceMap)
{
	PlanetActor = InPlanet;
	SurfaceMap = InSurfaceMap;
	if (!InPlanet || !InPlanet->GetPlanetDefinition() || !InPlanet->GetSampler())
	{
		return;
	}

	const UPlanetDefinition& Planet = *InPlanet->GetPlanetDefinition();
	const UCosmTerrainSampler& Sampler = *InPlanet->GetSampler();
	const double RadiusM = Planet.RadiusMeters;
	const int32 N = FMath::Clamp(FaceResolution, 4, 512);
	const int32 VC = N + 1;

	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Colors;

	const int32 FaceVertexCount = VC * VC;
	const int32 FaceTriCount = N * N * 2;
	Vertices.Reserve(6 * FaceVertexCount);
	Normals.Reserve(6 * FaceVertexCount);
	UVs.Reserve(6 * FaceVertexCount);
	Colors.Reserve(6 * FaceVertexCount);
	Triangles.Reserve(6 * FaceTriCount * 3);

	bool bWeights = false;
	bool bGeometryDetail = false;
	UMaterialInterface* ShellMaterial = CosmPlanetVisual::ResolveSurfaceMaterial(&Planet, &bWeights, &bGeometryDetail);
	if (bGeometryDetail) { ShellMaterial = InPlanet->GetSurfaceLook(ShellMaterial); }
	TArray<FVector2D> DetailPlanar;
	TArray<FVector2D> DetailHeightMask;
	TArray<FVector2D> DetailRelief;
	const bool bMoon = Planet.SurfaceProfile.StyleId == TEXT("regolith");
	const double SeaLevelM = Planet.SeaLevelMeters;
	auto AddDetail = [&](const FVector& Dir, double VisualHeightM, bool bWater, double Slope)
	{
		const FVector BodyM = Dir * (RadiusM + VisualHeightM);
		// UV1/UV2 are uploaded as 16-bit half floats by the procedural mesh
		// vertex stream (max 65504). Raw body metres (~2e6) overflow to
		// infinity and break every screen-space derivative in the surface
		// shader. The detail lattice repeats exactly every 4096 m, so wrap
		// each coordinate into [-2048, 2048) like the PQS chunks do.
		const FVector P = CosmPlanetScreenLod::WrapDetailMeters(BodyM);
		DetailPlanar.Emplace(P.X, P.Y);
		DetailHeightMask.Emplace(P.Z, bMoon ? -1.0 : (bWater ? 1.0 : 0.0));
		UVs.Last() = FVector2D(Dir.X, Dir.Y);
		// UV3 mirrors the PQS chunk upload: X = body direction Z,
		// Y = terrain slope (1 - up|normal), so both representations select
		// the same surface material masks instead of popping at the handoff.
		DetailRelief.Emplace(Dir.Z, Slope);
	};
	const bool bUseSurfaceMap = SurfaceMap
		&& SurfaceMap->IsReady()
		&& SurfaceMap->GetFaceResolution() == N;

	// New pipeline: the complete hex map already contains the coarse cells and
	// the subdivided landform mesh; the orbit exterior is just that finished
	// terrain, not an independent cube-grid sample.
	if (SurfaceMap && SurfaceMap->HasHexMesh())
	{
		const TArray<FVector>& HexDirs = SurfaceMap->GetHexMeshDirs();
		const TArray<float>& HexHeights = SurfaceMap->GetHexMeshHeightsM();
		const TArray<FLinearColor>& HexColors = SurfaceMap->GetHexMeshColors();
		const TArray<int32>& HexTris = SurfaceMap->GetHexMeshTriangles();

		if (bGeometryDetail)
		{
			DetailPlanar.Reserve(HexDirs.Num());
			DetailHeightMask.Reserve(HexDirs.Num());
			DetailRelief.Reserve(HexDirs.Num());
		}
		Vertices.Reserve(HexDirs.Num());
		Normals.Reserve(HexDirs.Num());
		UVs.Reserve(HexDirs.Num());
		Colors.Reserve(HexDirs.Num());
		// Geometric terrain normals (same shading normal concept as PQS
		// TerrainNormal) instead of radial sphere normals: the shell now shades
		// mountains and valleys like the near terrain it replaces at 110 km.
		TArray<FVector> HexNormals;
		HexNormals.Init(FVector::ZeroVector, HexDirs.Num());
		double MinHexHeightM = TNumericLimits<double>::Max();
		for (const float H : HexHeights)
		{
			if (FMath::IsFinite(H)) { MinHexHeightM = FMath::Min(MinHexHeightM, static_cast<double>(H)); }
		}
		if (!FMath::IsFinite(MinHexHeightM)) { MinHexHeightM = 0.0; }
		const double ShellOffsetM = ComputeShellOffsetMeters(
			MinHexHeightM, Planet.Atmosphere.bHasAtmosphere, ShellInsetMeters);
		AppliedInsetMeters = -ShellOffsetM;
		for (int32 T = 0; T + 2 < HexTris.Num(); T += 3)
		{
			const int32 A = HexTris[T], B = HexTris[T + 1], C = HexTris[T + 2];
			if (!HexDirs.IsValidIndex(A) || !HexDirs.IsValidIndex(B) || !HexDirs.IsValidIndex(C))
			{
				continue;
			}
			const FVector PA = HexDirs[A].GetSafeNormal() * (RadiusM + HexHeights[A]);
			const FVector PB = HexDirs[B].GetSafeNormal() * (RadiusM + HexHeights[B]);
			const FVector PC = HexDirs[C].GetSafeNormal() * (RadiusM + HexHeights[C]);
			FVector FaceN = FVector::CrossProduct(PB - PA, PC - PA);
			if (FVector::DotProduct(FaceN, PA) < 0.0) { FaceN = -FaceN; }
			HexNormals[A] += FaceN;
			HexNormals[B] += FaceN;
			HexNormals[C] += FaceN;
		}
		for (int32 Index = 0; Index < HexDirs.Num(); ++Index)
		{
			const FVector Dir = HexDirs[Index].GetSafeNormal();
			double ShellRadiusM = RadiusM + HexHeights[Index] + ShellOffsetM;
			// Safety only: the uniform offset already keeps the lowest vertex
			// above the atmosphere's ground sphere. Never clamp per vertex here:
			// that flattened every low elevation into a sphere and left only
			// color differences in orbit view.
			if (Planet.Atmosphere.bHasAtmosphere)
			{
				ShellRadiusM = FMath::Max(ShellRadiusM, RadiusM + 50.0);
			}
			Vertices.Add(Dir * (ShellRadiusM * 100.0));
			const FLinearColor Mask = SurfaceMap->GetHexWeights(Index);
			const bool bWater = Planet.bHasOcean && Mask.A > .5f;
			FVector VertexNormal = bWater ? Dir : HexNormals[Index].GetSafeNormal();
			if (VertexNormal.IsNearlyZero()) { VertexNormal = Dir; }
			const double Slope = bWater ? 0.0 : FMath::Clamp(1.0 - FVector::DotProduct(VertexNormal, Dir), 0.0, 1.0);
			Normals.Add(VertexNormal);
			UVs.Add(FVector2D::ZeroVector);
			Colors.Add(bWeights ? Mask : CosmPlanetVisual::HabitatTint(Planet, InPlanet->GetGeography(),
				Dir, HexHeights[Index] - SeaLevelM, Slope, HexColors[Index]));
			if (bGeometryDetail)
			{
				AddDetail(Dir, HexHeights[Index], bWater, Slope);
			}
		}
		Triangles.Reset();
		Triangles.Reserve(HexTris.Num());
		for (int32 T = 0; T + 2 < HexTris.Num(); T += 3)
		{
			int32 A = HexTris[T];
			int32 B = HexTris[T + 1];
			int32 C = HexTris[T + 2];
			if (!Vertices.IsValidIndex(A) || !Vertices.IsValidIndex(B) || !Vertices.IsValidIndex(C))
			{
				continue;
			}
			// Unreal treats clockwise triangles as front faces, so the outward
			// face needs the cross product pointing inward. The hex map's
			// stored winding is cross-outward (matching the PQS data), which
			// renders as the inside of the far hemisphere on a single-sided
			// material; flip it so the shell shows the near surface.
			const FVector Normal = FVector::CrossProduct(Vertices[B] - Vertices[A], Vertices[C] - Vertices[A]);
			if (FVector::DotProduct(Normal, Vertices[A]) > 0.0)
			{
				Swap(B, C);
			}
			Triangles.Add(A);
			Triangles.Add(B);
			Triangles.Add(C);
		}

		ClearAllMeshSections();
		CreateMeshSection_LinearColor(0, Vertices, Triangles, Normals, UVs,
			DetailPlanar, DetailHeightMask, DetailRelief, Colors,
			TArray<FProcMeshTangent>(), false);
		if (ShellMaterial)
		{
			SetMaterial(0, ShellMaterial);
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmPlanetShell: built exterior for %s from hex terrain f=%d (cells=%d, verts=%d, tris=%d)"),
			*Planet.DisplayName.ToString(), SurfaceMap->GetHexFrequency(),
			SurfaceMap->GetHexCellCount(), Vertices.Num(), Triangles.Num() / 3);
		PrepareScreenLods(bGeometryDetail);
		SetVisibility(false);
		return;
	}

	TArray<double> GridHeights;
	TArray<bool> GridWater;
	GridHeights.Reserve(Vertices.Num() + 6 * FaceVertexCount);
	GridWater.Reserve(Vertices.Num() + 6 * FaceVertexCount);
	auto PushTri = [&Vertices, &Triangles, &Normals](int32 A, int32 B, int32 C)
	{
		const FVector E1 = Vertices[B] - Vertices[A];
		const FVector E2 = Vertices[C] - Vertices[A];
		const FVector Face = FVector::CrossProduct(E1, E2);
		// Shading normals stay outward; triangle winding points inward because
		// Unreal's front faces are clockwise (cross product facing the viewer).
		const bool bOutward = FVector::DotProduct(Face, Vertices[A]) > 0.0;
		const FVector Outward = bOutward ? Face : -Face;
		Normals[A] += Outward;
		Normals[B] += Outward;
		Normals[C] += Outward;
		if (bOutward)
		{
			Swap(B, C);
		}
		Triangles.Add(A);
		Triangles.Add(B);
		Triangles.Add(C);
	};
	double MinGridHeightM = TNumericLimits<double>::Max();
	for (uint8 Face = 0; Face < 6; ++Face)
	{
		for (int32 IY = 0; IY <= N; ++IY)
		{
			for (int32 IX = 0; IX <= N; ++IX)
			{
				double H = 0.0;
				if (bUseSurfaceMap)
				{
					H = SurfaceMap->GetHeightMeters(Face, IX, IY);
				}
				else
				{
					const FVector Dir = CosmQuadDir(Face,
						static_cast<double>(IX) / N, static_cast<double>(IY) / N);
					const double Raw = Sampler.GetHeightMeters(Dir);
					H = (Planet.bHasOcean && Raw < Planet.SeaLevelMeters)
						? Planet.SeaLevelMeters : Raw;
				}
				if (FMath::IsFinite(H)) { MinGridHeightM = FMath::Min(MinGridHeightM, H); }
			}
		}
	}
	if (!FMath::IsFinite(MinGridHeightM)) { MinGridHeightM = 0.0; }
	const double GridShellOffsetM = ComputeShellOffsetMeters(
		MinGridHeightM, Planet.Atmosphere.bHasAtmosphere, ShellInsetMeters);
	AppliedInsetMeters = -GridShellOffsetM;
	for (uint8 Face = 0; Face < 6; ++Face)
	{
		const int32 FaceBase = Vertices.Num();

		for (int32 IY = 0; IY <= N; ++IY)
		{
			for (int32 IX = 0; IX <= N; ++IX)
			{
				const double U = static_cast<double>(IX) / N;
				const double V = static_cast<double>(IY) / N;
				const FVector Dir = CosmQuadDir(Face, U, V);

				double RenderHeightM = 0.0;
				FLinearColor VertexColor = FLinearColor(0.5f, 0.5f, 0.5f, 1.0f);
				bool bWater = false;
				if (bUseSurfaceMap)
				{
					RenderHeightM = SurfaceMap->GetHeightMeters(Face, IX, IY);
					VertexColor = bWeights ? SurfaceMap->GetGridWeights(Face, IX, IY) : SurfaceMap->GetColor(Face, IX, IY);
					bWater = Planet.bHasOcean && RenderHeightM <= SeaLevelM + 0.5;
				}
				else
				{
					const double RawHeightM = Sampler.GetHeightMeters(Dir);
					bWater = Planet.bHasOcean
						&& RawHeightM < Planet.SeaLevelMeters;
					RenderHeightM = bWater ? Planet.SeaLevelMeters : RawHeightM;
					const CosmPlanetVisual::FCosmSurfaceColor Surface =
						CosmPlanetVisual::ResolveSurfaceColor(
							Planet, Dir, RawHeightM - Planet.SeaLevelMeters, CosmPlanetVisual::ShellSlope(Planet, Sampler, Dir, bWater),
							InPlanet->GetGeography());
					VertexColor = bWeights ? Surface.Weights() : Surface.Color;
				}

				// Inset uniformly: the shell stays a few km inside the PQS
				// surface it backs while every vertex keeps its relative height.
				double ShellRadiusM = RadiusM + RenderHeightM + GridShellOffsetM;
				if (Planet.Atmosphere.bHasAtmosphere)
				{
					ShellRadiusM = FMath::Max(ShellRadiusM, RadiusM + 50.0);
				}
				Vertices.Add(Dir * (ShellRadiusM * 100.0));
				Normals.Add(FVector::ZeroVector);
				UVs.Add(FVector2D(U, V));
				Colors.Add(VertexColor);
				GridHeights.Add(RenderHeightM);
				GridWater.Add(bWater);
			}
		}

		for (int32 IY = 0; IY < N; ++IY)
		{
			for (int32 IX = 0; IX < N; ++IX)
			{
				const int32 V00 = FaceBase + IY * VC + IX;
				const int32 V10 = V00 + 1;
				const int32 V01 = V00 + VC;
				const int32 V11 = V01 + 1;

				PushTri(V00, V10, V01);
				PushTri(V10, V11, V01);
			}
		}
	}

	// Finalize slope-aware normals/colours and detail layers in the same
	// layout that PQS chunk uploads use (UV0 = body direction XY,
	// UV1/2/3 planar/heightmask/slope masks).
	for (int32 Index = 0; Index < Vertices.Num(); ++Index)
	{
		const FVector Dir = Vertices[Index].GetSafeNormal();
		const bool bWater = GridWater[Index];
		FVector VertexNormal = bWater ? Dir : Normals[Index].GetSafeNormal();
		if (VertexNormal.IsNearlyZero()) { VertexNormal = Dir; }
		Normals[Index] = VertexNormal;
		const double Slope = bWater ? 0.0 : FMath::Clamp(1.0 - FVector::DotProduct(VertexNormal, Dir), 0.0, 1.0);
		if (!bWeights)
		{
			Colors[Index] = CosmPlanetVisual::HabitatTint(Planet, InPlanet->GetGeography(),
				Dir, GridHeights[Index] - SeaLevelM, Slope, Colors[Index]);
		}
		if (bGeometryDetail)
		{
			UVs[Index] = FVector2D(Dir.X, Dir.Y);
			const FVector BodyM = Dir * (RadiusM + GridHeights[Index]);
			DetailPlanar.Emplace(BodyM.X, BodyM.Y);
			DetailHeightMask.Emplace(BodyM.Z, bMoon ? -1.0 : (bWater ? 1.0 : 0.0));
			DetailRelief.Emplace(Dir.Z, Slope);
		}
	}

	ClearAllMeshSections();
	CreateMeshSection_LinearColor(0, Vertices, Triangles, Normals, UVs,
		DetailPlanar, DetailHeightMask, DetailRelief, Colors,
		TArray<FProcMeshTangent>(), false);

	if (ShellMaterial)
	{
		SetMaterial(0, ShellMaterial);
	}

	UE_LOG(LogTemp, Display,
		TEXT("CosmPlanetShell: built exterior for %s from %s (6x%d^2, %d verts)"),
		*Planet.DisplayName.ToString(),
		bUseSurfaceMap ? TEXT("complete surface map") : TEXT("sampler fallback"),
		N, Vertices.Num());

	PrepareScreenLods(bGeometryDetail);

	SetVisibility(false);
}

namespace
{
	TAutoConsoleVariable<int32> CVarCosmShellLod(
		TEXT("cosm.Planet.ShellLOD"), 1,
		TEXT("Use projected diameter for planet shell triangle count. 0 pins the original full shell."));

	// Build a small direction lookup once, shared by every tier. Binning onto an
	// integer cube welds edge and corner samples, including on the hex source.
	struct FShellSampleGrid
	{
		const int32 Extent;
		const int32 Side;
		TArray<int32> Samples;

		int32 Index(FIntVector V) const
		{
			// Store the six boundary planes only. Pick one deterministic face
			// for an edge/corner so lookup agrees from both adjacent faces.
			const int32 Axis = FMath::Abs(V.X)==Extent ? 0 : FMath::Abs(V.Y)==Extent ? 1 : 2;
			const int32 Face = Axis*2 + int32(V[Axis]>0);
			return Face*Side*Side + (V[(Axis+1)%3]+Extent)*Side + V[(Axis+2)%3]+Extent;
		}

		FIntVector Cube(const FVector& Dir) const
		{
			const FVector P = Dir * (Extent / Dir.GetAbsMax());
			return FIntVector(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y), FMath::RoundToInt(P.Z));
		}

		FShellSampleGrid(const FProcMeshSection& Source, int32 Resolution)
			: Extent(Resolution/2), Side(Resolution+1)
		{
			Samples.Init(INDEX_NONE, 6*Side*Side);
			TArray<float> Errors;
			Errors.Init(FLT_MAX, Samples.Num());
			for (int32 I=0; I<Source.ProcVertexBuffer.Num(); ++I)
			{
				const FVector& Dir = Source.ProcVertexBuffer[I].Normal;
				if (Dir.IsNearlyZero()) { continue; }
				const FVector P = Dir * (Extent / Dir.GetAbsMax());
				const FIntVector V(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y), FMath::RoundToInt(P.Z));
				const int32 Bin = Index(V);
				const float Error = float((P-FVector(V)).SizeSquared());
				if (Error < Errors[Bin]) { Samples[Bin]=I; Errors[Bin]=Error; }
			}
		}

		int32 Find(const FVector& Dir) const
		{
			const FIntVector V = Cube(Dir);
			const int32 Exact = Samples[Index(V)];
			if (Exact != INDEX_NONE) { return Exact; }
			// Sparse ocean interiors use fewer vertices than coastlines. If
			// even nearby samples are absent, retain a finer tier on this body.
			for (int32 D=1; D<=3; ++D)
			{
				for (int32 X=-D; X<=D; ++X)
				for (int32 Y=-D; Y<=D; ++Y)
				for (int32 Z=-D; Z<=D; ++Z)
				{
					const FIntVector P = V + FIntVector(X,Y,Z);
					if (FMath::Max3(FMath::Abs(P.X),FMath::Abs(P.Y),FMath::Abs(P.Z)) != Extent) { continue; }
					const int32 Match = Samples[Index(P)];
					if (Match != INDEX_NONE) { return Match; }
				}
			}
			return INDEX_NONE;
		}
	};

	bool BuildCoarseShell(const FProcMeshSection& Source, const FShellSampleGrid& Grid, int32 N,
		bool bGeometryDetail, double InsetCm, FProcMeshSection& Out)
	{
		Out.bSectionVisible = false;
		Out.ProcVertexBuffer.Reserve(6*(N+1)*(N+1));
		Out.ProcIndexBuffer.Reserve(36*N*N);
		for (uint8 Face=0; Face<6; ++Face)
		{
			const uint32 Base = Out.ProcVertexBuffer.Num();
			for (int32 Y=0; Y<=N; ++Y)
			for (int32 X=0; X<=N; ++X)
			{
				const FVector Dir = CosmQuadDir(Face, double(X)/N, double(Y)/N);
				const int32 Sample = Grid.Find(Dir);
				if (Sample == INDEX_NONE) { return false; }
				auto& Vertex = Out.ProcVertexBuffer.Add_GetRef(Source.ProcVertexBuffer[Sample]);
				const double RadiusCm = Vertex.Position.Size();
				Vertex.Position = Dir*RadiusCm;
				Vertex.Normal = Dir;
				if (bGeometryDetail)
				{
					const FVector BodyM = CosmPlanetScreenLod::WrapDetailMeters(Dir * ((RadiusCm + InsetCm) * .01));
					Vertex.UV0 = FVector2D(Dir.X,Dir.Y);
					Vertex.UV1 = FVector2D(BodyM.X,BodyM.Y);
					Vertex.UV2.X = BodyM.Z;
					Vertex.UV3.X = Dir.Z;
				}
				Out.SectionLocalBox += Vertex.Position;
			}
			// Match the winding of the original shell even if a cube face basis changes.
			const FVector& A = Out.ProcVertexBuffer[Base].Normal;
			const bool bReverse = FVector::DotProduct(A, FVector::CrossProduct(
				Out.ProcVertexBuffer[Base+1].Normal, Out.ProcVertexBuffer[Base+N+1].Normal)) > 0;
			for (int32 Y=0; Y<N; ++Y)
			for (int32 X=0; X<N; ++X)
			{
				const uint32 I=Base+Y*(N+1)+X, J=I+N+1;
				if (bReverse) { Out.ProcIndexBuffer.Append({I,I+1,J,I+1,J+1,J}); }
				else { Out.ProcIndexBuffer.Append({I,J,I+1,I+1,J,J+1}); }
			}
		}
		// Match the shell's front-face winding (cross product inward) so the
		// single-sided PBR material shows the near surface on every tier.
		for (int32 T=0; T+2<Out.ProcIndexBuffer.Num(); T+=3)
		{
			const FVector& P0=Out.ProcVertexBuffer[Out.ProcIndexBuffer[T]].Position;
			const FVector& P1=Out.ProcVertexBuffer[Out.ProcIndexBuffer[T+1]].Position;
			const FVector& P2=Out.ProcVertexBuffer[Out.ProcIndexBuffer[T+2]].Position;
			if (FVector::DotProduct(FVector::CrossProduct(P1-P0,P2-P0),P0) > 0.0)
			{
				Swap(Out.ProcIndexBuffer[T+1],Out.ProcIndexBuffer[T+2]);
			}
		}
		return true;
	}
}

void UCosmPlanetShellComponent::PrepareScreenLods(bool bGeometryDetail)
{
	ActiveTier=0;
	FMemory::Memzero(TierTriangles);
	const FProcMeshSection* Full = GetProcMeshSection(0);
	if (!Full || !FApp::CanEverRender()) { return; }
	TierTriangles[0] = Full->ProcIndexBuffer.Num()/3;
	// Bound extra residency: a tier must cost at most half of the full shell.
	// All tiers reuse source samples. Do not sample the procedural terrain again.
	int32 First=1;
	while (First<UE_ARRAY_COUNT(TierTriangles) && 24*FMath::Square(CosmPlanetScreenLod::Resolution[First]) > TierTriangles[0]) { ++First; }
	if (First>=UE_ARRAY_COUNT(TierTriangles)) { return; }
	const FShellSampleGrid Grid(*Full, CosmPlanetScreenLod::Resolution[First]);
	for (int32 Tier=First; Tier<UE_ARRAY_COUNT(TierTriangles); ++Tier)
	{
		// SetProcMeshSection can relocate section zero.
		FProcMeshSection Coarse;
		if (BuildCoarseShell(*GetProcMeshSection(0), Grid, CosmPlanetScreenLod::Resolution[Tier],
			bGeometryDetail, AppliedInsetMeters*100., Coarse))
		{
			TierTriangles[Tier] = Coarse.ProcIndexBuffer.Num()/3;
			SetProcMeshSection(Tier, Coarse);
			SetMaterial(Tier, GetMaterial(0));
			// New PMC sections start visible; only the active tier may draw or
			// the coarse shells z-fight with the full hex surface at close orbit.
			SetMeshSectionVisible(Tier, false);
		}
	}
}

void UCosmPlanetShellComponent::RefreshScreenLod()
{
	if (!IsVisible() || GetNumSections()<2) { return; }
	const UWorld* World = GetWorld();
	const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC || !PC->PlayerCameraManager || !PlanetActor.IsValid()) { return; }
	int32 Width=0, Height=0;
	PC->GetViewportSize(Width,Height);
	const double Diameter = CosmPlanetScreenLod::DiameterPx(
		PlanetActor->GetRadiusMeters()*100.*GetComponentScale().GetAbsMax(),
		FVector::Distance(PC->PlayerCameraManager->GetCameraLocation(),GetComponentLocation()),
		PC->PlayerCameraManager->GetFOVAngle(), Width);
	int32 Next = CVarCosmShellLod.GetValueOnGameThread()
		? CosmPlanetScreenLod::Choose(Diameter,ActiveTier) : 0;
	while (Next>0 && TierTriangles[Next]==0) { --Next; }
	if (Next==ActiveTier) { return; }
	SetMeshSectionVisible(Next,true);
	SetMeshSectionVisible(ActiveTier,false);
	ActiveTier=Next;
}
