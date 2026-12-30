#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"

class FPreviewScene;
class UPartDefinition;
class USceneCaptureComponent2D;
class UStaticMeshComponent;
class UTextureRenderTarget2D;

/** One orthographic atlas for the whole catalogue, plus one small camera for the hovered card. */
class FCosmVabCatalogView
{
public:
	explicit FCosmVabCatalogView(const TArray<TObjectPtr<UPartDefinition>>& Parts);
	~FCosmVabCatalogView();
	const FSlateBrush* Image(FName PartId) const;
	void Hover(FName PartId, bool bEnter);
	void Tick(double Now);

private:
	struct FTile
	{
		FSlateBrush Brush;
		FVector Center;
		TArray<UStaticMeshComponent*> Layers;
	};
	TUniquePtr<FPreviewScene> Scene;
	TStrongObjectPtr<UTextureRenderTarget2D> Atlas, Turntable;
	USceneCaptureComponent2D* Camera = nullptr;
	USceneCaptureComponent2D* Detail = nullptr;
	TMap<FName, FTile> Tiles;
	FSlateBrush DetailBrush;
	FName Hovered, Displayed;
	double HoverTime = 0.0, LastCapture = 0.0;
	int32 Frame = 0;
};
