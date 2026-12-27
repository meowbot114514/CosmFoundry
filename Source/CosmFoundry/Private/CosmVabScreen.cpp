#include "CosmVabScreen.h"

#include "CosmVabSubsystem.h"
#include "CosmCareerSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "CosmVabTypes.h"
#include "CosmVabGraph.h"
#include "CosmFairing.h"
#include "CosmPlayerController.h"
#include "CosmVesselTypes.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Reply.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	UCosmCareerSubsystem* FlightProgram(const UCosmVabSubsystem* Vab)
	{
		auto* World = Vab ? Vab->GetWorld() : nullptr;
		auto* Instance = World ? World->GetGameInstance() : nullptr;
		auto* Program = Instance ? Instance->GetSubsystem<UCosmCareerSubsystem>() : nullptr;
		return Program && Program->IsEnabled() ? Program : nullptr;
	}

	const FLinearColor PanelBg(0.018f, 0.045f, 0.080f, 0.94f);
	const FLinearColor PanelBorder(0.10f, 0.28f, 0.45f, 0.85f);
	const FLinearColor TextMain(0.82f, 0.91f, 1.0f, 1.0f);
	const FLinearColor TextDim(0.55f, 0.68f, 0.82f, 1.0f);
	const FLinearColor Accent(1.0f, 0.62f, 0.18f, 1.0f);
}

FCosmVabReleaseDragDropOp::FCosmVabReleaseDragDropOp(
	UCosmVabSubsystem* InVab, int32 InPartIndex, const FString& InLabel)
	: Vab(InVab), PartIndex(InPartIndex), Label(InLabel)
{
}

TSharedPtr<SWidget> FCosmVabReleaseDragDropOp::GetDefaultDecorator() const
{
	return SNew(SBorder)
		.BorderBackgroundColor(FLinearColor(0.42f, 0.24f, 0.04f, 0.94f))
		.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.Padding(FMargin(7.0f, 3.0f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(Label))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
			.ColorAndOpacity(FSlateColor(FLinearColor::White))
		];
}

void SCosmVabScreen::Construct(const FArguments& InArgs)
{
	Vab = InArgs._Subsystem;

	ChildSlot
	[
		SNew(SOverlay)

		// Left: catalog.
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Fill)
		.Padding(FMargin(8.0f, 58.0f, 0.0f, 8.0f))
		[
			SNew(SBox)
			.WidthOverride(360.0f)
			[
				BuildCatalogPanel()
			]
		]

		// Right: inspector.
		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Fill)
		.Padding(FMargin(0.0f, 58.0f, 8.0f, 8.0f))
		[
			SNew(SBox)
			.WidthOverride(380.0f)
			[
				BuildInspectorPanel()
			]
		]

		// Top: toolbar.
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Top)
		.Padding(FMargin(8.0f, 8.0f, 8.0f, 0.0f))
		[
			BuildTopBar()
		]

		// The industrial program is optional in legacy careers and absent in sandbox.
		+ SOverlay::Slot()
		.HAlign(HAlign_Center).VAlign(VAlign_Top)
		.Padding(FMargin(0.f, 100.f, 0.f, 0.f))
		[
			SNew(SBorder)
			.Visibility_Lambda([this]()
			{
				const auto* Program = FlightProgram(Vab);
				return Program && Program->HasIndustrialLaunch() ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.BorderBackgroundColor(PanelBg)
			.Padding(6.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
					.ColorAndOpacity(TextMain)
					.Text_Lambda([this]()
					{
						const auto* Program = FlightProgram(Vab);
						if (!Program || !Program->HasIndustrialLaunch()) { return FText::GetEmpty(); }
						const FName Destination = Program->GetState().Destination;
						return FText::FromString(FString::Printf(TEXT("%s   /   %s\n%s"),
							Destination.IsNone() ? TEXT("LOCAL") : *Destination.ToString(),
							*Vab->IndustrialBill(), *Program->GetIndustrialSummary()));
					})
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(1.f)
					[
						MakeButton(TEXT("DESTINATION"), [this]()
						{
							if (auto* Program = FlightProgram(Vab)) { Program->CycleDestination(); }
						}, FLinearColor(.06f,.18f,.26f), 9)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(1.f)
					[
						MakeButton(TEXT("SET / UPDATE"), [this]()
						{
							if (Vab) { Vab->FundIndustrialProject(); }
						}, FLinearColor(.12f,.30f,.22f), 9)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(1.f)
					[
						MakeButton(TEXT("RESTORE"), [this]()
						{
							if (Vab) { Vab->RestoreIndustrialProject(); }
						}, FLinearColor(.06f,.18f,.26f), 9)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(1.f)
					[
						MakeButton(TEXT("WAIT / STOP"), [this]()
						{
							if (auto* Program = FlightProgram(Vab))
							{
								FString Error;
								if (Program->IsIndustrialWaiting()) { Program->StopIndustrialWait(); }
								else if (!Program->WaitForIndustry(Error)) { Vab->Notify(Error, true); }
							}
						}, FLinearColor(.06f,.18f,.26f), 9)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(1.f)
					[
						MakeButton(TEXT("Q  SUPPLY"), [this]()
						{
							if (auto* Controller = Vab ? Cast<ACosmPlayerController>(Vab->GetWorld()->GetFirstPlayerController()) : nullptr)
							{
								Controller->OpenColonyScreen();
							}
						}, FLinearColor(.06f,.18f,.26f), 9)
					]
				]
			]
		]

		// Only project the cached markers on camera movement. Rebuilding the
		// geometry or evaluating a flow inside Slate would scale with part count.
		+ SOverlay::Slot()
		.HAlign(HAlign_Center).VAlign(VAlign_Top)
		.Padding(FMargin(372.0f, 59.0f, 392.0f, 0.0f))
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.BorderBackgroundColor(PanelBg)
			.Padding(FMargin(10.0f, 5.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					MakeButton(TEXT("AERO LAB"), [this]() { if (Vab) { Vab->OpenAeroLab(); } },
						FLinearColor(0.025f, 0.32f, 0.37f), 9)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0,0,0)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]() { return bAeroMarkers ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bAeroMarkers = State == ECheckBoxState::Checked; })
					[
						MakeLabel(TEXT("  CM / CP"), 9, true, TextMain)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0, 0, 0)
				[
					MakeLabelLambda([this]()
					{
						if (!Vab || Vab->GetConnectedPartCount() == 0) { return FString(TEXT("No connected parts")); }
						const FCosmStaticStability& A = Vab->GetAeroPreview();
						const FString Pressure = A.bHasPressure
							? FString::Printf(TEXT("%+.2f m"), A.PressureM.Z) : FString(TEXT("--"));
						FString State = TEXT("Reference only");
						if (A.bRocket && A.bHasPressure)
						{
							const TCHAR* Rating = A.Margin < 0 ? TEXT("Unstable") : A.Margin < 0.5 ? TEXT("Low margin")
								: A.Margin <= 2.0 ? TEXT("Stable") : TEXT("High margin");
							State = FString::Printf(TEXT("%+.2f D   %s"), A.Margin, Rating);
						}
						return FString::Printf(TEXT("Full tanks    M 0.30    +/-2 deg    %s\nCM z %+.2f m    CP z %s"),
							*State, A.CenterM.Z, *Pressure);
					}, 9, false, TextMain)
				]
			]
		]

		// Bottom: stage strip.
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(372.0f, 0.0f, 392.0f, 8.0f))
		[
			BuildStageStrip()
		]

		// Centre: interaction HUD above the stage strip.
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(372.0f, 0.0f, 392.0f, 206.0f))
		[
			BuildViewportHud()
		]

		// Centre: launch countdown.
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			BuildLaunchOverlay()
		]

		// Modal: in-game fairing petal designer (click a fairing part to open).
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			BuildFairingDesigner()
		]
	];
}

int32 SCosmVabScreen::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip,
	FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const
{
	if (Vab && bAeroMarkers && !Vab->IsLaunching())
	{
		for (const bool bPressure : {false, true})
		{
			FVector2D XY;
			if (!Vab->ProjectAeroMarker(bPressure, XY)) { continue; }
			XY *= FVector2D(Geo.GetLocalSize());
			const FLinearColor Color = bPressure ? FLinearColor(0.18f, 0.88f, 1.0f) : FLinearColor(1.0f, 0.75f, 0.15f);
			const int32 Segments = bPressure ? 4 : 24;
			TArray<FVector2D> Points;
			for (int32 I = 0; I <= Segments; ++I)
			{
				const double T = 2.0 * UE_DOUBLE_PI * I / Segments;
				Points.Add(XY + (bPressure ? 12.0 : 7.0) * FVector2D(FMath::Cos(T), FMath::Sin(T)));
			}
			const double Offset = bPressure ? 1.0 : -1.0;
			Points.Add(XY + FVector2D(36 * Offset, 0));
			FSlateDrawElement::MakeLines(Out, ++Layer, Geo.ToPaintGeometry(), Points, ESlateDrawEffect::None, FLinearColor::Black, true, 4);
			FSlateDrawElement::MakeLines(Out, ++Layer, Geo.ToPaintGeometry(), Points, ESlateDrawEffect::None, Color, true, 2);
			const FVector2D At = XY + FVector2D(bPressure ? 39 : -61, -8);
			FSlateDrawElement::MakeBox(Out, ++Layer, Geo.ToPaintGeometry(FVector2D(25, 16), FSlateLayoutTransform(At)),
				FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, PanelBg);
			FSlateDrawElement::MakeText(Out, ++Layer, Geo.ToPaintGeometry(FVector2D(25, 16),
				FSlateLayoutTransform(At + FVector2D(3, 0))), bPressure ? TEXT("CP") : TEXT("CM"),
				FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9), ESlateDrawEffect::None, Color);
		}
	}
	return SCompoundWidget::OnPaint(Args, Geo, Clip, Out, Layer, Style, bEnabled);
}

TSharedRef<SWidget> SCosmVabScreen::MakeButton(
	const FString& Label, TFunction<void()> OnClick,
	const FLinearColor& Color, int32 FontSize)
{
	return SNew(SButton)
		.ButtonColorAndOpacity(FSlateColor(Color))
		.ContentPadding(FMargin(8.0f, 5.0f))
		.OnClicked_Lambda([OnClick]()
		{
			OnClick();
			return FReply::Handled();
		})
		[
			SNew(STextBlock)
			.Text(FText::FromString(Label))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), FontSize))
			.ColorAndOpacity(FSlateColor(FLinearColor::White))
		];
}

TSharedRef<SWidget> SCosmVabScreen::MakeCategoryButton(
	const FString& Label, int32 Category)
{
	return SNew(SButton)
		.ButtonColorAndOpacity(TAttribute<FSlateColor>::CreateLambda(
			[this, Category]()
			{
				return FSlateColor(Vab && Vab->GetCategoryFilter() == Category
					? FLinearColor(0.08f, 0.38f, 0.62f, 1.0f)
					: FLinearColor(0.04f, 0.11f, 0.18f, 0.95f));
			}))
		.ContentPadding(FMargin(2.0f, 3.0f))
		.OnClicked_Lambda([this, Category]()
		{
			if (Vab)
			{
				Vab->SetCategoryFilter(Category);
			}
			return FReply::Handled();
		})
		[
			SNew(STextBlock)
			.Text(FText::FromString(Label))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
			.ColorAndOpacity(FSlateColor(TextMain))
		];
}

TSharedRef<SWidget> SCosmVabScreen::MakeLabel(
	const FString& Text, int32 FontSize, bool bBold, const FLinearColor& Color)
{
	return SNew(STextBlock)
		.Text(FText::FromString(Text))
		.Font(FCoreStyle::GetDefaultFontStyle(
			bBold ? TEXT("Bold") : TEXT("Regular"), FontSize))
		.ColorAndOpacity(FSlateColor(Color));
}

TSharedRef<SWidget> SCosmVabScreen::MakeLabelLambda(
	TFunction<FString()> Text, int32 FontSize, bool bBold, const FLinearColor& Color)
{
	return SNew(STextBlock)
		.Text(TAttribute<FText>::CreateLambda([Text]()
		{
			return FText::FromString(Text());
		}))
		.Font(FCoreStyle::GetDefaultFontStyle(
			bBold ? TEXT("Bold") : TEXT("Regular"), FontSize))
		.ColorAndOpacity(FSlateColor(Color))
		.AutoWrapText(true);
}

TSharedRef<SWidget> SCosmVabScreen::MakeSep()
{
	return SNew(SBox)
		.HeightOverride(1.0f)
		.Padding(FMargin(0.0f, 5.0f))
		[
			SNew(SBorder)
			.BorderBackgroundColor(FLinearColor(0.10f, 0.28f, 0.45f, 0.55f))
			.Padding(0.0f)
		];
}

TSharedRef<SWidget> SCosmVabScreen::MakePartRow(UPartDefinition* Part)
{	if (!Part)
	{
		return SNew(SBox);
	}
	return SNew(SButton)
		.Visibility(TAttribute<EVisibility>::CreateLambda([this, Part]()
		{
			return Vab && Vab->IsCatalogPartVisible(Part)
				? EVisibility::Visible : EVisibility::Collapsed;
		}))
		.ButtonColorAndOpacity(TAttribute<FSlateColor>::CreateLambda(
			[this, Part]()
			{
				return FSlateColor(Vab && Vab->GetPendingPartId() == Part->PartId
					? FLinearColor(0.10f, 0.38f, 0.58f, 1.0f)
					: FLinearColor(0.035f, 0.085f, 0.145f, 0.92f));
			}))
		.ContentPadding(FMargin(7.0f, 4.0f))
		.OnPressed_Lambda([this, Part]()
		{
			if (Vab)
			{
				Vab->NotifyCatalogPressed(Part->PartId);
			}
		})
		.OnClicked_Lambda([this, Part]()
		{
			if (Vab && !Vab->ConsumeCatalogClick())
			{
				Vab->SetPendingPart(Part->PartId);
			}
			return FReply::Handled();
		})
		.ToolTipText(FText::FromString(FString::Printf(
			TEXT("%s\n%s\nDry %.2f t  Fuel %.0f kg  Thrust %.0f kN  Isp %.0f s\nSize %.2f x %.2f x %.2f m"),
			*Part->DisplayName.ToString(), *Part->PartId.ToString(),
			Part->Physics.DryMassKg / 1000.0, Part->Tank.CapacityKg,
			Part->Engine.MaxThrustN / 1000.0, Part->Engine.IspSec,
			Part->Physics.SizeM.X, Part->Physics.SizeM.Y, Part->Physics.SizeM.Z)))
		[
			SNew(STextBlock)
			.Text(TAttribute<FText>::CreateLambda([this, Part]()
			{
				return FText::FromString(Vab ? Vab->GetPartLine(Part) : FString());
			}))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
			.ColorAndOpacity(FSlateColor(TextMain))
		];
}

TSharedRef<SWidget> SCosmVabScreen::MakeTransformField(
	const FString& Label, ECosmVabTransformField Field)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(1.0f, 0.0f)
		[
			MakeLabel(Label, 8, true, TextDim)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			SNew(SEditableTextBox)
			.Text_Lambda([this, Field]()
			{
				return FText::FromString(
					Vab ? Vab->GetTransformFieldText(Field) : FString(TEXT("-")));
			})
			.OnTextCommitted_Lambda([this, Field](
				const FText& Text, ETextCommit::Type CommitType)
			{
				if (!Vab || CommitType == ETextCommit::OnCleared)
				{
					return;
				}
				const FString Raw = Text.ToString().TrimStartAndEnd();
				double Value = 0.0;
				if (!Raw.IsEmpty() && LexTryParseString(Value, *Raw))
				{
					Vab->SetSelectedTransformField(Field, Value);
				}
				else
				{
					Vab->Notify(TEXT("Transform field expects a finite number."), true);
				}
			})
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
		];
}

TSharedRef<SWidget> SCosmVabScreen::MakeSiteButton(int32 Index)
{
	return SNew(SButton)
		.ButtonColorAndOpacity(TAttribute<FSlateColor>::CreateLambda(
			[this, Index]()
			{
				return FSlateColor(Vab && Vab->GetSelectedSite() == Index
					? FLinearColor(0.30f, 0.17f, 0.02f, 1.0f)
					: FLinearColor(0.035f, 0.085f, 0.145f, 0.92f));
			}))
		.ContentPadding(FMargin(5.0f, 4.0f))
		.OnClicked_Lambda([this, Index]()
		{
			if (Vab)
			{
				Vab->SetLaunchSite(Index);
			}
			return FReply::Handled();
		})
		[
			MakeLabelLambda([this, Index]()
			{
				return Vab ? Vab->GetSiteSummary(Index) : FString();
			}, 7, false, TextMain)
		];
}

TSharedRef<SWidget> SCosmVabScreen::MakeReleaseChip(int32 Slot)
{
	return SNew(SButton)
		.AllowDragDrop(true)
		.Visibility(TAttribute<EVisibility>::CreateLambda([this, Slot]()
		{
			return Vab && Vab->GetReleaseEvents().IsValidIndex(Slot)
				? EVisibility::Visible : EVisibility::Collapsed;
		}))
		.ButtonColorAndOpacity(TAttribute<FSlateColor>::CreateLambda(
			[this, Slot]()
			{
				if (!Vab || !Vab->GetReleaseEvents().IsValidIndex(Slot))
				{
					return FSlateColor(FLinearColor(0.04f, 0.10f, 0.17f, 0.95f));
				}
				const ECosmVabReleaseType Type =
					Vab->GetReleaseEvents()[Slot].Type;
				switch (Type)
				{
				case ECosmVabReleaseType::Fairing:
					return FSlateColor(FLinearColor(0.30f, 0.18f, 0.04f, 0.96f));
				case ECosmVabReleaseType::Parachute:
					return FSlateColor(FLinearColor(0.06f, 0.30f, 0.16f, 0.96f));
				case ECosmVabReleaseType::Decoupler:
				default:
					return FSlateColor(FLinearColor(0.20f, 0.12f, 0.34f, 0.96f));
				}
			}))
		.ContentPadding(FMargin(5.0f, 3.0f))
		.ToolTipText(FText::FromString(
			TEXT("Drag sideways to change when this item fires.\n"
				"Decouplers also move their whole stack group to the new stage.")))
		.OnClicked_Lambda([this, Slot]()
		{
			if (Vab && Vab->GetReleaseEvents().IsValidIndex(Slot))
			{
				Vab->SetSelectedIndex(
					Vab->GetReleaseEvents()[Slot].PartIndex);
			}
			return FReply::Handled();
		})
		.OnSlateButtonDragDetected_Lambda(
			[this, Slot](const FGeometry&, const FPointerEvent&) -> FReply
			{
				if (!Vab || !Vab->GetReleaseEvents().IsValidIndex(Slot))
				{
					return FReply::Unhandled();
				}
				const FCosmVabReleaseEvent& Event =
					Vab->GetReleaseEvents()[Slot];
				return FReply::Handled().BeginDragDrop(
					MakeShared<FCosmVabReleaseDragDropOp>(
						Vab, Event.PartIndex, Event.Label));
			})
		.OnSlateButtonDragOver_Lambda(
			[](const FGeometry&, const FDragDropEvent&) -> FReply
			{
				return FReply::Handled();
			})
		.OnSlateButtonDrop_Lambda(
			[this, Slot](const FGeometry&, const FDragDropEvent& Event) -> FReply
			{
				const TSharedPtr<FCosmVabReleaseDragDropOp> Op =
					Event.GetOperationAs<FCosmVabReleaseDragDropOp>();
				if (Op.IsValid() && Vab)
				{
					Vab->MoveReleaseToIndex(Op->PartIndex, Slot);
					return FReply::Handled();
				}
				return FReply::Unhandled();
			})
		[
			MakeLabelLambda([this, Slot]()
			{
				if (!Vab || !Vab->GetReleaseEvents().IsValidIndex(Slot))
				{
					return FString();
				}
				const FCosmVabReleaseEvent& Event =
					Vab->GetReleaseEvents()[Slot];
				return FString::Printf(TEXT("%d %s  S%d"),
					Event.Order,
					*CosmVabGraph::GetReleaseTypeLabel(Event.Type),
					Event.Stage);
			}, 8, true, FLinearColor(0.88f, 0.94f, 1.0f, 1.0f))
		];
}

TSharedRef<SWidget> SCosmVabScreen::BuildCatalogPanel()
{
	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 5))
	[
		MakeLabel(TEXT("PART CATALOG"), 15, true, FLinearColor(0.55f, 0.85f, 1.0f))
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 5))
	[
		SNew(SEditableTextBox)
		.HintText(FText::FromString(TEXT("Search parts...")))
		.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
		.OnTextChanged_Lambda([this](const FText& Text)
		{
			if (Vab)
			{
				Vab->SetFilterText(Text.ToString());
			}
		})
	];

	TSharedRef<SUniformGridPanel> Categories = SNew(SUniformGridPanel)
		.SlotPadding(FMargin(1.0f));
	const FString Labels[8] = {
		TEXT("ALL"), TEXT("STR"), TEXT("ENG"), TEXT("TANK"),
		TEXT("POD"), TEXT("UTL"), TEXT("SCI"), TEXT("WING")
	};
	for (int32 I = 0; I < 8; ++I)
	{
		Categories->AddSlot(I % 4, I / 4)
		[
			MakeCategoryButton(Labels[I], I)
		];
	}
	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 5))
	[
		Categories
	];

	TSharedRef<SScrollBox> Scroll = SNew(SScrollBox);
	if (Vab)
	{
		for (UPartDefinition* Part : Vab->GetCatalog())
		{
			Scroll->AddSlot()
			.Padding(FMargin(0.0f, 1.0f))
			[
				MakePartRow(Part)
			];
		}
	}
	Box->AddSlot().FillHeight(1.0f)
	[
		Scroll
	];

	return SNew(SBorder)
		.BorderBackgroundColor(PanelBorder)
		.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.Padding(1.0f)
		[
			SNew(SBorder)
			.BorderBackgroundColor(PanelBg)
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.Padding(9.0f)
			[
				Box
			]
		];
}

TSharedRef<SWidget> SCosmVabScreen::BuildInspectorPanel()
{
	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 5))
	[
		MakeLabel(TEXT("INSPECTOR"), 15, true, FLinearColor(0.55f, 0.85f, 1.0f))
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 6))
	[
		MakeLabelLambda([this]()
		{
			return Vab ? Vab->GetSelectedText() : FString();
		}, 10, false, TextMain)
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 3))
	[
		MakeLabel(TEXT("Drag a placed part to move it with the mouse. Axis handles constrain the move; release near a node to attach."),
			8, false, TextDim)
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 4))
	[
		SNew(SBox)
		.Visibility_Lambda([this]()
		{
			return Vab && Vab->IsSelectedFairing()
				? EVisibility::Visible : EVisibility::Collapsed;
		})
		[
			MakeButton(TEXT("FAIRING DESIGN  /  PETALS"), [this]()
			{
				if (Vab) { Vab->OpenFairingDesignerForSelected(); }
			}, FLinearColor(0.30f, 0.17f, 0.02f, 1.0f), 10)
		]
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 6, 0, 3))
	[
		MakeLabel(TEXT("TRANSFORM  (craft local cm / deg)"), 11, true, FLinearColor(0.55f, 0.85f, 1.0f))
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 2))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[ MakeTransformField(TEXT("X"), ECosmVabTransformField::LocationX) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[ MakeTransformField(TEXT("Y"), ECosmVabTransformField::LocationY) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[ MakeTransformField(TEXT("Z"), ECosmVabTransformField::LocationZ) ]
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 2))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[ MakeTransformField(TEXT("P"), ECosmVabTransformField::Pitch) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[ MakeTransformField(TEXT("Y"), ECosmVabTransformField::Yaw) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[ MakeTransformField(TEXT("R"), ECosmVabTransformField::Roll) ]
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 4))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
		[
			MakeButton(TEXT("LINK"), [this]()
			{
				if (Vab) { Vab->ToggleSymmetryLink(); }
			}, FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 8)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(3.0f, 0.0f)
		[
			MakeLabelLambda([this]()
			{
				return Vab ? Vab->GetTransformLinkSummary() : FString();
			}, 8, false, TextDim)
		]
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 6, 0, 3))
	[
		MakeLabel(TEXT("PLACEMENT"), 11, true, FLinearColor(0.55f, 0.85f, 1.0f))
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 3))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("TOP"), [this]() { if (Vab) Vab->AttachPending(ECosmVabAttach::Top); })
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("BOTTOM"), [this]() { if (Vab) Vab->AttachPending(ECosmVabAttach::Bottom); })
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("RADIAL"), [this]() { if (Vab) Vab->AttachPending(ECosmVabAttach::Radial); })
		]
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 3))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("ROT Y"), [this]() { if (Vab) Vab->RotateSelected(true); })
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("ROT P"), [this]() { if (Vab) Vab->RotateSelected(false); })
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("DUP"), [this]() { if (Vab) Vab->DuplicateSelected(); })
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("DEL"), [this]() { if (Vab) Vab->DeleteSelected(); },
				FLinearColor(0.32f, 0.09f, 0.07f, 0.95f))
		]
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 3))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("S-"), [this]() { if (Vab) Vab->MoveSelectedStage(-1); })
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("S+"), [this]() { if (Vab) Vab->MoveSelectedStage(1); })
		]
		+ SHorizontalBox::Slot().FillWidth(1.4f).Padding(1.0f)
		[
			MakeButton(TEXT("AUTO-STAGE"), [this]() { if (Vab) Vab->AutoStage(); })
		]
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 6, 0, 3))
	[
		MakeLabel(TEXT("SYMMETRY / SNAP"), 11, true, FLinearColor(0.55f, 0.85f, 1.0f))
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 3))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3.0f, 0.0f)
		[
			MakeLabel(TEXT("SYM"), 9, true, TextDim)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("1"), [this]() { if (Vab) Vab->SetSymmetry(1); }, FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 9)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("2"), [this]() { if (Vab) Vab->SetSymmetry(2); }, FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 9)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("3"), [this]() { if (Vab) Vab->SetSymmetry(3); }, FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 9)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("4"), [this]() { if (Vab) Vab->SetSymmetry(4); }, FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 9)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("6"), [this]() { if (Vab) Vab->SetSymmetry(6); }, FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 9)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("8"), [this]() { if (Vab) Vab->SetSymmetry(8); }, FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 9)
		]
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 3))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3.0f, 0.0f)
		[
			MakeLabel(TEXT("MODE"), 9, true, TextDim)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("RADIAL"), [this]() { if (Vab) Vab->SetSymmetryMode(ECosmVabSymmetryMode::Radial); },
				FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 8)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("MIRROR X"), [this]() { if (Vab) Vab->SetSymmetryMode(ECosmVabSymmetryMode::MirrorX); },
				FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 8)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
		[
			MakeButton(TEXT("MIRROR Y"), [this]() { if (Vab) Vab->SetSymmetryMode(ECosmVabSymmetryMode::MirrorY); },
				FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 8)
		]
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 3))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3.0f, 0.0f)
		[
			MakeLabel(TEXT("GIZMO"), 9, true, TextDim)
		]
		+ SHorizontalBox::Slot().FillWidth(0.8f).Padding(1.0f)
		[
			MakeButton(TEXT("SNAP"), [this]() { if (Vab) Vab->ToggleSnap(); },
				FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 9)
		]
		+ SHorizontalBox::Slot().FillWidth(0.8f).Padding(1.0f)
		[
			MakeButton(TEXT("FIT"), [this]() { if (Vab) Vab->FitSelectedToNearest(); },
				FLinearColor(0.08f, 0.24f, 0.20f, 1.0f), 9)
		]
		+ SHorizontalBox::Slot().FillWidth(1.6f).VAlign(VAlign_Center).Padding(3.0f, 0.0f)
		[
			MakeLabelLambda([this]()
			{
				return Vab ? Vab->GetGizmoHint() : FString();
			}, 8, false, TextMain)
		]
	];

	Box->AddSlot().AutoHeight()
	[
		MakeSep()
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 4))
	[
		MakeLabel(TEXT("CRAFT"), 13, true, FLinearColor(0.55f, 0.85f, 1.0f))
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 5))
	[
		MakeLabelLambda([this]()
		{
			return Vab ? Vab->GetSummary() : FString();
		}, 10, false, TextMain)
	];

	Box->AddSlot().AutoHeight()
	[
		MakeSep()
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 3))
	[
		MakeLabel(TEXT("LAUNCH SITE"), 12, true, FLinearColor(0.55f, 0.85f, 1.0f))
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 4))
	[
		MakeLabelLambda([this]()
		{
			return Vab ? Vab->GetSelectedSiteText() : FString();
		}, 9, false, TextDim)
	];

	{
		TSharedRef<SUniformGridPanel> SiteGrid =
			SNew(SUniformGridPanel).SlotPadding(FMargin(2.0f));
		if (Vab)
		{
			for (int32 I = 0; I < Vab->GetSiteCount(); ++I)
			{
				SiteGrid->AddSlot(I % 2, I / 2)
				[
					MakeSiteButton(I)
				];
			}
		}
		Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 5))
		[
			SiteGrid
		];
	}

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 5))
	[
		SNew(STextBlock)
		.Text(TAttribute<FText>::CreateLambda([this]()
		{
			return FText::FromString(Vab ? Vab->GetValidation() : FString());
		}))
		.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
		.AutoWrapText(true)
		.ColorAndOpacity(TAttribute<FSlateColor>::CreateLambda([this]()
		{
			if (!Vab)
			{
				return FSlateColor(TextDim);
			}
			if (Vab->HasErrors())
			{
				return FSlateColor(FLinearColor(1.0f, 0.35f, 0.25f, 1.0f));
			}
			return FSlateColor(Vab->GetValidation().StartsWith(TEXT("WARN"))
				? FLinearColor(1.0f, 0.80f, 0.22f, 1.0f)
				: FLinearColor(0.35f, 1.0f, 0.50f, 1.0f));
		}))
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 3))
	[
		MakeLabelLambda([this]()
		{
			return Vab ? Vab->GetStatusMessage() : FString();
		}, 9, false, FLinearColor(0.55f, 0.82f, 1.0f, 1.0f))
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 3))
	[
		MakeLabelLambda([this]()
		{
			return Vab ? Vab->GetPerformanceText() : FString();
		}, 8, false, FLinearColor(0.45f, 0.75f, 0.95f, 1.0f))
	];

	Box->AddSlot().FillHeight(1.0f)
	[
		SNew(SSpacer)
	];

	Box->AddSlot().AutoHeight()
	[
		MakeLabel(TEXT("Drag a catalog part into the bay  |  RMB orbit  MMB pan  wheel zoom  LMB select"),
			8, false, TextDim)
	];

	return SNew(SBorder)
		.BorderBackgroundColor(PanelBorder)
		.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.Padding(1.0f)
		[
			SNew(SBorder)
			.BorderBackgroundColor(PanelBg)
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.Padding(9.0f)
			[
				Box
			]
		];
}

TSharedRef<SWidget> SCosmVabScreen::BuildFairingDesigner()
{
	TSharedRef<SHorizontalBox> PetalRow = SNew(SHorizontalBox);
	for (const int32 Count : CosmFairing::SupportedPetalCounts())
	{
		PetalRow->AddSlot()
		.FillWidth(1.0f)
		.Padding(3.0f)
		[
			SNew(SButton)
			.ContentPadding(FMargin(6.0f, 10.0f))
			.ButtonColorAndOpacity(TAttribute<FSlateColor>::CreateLambda([this, Count]()
			{
				return FSlateColor(Vab && Vab->GetFairingDesignerPetals() == Count
					? FLinearColor(0.46f, 0.25f, 0.05f, 1.0f)
					: FLinearColor(0.055f, 0.13f, 0.21f, 0.98f));
			}))
			.OnClicked_Lambda([this, Count]()
			{
				if (Vab)
				{
					Vab->SetFairingDesignerPetals(Count);
				}
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(FText::FromString(FString::Printf(TEXT("%d\nPETALS"), Count)))
				.Justification(ETextJustify::Center)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 11))
				.ColorAndOpacity(FSlateColor(TextMain))
			]
		];
	}

	return SNew(SBox)
		.Visibility_Lambda([this]()
		{
			return Vab && Vab->IsFairingDesignerOpen()
				? EVisibility::Visible : EVisibility::Collapsed;
		})
		[
			SNew(SOverlay)

			// Click the dimmed backdrop to close the modal.
			+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SNew(SButton)
			.ButtonColorAndOpacity(FSlateColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.52f)))
			.ContentPadding(FMargin(0.0f))
			.OnClicked_Lambda([this]()
			{
				if (Vab)
				{
					Vab->CloseFairingDesigner();
				}
				return FReply::Handled();
			})
			[
				SNew(SSpacer)
			]
		]

		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(620.0f)
			[
				SNew(SBorder)
				.BorderBackgroundColor(PanelBorder)
				.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
				.Padding(1.0f)
				[
					SNew(SBorder)
					.BorderBackgroundColor(PanelBg)
					.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
					.Padding(16.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							MakeLabel(TEXT("FAIRING DESIGNER"), 16, true, FLinearColor(0.55f, 0.85f, 1.0f))
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 5.0f, 0.0f, 8.0f)
						[
							MakeLabelLambda([this]()
							{
								return Vab ? Vab->GetFairingDesignerTitle() : FString();
							}, 11, true, TextMain)
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 5.0f)
						[
							MakeLabel(TEXT("PETAL COUNT  (around the height / Z axis)"), 10, true, TextDim)
						]
						+ SVerticalBox::Slot().AutoHeight()
						[
							PetalRow
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 8.0f)
						[
							SNew(SBorder)
							.BorderBackgroundColor(FLinearColor(0.03f, 0.07f, 0.12f, 0.95f))
							.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
							.Padding(10.0f)
							[
								MakeLabelLambda([this]()
								{
									return Vab ? Vab->GetFairingDesignerSummary() : FString();
								}, 9, false, TextMain)
							]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
						[
							MakeLabel(
								TEXT("Click any fairing ring, barrel or nose cone in the 3D view to reopen this window. ")
								TEXT("Changing the petal count rebuilds every section in this stack immediately; the interface ring stays after jettison."),
								8, false, TextDim)
						]
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
						[
							MakeButton(TEXT("DONE"), [this]()
							{
								if (Vab) { Vab->CloseFairingDesigner(); }
							}, FLinearColor(0.08f, 0.24f, 0.34f, 1.0f), 10)
						]
					]
				]
			]
		]
		];
}

TSharedRef<SWidget> SCosmVabScreen::BuildStageStrip()
{
	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 4))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[
			MakeLabel(TEXT("STAGES"), 12, true, FLinearColor(0.55f, 0.85f, 1.0f))
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(10.0f, 0.0f)
		[
			MakeLabel(TEXT("0 jettisons first  |  click a card to select that stage"),
				8, false, TextDim)
		]
	];

	Box->AddSlot().AutoHeight().Padding(FMargin(0, 0, 0, 5))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
		[
			MakeLabel(TEXT("RELEASE ORDER"), 9, true, FLinearColor(1.0f, 0.72f, 0.30f, 1.0f))
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
			[ MakeReleaseChip(0) ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
			[ MakeReleaseChip(1) ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
			[ MakeReleaseChip(2) ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
			[ MakeReleaseChip(3) ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
			[ MakeReleaseChip(4) ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
			[ MakeReleaseChip(5) ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
			[ MakeReleaseChip(6) ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
			[ MakeReleaseChip(7) ]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.0f, 0.0f, 0.0f, 0.0f)
		[
			MakeLabel(TEXT("drag to reorder"), 8, false, TextDim)
		]
	];

	Box->AddSlot().AutoHeight()
	[
		SNew(SSeparator)
		.ColorAndOpacity(FLinearColor(0.10f, 0.28f, 0.45f, 0.55f))
	];

	TSharedRef<SHorizontalBox> Cards = SNew(SHorizontalBox);
	for (int32 S = 0; S < 5; ++S)
	{
		Cards->AddSlot()
		.FillWidth(1.0f)
		.Padding(2.0f)
		[
			SNew(SBox)
			.Visibility(TAttribute<EVisibility>::CreateLambda([this, S]()
			{
				return Vab && S <= Vab->GetMaxStage()
					? EVisibility::Visible : EVisibility::Collapsed;
			}))
			[
				SNew(SBorder)
				.BorderBackgroundColor(TAttribute<FSlateColor>::CreateLambda(
					[this, S]()
					{
						const int32 SelStage = Vab ? Vab->GetSelectedStage() : INDEX_NONE;
						return FSlateColor(S == SelStage
							? FLinearColor(0.10f, 0.34f, 0.52f, 0.95f)
							: FLinearColor(0.035f, 0.085f, 0.145f, 0.92f));
					}))
				.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
				.Padding(1.0f)
				[
					SNew(SBorder)
					.BorderBackgroundColor(FLinearColor(0.025f, 0.060f, 0.100f, 0.95f))
					.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
					.Padding(6.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							MakeLabelLambda([this, S]()
							{
								return Vab ? Vab->GetStageSummary(S) : FString();
							}, 9, false, TextMain)
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f, 0.0f, 0.0f)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
							[
								MakeButton(TEXT("SEL"), [this, S]() { if (Vab) Vab->SelectStage(S); }, FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 8)
							]
							+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
							[
								MakeButton(TEXT("S-"), [this]() { if (Vab) Vab->MoveSelectedStage(-1); }, FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 8)
							]
							+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.0f)
							[
								MakeButton(TEXT("S+"), [this]() { if (Vab) Vab->MoveSelectedStage(1); }, FLinearColor(0.06f, 0.16f, 0.26f, 1.0f), 8)
							]
						]
					]
				]
			]
		];
	}
	Box->AddSlot().AutoHeight()
	[
		Cards
	];

	return SNew(SBorder)
		.BorderBackgroundColor(PanelBorder)
		.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.Padding(1.0f)
		[
			SNew(SBorder)
			.BorderBackgroundColor(PanelBg)
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.Padding(8.0f)
			[
				Box
			]
		];
}

TSharedRef<SWidget> SCosmVabScreen::BuildTopBar()
{
	return SNew(SBorder)
		.BorderBackgroundColor(PanelBorder)
		.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.Padding(1.0f)
		[
			SNew(SBorder)
			.BorderBackgroundColor(PanelBg)
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.Padding(6.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("NEW"), [this]() { if (Vab) Vab->BuildDefaultCraft(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("EMPTY"), [this]() { if (Vab) Vab->NewEmptyCraft(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("SAVE"), [this]() { if (Vab) Vab->SaveCraft(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("LOAD"), [this]() { if (Vab) Vab->LoadCraft(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					SNew(SButton)
					.ButtonColorAndOpacity(FSlateColor(FLinearColor(0.06f, 0.14f, 0.23f, 0.95f)))
					.ContentPadding(FMargin(8.0f, 5.0f))
					.IsEnabled_Lambda([this]() { return Vab && Vab->CanUndo(); })
					.OnClicked_Lambda([this]()
					{
						if (Vab)
						{
							Vab->Undo();
						}
						return FReply::Handled();
					})
					[
						MakeLabel(TEXT("UNDO"), 10, true, FLinearColor::White)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					SNew(SButton)
					.ButtonColorAndOpacity(FSlateColor(FLinearColor(0.06f, 0.14f, 0.23f, 0.95f)))
					.ContentPadding(FMargin(8.0f, 5.0f))
					.IsEnabled_Lambda([this]() { return Vab && Vab->CanRedo(); })
					.OnClicked_Lambda([this]()
					{
						if (Vab)
						{
							Vab->Redo();
						}
						return FReply::Handled();
					})
					[
						MakeLabel(TEXT("REDO"), 10, true, FLinearColor::White)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("FREE CAM"), [this]()
					{
						if (Vab)
						{
							Vab->ToggleFreeCamera();
						}
					}, FLinearColor(0.08f, 0.22f, 0.34f, 1.0f), 9)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("LOOK L"), [this]()
					{
						if (Vab)
						{
							Vab->SetLeftMouseOrbit(true);
						}
					}, FLinearColor(0.08f, 0.22f, 0.34f, 1.0f), 9)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("LOOK R"), [this]()
					{
						if (Vab)
						{
							Vab->SetLeftMouseOrbit(false);
						}
					}, FLinearColor(0.08f, 0.22f, 0.34f, 1.0f), 9)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("CF25R"), [this]()
					{
						if (Vab)
						{
							Vab->LoadCatalogCraft(FName(TEXT("cosmfoundry.base:cf25_pathfinder")));
						}
					}, FLinearColor(0.10f, 0.26f, 0.20f, 1.0f), 9)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("D01"), [this]()
					{
						if (Vab)
						{
							Vab->LoadCatalogCraft(FName(TEXT("cosmfoundry.base:d01_dock")));
						}
					}, FLinearColor(0.10f, 0.26f, 0.20f, 1.0f), 9)
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(8.0f, 0.0f)
				[
					SNew(SBox)
					.VAlign(VAlign_Center)
					[
						SNew(SEditableTextBox)
						.Text_Lambda([this]()
						{
							return FText::FromString(
								Vab ? Vab->GetCraftName() : FString());
						})
						.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type)
						{
							if (Vab)
							{
								Vab->SetCraftName(Text.ToString());
							}
						})
						.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(TAttribute<FText>::CreateLambda([this]()
					{
						if (const auto* Program = FlightProgram(Vab); Program && !Program->RequiresParts())
						{
							return FText::FromString(FString::Printf(TEXT("PROGRAM KITS: %d"), Program->GetState().Kits));
						}
						if (!Vab || !Vab->IsEnforceColonyLaunchPartsEnabled())
						{
							return FText::FromString(TEXT("PARTS: FREE"));
						}
						double Required = 0.0;
						double Available = 0.0;
						FString Error;
						Vab->GetLaunchPadPartsStatus(Required, Available, Error);
						return FText::FromString(FString::Printf(TEXT("PARTS: %g/%g"), Available, Required));
					}))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
					.ColorAndOpacity_Lambda([this]()
					{
						if (!Vab || !Vab->IsEnforceColonyLaunchPartsEnabled())
						{
							return FSlateColor(TextDim);
						}
						double Required = 0.0;
						double Available = 0.0;
						FString Error;
						const bool bSufficient = Vab->GetLaunchPadPartsStatus(Required, Available, Error);
						return FSlateColor(bSufficient ? FLinearColor(0.38f, 0.88f, 0.50f, 1.0f) : Accent);
					})
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					SNew(SButton)
					.Visibility_Lambda([this]() { return FlightProgram(Vab) ? EVisibility::Collapsed : EVisibility::Visible; })
					.ButtonColorAndOpacity(FSlateColor(FLinearColor(0.08f, 0.22f, 0.34f, 1.0f)))
					.ContentPadding(FMargin(6.0f, 5.0f))
					.OnClicked_Lambda([this]()
					{
						if (Vab)
						{
							Vab->SetEnforceColonyLaunchParts(!Vab->IsEnforceColonyLaunchPartsEnabled());
						}
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text_Lambda([this]()
						{
							return FText::FromString(Vab && Vab->IsEnforceColonyLaunchPartsEnabled()
								? TEXT("PARTS ON") : TEXT("PARTS OFF"));
						})
						.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
						.ColorAndOpacity(FSlateColor(FLinearColor::White))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("LAUNCH"), [this]() { if (Vab) Vab->StartLaunch(); },
						FLinearColor(0.48f, 0.22f, 0.03f, 1.0f), 11)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)
				[
					MakeButton(TEXT("EXIT"), [this]()
					{
						if (Vab)
						{
							Vab->ExitVab(false);
						}
					}, FLinearColor(0.18f, 0.10f, 0.10f, 0.95f))
				]
			]
		];
}

TSharedRef<SWidget> SCosmVabScreen::BuildViewportHud()
{
	return SNew(SBorder)
		.BorderBackgroundColor(FLinearColor(0.01f, 0.045f, 0.085f, 0.78f))
		.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.Padding(FMargin(14.0f, 6.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
			[
				SNew(STextBlock)
				.Text(TAttribute<FText>::CreateLambda([this]()
				{
					return FText::FromString(
						Vab ? Vab->GetInteractionHint() : FString());
				}))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
				.ColorAndOpacity(TAttribute<FSlateColor>::CreateLambda([this]()
				{
					return FSlateColor(Vab && Vab->IsCatalogDragActive()
						? FLinearColor(0.35f, 1.0f, 0.72f, 1.0f)
						: FLinearColor(0.60f, 0.84f, 1.0f, 1.0f));
				}))
				.Justification(ETextJustify::Center)
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
			[
				MakeLabel(TEXT("LMB drag part: follow mouse  |  axis handles: constrained  |  RMB orbit"),
					7, false, TextDim)
			]
		];
}

TSharedRef<SWidget> SCosmVabScreen::BuildLaunchOverlay()
{
	return SNew(SBox)
		.Visibility(TAttribute<EVisibility>::CreateLambda([this]()
		{
			return Vab && Vab->IsLaunching()
				? EVisibility::HitTestInvisible : EVisibility::Collapsed;
		}))
		[
			SNew(SBorder)
			.BorderBackgroundColor(FLinearColor(0.01f, 0.02f, 0.04f, 0.78f))
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.Padding(FMargin(48.0f, 28.0f))
			[
				SNew(STextBlock)
				.Text(TAttribute<FText>::CreateLambda([this]()
				{
					return FText::FromString(
						Vab ? Vab->GetLaunchStatus() : FString());
				}))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 34))
				.ColorAndOpacity(FSlateColor(Accent))
				.Justification(ETextJustify::Center)
			]
		];
}
