#pragma once

#include "CoreMinimal.h"
#include "CosmVabTypes.h"
#include "Input/DragAndDrop.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

class UCosmVabSubsystem;
class UPartDefinition;
class FCosmVabCatalogView;
struct FCosmFairingProfileRing;

DECLARE_DELEGATE_OneParam(FOnCosmFloatingDragDelta, const FVector2D&);

/** Draggable title-bar hit area for the floating part editor window. */
class SCosmFloatingDragHandle : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmFloatingDragHandle) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_EVENT(FOnCosmFloatingDragDelta, OnDragDelta)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	FOnCosmFloatingDragDelta OnDragDelta;
	bool bDragging = false;
	FVector2D LastCursor = FVector2D::ZeroVector;
};

/**
 * In-game 2D vertical fairing profile editor (drawn inside the VAB fairing
 * designer).  X is radial distance from the vertical axis, Y is height above
 * the ring bottom.  Click/drag in empty space adds a ring and follows the
 * mouse: vertical movement sets the ring height, horizontal movement sets the
 * ring radius; dragging the radius onto the vertical axis closes the profile.
 * Dragging an existing ring edits it with the same gesture.
 */
class SCosmFairingProfileEditor : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmFairingProfileEditor) {}
		SLATE_ARGUMENT(UCosmVabSubsystem*, Vab)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	TWeakObjectPtr<UCosmVabSubsystem> Vab;
	int32 DragIndex = INDEX_NONE;
	bool bDragging = false;
	bool bDragClosed = false;
	/** Layout in local pixels. */
	struct FPlot
	{
		FVector2D Origin = FVector2D::ZeroVector; // axis at ring base
		double PxPerMHeight = 10.0;
		double PxPerMRadius = 100.0;
		FVector2D Size = FVector2D::ZeroVector;
	};
	FPlot MakePlot(const FGeometry& Geo) const;
	FVector2D ToLocal(const FPlot& Plot, double HeightM, double RadiusM) const;
	void ToProfile(const FPlot& Plot, const FVector2D& Local, double& OutHeightM, double& OutRadiusM) const;
};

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
	virtual void Tick(const FGeometry& Geometry, double Time, float DeltaSeconds) override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip,
		FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override;

private:
	friend class FCosmVabEditorPlayTest;
	UCosmVabSubsystem* Vab = nullptr;
	TSharedPtr<FCosmVabCatalogView> CatalogView;
	TSharedPtr<SWidget> FloatingPanelWidget;
	FVector2D FloatingPanelPos = FVector2D(510.0, 66.0);
	bool bAeroMarkers = false;

	TSharedRef<SWidget> BuildCatalogPanel();
	TSharedRef<SWidget> BuildInspectorPanel();
	TSharedRef<SWidget> BuildPartOptionsPanel();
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
	TSharedRef<SWidget> MakeValueSlider(
		TFunction<float()> Value, float Min, float Max,
		TFunction<void(float)> OnChanged, float Step = 0.0f);
	TSharedRef<SWidget> MakeTransformField(
		const FString& Label, ECosmVabTransformField Field);
};
