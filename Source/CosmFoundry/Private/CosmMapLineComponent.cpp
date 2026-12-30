#include "CosmMapLineComponent.h"

#include "DynamicMeshBuilder.h"
#include "Engine/Engine.h"
#include "LocalVertexFactory.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshElementCollector.h"
#include "PrimitiveDrawInterface.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "SceneInterface.h"
#include "StaticMeshResources.h"

namespace
{
	class FCosmMapLineSceneProxy final : public FPrimitiveSceneProxy
	{
	public:
		FCosmMapLineSceneProxy(const UCosmMapLineComponent* Component, const TArray<FCosmMapLine>& InLines)
			: FPrimitiveSceneProxy(Component), Lines(InLines)
		{
			bWillEverBeLit = false;
			for (const FCosmMapLine& Line : Lines)
			{
				ThickLineCount += Line.PixelWidth > 0.0f;
			}
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static int32 ProxyType;
			return reinterpret_cast<SIZE_T>(&ProxyType);
		}

		virtual uint32 GetMemoryFootprint() const override
		{
			return static_cast<uint32>(sizeof(*this) + Lines.GetAllocatedSize());
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Relevance;
			Relevance.bDrawRelevance = IsShown(View);
			Relevance.bDynamicRelevance = true;
			Relevance.bRenderInMainPass = ShouldRenderInMainPass();
			return Relevance;
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views,
			const FSceneViewFamily& ViewFamily, uint32 VisibilityMap,
			FMeshElementCollector& Collector) const override
		{
			const FMatrix& Transform = GetLocalToWorld();
			for (int32 Index = 0; Index < Views.Num(); ++Index)
			{
				if ((VisibilityMap & (1u << Index)) == 0)
				{
					continue;
				}
				FPrimitiveDrawInterface* PDI = Collector.GetPDI(Index);
				PDI->AddReserveLines(SDPG_World, Lines.Num() - ThickLineCount);
				PDI->AddReserveLines(SDPG_World, ThickLineCount, false, true);
				for (const FCosmMapLine& Line : Lines)
				{
					PDI->DrawLine(
						FVector(Transform.TransformPosition(Line.Start)), FVector(Transform.TransformPosition(Line.End)),
						FLinearColor(Line.Color), SDPG_World, Line.PixelWidth, 0.0f, true);
				}
			}
		}

	private:
		TArray<FCosmMapLine> Lines;
		int32 ThickLineCount = 0;
	};

	/** Retains body-local background orbit segments on the GPU between rebuilds. */
	class FCosmMapThinLineSceneProxy final : public FPrimitiveSceneProxy
	{
	public:
		FCosmMapThinLineSceneProxy(const UCosmMapLineComponent* Component, TConstArrayView<FCosmMapLine> Lines,
			UMaterialInterface& Material, FColor Color)
			: FPrimitiveSceneProxy(Component)
			, VertexFactory(GetScene().GetFeatureLevel(), "FCosmMapThinLineSceneProxy")
			, MaterialProxy(Material.GetRenderProxy(), FLinearColor(Color))
			, MaterialRelevance(Material.GetRelevance_Concurrent(GetScene().GetShaderPlatform()))
			, LineCount(Lines.Num())
		{
			bWillEverBeLit = false;
			Vertices.Reserve(LineCount * 2);
			for (const FCosmMapLine& Line : Lines)
			{
				Vertices.Emplace(FVector3f(Line.Start), FVector2f::ZeroVector, FColor::White);
				Vertices.Emplace(FVector3f(Line.End), FVector2f::ZeroVector, FColor::White);
			}
		}

		virtual ~FCosmMapThinLineSceneProxy() override
		{
			VertexFactory.ReleaseResource();
			VertexBuffers.PositionVertexBuffer.ReleaseResource();
			VertexBuffers.StaticMeshVertexBuffer.ReleaseResource();
			VertexBuffers.ColorVertexBuffer.ReleaseResource();
		}

		virtual void CreateRenderThreadResources(FRHICommandListBase& RHICmdList) override
		{
			VertexBuffers.InitFromDynamicVertex(RHICmdList, &VertexFactory, Vertices);
			Vertices.Empty();
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static int32 ProxyType;
			return reinterpret_cast<SIZE_T>(&ProxyType);
		}

		virtual uint32 GetMemoryFootprint() const override
		{
			return static_cast<uint32>(sizeof(*this) + Vertices.GetAllocatedSize());
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Relevance;
			Relevance.bDrawRelevance = IsShown(View);
			Relevance.bDynamicRelevance = true;
			Relevance.bRenderInMainPass = ShouldRenderInMainPass();
			MaterialRelevance.SetPrimitiveViewRelevance(Relevance);
			return Relevance;
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views,
			const FSceneViewFamily& ViewFamily, uint32 VisibilityMap,
			FMeshElementCollector& Collector) const override
		{
			for (int32 Index = 0; Index < Views.Num(); ++Index)
			{
				if ((VisibilityMap & (1u << Index)) == 0)
				{
					continue;
				}
				FMeshBatch& Mesh = Collector.AllocateMesh();
				Mesh.VertexFactory = &VertexFactory;
				Mesh.MaterialRenderProxy = &MaterialProxy;
				Mesh.Type = PT_LineList;
				Mesh.DepthPriorityGroup = SDPG_World;
				Mesh.CastShadow = false;
				Mesh.bUseAsOccluder = false;
				Mesh.bUseForDepthPass = false;
				FMeshBatchElement& Element = Mesh.Elements[0];
				Element.NumPrimitives = LineCount;
				Element.MaxVertexIndex = LineCount * 2 - 1;
				Collector.AddMesh(Index, Mesh);
			}
		}

	private:
		FStaticMeshVertexBuffers VertexBuffers;
		FLocalVertexFactory VertexFactory;
		FColoredMaterialRenderProxy MaterialProxy;
		FMaterialRelevance MaterialRelevance;
		TArray<FDynamicMeshVertex> Vertices;
		const int32 LineCount;
	};
}

UCosmMapLineComponent::UCosmMapLineComponent()
{
	SetMobility(EComponentMobility::Movable);
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCastShadow(false);
}

int32 UCosmMapLineComponent::CommitBatch()
{
	const int32 Count = Pending.Num();
	bool bChanged = Count != Lines.Num() || UniformThinColor.IsSet();
	// Never compare padding bytes. An unchanged paused view keeps its scene proxy.
	for (int32 I = 0; !bChanged && I < Count; ++I)
	{
		const FCosmMapLine& A = Pending[I];
		const FCosmMapLine& B = Lines[I];
		bChanged = A.Start != B.Start || A.End != B.End || A.PixelWidth != B.PixelWidth || A.Color != B.Color;
	}
	if (bChanged) { SetLines(MoveTemp(Pending)); }
	if (Pending.Max() > FMath::Max(8192, Count * 4)) { Pending.Empty(); }
	return Count;
}

void UCosmMapLineComponent::ReleaseBatch()
{
	Pending.Empty();
	SetLines({});
}

void UCosmMapLineComponent::SetLines(TArray<FCosmMapLine>&& NewLines)
{
	UniformThinColor.Reset();
	UpdateLines(MoveTemp(NewLines));
}

void UCosmMapLineComponent::SetUniformThinLines(TArray<FCosmMapLine>&& NewLines, FColor Color)
{
	UniformThinColor = Color;
	UpdateLines(MoveTemp(NewLines));
}

void UCosmMapLineComponent::UpdateLines(TArray<FCosmMapLine>&& NewLines)
{
	if (Lines.IsEmpty() && NewLines.IsEmpty())
	{
		return;
	}
	Swap(Lines, NewLines);
	LineBounds.Init();
	for (const FCosmMapLine& Line : Lines)
	{
		LineBounds += Line.Start;
		LineBounds += Line.End;
	}
	UpdateBounds();
	MarkRenderStateDirty();
}

FPrimitiveSceneProxy* UCosmMapLineComponent::CreateSceneProxy()
{
	if (Lines.IsEmpty())
	{
		return nullptr;
	}
	if (UniformThinColor.IsSet() && GEngine && GEngine->LevelColorationUnlitMaterial)
	{
		return new FCosmMapThinLineSceneProxy(
			this, Lines, *GEngine->LevelColorationUnlitMaterial, UniformThinColor.GetValue());
	}
	return new FCosmMapLineSceneProxy(this, Lines);
}

FBoxSphereBounds UCosmMapLineComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	const FBox Box = LineBounds.IsValid ? LineBounds : FBox(FVector::ZeroVector, FVector::ZeroVector);
	return FBoxSphereBounds(Box).TransformBy(LocalToWorld);
}

void UCosmMapLineComponent::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	if (UniformThinColor.IsSet() && GEngine && GEngine->LevelColorationUnlitMaterial)
	{
		OutMaterials.Add(GEngine->LevelColorationUnlitMaterial);
	}
}
