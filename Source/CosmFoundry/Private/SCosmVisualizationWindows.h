#pragma once

#include "CoreMinimal.h"
#include "CosmTelemetry.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Layout/SConstraintCanvas.h"

class ACosmPlayerController;
class AVessel;
struct FGeometry;
struct FPointerEvent;
struct FCosmVizPaint;
class FSlateWindowElementList;
class FSlateRect;

/** F2 launcher strip: toggles the six independent visualization windows. */
class SCosmVisualizationHub : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmVisualizationHub) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ACosmPlayerController>, Controller)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual int32 OnPaint(
		const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;

	void Show() { SetVisibility(EVisibility::Visible); }
	void Hide() { SetVisibility(EVisibility::Collapsed); }
	bool IsShown() const { return GetVisibility() != EVisibility::Collapsed; }
	bool IsCursorOverPanel() const;

private:
	TWeakObjectPtr<ACosmPlayerController> Controller;
	mutable TArray<FBox2D> HitRects;
	mutable int32 HoverIndex = -1;
};

/** Constraint canvas exposing per-child ZOrder changes without reparenting. */
class SCosmVisualizationCanvas : public SConstraintCanvas
{
public:
	void SetChildZOrder(const TSharedRef<SWidget>& Widget, float ZOrder);
};

/**
 * Single full-viewport host for all visualization windows. Keeping every
 * window inside one stable canvas lets click-to-raise change ZOrder without
 * removing/re-adding viewport widgets (which lost mouse capture and made a
 * dragged window jump).
 */
class SCosmVisualizationHost : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmVisualizationHost) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void AddWindow(const TSharedRef<class SCosmVizWindow>& Window, float ZOrder);
	void RemoveWindow(const TSharedRef<class SCosmVizWindow>& Window);
	void SetWindowZOrder(const TSharedRef<class SCosmVizWindow>& Window, float ZOrder);

private:
	TSharedPtr<SCosmVisualizationCanvas> Canvas;
};

/** One independent, draggable, collapsible visualization window. */
class SCosmVizWindow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmVizWindow) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ACosmPlayerController>, Controller)
		SLATE_ARGUMENT(ECosmVizPanel, Panel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, double InCurrentTime, float InDeltaTime) override;

	void Show();
	void Hide();
	void Toggle();
	bool IsShown() const;
	bool IsCursorOverPanel() const;
	void SetPanelPosition(const FVector2D& Pos);
	FVector2D GetPanelPosition() const { return PanelPos; }
	void SetCollapsedWindow(bool bInCollapsed);
	bool IsCollapsedWindow() const { return bCollapsed; }
	void CloseFromWidget();
	ECosmVizPanel GetPanelKind() const { return PanelKind; }
	/** Hit-testable panel leaf (arranged at PanelPos with PanelSize, or 30 px when collapsed). */
	TSharedPtr<SWidget> GetPanelWidget() const;

private:
	friend class SCosmVizPanelWidget;
	static FVector2D PanelSizeFor(ECosmVizPanel InPanel);
	void BuildContent();
	TWeakObjectPtr<ACosmPlayerController> Controller;
	ECosmVizPanel PanelKind = ECosmVizPanel::Vessel;
	TSharedPtr<class SCosmVizPanelWidget> Panel;
	TSharedPtr<class SBox> Frame;
	FVector2D PanelPos = FVector2D::ZeroVector;
	FVector2D PanelSize = FVector2D(560.0f, 560.0f);
	bool bCollapsed = false;
};

/** Custom-painted page content for one visualization window. */
class SCosmVizPanelWidget : public SLeafWidget
{
public:
	enum class EHit : uint8
	{
		None,
		Title,
		Close,
		Collapse,
		Hold,
		Overlay,
		Action,
		TargetOption
	};
	struct FHitRegion
	{
		FBox2D Rect = FBox2D(FVector2D::ZeroVector, FVector2D::ZeroVector);
		EHit Type = EHit::None;
		int32 Value = 0;
		TWeakObjectPtr<AVessel> Vessel;
	};

	SLATE_BEGIN_ARGS(SCosmVizPanelWidget) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ACosmPlayerController>, Controller)
		SLATE_ARGUMENT(ECosmVizPanel, Panel)
		SLATE_ARGUMENT(SCosmVizWindow*, Host)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual int32 OnPaint(
		const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;

private:
	friend struct FCosmVizPaint;
	void HandleHit(const FHitRegion& Hit);
	void HandleAction(int32 ActionCode);
	void UpdateHover(const FVector2D& LocalPoint);
	void UpdateTimeCursorFromLocal(float LocalX);
public:
	void SetCollapsedFromHost(bool bInCollapsed);
private:

	void PaintTitleBar(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const;
	void PaintVessel(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const;
	void PaintOrbit(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const;
	void PaintManeuver(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const;
	void PaintNav(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const;
	void PaintRendezvous(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const;
	void PaintAutopilot(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const;
	void PaintAscent(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const;
	void PaintOverlayChips(FCosmVizPaint& P, float X, float Y, const TArray<ECosmMapOverlay>& Overlays) const;

	TWeakObjectPtr<ACosmPlayerController> Controller;
	SCosmVizWindow* Host = nullptr;
	ECosmVizPanel PanelKind = ECosmVizPanel::Vessel;
	mutable FVector2D PanelSize = FVector2D(560.0f, 560.0f);
	mutable bool bCollapsed = false;
	bool bHeld = false;
	mutable bool bHasHeldSnapshot = false;
	mutable FCosmVisualizationSnapshot HeldSnapshot;
	mutable TArray<FHitRegion> Hits;
	mutable int32 HoverIndex = -1;
	mutable FVector2D MouseLocal = FVector2D(-1.0, -1.0);
	mutable bool bMouseInside = false;
	bool bDraggingWindow = false;
	FVector2D DragOffset = FVector2D::ZeroVector;
	// Time-cursor drag region inside the ORBIT panel's altitude profile.
	mutable bool bTimeProfileValid = false;
	mutable FBox2D TimeProfileRect = FBox2D(FVector2D::ZeroVector, FVector2D::ZeroVector);
	mutable float TimeProfileMinT = -120.0f;
	mutable float TimeProfileMaxT = 60.0f;
	bool bDraggingTimeCursor = false;
};
