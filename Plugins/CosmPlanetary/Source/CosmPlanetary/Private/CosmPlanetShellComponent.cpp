#include "CosmPlanetShellComponent.h"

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
	TArray<FVector2D> DetailPlanar;
	TArray<FVector2D> DetailHeightMask;
	TArray<FVector2D> DetailRelief;
	const bool bMoon = Planet.SurfaceProfile.StyleId == TEXT("regolith");
	const double SeaLevelM = Planet.SeaLevelMeters;
	auto AddDetail = [&](const FVector& Dir, double VisualHeightM, bool bWater)
	{
		const FVector BodyM = Dir * (RadiusM + VisualHeightM);
		DetailPlanar.Emplace(BodyM.X, BodyM.Y);
		DetailHeightMask.Emplace(BodyM.Z, bMoon ? -1.0 : (bWater ? 1.0 : 0.0));
		DetailRelief.Emplace(0.0, VisualHeightM - SeaLevelM);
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

		Vertices.Reserve(HexDirs.Num());
		Normals.Reserve(HexDirs.Num());
		UVs.Reserve(HexDirs.Num());
		Colors.Reserve(HexDirs.Num());
		for (int32 Index = 0; Index < HexDirs.Num(); ++Index)
		{
			const FVector Dir = HexDirs[Index].GetSafeNormal();
			const double ShellRadiusM =
				RadiusM + HexHeights[Index] - ShellInsetMeters;
			Vertices.Add(Dir * (ShellRadiusM * 100.0));
			Normals.Add(Dir);
			UVs.Add(FVector2D::ZeroVector);
			Colors.Add(bWeights ? SurfaceMap->GetHexWeights(Index) : HexColors[Index]);
			if (bGeometryDetail)
			{
				AddDetail(Dir, HexHeights[Index],
					Planet.bHasOcean && HexHeights[Index] < SeaLevelM);
			}
		}
		Triangles.Reset();
		Triangles.Reserve(HexTris.Num() * 2);
		for (int32 T = 0; T + 2 < HexTris.Num(); T += 3)
		{
			int32 A = HexTris[T];
			int32 B = HexTris[T + 1];
			int32 C = HexTris[T + 2];
			if (!Vertices.IsValidIndex(A) || !Vertices.IsValidIndex(B) || !Vertices.IsValidIndex(C))
			{
				continue;
			}
			// Stock hex triangles are not guaranteed outward-wound; keep the
			// shell visible and lit with a single-sided PBR master by emitting
			// both windings (the front face keeps the outward radial normal).
			const FVector Normal = FVector::CrossProduct(Vertices[B] - Vertices[A], Vertices[C] - Vertices[A]);
			if (FVector::DotProduct(Normal, Vertices[A]) < 0.0)
			{
				Swap(B, C);
			}
			Triangles.Add(A);
			Triangles.Add(B);
			Triangles.Add(C);
			if (!ShellMaterial || !ShellMaterial->IsTwoSided())
			{
				Triangles.Add(A);
				Triangles.Add(C);
				Triangles.Add(B);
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
			TEXT("CosmPlanetShell: built exterior for %s from hex terrain f=%d (cells=%d, verts=%d, tris=%d)"),
			*Planet.DisplayName.ToString(), SurfaceMap->GetHexFrequency(),
			SurfaceMap->GetHexCellCount(), Vertices.Num(), Triangles.Num() / 3);
		SetVisibility(false);
		return;
	}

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
				if (bUseSurfaceMap)
				{
					RenderHeightM = SurfaceMap->GetHeightMeters(Face, IX, IY);
					VertexColor = bWeights ? SurfaceMap->GetGridWeights(Face, IX, IY) : SurfaceMap->GetColor(Face, IX, IY);
				}
				else
				{
					const double RawHeightM = Sampler.GetHeightMeters(Dir);
					const bool bWater = Planet.bHasOcean
						&& RawHeightM < Planet.SeaLevelMeters;
					RenderHeightM = bWater ? Planet.SeaLevelMeters : RawHeightM;
					const CosmPlanetVisual::FCosmSurfaceColor Surface =
						CosmPlanetVisual::ResolveSurfaceColor(
							Planet, Dir, RawHeightM - Planet.SeaLevelMeters, CosmPlanetVisual::ShellSlope(Planet, Sampler, Dir, bWater),
							InPlanet->GetGeography());
					VertexColor = bWeights ? Surface.Weights() : Surface.Color;
				}

				// Inset: the shell is the complete far-side backdrop behind the
				// streamed near terrain. Pulling it inward a few km guarantees
				// the high-res chunks always win the depth test.
				const double ShellRadiusM =
					RadiusM + RenderHeightM - ShellInsetMeters;
				Vertices.Add(Dir * (ShellRadiusM * 100.0));
				Normals.Add(Dir);
				UVs.Add(FVector2D(U, V));
				Colors.Add(VertexColor);
				if (bGeometryDetail)
				{
					AddDetail(Dir, RenderHeightM,
						Planet.bHasOcean && RenderHeightM <= SeaLevelM + 0.5);
				}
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

				auto PushTri = [&Vertices, &Triangles](int32 A, int32 B, int32 C)
				{
					const FVector E1 = Vertices[B] - Vertices[A];
					const FVector E2 = Vertices[C] - Vertices[A];
					const FVector Normal = FVector::CrossProduct(E1, E2);
					if (FVector::DotProduct(Normal, Vertices[A].GetSafeNormal()) < 0.0)
					{
						Swap(B, C);
					}
					Triangles.Add(A);
					Triangles.Add(B);
					Triangles.Add(C);
				};

				PushTri(V00, V10, V01);
				PushTri(V10, V11, V01);
			}
		}
	}

	if (ShellMaterial && !ShellMaterial->IsTwoSided())
	{
		const int32 FrontCount = Triangles.Num();
		Triangles.Reserve(FrontCount * 2);
		for (int32 T = 0; T < FrontCount; T += 3)
		{
			Triangles.Add(Triangles[T]);
			Triangles.Add(Triangles[T + 2]);
			Triangles.Add(Triangles[T + 1]);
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

	SetVisibility(false);
}
