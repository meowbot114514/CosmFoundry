#pragma once

#include "CoreMinimal.h"
#include "CosmVabTypes.h"
#include "Input/DragAndDrop.h"
#include "Widgets/SCompoundWidget.h"

class UCosmVabSubsystem;
class UPartDefinition;

/** Release-event chip dragged horizontally to reorder staging. */
class FCosmVabReleaseDragDropOp : public FDragDropOperation
{
public:
	DRAG_DROP_OPERATOR_TYPE(FCosmVabReleaseDragDropOp, FDragDropOperation)

	FCosmVabReleaseDragDropOp(
		UCosmVabSubsystem* InVab, int32 InPartIndex, const FString& InLabel);

	virtual TSharedPtr<SWidget> GetDefaultDecorator() const override;

	TWeakObjectPtr<UCosmVabSubsystem> Vab;
	int32 PartIndex = INDEX_NONE;
	FString Label;
};

/** Full-screen VAB overlay: catalog, inspector, stage strip, toolbar. */
class SCosmVabScreen : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmVabScreen) {}
		SLATE_ARGUMENT(UCosmVabSubsystem*, Subsystem)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip,
		FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override;

private:
	UCosmVabSubsystem* Vab = nullptr;
	bool bAeroMarkers = false;

	TSharedRef<SWidget> BuildCatalogPanel();
	TSharedRef<SWidget> BuildInspectorPanel();
	TSharedRef<SWidget> BuildFairingDesigner();
	TSharedRef<SWidget> BuildStageStrip();
	TSharedRef<SWidget> BuildTopBar();
	TSharedRef<SWidget> BuildLaunchOverlay();
	TSharedRef<SWidget> BuildViewportHud();

	TSharedRef<SWidget> MakeButton(
		const FString& Label, TFunction<void()> OnClick,
		const FLinearColor& Color = FLinearColor(0.06f, 0.14f, 0.23f, 0.95f),
		int32 FontSize = 10);
	TSharedRef<SWidget> MakeCategoryButton(
		const FString& Label, int32 Category);
	TSharedRef<SWidget> MakeLabel(
		const FString& Text, int32 FontSize = 11, bool bBold = false,
		const FLinearColor& Color = FLinearColor(0.82f, 0.90f, 1.0f, 1.0f));
	TSharedRef<SWidget> MakeLabelLambda(
		TFunction<FString()> Text, int32 FontSize = 11, bool bBold = false,
		const FLinearColor& Color = FLinearColor(0.82f, 0.90f, 1.0f, 1.0f));
	TSharedRef<SWidget> MakeSep();
	TSharedRef<SWidget> MakePartRow(UPartDefinition* Part);
	TSharedRef<SWidget> MakeReleaseChip(int32 Slot);
	TSharedRef<SWidget> MakeSiteButton(int32 Index);
	TSharedRef<SWidget> MakeTransformField(
		const FString& Label, ECosmVabTransformField Field);
};
