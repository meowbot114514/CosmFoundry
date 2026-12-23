#include "CosmArchWindow.h"

#include "Brushes/SlateColorBrush.h"
#include "CosmArchTrace.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	const FLinearColor WindowBg(0.010f, 0.018f, 0.032f, 0.988f);
	const FLinearColor PanelBg(0.014f, 0.030f, 0.052f, 0.988f);
	const FLinearColor PanelBgAlt(0.020f, 0.042f, 0.070f, 0.96f);
	const FLinearColor PanelBorder(0.10f, 0.30f, 0.52f, 0.90f);
	const FLinearColor TextMain(0.84f, 0.92f, 1.0f, 1.0f);
	const FLinearColor TextDim(0.52f, 0.66f, 0.80f, 1.0f);
	const FLinearColor TextFaint(0.34f, 0.46f, 0.60f, 1.0f);
	const FLinearColor AccentCyan(0.20f, 0.86f, 1.0f, 1.0f);
	const FLinearColor AccentGreen(0.35f, 1.0f, 0.62f, 1.0f);
	const FLinearColor AccentOrange(1.0f, 0.64f, 0.22f, 1.0f);

	FString FormatMs(double Ms)
	{
		if (Ms >= 1000.0)
		{
			return FString::Printf(TEXT("%.2f s"), Ms / 1000.0);
		}
		if (Ms >= 1.0)
		{
			return FString::Printf(TEXT("%.1f ms"), Ms);
		}
		return FString::Printf(TEXT("%.3f ms"), Ms);
	}

	FString ModuleFromPackage(const FString& Package)
	{
		const int32 Slash = Package.Find(TEXT("/Script/"));
		if (Slash == INDEX_NONE)
		{
			return Package;
		}
		FString Module = Package.Mid(Slash + 8);
		int32 Dot = INDEX_NONE;
		if (Module.FindChar(TEXT('.'), Dot))
		{
			Module.LeftInline(Dot);
		}
		return Module;
	}
}

// ---------------------------------------------------------------------------
// SCosmArchGraph
// ---------------------------------------------------------------------------

void SCosmArchGraph::Construct(const FArguments& InArgs)
{
	(void)InArgs;
}

void SCosmArchGraph::SetGraph(
	const TArray<FCosmArchNodeInfo>& InNodes,
	const TArray<FCosmArchEdge>& InEdges,
	const TArray<FName>& InActivePath)
{
	Nodes = InNodes;
	Edges = InEdges;
	ActivePath = InActivePath;
	Invalidate(EInvalidateWidgetReason::Paint);
}

FVector2D SCosmArchGraph::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	(void)LayoutScaleMultiplier;
	// The graph is a paint-only leaf and should shrink with the panel. A large
	// desired size would force the right-anchored window past the viewport.
	return FVector2D(320.0f, 220.0f);
}

int32 SCosmArchGraph::OnPaint(
	const FPaintArgs& Args,
	const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements,
	int32 LayerId,
	const FWidgetStyle& InWidgetStyle,
	bool bParentEnabled) const
{
	(void)Args;
	(void)MyCullingRect;
	(void)InWidgetStyle;
	(void)bParentEnabled;

	const FVector2D Size = AllottedGeometry.GetLocalSize();
	const FSlateFontInfo NodeFont =
		FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 7);
	const FSlateFontInfo SmallFont =
		FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 6);
	const FSlateFontInfo HintFont =
		FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9);
	const FSlateBrush* WhiteBrush =
		FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));

	if (Nodes.Num() == 0)
	{
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 1,
			AllottedGeometry.ToPaintGeometry(
				FVector2D(Size.X - 32.0f, 24.0f),
				FSlateLayoutTransform(FVector2D(16.0f, 18.0f))),
			TEXT("No calls captured yet. Open the window, then use a control."),
			HintFont, ESlateDrawEffect::None,
			TextFaint);
		return LayerId + 1;
	}

	TMap<FName, int32> NodeIndex;
	NodeIndex.Reserve(Nodes.Num());
	int32 MaxDepth = 0;
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		NodeIndex.Add(Nodes[Index].Name, Index);
		MaxDepth = FMath::Max(MaxDepth, Nodes[Index].Depth);
	}

	TArray<TArray<int32>> Columns;
	Columns.SetNum(FMath::Max(MaxDepth + 1, 1));
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		const int32 Depth = FMath::Clamp(Nodes[Index].Depth, 0, Columns.Num() - 1);
		Columns[Depth].Add(Index);
	}
	for (TArray<int32>& Column : Columns)
	{
		Column.Sort([this](int32 A, int32 B)
		{
			const FCosmArchNodeInfo& NA = Nodes[A];
			const FCosmArchNodeInfo& NB = Nodes[B];
			const FString CA = NA.Category.ToString();
			const FString CB = NB.Category.ToString();
			if (CA != CB)
			{
				return CA < CB;
			}
			return NA.Name.ToString() < NB.Name.ToString();
		});
	}

	int32 MaxRows = 1;
	for (const TArray<int32>& Column : Columns)
	{
		MaxRows = FMath::Max(MaxRows, Column.Num());
	}

	const float LeftPad = 18.0f;
	const float TopPad = 18.0f;
	const float BottomPad = 28.0f;
	const float ColumnWidth = FMath::Max(
		136.0f,
		(Size.X - LeftPad * 2.0f) / FMath::Max(Columns.Num(), 1));
	const float NodeWidth = FMath::Max(ColumnWidth - 24.0f, 96.0f);
	const float AvailableH = FMath::Max(Size.Y - TopPad - BottomPad, 40.0f);
	const float RowGap = 8.0f;
	const float NodeHeight = FMath::Clamp(
		(AvailableH - RowGap * (MaxRows - 1)) / FMath::Max(MaxRows, 1),
		18.0f, 34.0f);

	TArray<FVector2D> NodePositions;
	NodePositions.SetNum(Nodes.Num());
	for (int32 Depth = 0; Depth < Columns.Num(); ++Depth)
	{
		const TArray<int32>& Column = Columns[Depth];
		for (int32 Row = 0; Row < Column.Num(); ++Row)
		{
			const float X = LeftPad + Depth * ColumnWidth;
			const float Y = TopPad + Row * (NodeHeight + RowGap);
			NodePositions[Column[Row]] = FVector2D(X, Y);
		}
	}

	TSet<FName> ActiveSet;
	for (const FName& Name : ActivePath)
	{
		ActiveSet.Add(Name);
	}

	// Edges first, behind the node cards.
	for (const FCosmArchEdge& Edge : Edges)
	{
		const int32* FromIndex = NodeIndex.Find(Edge.From);
		const int32* ToIndex = NodeIndex.Find(Edge.To);
		if (!FromIndex || !ToIndex)
		{
			continue;
		}
		const FVector2D A = NodePositions[*FromIndex]
			+ FVector2D(NodeWidth, NodeHeight * 0.5f);
		const FVector2D B = NodePositions[*ToIndex]
			+ FVector2D(0.0f, NodeHeight * 0.5f);
		if (B.X <= A.X)
		{
			continue;
		}

		const bool bActive =
			ActiveSet.Contains(Edge.From) && ActiveSet.Contains(Edge.To);
		const FLinearColor Color = bActive
			? FLinearColor(0.30f, 0.95f, 1.0f, 0.95f)
			: SCosmArchWindow::CategoryColor(Edge.Category) * 0.42f;
		const float Thickness = FMath::Clamp(
			1.0f + FMath::Loge(static_cast<float>(FMath::Max(Edge.Count, 1))) * 0.7f,
			1.0f, 3.5f);

		TArray<FVector2D> Points;
		Points.Add(A);
		Points.Add(FVector2D((A.X + B.X) * 0.5f, A.Y));
		Points.Add(FVector2D((A.X + B.X) * 0.5f, B.Y));
		Points.Add(B);
		FSlateDrawElement::MakeLines(
			OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(),
			Points, ESlateDrawEffect::None, Color, true, Thickness);
	}

	// Node cards.
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		const FCosmArchNodeInfo& Node = Nodes[Index];
		const FVector2D Position = NodePositions[Index];
		const bool bActive = ActiveSet.Contains(Node.Name);
		const FLinearColor CatColor = SCosmArchWindow::CategoryColor(Node.Category);

		const FLinearColor Fill = bActive
			? FLinearColor(0.04f, 0.22f, 0.30f, 0.98f)
			: FLinearColor(0.018f, 0.040f, 0.065f, 0.96f);

		FSlateDrawElement::MakeBox(
			OutDrawElements, LayerId + 1,
			AllottedGeometry.ToPaintGeometry(
				FVector2D(NodeWidth, NodeHeight),
				FSlateLayoutTransform(Position)),
			WhiteBrush, ESlateDrawEffect::None, Fill);

		TArray<FVector2D> Border;
		Border.Add(Position);
		Border.Add(Position + FVector2D(NodeWidth, 0.0f));
		Border.Add(Position + FVector2D(NodeWidth, NodeHeight));
		Border.Add(Position + FVector2D(0.0f, NodeHeight));
		Border.Add(Position);
		FSlateDrawElement::MakeLines(
			OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(),
			Border, ESlateDrawEffect::None,
			bActive ? FLinearColor(0.45f, 1.0f, 0.75f, 1.0f) : CatColor,
			true, bActive ? 2.0f : 1.0f);

		FSlateDrawElement::MakeBox(
			OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(
				FVector2D(3.0f, NodeHeight),
				FSlateLayoutTransform(Position)),
			WhiteBrush, ESlateDrawEffect::None, CatColor);

		const FString Label = SCosmArchWindow::Shorten(
			Node.Name.ToString(),
			FMath::Max(8, FMath::FloorToInt(NodeWidth / 5.8f)));
		const FString Detail = FString::Printf(
			TEXT("x%d  %s"),
			Node.Count, *FormatMs(Node.TotalMs));

		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(
				FVector2D(NodeWidth - 10.0f, NodeHeight * 0.55f),
				FSlateLayoutTransform(Position + FVector2D(8.0f, 2.0f))),
			Label, NodeFont, ESlateDrawEffect::None,
			bActive ? FLinearColor::White : TextMain);

		if (NodeHeight >= 26.0f)
		{
			FSlateDrawElement::MakeText(
				OutDrawElements, LayerId + 3,
				AllottedGeometry.ToPaintGeometry(
					FVector2D(NodeWidth - 10.0f, NodeHeight * 0.38f),
					FSlateLayoutTransform(Position + FVector2D(8.0f, NodeHeight - 12.0f))),
				Detail, SmallFont, ESlateDrawEffect::None,
				bActive ? AccentGreen : TextDim);
		}
	}

	// Footer legend.
	const FString Legend = FString::Printf(
		TEXT("call depth ->   %d nodes   %d edges   active path: %d"),
		Nodes.Num(), Edges.Num(), ActivePath.Num());
	FSlateDrawElement::MakeText(
		OutDrawElements, LayerId + 4,
		AllottedGeometry.ToPaintGeometry(
			FVector2D(Size.X - 32.0f, 18.0f),
			FSlateLayoutTransform(FVector2D(16.0f, Size.Y - 24.0f))),
		Legend, SmallFont, ESlateDrawEffect::None, TextFaint);

	return LayerId + 4;
}

// ---------------------------------------------------------------------------
// SCosmArchWindow
// ---------------------------------------------------------------------------

void SCosmArchWindow::Construct(const FArguments& InArgs)
{
	(void)InArgs;

	ChildSlot
	[
		SNew(SOverlay)
		.Visibility(EVisibility::SelfHitTestInvisible)

		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Padding(FMargin(18.0f, 64.0f, 18.0f, 18.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(0.38f)
			[
				SNew(SSpacer)
			]
			+ SHorizontalBox::Slot()
			.FillWidth(0.62f)
			[
				SAssignNew(PanelWidget, SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
				.BorderBackgroundColor(WindowBg)
				.Padding(FMargin(1.0f))
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						BuildHeader()
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						BuildTabBar()
					]

					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					.Padding(FMargin(6.0f, 4.0f, 6.0f, 6.0f))
					[
						SNew(SBorder)
	.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
						.BorderBackgroundColor(PanelBg)
						.Padding(FMargin(0.0f))
						[
							SAssignNew(PageSwitcher, SWidgetSwitcher)
							.WidgetIndex_Lambda([this]()
							{
								return static_cast<int32>(ActivePage);
							})

							+ SWidgetSwitcher::Slot()
							[
								BuildOperationsPage()
							]

							+ SWidgetSwitcher::Slot()
							[
								BuildGraphPage()
							]

							+ SWidgetSwitcher::Slot()
							[
								BuildStructurePage()
							]
						]
					]
				]
			]
		]
	];

	SetVisibility(EVisibility::Collapsed);
}

TSharedRef<SWidget> SCosmArchWindow::BuildHeader()
{
	const auto MakeLabel = [](const FString& Text, int32 Size, bool bBold,
		const FLinearColor& Color) -> TSharedRef<STextBlock>
	{
		return SNew(STextBlock)
			.Text(FText::FromString(Text))
			.Font(FCoreStyle::GetDefaultFontStyle(
				bBold ? TEXT("Bold") : TEXT("Regular"), Size))
			.ColorAndOpacity(FSlateColor(Color));
	};

	TSharedRef<SHorizontalBox> TitleRow = SNew(SHorizontalBox);
	TitleRow->AddSlot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		.Padding(FMargin(10.0f, 6.0f, 8.0f, 2.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					MakeLabel(TEXT("COSM ARCHITECTURE"), 16, true, TextMain)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(10.0f, 0.0f, 0.0f, 0.0f))
				[
					SNew(SBorder)
	.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
					.BorderBackgroundColor(FLinearColor(0.04f, 0.26f, 0.16f, 0.95f))
					.Padding(FMargin(6.0f, 1.0f))
					[
						SNew(STextBlock)
						.Text_Lambda([this]()
						{
							return FText::FromString(
								bCaptureEnabled ? TEXT("LIVE") : TEXT("PAUSED"));
						})
						.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
						.ColorAndOpacity_Lambda([this]()
						{
							return FSlateColor(bCaptureEnabled
								? AccentGreen : TextFaint);
						})
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FMargin(0.0f, 2.0f, 0.0f, 0.0f))
			[
				SNew(STextBlock)
				.Text_Lambda([this]()
				{
					const FCosmArchStats& Stats = Snapshot.Stats;
					return FText::FromString(FString::Printf(
						TEXT("ops %d   spans %d   nodes %d   edges %d   dropped %d   threads %d"),
						Stats.OperationCount, Stats.TotalSpans,
						Stats.NodeCount, Stats.EdgeCount,
						Stats.DroppedSpans, Stats.ThreadCount));
				})
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				.ColorAndOpacity(FSlateColor(TextDim))
			]
		];

	TSharedRef<SHorizontalBox> Buttons = SNew(SHorizontalBox);
	Buttons->AddSlot()
		.AutoWidth()
		.Padding(FMargin(2.0f))
		[
			MakeToolButton(
				TEXT("PAUSE"),
				[this]()
				{
					SetCaptureEnabled(!IsCaptureEnabled());
				},
				[this]()
				{
					return IsCaptureEnabled()
						? FLinearColor(0.05f, 0.24f, 0.16f, 0.98f)
						: FLinearColor(0.30f, 0.08f, 0.08f, 0.98f);
				})
		];
	Buttons->AddSlot()
		.AutoWidth()
		.Padding(FMargin(2.0f))
		[
			MakeToolButton(TEXT("CLEAR"), [this]()
			{
				ClearTrace();
			})
		];
	Buttons->AddSlot()
		.AutoWidth()
		.Padding(FMargin(2.0f))
		[
			MakeToolButton(TEXT("PATH"), [this]()
			{
				bShowActivePath = !bShowActivePath;
				RefreshSnapshot(true);
			})
		];
	Buttons->AddSlot()
		.AutoWidth()
		.Padding(FMargin(2.0f))
		[
			MakeToolButton(TEXT("FOLLOW"), [this]()
			{
				bFollowNewest = !bFollowNewest;
				RefreshSnapshot(true);
			},
			[this]()
			{
				return bFollowNewest
					? FLinearColor(0.05f, 0.24f, 0.16f, 0.98f)
					: FLinearColor(0.030f, 0.080f, 0.130f, 0.98f);
			})
		];
	Buttons->AddSlot()
		.AutoWidth()
		.Padding(FMargin(8.0f, 2.0f, 2.0f, 2.0f))
		[
			SNew(SButton)
			.IsFocusable(false)
			.ContentPadding(FMargin(9.0f, 5.0f))
			.ButtonColorAndOpacity(FLinearColor(0.22f, 0.06f, 0.06f, 0.98f))
			.OnClicked_Lambda([this]()
			{
				Hide();
				return FReply::Handled();
			})
			[
				MakeLabel(TEXT("X"), 10, true, FLinearColor::White)
			]
		];

	TitleRow->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			Buttons
		];

	return SNew(SBorder)
	.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.BorderBackgroundColor(FLinearColor(0.008f, 0.020f, 0.036f, 0.99f))
		.Padding(FMargin(0.0f))
		[
			TitleRow
		];
}

TSharedRef<SWidget> SCosmArchWindow::BuildTabBar()
{
	return SNew(SBorder)
	.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.BorderBackgroundColor(FLinearColor(0.006f, 0.014f, 0.028f, 0.99f))
		.Padding(FMargin(8.0f, 2.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(1.0f))[
				MakeTabButton(TEXT("OPERATIONS"), EPage::Operations, AccentCyan)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(1.0f))[
				MakeTabButton(TEXT("CALL GRAPH"), EPage::Graph, AccentGreen)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(1.0f))[
				MakeTabButton(TEXT("STRUCTURE"), EPage::Structure, AccentOrange)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)[SNew(SSpacer)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(8.0f, 0.0f))[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("F10 close   |   click tabs / rows   |   auto-discovered from /Script/Cosm* + live scopes")))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				.ColorAndOpacity(FSlateColor(TextFaint))
			]
		];
}

TSharedRef<SWidget> SCosmArchWindow::BuildOperationsPage()
{
	const auto MakeSectionLabel = [](const FString& Label) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)[
				SNew(STextBlock)
				.Text(FText::FromString(Label))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 11))
				.ColorAndOpacity(FSlateColor(TextDim))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("click a row to inspect")))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				.ColorAndOpacity(FSlateColor(TextFaint))
			];
	};

	TSharedRef<SWidget> LeftPanel =
		SNew(SBorder)
	.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.BorderBackgroundColor(PanelBg)
		.Padding(FMargin(8.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 6.0f))[
				MakeSectionLabel(TEXT("OPERATIONS"))
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)[
				SAssignNew(OperationList, SListView<TSharedPtr<FCosmArchOpItem>>)
				.ListItemsSource(&OperationItems)
				.ItemHeight(30.0f)
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &SCosmArchWindow::OnGenerateOperationRow)
				.OnSelectionChanged(this, &SCosmArchWindow::OnOperationSelectionChanged)
			]
		];

	TSharedRef<SWidget> RightPanel =
		SNew(SBorder)
	.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.BorderBackgroundColor(PanelBg)
		.Padding(FMargin(8.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 6.0f))[
				MakeSectionLabel(TEXT("EXECUTION STACK / CALL TREE"))
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)[
				SAssignNew(SpanList, SListView<TSharedPtr<FCosmArchSpanItem>>)
				.ListItemsSource(&SpanItems)
				.ItemHeight(24.0f)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &SCosmArchWindow::OnGenerateSpanRow)
			]
		];

	return SNew(SConstraintCanvas)
		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(0.0f, 0.0f, 0.38f, 1.0f))
		.Offset(FMargin(0.0f, 0.0f, 3.0f, 0.0f))
		[
			LeftPanel
		]
		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(0.38f, 0.0f, 1.0f, 1.0f))
		.Offset(FMargin(3.0f, 0.0f, 0.0f, 0.0f))
		[
			RightPanel
		];
}

TSharedRef<SWidget> SCosmArchWindow::BuildGraphPage()
{
	return SNew(SBorder)
	.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.BorderBackgroundColor(PanelBg)
		.Padding(FMargin(8.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f))[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("LIVE CALL GRAPH")))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
					.ColorAndOpacity(FSlateColor(TextDim))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("selected operation   |   cyan = active path")))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
					.ColorAndOpacity(FSlateColor(TextFaint))
				]
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)[
				SAssignNew(GraphWidget, SCosmArchGraph)
			]
		];
}

TSharedRef<SWidget> SCosmArchWindow::BuildStructurePage()
{
	return SNew(SBorder)
	.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.BorderBackgroundColor(PanelBg)
		.Padding(FMargin(8.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f))[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("REFLECTION STRUCTURE")))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
					.ColorAndOpacity(FSlateColor(TextDim))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("all UClass types in /Script/Cosm*   |   refreshes every 2 s")))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
					.ColorAndOpacity(FSlateColor(TextFaint))
				]
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)[
				SAssignNew(StructureList, SListView<TSharedPtr<FCosmArchStructRow>>)
				.ListItemsSource(&StructureItems)
				.ItemHeight(23.0f)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &SCosmArchWindow::OnGenerateStructRow)
			]
		];
}

TSharedRef<SWidget> SCosmArchWindow::MakeTabButton(
	const FString& Label,
	EPage Page,
	const FLinearColor& Accent)
{
	return SNew(SButton)
		.IsFocusable(false)
		.ContentPadding(FMargin(14.0f, 6.0f))
		.ButtonColorAndOpacity_Lambda([this, Page, Accent]()
		{
			return ActivePage == Page
				? FSlateColor(Accent * 0.42f)
				: FSlateColor(FLinearColor(0.025f, 0.050f, 0.080f, 0.98f));
		})
		.OnClicked_Lambda([this, Page]()
		{
			ActivePage = Page;
			RefreshSnapshot(true);
			return FReply::Handled();
		})
		[
			SNew(STextBlock)
			.Text(FText::FromString(Label))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
			.ColorAndOpacity_Lambda([this, Page, Accent]()
			{
				return FSlateColor(ActivePage == Page
					? FLinearColor::White : TextDim);
			})
		];
}

TSharedRef<SWidget> SCosmArchWindow::MakeToolButton(
	const FString& Label,
	TFunction<void()> OnClick,
	TFunction<FLinearColor()> Color)
{
	return SNew(SButton)
		.IsFocusable(false)
		.ContentPadding(FMargin(9.0f, 5.0f))
		.ButtonColorAndOpacity_Lambda([Color]()
		{
			return FSlateColor(Color
				? Color()
				: FLinearColor(0.030f, 0.080f, 0.130f, 0.98f));
		})
		.OnClicked_Lambda([OnClick]()
		{
			OnClick();
			return FReply::Handled();
		})
		[
			SNew(STextBlock)
			.Text(FText::FromString(Label))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
			.ColorAndOpacity(FSlateColor(TextMain))
		];
}

TSharedRef<ITableRow> SCosmArchWindow::OnGenerateOperationRow(
	TSharedPtr<FCosmArchOpItem> Item,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	if (!Item.IsValid())
	{
		return SNew(STableRow<TSharedPtr<FCosmArchOpItem>>, OwnerTable);
	}

	const FCosmArchOperationSummary& Op = Item->Summary;
	const FLinearColor CatColor = CategoryColor(Op.Category);
	const FString Duration = Op.bActive
		? TEXT("running")
		: FormatMs(Op.GetDurationMs());

	return SNew(STableRow<TSharedPtr<FCosmArchOpItem>>, OwnerTable)
		.Padding(FMargin(2.0f, 1.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f))
			[
				SNew(SBox)
				.WidthOverride(3.0f)
				.HeightOverride(16.0f)
				[
					SNew(SBorder)
	.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
					.BorderBackgroundColor(CatColor)
					.Padding(0.0f)
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[
					SNew(STextBlock)
					.Text(FText::FromString(Shorten(Op.Name.ToString(), 42)))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 10))
					.ColorAndOpacity(FSlateColor(Op.bActive
						? AccentGreen : TextMain))
				]
				+ SVerticalBox::Slot().AutoHeight()[
					SNew(STextBlock)
					.Text(FText::FromString(FString::Printf(
						TEXT("%s  |  %d spans%s"),
						*Op.Category.ToString(), Op.SpanCount,
						Op.bTruncated ? TEXT("  |  TRUNCATED") : TEXT(""))))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
					.ColorAndOpacity(FSlateColor(TextFaint))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Duration))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
				.ColorAndOpacity(FSlateColor(Op.bActive ? AccentGreen : TextDim))
			]
		];
}

TSharedRef<ITableRow> SCosmArchWindow::OnGenerateSpanRow(
	TSharedPtr<FCosmArchSpanItem> Item,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	if (!Item.IsValid())
	{
		return SNew(STableRow<TSharedPtr<FCosmArchSpanItem>>, OwnerTable);
	}

	const FCosmArchSpan& Span = Item->Span;
	const FLinearColor CatColor = CategoryColor(Span.Category);
	const FString Duration = Span.bEvent
		? TEXT("event")
		: FormatMs(Span.GetDurationMs());

	return SNew(STableRow<TSharedPtr<FCosmArchSpanItem>>, OwnerTable)
		.Padding(FMargin(2.0f, 0.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(static_cast<float>(Span.Depth * 13 + 4))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.0f, 0.0f, 5.0f, 0.0f))
			[
				SNew(SBox)
				.WidthOverride(3.0f)
				.HeightOverride(13.0f)
				[
					SNew(SBorder)
	.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
					.BorderBackgroundColor(CatColor)
					.Padding(0.0f)
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(FString::Printf(
					TEXT("%s%s"),
					Span.bEvent ? TEXT("* ") : TEXT(""),
					*Shorten(Span.Name.ToString(), 70))))
				.ToolTipText(FText::FromString(FString::Printf(
					TEXT("%s\n%s:%d\n%s  |  %.3f ms"),
					*Span.Name.ToString(),
					Span.File.IsEmpty() ? TEXT("?") : *Span.File,
					Span.Line,
					*Span.Category.ToString(),
					Span.GetDurationMs())))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
				.ColorAndOpacity(FSlateColor(Span.bActive
					? FLinearColor(0.65f, 1.0f, 0.78f, 1.0f)
					: (Span.bEvent ? TextDim : TextMain)))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Duration))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				.ColorAndOpacity(FSlateColor(Span.bActive
					? AccentGreen : TextFaint))
			]
		];
}

TSharedRef<ITableRow> SCosmArchWindow::OnGenerateStructRow(
	TSharedPtr<FCosmArchStructRow> Item,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	if (!Item.IsValid())
	{
		return SNew(STableRow<TSharedPtr<FCosmArchStructRow>>, OwnerTable);
	}

	const FCosmArchStructRow& Row = *Item;
	return SNew(STableRow<TSharedPtr<FCosmArchStructRow>>, OwnerTable)
		.Padding(FMargin(2.0f, 0.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(static_cast<float>(Row.Depth * 16))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Row.Label))
				.Font(FCoreStyle::GetDefaultFontStyle(
					Row.bHeader ? TEXT("Bold") : TEXT("Regular"),
					Row.bHeader ? 9 : 8))
				.ColorAndOpacity(FSlateColor(Row.Color))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Row.Detail))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 7))
				.ColorAndOpacity(FSlateColor(TextFaint))
			]
		];
}

void SCosmArchWindow::OnOperationSelectionChanged(
	TSharedPtr<FCosmArchOpItem> Item,
	ESelectInfo::Type SelectInfo)
{
	if (!Item.IsValid() || SelectInfo == ESelectInfo::Direct)
	{
		return;
	}
	if (SelectedOperationId == Item->Summary.Id)
	{
		return;
	}
	SelectedOperationId = Item->Summary.Id;
	bFollowNewest = false;
	RebuildSpanItems();
}

void SCosmArchWindow::Tick(
	const FGeometry& AllottedGeometry,
	const double InCurrentTime,
	const float InDeltaTime)
{
	(void)AllottedGeometry;
	(void)InDeltaTime;

	if (!IsShown())
	{
		return;
	}

	if (LastRefreshSec < 0.0 || InCurrentTime - LastRefreshSec >= 0.20)
	{
		LastRefreshSec = InCurrentTime;
		RefreshSnapshot(false);
	}

	if (ActivePage == EPage::Structure
		&& (LastStructureSec < 0.0 || InCurrentTime - LastStructureSec >= 2.0))
	{
		LastStructureSec = InCurrentTime;
		RebuildStructureItems();
	}
}

FReply SCosmArchWindow::OnKeyDown(
	const FGeometry& InGeometry,
	const FKeyEvent& InKeyEvent)
{
	(void)InGeometry;

	const FKey Key = InKeyEvent.GetKey();
	if (Key == EKeys::F10 || Key == EKeys::Escape)
	{
		Hide();
		return FReply::Handled();
	}
	if (Key == EKeys::One)
	{
		SetPageByIndex(0);
		return FReply::Handled();
	}
	if (Key == EKeys::Two)
	{
		SetPageByIndex(1);
		return FReply::Handled();
	}
	if (Key == EKeys::Three)
	{
		SetPageByIndex(2);
		return FReply::Handled();
	}

	return SCompoundWidget::OnKeyDown(InGeometry, InKeyEvent);
}

void SCosmArchWindow::RefreshSnapshot(bool bForce)
{
	(void)bForce;
	CosmArchTrace::GetSnapshot(Snapshot);

	RebuildOperationItems();
	RebuildSpanItems();

	if (GraphWidget.IsValid())
	{
		TArray<FCosmArchNodeInfo> GraphNodes;
		TArray<FCosmArchEdge> GraphEdges;
		BuildSelectedGraph(GraphNodes, GraphEdges);
		static const TArray<FName> EmptyPath;
		GraphWidget->SetGraph(
			GraphNodes,
			GraphEdges,
			bShowActivePath ? Snapshot.ActivePath : EmptyPath);
	}

	if (ActivePage == EPage::Structure && StructureItems.Num() == 0)
	{
		RebuildStructureItems();
	}
}

void SCosmArchWindow::RebuildOperationItems()
{
	const uint64 PreviousSelection = SelectedOperationId;
	OperationItems.Reset();

	for (const FCosmArchOperationSummary& Op : Snapshot.Operations)
	{
		TSharedPtr<FCosmArchOpItem> Item = MakeShared<FCosmArchOpItem>();
		Item->Summary = Op;
		OperationItems.Add(Item);
	}

	if (OperationItems.Num() > 0)
	{
		bool bFound = false;
		if (bFollowNewest)
		{
			// Follow the most recent informative operation. Score categories so
			// an auto-transfer operation (13 spans) is not displaced by a tiny
			// planner wrapper (3 spans) that happened afterwards.
			int32 BestScore = -1;
			SelectedOperationId = OperationItems[0]->Summary.Id;
			for (const TSharedPtr<FCosmArchOpItem>& Item : OperationItems)
			{
				const FCosmArchOperationSummary& Op = Item->Summary;
				int32 Score = 1;
				if (Op.Category == FName(TEXT("AutoTransfer"))) Score = 50;
				else if (Op.Category == FName(TEXT("Node"))) Score = 40;
				else if (Op.Category == FName(TEXT("VAB"))) Score = 35;
				else if (Op.Category == FName(TEXT("Map"))) Score = 30;
				else if (Op.Category == FName(TEXT("Input"))) Score = 20;
				else if (Op.Category == FName(TEXT("Mission"))) Score = 15;
				else if (Op.Category == FName(TEXT("Surface"))) Score = 10;
				Score += FMath::Min(Op.SpanCount, 20);
				if (Score > BestScore && Op.SpanCount >= 2)
				{
					BestScore = Score;
					SelectedOperationId = Op.Id;
				}
			}
			bFound = true;
		}
		if (!bFound && PreviousSelection != 0)
		{
			for (const TSharedPtr<FCosmArchOpItem>& Item : OperationItems)
			{
				if (Item->Summary.Id == PreviousSelection)
				{
					bFound = true;
					break;
				}
			}
		}
		if (!bFound)
		{
			SelectedOperationId = OperationItems[0]->Summary.Id;
			for (const TSharedPtr<FCosmArchOpItem>& Item : OperationItems)
			{
				if (Item->Summary.SpanCount > 1)
				{
					SelectedOperationId = Item->Summary.Id;
					break;
				}
			}
		}
	}
	else
	{
		SelectedOperationId = 0;
	}

	if (OperationList.IsValid())
	{
		OperationList->RequestListRefresh();
		for (const TSharedPtr<FCosmArchOpItem>& Item : OperationItems)
		{
			if (Item->Summary.Id == SelectedOperationId)
			{
				OperationList->SetSelection(Item, ESelectInfo::Direct);
				break;
			}
		}
	}
}

void SCosmArchWindow::RebuildSpanItems()
{
	SpanItems.Reset();
	if (SelectedOperationId != 0)
	{
		TArray<FCosmArchSpan> Spans;
		if (CosmArchTrace::GetOperationSpans(SelectedOperationId, Spans))
		{
			for (const FCosmArchSpan& Span : Spans)
			{
				TSharedPtr<FCosmArchSpanItem> Item = MakeShared<FCosmArchSpanItem>();
				Item->Span = Span;
				SpanItems.Add(Item);
			}
		}
	}

	if (SpanList.IsValid())
	{
		SpanList->RequestListRefresh();
	}
}

void SCosmArchWindow::BuildSelectedGraph(
	TArray<FCosmArchNodeInfo>& OutNodes,
	TArray<FCosmArchEdge>& OutEdges) const
{
	OutNodes.Reset();
	OutEdges.Reset();

	TMap<uint64, FName> IdToName;
	TMap<FName, int32> NodeIndex;
	for (const TSharedPtr<FCosmArchSpanItem>& Item : SpanItems)
	{
		if (!Item.IsValid())
		{
			continue;
		}
		const FCosmArchSpan& Span = Item->Span;
		IdToName.Add(Span.Id, Span.Name);

		int32* ExistingIndex = NodeIndex.Find(Span.Name);
		if (ExistingIndex)
		{
			FCosmArchNodeInfo& Node = OutNodes[*ExistingIndex];
			Node.Count++;
			Node.TotalMs += Span.GetDurationMs();
			Node.Depth = FMath::Min(Node.Depth, Span.Depth);
			Node.bActive = Node.bActive || Span.bActive;
		}
		else
		{
			FCosmArchNodeInfo Node;
			Node.Name = Span.Name;
			Node.Category = Span.Category;
			Node.Depth = Span.Depth;
			Node.Count = 1;
			Node.TotalMs = Span.GetDurationMs();
			Node.bActive = Span.bActive;
			NodeIndex.Add(Span.Name, OutNodes.Add(Node));
		}
	}

	for (const TSharedPtr<FCosmArchSpanItem>& Item : SpanItems)
	{
		if (!Item.IsValid() || Item->Span.ParentId == 0)
		{
			continue;
		}
		const FName* ParentName = IdToName.Find(Item->Span.ParentId);
		if (!ParentName)
		{
			continue;
		}

		bool bMerged = false;
		for (FCosmArchEdge& Edge : OutEdges)
		{
			if (Edge.From == *ParentName && Edge.To == Item->Span.Name)
			{
				Edge.Count++;
				Edge.TotalMs += Item->Span.GetDurationMs();
				Edge.MaxMs = FMath::Max(Edge.MaxMs, Item->Span.GetDurationMs());
				Edge.bActive = Edge.bActive || Item->Span.bActive;
				bMerged = true;
				break;
			}
		}
		if (!bMerged)
		{
			FCosmArchEdge Edge;
			Edge.From = *ParentName;
			Edge.To = Item->Span.Name;
			Edge.Category = Item->Span.Category;
			Edge.Count = 1;
			Edge.TotalMs = Item->Span.GetDurationMs();
			Edge.MaxMs = Edge.TotalMs;
			Edge.bActive = Item->Span.bActive;
			OutEdges.Add(Edge);
		}
	}
}

void SCosmArchWindow::RebuildStructureItems()
{
	StructureItems.Reset();

	TMap<FString, TArray<UClass*>> Modules;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Class = *It;
		if (!Class || !Class->GetPackage())
		{
			continue;
		}

		const FString Package = Class->GetPackage()->GetName();
		if (!Package.StartsWith(TEXT("/Script/Cosm")))
		{
			continue;
		}

		const FString ClassName = Class->GetName();
		if (ClassName.StartsWith(TEXT("SKEL_"))
			|| ClassName.StartsWith(TEXT("REINST_"))
			|| ClassName.StartsWith(TEXT("TRASH_"))
			|| ClassName.StartsWith(TEXT("PLACEHOLDER_")))
		{
			continue;
		}

		Modules.FindOrAdd(ModuleFromPackage(Package)).Add(Class);
	}

	TArray<FString> ModuleNames;
	Modules.GetKeys(ModuleNames);
	ModuleNames.Sort();

	for (const FString& ModuleName : ModuleNames)
	{
		TArray<UClass*>& Classes = Modules[ModuleName];
		Classes.Sort([](const UClass& A, const UClass& B)
		{
			return A.GetName() < B.GetName();
		});

		{
			TSharedPtr<FCosmArchStructRow> Header = MakeShared<FCosmArchStructRow>();
			Header->bHeader = true;
			Header->Depth = 0;
			Header->Label = FString::Printf(
				TEXT("%s   (%d classes)"), *ModuleName, Classes.Num());
			Header->Detail = TEXT("");
			Header->Color = AccentOrange;
			StructureItems.Add(Header);
		}

		for (UClass* Class : Classes)
		{
			int32 FunctionCount = 0;
			int32 ExecCount = 0;
			for (TFieldIterator<UFunction> FuncIt(Class); FuncIt; ++FuncIt)
			{
				FunctionCount++;
				if (FuncIt->HasAnyFunctionFlags(FUNC_Exec))
				{
					ExecCount++;
				}
			}

			const UClass* Super = Class->GetSuperClass();
			TSharedPtr<FCosmArchStructRow> Row = MakeShared<FCosmArchStructRow>();
			Row->bHeader = false;
			Row->Depth = 1;
			Row->Label = Class->GetName();
			Row->Detail = FString::Printf(
				TEXT(": %s   %d funcs%s"),
				Super ? *Super->GetName() : TEXT("None"),
				FunctionCount,
				ExecCount > 0
					? *FString::Printf(TEXT("   %d exec"), ExecCount)
					: TEXT(""));
			Row->Color = TextMain;
			StructureItems.Add(Row);
		}
	}

	if (StructureList.IsValid())
	{
		StructureList->RequestListRefresh();
	}
}

void SCosmArchWindow::Show()
{
	// Hit-test invisible host: only the right-hand panel (and its children) may
	// capture clicks; the rest of the viewport stays usable for flight, the F2
	// hub, visualization windows and the map. Matches IsCursorOverPanel().
	SetVisibility(EVisibility::SelfHitTestInvisible);
	// Do not steal keyboard focus from the game viewport: the debugger is
	// designed to stay open while the user triggers flight operations.
	UE_LOG(LogTemp, Display, TEXT("CosmArch: window Show visibility=%d"),
		GetVisibility() == EVisibility::Collapsed ? 0 : 1);
	{
		FVector2D VS(0.0, 0.0);
		if (GEngine && GEngine->GameViewport)
		{
			GEngine->GameViewport->GetViewportSize(VS);
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmArch: viewport=%.0fx%.0f scale=%.2f"),
			VS.X, VS.Y, FSlateApplication::Get().GetApplicationScale());
	}
	CosmArchTrace::SetFrozen(false);
	SetCaptureEnabled(true);
	LastRefreshSec = -1.0;
	LastStructureSec = -1.0;
	LastFocusAttemptSec = -1.0;
}

void SCosmArchWindow::Hide()
{
	SetVisibility(EVisibility::Collapsed);
	// Keep capture running so operations performed while the panel is closed
	// are available when it is reopened. PAUSE stops recording explicitly.
}

void SCosmArchWindow::Toggle()
{
	if (IsShown())
	{
		Hide();
	}
	else
	{
		Show();
	}
}

bool SCosmArchWindow::IsShown() const
{
	return GetVisibility() != EVisibility::Collapsed;
}

void SCosmArchWindow::SetCaptureEnabled(bool bEnabled)
{
	bCaptureEnabled = bEnabled;
	CosmArchTrace::SetEnabled(bEnabled);
}

void SCosmArchWindow::ClearTrace()
{
	CosmArchTrace::Clear();
	Snapshot = FCosmArchSnapshot();
	OperationItems.Reset();
	SpanItems.Reset();
	SelectedOperationId = 0;
	LastRefreshSec = -1.0;
	if (OperationList.IsValid())
	{
		OperationList->RequestListRefresh();
	}
	if (SpanList.IsValid())
	{
		SpanList->RequestListRefresh();
	}
	if (GraphWidget.IsValid())
	{
		GraphWidget->SetGraph(
			Snapshot.Nodes, Snapshot.Edges, Snapshot.ActivePath);
	}
}

void SCosmArchWindow::SetPageByIndex(int32 Index)
{
	ActivePage = static_cast<EPage>(FMath::Clamp(Index, 0, 2));
	UE_LOG(LogTemp, Display, TEXT("CosmArch: page -> %d switcher=%d"),
		Index, PageSwitcher.IsValid() ? 1 : 0);
	UpdatePageVisibility();
	RefreshSnapshot(true);
	if (ActivePage == EPage::Structure)
	{
		RebuildStructureItems();
	}
}

bool SCosmArchWindow::IsCursorOverPanel() const
{
	if (!IsShown() || !PanelWidget.IsValid())
	{
		return false;
	}
	const FVector2D CursorPos = FSlateApplication::Get().GetCursorPos();
	return PanelWidget->GetCachedGeometry().IsUnderLocation(CursorPos);
}

void SCosmArchWindow::UpdatePageVisibility()
{
	if (PageSwitcher.IsValid())
	{
		PageSwitcher->SetActiveWidgetIndex(static_cast<int32>(ActivePage));
	}
}

FLinearColor SCosmArchWindow::CategoryColor(FName Category)
{
	static const FLinearColor Palette[] = {
		FLinearColor(0.20f, 0.86f, 1.00f, 1.0f),
		FLinearColor(0.35f, 1.00f, 0.62f, 1.0f),
		FLinearColor(1.00f, 0.64f, 0.22f, 1.0f),
		FLinearColor(0.92f, 0.42f, 1.00f, 1.0f),
		FLinearColor(0.95f, 0.86f, 0.30f, 1.0f),
		FLinearColor(0.40f, 0.60f, 1.00f, 1.0f),
		FLinearColor(1.00f, 0.42f, 0.48f, 1.0f),
		FLinearColor(0.42f, 1.00f, 0.86f, 1.0f),
	};

	const uint32 Hash = GetTypeHash(Category);
	return Palette[Hash % UE_ARRAY_COUNT(Palette)];
}

FString SCosmArchWindow::Shorten(const FString& Text, int32 MaxChars)
{
	if (MaxChars <= 3 || Text.Len() <= MaxChars)
	{
		return Text;
	}
	return Text.Left(MaxChars - 3) + TEXT("...");
}
