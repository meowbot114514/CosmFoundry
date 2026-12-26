#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

class ACosmPlayerController;
class SCosmTransferPlanner;
struct FGeometry;
struct FPointerEvent;
class FSlateWindowElementList;
class FSlateRect;

/**
 * Custom-painted candidate table and details pane for the transfer planner.
 * Hit regions are rebuilt every paint so buttons and rows stay in sync with
 * the live state without spawning a focusable child widget per row. Keeping
 * the panel non-focusable means keyboard flight controls keep working while
 * the planner stays open.
 */
class SCosmTransferPlannerPanel : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmTransferPlannerPanel) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ACosmPlayerController>, Controller)
		SLATE_ARGUMENT(SCosmTransferPlanner*, Host)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
	{
		(void)LayoutScaleMultiplier;
		return FVector2D(900.0f, 620.0f);
	}
	virtual int32 OnPaint(
		const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(
		const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(
		const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(
		const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(
		const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;

private:
	enum class EPage : uint8
	{
		Plan = 0,
		Track = 1,
		Porkchop = 2
	};
	enum class EHitType : uint8
	{
		None,
		Close,
		Replan,
		TabPlan,
		TabTrack,
		TabPorkchop,
		PorkchopCell,
		PorkchopRecompute,
		ExportPlan,
		Start,
		Warp,
		Abort,
		BackToPlan,
		Row,
		Pin,
		WindowsMinus,
		WindowsPlus,
		TofMinus,
		TofPlus,
		MaxMinus,
		MaxPlus,
		TofMinMinus,
		TofMinPlus,
		TofMaxMinus,
		TofMaxPlus,
		ReserveMinus,
		ReservePlus,
		TargetAltMinus,
		TargetAltPlus,
		LongToggle,
		CaptureToggle,
		LambertToggle,
		SortCycle,
		FilterCycle
	};
	struct FHitRegion
	{
		FBox2D Rect = FBox2D(FVector2D::ZeroVector, FVector2D::ZeroVector);
		EHitType Type = EHitType::None;
		FString Key;
	};

	void HandleHit(const FHitRegion& Hit);
	void UpdateHoverFromPoint(const FVector2D& LocalPoint);
	void ClearHover();

	TWeakObjectPtr<ACosmPlayerController> Controller;
	SCosmTransferPlanner* Host = nullptr;
	bool bDraggingWindow = false;
	FVector2D DragOffset = FVector2D::ZeroVector;
	EPage ActivePage = EPage::Plan;
	/** 0 best, 1 delta-v, 2 departure T+, 3 duration, 4 margin. */
	int32 SortMode = 0;
	/** 0 all, 1 executable, 2 ready (feasible + executable), 3 pinned. */
	int32 FilterMode = 0;
	mutable int32 ScrollOffset = 0;
	mutable TArray<FHitRegion> HitRegions;
	mutable FBox2D ListRect = FBox2D(FVector2D::ZeroVector, FVector2D::ZeroVector);
	mutable TArray<FString> VisibleKeys;
	mutable TArray<FString> VisibleRowKeys;
	FVector2D LastMouseLocal = FVector2D(-1.0, -1.0);
	bool bMouseInside = false;
	FString LastHoveredRowKey;
	mutable int32 PorkchopSelectedDep = -1;
	mutable int32 PorkchopSelectedTof = -1;
};

/**
 * Floating transfer planner window. Full-viewport host overlay is
 * hit-test invisible; only the 900x620 panel captures the mouse, so the map
 * and flight controls stay alive around it.
 */
class SCosmTransferPlanner : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmTransferPlanner) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ACosmPlayerController>, Controller)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(
		const FGeometry& AllottedGeometry,
		const double InCurrentTime,
		const float InDeltaTime) override;

	void Show();
	void Hide();
	void Toggle();
	bool IsShown() const;
	bool IsCursorOverPanel() const;
	void SetPanelPosition(const FVector2D& Pos);
	FVector2D GetPanelPosition() const { return PanelPos; }
	TSharedPtr<SWidget> GetPanelWidget() const { return Panel; }

private:
	TSharedPtr<SCosmTransferPlannerPanel> Panel;
	FVector2D PanelPos = FVector2D(682.0f, 104.0f);
	bool bPanelPositionInitialized = false;
};
