#pragma once

#include "CoreMinimal.h"
#include "CosmArchTrace.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Views/SListView.h"

class SWidgetSwitcher;
struct FKeyEvent;

struct FCosmArchOpItem
{
	FCosmArchOperationSummary Summary;
};

struct FCosmArchSpanItem
{
	FCosmArchSpan Span;
};

struct FCosmArchStructRow
{
	int32 Depth = 0;
	FString Label;
	FString Detail;
	FLinearColor Color = FLinearColor::White;
	bool bHeader = false;
};

/**
 * Auto-laid-out call graph. Nodes are grouped by call depth and drawn as
 * cards; edges are the aggregated caller -> callee links. The active path is
 * highlighted so the graph reads like a Blueprint debugger execution graph.
 */
class SCosmArchGraph : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmArchGraph) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void SetGraph(
		const TArray<FCosmArchNodeInfo>& InNodes,
		const TArray<FCosmArchEdge>& InEdges,
		const TArray<FName>& InActivePath);

	virtual int32 OnPaint(
		const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

private:
	TArray<FCosmArchNodeInfo> Nodes;
	TArray<FCosmArchEdge> Edges;
	TArray<FName> ActivePath;
};

/**
 * In-game runtime architecture debugger.
 *
 * Layout is intentionally close to Unreal's Blueprint Debugger:
 *  - Operations list (the things the user just triggered)
 *  - Execution stack / call tree of the selected operation
 *  - Auto-arranged call graph of the aggregated recent trace
 *  - Reflection-generated module/class structure
 */
class SCosmArchWindow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmArchWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(
		const FGeometry& AllottedGeometry,
		const double InCurrentTime,
		const float InDeltaTime) override;
	virtual FReply OnKeyDown(
		const FGeometry& InGeometry,
		const FKeyEvent& InKeyEvent) override;

	void Show();
	void Hide();
	void Toggle();
	bool IsShown() const;

	void SetCaptureEnabled(bool bEnabled);
	bool IsCaptureEnabled() const { return bCaptureEnabled; }
	void ClearTrace();
	void SetPageByIndex(int32 Index);
	bool IsCursorOverPanel() const;

	virtual bool SupportsKeyboardFocus() const override { return true; }

private:
	enum class EPage : uint8
	{
		Operations = 0,
		Graph = 1,
		Structure = 2
	};

	TSharedRef<SWidget> BuildHeader();
	TSharedRef<SWidget> BuildTabBar();
	TSharedRef<SWidget> BuildOperationsPage();
	TSharedRef<SWidget> BuildGraphPage();
	TSharedRef<SWidget> BuildStructurePage();

	TSharedRef<ITableRow> OnGenerateOperationRow(
		TSharedPtr<FCosmArchOpItem> Item,
		const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> OnGenerateSpanRow(
		TSharedPtr<FCosmArchSpanItem> Item,
		const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> OnGenerateStructRow(
		TSharedPtr<FCosmArchStructRow> Item,
		const TSharedRef<STableViewBase>& OwnerTable);

	void OnOperationSelectionChanged(
		TSharedPtr<FCosmArchOpItem> Item,
		ESelectInfo::Type SelectInfo);

	void RefreshSnapshot(bool bForce);
	void RebuildOperationItems();
	void RebuildSpanItems();
	void RebuildStructureItems();
	void BuildSelectedGraph(
		TArray<FCosmArchNodeInfo>& OutNodes,
		TArray<FCosmArchEdge>& OutEdges) const;
	void UpdatePageVisibility();

public:
	static FLinearColor CategoryColor(FName Category);
	static FString Shorten(const FString& Text, int32 MaxChars);

	TSharedRef<SWidget> MakeTabButton(
		const FString& Label,
		EPage Page,
		const FLinearColor& Accent);
	TSharedRef<SWidget> MakeToolButton(
		const FString& Label,
		TFunction<void()> OnClick,
		TFunction<FLinearColor()> Color = nullptr);

private:
	FCosmArchSnapshot Snapshot;

	TArray<TSharedPtr<FCosmArchOpItem>> OperationItems;
	TArray<TSharedPtr<FCosmArchSpanItem>> SpanItems;
	TArray<TSharedPtr<FCosmArchStructRow>> StructureItems;

	TSharedPtr<SListView<TSharedPtr<FCosmArchOpItem>>> OperationList;
	TSharedPtr<SListView<TSharedPtr<FCosmArchSpanItem>>> SpanList;
	TSharedPtr<SListView<TSharedPtr<FCosmArchStructRow>>> StructureList;
	TSharedPtr<SCosmArchGraph> GraphWidget;
	TSharedPtr<SWidgetSwitcher> PageSwitcher;
	TSharedPtr<SWidget> PanelWidget;

	uint64 SelectedOperationId = 0;
	EPage ActivePage = EPage::Operations;
	double LastRefreshSec = -1.0;
	double LastStructureSec = -1.0;
	double LastFocusAttemptSec = -1.0;
	bool bCaptureEnabled = false;
	bool bShowActivePath = true;
	bool bFollowNewest = true;
};
