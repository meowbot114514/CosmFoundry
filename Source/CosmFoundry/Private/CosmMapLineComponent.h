#pragma once

#include "Components/PrimitiveComponent.h"
#include "CosmMapLineComponent.generated.h"

struct FCosmMapLine
{
	FVector Start;
	FVector End;
	FColor Color;
	float PixelWidth = 0.0f; // Zero uses the renderer's native one-pixel line.
};

/** Depth-tested map lines in component-local centimetres, with screen-space widths. */
UCLASS()
class UCosmMapLineComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UCosmMapLineComponent();
	void SetLines(TArray<FCosmMapLine>&& NewLines);
	void BeginBatch() { Pending.Reset(); }
	void AppendLine(const FCosmMapLine& Line) { Pending.Add(Line); }
	int32 CommitBatch();
	void ReleaseBatch();
	int32 GetLineCount() const { return Lines.Num(); }
	void SetUniformThinLines(TArray<FCosmMapLine>&& NewLines, FColor Color);
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials,
		bool bGetDebugMaterials = false) const override;

private:
	void UpdateLines(TArray<FCosmMapLine>&& NewLines);

	TArray<FCosmMapLine> Lines;
	TArray<FCosmMapLine> Pending;
	TOptional<FColor> UniformThinColor;
	FBox LineBounds = FBox(ForceInit);
};
