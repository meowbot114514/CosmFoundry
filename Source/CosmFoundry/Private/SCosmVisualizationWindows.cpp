#include "SCosmVisualizationWindows.h"

#include "CosmFlightControlSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmTelemetrySubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmTransferPlanner.h"
#include "CosmVesselActor.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "Performance/CosmPerf.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"

namespace
{
	const FLinearColor VizBg(0.010f, 0.018f, 0.032f, 0.975f);
	const FLinearColor VizPanelBg(0.014f, 0.028f, 0.048f, 0.98f);
	const FLinearColor VizPanelBgAlt(0.020f, 0.040f, 0.066f, 0.97f);
	const FLinearColor VizPanelBorder(0.10f, 0.34f, 0.56f, 0.95f);
	const FLinearColor VizSoftBorder(0.12f, 0.22f, 0.34f, 0.75f);
	const FLinearColor VizTextMain(0.86f, 0.93f, 1.0f, 1.0f);
	const FLinearColor VizTextDim(0.56f, 0.69f, 0.83f, 1.0f);
	const FLinearColor VizTextFaint(0.36f, 0.47f, 0.60f, 1.0f);
	const FLinearColor VizAccentCyan(0.24f, 0.82f, 1.0f, 1.0f);
	const FLinearColor VizAccentGreen(0.36f, 1.0f, 0.62f, 1.0f);
	const FLinearColor VizAccentYellow(1.0f, 0.84f, 0.34f, 1.0f);
	const FLinearColor VizAccentOrange(1.0f, 0.62f, 0.24f, 1.0f);
	const FLinearColor VizAccentRed(1.0f, 0.36f, 0.34f, 1.0f);
	const FLinearColor VizAccentPurple(0.80f, 0.62f, 1.0f, 1.0f);
	const FLinearColor VizTrackColor(0.028f, 0.057f, 0.094f, 1.0f);

	enum EVizAction : int32
	{
		ActNodePlus = 1,
		ActStagePrev,
		ActStageNext,
		ActWarpNode,
		ActAutoBurn,
		ActManualBurn,
		ActStopBurn,
		ActClearNode,
		ActOpenPlanner,
		ActOpenMap,
		ActTakeOver,
		ActCancelAutopilot,
		ActCycleStep,
		ActToggleUnits
	};

	FVector2D MeasureVizText(const FString& Text, const FSlateFontInfo& Font)
	{
		if (Text.IsEmpty() || !FSlateApplication::IsInitialized())
		{
			return FVector2D(Text.Len() * Font.Size * 0.5, Font.Size);
		}
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return Measure->Measure(Text, Font);
	}

	FString ClipVizText(const FString& Text, const FSlateFontInfo& Font, float MaxWidth)
	{
		if (Text.IsEmpty() || MaxWidth <= 0.0f)
		{
			return FString();
		}
		if (MeasureVizText(Text, Font).X <= MaxWidth)
		{
			return Text;
		}
		if (!FSlateApplication::IsInitialized())
		{
			return Text.Left(FMath::Max(1, FMath::FloorToInt(MaxWidth / FMath::Max(Font.Size * 0.5f, 1.0f))));
		}
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		FString Out = Text;
		while (Out.Len() > 1 && Measure->Measure(Out + TEXT("..."), Font).X > MaxWidth)
		{
			Out.LeftChopInline(1);
		}
		return Out + TEXT("...");
	}

	FString VizDurationShort(double Seconds)
	{
		if (!FMath::IsFinite(Seconds) || Seconds < 0.0) { return TEXT("--"); }
		if (Seconds < 60.0) { return FString::Printf(TEXT("%.0fs"), Seconds); }
		if (Seconds < 3600.0) { return FString::Printf(TEXT("%dm%02ds"), FMath::FloorToInt(Seconds / 60.0), FMath::FloorToInt(FMath::Fmod(Seconds, 60.0))); }
		if (Seconds < 86400.0) { return FString::Printf(TEXT("%.1fh"), Seconds / 3600.0); }
		return FString::Printf(TEXT("%.1fd"), Seconds / 86400.0);
	}

	FString VizTMinus(double Seconds)
	{
		if (!FMath::IsFinite(Seconds)) { return TEXT("T--"); }
		return Seconds <= 0.0 ? FString(TEXT("T-0")) : TEXT("T-") + VizDurationShort(Seconds);
	}

	FLinearColor PanelAccent(ECosmVizPanel Panel)
	{
		switch (Panel)
		{
		case ECosmVizPanel::Vessel: return VizAccentCyan;
		case ECosmVizPanel::Orbit: return FLinearColor(0.42f, 0.78f, 1.0f);
		case ECosmVizPanel::Maneuver: return VizAccentPurple;
		case ECosmVizPanel::Nav: return VizAccentGreen;
		case ECosmVizPanel::Rendezvous: return VizAccentYellow;
		case ECosmVizPanel::Autopilot: return VizAccentOrange;
		case ECosmVizPanel::Ascent: return FLinearColor(0.50f, 0.90f, 0.62f);
		default: return VizAccentCyan;
		}
	}

	FString FormatDistance(double Meters)
	{
		const double Abs = FMath::Abs(Meters);
		if (Abs >= 1000.0) { return FString::Printf(TEXT("%.2f km"), Meters / 1000.0); }
		return FString::Printf(TEXT("%.1f m"), Meters);
	}

	float BarFraction(double Value, double Max)
	{
		return Max > 0.0 ? static_cast<float>(FMath::Clamp(Value / Max, 0.0, 1.0)) : 0.0f;
	}
}

// ---------------------------------------------------------------------------
// FCosmVizPaint: shared Slate paint helpers
// ---------------------------------------------------------------------------

struct FCosmVizPaint
{
	FSlateWindowElementList& Out;
	const FGeometry& Geo;
	const FSlateBrush* White = nullptr;
	int32 Layer = 0;
	float W = 0.0f;
	float H = 0.0f;
	float MouseX = -1.0f;
	float MouseY = -1.0f;
	bool bMouseInside = false;
	TArray<SCosmVizPanelWidget::FHitRegion>* Hits = nullptr;
	const SCosmVizPanelWidget* Widget = nullptr;

	void Box(float X, float Y, float Wd, float Ht, const FLinearColor& Color)
	{
		if (Wd <= 0.0f || Ht <= 0.0f) { return; }
		FSlateDrawElement::MakeBox(Out, Layer++,
			Geo.ToPaintGeometry(FVector2D(Wd, Ht), FSlateLayoutTransform(FVector2D(X, Y))),
			White, ESlateDrawEffect::None, Color);
	}

	void Frame(float X, float Y, float Wd, float Ht, const FLinearColor& Color, float Thickness = 1.0f)
	{
		Box(X, Y, Wd, Thickness, Color);
		Box(X, Y + Ht - Thickness, Wd, Thickness, Color);
		Box(X, Y, Thickness, Ht, Color);
		Box(X + Wd - Thickness, Y, Thickness, Ht, Color);
	}

	void TextAt(float X, float Y, const FString& Text, const FLinearColor& Color, int32 Size = 9, bool bBold = false, float MaxW = -1.0f)
	{
		if (Text.IsEmpty()) { return; }
		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(bBold ? TEXT("Bold") : TEXT("Regular"), Size);
		const float Width = MaxW > 0.0f ? MaxW : FMath::Max(W - X - 4.0f, 10.0f);
		const FString Clipped = ClipVizText(Text, Font, Width);
		if (Clipped.IsEmpty()) { return; }
		FSlateDrawElement::MakeText(Out, Layer++,
			Geo.ToPaintGeometry(FVector2D(Width, Size + 6.0f), FSlateLayoutTransform(FVector2D(X, Y))),
			Clipped, Font, ESlateDrawEffect::None, Color);
	}

	void TextRight(float RightX, float Y, const FString& Text, const FLinearColor& Color, int32 Size = 9, bool bBold = false, float MaxW = 200.0f)
	{
		if (Text.IsEmpty()) { return; }
		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(bBold ? TEXT("Bold") : TEXT("Regular"), Size);
		const FString Clipped = ClipVizText(Text, Font, MaxW);
		const float TextW = FMath::Min(static_cast<float>(MeasureVizText(Clipped, Font).X), MaxW);
		TextAt(RightX - TextW, Y, Clipped, Color, Size, bBold, MaxW);
	}

	void TextCenter(float X, float Y, float Wd, const FString& Text, const FLinearColor& Color, int32 Size = 9, bool bBold = false)
	{
		if (Text.IsEmpty()) { return; }
		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(bBold ? TEXT("Bold") : TEXT("Regular"), Size);
		const FString Clipped = ClipVizText(Text, Font, Wd);
		const float TextW = FMath::Min(static_cast<float>(MeasureVizText(Clipped, Font).X), Wd);
		TextAt(X + (Wd - TextW) * 0.5f, Y, Clipped, Color, Size, bBold, Wd);
	}

	void Line(float X1, float Y1, float X2, float Y2, const FLinearColor& Color, float Thickness = 1.0f)
	{
		TArray<FVector2d> Pts;
		Pts.Add(FVector2d(X1, Y1));
		Pts.Add(FVector2d(X2, Y2));
		FSlateDrawElement::MakeLines(Out, Layer++, Geo.ToPaintGeometry(), Pts, ESlateDrawEffect::None, Color, true, Thickness);
	}

	void Polyline(const TArray<FVector2d>& Pts, const FLinearColor& Color, float Thickness = 1.4f)
	{
		if (Pts.Num() < 2) { return; }
		FSlateDrawElement::MakeLines(Out, Layer++, Geo.ToPaintGeometry(), Pts, ESlateDrawEffect::None, Color, true, Thickness);
	}

	void Bar(float X, float Y, float Wd, float Ht, float Fraction, const FLinearColor& Fill, const FLinearColor& Track = VizTrackColor)
	{
		Box(X, Y, Wd, Ht, Track);
		const float Clamped = FMath::Clamp(Fraction, 0.0f, 1.0f);
		if (Clamped > 0.0f)
		{
			Box(X, Y, Wd * Clamped, Ht, Fill);
		}
	}

	bool Hover(float X, float Y, float Wd, float Ht) const
	{
		return bMouseInside && MouseX >= X && MouseX <= X + Wd && MouseY >= Y && MouseY <= Y + Ht;
	}

	void AddHit(float X, float Y, float Wd, float Ht, SCosmVizPanelWidget::EHit Type, int32 Value = 0, TWeakObjectPtr<AVessel> Vessel = nullptr)
	{
		if (!Hits) { return; }
		SCosmVizPanelWidget::FHitRegion Region;
		Region.Rect = FBox2D(FVector2D(X, Y), FVector2D(X + Wd, Y + Ht));
		Region.Type = Type;
		Region.Value = Value;
		Region.Vessel = Vessel;
		Hits->Add(Region);
	}

	void Chip(float X, float Y, float Wd, float Ht, const FString& Label, bool bActive,
		const FLinearColor& VizAccent, SCosmVizPanelWidget::EHit Type, int32 Value = 0, bool bEnabled = true)
	{
		const bool bHover = bEnabled && Hover(X, Y, Wd, Ht);
		const FLinearColor Border = bActive ? VizAccent : VizSoftBorder;
		const FLinearColor Fill = bActive
			? FLinearColor(VizAccent.R * 0.20f + 0.015f, VizAccent.G * 0.20f + 0.020f, VizAccent.B * 0.20f + 0.035f, 0.98f)
			: (bHover ? FLinearColor(0.055f, 0.100f, 0.155f, 0.98f) : FLinearColor(0.024f, 0.042f, 0.070f, 0.95f));
		Box(X, Y, Wd, Ht, Fill);
		Frame(X, Y, Wd, Ht, Border, 1.0f);
		TextCenter(X, Y + (Ht - 12.0f) * 0.5f - 1.0f, Wd, Label, bEnabled ? (bActive ? VizAccent : VizTextMain) : VizTextFaint, 8, bActive);
		if (bEnabled)
		{
			AddHit(X, Y, Wd, Ht, Type, Value);
		}
	}

	void Sparkline(float X, float Y, float Wd, float Ht, const TArray<FVector2D>& Points, float MinX, float MaxX,
		float ForcedMinY, float ForcedMaxY, const FLinearColor& Color, const TCHAR* Label, bool bForceY = false)
	{
		Box(X, Y, Wd, Ht, VizTrackColor);
		Frame(X, Y, Wd, Ht, VizSoftBorder * 0.8f, 1.0f);
		float MinY = ForcedMinY;
		float MaxY = ForcedMaxY;
		if (!bForceY && !Points.IsEmpty())
		{
			MinY = TNumericLimits<float>::Max();
			MaxY = -TNumericLimits<float>::Max();
			for (const FVector2D& Pt : Points)
			{
				if (Pt.X < MinX || Pt.X > MaxX) { continue; }
				MinY = FMath::Min(MinY, static_cast<float>(Pt.Y));
				MaxY = FMath::Max(MaxY, static_cast<float>(Pt.Y));
			}
			if (MaxY <= MinY) { MaxY = MinY + 1.0f; }
		}
		const float SpanX = FMath::Max(MaxX - MinX, 0.001f);
		const float SpanY = FMath::Max(MaxY - MinY, 0.001f);
		TArray<FVector2d> Screen;
		for (const FVector2D& Pt : Points)
		{
			if (Pt.X < MinX || Pt.X > MaxX) { continue; }
			const float Px = X + 1.5f + static_cast<float>((Pt.X - MinX) / SpanX) * (Wd - 3.0f);
			const float Py = Y + Ht - 2.0f - static_cast<float>((Pt.Y - MinY) / SpanY) * (Ht - 4.0f);
			Screen.Add(FVector2d(Px, Py));
		}
		Polyline(Screen, Color, 1.3f);
		TextAt(X + 4.0f, Y + 1.0f, Label, VizTextDim, 7, false, Wd - 8.0f);
	}
};

// ---------------------------------------------------------------------------
// SCosmVisualizationHub
// ---------------------------------------------------------------------------

void SCosmVisualizationHub::Construct(const FArguments& InArgs)
{
	Controller = InArgs._Controller;
}

FVector2D SCosmVisualizationHub::ComputeDesiredSize(float) const
{
	// Six panel toggles + ALL + X.
	return FVector2D(728.0f, 38.0f);
}

bool SCosmVisualizationHub::IsCursorOverPanel() const
{
	if (!IsShown() || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	return GetCachedGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos());
}

int32 SCosmVisualizationHub::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out,
	int32 LayerId, const FWidgetStyle&, bool) const
{
	ACosmPlayerController* PC = Controller.Get();
	HitRects.Reset();
	if (!PC) { return LayerId; }
	const FVector2D Size = G.GetLocalSize();
	FCosmVizPaint P{ Out, G, FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), LayerId, static_cast<float>(Size.X), static_cast<float>(Size.Y) };
	P.Box(0.0f, 0.0f, P.W, P.H, FLinearColor(0.010f, 0.020f, 0.036f, 0.96f));
	P.Frame(0.0f, 0.0f, P.W, P.H, VizPanelBorder, 1.0f);
	P.TextAt(10.0f, 10.0f, TEXT("VISUALIZATION"), VizAccentCyan, 10, true, 104.0f);
	float X = 112.0f;
	for (int32 I = 0; I < static_cast<int32>(ECosmVizPanel::Count); ++I)
	{
		const ECosmVizPanel Panel = static_cast<ECosmVizPanel>(I);
		const bool bOpen = PC->IsVisualizationPanelOpen(Panel);
		const TCHAR* Label = CosmVizPanelShortName(Panel);
		const float Bw = 12.0f + FString(Label).Len() * 6.4f;
		const bool bHover = P.Hover(X, 6.0f, Bw, 26.0f);
		const FLinearColor VizAccent = PanelAccent(Panel);
		P.Box(X, 6.0f, Bw, 26.0f, bOpen ? FLinearColor(VizAccent.R * 0.22f + 0.02f, VizAccent.G * 0.22f + 0.02f, VizAccent.B * 0.22f + 0.03f, 0.98f)
			: (bHover ? FLinearColor(0.06f, 0.11f, 0.17f, 0.98f) : FLinearColor(0.025f, 0.045f, 0.075f, 0.95f)));
		P.Frame(X, 6.0f, Bw, 26.0f, bOpen ? VizAccent : VizSoftBorder, 1.0f);
		P.TextCenter(X, 12.0f, Bw, Label, bOpen ? VizAccent : VizTextMain, 8, bOpen);
		HitRects.Add(FBox2D(FVector2D(X, 6.0f), FVector2D(X + Bw, 32.0f)));
		X += Bw + 4.0f;
	}
	// Right-hand actions are laid out right-to-left: X (far right), CLOSE ALL, ALL.
	// Previously each AddSmall anchored at P.W - Wd - 6, so the three rects (and
	// their paintings) overlapped on top of each other and only ALL stayed hit.
	float SmallX = P.W - 6.0f;
	auto AddSmall = [&](const TCHAR* Label, float Wd, const FLinearColor& Color)
	{
		SmallX -= Wd;
		const float Bx = SmallX;
		const bool bHover = P.Hover(Bx, 6.0f, Wd, 26.0f);
		P.Box(Bx, 6.0f, Wd, 26.0f, bHover ? FLinearColor(0.08f, 0.13f, 0.19f, 0.98f) : FLinearColor(0.025f, 0.045f, 0.075f, 0.95f));
		P.Frame(Bx, 6.0f, Wd, 26.0f, VizSoftBorder, 1.0f);
		P.TextCenter(Bx, 12.0f, Wd, Label, Color, 8, false);
		HitRects.Add(FBox2D(FVector2D(Bx, 6.0f), FVector2D(Bx + Wd, 32.0f)));
		SmallX -= 4.0f;
	};
	// The hub uses the last three hit rects for X / CLOSE ALL / ALL.
	AddSmall(TEXT("X"), 24.0f, VizAccentRed);
	AddSmall(TEXT("CLOSE ALL"), 66.0f, VizAccentOrange);
	AddSmall(TEXT("ALL"), 36.0f, VizAccentGreen);
	return P.Layer;
}

FReply SCosmVisualizationHub::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (E.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
	ACosmPlayerController* PC = Controller.Get();
	if (!PC) { return FReply::Unhandled(); }
	const FVector2D Local = G.AbsoluteToLocal(E.GetScreenSpacePosition());
	const int32 Count = HitRects.Num();
	const int32 PanelCount = static_cast<int32>(ECosmVizPanel::Count);
	for (int32 I = Count - 1; I >= 0; --I)
	{
		if (!HitRects[I].IsInside(Local)) { continue; }
		if (I < PanelCount)
		{
			PC->ToggleVisualizationPanel(static_cast<ECosmVizPanel>(I));
		}
		else if (I == Count - 1)
		{
			// ALL: open every panel that is closed.
			for (int32 PIdx = 0; PIdx < PanelCount; ++PIdx)
			{
				if (!PC->IsVisualizationPanelOpen(static_cast<ECosmVizPanel>(PIdx)))
				{
					PC->OpenVisualizationPanel(static_cast<ECosmVizPanel>(PIdx));
				}
			}
		}
		else if (I == Count - 2)
		{
			PC->CloseAllVisualizationPanels();
		}
		else
		{
			PC->ToggleVisualizationHub();
		}
		return FReply::Handled();
	}
	return FReply::Handled();
}

FReply SCosmVisualizationHub::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	const FVector2D Local = G.AbsoluteToLocal(E.GetScreenSpacePosition());
	int32 NewHover = -1;
	for (int32 I = HitRects.Num() - 1; I >= 0; --I)
	{
		if (HitRects[I].IsInside(Local)) { NewHover = I; break; }
	}
	if (NewHover != HoverIndex)
	{
		HoverIndex = NewHover;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	return FReply::Unhandled();
}

void SCosmVisualizationHub::OnMouseLeave(const FPointerEvent&)
{
	if (HoverIndex != -1)
	{
		HoverIndex = -1;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
}

// ---------------------------------------------------------------------------
// SCosmVisualizationCanvas / Host
// ---------------------------------------------------------------------------

void SCosmVisualizationCanvas::SetChildZOrder(const TSharedRef<SWidget>& Widget, float ZOrder)
{
	for (int32 Index = 0; Index < Children.Num(); ++Index)
	{
		if (&Children[Index].GetWidget().Get() == &Widget.Get())
		{
			Children[Index].SetZOrder(ZOrder);
			break;
		}
	}
}

void SCosmVisualizationHost::Construct(const FArguments&)
{
	ChildSlot
	[
		SAssignNew(Canvas, SCosmVisualizationCanvas)
		.Visibility(EVisibility::SelfHitTestInvisible)
	];
	SetVisibility(EVisibility::SelfHitTestInvisible);
}

void SCosmVisualizationHost::AddWindow(const TSharedRef<SCosmVizWindow>& Window, float ZOrder)
{
	if (!Canvas.IsValid())
	{
		return;
	}
	Canvas->AddSlot()
		.Anchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f))
		.Offset(FMargin(0.0f, 0.0f, 0.0f, 0.0f))
		.Alignment(FVector2D(0.0f, 0.0f))
		.AutoSize(false)
		.ZOrder(ZOrder)
		[
			Window
		];
}

void SCosmVisualizationHost::RemoveWindow(const TSharedRef<SCosmVizWindow>& Window)
{
	if (Canvas.IsValid())
	{
		Canvas->RemoveSlot(Window);
	}
}

void SCosmVisualizationHost::SetWindowZOrder(const TSharedRef<SCosmVizWindow>& Window, float ZOrder)
{
	if (Canvas.IsValid())
	{
		Canvas->SetChildZOrder(Window, ZOrder);
		Canvas->Invalidate(EInvalidateWidgetReason::Paint);
	}
}

// ---------------------------------------------------------------------------
// SCosmVizWindow
// ---------------------------------------------------------------------------

FVector2D SCosmVizWindow::PanelSizeFor(ECosmVizPanel InPanel)
{
	switch (InPanel)
	{
	case ECosmVizPanel::Vessel: return FVector2D(520.0f, 660.0f);
	case ECosmVizPanel::Orbit: return FVector2D(640.0f, 620.0f);
	case ECosmVizPanel::Maneuver: return FVector2D(620.0f, 580.0f);
	case ECosmVizPanel::Nav: return FVector2D(620.0f, 600.0f);
	case ECosmVizPanel::Rendezvous: return FVector2D(620.0f, 620.0f);
	case ECosmVizPanel::Autopilot: return FVector2D(620.0f, 660.0f);
	case ECosmVizPanel::Ascent: return FVector2D(640.0f, 620.0f);
	default: return FVector2D(560.0f, 560.0f);
	}
}

void SCosmVizWindow::Construct(const FArguments& InArgs)
{
	Controller = InArgs._Controller;
	PanelKind = InArgs._Panel;
	PanelSize = PanelSizeFor(PanelKind);
	ACosmPlayerController* PC = Controller.Get();
	PanelPos = PC ? PC->GetVisualizationPanelPosition(PanelKind) : FVector2D(40.0f, 90.0f);
	bCollapsed = PC ? PC->IsVisualizationPanelCollapsed(PanelKind) : false;
	ChildSlot
	[
		SNew(SOverlay)
		.Visibility(EVisibility::SelfHitTestInvisible)
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(TAttribute<FMargin>::CreateLambda([this]()
		{
			return FMargin(PanelPos.X, PanelPos.Y, 0.0f, 0.0f);
		}))
		[
			SAssignNew(Frame, SBox)
			.WidthOverride(TAttribute<FOptionalSize>::CreateLambda([this]()
			{
				return FOptionalSize(PanelSize.X);
			}))
			.HeightOverride(TAttribute<FOptionalSize>::CreateLambda([this]()
			{
				return FOptionalSize(bCollapsed ? 30.0f : PanelSize.Y);
			}))
			[
				SAssignNew(Panel, SCosmVizPanelWidget)
				.Controller(Controller)
				.Panel(PanelKind)
				.Host(this)
			]
		]
	];
	SetVisibility(EVisibility::Collapsed);
}

void SCosmVizWindow::Tick(const FGeometry&, double, float)
{
	if (IsShown() && Panel.IsValid())
	{
		Panel->Invalidate(EInvalidateWidgetReason::Paint);
	}
}

void SCosmVizWindow::Show()
{
	// The window widget fills the viewport. Keep the host hit-test invisible so
	// clicks outside the drawn panel fall through to the F2 hub, the other
	// visualization windows and the world; only SCosmVizPanelWidget (arranged at
	// the panel rect) is hit-testable.
	SetVisibility(EVisibility::SelfHitTestInvisible);
}

void SCosmVizWindow::Hide()
{
	SetVisibility(EVisibility::Collapsed);
}

void SCosmVizWindow::Toggle()
{
	if (IsShown()) { Hide(); } else { Show(); }
}

bool SCosmVizWindow::IsShown() const
{
	return GetVisibility() != EVisibility::Collapsed;
}

bool SCosmVizWindow::IsCursorOverPanel() const
{
	if (!IsShown() || !Panel.IsValid() || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	const FGeometry& Geometry = Panel->GetCachedGeometry();
	return Geometry.GetAbsoluteSize().X > 0.0f && Geometry.IsUnderLocation(FSlateApplication::Get().GetCursorPos());
}

TSharedPtr<SWidget> SCosmVizWindow::GetPanelWidget() const
{
	return Panel;
}

void SCosmVizWindow::SetPanelPosition(const FVector2D& Pos)
{
	PanelPos = Pos;
	Invalidate(EInvalidateWidgetReason::Layout);
}

void SCosmVizWindow::SetCollapsedWindow(bool bInCollapsed)
{
	bCollapsed = bInCollapsed;
	if (Panel.IsValid())
	{
		Panel->SetCollapsedFromHost(bCollapsed);
	}
	Invalidate(EInvalidateWidgetReason::Layout);
}

void SCosmVizWindow::CloseFromWidget()
{
	ACosmPlayerController* PC = Controller.Get();
	if (PC)
	{
		PC->CloseVisualizationPanel(PanelKind);
	}
	else
	{
		Hide();
	}
}

// ---------------------------------------------------------------------------
// SCosmVizPanelWidget
// ---------------------------------------------------------------------------

void SCosmVizPanelWidget::Construct(const FArguments& InArgs)
{
	Controller = InArgs._Controller;
	PanelKind = InArgs._Panel;
	Host = InArgs._Host;
	SetCanTick(false);
}

FVector2D SCosmVizPanelWidget::ComputeDesiredSize(float) const
{
	return PanelSize;
}

void SCosmVizPanelWidget::UpdateHover(const FVector2D& LocalPoint)
{
	MouseLocal = LocalPoint;
	int32 NewHover = -1;
	for (int32 I = Hits.Num() - 1; I >= 0; --I)
	{
		if (Hits[I].Rect.IsInside(LocalPoint))
		{
			NewHover = I;
			break;
		}
	}
	if (NewHover != HoverIndex)
	{
		HoverIndex = NewHover;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
}

void SCosmVizPanelWidget::HandleHit(const FHitRegion& Hit)
{
	ACosmPlayerController* PC = Controller.Get();
	if (!PC) { return; }
	const FVector2D ScreenMouse = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetCursorPos() : FVector2D::ZeroVector;
	switch (Hit.Type)
	{
	case EHit::Close:
		PC->CloseVisualizationPanel(PanelKind);
		break;
	case EHit::Collapse:
		if (Host) { Host->SetCollapsedWindow(!Host->IsCollapsedWindow()); }
		PC->SetVisualizationPanelCollapsed(PanelKind, Host ? Host->IsCollapsedWindow() : false);
		break;
	case EHit::Hold:
		bHeld = !bHeld;
		if (bHeld)
		{
			if (UCosmTelemetrySubsystem* Telemetry = UCosmTelemetrySubsystem::Get(PC))
			{
				HeldSnapshot = Telemetry->GetSnapshot(*PC);
				bHasHeldSnapshot = true;
			}
		}
		else
		{
			bHasHeldSnapshot = false;
		}
		break;
	case EHit::Overlay:
		PC->ToggleMapOverlay(static_cast<ECosmMapOverlay>(Hit.Value));
		break;
	case EHit::Action:
		HandleAction(Hit.Value);
		break;
	case EHit::TargetOption:
		if (AVessel* Vessel = Hit.Vessel.Get())
		{
			PC->SetNavigationVesselTarget(Vessel);
		}
		break;
	default:
		break;
	}
}

void SCosmVizPanelWidget::HandleAction(int32 ActionCode)
{
	ACosmPlayerController* PC = Controller.Get();
	if (!PC) { return; }
	switch (ActionCode)
	{
	case ActNodePlus: PC->CosmAddNextNode(); break;
	case ActStagePrev: PC->CycleManeuverStage(-1); break;
	case ActStageNext: PC->CycleManeuverStage(1); break;
	case ActWarpNode: PC->WarpToManeuverNode(); break;
	case ActAutoBurn: PC->CosmNodeAutoBurn(); break;
	case ActManualBurn: PC->CosmNodeManualBurn(); break;
	case ActStopBurn: PC->VizStopNodeBurn(); break;
	case ActClearNode: PC->CosmNodeClear(); break;
	case ActOpenPlanner:
	{
		const FCosmBodyHandle Target = PC->GetActiveNavigationTarget();
		if (Target.IsValid()) { PC->OpenTransferPlanner(Target); }
		else { PC->ToggleTransferPlanner(); }
		break;
	}
	case ActOpenMap: PC->VizToggleMap(); break;
	case ActTakeOver: PC->VizTakeOverGuidance(); break;
	case ActCancelAutopilot: PC->VizCancelAutopilot(); break;
	case ActCycleStep: PC->CycleManeuverStep(); break;
	case ActToggleUnits: PC->ToggleDisplayUnitSystem(); break;
	default: break;
	}
}

FReply SCosmVizPanelWidget::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	// Click-to-raise: interacting with a window brings it above the other five
	// (still below the F2 hub) so overlapping windows are reachable.
	if (ACosmPlayerController* PC = Controller.Get())
	{
		PC->RaiseVisualizationPanel(PanelKind);
	}
	const FVector2D Local = G.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
	MouseLocal = Local;
	bMouseInside = true;
	for (int32 I = Hits.Num() - 1; I >= 0; --I)
	{
		if (!Hits[I].Rect.IsInside(Local)) { continue; }
		if (Hits[I].Type == EHit::Title)
		{
			bDraggingWindow = true;
			const FVector2D Absolute = G.LocalToAbsolute(FVector2D::ZeroVector);
			DragOffset = MouseEvent.GetScreenSpacePosition() - Absolute;
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
		HandleHit(Hits[I]);
		return FReply::Handled();
	}
	if (PanelKind == ECosmVizPanel::Orbit && bTimeProfileValid && TimeProfileRect.IsInside(Local))
	{
		bDraggingTimeCursor = true;
		UpdateTimeCursorFromLocal(static_cast<float>(Local.X));
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}
	if (Local.Y <= 28.0f)
	{
		bDraggingWindow = true;
		const FVector2D Absolute = G.LocalToAbsolute(FVector2D::ZeroVector);
		DragOffset = MouseEvent.GetScreenSpacePosition() - Absolute;
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}
	return FReply::Handled();
}

void SCosmVizPanelWidget::UpdateTimeCursorFromLocal(float LocalX)
{
	ACosmPlayerController* PC = Controller.Get();
	if (!PC || !bTimeProfileValid || TimeProfileRect.GetSize().X <= 1.0f)
	{
		return;
	}
	const float Fraction = FMath::Clamp((LocalX - static_cast<float>(TimeProfileRect.Min.X))
		/ static_cast<float>(TimeProfileRect.GetSize().X), 0.0f, 1.0f);
	PC->SetVizCursorRelSec(TimeProfileMinT + Fraction * (TimeProfileMaxT - TimeProfileMinT));
}

FReply SCosmVizPanelWidget::OnMouseMove(const FGeometry& G, const FPointerEvent& MouseEvent)
{
	const FVector2D Local = G.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
	MouseLocal = Local;
	bMouseInside = true;
	if (bDraggingWindow && Host)
	{
		const FVector2D NewPos = MouseEvent.GetScreenSpacePosition() - DragOffset;
		Host->SetPanelPosition(FVector2D(FMath::Clamp(NewPos.X, -200.0f, 6000.0f), FMath::Clamp(NewPos.Y, 0.0f, 4000.0f)));
		return FReply::Handled();
	}
	if (bDraggingTimeCursor)
	{
		UpdateTimeCursorFromLocal(static_cast<float>(Local.X));
		return FReply::Handled();
	}
	UpdateHover(Local);
	return FReply::Unhandled();
}

FReply SCosmVizPanelWidget::OnMouseButtonUp(const FGeometry&, const FPointerEvent& MouseEvent)
{
	if (bDraggingTimeCursor)
	{
		bDraggingTimeCursor = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	if (bDraggingWindow)
	{
		bDraggingWindow = false;
		if (Host)
		{
			if (ACosmPlayerController* PC = Controller.Get())
			{
				PC->SetVisualizationPanelPosition(PanelKind, Host->GetPanelPosition());
			}
		}
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

void SCosmVizPanelWidget::OnMouseLeave(const FPointerEvent&)
{
	bMouseInside = false;
	if (HoverIndex != -1)
	{
		HoverIndex = -1;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
}

int32 SCosmVizPanelWidget::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&,
	FSlateWindowElementList& Out, int32 LayerId, const FWidgetStyle&, bool) const
{
	ACosmPlayerController* PC = Controller.Get();
	UCosmTelemetrySubsystem* Telemetry = PC ? UCosmTelemetrySubsystem::Get(PC) : nullptr;
	const double PaintStart = FPlatformTime::Seconds();
	Hits.Reset();
	const FVector2D Size = G.GetLocalSize();
	PanelSize = Size;
	bCollapsed = Host ? Host->IsCollapsedWindow() : false;
	FCosmVizPaint P{ Out, G, FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), LayerId, static_cast<float>(Size.X), static_cast<float>(Size.Y) };
	P.MouseX = static_cast<float>(MouseLocal.X);
	P.MouseY = static_cast<float>(MouseLocal.Y);
	P.bMouseInside = bMouseInside;
	P.Hits = &Hits;
	P.Widget = this;

	// Window background and border.
	P.Box(0.0f, 0.0f, P.W, P.H, VizBg);
	P.Frame(0.0f, 0.0f, P.W, P.H, VizPanelBorder, 1.0f);
	if (!PC || !Telemetry)
	{
		P.TextAt(14.0f, 40.0f, TEXT("NO CONTROLLER"), VizTextDim, 10);
		return P.Layer;
	}
	const FCosmVisualizationSnapshot& Live = Telemetry->GetSnapshot(*PC);
	const FCosmVisualizationSnapshot& Snap = (bHeld && bHasHeldSnapshot) ? HeldSnapshot : Live;
	PaintTitleBar(P, Snap);
	if (!bCollapsed)
	{
		switch (PanelKind)
		{
		case ECosmVizPanel::Vessel: PaintVessel(P, Snap); break;
		case ECosmVizPanel::Orbit: PaintOrbit(P, Snap); break;
		case ECosmVizPanel::Maneuver: PaintManeuver(P, Snap); break;
		case ECosmVizPanel::Nav: PaintNav(P, Snap); break;
		case ECosmVizPanel::Rendezvous: PaintRendezvous(P, Snap); break;
		case ECosmVizPanel::Autopilot: PaintAutopilot(P, Snap); break;
		case ECosmVizPanel::Ascent: PaintAscent(P, Snap); break;
		default: break;
		}
	}
	const double PaintMs = (FPlatformTime::Seconds() - PaintStart) * 1000.0;
	Telemetry->SetLastPaintMs(PaintMs);
	CosmPerf::SetGauge(TEXT("cosm.ui.viz_paint_ms"), PaintMs);
	return P.Layer;
}

void SCosmVizPanelWidget::PaintTitleBar(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const
{
	const FLinearColor VizAccent = PanelAccent(PanelKind);
	P.Box(0.0f, 0.0f, P.W, 30.0f, FLinearColor(0.030f, 0.058f, 0.095f, 0.99f));
	P.Box(0.0f, 0.0f, P.W, 2.0f, VizAccent);
	P.TextAt(10.0f, 7.0f, CosmVizPanelName(PanelKind), VizAccent, 10, true, P.W - 240.0f);
	if (S.Vessel.bValid)
	{
		P.TextRight(P.W - 134.0f, 8.0f, S.Vessel.Name, VizTextDim, 8, false, 104.0f);
	}
	// Data freshness/validity badge: text + colour, never colour alone.
	{
		FLinearColor ValidityColor = VizTextDim;
		FString ValidityText = TEXT("NO DATA");
		switch (S.Validity)
		{
		case ECosmDataValidity::Valid:
			ValidityColor = VizAccentGreen;
			ValidityText = FString::Printf(TEXT("VALID %.1fs"), S.DataAgeSec);
			break;
		case ECosmDataValidity::Estimated:
			ValidityColor = VizAccentCyan;
			ValidityText = FString::Printf(TEXT("EST %.1fs"), S.DataAgeSec);
			break;
		case ECosmDataValidity::Stale:
			ValidityColor = VizAccentYellow;
			ValidityText = TEXT("STALE");
			break;
		case ECosmDataValidity::Invalid:
			ValidityColor = VizAccentRed;
			ValidityText = TEXT("INVALID");
			break;
		default:
			ValidityText = TEXT("NO DATA");
			break;
		}
		P.TextRight(P.W - 242.0f, 9.0f, ValidityText, ValidityColor, 7, true, 104.0f);
	}
	// Title drag region: exclude the three right-hand buttons.
	P.AddHit(6.0f, 3.0f, P.W - 124.0f, 24.0f, EHit::Title);
	auto TitleButton = [&](float X, float Wd, const FString& Label, const FLinearColor& Color, EHit Type)
	{
		const bool bHover = P.Hover(X, 4.0f, Wd, 22.0f);
		P.Box(X, 4.0f, Wd, 22.0f, bHover ? FLinearColor(0.10f, 0.17f, 0.25f, 0.98f) : FLinearColor(0.040f, 0.070f, 0.110f, 0.95f));
		P.Frame(X, 4.0f, Wd, 22.0f, VizSoftBorder, 1.0f);
		P.TextCenter(X, 9.0f, Wd, Label, Color, 8, true);
		P.AddHit(X, 4.0f, Wd, 22.0f, Type);
	};
	TitleButton(P.W - 128.0f, 44.0f, bHeld ? TEXT("HOLD") : TEXT("LIVE"), bHeld ? VizAccentYellow : VizAccentGreen, EHit::Hold);
	TitleButton(P.W - 80.0f, 22.0f, bCollapsed ? TEXT("+") : TEXT("-"), VizTextDim, EHit::Collapse);
	TitleButton(P.W - 54.0f, 22.0f, TEXT("X"), VizAccentRed, EHit::Close);
}

void SCosmVizPanelWidget::PaintOverlayChips(FCosmVizPaint& P, float X, float Y, const TArray<ECosmMapOverlay>& Overlays) const
{
	ACosmPlayerController* PC = Controller.Get();
	if (!PC) { return; }
	float Cx = X;
	for (const ECosmMapOverlay Overlay : Overlays)
	{
		const FString Label = CosmMapOverlayLabel(Overlay);
		const float Cw = 14.0f + Label.Len() * 6.0f;
		if (Cx + Cw > P.W - 8.0f) { break; }
		const bool bOn = PC->GetMapOverlayFlag(Overlay);
		P.Chip(Cx, Y, Cw, 18.0f, Label, bOn, bOn ? VizAccentCyan : VizTextDim, EHit::Overlay, static_cast<int32>(Overlay));
		Cx += Cw + 4.0f;
	}
}

// --------------------------------------------------------------------------- VESSEL

void SCosmVizPanelWidget::PaintVessel(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const
{
	const FCosmVizVessel& V = S.Vessel;
	float Y = 36.0f;
	if (!V.bValid)
	{
		P.TextAt(14.0f, Y, TEXT("NO FLIGHT VESSEL"), VizTextDim, 11, true);
		P.TextAt(14.0f, Y + 22.0f, TEXT("Board a vessel or open the map with a vessel selected."), VizTextDim, 8);
		return;
	}
	P.TextAt(12.0f, Y, FString::Printf(TEXT("%s   [%s]   SOI: %s"), *V.Name, *V.ModeLabel, *V.SoiName), VizTextMain, 11, true, P.W - 24.0f);
	Y += 18.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("UT %.0f s  WARP %s  SAS %s  |  STATE v%llu  DATA %s %.1fs"),
		V.EpochSec, *V.WarpText, *V.SasLabel, static_cast<unsigned long long>(S.SourceStateVersion),
		CosmFlightContracts::ValidityName(S.Validity), S.DataAgeSec),
		VizTextDim, 8, false, P.W - 24.0f);
	Y += 14.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("SIGNAL %s   %d crew   %d parts"), *V.SignalText, V.CrewCount, V.PartCount), VizTextDim, 8, false, P.W - 24.0f);
	Y += 20.0f;

	// Resource bars.
	auto ResourceRow = [&](const TCHAR* Label, float Fraction, const FLinearColor& Color, const FString& Value)
	{
		P.TextAt(12.0f, Y - 1.0f, Label, VizTextDim, 8, false, 66.0f);
		P.Bar(78.0f, Y + 2.0f, P.W - 214.0f, 8.0f, Fraction, Color);
		P.TextRight(P.W - 12.0f, Y - 1.0f, Value, VizTextMain, 8, false, 132.0f);
		Y += 18.0f;
	};
	const FLinearColor PowerColor = V.NetPowerECPerSec < -1.0e-6 ? (V.ChargeEC <= 0.0 ? VizAccentRed : VizAccentYellow) : VizAccentGreen;
	ResourceRow(TEXT("THROTTLE"), static_cast<float>(V.Throttle), VizAccentCyan, FString::Printf(TEXT("%.0f%%  %.0f kN"), 100.0 * V.Throttle, V.ThrustN / 1000.0));
	ResourceRow(TEXT("CHARGE"), BarFraction(V.ChargeEC, V.ChargeCapacityEC), PowerColor,
		FString::Printf(TEXT("%.0f/%.0f EC  %+.1f/s"), V.ChargeEC, V.ChargeCapacityEC, V.NetPowerECPerSec));
	const float HeatFrac = BarFraction(V.HeatTempK, V.HeatLimitK);
	ResourceRow(TEXT("HEAT"), HeatFrac, HeatFrac > 0.95f ? VizAccentRed : (HeatFrac > 0.75f ? VizAccentYellow : FLinearColor(1.0f, 0.55f, 0.30f)),
		FString::Printf(TEXT("%.0f/%.0f K"), V.HeatTempK, V.HeatLimitK));
	const FString Shield = V.ShieldTemperatureK > 0.0
		? FString::Printf(TEXT("   SHIELD %.0f K   ABLATOR %.0f%%"), V.ShieldTemperatureK, 100.0 * V.AblatorRemaining01)
		: FString();
	P.TextAt(12.0f, Y - 2.0f, FString::Printf(TEXT("%s   PEAK %.2f MW/m²%s"),
		*V.CriticalPartId.ToString(), V.HeatFluxWm2 * 1.e-6, *Shield), VizTextDim, 8, false, P.W - 24.0f);
	Y += 16.0f;
	const float JointFrac = static_cast<float>(FMath::Clamp(V.MaxJointUtilization, 0.0, 1.2));
	ResourceRow(TEXT("JOINT LOAD"), JointFrac, V.MaxJointUtilization > 0.8 ? VizAccentRed : (V.MaxJointUtilization > 0.35 ? VizAccentYellow : VizAccentGreen),
		FString::Printf(TEXT("%.2f  max %.0f kN"), V.MaxJointUtilization, V.WorstLoadN / 1000.0));
	Y += 4.0f;

	// Primary flight values: 2 columns x 6 rows.
	auto Cell = [&P](float X, float Cy, const TCHAR* Label, const FString& Value, const FLinearColor& Color = VizTextMain)
	{
		P.TextAt(X, Cy, Label, VizTextFaint, 7, false, 240.0f);
		P.TextAt(X, Cy + 10.0f, Value, Color, 11, true, 240.0f);
	};
	const float ColL = 12.0f;
	const float ColR = P.W * 0.5f + 4.0f;
	const float CellRowH = 31.0f;
	struct FValueCell { const TCHAR* Label; FString Value; FLinearColor Color; };
	const ECosmDisplayUnitSystem DisplayUnits = S.DisplayUnits;
	const FValueCell LeftCells[] = {
		{ TEXT("ALTITUDE"), CosmDisplayUnits::FormatLength(V.AltitudeM, DisplayUnits, DisplayUnits == ECosmDisplayUnitSystem::SiBase ? 0 : 2), VizTextMain },
		{ TEXT("ORBITAL SPEED"), FString::Printf(TEXT("%.0f m/s"), V.OrbitalSpeedMps), VizTextMain },
		{ TEXT("VERTICAL / HORIZ"), FString::Printf(TEXT("%+.0f / %.0f m/s"), V.VerticalSpeedMps, V.HorizontalSpeedMps), VizTextMain },
		{ TEXT("DYNAMIC PRESSURE"), FString::Printf(TEXT("%.2f kPa   M %.2f"), V.DynamicPressurePa / 1000.0, V.MachNumber), V.DynamicPressurePa > 42000.0 ? VizAccentRed : VizTextMain },
		{ TEXT("THRUST / ACCEL"), FString::Printf(TEXT("%.0f kN   %.2f g"), V.ThrustN / 1000.0, V.GForce), VizTextMain },
		{ TEXT("MASS (DRY)"), FString::Printf(TEXT("%.0f kg (%.0f)"), V.MassKg, V.DryMassKg), VizTextMain },
	};
	const FValueCell RightCells[] = {
		{ TEXT("TRANSFER REMAINING"), FString::Printf(TEXT("%.0f m/s"), V.TotalDeltaVMps), VizAccentCyan },
		{ TEXT("STAGE dV"), FString::Printf(TEXT("%.0f m/s  (stage %d/%d)"), V.CurrentStageDeltaVMps, V.CurrentStage, V.StageCount), VizAccentCyan },
		{ TEXT("FUEL ACTIVE"), FString::Printf(TEXT("%.0f kg"), V.FuelKg), VizTextMain },
		{ TEXT("TWR (LOCAL)"), FString::Printf(TEXT("%.2f"), V.TWR), V.TWR > 1.0 ? VizAccentGreen : VizAccentYellow },
		{ TEXT("ISP / MASS FLOW"), FString::Printf(TEXT("%.0f s    %.2f kg/s"), V.IspSec, V.MassFlowKgSec), VizTextMain },
		{ TEXT("SURFACE SPEED"), FString::Printf(TEXT("%.0f m/s"), V.SurfaceSpeedMps), VizTextMain },
	};
	for (int32 I = 0; I < 6; ++I)
	{
		Cell(ColL, Y, LeftCells[I].Label, LeftCells[I].Value, LeftCells[I].Color);
		Cell(ColR, Y, RightCells[I].Label, RightCells[I].Value, RightCells[I].Color);
		Y += CellRowH;
	}
	Y += 4.0f;

	// A blunt return capsule normally flies tail-first. Only flag flow broadside
	// to the vessel, and only under appreciable dynamic pressure.
	const double Alpha = FMath::Abs(V.AngleOfAttackDeg);
	const bool bBroadside = V.DynamicPressurePa > 1000.0 && Alpha > 20.0 && Alpha < 160.0;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("%sAoA %.1f deg    L %.2f kN    D %.2f kN    MOMENT %.2f kNm"),
		bBroadside ? TEXT("HIGH ") : TEXT(""), V.AngleOfAttackDeg, V.AeroLiftN * 0.001,
		V.AeroDragN * 0.001, V.AeroTorqueNm * 0.001),
		bBroadside ? VizAccentOrange : VizTextDim, 8, false, P.W - 24.0f);
	Y += 16.0f;

	// Stage stack.
	P.Line(12.0f, Y, P.W - 12.0f, Y, VizSoftBorder);
	Y += 5.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("STAGES   total dV %.0f m/s"), V.TotalDeltaVMps), VizAccentCyan, 9, true);
	Y += 15.0f;
	for (const FCosmVizStageRow& Row : V.Stages)
	{
		if (Y > 532.0f) { break; }
		const float FuelFrac = BarFraction(Row.FuelKg, Row.CapacityKg);
		if (Row.bCurrent)
		{
			P.Box(8.0f, Y - 1.0f, P.W - 16.0f, 19.0f, FLinearColor(0.03f, 0.085f, 0.125f, 0.9f));
		}
		P.TextAt(12.0f, Y, FString::Printf(TEXT("S%d%s"), Row.Stage, Row.bCurrent ? TEXT("*") : TEXT(" ")), Row.bCurrent ? VizAccentCyan : VizTextDim, 8, Row.bCurrent, 36.0f);
		P.TextAt(46.0f, Y, FString::Printf(TEXT("fuel %.0f/%.0f"), Row.FuelKg, Row.CapacityKg), VizTextMain, 8, false, 142.0f);
		P.TextAt(186.0f, Y, FString::Printf(TEXT("T %.0f kN  x%d"), Row.ThrustN / 1000.0, Row.Engines), VizTextDim, 8, false, 108.0f);
		P.TextAt(294.0f, Y, FString::Printf(TEXT("Isp %.0f"), Row.IspSec), VizTextDim, 8, false, 66.0f);
		P.TextRight(P.W - 12.0f, Y, FString::Printf(TEXT("dV %.0f m/s"), Row.DeltaVMps), Row.bCurrent ? VizAccentCyan : VizTextMain, 8, Row.bCurrent, 110.0f);
		P.Bar(46.0f, Y + 12.0f, 230.0f, 3.0f, FuelFrac, FuelFrac < 0.05f ? VizAccentRed : VizAccentGreen);
		Y += 20.0f;
	}
	Y = FMath::Max(Y + 4.0f, 532.0f);

	// Sparklines from the telemetry ring (last 120 s).
	float MinX = -120.0f;
	if (!S.Series.AltitudeM.IsEmpty()) { MinX = FMath::Min(MinX, static_cast<float>(S.Series.AltitudeM[0].X)); }
	const float HalfW = (P.W - 32.0f) * 0.5f;
	const FString AltProfileLabel = FString::Printf(TEXT("ALTITUDE  [%s]"), CosmDisplayUnits::LengthUnit(DisplayUnits));
	P.Sparkline(12.0f, Y, HalfW, 42.0f, S.Series.AltitudeM, MinX, 0.0f, 0.0f, 1.0f, VizAccentCyan, *AltProfileLabel);
	P.Sparkline(20.0f + HalfW, Y, HalfW, 42.0f, S.Series.SpeedMps, MinX, 0.0f, 0.0f, 1.0f, VizAccentGreen, TEXT("ORBITAL SPEED  [m/s]"));
	Y += 46.0f;

	// Alarms / export footer.
	int32 AlarmRow = 0;
	for (const FCosmVizAlarm& Alarm : V.Alarms)
	{
		if (AlarmRow >= 2 || Y > P.H - 34.0f) { break; }
		const FLinearColor Color = Alarm.Severity >= 2 ? VizAccentRed : (Alarm.Severity == 1 ? VizAccentYellow : VizTextDim);
		P.Box(12.0f, Y + 1.0f, 4.0f, 11.0f, Color);
		P.TextAt(22.0f, Y, Alarm.Text, Color, 8, true, P.W - 36.0f);
		Y += 16.0f;
		++AlarmRow;
	}
	const FString UnitsChipLabel = FString::Printf(TEXT("UNITS: %s"), CosmDisplayUnits::SystemLabel(DisplayUnits));
	P.Chip(P.W - 104.0f, P.H - 23.0f, 92.0f, 18.0f, UnitsChipLabel, true, VizAccentCyan, EHit::Action, ActToggleUnits);
	P.TextAt(12.0f, P.H - 20.0f, FString::Printf(TEXT("%s   %d samples"), *V.ExportText, S.TelemetrySampleCount), VizTextFaint, 7, false, P.W - 128.0f);
}

// --------------------------------------------------------------------------- ORBIT

void SCosmVizPanelWidget::PaintOrbit(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const
{
	const FCosmVizOrbit& O = S.Orbit;
	bTimeProfileValid = false;
	if (!O.bValid)
	{
		P.TextAt(14.0f, 40.0f, TEXT("NO ORBIT DATA"), VizTextDim, 11, true);
		return;
	}
	const ECosmDisplayUnitSystem OrbitUnits = S.DisplayUnits;
	auto OrbitLength = [OrbitUnits](double Meters, int32 Decimals = 0)
	{
		return CosmDisplayUnits::FormatLength(Meters, OrbitUnits, Decimals);
	};
	float Y = 36.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("%s ORBIT   [%s]   e %.3f   i %.1f deg"), *O.BodyName, O.bBound ? TEXT("BOUND") : TEXT("HYPERBOLIC"), O.E, O.IncDeg), VizTextMain, 10, true, P.W - 24.0f);
	Y += 16.0f;
	if (O.bBound)
	{
		P.TextAt(12.0f, Y, FString::Printf(TEXT("a %s   Ap %s   Pe %s   P %s"), *OrbitLength(O.A), *OrbitLength(O.ApAltM), *OrbitLength(O.PeAltM), *VizDurationShort(O.PeriodSec)), VizTextDim, 8, false, P.W - 24.0f);
	}
	else
	{
		P.TextAt(12.0f, Y, FString::Printf(TEXT("a %s   e %.3f   Pe %s"), *OrbitLength(O.A), O.E, *OrbitLength(O.PeAltM)), VizTextDim, 8, false, P.W - 24.0f);
	}
	Y += 14.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("RAAN %.1f  ARG %.1f  NU %.1f  V %.0f m/s  Vc %.0f  esc dV %+.0f m/s"),
		O.RaanDeg, O.ArgPeDeg, FMath::RadiansToDegrees(O.NuRad), O.SpeedMps, O.CircularSpeedMps, O.EscapeDeltaVMps), VizTextDim, 8, false, P.W - 24.0f);
	Y += 14.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("T-AP %s   T-PE %s   alt %s   mode %s"),
		O.bBound ? *VizTMinus(O.TimeToApSec) : TEXT("--"), *VizTMinus(O.TimeToPeSec), *OrbitLength(O.RadiusM - O.SurfaceRadiusM, 1), *O.ModeText), VizTextDim, 8, false, P.W - 24.0f);
	Y += 14.0f;
	if (S.Uncertainty.bEnabled)
	{
		P.TextAt(12.0f, Y, FString::Printf(TEXT("UNCERTAINTY  Monte Carlo N=%d  %.0f%%  seed %d  |  sigma pos %s  vel %.2f m/s @ %s  |  envelope %s"),
			S.Uncertainty.SampleCount, 100.0 * S.Uncertainty.ConfidenceLevel, S.Uncertainty.Seed,
			*OrbitLength(S.Uncertainty.PositionSigmaM, 1), S.Uncertainty.VelocitySigmaMps,
			*VizDurationShort(S.Uncertainty.HorizonSec),
			*OrbitLength(S.Uncertainty.EnvelopeRadiusM.IsEmpty() ? 0.0 : S.Uncertainty.EnvelopeRadiusM.Last().Y, 1)),
			VizAccentPurple, 8, false, P.W - 24.0f);
		Y += 14.0f;
	}
	Y += 4.0f;

	// 2D orbit plot (left).
	const float PlotX = 12.0f;
	const float PlotY = Y;
	const float PlotW = 332.0f;
	const float PlotH = 300.0f;
	P.Box(PlotX, PlotY, PlotW, PlotH, VizTrackColor);
	P.Frame(PlotX, PlotY, PlotW, PlotH, VizSoftBorder, 1.0f);
	const float Cx = PlotX + PlotW * 0.5f;
	const float Cy = PlotY + PlotH * 0.5f;
	double MaxR = FMath::Max(O.SurfaceRadiusM + O.AtmoTopM, 1.0);
	for (const FVector& Pt : O.CurrentPointsRelM) { MaxR = FMath::Max(MaxR, Pt.Size()); }
	for (const FVector& Pt : O.ResultPointsRelM) { MaxR = FMath::Max(MaxR, Pt.Size()); }
	for (const FVector& Pt : O.TargetPointsRelM) { MaxR = FMath::Max(MaxR, Pt.Size()); }
	if (O.bHasNodePos) { MaxR = FMath::Max(MaxR, O.NodePosRelM.Size()); }
	if (O.bHasTarget) { MaxR = FMath::Max(MaxR, O.TargetRelM.Size()); }
	const float Scale = FMath::Min(PlotW, PlotH) * 0.47f / static_cast<float>(MaxR);
	auto ToScreen = [&](const FVector& RelM)
	{
		const float X = static_cast<float>(RelM | O.PlaneP) * Scale;
		const float Yv = static_cast<float>(RelM | O.PlaneQ) * Scale;
		return FVector2d(Cx + X, Cy - Yv);
	};
	auto DrawOrbit = [&](const TArray<FVector>& Pts, const FLinearColor& Color, float Thickness)
	{
		if (Pts.Num() < 2) { return; }
		TArray<FVector2d> Screen;
		Screen.Reserve(Pts.Num());
		for (const FVector& Pt : Pts) { Screen.Add(ToScreen(Pt)); }
		P.Polyline(Screen, Color, Thickness);
	};
	auto DrawTrail = [&](const TArray<FVector>& Pts, const FLinearColor& Color, float Thickness)
	{
		if (Pts.Num() < 2) { return; }
		TArray<FVector2d> Screen;
		Screen.Reserve(Pts.Num());
		for (const FVector& Pt : Pts) { Screen.Add(ToScreen(Pt)); }
		P.Polyline(Screen, Color, Thickness);
	};
	// Body disc, atmosphere ring, SOI ring if visible.
	{
		const float BodyR = FMath::Clamp(static_cast<float>(O.SurfaceRadiusM) * Scale, 2.0f, PlotW * 0.45f);
		P.Box(Cx - BodyR, Cy - BodyR, BodyR * 2.0f, BodyR * 2.0f, FLinearColor(0.10f, 0.16f, 0.24f, 1.0f));
		P.Frame(Cx - BodyR, Cy - BodyR, BodyR * 2.0f, BodyR * 2.0f, FLinearColor(0.35f, 0.55f, 0.78f, 0.9f), 1.0f);
		if (O.bHasAtmosphere)
		{
			const float AtmoR = static_cast<float>(O.SurfaceRadiusM + O.AtmoTopM) * Scale;
			const int32 Seg = 40;
			TArray<FVector2d> Ring;
			for (int32 I = 0; I <= Seg; ++I)
			{
				const double A = 2.0 * UE_DOUBLE_PI * I / Seg;
				Ring.Add(FVector2d(Cx + FMath::Cos(A) * AtmoR, Cy + FMath::Sin(A) * AtmoR));
			}
			P.Polyline(Ring, FLinearColor(0.30f, 0.52f, 0.80f, 0.45f), 1.0f);
		}
		if (O.SoiRadiusM > 0.0)
		{
			const float SoiR = static_cast<float>(O.SoiRadiusM) * Scale;
			if (SoiR > 4.0f && SoiR < PlotW * 0.6f)
			{
				TArray<FVector2d> Ring;
				for (int32 I = 0; I <= 48; ++I)
				{
					const double A = 2.0 * UE_DOUBLE_PI * I / 48;
					Ring.Add(FVector2d(Cx + FMath::Cos(A) * SoiR, Cy + FMath::Sin(A) * SoiR));
				}
				P.Polyline(Ring, FLinearColor(0.55f, 0.45f, 0.25f, 0.45f), 1.0f);
			}
		}
	}
	DrawTrail(O.TrackPointsRelM, FLinearColor(0.55f, 0.62f, 0.72f, 0.75f), 1.0f);
	DrawOrbit(O.TargetPointsRelM, FLinearColor(0.85f, 0.42f, 0.35f, 0.85f), 1.3f);
	DrawOrbit(O.CurrentPointsRelM, VizAccentCyan, 2.0f);
	DrawOrbit(O.ResultPointsRelM, VizAccentYellow, 1.8f);
	// Ap / Pe markers along the periapsis axis.
	if (O.bBound && O.A > 0.0)
	{
		const FVector PePos = O.PlaneP * (O.A * (1.0 - O.E));
		const FVector ApPos = -O.PlaneP * (O.A * (1.0 + O.E));
		const FVector2d PeS = ToScreen(PePos);
		const FVector2d ApS = ToScreen(ApPos);
		P.Box(static_cast<float>(PeS.X) - 3.0f, static_cast<float>(PeS.Y) - 3.0f, 6.0f, 6.0f, VizAccentGreen);
		P.Box(static_cast<float>(ApS.X) - 3.0f, static_cast<float>(ApS.Y) - 3.0f, 6.0f, 6.0f, VizAccentOrange);
		P.TextAt(static_cast<float>(PeS.X) + 5.0f, static_cast<float>(PeS.Y) - 5.0f, TEXT("Pe"), VizAccentGreen, 7, true, 30.0f);
		P.TextAt(static_cast<float>(ApS.X) + 5.0f, static_cast<float>(ApS.Y) - 5.0f, TEXT("Ap"), VizAccentOrange, 7, true, 30.0f);
	}
	// Vessel, node, target markers.
	{
		// Current vessel position relative to the parent body from the orbital elements.
		const FVector VPos = (O.PlaneP * FMath::Cos(O.NuRad) + O.PlaneQ * FMath::Sin(O.NuRad)) * O.RadiusM;
		const FVector2d VScreen = ToScreen(VPos);
		P.Box(static_cast<float>(VScreen.X) - 3.5f, static_cast<float>(VScreen.Y) - 3.5f, 7.0f, 7.0f, FLinearColor::White);
		P.Frame(static_cast<float>(VScreen.X) - 5.0f, static_cast<float>(VScreen.Y) - 5.0f, 10.0f, 10.0f, VizAccentCyan, 1.0f);
		if (O.bHasNodePos)
		{
			const FVector2d NS = ToScreen(O.NodePosRelM);
			P.Box(static_cast<float>(NS.X) - 4.0f, static_cast<float>(NS.Y) - 4.0f, 8.0f, 8.0f, VizAccentPurple);
			P.TextAt(static_cast<float>(NS.X) + 6.0f, static_cast<float>(NS.Y) - 5.0f, TEXT("NODE"), VizAccentPurple, 7, true, 40.0f);
		}
		if (O.bHasTarget)
		{
			const FVector2d TS = ToScreen(O.TargetRelM);
			P.Box(static_cast<float>(TS.X) - 4.0f, static_cast<float>(TS.Y) - 4.0f, 8.0f, 8.0f, VizAccentRed);
		}
		if (O.bHasCursorPos)
		{
			const FVector2d CS = ToScreen(O.CursorPosRelM);
			P.Box(static_cast<float>(CS.X) - 4.0f, static_cast<float>(CS.Y) - 4.0f, 8.0f, 8.0f, VizAccentYellow);
			P.Frame(static_cast<float>(CS.X) - 6.0f, static_cast<float>(CS.Y) - 6.0f, 12.0f, 12.0f, FLinearColor::White, 1.0f);
			P.TextAt(static_cast<float>(CS.X) + 8.0f, static_cast<float>(CS.Y) + 2.0f, TEXT("CURSOR"), VizAccentYellow, 7, true, 48.0f);
		}
	}
	P.TextAt(PlotX + 6.0f, PlotY + PlotH - 14.0f, FString::Printf(TEXT("PLOT R %s"), *OrbitLength(MaxR)), VizTextFaint, 7, false, 180.0f);

	// Right column: altitude profile, ground track.
	const float ColX = PlotX + PlotW + 12.0f;
	const float ColW = P.W - ColX - 12.0f;
	P.TextAt(ColX, PlotY, FString::Printf(TEXT("ALTITUDE PROFILE  [s vs %s]   drag = time cursor"), CosmDisplayUnits::LengthUnit(OrbitUnits)), VizTextDim, 8, true, ColW);
	float MinT = -120.0f, MaxT = 60.0f;
	if (!S.Series.AltitudeM.IsEmpty())
	{
		MinT = static_cast<float>(S.Series.AltitudeM[0].X);
		MaxT = FMath::Max(MaxT, static_cast<float>(S.Series.AltitudeM.Last().X));
	}
	const float ProfY = PlotY + 16.0f;
	const float ProfH = 126.0f;
	bTimeProfileValid = true;
	TimeProfileRect = FBox2D(FVector2D(ColX, ProfY), FVector2D(ColX + ColW, ProfY + ProfH));
	TimeProfileMinT = MinT;
	TimeProfileMaxT = MaxT;
	P.Sparkline(ColX, ProfY, ColW, ProfH, S.Series.AltitudeM, MinT, MaxT, 0.0f, 1.0f, VizAccentCyan, TEXT("ALT"), false);
	if (S.Series.bHasCursor)
	{
		const float CursorSpan = FMath::Max(MaxT - MinT, 0.001f);
		const float CursorFrac = FMath::Clamp((static_cast<float>(S.Series.CursorRelSec) - MinT) / CursorSpan, 0.0f, 1.0f);
		const float CursorX = ColX + 1.5f + CursorFrac * (ColW - 3.0f);
		P.Box(CursorX - 0.5f, ProfY + 1.0f, 1.0f, ProfH - 2.0f, VizAccentYellow);
		P.Box(CursorX - 3.0f, ProfY + 8.0f, 6.0f, 6.0f, VizAccentYellow);
		const FString CursorText = FString::Printf(TEXT("T%+.1fs  ALT %s  V %s"), S.Series.CursorRelSec,
			*CosmDisplayUnits::FormatLength(S.Series.CursorAltitudeM, OrbitUnits, OrbitUnits == ECosmDisplayUnitSystem::SiBase ? 0 : 1),
			*CosmDisplayUnits::FormatSpeed(S.Series.CursorSpeedMps, OrbitUnits, 0));
		P.TextAt(ColX + 4.0f, ProfY + 12.0f, CursorText, VizAccentYellow, 7, true, ColW - 8.0f);
	}
	// Atmosphere / safe-warp lines projected into the profile.
	{
		float MaxAlt = 1.0f;
		for (const FVector2D& Pt : S.Series.AltitudeM) { MaxAlt = FMath::Max(MaxAlt, static_cast<float>(Pt.Y)); }
		const float Span = FMath::Max(MaxAlt - 0.0f, 1.0f);
		auto AltLine = [&](double AltM, const FLinearColor& Color, const TCHAR* Label)
		{
			if (AltM <= 0.0 || AltM > MaxAlt) { return; }
			const float Ly = ProfY + ProfH - 2.0f - static_cast<float>(AltM) / Span * (ProfH - 4.0f);
			P.Box(ColX + 2.0f, Ly, ColW - 4.0f, 1.0f, Color);
			P.TextAt(ColX + ColW - 70.0f, Ly - 9.0f, Label, Color, 7, false, 68.0f);
		};
		if (O.bHasAtmosphere) { AltLine(O.AtmoTopM, FLinearColor(0.45f, 0.65f, 1.0f, 0.8f), TEXT("ATMO")); }
		if (O.SafeWarpM > 0.0) { AltLine(O.SafeWarpM, FLinearColor(0.55f, 0.85f, 0.65f, 0.8f), TEXT("SAFE WARP")); }
	}
	// Uncertainty envelope sparkline (Monte Carlo dispersion with explicit statistics).
	const float EnvY = ProfY + ProfH + 5.0f;
	P.TextAt(ColX, EnvY, TEXT("UNCERTAINTY ENVELOPE [m]  (95% sample, Kepler MC)"), VizTextDim, 8, true, ColW);
	if (S.Uncertainty.bEnabled && S.Uncertainty.EnvelopeRadiusM.Num() > 1)
	{
		const float EnvMaxT = FMath::Max(static_cast<float>(S.Uncertainty.HorizonSec), 1.0f);
		P.Sparkline(ColX, EnvY + 12.0f, ColW, 40.0f, S.Uncertainty.EnvelopeRadiusM, 0.0f, EnvMaxT, 0.0f, 1.0f, VizAccentPurple, TEXT("ENV"), false);
	}
	else
	{
		P.Box(ColX, EnvY + 12.0f, ColW, 40.0f, VizTrackColor);
		P.Frame(ColX, EnvY + 12.0f, ColW, 40.0f, VizSoftBorder * 0.8f, 1.0f);
		P.TextAt(ColX + 4.0f, EnvY + 27.0f, TEXT("NO UNCERTAINTY DATA (bound orbit required)"), VizTextFaint, 7, false, ColW - 8.0f);
	}
	// Ground track plot.
	const float GtY = EnvY + 58.0f;
	const float GtH = 78.0f;
	P.TextAt(ColX, GtY, TEXT("GROUND TRACK  [lat vs lon]"), VizTextDim, 8, true, ColW);
	P.Box(ColX, GtY + 16.0f, ColW, GtH, VizTrackColor);
	P.Frame(ColX, GtY + 16.0f, ColW, GtH, VizSoftBorder, 1.0f);
	const float Gx = ColX + 2.0f, Gy = GtY + 18.0f, Gw = ColW - 4.0f, Gh = GtH - 4.0f;
	P.Box(Gx, Gy + Gh * 0.5f, Gw, 1.0f, VizSoftBorder * 0.7f);
	P.Box(Gx + Gw * 0.5f, Gy, 1.0f, Gh, VizSoftBorder * 0.7f);
	if (O.GroundLatLon.Num() > 1)
	{
		TArray<FVector2d> PastPts, FutPts;
		for (int32 I = 0; I < O.GroundLatLon.Num(); ++I)
		{
			const FVector2D& LL = O.GroundLatLon[I];
			const float Px = Gx + static_cast<float>((FMath::Clamp(LL.Y, -180.0, 180.0) + 180.0) / 360.0) * Gw;
			const float Py = Gy + static_cast<float>((90.0 - FMath::Clamp(LL.X, -90.0, 90.0)) / 180.0) * Gh;
			(I <= O.GroundNowIndex ? PastPts : FutPts).Add(FVector2d(Px, Py));
		}
		P.Polyline(PastPts, FLinearColor(0.75f, 0.80f, 0.90f, 0.8f), 1.2f);
		P.Polyline(FutPts, VizAccentGreen, 1.5f);
	}
	P.TextAt(Gx + 4.0f, Gy + Gh - 11.0f, FString::Printf(TEXT("LAT %+.1f  LON %+.1f"), O.CurrentLatDeg, O.CurrentLonDeg), VizTextDim, 7, false, Gw - 8.0f);

	// Overlay chips + upcoming schedule.
	const float ChipsY = PlotY + PlotH + 8.0f;
	PaintOverlayChips(P, 12.0f, ChipsY, { ECosmMapOverlay::VesselOrbits, ECosmMapOverlay::ManeuverPreview,
		ECosmMapOverlay::TransferArcs, ECosmMapOverlay::Trail, ECosmMapOverlay::GroundTrack, ECosmMapOverlay::SoiRings,
		ECosmMapOverlay::TargetVectors, ECosmMapOverlay::DockPorts });
	float SY = ChipsY + 24.0f;
	P.TextAt(12.0f, SY, TEXT("UPCOMING"), VizAccentCyan, 8, true, 100.0f);
	SY += 14.0f;
	int32 Shown = 0;
	for (const FCosmVizEvent& Ev : O.Schedule)
	{
		if (Shown >= 6 || SY > P.H - 20.0f) { break; }
		const double Dt = Ev.EpochSec - S.Vessel.EpochSec;
		P.TextAt(12.0f, SY, VizTMinus(Dt), VizAccentYellow, 8, true, 78.0f);
		P.TextAt(96.0f, SY, Ev.Kind, VizTextDim, 8, false, 92.0f);
		P.TextAt(192.0f, SY, Ev.Text, VizTextMain, 8, false, P.W - 204.0f);
		SY += 16.0f;
		++Shown;
	}
	if (Shown == 0)
	{
		P.TextAt(12.0f, SY, TEXT("No upcoming orbital events"), VizTextFaint, 8);
	}
	P.TextAt(P.W - 200.0f, P.H - 18.0f, FString::Printf(TEXT("%s  %d samples"), *S.TelemetryExportText, S.TelemetrySampleCount), VizTextFaint, 7, false, 188.0f);
}

// --------------------------------------------------------------------------- MANEUVER

void SCosmVizPanelWidget::PaintManeuver(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const
{
	const FCosmVizManeuver& M = S.Maneuver;
	ACosmPlayerController* PC = Controller.Get();
	float Y = 36.0f;
	if (!M.bHasNode)
	{
		P.TextAt(14.0f, Y, TEXT("NO MANEUVER NODE"), VizTextDim, 11, true);
		Y += 22.0f;
		P.TextAt(14.0f, Y, TEXT("Map (M): click the orbit or preview to place a node."), VizTextDim, 8, false, P.W - 24.0f);
		Y += 15.0f;
		P.TextAt(14.0f, Y, TEXT("Drag the PRO / NRM / RAD handles on the node to tune dV."), VizTextDim, 8, false, P.W - 24.0f);
		Y += 15.0f;
		P.TextAt(14.0f, Y, TEXT("Handle sensitivity follows map zoom; Shift x0.1, Ctrl x0.01."), VizTextDim, 8, false, P.W - 24.0f);
		Y += 22.0f;
	}
	else
	{
		// Node chain.
		P.TextAt(12.0f, Y, FString::Printf(TEXT("NODES  %d   step %.1f m/s  %s"), M.Nodes.Num(),
			PC ? PC->GetManeuverStepMps() : 50.0, TEXT("(Shift x0.1  Ctrl x0.01)")), VizAccentPurple, 9, true, P.W - 24.0f);
		Y += 16.0f;
		for (int32 I = 0; I < M.Nodes.Num() && I < 4; ++I)
		{
			const FCosmManeuverNode& Node = M.Nodes[I];
			const bool bSelected = I == M.SelectedStage;
			const double Dt = Node.NodeTimeSec - S.Vessel.EpochSec;
			if (bSelected)
			{
				P.Box(8.0f, Y - 1.0f, P.W - 16.0f, 18.0f, FLinearColor(0.05f, 0.06f, 0.15f, 0.95f));
			}
			P.TextAt(12.0f, Y, FString::Printf(TEXT("#%d%s"), I + 1, bSelected ? TEXT("*") : TEXT(" ")), bSelected ? VizAccentCyan : VizTextDim, 8, bSelected, 34.0f);
			P.TextAt(48.0f, Y, FString::Printf(TEXT("%s  dV %.1f  (P %.1f N %.1f R %.1f)"), *VizTMinus(Dt),
				Node.DeltaVMps.Size(), Node.ProgradeMps, Node.NormalMps, Node.RadialMps), VizTextMain, 8, false, P.W - 64.0f);
			Y += 20.0f;
		}
		Y += 2.0f;
		P.Line(12.0f, Y, P.W - 12.0f, Y, VizSoftBorder);
		Y += 6.0f;
		P.TextAt(12.0f, Y, FString::Printf(TEXT("SELECTED #%d   dV %.1f m/s   P %+.1f   N %+.1f   R %+.1f"),
			M.SelectedStage + 1, M.SelectedTotalDvMps, M.SelectedProgradeMps, M.SelectedNormalMps, M.SelectedRadialMps), VizTextMain, 10, true, P.W - 24.0f);
		Y += 18.0f;
		P.TextAt(12.0f, Y, FString::Printf(TEXT("burn %.1f s   lead %.1f s   ignition %s   %s"),
			M.BurnSec, M.BurnLeadSec, *VizTMinus(M.BurnCountdownSec), *M.SelectedStatus), VizTextDim, 8, false, P.W - 24.0f);
		Y += 15.0f;
		if (M.bResultBound)
		{
			P.TextAt(12.0f, Y, FString::Printf(TEXT("RESULT ORBIT   Ap %.0f km   Pe %.0f km   e %.3f   i %.1f deg   P %s"),
				M.ResultApAltM / 1000.0, M.ResultPeAltM / 1000.0, M.ResultEcc, M.ResultIncDeg, *VizDurationShort(M.ResultPeriodSec)),
				VizAccentYellow, 8, false, P.W - 24.0f);
		}
		else
		{
			P.TextAt(12.0f, Y, TEXT("RESULT ORBIT   UNBOUND / ESCAPE"), VizAccentOrange, 8, true, P.W - 24.0f);
		}
		Y += 16.0f;
		P.TextAt(12.0f, Y, FString::Printf(TEXT("AVAILABLE dV %.0f m/s (stage %.0f)   budget used %.0f%%"),
			M.AvailableDvMps, M.CurrentStageDvMps,
			M.AvailableDvMps > 0.0 ? 100.0 * M.SelectedTotalDvMps / M.AvailableDvMps : 0.0), VizTextDim, 8, false, P.W - 24.0f);
		Y += 11.0f;
		P.Bar(12.0f, Y, P.W - 24.0f, 5.0f, BarFraction(M.SelectedTotalDvMps, M.AvailableDvMps),
			M.SelectedTotalDvMps > M.AvailableDvMps ? VizAccentRed : VizAccentGreen);
		Y += 14.0f;

		// Burn execution.
		if (M.bBurnActive || M.bBurnWaiting || M.bBurnAligning)
		{
			const TCHAR* State = M.bBurnActive ? TEXT("BURNING") : (M.bBurnWaiting ? TEXT("ARMED / WAITING") : TEXT("ALIGNING"));
			const FLinearColor StateColor = M.bBurnActive ? VizAccentOrange : VizAccentYellow;
			P.Box(8.0f, Y - 2.0f, P.W - 16.0f, 62.0f, FLinearColor(0.04f, 0.035f, 0.015f, 0.9f));
			P.TextAt(12.0f, Y, FString::Printf(TEXT("%s   target %.1f m/s   delivered %.1f m/s   %s"),
				State, M.BurnTargetDvMps, M.BurnProgressMps, *VizTMinus(M.BurnCountdownSec)), StateColor, 8, true, P.W - 24.0f);
			Y += 15.0f;
			P.Bar(12.0f, Y, P.W - 24.0f, 9.0f, BarFraction(M.BurnProgressMps, M.BurnTargetDvMps), VizAccentOrange);
			Y += 14.0f;
			P.TextAt(12.0f, Y, FString::Printf(TEXT("throttle cmd %s  actual %.0f%%   attitude err %.1f deg   ETA %s   auto=%d"),
				M.CommandThrottle >= 0.0 ? *FString::Printf(TEXT("%.0f%%"), 100.0 * M.CommandThrottle) : TEXT("manual"),
				100.0 * M.ActualThrottle, M.bHasAttitudeError ? M.AttitudeErrorDeg : -1.0,
				*VizDurationShort(M.BurnRemainingSec), M.bBurnAuto ? 1 : 0), VizTextDim, 8, false, P.W - 24.0f);
			Y += 18.0f;
		}
	}
	// Transfer candidate / active plan summary.
	if (M.bHasCandidate)
	{
		P.Box(8.0f, Y, P.W - 16.0f, 46.0f, VizPanelBgAlt);
		P.TextAt(14.0f, Y + 3.0f, M.CandidateTitle, VizAccentCyan, 8, true, P.W - 28.0f);
		P.TextAt(14.0f, Y + 15.0f, M.CandidateSummary, VizTextMain, 8, false, P.W - 28.0f);
		P.TextAt(14.0f, Y + 27.0f, M.CandidateDetail, VizTextDim, 8, false, P.W - 28.0f);
		Y += 52.0f;
	}
	if (M.bHasTransferPlan)
	{
		P.TextAt(12.0f, Y, M.TransferPlanText, VizAccentGreen, 8, false, P.W - 24.0f);
		Y += 16.0f;
	}
	P.TextAt(12.0f, Y, FString::Printf(TEXT("WARP %s   %s"), M.bWarpToTargetActive ? TEXT("TO NODE") : TEXT("idle"), *S.Vessel.WarpText), VizTextFaint, 7, false, P.W - 24.0f);

	// Footer actions.
	const float Row1 = P.H - 62.0f;
	const float Row2 = P.H - 34.0f;
	float Bx = 10.0f;
	auto Action = [&](const TCHAR* Label, float Wd, EVizAction Act, const FLinearColor& VizAccent, bool bEnabled = true)
	{
		P.Chip(Bx, Row1, Wd, 22.0f, Label, false, VizAccent, EHit::Action, Act, bEnabled);
		Bx += Wd + 4.0f;
	};
	Action(TEXT("NODE+"), 48.0f, ActNodePlus, VizAccentPurple);
	Action(TEXT("STAGE-"), 50.0f, ActStagePrev, VizTextDim, M.bHasNode);
	Action(TEXT("STAGE+"), 50.0f, ActStageNext, VizTextDim, M.bHasNode);
	Action(TEXT("WARP"), 44.0f, ActWarpNode, VizAccentCyan, M.bHasNode);
	Action(TEXT("AUTO BURN"), 68.0f, ActAutoBurn, VizAccentOrange, M.bHasNode);
	Action(TEXT("MAN BURN"), 64.0f, ActManualBurn, VizAccentYellow, M.bHasNode);
	Action(TEXT("STOP"), 40.0f, ActStopBurn, VizAccentRed, M.bBurnActive || M.bBurnWaiting || M.bBurnAligning);
	Action(TEXT("CLEAR"), 46.0f, ActClearNode, VizAccentRed, M.bHasNode);
	Bx = 10.0f;
	const FString StepLabel = FString::Printf(TEXT("STEP %.1f m/s"), PC ? PC->GetManeuverStepMps() : 50.0);
	P.Chip(Bx, Row2, 112.0f, 22.0f, StepLabel, false, VizAccentYellow, EHit::Action, ActCycleStep);
	Bx += 116.0f;
	P.Chip(Bx, Row2, 112.0f, 22.0f, TEXT("OPEN PLANNER F3"), false, VizAccentCyan, EHit::Action, ActOpenPlanner);
	Bx += 116.0f;
	P.Chip(Bx, Row2, 54.0f, 22.0f, TEXT("MAP"), false, VizAccentCyan, EHit::Action, ActOpenMap);
}

// --------------------------------------------------------------------------- NAV

void SCosmVizPanelWidget::PaintNav(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const
{
	const FCosmVizNav& N = S.Nav;
	float Y = 36.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("TASK  %s   [%s]"), *N.TaskKind, *N.PhaseText), VizAccentGreen, 11, true, P.W - 24.0f);
	Y += 18.0f;
	if (N.NextEventSec > 0.0)
	{
		P.TextAt(12.0f, Y, FString::Printf(TEXT("NEXT  %s   (%s)"), *N.NextEventText, *VizTMinus(N.NextEventSec - N.NowSec)), VizAccentYellow, 9, true, P.W - 24.0f);
	}
	else
	{
		P.TextAt(12.0f, Y, TEXT("NEXT  no scheduled event"), VizTextDim, 8, false, P.W - 24.0f);
	}
	Y += 20.0f;

	// Phase pipeline.
	if (!N.Steps.IsEmpty())
	{
		const int32 Count = FMath::Min(N.Steps.Num(), 6);
		const float Gap = 6.0f;
		const float TotalW = P.W - 24.0f;
		const float StepW = (TotalW - Gap * (Count - 1)) / Count;
		for (int32 I = 0; I < Count; ++I)
		{
			const FCosmVizPhaseStep& Step = N.Steps[I];
			const float X = 12.0f + I * (StepW + Gap);
			FLinearColor Fill = FLinearColor(0.025f, 0.045f, 0.070f, 0.95f);
			FLinearColor Border = VizSoftBorder;
			FLinearColor Text = VizTextDim;
			if (Step.State == 1) { Fill = FLinearColor(0.03f, 0.11f, 0.09f, 0.95f); Border = VizAccentGreen; Text = VizAccentGreen; }
			else if (Step.State == 2) { Fill = FLinearColor(0.03f, 0.08f, 0.05f, 0.95f); Border = FLinearColor(0.25f, 0.55f, 0.36f); Text = FLinearColor(0.55f, 0.85f, 0.65f); }
			else if (Step.State == 3) { Border = VizAccentRed; Text = VizAccentRed; }
			P.Box(X, Y, StepW, 26.0f, Fill);
			P.Frame(X, Y, StepW, 26.0f, Border, 1.0f);
			P.TextCenter(X, Y + 7.0f, StepW, Step.Label, Text, 7, Step.State == 1);
		}
		Y += 34.0f;
	}
	// Detail lines (up to two).
	{
		FString Detail = N.TaskDetail;
		FString Line1 = Detail, Line2;
		int32 Split = INDEX_NONE;
		if (!Detail.FindChar(TEXT('\n'), Split) && Detail.Len() > 76) { Split = Detail.Find(TEXT("  |  "), ESearchCase::CaseSensitive, ESearchDir::FromStart, 30); }
		if (Split != INDEX_NONE && Split > 8)
		{
			Line1 = Detail.Left(Split);
			Line2 = Detail.Mid(Split + (Detail.Mid(Split, 5) == TEXT("  |  ") ? 5 : 1));
		}
		P.TextAt(12.0f, Y, Line1, VizTextMain, 8, false, P.W - 24.0f);
		Y += 14.0f;
		if (!Line2.IsEmpty())
		{
			P.TextAt(12.0f, Y, Line2, VizTextMain, 8, false, P.W - 24.0f);
			Y += 14.0f;
		}
	}
	Y = FMath::Max(Y + 6.0f, 128.0f);

	// Recent / upcoming events columns.
	const float ColW = (P.W - 36.0f) * 0.5f;
	P.TextAt(12.0f, Y, TEXT("RECENT EVENTS"), VizAccentCyan, 8, true, ColW);
	P.TextAt(24.0f + ColW, Y, TEXT("UPCOMING EVENTS"), VizAccentYellow, 8, true, ColW);
	Y += 15.0f;
	const int32 RecentStart = FMath::Max(0, N.Recent.Num() - 8);
	for (int32 I = RecentStart; I < N.Recent.Num(); ++I)
	{
		const FCosmVizEvent& Ev = N.Recent[I];
		const float Ey = Y + (I - RecentStart) * 16.0f;
		P.TextAt(12.0f, Ey, FString::Printf(TEXT("%s  %s"), *VizDurationShort(FMath::Max(0.0, N.NowSec - Ev.EpochSec)), *Ev.Kind), Ev.bWarning ? VizAccentYellow : VizTextDim, 7, false, 100.0f);
		P.TextAt(112.0f, Ey, Ev.Text, Ev.bWarning ? VizAccentYellow : VizTextMain, 7, false, ColW - 100.0f);
	}
	for (int32 I = 0; I < N.Upcoming.Num() && I < 6; ++I)
	{
		const FCosmVizEvent& Ev = N.Upcoming[I];
		const float Ey = Y + I * 16.0f;
		P.TextAt(24.0f + ColW, Ey, VizTMinus(Ev.EpochSec - N.NowSec), VizAccentYellow, 7, true, 70.0f);
		P.TextAt(24.0f + ColW + 72.0f, Ey, Ev.Kind, VizTextDim, 7, false, 88.0f);
		P.TextAt(24.0f + ColW + 162.0f, Ey, Ev.Text, VizTextMain, 7, false, ColW - 162.0f);
	}
	if (N.Recent.IsEmpty()) { P.TextAt(12.0f, Y, TEXT("no events yet"), VizTextFaint, 7, false, ColW); }
	if (N.Upcoming.IsEmpty()) { P.TextAt(24.0f + ColW, Y, TEXT("none"), VizTextFaint, 7, false, ColW); }
	Y += 8 * 16.0f + 6.0f;

	// Timeline strip.
	P.Box(12.0f, Y, P.W - 24.0f, 34.0f, VizTrackColor);
	P.Frame(12.0f, Y, P.W - 24.0f, 34.0f, VizSoftBorder, 1.0f);
	{
		const double Span = FMath::Max(N.TimelineEndSec - N.TimelineStartSec, 0.001);
		auto TimeX = [&](double Epoch)
		{
			return 16.0f + static_cast<float>(FMath::Clamp((Epoch - N.TimelineStartSec) / Span, 0.0, 1.0)) * (P.W - 32.0f);
		};
		const float MidY = Y + 17.0f;
		P.Box(16.0f, MidY, P.W - 32.0f, 1.0f, VizSoftBorder);
		for (const FCosmVizEvent& Ev : N.Timeline)
		{
			const float Ex = TimeX(Ev.EpochSec);
			const FLinearColor Color = Ev.bFuture ? VizAccentCyan : (Ev.bWarning ? VizAccentYellow : VizTextDim);
			P.Box(Ex - 2.0f, MidY - (Ev.bFuture ? 7.0f : 4.0f), 4.0f, Ev.bFuture ? 14.0f : 8.0f, Color);
		}
		const float NowX = TimeX(N.NowSec);
		P.Box(NowX - 1.0f, Y + 2.0f, 2.0f, 30.0f, VizAccentGreen);
		P.TextAt(14.0f, Y + 2.0f, TEXT("PAST"), VizTextFaint, 7, false, 40.0f);
		P.TextRight(P.W - 14.0f, Y + 2.0f, TEXT("FUTURE"), VizTextFaint, 7, false, 44.0f);
	}
	Y += 42.0f;

	// Navigation info block.
	P.Line(12.0f, Y, P.W - 12.0f, Y, VizSoftBorder);
	Y += 5.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("NAV TARGET  %s"), *N.NavTargetText), VizTextMain, 8, false, P.W - 24.0f);
	Y += 14.0f;
	if (N.bHasPhaseAngle)
	{
		P.TextAt(12.0f, Y, FString::Printf(TEXT("PHASE ANGLE  %.1f deg   required %.1f deg   error %+.1f deg"),
			N.PhaseAngleDeg, N.RequiredPhaseDeg, N.PhaseAngleDeg - N.RequiredPhaseDeg), VizAccentCyan, 8, false, P.W - 24.0f);
		Y += 14.0f;
	}
	P.TextAt(12.0f, Y, FString::Printf(TEXT("SIGNAL  %s"), *N.SignalText), VizTextDim, 8, false, P.W - 24.0f);
	Y += 14.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("WARP  %s"), *N.WarpText), VizTextDim, 8, false, P.W - 24.0f);
	Y += 14.0f;
	if (!N.RouteText.IsEmpty())
	{
		P.TextAt(12.0f, Y, FString::Printf(TEXT("ROUTE  %s"), *N.RouteText), VizTextDim, 8, false, P.W - 24.0f);
		Y += 14.0f;
	}
	if (!N.AutoStatus.IsEmpty())
	{
		FString Rest = N.AutoStatus;
		for (int32 LineIdx = 0; LineIdx < 3 && !Rest.IsEmpty() && Y < P.H - 38.0f; ++LineIdx)
		{
			int32 Split = INDEX_NONE;
			FString Line = Rest;
			if (Rest.FindChar(TEXT('\n'), Split)) { Line = Rest.Left(Split); Rest = Rest.Mid(Split + 1); }
			else { Rest.Reset(); }
			P.TextAt(12.0f, Y, Line, VizTextFaint, 7, false, P.W - 24.0f);
			Y += 12.0f;
		}
	}
	// Decision explanation: why this task, constraints, next step, abort conditions.
	if (!N.Explanation.IsEmpty() && Y < P.H - 42.0f)
	{
		Y = FMath::Max(Y + 2.0f, P.H - 108.0f);
		P.Line(12.0f, Y - 3.0f, P.W - 12.0f, Y - 3.0f, VizSoftBorder);
		for (int32 LineIdx = 0; LineIdx < N.Explanation.Num() && Y < P.H - 34.0f; ++LineIdx)
		{
			P.TextAt(12.0f, Y, N.Explanation[LineIdx], LineIdx == 0 ? VizAccentCyan : VizTextDim, 7, LineIdx == 0, P.W - 24.0f);
			Y += 12.0f;
		}
	}
	float Bx = 10.0f;
	P.Chip(Bx, P.H - 30.0f, 74.0f, 22.0f, TEXT("OPEN MAP"), false, VizAccentCyan, EHit::Action, ActOpenMap);
	Bx += 78.0f;
	P.Chip(Bx, P.H - 30.0f, 112.0f, 22.0f, TEXT("OPEN PLANNER F3"), false, VizAccentCyan, EHit::Action, ActOpenPlanner);
}

// --------------------------------------------------------------------------- RENDEZVOUS

void SCosmVizPanelWidget::PaintRendezvous(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const
{
	const FCosmVizRendezvous& R = S.Rendezvous;
	ACosmPlayerController* PC = Controller.Get();
	float Y = 36.0f;
	if (!R.bHasTarget)
	{
		P.TextAt(14.0f, Y, TEXT("NO VESSEL TARGET"), VizTextDim, 11, true);
		Y += 22.0f;
		P.TextAt(14.0f, Y, TEXT("Click a nearby vessel below or select one in the map (M)."), VizTextDim, 8, false, P.W - 24.0f);
		Y += 22.0f;
		P.TextAt(14.0f, Y, TEXT("NEARBY VESSELS"), VizAccentYellow, 8, true, P.W - 24.0f);
		Y += 16.0f;
		if (R.Options.IsEmpty())
		{
			P.TextAt(14.0f, Y, TEXT("No other vessel in this SOI"), VizTextFaint, 8);
		}
		for (const FCosmVizRendezvous::FTargetOption& Opt : R.Options)
		{
			const bool bHover = P.Hover(12.0f, Y, P.W - 24.0f, 24.0f);
			P.Box(12.0f, Y, P.W - 24.0f, 24.0f, bHover ? FLinearColor(0.06f, 0.11f, 0.17f, 0.98f) : FLinearColor(0.022f, 0.040f, 0.066f, 0.95f));
			P.Frame(12.0f, Y, P.W - 24.0f, 24.0f, VizSoftBorder, 1.0f);
			P.TextAt(20.0f, Y + 5.0f, Opt.Name, VizTextMain, 9, true, 190.0f);
			P.TextAt(220.0f, Y + 6.0f, FormatDistance(Opt.DistanceM), VizAccentYellow, 8, false, 120.0f);
			P.TextRight(P.W - 20.0f, Y + 6.0f, Opt.State, VizTextDim, 8, false, 110.0f);
			P.AddHit(12.0f, Y, P.W - 24.0f, 24.0f, EHit::TargetOption, 0, Opt.Vessel);
			Y += 28.0f;
		}
		PaintOverlayChips(P, 12.0f, P.H - 48.0f, { ECosmMapOverlay::TargetVectors, ECosmMapOverlay::DockPorts, ECosmMapOverlay::VesselOrbits, ECosmMapOverlay::Trail, ECosmMapOverlay::SoiRings });
		return;
	}

	P.TextAt(12.0f, Y, FString::Printf(TEXT("TARGET  %s   RANGE %s   CLOSING %+.1f m/s   REL V %.1f m/s"),
		*R.TargetName, *FormatDistance(R.RangeM), R.ClosingRateMps, R.RelSpeedMps), VizAccentYellow, 10, true, P.W - 24.0f);
	Y += 17.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("LVLH   along %+.0f m   radial %+.0f m   cross %+.0f m   phase %.1f deg"),
		R.RelPosLvlhM.X, R.RelPosLvlhM.Y, R.RelPosLvlhM.Z, R.PhaseDeg), VizTextDim, 8, false, P.W - 24.0f);
	Y += 14.0f;
	if (R.bHasTca)
	{
		P.TextAt(12.0f, Y, FString::Printf(TEXT("TCA   %s   MISS %s"), *VizTMinus(R.TcaSec), *FormatDistance(R.TcaMinRangeM)), VizAccentCyan, 8, false, P.W - 24.0f);
	}
	else
	{
		P.TextAt(12.0f, Y, TEXT("TCA   unavailable (target orbit not bound)"), VizTextFaint, 8, false, P.W - 24.0f);
	}
	Y += 18.0f;

	// LVLH relative motion plot.
	const float PlotX = 12.0f, PlotY = Y, PlotW = 300.0f, PlotH = 226.0f;
	P.Box(PlotX, PlotY, PlotW, PlotH, VizTrackColor);
	P.Frame(PlotX, PlotY, PlotW, PlotH, VizSoftBorder, 1.0f);
	{
		// Auto-scale to the relative track (square aspect, metres).
		double MaxRange = FMath::Max(R.RangeM * 1.2, 10.0);
		for (const FVector2D& Pt : R.RelTrack)
		{
			MaxRange = FMath::Max(MaxRange, FMath::Max(FMath::Abs(Pt.X), FMath::Abs(Pt.Y)) * 1.15);
		}
		if (R.bHasTca) { MaxRange = FMath::Max(MaxRange, R.TcaMinRangeM * 1.5); }
		const float Cx = PlotX + PlotW * 0.5f;
		const float Cy = PlotY + PlotH * 0.5f;
		const float Scale = FMath::Min(PlotW, PlotH) * 0.47f / static_cast<float>(MaxRange);
		P.Box(PlotX + 2.0f, Cy, PlotW - 4.0f, 1.0f, VizSoftBorder * 0.7f);
		P.Box(Cx, PlotY + 2.0f, 1.0f, PlotH - 4.0f, VizSoftBorder * 0.7f);
		// Range rings at 1/3 and 2/3 of the plot radius.
		for (const float Frac : { 0.33f, 0.66f })
		{
			TArray<FVector2d> Ring;
			const float RingR = FMath::Min(PlotW, PlotH) * 0.47f * Frac;
			for (int32 I = 0; I <= 36; ++I)
			{
				const double A = 2.0 * UE_DOUBLE_PI * I / 36;
				Ring.Add(FVector2d(Cx + FMath::Cos(A) * RingR, Cy - FMath::Sin(A) * RingR));
			}
			P.Polyline(Ring, FLinearColor(0.14f, 0.24f, 0.36f, 0.7f), 1.0f);
		}
		// Target at origin, along-track +X (right), radial +Y (up).
		P.Box(Cx - 4.0f, Cy - 4.0f, 8.0f, 8.0f, VizAccentRed);
		P.TextAt(Cx + 7.0f, Cy - 6.0f, TEXT("TARGET"), VizAccentRed, 7, true, 46.0f);
		TArray<FVector2d> PastPts, FutPts;
		for (int32 I = 0; I < R.RelTrack.Num(); ++I)
		{
			const FVector2D& Pt = R.RelTrack[I];
			const FVector2d Sc(Cx + static_cast<float>(Pt.X) * Scale, Cy - static_cast<float>(Pt.Y) * Scale);
			(I <= R.NowIndex ? PastPts : FutPts).Add(Sc);
			if (I == R.NowIndex)
			{
				P.Box(static_cast<float>(Sc.X) - 3.0f, static_cast<float>(Sc.Y) - 3.0f, 6.0f, 6.0f, VizAccentYellow);
			}
		}
		P.Polyline(PastPts, FLinearColor(0.70f, 0.76f, 0.85f, 0.8f), 1.2f);
		P.Polyline(FutPts, VizAccentCyan, 1.6f);
		P.TextAt(PlotX + 6.0f, PlotY + 4.0f, FString::Printf(TEXT("LVLH  ±%.1f km  (X along, Y radial)"), MaxRange / 1000.0), VizTextFaint, 7, false, 230.0f);
	}

	// Docking reticle + metrics on the right.
	const float Dx = PlotX + PlotW + 12.0f;
	const float Dw = P.W - Dx - 12.0f;
	if (R.bHasPortPair)
	{
		P.TextAt(Dx, PlotY, FString::Printf(TEXT("DOCKING   %s  ->  %s"), *R.ShipPortText, *R.TargetPortText), VizAccentYellow, 8, true, Dw);
		const float RetY = PlotY + 16.0f;
		const float RetH = 112.0f;
		const float Cx = Dx + Dw * 0.5f;
		const float Cy = RetY + RetH * 0.5f;
		P.Box(Dx, RetY, Dw, RetH, VizTrackColor);
		P.Frame(Dx, RetY, Dw, RetH, VizSoftBorder, 1.0f);
		// Tolerance ring (5 deg / 0.4 m style target window) + outer 2 m box.
		TArray<FVector2d> Ring;
		const float TolR = 16.0f;
		for (int32 I = 0; I <= 32; ++I)
		{
			const double A = 2.0 * UE_DOUBLE_PI * I / 32;
			Ring.Add(FVector2d(Cx + FMath::Cos(A) * TolR, Cy - FMath::Sin(A) * TolR));
		}
		P.Polyline(Ring, R.bRangeOk && R.bAlignOk ? VizAccentGreen : VizAccentYellow, 1.2f);
		P.Line(Cx - 30.0f, Cy, Cx + 30.0f, Cy, VizSoftBorder, 1.0f);
		P.Line(Cx, Cy - 30.0f, Cx, Cy + 30.0f, VizSoftBorder, 1.0f);
		// Ship port position: 1 m maps to 24 px (clamped).
		const float Px = Cx + FMath::Clamp(static_cast<float>(R.LateralXM) * 24.0f, -50.0f, 50.0f);
		const float Py = Cy - FMath::Clamp(static_cast<float>(R.LateralYM) * 24.0f, -50.0f, 50.0f);
		P.Box(Px - 4.0f, Py - 4.0f, 8.0f, 8.0f, R.bRangeOk ? VizAccentGreen : VizAccentCyan);
		// Roll pointer.
		const double RollRad = FMath::DegreesToRadians(R.RollErrorDeg);
		P.Line(Px, Py, Px + static_cast<float>(FMath::Cos(RollRad)) * 18.0f, Py - static_cast<float>(FMath::Sin(RollRad)) * 18.0f, VizAccentYellow, 1.2f);
		P.TextAt(Dx + 4.0f, RetY + 2.0f, FString::Printf(TEXT("AXIAL %.2f m  LATERAL %.2f m"), R.AxialGapM, R.LateralOffsetM), VizTextDim, 7, false, Dw - 8.0f);
		float Dy = RetY + RetH + 4.0f;
		P.TextAt(Dx, Dy, FString::Printf(TEXT("CLOSING %.2f m/s   ANGLE %.1f deg   ROLL %.1f deg"), R.ClosingSpeedMps, R.AngleErrorDeg, R.RollErrorDeg), VizTextMain, 8, false, Dw);
		Dy += 14.0f;
		P.TextAt(Dx, Dy, FString::Printf(TEXT("RCS %s   rem %.1f s   authority %.2f m/s2"), R.bHasRcs ? TEXT("READY") : TEXT("NONE"), R.RcsRemainingSec, R.RcsAuthority), R.bHasRcs ? VizTextMain : VizAccentRed, 8, false, Dw);
	}
	else
	{
		P.TextAt(Dx, PlotY, TEXT("DOCKING"), VizAccentYellow, 8, true, Dw);
		P.TextAt(Dx, PlotY + 16.0f, TEXT("No compatible docking ports"), VizTextDim, 8, false, Dw);
		P.TextAt(Dx, PlotY + 32.0f, FString::Printf(TEXT("RCS %s  rem %.1f s"), R.bHasRcs ? TEXT("READY") : TEXT("NONE"), R.RcsRemainingSec), VizTextDim, 8, false, Dw);
	}

	// Latch checklist.
	float Cy2 = PlotY + PlotH + 12.0f;
	P.TextAt(12.0f, Cy2, TEXT("LATCH CHECKLIST"), VizAccentYellow, 8, true, 160.0f);
	Cy2 += 15.0f;
	if (R.bHasPortPair)
	{
		auto CheckRow = [&](const TCHAR* Label, bool bOk, const FString& Value)
		{
			const FLinearColor Color = bOk ? VizAccentGreen : VizAccentOrange;
			P.Box(12.0f, Cy2 + 1.0f, 34.0f, 13.0f, bOk ? FLinearColor(0.03f, 0.12f, 0.07f, 0.95f) : FLinearColor(0.14f, 0.08f, 0.02f, 0.95f));
			P.Frame(12.0f, Cy2 + 1.0f, 34.0f, 13.0f, Color, 1.0f);
			P.TextCenter(12.0f, Cy2 + 2.0f, 34.0f, bOk ? TEXT("OK") : TEXT("NO"), Color, 7, true);
			P.TextAt(52.0f, Cy2, Label, VizTextMain, 8, false, 170.0f);
			P.TextAt(226.0f, Cy2, Value, Color, 8, false, P.W - 240.0f);
			Cy2 += 17.0f;
		};
		CheckRow(TEXT("PORT SIZES MATCH"), R.bSizeMatch, R.CheckSizeText);
		CheckRow(TEXT("RANGE < 0.40 m"), R.bRangeOk, R.CheckRangeText);
		CheckRow(TEXT("ALIGN < 5 deg"), R.bAlignOk, R.CheckAlignText);
		CheckRow(TEXT("CLOSING < 0.40 m/s"), R.bClosingOk, R.CheckClosingText);
		CheckRow(TEXT("TARGET PASSIVE"), R.bTargetPassive, R.bTargetPassive ? TEXT("yes") : TEXT("active"));
		CheckRow(TEXT("PORT FREE"), R.bPortFree, R.bPortFree ? TEXT("yes") : TEXT("occupied"));
	}
	else
	{
		P.TextAt(12.0f, Cy2, TEXT("No matching port pair between the two vessels."), VizTextFaint, 8, false, P.W - 24.0f);
	}
	PaintOverlayChips(P, 12.0f, P.H - 50.0f, { ECosmMapOverlay::TargetVectors, ECosmMapOverlay::DockPorts,
		ECosmMapOverlay::VesselOrbits, ECosmMapOverlay::Trail, ECosmMapOverlay::SoiRings });
	P.TextAt(12.0f, P.H - 24.0f, TEXT("Right-click / target selection in map; docking requires RCS and matching ports."), VizTextFaint, 7, false, P.W - 24.0f);
}

// --------------------------------------------------------------------------- AUTOPILOT

void SCosmVizPanelWidget::PaintAutopilot(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const
{
	const FCosmVizAutopilot& A = S.Autopilot;
	const FCosmVizVessel& V = S.Vessel;
	float Y = 36.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("PROGRAM  %s   [%s]"), *A.ProgramName, A.bOwnsControls ? TEXT("ONBOARD") : TEXT("MANUAL")), A.bOwnsControls ? VizAccentOrange : VizAccentCyan, 11, true, P.W - 24.0f);
	Y += 18.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("PHASE  %s   ELAPSED %s   NEXT %s"), *A.PhaseText, *VizDurationShort(A.ElapsedSec),
		A.NextEventSec > 0.0 ? *A.NextEventText : TEXT("--")), VizTextMain, 9, true, P.W - 24.0f);
	Y += 17.0f;
	P.TextAt(12.0f, Y, A.ProgramDetail, VizTextDim, 8, false, P.W - 24.0f);
	Y += 16.0f;
	// Ownership chips.
	{
		float Bx = 12.0f;
		auto Badge = [&](const TCHAR* Label, bool bOn)
		{
			const float Bw = 10.0f + FString(Label).Len() * 6.0f;
			P.Box(Bx, Y, Bw, 15.0f, bOn ? FLinearColor(0.08f, 0.16f, 0.10f, 0.95f) : FLinearColor(0.022f, 0.040f, 0.060f, 0.95f));
			P.Frame(Bx, Y, Bw, 15.0f, bOn ? VizAccentGreen : VizSoftBorder, 1.0f);
			P.TextCenter(Bx, Y + 2.0f, Bw, Label, bOn ? VizAccentGreen : VizTextFaint, 7, bOn);
			Bx += Bw + 4.0f;
		};
		Badge(TEXT("GUIDANCE"), A.bGuidanceTask);
		Badge(TEXT("SCRIPT"), A.bScript);
		Badge(TEXT("BURN"), A.bNodeBurn);
		Badge(TEXT("TRANSFER"), A.bAutoTransfer);
		Badge(TEXT("WARP"), A.bWarpToTarget);
		Y += 21.0f;
	}
	// Command card.
	P.Box(10.0f, Y, P.W - 20.0f, 58.0f, VizPanelBgAlt);
	P.TextAt(16.0f, Y + 4.0f, FString::Printf(TEXT("CMD THROTTLE %s   ACTUAL %.0f%%   SAS %s"),
		A.CommandThrottle >= 0.0 ? *FString::Printf(TEXT("%.0f%%"), 100.0 * A.CommandThrottle) : TEXT("manual"),
		100.0 * A.ActualThrottle, *V.SasLabel), VizTextMain, 8, false, P.W - 32.0f);
	P.TextAt(16.0f, Y + 18.0f, FString::Printf(TEXT("ATTITUDE ERROR %.1f deg   NEXT %s"),
		A.bHasAttitude ? A.AttitudeErrorDeg : -1.0, A.NextEventSec > 0.0 ? *VizTMinus(A.NextEventSec - S.Vessel.EpochSec) : TEXT("--")), VizTextDim, 8, false, P.W - 32.0f);
	P.TextAt(16.0f, Y + 32.0f, FString::Printf(TEXT("Q %.1f / %.0f kPa   ACCEL %.2f / %.1f g (max %.1f kPa / %.2f g)"),
		A.DynamicPressurePa / 1000.0, A.MaxQLimitPa / 1000.0, A.AccelMps2 / 9.80665, A.MaxGLimit,
		A.ObservedMaxQPa / 1000.0, A.ObservedMaxG), VizTextDim, 8, false, P.W - 32.0f);
	Y += 64.0f;

	// Envelope bars.
	P.Bar(140.0f, Y + 3.0f, P.W - 154.0f, 7.0f, BarFraction(A.DynamicPressurePa, A.MaxQLimitPa), VizAccentCyan);
	P.TextAt(12.0f, Y, TEXT("Q / MaxQ"), VizTextDim, 8, false, 124.0f);
	Y += 16.0f;
	P.Bar(140.0f, Y + 3.0f, P.W - 154.0f, 7.0f, BarFraction(A.AccelMps2 / 9.80665, A.MaxGLimit), VizAccentOrange);
	P.TextAt(12.0f, Y, TEXT("ACCEL / 4g"), VizTextDim, 8, false, 124.0f);
	Y += 18.0f;

	// Actuator authority.
	P.Line(12.0f, Y, P.W - 12.0f, Y, VizSoftBorder);
	Y += 5.0f;
	P.TextAt(12.0f, Y, TEXT("ACTUATOR AUTHORITY"), VizAccentCyan, 8, true, 200.0f);
	Y += 15.0f;
	{
		const double MaxTq = FMath::Max(A.MaxTorqueNm, 1.0);
		auto TqRow = [&](const TCHAR* Label, double Value)
		{
			P.TextAt(12.0f, Y, Label, VizTextDim, 8, false, 60.0f);
			P.Bar(70.0f, Y + 3.0f, 170.0f, 6.0f, static_cast<float>(FMath::Clamp(Value / MaxTq, 0.0, 1.0)), VizAccentCyan);
			P.TextAt(248.0f, Y, FString::Printf(TEXT("%.0f Nm"), Value), VizTextMain, 8, false, 90.0f);
			Y += 15.0f;
		};
		TqRow(TEXT("GIMBAL"), A.GimbalTorqueNm);
		TqRow(TEXT("RCS"), A.RcsTorqueNm);
		TqRow(TEXT("WHEEL"), A.WheelTorqueNm);
		P.TextAt(350.0f, Y - 45.0f, FString::Printf(TEXT("MAX %.0f Nm"), A.MaxTorqueNm), VizTextDim, 8, false, 160.0f);
		P.TextAt(350.0f, Y - 30.0f, FString::Printf(TEXT("WHEEL SAT %.0f%%"), 100.0 * A.WheelSaturation), A.WheelSaturation > 0.8 ? VizAccentRed : VizTextDim, 8, false, 160.0f);
		P.TextAt(350.0f, Y - 15.0f, FString::Printf(TEXT("NODE BURN %s"), A.bNodeBurnActive ? *FString::Printf(TEXT("%.0f%%"), 100.0 * A.NodeBurnProgress01) : TEXT("off")), VizTextDim, 8, false, 160.0f);
	}

	// Interlocks.
	P.TextAt(12.0f, Y, TEXT("INTERLOCKS"), VizAccentCyan, 8, true, 120.0f);
	Y += 15.0f;
	{
		float Bx = 12.0f;
		for (const TPair<FString, bool>& Check : A.Checks)
		{
			const FLinearColor Color = Check.Value ? VizAccentGreen : VizAccentRed;
			const float Bw = 22.0f + Check.Key.Len() * 5.6f;
			P.Box(Bx, Y, Bw, 17.0f, Check.Value ? FLinearColor(0.03f, 0.10f, 0.06f, 0.95f) : FLinearColor(0.13f, 0.04f, 0.04f, 0.95f));
			P.Frame(Bx, Y, Bw, 17.0f, Color, 1.0f);
			P.TextCenter(Bx, Y + 3.0f, Bw, FString::Printf(TEXT("%s %s"), Check.Value ? TEXT("OK") : TEXT("NO"), *Check.Key), Color, 7, true);
			Bx += Bw + 4.0f;
			if (Bx > P.W - 100.0f) { Bx = 12.0f; Y += 21.0f; }
		}
		Y += 22.0f;
	}
	if (!A.CommandReason.IsEmpty())
	{
		P.TextAt(12.0f, Y, A.CommandReason, VizAccentRed, 8, true, P.W - 24.0f);
		Y += 14.0f;
	}
	P.TextAt(12.0f, Y, FString::Printf(TEXT("WARP  %s"), *A.WarpText), VizTextDim, 8, false, P.W - 24.0f);
	Y += 13.0f;
	P.TextAt(12.0f, Y, FString::Printf(TEXT("SIGNAL  %s"), *A.SignalText), VizTextDim, 8, false, P.W - 24.0f);
	Y += 17.0f;

	// Event log.
	P.Line(12.0f, Y, P.W - 12.0f, Y, VizSoftBorder);
	Y += 5.0f;
	P.TextAt(12.0f, Y, TEXT("EVENT LOG"), VizAccentCyan, 8, true, 120.0f);
	Y += 14.0f;
	int32 Rows = 0;
	for (int32 I = FMath::Max(0, A.Recent.Num() - 8); I < A.Recent.Num() && Y < P.H - 46.0f; ++I)
	{
		const FCosmVizEvent& Ev = A.Recent[I];
		P.TextAt(12.0f, Y, FString::Printf(TEXT("%s  %s   %s"), *VizTMinus(FMath::Max(0.0, S.Vessel.EpochSec - Ev.EpochSec)), *Ev.Kind, *Ev.Text),
			Ev.bWarning ? VizAccentYellow : VizTextDim, 7, false, P.W - 24.0f);
		Y += 13.0f;
		++Rows;
	}
	if (Rows == 0)
	{
		P.TextAt(12.0f, Y, TEXT("No autopilot events yet"), VizTextFaint, 7, false, P.W - 24.0f);
	}

	// Safe actions footer.
	float Bx = 10.0f;
	auto Action = [&](const TCHAR* Label, float Wd, EVizAction Act, const FLinearColor& VizAccent, bool bEnabled)
	{
		P.Chip(Bx, P.H - 34.0f, Wd, 24.0f, Label, false, VizAccent, EHit::Action, Act, bEnabled);
		Bx += Wd + 4.0f;
	};
	Action(TEXT("TAKE OVER"), 78.0f, ActTakeOver, VizAccentCyan, A.bGuidanceTask || A.bNodeBurn || A.bScript || A.bAutoTransfer);
	Action(TEXT("CANCEL AUTOPILOT"), 120.0f, ActCancelAutopilot, VizAccentRed, A.bOwnsControls);
	Action(TEXT("STOP BURN"), 76.0f, ActStopBurn, VizAccentOrange, A.bNodeBurn);
	P.TextAt(300.0f, P.H - 28.0f, TEXT("safe actions - onboard limits stay active"), VizTextFaint, 7, false, P.W - 312.0f);
}

void SCosmVizPanelWidget::PaintAscent(FCosmVizPaint& P, const FCosmVisualizationSnapshot& S) const
{
	const FCosmVizAscent& A = S.Ascent;
	const ECosmDisplayUnitSystem Units = S.DisplayUnits;
	float Y = 36.0f;
	if (!A.bHasData)
	{
		P.TextAt(14.0f, Y, TEXT("NO ASCENT DATA"), VizTextDim, 11, true);
		Y += 22.0f;
		P.TextAt(14.0f, Y, TEXT("Start an ascent from the flight controls (ASCENT & LANDING) to record a profile."), VizTextDim, 8, false, P.W - 24.0f);
		return;
	}
	const FLinearColor StatusColor = A.bCompleted ? VizAccentGreen
		: (A.bFailed ? VizAccentRed : (A.bRunning ? VizAccentCyan : VizTextDim));
	P.TextAt(12.0f, Y, FString::Printf(TEXT("ASCENT  %s  |  %s  |  T+%.1fs  |  target %s"),
		*A.PhaseLabel, *A.ModeLabel, A.ElapsedSec,
		*CosmDisplayUnits::FormatLength(A.TargetAltitudeM, Units, Units == ECosmDisplayUnitSystem::SiBase ? 0 : 1)),
		StatusColor, 10, true, P.W - 24.0f);
	Y += 16.0f;
	if (A.bHasFinalOrbit)
	{
		P.TextAt(12.0f, Y, FString::Printf(TEXT("ORBIT  Pe %s x Ap %s   e %.4f   target error %+.1f m   (%s)"),
			*CosmDisplayUnits::FormatLength(A.FinalPeriapsisAltM, Units, 0),
			*CosmDisplayUnits::FormatLength(A.FinalApoapsisAltM, Units, 0),
			A.FinalEccentricity, A.OrbitAltitudeErrorM, *A.Reason), VizTextMain, 8, false, P.W - 24.0f);
	}
	else
	{
		P.TextAt(12.0f, Y, FString::Printf(TEXT("STATUS  %s"), A.Reason.IsEmpty() ? TEXT("running") : *A.Reason), VizTextDim, 8, false, P.W - 24.0f);
	}
	Y += 18.0f;

	// Loss decomposition.
	P.TextAt(12.0f, Y, TEXT("LOSS DECOMPOSITION  [m/s, scalar integrals along the flight path]"), VizAccentCyan, 8, true, P.W - 24.0f);
	Y += 15.0f;
	{
		struct FLossCell { const TCHAR* Label; double Value; FLinearColor Color; };
		const FLossCell Cells[] = {
			{ TEXT("IDEAL THRUST dV"), A.IdealDeltaVMps, VizTextMain },
			{ TEXT("GRAVITY LOSS"), A.GravityLossMps, VizAccentYellow },
			{ TEXT("DRAG LOSS"), A.DragLossMps, VizAccentOrange },
			{ TEXT("STEERING LOSS"), A.SteeringLossMps, VizAccentPurple },
		};
		const float CellW = (P.W - 24.0f) / 4.0f;
		for (int32 I = 0; I < 4; ++I)
		{
			const float Cx = 12.0f + I * CellW;
			P.TextAt(Cx, Y, Cells[I].Label, VizTextFaint, 7, false, CellW - 4.0f);
			P.TextAt(Cx, Y + 12.0f, FString::Printf(TEXT("%.0f"), Cells[I].Value), Cells[I].Color, 12, true, CellW - 4.0f);
		}
	}
	Y += 36.0f;

	// Constraint peaks and times.
	P.TextAt(12.0f, Y, TEXT("CONSTRAINT PEAKS & TIME"), VizAccentCyan, 8, true, P.W - 24.0f);
	Y += 15.0f;
	{
		auto Row = [&P, &Y](const TCHAR* Label, const FString& Value, double AbsEpochSec, double StartSec, const TCHAR* Verdict, const FLinearColor& VerdictColor)
		{
			P.TextAt(12.0f, Y, Label, VizTextDim, 8, false, 118.0f);
			P.TextAt(132.0f, Y, Value, VizTextMain, 8, true, 100.0f);
			P.TextAt(238.0f, Y, FString::Printf(TEXT("@ T+%.1f s"), AbsEpochSec > 0.0 ? AbsEpochSec - StartSec : 0.0), VizTextDim, 8, false, 80.0f);
			P.TextAt(324.0f, Y, Verdict, VerdictColor, 8, true, P.W - 336.0f);
			Y += 15.0f;
		};
		const FLinearColor QColor = A.bMaxQExceeded ? VizAccentRed : VizAccentGreen;
		const FLinearColor GColor = A.bMaxGExceeded ? VizAccentRed : VizAccentGreen;
		Row(TEXT("MAX Q"), FString::Printf(TEXT("%.1f / %.1f kPa"), A.MaxDynamicPressurePa / 1000.0, A.MaxQLimitPa / 1000.0),
			A.MaxDynamicPressureTimeSec, A.StartTimeSec, A.bMaxQExceeded ? TEXT("EXCEEDED") : TEXT("OK"), QColor);
		Row(TEXT("MAX ACCEL"), FString::Printf(TEXT("%.2f / %.1f g"), A.MaxAccelerationG, A.MaxGLimit),
			A.MaxAccelerationTimeSec, A.StartTimeSec, A.bMaxGExceeded ? TEXT("EXCEEDED") : TEXT("OK"), GColor);
		Row(TEXT("MAX AoA"), FString::Printf(TEXT("%.1f deg"), A.MaxAngleOfAttackDeg),
			A.MaxAngleOfAttackTimeSec, A.StartTimeSec, TEXT("MONITORED"), VizTextDim);
		Row(TEXT("MAX q*alpha"), FString::Printf(TEXT("%.0f Pa*deg"), A.MaxQAlphaPaDeg),
			A.MaxQAlphaTimeSec, A.StartTimeSec, TEXT("MONITORED"), VizTextDim);
	}
	Y += 4.0f;

	// PSG-style ascent chart: flown track vs current projection vs target (pad reference).
	P.TextAt(12.0f, Y, FString::Printf(TEXT("ASCENT PROFILE vs T+ s   [FLOWN cyan | CURRENT PROJECTION yellow | PAD/TARGET %s green]"),
		CosmDisplayUnits::LengthUnit(Units)), VizAccentCyan, 8, true, P.W - 24.0f);
	Y += 15.0f;
	const float ChartX = 12.0f;
	const float ChartY = Y;
	const float ChartW = P.W - 24.0f;
	const float ChartH = 148.0f;
	P.Box(ChartX, ChartY, ChartW, ChartH, VizTrackColor);
	P.Frame(ChartX, ChartY, ChartW, ChartH, VizSoftBorder * 0.8f, 1.0f);
	{
		float MaxT = FMath::Max(static_cast<float>(A.ElapsedSec), 10.0f);
		float MaxAlt = static_cast<float>(FMath::Max(A.TargetAltitudeM, 1000.0));
		for (const FVector2D& Pt : A.AltitudeProfile) { MaxT = FMath::Max(MaxT, static_cast<float>(Pt.X)); MaxAlt = FMath::Max(MaxAlt, static_cast<float>(Pt.Y)); }
		for (const FVector2D& Pt : A.CurrentProjectionAlt) { MaxT = FMath::Max(MaxT, static_cast<float>(Pt.X)); MaxAlt = FMath::Max(MaxAlt, static_cast<float>(Pt.Y)); }
		MaxT = FMath::Max(MaxT, 1.0f);
		MaxAlt = FMath::Max(MaxAlt, 1.0f);
		auto MapPt = [&](const FVector2D& Pt)
		{
			return FVector2d(ChartX + 3.0f + FMath::Clamp(static_cast<float>(Pt.X) / MaxT, 0.0f, 1.0f) * (ChartW - 6.0f),
				ChartY + ChartH - 3.0f - FMath::Clamp(static_cast<float>(Pt.Y) / MaxAlt, 0.0f, 1.0f) * (ChartH - 6.0f));
		};
		// Target altitude reference line (Pad/target baseline).
		const float TargetYPos = ChartY + ChartH - 3.0f - FMath::Clamp(static_cast<float>(A.TargetAltitudeM) / MaxAlt, 0.0f, 1.0f) * (ChartH - 6.0f);
		P.Line(ChartX + 2.0f, TargetYPos, ChartX + ChartW - 2.0f, TargetYPos, FLinearColor(0.35f, 0.85f, 0.55f, 0.75f), 1.0f);
		auto DrawSeries = [&](const TArray<FVector2D>& Points, const FLinearColor& Color, float Thickness)
		{
			TArray<FVector2d> Screen;
			Screen.Reserve(Points.Num());
			for (const FVector2D& Pt : Points) { Screen.Add(MapPt(Pt)); }
			P.Polyline(Screen, Color, Thickness);
		};
		DrawSeries(A.CurrentProjectionAlt, VizAccentYellow, 1.2f);
		DrawSeries(A.AltitudeProfile, VizAccentCyan, 1.8f);
		// Mode-change markers (phase boundaries).
		for (const FCosmVizEvent& Ev : A.ModeEvents)
		{
			const float EvT = static_cast<float>(FMath::Max(0.0, Ev.EpochSec - A.StartTimeSec));
			if (EvT <= 0.0f || EvT > MaxT) { continue; }
			const float Ex = ChartX + 3.0f + (EvT / MaxT) * (ChartW - 6.0f);
			P.Line(Ex, ChartY + 2.0f, Ex, ChartY + ChartH - 2.0f, FLinearColor(0.55f, 0.65f, 0.85f, 0.45f), 1.0f);
			P.TextAt(Ex + 2.0f, ChartY + 3.0f, Ev.Text, VizTextFaint, 7, false, 96.0f);
		}
		// Peak constraint markers.
		auto PeakMarker = [&](double AbsEpoch, const FLinearColor& Color, const TCHAR* Label)
		{
			const float EvT = static_cast<float>(AbsEpoch > 0.0 ? AbsEpoch - A.StartTimeSec : 0.0);
			if (EvT < 0.0f || EvT > MaxT) { return; }
			const float Ex = ChartX + 3.0f + (EvT / MaxT) * (ChartW - 6.0f);
			P.Box(Ex - 2.0f, ChartY + ChartH - 4.0f, 4.0f, 4.0f, Color);
			P.TextAt(Ex + 3.0f, ChartY + ChartH - 12.0f, Label, Color, 7, true, 30.0f);
		};
		PeakMarker(A.MaxDynamicPressureTimeSec, VizAccentOrange, TEXT("Q"));
		PeakMarker(A.MaxAccelerationTimeSec, VizAccentPurple, TEXT("G"));
		P.TextAt(ChartX + 4.0f, ChartY + 3.0f, FString::Printf(TEXT("ALT max %s   T+%.0f s"),
			*CosmDisplayUnits::FormatLength(MaxAlt, Units, 0), MaxT), VizTextFaint, 7, false, 220.0f);
	}
	Y += ChartH + 8.0f;

	// Mode updates / planning log.
	P.TextAt(12.0f, Y, TEXT("MODE UPDATES / PLANNING LOG"), VizAccentCyan, 8, true, P.W - 24.0f);
	Y += 14.0f;
	const int32 First = FMath::Max(0, A.ModeEvents.Num() - 6);
	for (int32 I = First; I < A.ModeEvents.Num() && Y < P.H - 26.0f; ++I)
	{
		const FCosmVizEvent& Ev = A.ModeEvents[I];
		P.TextAt(12.0f, Y, FString::Printf(TEXT("T+%.1f s"), FMath::Max(0.0, Ev.EpochSec - A.StartTimeSec)), VizAccentGreen, 8, true, 64.0f);
		P.TextAt(82.0f, Y, Ev.Text, VizTextDim, 8, false, P.W - 94.0f);
		Y += 14.0f;
	}
	P.TextAt(12.0f, P.H - 18.0f,
		TEXT("Pad reference: target orbit line + ideal thrust budget; current projection is ballistic, not a powered re-plan."),
		VizTextFaint, 7, false, P.W - 24.0f);
}

void SCosmVizPanelWidget::SetCollapsedFromHost(bool bInCollapsed)
{
	bCollapsed = bInCollapsed;
	Invalidate(EInvalidateWidgetReason::Paint);
}
