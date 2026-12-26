#include "SCosmTransferPlanner.h"

#include "CosmPlayerController.h"
#include "CosmTransferCandidates.h"
#include "Engine/Engine.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SOverlay.h"

namespace
{
	const FLinearColor WindowBg(0.010f, 0.018f, 0.032f, 0.985f);
	const FLinearColor PlanPanelBg(0.014f, 0.028f, 0.048f, 0.98f);
	const FLinearColor PanelBgAlt(0.020f, 0.040f, 0.066f, 0.97f);
	const FLinearColor PlanPanelBorder(0.10f, 0.30f, 0.52f, 0.92f);
	const FLinearColor SoftBorder(0.12f, 0.22f, 0.34f, 0.75f);
	const FLinearColor PlanTextMain(0.86f, 0.93f, 1.0f, 1.0f);
	const FLinearColor PlanTextDim(0.56f, 0.69f, 0.83f, 1.0f);
	const FLinearColor TextFaint(0.36f, 0.47f, 0.60f, 1.0f);
	const FLinearColor AccentCyan(0.24f, 0.82f, 1.0f, 1.0f);
	const FLinearColor AccentGreen(0.36f, 1.0f, 0.62f, 1.0f);
	const FLinearColor AccentYellow(1.0f, 0.84f, 0.34f, 1.0f);
	const FLinearColor AccentOrange(1.0f, 0.62f, 0.24f, 1.0f);
	const FLinearColor AccentRed(1.0f, 0.36f, 0.34f, 1.0f);
	const FLinearColor AccentPurple(0.80f, 0.62f, 1.0f, 1.0f);
	const FLinearColor PinAColor(0.34f, 0.86f, 1.0f, 1.0f);
	const FLinearColor PinBColor(1.0f, 0.72f, 0.28f, 1.0f);
	const FLinearColor RowBgA(0.016f, 0.030f, 0.050f, 0.90f);
	const FLinearColor RowBgB(0.020f, 0.036f, 0.058f, 0.90f);
	const FLinearColor RowHover(0.050f, 0.105f, 0.165f, 0.98f);
	const FLinearColor RowSelected(0.040f, 0.180f, 0.125f, 0.98f);
	const FLinearColor RowPreview(0.150f, 0.095f, 0.040f, 0.92f);
	const FLinearColor RowOverBudget(0.150f, 0.050f, 0.055f, 0.92f);

	// Panel geometry (logical pixels at 1.0 application scale).
	constexpr double PanelW = 900.0;
	constexpr double PanelH = 620.0;
	constexpr double PadX = 10.0;
	constexpr double InnerW = PanelW - 2.0 * PadX;
	constexpr double TabBarY = 52.0;
	constexpr double TabBarH = 22.0;
	constexpr double InfoRowY = 80.0;
	constexpr double OptionRow1Y = 102.0;
	constexpr double OptionRow2Y = 126.0;
	constexpr double OptionRow3Y = 150.0;
	constexpr double OptionRowH = 21.0;
	constexpr double TableHeaderY = 175.0;
	constexpr double TableHeaderH = 17.0;
	constexpr double RowsTop = 194.0;
	constexpr double RowH = 24.0;
	constexpr int32 VisibleRows = 8;
	constexpr double RowsHeight = RowH * VisibleRows;
	constexpr double DetailsTop = 391.0;
	constexpr double FooterY = 583.0;
	constexpr double FooterH = 27.0;
	constexpr double DetailsBottom = FooterY - 5.0;

	// Candidate table columns.
	constexpr double ColRankX = 16.0;
	constexpr double ColRankW = 24.0;
	constexpr double ColTagsX = 42.0;
	constexpr double ColTagsW = 90.0;
	constexpr double ColTypeX = 134.0;
	constexpr double ColTypeW = 112.0;
	constexpr double ColTplusX = 248.0;
	constexpr double ColTplusW = 72.0;
	constexpr double ColTofX = 322.0;
	constexpr double ColTofW = 72.0;
	constexpr double ColArrX = 396.0;
	constexpr double ColArrW = 116.0;
	constexpr double ColDvX = 514.0;
	constexpr double ColDvW = 136.0;
	constexpr double ColMarginX = 652.0;
	constexpr double ColMarginW = 52.0;
	constexpr double ColBurnsX = 702.0;
	constexpr double ColBurnsW = 46.0;
	constexpr double ColStatusX = 750.0;
	constexpr double ColStatusW = 88.0;
	constexpr double ColPinX = 840.0;
	constexpr double ColPinW = 48.0;

	const TCHAR* SortNames[] = { TEXT("BEST"), TEXT("DV"), TEXT("T+"), TEXT("TOF"), TEXT("MARGIN") };
	const TCHAR* FilterNames[] = { TEXT("ALL"), TEXT("EXEC"), TEXT("READY"), TEXT("PINNED") };

	FVector2D MeasureText(const FString& Text, const FSlateFontInfo& Font)
	{
		if (!FSlateApplication::IsInitialized())
		{
			return FVector2D(Text.Len() * Font.Size * 0.5, Font.Size);
		}
		const TSharedRef<FSlateFontMeasure> Measure =
			FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return Measure->Measure(Text, Font);
	}

	FString ClipText(const FString& Text, const FSlateFontInfo& Font, double MaxWidth)
	{
		if (Text.IsEmpty())
		{
			return Text;
		}
		if (MaxWidth <= 0.0)
		{
			return FString();
		}
		if (MeasureText(Text, Font).X <= MaxWidth)
		{
			return Text;
		}
		const TSharedRef<FSlateFontMeasure> Measure =
			FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		FString Out = Text;
		while (Out.Len() > 1 && Measure->Measure(Out + TEXT("..."), Font).X > MaxWidth)
		{
			Out.LeftChopInline(1);
		}
		return Out + TEXT("...");
	}

	FString FormatCompactDuration(double Seconds)
	{
		if (!FMath::IsFinite(Seconds))
		{
			return TEXT("--");
		}
		const double S = FMath::Abs(Seconds);
		if (S < 1.0)
		{
			return Seconds < 0.0 ? TEXT("NOW") : TEXT("1s");
		}
		if (S < 60.0)
		{
			return FString::Printf(TEXT("%.0fs"), S);
		}
		if (S < 3600.0)
		{
			return FString::Printf(TEXT("%dm %02ds"),
				FMath::FloorToInt(S / 60.0), FMath::FloorToInt(FMath::Fmod(S, 60.0)));
		}
		if (S < 86400.0)
		{
			const int32 Hours = FMath::FloorToInt(S / 3600.0);
			const int32 Minutes = FMath::FloorToInt(FMath::Fmod(S, 3600.0) / 60.0);
			if (Hours >= 100)
			{
				return FString::Printf(TEXT("%dh"), Hours);
			}
			return FString::Printf(TEXT("%dh %02dm"), Hours, Minutes);
		}
		const int32 Days = FMath::FloorToInt(S / 86400.0);
		const int32 Hours = FMath::FloorToInt(FMath::Fmod(S, 86400.0) / 3600.0);
		return FString::Printf(TEXT("%dd %02dh"), Days, Hours);
	}

	FString KindText(ECosmTransferCandidateKind Kind)
	{
		switch (Kind)
		{
		case ECosmTransferCandidateKind::Hohmann: return TEXT("HOHMANN");
		case ECosmTransferCandidateKind::LambertShort: return TEXT("LAMBERT SHORT");
		case ECosmTransferCandidateKind::LambertLong: return TEXT("LAMBERT LONG");
		default: return TEXT("?");
		}
	}

	FLinearColor KindColor(ECosmTransferCandidateKind Kind)
	{
		switch (Kind)
		{
		case ECosmTransferCandidateKind::Hohmann: return PlanTextDim;
		case ECosmTransferCandidateKind::LambertShort: return AccentCyan;
		case ECosmTransferCandidateKind::LambertLong: return AccentPurple;
		default: return PlanTextDim;
		}
	}

	FString StatusText(const FCosmTransferCandidate& Candidate, FLinearColor& OutColor)
	{
		if (Candidate.bStale)
		{
			OutColor = FLinearColor(0.82f, 0.62f, 0.62f, 1.0f);
			return TEXT("STALE");
		}
		if (!Candidate.bExecutable)
		{
			OutColor = AccentOrange;
			return TEXT("PREVIEW");
		}
		switch (Candidate.Feasibility)
		{
		case ECosmTransferFeasibility::Ready:
			OutColor = AccentGreen;
			return TEXT("READY");
		case ECosmTransferFeasibility::Tight:
			OutColor = AccentYellow;
			return TEXT("TIGHT");
		case ECosmTransferFeasibility::Insufficient:
			OutColor = AccentRed;
			return TEXT("OVER BUDGET");
		case ECosmTransferFeasibility::NeedsFix:
			OutColor = AccentOrange;
			return TEXT("FIX ORBIT");
		default:
			OutColor = TextFaint;
			return TEXT("INVALID");
		}
	}

	FString RowTags(const FCosmTransferCandidate& Candidate, int32 PinIndex)
	{
		TArray<FString> Parts;
		if (PinIndex == 0) { Parts.Add(TEXT("PIN A")); }
		else if (PinIndex == 1) { Parts.Add(TEXT("PIN B")); }
		if (Candidate.bStale) { Parts.Add(TEXT("STALE")); }
		if (Candidate.bRecommended) { Parts.Add(TEXT("REC")); }
		if (Candidate.Tags.Contains(TEXT("FASTEST"))) { Parts.Add(TEXT("FAST")); }
		if (Candidate.CaptureMode == ECosmTransferCaptureMode::DirectCircular) { Parts.Add(TEXT("DIRECT")); }
		if (Candidate.CaptureMode == ECosmTransferCaptureMode::EllipseOnly) { Parts.Add(TEXT("ELLIPSE")); }
		if (Candidate.Feasibility == ECosmTransferFeasibility::Tight) { Parts.Add(TEXT("TIGHT")); }
		if (Candidate.Feasibility == ECosmTransferFeasibility::Insufficient) { Parts.Add(TEXT("OVER")); }
		if (!Candidate.bExecutable) { Parts.Add(TEXT("PREVIEW")); }
		if (Parts.IsEmpty())
		{
			return TEXT("-");
		}
		return FString::Join(Parts, TEXT(" "));
	}

	FLinearColor RowTagColor(const FCosmTransferCandidate& Candidate, int32 PinIndex)
	{
		if (PinIndex == 0) { return PinAColor; }
		if (PinIndex == 1) { return PinBColor; }
		if (Candidate.bStale) { return FLinearColor(0.82f, 0.62f, 0.62f, 1.0f); }
		if (Candidate.bRecommended) { return AccentGreen; }
		if (Candidate.Feasibility == ECosmTransferFeasibility::Insufficient) { return AccentRed; }
		if (!Candidate.bExecutable) { return AccentOrange; }
		if (Candidate.Feasibility == ECosmTransferFeasibility::Tight) { return AccentYellow; }
		return PlanTextDim;
	}

	FString ArrivalOrbitText(const FCosmTransferCandidate& Candidate)
	{
		const double Surface = Candidate.TargetSurfaceRadiusM;
		const double PeKm = FMath::Max(0.0, Candidate.ArrivalPeriapsisM - Surface) / 1000.0;
		const double ApKm = FMath::Max(0.0, Candidate.ArrivalApoapsisM - Surface) / 1000.0;
		if (Candidate.ArrivalEccentricity < 0.005 || FMath::Abs(ApKm - PeKm) < 1.0)
		{
			return FString::Printf(TEXT("%.0f km circ"), PeKm);
		}
		return FString::Printf(TEXT("%.0f x %.0f km"), PeKm, ApKm);
	}
}

// ---------------------------------------------------------------------------
// SCosmTransferPlannerPanel
// ---------------------------------------------------------------------------

void SCosmTransferPlannerPanel::Construct(const FArguments& InArgs)
{
	Controller = InArgs._Controller;
	Host = InArgs._Host;
	SetCanTick(false);
}

void SCosmTransferPlannerPanel::ClearHover()
{
	if (!LastHoveredRowKey.IsEmpty())
	{
		LastHoveredRowKey.Reset();
		if (ACosmPlayerController* PC = Controller.Get())
		{
			PC->SetHoveredTransferCandidate(FString());
		}
	}
}

void SCosmTransferPlannerPanel::UpdateHoverFromPoint(const FVector2D& LocalPoint)
{
	FString RowKey;
	for (int32 Index = HitRegions.Num() - 1; Index >= 0; --Index)
	{
		const FHitRegion& Region = HitRegions[Index];
		if (Region.Type == EHitType::Row && Region.Rect.IsInside(LocalPoint))
		{
			RowKey = Region.Key;
			break;
		}
	}
	if (RowKey != LastHoveredRowKey)
	{
		LastHoveredRowKey = RowKey;
		if (ACosmPlayerController* PC = Controller.Get())
		{
			PC->SetHoveredTransferCandidate(RowKey);
		}
	}
}

void SCosmTransferPlannerPanel::HandleHit(const FHitRegion& Hit)
{
	ACosmPlayerController* PC = Controller.Get();
	if (!PC)
	{
		return;
	}
	FCosmTransferSearchOptions Options = PC->GetTransferSearchOptions();
	bool bOptionsChanged = true;
	switch (Hit.Type)
	{
	case EHitType::Close:
		PC->CloseTransferPlanner();
		return;
	case EHitType::Replan:
		PC->ReplanTransfer();
		break;
	case EHitType::TabPlan:
		ActivePage = EPage::Plan;
		break;
	case EHitType::TabTrack:
		ActivePage = EPage::Track;
		break;
	case EHitType::TabPorkchop:
		ActivePage = EPage::Porkchop;
		if (!PC->IsPorkchopComputed())
		{
			PorkchopSelectedDep = -1;
			PorkchopSelectedTof = -1;
			PC->ComputePorkchop();
		}
		bOptionsChanged = false;
		break;
	case EHitType::PorkchopCell:
	{
		FString DepText, TofText;
		if (Hit.Key.Split(TEXT("|"), &DepText, &TofText))
		{
			PorkchopSelectedDep = FCString::Atoi(*DepText);
			PorkchopSelectedTof = FCString::Atoi(*TofText);
		}
		bOptionsChanged = false;
		break;
	}
	case EHitType::PorkchopRecompute:
		PorkchopSelectedDep = -1;
		PorkchopSelectedTof = -1;
		PC->ComputePorkchop();
		bOptionsChanged = false;
		break;
	case EHitType::ExportPlan:
		PC->CosmExportPlan();
		bOptionsChanged = false;
		break;
	case EHitType::BackToPlan:
		ActivePage = EPage::Plan;
		break;
	case EHitType::Row:
		PC->SelectTransferCandidate(Hit.Key);
		break;
	case EHitType::Pin:
		PC->TogglePinTransferCandidate(Hit.Key);
		break;
	case EHitType::WindowsMinus:
		Options.WindowCount = FMath::Clamp(Options.WindowCount - 1, 1, 6);
		break;
	case EHitType::WindowsPlus:
		Options.WindowCount = FMath::Clamp(Options.WindowCount + 1, 1, 6);
		break;
	case EHitType::TofMinus:
		Options.TofSamples = FMath::Clamp(Options.TofSamples - 1, 2, 10);
		break;
	case EHitType::TofPlus:
		Options.TofSamples = FMath::Clamp(Options.TofSamples + 1, 2, 10);
		break;
	case EHitType::MaxMinus:
		Options.MaxCandidates = FMath::Clamp(Options.MaxCandidates - 2, 4, 24);
		break;
	case EHitType::MaxPlus:
		Options.MaxCandidates = FMath::Clamp(Options.MaxCandidates + 2, 4, 24);
		break;
	case EHitType::TofMinMinus:
		Options.TofMinFactor = FMath::Clamp(
			FMath::RoundToFloat((Options.TofMinFactor - 0.05) * 100.0f) / 100.0f, 0.25, 1.50);
		break;
	case EHitType::TofMinPlus:
		Options.TofMinFactor = FMath::Clamp(
			FMath::RoundToFloat((Options.TofMinFactor + 0.05) * 100.0f) / 100.0f, 0.25, 1.50);
		break;
	case EHitType::TofMaxMinus:
		Options.TofMaxFactor = FMath::Clamp(
			FMath::RoundToFloat((Options.TofMaxFactor - 0.05) * 100.0f) / 100.0f, 0.40, 3.00);
		break;
	case EHitType::TofMaxPlus:
		Options.TofMaxFactor = FMath::Clamp(
			FMath::RoundToFloat((Options.TofMaxFactor + 0.05) * 100.0f) / 100.0f, 0.40, 3.00);
		break;
	case EHitType::ReserveMinus:
		Options.BudgetReserveFraction = FMath::Clamp(
			FMath::RoundToFloat((Options.BudgetReserveFraction - 0.01f) * 100.0f) / 100.0f, 0.0f, 0.20f);
		break;
	case EHitType::ReservePlus:
		Options.BudgetReserveFraction = FMath::Clamp(
			FMath::RoundToFloat((Options.BudgetReserveFraction + 0.01f) * 100.0f) / 100.0f, 0.0f, 0.20f);
		break;
	case EHitType::TargetAltMinus:
		Options.TargetAltitudeM = Options.TargetAltitudeM <= 1.0
			? 0.0
			: FMath::Max(0.0, Options.TargetAltitudeM - 50000.0);
		break;
	case EHitType::TargetAltPlus:
		Options.TargetAltitudeM = Options.TargetAltitudeM < 1.0
			? 50000.0
			: FMath::Min(2000000.0, Options.TargetAltitudeM + 50000.0);
		break;
	case EHitType::LongToggle:
		Options.bIncludeLongWay = !Options.bIncludeLongWay;
		break;
	case EHitType::CaptureToggle:
		Options.bIncludeCaptureVariants = !Options.bIncludeCaptureVariants;
		break;
	case EHitType::LambertToggle:
		Options.bIncludeLambert = !Options.bIncludeLambert;
		break;
	case EHitType::SortCycle:
		SortMode = (SortMode + 1) % 5;
		ScrollOffset = 0;
		bOptionsChanged = false;
		break;
	case EHitType::FilterCycle:
		FilterMode = (FilterMode + 1) % 4;
		ScrollOffset = 0;
		bOptionsChanged = false;
		break;
	case EHitType::Start:
		if (PC->StartSelectedTransferCandidate())
		{
			ActivePage = EPage::Track;
		}
		bOptionsChanged = false;
		break;
	case EHitType::Warp:
		PC->WarpToSelectedTransferWindow();
		bOptionsChanged = false;
		break;
	case EHitType::Abort:
		PC->DisableAutoTransfer();
		bOptionsChanged = false;
		break;
	default:
		bOptionsChanged = false;
		break;
	}
	if (bOptionsChanged)
	{
		PC->SetTransferSearchOptions(Options);
	}
	Invalidate(EInvalidateWidgetReason::Paint);
}

int32 SCosmTransferPlannerPanel::OnPaint(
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

	HitRegions.Reset();
	VisibleKeys.Reset();
	const ACosmPlayerController* PC = Controller.Get();
	if (!PC)
	{
		return LayerId;
	}

	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
	auto Fill = [&](double X, double Y, double W, double H, const FLinearColor& Color)
	{
		if (W <= 0.0 || H <= 0.0)
		{
			return;
		}
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
			AllottedGeometry.ToPaintGeometry(FVector2D(W, H), FSlateLayoutTransform(FVector2D(X, Y))),
			White, ESlateDrawEffect::None, Color);
	};
	auto Stroke = [&](double X, double Y, double W, double H, const FLinearColor& Color, double Thickness = 1.0)
	{
		Fill(X, Y, W, Thickness, Color);
		Fill(X, Y + H - Thickness, W, Thickness, Color);
		Fill(X, Y, Thickness, H, Color);
		Fill(X + W - Thickness, Y, Thickness, H, Color);
	};
	auto LabelLeft = [&](double X, double Y, double W, double H, const FString& Text, int32 FontSize, bool bBold, const FLinearColor& Color)
	{
		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(bBold ? TEXT("Bold") : TEXT("Regular"), FontSize);
		const FString Clipped = ClipText(Text, Font, W);
		if (Clipped.IsEmpty())
		{
			return;
		}
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(FVector2D(W, H), FSlateLayoutTransform(FVector2D(X, Y))),
			Clipped, Font, ESlateDrawEffect::None, Color);
	};
	auto LabelRight = [&](double X, double Y, double W, double H, const FString& Text, int32 FontSize, bool bBold, const FLinearColor& Color)
	{
		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(bBold ? TEXT("Bold") : TEXT("Regular"), FontSize);
		const FString Clipped = ClipText(Text, Font, W);
		if (Clipped.IsEmpty())
		{
			return;
		}
		const double TextW = FMath::Min<double>(MeasureText(Clipped, Font).X, W);
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(FVector2D(W, H), FSlateLayoutTransform(FVector2D(X + W - TextW, Y))),
			Clipped, Font, ESlateDrawEffect::None, Color);
	};
	auto LabelCenter = [&](double X, double Y, double W, double H, const FString& Text, int32 FontSize, bool bBold, const FLinearColor& Color)
	{
		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(bBold ? TEXT("Bold") : TEXT("Regular"), FontSize);
		const FString Clipped = ClipText(Text, Font, W);
		if (Clipped.IsEmpty())
		{
			return;
		}
		const double TextW = FMath::Min<double>(MeasureText(Clipped, Font).X, W);
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(FVector2D(W, H), FSlateLayoutTransform(FVector2D(X + (W - TextW) * 0.5, Y))),
			Clipped, Font, ESlateDrawEffect::None, Color);
	};
	auto AddHit = [&](double X, double Y, double W, double H, EHitType Type, const FString& Key = FString())
	{
		FHitRegion Region;
		Region.Rect = FBox2D(FVector2D(X, Y), FVector2D(X + W, Y + H));
		Region.Type = Type;
		Region.Key = Key;
		HitRegions.Add(Region);
	};
	auto IsMouseOver = [&](double X, double Y, double W, double H)
	{
		return bMouseInside && LastMouseLocal.X >= X && LastMouseLocal.X <= X + W
			&& LastMouseLocal.Y >= Y && LastMouseLocal.Y <= Y + H;
	};
	auto Button = [&](double X, double Y, double W, double H, const FString& Text, bool bEnabled,
		const FLinearColor& PlanAccent, EHitType Type, const FString& Key = FString())
	{
		const bool bHover = bEnabled && IsMouseOver(X, Y, W, H);
		FLinearColor FillColor = bEnabled
			? FLinearColor(PlanAccent.R * 0.13f + 0.018f, PlanAccent.G * 0.13f + 0.024f, PlanAccent.B * 0.13f + 0.040f, 0.97f)
			: FLinearColor(0.034f, 0.048f, 0.068f, 0.90f);
		if (bHover)
		{
			FillColor = FLinearColor(PlanAccent.R * 0.24f + 0.030f, PlanAccent.G * 0.24f + 0.036f, PlanAccent.B * 0.24f + 0.052f, 0.98f);
		}
		Fill(X, Y, W, H, FillColor);
		Stroke(X, Y, W, H,
			bEnabled ? FLinearColor(PlanAccent.R, PlanAccent.G, PlanAccent.B, 0.85f) : FLinearColor(0.16f, 0.22f, 0.30f, 0.70f), 1.0);
		if (bEnabled)
		{
			Fill(X + 1.0, Y + 1.0, W - 2.0, 1.0, FLinearColor(PlanAccent.R, PlanAccent.G, PlanAccent.B, 0.50f));
		}
		const int32 ButtonFont = H <= 22.0 ? 9 : 10;
		LabelCenter(X, Y + (H - 14.0) * 0.5, W, 15.0, Text, ButtonFont, true, bEnabled ? PlanTextMain : TextFaint);
		if (Type != EHitType::None)
		{
			AddHit(X, Y, W, H, Type, Key);
		}
	};
	auto ToggleChip = [&](double X, double Y, double W, double H, const FString& Text, bool bOn,
		const FLinearColor& PlanAccent, EHitType Type)
	{
		const bool bHover = IsMouseOver(X, Y, W, H);
		const FLinearColor FillColor = bOn
			? FLinearColor(PlanAccent.R * 0.17f + 0.012f, PlanAccent.G * 0.17f + 0.022f, PlanAccent.B * 0.17f + 0.040f, 0.96f)
			: (bHover ? RowHover : FLinearColor(0.024f, 0.040f, 0.060f, 0.94f));
		Fill(X, Y, W, H, FillColor);
		Stroke(X, Y, W, H, bOn ? FLinearColor(PlanAccent.R, PlanAccent.G, PlanAccent.B, 0.80f) : SoftBorder, 1.0);
		const double MarkW = 14.0;
		Fill(X + 5.0, Y + 5.0, 11.0, 11.0, bOn ? FLinearColor(PlanAccent.R, PlanAccent.G, PlanAccent.B, 0.92f) : FLinearColor(0.05f, 0.08f, 0.11f, 0.9f));
		Stroke(X + 5.0, Y + 5.0, 11.0, 11.0, bOn ? PlanAccent : SoftBorder, 1.0);
		if (bOn)
		{
			LabelCenter(X + 5.0, Y + 4.0, 11.0, 12.0, TEXT("x"), 8, true, FLinearColor(0.02f, 0.05f, 0.08f, 1.0f));
		}
		LabelLeft(X + 21.0, Y + 3.5, W - 25.0, 14.0, Text, 9, true, bOn ? PlanTextMain : PlanTextDim);
		AddHit(X, Y, W, H, Type);
	};
	auto Spinner = [&](double X, double Y, const FString& Name, int32 Value, EHitType MinusType, EHitType PlusType, int32 LabelW)
	{
		LabelLeft(X, Y + 3.5, LabelW, 14.0, Name, 9, true, PlanTextDim);
		const double MinusX = X + LabelW + 2.0;
		Button(MinusX, Y + 1.0, 19.0, OptionRowH - 2.0, TEXT("-"), true, AccentCyan, MinusType);
		LabelCenter(MinusX + 20.0, Y + 3.5, 22.0, 14.0, FString::Printf(TEXT("%d"), Value), 10, true, PlanTextMain);
		Button(MinusX + 43.0, Y + 1.0, 19.0, OptionRowH - 2.0, TEXT("+"), true, AccentCyan, PlusType);
	};
	auto SpinnerText = [&](double X, double Y, const FString& Name, const FString& ValueText,
		EHitType MinusType, EHitType PlusType, double LabelW, double ValueW)
	{
		LabelLeft(X, Y + 3.5, LabelW, 14.0, Name, 9, true, PlanTextDim);
		const double MinusX = X + LabelW + 2.0;
		Button(MinusX, Y + 1.0, 19.0, OptionRowH - 2.0, TEXT("-"), true, AccentCyan, MinusType);
		LabelCenter(MinusX + 20.0, Y + 3.5, ValueW, 14.0, ValueText, 9, true, PlanTextMain);
		Button(MinusX + 20.0 + ValueW + 1.0, Y + 1.0, 19.0, OptionRowH - 2.0, TEXT("+"), true, AccentCyan, PlusType);
	};

	// ---- panel frame ----
	Fill(0.0, 0.0, PanelW, PanelH, FLinearColor(0.05f, 0.16f, 0.28f, 0.92f));
	Fill(1.0, 1.0, PanelW - 2.0, PanelH - 2.0, WindowBg);
	Fill(1.0, 1.0, PanelW - 2.0, 2.0, FLinearColor(0.16f, 0.55f, 0.82f, 0.85f));

	// ---- header ----
	LabelLeft(13.0, 5.0, 260.0, 19.0, TEXT("TRANSFER PLANNER"), 15, true, PlanTextMain);
	const bool bAutoActive = PC->IsAutoTransferActive();
	if (bAutoActive)
	{
		Fill(186.0, 9.0, 84.0, 15.0, FLinearColor(0.08f, 0.24f, 0.14f, 0.95f));
		Stroke(186.0, 9.0, 84.0, 15.0, AccentGreen, 1.0);
		LabelCenter(186.0, 9.0, 84.0, 15.0, TEXT("AUTO ON"), 8, true, AccentGreen);
	}
	const FString TargetName = PC->GetTransferPlannerTargetName();
	const FString VesselSummary = PC->GetTransferPlannerVesselSummary();
	LabelLeft(13.0, 26.0, InnerW - 200.0, 15.0,
		FString::Printf(TEXT("TARGET  %s   |   %s"), *TargetName, *VesselSummary), 9, false, PlanTextDim);
	const FString PlanTiming = FString::Printf(TEXT("LIVE 0.8 s   |   %.1f ms   |   plan v%u   |   %d candidates%s"),
		PC->GetTransferPlannerLastPlanMs(), PC->GetTransferPlannerPlanVersion(), PC->GetTransferCandidates().Num(),
		PC->HasStaleTransferCandidates() ? TEXT("   |   STALE - REPLAN") : TEXT(""));
	Button(PanelW - 192.0, 8.0, 86.0, 22.0, TEXT("REPLAN"), true, AccentCyan, EHitType::Replan);
	Button(PanelW - 98.0, 8.0, 32.0, 22.0, TEXT("X"), true, AccentRed, EHitType::Close);

	// ---- tab bar ----
	Fill(PadX, TabBarY + TabBarH, InnerW, 1.0, SoftBorder);
	auto Tab = [&](double X, double W, const FString& Text, EPage Page, EHitType Type, const FLinearColor& PlanAccent)
	{
		const bool bActive = ActivePage == Page;
		if (bActive)
		{
			Fill(X, TabBarY, W, TabBarH, PanelBgAlt);
			Fill(X, TabBarY, W, 2.0, PlanAccent);
			Fill(X, TabBarY, 1.0, TabBarH, SoftBorder);
			Fill(X + W - 1.0, TabBarY, 1.0, TabBarH, SoftBorder);
		}
		LabelCenter(X, TabBarY + 3.5, W, 15.0, Text, 10, true, bActive ? PlanTextMain : PlanTextDim);
		AddHit(X, TabBarY, W, TabBarH, Type);
	};
	Tab(PadX, 92.0, TEXT("PLAN"), EPage::Plan, EHitType::TabPlan, AccentGreen);
	Tab(PadX + 92.0, 92.0, TEXT("TRACK"), EPage::Track, EHitType::TabTrack, AccentPurple);
	Tab(PadX + 184.0, 112.0, TEXT("PORKCHOP"), EPage::Porkchop, EHitType::TabPorkchop, AccentOrange);
	if (!PC->GetTransferPlannerError().IsEmpty())
	{
		LabelRight(PanelW - 330.0, TabBarY + 4.0, 320.0, 15.0,
			FString::Printf(TEXT("SEARCH ISSUE: %s"), *PC->GetTransferPlannerError()), 8, true, AccentOrange);
	}
	else
	{
		LabelRight(PanelW - 360.0, TabBarY + 4.0, 350.0, 15.0, PlanTiming, 8, false, TextFaint);
	}

	const FCosmTransferSearchOptions Options = PC->GetTransferSearchOptions();
	const TArray<FCosmTransferCandidate>& Candidates = PC->GetTransferCandidates();
	const FCosmTransferCandidate* Selected = PC->GetSelectedTransferCandidate();
	const FString SelectedKey = PC->GetTransferPlannerSelectedKey();

	// =====================================================================
	// PLAN page
	// =====================================================================
	if (ActivePage == EPage::Plan)
	{
		// Route + sort/filter row.
		const FString RouteSummary = PC->GetTransferPlannerRouteSummary();
		LabelLeft(PadX + 2.0, InfoRowY + 2.0, 636.0, 16.0,
			RouteSummary.IsEmpty() ? FString(TEXT("No patched-conic route")) : RouteSummary,
			9, false, PlanTextDim);
		Button(650.0, InfoRowY, 112.0, 20.0,
			FString::Printf(TEXT("SORT: %s"), SortNames[FMath::Clamp(SortMode, 0, 4)]), true, AccentCyan, EHitType::SortCycle);
		Button(768.0, InfoRowY, 112.0, 20.0,
			FString::Printf(TEXT("SHOW: %s"), FilterNames[FMath::Clamp(FilterMode, 0, 3)]), true, AccentCyan, EHitType::FilterCycle);

		// Search option rows.
		Spinner(PadX, OptionRow1Y, TEXT("WINDOWS"), Options.WindowCount, EHitType::WindowsMinus, EHitType::WindowsPlus, 68);
		Spinner(154.0, OptionRow1Y, TEXT("TOF SAMPLES"), Options.TofSamples, EHitType::TofMinus, EHitType::TofPlus, 86);
		Spinner(322.0, OptionRow1Y, TEXT("MAX RESULTS"), Options.MaxCandidates, EHitType::MaxMinus, EHitType::MaxPlus, 86);
		LabelRight(534.0, OptionRow1Y + 4.0, 346.0, 14.0,
			FString::Printf(TEXT("SEARCH  %.2fx .. %.2fx HOHMANN  |  orbit budget x%.2f"),
				Options.TofMinFactor, Options.TofMaxFactor, 1.0 - Options.BudgetReserveFraction),
			8, false, TextFaint);

		ToggleChip(PadX, OptionRow2Y, 116.0, OptionRowH, TEXT("LONG-WAY"), Options.bIncludeLongWay, AccentPurple, EHitType::LongToggle);
		ToggleChip(132.0, OptionRow2Y, 158.0, OptionRowH, TEXT("CAPTURE VARIANTS"), Options.bIncludeCaptureVariants, AccentOrange, EHitType::CaptureToggle);
		ToggleChip(296.0, OptionRow2Y, 134.0, OptionRowH, TEXT("LAMBERT SCAN"), Options.bIncludeLambert, AccentCyan, EHitType::LambertToggle);
		LabelRight(440.0, OptionRow2Y + 4.0, 440.0, 14.0,
			TEXT("DIRECT CIRCULAR = 1 BURN  |  ELLIPSE ONLY SKIPS CIRCULARIZE"), 8, false, TextFaint);

		// TOF window factors, budget reserve and target capture altitude.
		SpinnerText(PadX, OptionRow3Y, TEXT("TOF MIN"), FString::Printf(TEXT("%.2f"), Options.TofMinFactor),
			EHitType::TofMinMinus, EHitType::TofMinPlus, 54.0, 30.0);
		SpinnerText(160.0, OptionRow3Y, TEXT("TOF MAX"), FString::Printf(TEXT("%.2f"), Options.TofMaxFactor),
			EHitType::TofMaxMinus, EHitType::TofMaxPlus, 54.0, 30.0);
		SpinnerText(310.0, OptionRow3Y, TEXT("RESERVE"), FString::Printf(TEXT("%.0f%%"), Options.BudgetReserveFraction * 100.0),
			EHitType::ReserveMinus, EHitType::ReservePlus, 56.0, 34.0);
		SpinnerText(468.0, OptionRow3Y, TEXT("TGT ALT"),
			Options.TargetAltitudeM <= 1.0 ? FString(TEXT("AUTO")) : FString::Printf(TEXT("%.0f km"), Options.TargetAltitudeM / 1000.0),
			EHitType::TargetAltMinus, EHitType::TargetAltPlus, 54.0, 64.0);
		LabelRight(650.0, OptionRow3Y + 4.0, 230.0, 14.0, TEXT("AUTO = stock target parking orbit"), 8, false, TextFaint);

		// Candidate list: filter then sort.
		TArray<const FCosmTransferCandidate*> Display;
		for (const FCosmTransferCandidate& Candidate : Candidates)
		{
			bool bKeep = true;
			switch (FilterMode)
			{
			case 1: bKeep = Candidate.bExecutable; break;
			case 2: bKeep = Candidate.bExecutable && Candidate.IsFeasible(); break;
			case 3: bKeep = PC->IsTransferCandidatePinned(Candidate.Key); break;
			default: break;
			}
			if (bKeep)
			{
				Display.Add(&Candidate);
			}
		}
		auto TieKey = [](const FCosmTransferCandidate& A, const FCosmTransferCandidate& B)
		{
			return A.Key < B.Key;
		};
		switch (SortMode)
		{
		case 1:
			Display.Sort([&TieKey](const FCosmTransferCandidate& A, const FCosmTransferCandidate& B)
			{
				if (!FMath::IsNearlyEqual(A.TotalDeltaVMps, B.TotalDeltaVMps, 0.01))
				{
					return A.TotalDeltaVMps < B.TotalDeltaVMps;
				}
				return TieKey(A, B);
			});
			break;
		case 2:
			Display.Sort([&TieKey](const FCosmTransferCandidate& A, const FCosmTransferCandidate& B)
			{
				if (!FMath::IsNearlyEqual(A.DepartureTimeSec, B.DepartureTimeSec, 1.0))
				{
					return A.DepartureTimeSec < B.DepartureTimeSec;
				}
				return TieKey(A, B);
			});
			break;
		case 3:
			Display.Sort([&TieKey](const FCosmTransferCandidate& A, const FCosmTransferCandidate& B)
			{
				if (!FMath::IsNearlyEqual(A.TransferDurationSec, B.TransferDurationSec, 1.0))
				{
					return A.TransferDurationSec < B.TransferDurationSec;
				}
				return TieKey(A, B);
			});
			break;
		case 4:
			Display.Sort([&TieKey](const FCosmTransferCandidate& A, const FCosmTransferCandidate& B)
			{
				if (!FMath::IsNearlyEqual(A.MarginFraction, B.MarginFraction, 0.0001))
				{
					return A.MarginFraction > B.MarginFraction;
				}
				return TieKey(A, B);
			});
			break;
		default:
			break;
		}
		for (const FCosmTransferCandidate* Candidate : Display)
		{
			VisibleKeys.Add(Candidate->Key);
		}
		ScrollOffset = FMath::Clamp(ScrollOffset, 0, FMath::Max(0, VisibleKeys.Num() - VisibleRows));

		// Table header.
		Fill(PadX, TableHeaderY, InnerW, TableHeaderH, PanelBgAlt);
		Fill(PadX, TableHeaderY + TableHeaderH, InnerW, 1.0, SoftBorder);
		const double HeadTextY = TableHeaderY + 2.0;
		LabelLeft(ColRankX, HeadTextY, ColRankW, 13.0, TEXT("#"), 8, true, TextFaint);
		LabelLeft(ColTagsX, HeadTextY, ColTagsW, 13.0, TEXT("TAGS"), 8, true, TextFaint);
		LabelLeft(ColTypeX, HeadTextY, ColTypeW, 13.0, TEXT("TYPE"), 8, true, TextFaint);
		LabelLeft(ColTplusX, HeadTextY, ColTplusW, 13.0, TEXT("T+"), 8, true, TextFaint);
		LabelLeft(ColTofX, HeadTextY, ColTofW, 13.0, TEXT("TOF"), 8, true, TextFaint);
		LabelLeft(ColArrX, HeadTextY, ColArrW, 13.0, TEXT("ARRIVE Pe x Ap"), 8, true, TextFaint);
		LabelLeft(ColDvX, HeadTextY, ColDvW, 13.0, TEXT("DV total (dep+cap+circ)"), 8, true, TextFaint);
		LabelLeft(ColMarginX, HeadTextY, ColMarginW, 13.0, TEXT("MARGIN"), 8, true, TextFaint);
		LabelLeft(ColBurnsX, HeadTextY, ColBurnsW, 13.0, TEXT("BURNS"), 8, true, TextFaint);
		LabelLeft(ColStatusX, HeadTextY, ColStatusW, 13.0, TEXT("STATUS"), 8, true, TextFaint);
		LabelCenter(ColPinX, HeadTextY, ColPinW, 13.0, TEXT("PIN"), 8, true, TextFaint);

		// Rows background.
		Fill(PadX, RowsTop, InnerW, RowsHeight, PlanPanelBg);
		ListRect = FBox2D(FVector2D(PadX, RowsTop), FVector2D(PadX + InnerW, RowsTop + RowsHeight));

		if (VisibleKeys.IsEmpty())
		{
			const FString Error = PC->GetTransferPlannerError();
			LabelCenter(PadX, RowsTop + 92.0, InnerW, 18.0,
				Error.IsEmpty() ? TEXT("No candidates match this filter.") : TEXT("NO VALID CANDIDATES"),
				10, true, Error.IsEmpty() ? PlanTextDim : AccentOrange);
			if (!Error.IsEmpty())
			{
				LabelCenter(PadX + 60.0, RowsTop + 114.0, InnerW - 120.0, 16.0, Error, 9, false, PlanTextDim);
				LabelCenter(PadX + 60.0, RowsTop + 134.0, InnerW - 120.0, 16.0,
					TEXT("Set the navigation target with the map body menu or press REPLAN after circularizing."),
					8, false, TextFaint);
			}
		}

		int32 HoveredIndex = INDEX_NONE;
		if (bMouseInside && ListRect.IsInside(LastMouseLocal))
		{
			HoveredIndex = FMath::FloorToInt((LastMouseLocal.Y - RowsTop) / RowH) + ScrollOffset;
			if (HoveredIndex < ScrollOffset || HoveredIndex >= ScrollOffset + VisibleRows)
			{
				HoveredIndex = INDEX_NONE;
			}
		}

		for (int32 Slot = 0; Slot < VisibleRows; ++Slot)
		{
			const int32 DisplayIndex = ScrollOffset + Slot;
			if (!Display.IsValidIndex(DisplayIndex))
			{
				break;
			}
			const FCosmTransferCandidate& Candidate = *Display[DisplayIndex];
			const double RowY = RowsTop + Slot * RowH;
			const bool bSelected = Candidate.Key == SelectedKey;
			const bool bHovered = DisplayIndex == HoveredIndex;
			const bool bPinned = PC->IsTransferCandidatePinned(Candidate.Key);
			const int32 PinIndex = PC->GetTransferCandidatePinIndex(Candidate.Key);
			const int32 AllIndex = Candidates.IndexOfByPredicate(
				[&Candidate](const FCosmTransferCandidate& C) { return C.Key == Candidate.Key; });

			FLinearColor RowColor = (Slot % 2 == 0) ? RowBgA : RowBgB;
			if (Candidate.bStale)
			{
				RowColor = FMath::Lerp(RowColor, FLinearColor(0.12f, 0.085f, 0.085f, 0.95f), 0.70f);
			}
			else if (!Candidate.bExecutable)
			{
				RowColor = FMath::Lerp(RowColor, RowPreview, 0.55f);
			}
			else if (Candidate.Feasibility == ECosmTransferFeasibility::Insufficient)
			{
				RowColor = FMath::Lerp(RowColor, RowOverBudget, 0.55f);
			}
			if (bHovered)
			{
				RowColor = RowHover;
			}
			if (bSelected)
			{
				RowColor = RowSelected;
			}
			Fill(PadX + 1.0, RowY, InnerW - 2.0, RowH - 1.0, RowColor);
			if (bSelected)
			{
				Fill(PadX + 1.0, RowY, 3.0, RowH - 1.0, AccentGreen);
				Stroke(PadX + 1.0, RowY, InnerW - 2.0, RowH - 1.0, FLinearColor(0.30f, 0.82f, 0.55f, 0.75f), 1.0);
			}
			else if (bPinned)
			{
				Fill(PadX + 1.0, RowY, 3.0, RowH - 1.0, PinIndex == 0 ? PinAColor : PinBColor);
			}
			Fill(PadX, RowY + RowH - 1.0, InnerW, 1.0, FLinearColor(0.06f, 0.11f, 0.16f, 0.65f));

			const double TextY = RowY + 4.0;
			const double TextH = 15.0;
			const FLinearColor MainColor = bSelected ? PlanTextMain : (Candidate.bExecutable ? PlanTextMain : FLinearColor(0.82f, 0.76f, 0.70f, 1.0f));
			const FLinearColor DimColor = bSelected ? PlanTextMain : PlanTextDim;

			LabelLeft(ColRankX, TextY, ColRankW, TextH,
				FString::Printf(TEXT("%02d"), FMath::Max(0, AllIndex) + 1), 9, true, bSelected ? AccentGreen : PlanTextDim);
			LabelLeft(ColTagsX, TextY, ColTagsW, TextH, RowTags(Candidate, PinIndex), 9, true,
				RowTagColor(Candidate, PinIndex));
			LabelLeft(ColTypeX, TextY, ColTypeW, TextH, KindText(Candidate.Kind), 9, false, KindColor(Candidate.Kind));
			LabelLeft(ColTplusX, TextY, ColTplusW, TextH,
				Candidate.TimeToWindowSec <= 1.0 ? TEXT("NOW") : FormatCompactDuration(Candidate.TimeToWindowSec),
				9, false, DimColor);
			LabelLeft(ColTofX, TextY, ColTofW, TextH, FormatCompactDuration(Candidate.TransferDurationSec), 9, false, DimColor);
			LabelLeft(ColArrX, TextY, ColArrW, TextH, ArrivalOrbitText(Candidate), 9, false, DimColor);
			LabelLeft(ColDvX, TextY, ColDvW, TextH,
				FString::Printf(TEXT("%.2f (%.2f+%.2f+%.2f)"),
					Candidate.TotalDeltaVMps / 1000.0,
					Candidate.DepartureDeltaVMps / 1000.0,
					Candidate.CaptureDeltaVMps / 1000.0,
					Candidate.CircularizeDeltaVMps / 1000.0),
				8, false, Candidate.Feasibility == ECosmTransferFeasibility::Insufficient ? AccentRed : MainColor);
			const double MarginPct = Candidate.MarginFraction * 100.0;
			LabelLeft(ColMarginX, TextY, ColMarginW, TextH,
				FString::Printf(TEXT("%+.0f%%"), MarginPct), 9, false,
				Candidate.MarginFraction < 0.0 ? AccentRed
					: (Candidate.MarginFraction < 0.05 ? AccentYellow : AccentGreen));
			LabelLeft(ColBurnsX, TextY, ColBurnsW, TextH, FString::Printf(TEXT("%d"), Candidate.BurnCount), 9, false, DimColor);
			FLinearColor StatusColor;
			const FString Status = StatusText(Candidate, StatusColor);
			LabelLeft(ColStatusX, TextY, ColStatusW, TextH, Status, 9, true, StatusColor);

			// Pin button cell.
			const double PinBoxX = ColPinX + 8.0;
			const double PinBoxW = 30.0;
			const double PinBoxY = RowY + 3.0;
			const double PinBoxH = RowH - 7.0;
			const bool bPinHover = IsMouseOver(ColPinX, RowY, ColPinW, RowH);
			Fill(PinBoxX, PinBoxY, PinBoxW, PinBoxH,
				PinIndex >= 0 ? FLinearColor(0.05f, 0.12f, 0.16f, 0.98f)
					: (bPinHover ? RowHover : FLinearColor(0.025f, 0.042f, 0.062f, 0.95f)));
			Stroke(PinBoxX, PinBoxY, PinBoxW, PinBoxH,
				PinIndex == 0 ? PinAColor : (PinIndex == 1 ? PinBColor : SoftBorder), 1.0);
			LabelCenter(PinBoxX, PinBoxY + 1.5, PinBoxW, 13.0,
				PinIndex == 0 ? TEXT("A") : (PinIndex == 1 ? TEXT("B") : TEXT("+")),
				9, true, PinIndex == 0 ? PinAColor : (PinIndex == 1 ? PinBColor : PlanTextDim));

			AddHit(PadX + 1.0, RowY, InnerW - 2.0, RowH - 1.0, EHitType::Row, Candidate.Key);
			AddHit(ColPinX, RowY, ColPinW, RowH - 1.0, EHitType::Pin, Candidate.Key);
		}

		// Scrollbar: keep it in the left margin so it never overlaps the PIN cell.
		if (VisibleKeys.Num() > VisibleRows)
		{
			const double TrackX = 2.5;
			const double TrackY = RowsTop + 2.0;
			const double TrackH = RowsHeight - 4.0;
			Fill(TrackX, TrackY, 3.0, TrackH, FLinearColor(0.06f, 0.11f, 0.17f, 0.9f));
			const double ThumbH = FMath::Max(18.0, TrackH * static_cast<double>(VisibleRows) / VisibleKeys.Num());
			const double MaxScroll = FMath::Max(1, VisibleKeys.Num() - VisibleRows);
			const double ThumbY = TrackY + (TrackH - ThumbH) * static_cast<double>(ScrollOffset) / MaxScroll;
			Fill(TrackX, ThumbY, 3.0, ThumbH, AccentCyan);
		}

		// ---- details pane ----
		Fill(PadX, DetailsTop, InnerW, DetailsBottom - DetailsTop, PanelBgAlt);
		Stroke(PadX, DetailsTop, InnerW, DetailsBottom - DetailsTop, SoftBorder, 1.0);
		if (!Selected)
		{
			LabelCenter(PadX, DetailsTop + 58.0, InnerW, 18.0,
				Candidates.IsEmpty() ? TEXT("No candidate to inspect.") : TEXT("Select a candidate row to inspect its timeline and budget."),
				9, false, PlanTextDim);
		}
		else
		{
			const FCosmTransferCandidate& C = *Selected;
			const int32 AllIndex = Candidates.IndexOfByPredicate(
				[&C](const FCosmTransferCandidate& Other) { return Other.Key == C.Key; });
			FLinearColor StatusColor;
			const FString Status = StatusText(C, StatusColor);
			LabelLeft(16.0, DetailsTop + 3.0, 610.0, 17.0,
				FString::Printf(TEXT("#%02d  %s  |  %s  |  %s"),
					FMath::Max(0, AllIndex) + 1, *KindText(C.Kind), *C.CaptureModeLabel, *Status),
				11, true, PlanTextMain);
			if (!C.Tags.IsEmpty())
			{
				LabelRight(620.0, DetailsTop + 5.0, 266.0, 14.0, FString::Join(C.Tags, TEXT("  ")), 8, true, AccentGreen);
			}

			LabelLeft(16.0, DetailsTop + 21.0, InnerW - 12.0, 15.0,
				FString::Printf(TEXT("%s   |   %d leg(s)   |   %s"),
					*C.RouteSummary, C.Route.Num(),
					C.Route.Num() > 1 ? TEXT("later legs replan on arrival") : TEXT("single leg")),
				9, false, PlanTextDim);

			// Budget bar against available delta-v, with the 3% reserve tick.
			const double BarX = 16.0;
			const double BarY = DetailsTop + 39.0;
			const double BarW = 318.0;
			const double BarH = 10.0;
			Fill(BarX, BarY, BarW, BarH, FLinearColor(0.045f, 0.070f, 0.100f, 0.98f));
			const double Available = FMath::Max(0.0, C.AvailableDeltaVMps);
			const double UsedFraction = Available > 1.0 ? FMath::Clamp(C.TotalDeltaVMps / Available, 0.0, 1.0) : 1.0;
			const FLinearColor BarColor = !C.bExecutable ? AccentOrange
				: (C.Feasibility == ECosmTransferFeasibility::Insufficient ? AccentRed
					: (C.Feasibility == ECosmTransferFeasibility::Tight ? AccentYellow : AccentGreen));
			Fill(BarX + 1.0, BarY + 1.0, (BarW - 2.0) * UsedFraction, BarH - 2.0, BarColor);
			const double ReserveX = BarX + BarW * 0.97;
			Fill(ReserveX, BarY + 1.0, 1.0, BarH - 2.0, FLinearColor(0.95f, 0.97f, 1.0f, 0.85f));
			Stroke(BarX, BarY, BarW, BarH, SoftBorder, 1.0);
			LabelLeft(BarX + BarW + 10.0, BarY - 2.0, InnerW - BarW - 30.0, 15.0,
				FString::Printf(TEXT("DV  %.2f / %.2f km/s   margin %+.1f%%   reserve 3%%   (%d burns)"),
					C.TotalDeltaVMps / 1000.0, Available / 1000.0, C.MarginFraction * 100.0, C.BurnCount),
				9, true, PlanTextMain);

			LabelLeft(16.0, DetailsTop + 52.0, InnerW - 12.0, 15.0,
				FString::Printf(TEXT("DEPART %.2f  +  CAPTURE %.2f  +  CIRCULARIZE %.2f  =  %.2f km/s     SOURCE  %s"),
					C.DepartureDeltaVMps / 1000.0, C.CaptureDeltaVMps / 1000.0,
					C.CircularizeDeltaVMps / 1000.0, C.TotalDeltaVMps / 1000.0, *C.Source),
				9, false, PlanTextMain);
			LabelLeft(16.0, DetailsTop + 68.0, InnerW - 12.0, 15.0,
				FString::Printf(TEXT("ARRIVAL ORBIT  %s   e %.3f   (target SOI %.0f km)     CAPTURE  %s"),
					*ArrivalOrbitText(C), C.ArrivalEccentricity, C.TargetSOIRadiusM / 1000.0,
					*C.CaptureModeLabel),
				9, false, PlanTextDim);

			// Timeline strip.
			const FString WaitText = C.TimeToWindowSec <= 1.0
				? TEXT("NOW")
				: FString::Printf(TEXT("T+%s"), *FormatCompactDuration(C.TimeToWindowSec));
			LabelLeft(16.0, DetailsTop + 85.0, 440.0, 15.0,
				FString::Printf(TEXT("DEPARTURE  %s     TOF  %s"), *WaitText, *FormatCompactDuration(C.TransferDurationSec)),
				9, true, AccentGreen);
			LabelRight(490.0, DetailsTop + 85.0, InnerW - 484.0, 15.0,
				FString::Printf(TEXT("ARRIVE  T+%s   |   total %.2f km/s"),
					*FormatCompactDuration(C.TimeToWindowSec + C.TransferDurationSec), C.TotalDeltaVMps / 1000.0),
				9, false, PlanTextDim);
			const double LineX = 22.0;
			const double LineY = DetailsTop + 106.0;
			const double LineW = InnerW - 24.0;
			Fill(LineX, LineY, LineW, 2.0, FLinearColor(0.08f, 0.14f, 0.22f, 0.95f));
			const double ArrFrac = C.bEllipticalArrival ? 0.84 : (C.bExecutable ? 0.74 : 0.72);
			const double CapFrac = C.bExecutable ? 0.86 : ArrFrac;
			const bool bHasCirc = C.bExecutable && C.CircularizeDeltaVMps > 0.5;
			auto Marker = [&](double Fraction, const FLinearColor& Color, double Size = 6.0)
			{
				const double MX = LineX + LineW * Fraction - Size * 0.5;
				Fill(MX, LineY - Size * 0.5 + 1.0, Size, Size, Color);
			};
			Marker(0.0, AccentGreen, 7.0);
			Marker(ArrFrac, AccentYellow, 7.0);
			Marker(CapFrac, AccentOrange, 6.0);
			if (bHasCirc)
			{
				Marker(1.0, AccentCyan, 6.0);
			}
			LabelLeft(LineX, LineY + 5.0, 160.0, 13.0, TEXT("departure"), 8, false, PlanTextDim);
			LabelCenter(LineX + LineW * ArrFrac - 60.0, LineY + 5.0, 120.0, 13.0,
				TEXT("target SOI / capture"), 8, false, PlanTextDim);
			if (bHasCirc)
			{
				LabelRight(LineX + LineW - 178.0, LineY + 5.0, 178.0, 13.0, TEXT("ellipse capture -> circularize"), 8, false, PlanTextDim);
			}
			else
			{
				LabelRight(LineX + LineW - 178.0, LineY + 5.0, 178.0, 13.0, TEXT("preview arrival profile"), 8, false, PlanTextDim);
			}

			// Notes / warnings.
			TArray<FString> Notes;
			if (C.bStale)
			{
				Notes.Add(TEXT("! STALE PLAN: source state changed or the last solve failed - press REPLAN before starting."));
			}
			if (!C.bExecutable)
			{
				Notes.Add(TEXT("PREVIEW ONLY: the automatic executor cannot fly this arrival profile."));
			}
			for (const FString& Warning : C.Warnings)
			{
				if (Warning.Contains(TEXT("Preview only")))
				{
					continue;
				}
				Notes.Add(FString::Printf(TEXT("! %s"), *Warning));
			}
			if (Notes.IsEmpty())
			{
				if (C.CaptureMode == ECosmTransferCaptureMode::DirectCircular)
				{
					Notes.Add(TEXT("Automatic executor: finite departure burn -> coast -> direct circular insertion burn."));
				}
				else if (C.CaptureMode == ECosmTransferCaptureMode::EllipseOnly)
				{
					Notes.Add(TEXT("Automatic executor: finite departure burn -> coast -> ellipse capture (no circularize)."));
				}
				else
				{
					Notes.Add(TEXT("Automatic executor: finite departure burn -> coast -> ellipse capture -> circularize."));
				}
			}
			for (int32 NoteIndex = 0; NoteIndex < 2; ++NoteIndex)
			{
				const FString Note = Notes.IsValidIndex(NoteIndex) ? Notes[NoteIndex] : FString();
				if (!Note.IsEmpty())
				{
					LabelLeft(16.0, DetailsTop + 125.0 + NoteIndex * 15.0, InnerW - 12.0, 14.0, Note, 9, false,
						Note.StartsWith(TEXT("!")) || Note.StartsWith(TEXT("PREVIEW")) ? AccentOrange : PlanTextDim);
				}
			}
		}

		// ---- footer ----
		const bool bCanStart = Selected && !Selected->bStale && Selected->bExecutable && Selected->IsFeasible() && !bAutoActive;
		const bool bCanWarp = Selected && !Selected->bStale && !bAutoActive && Selected->LegPlans.Num() > 0 && Selected->LegPlans[0].bValid;
		Button(PadX, FooterY, 172.0, FooterH, TEXT("START TRANSFER  [7]"), bCanStart, AccentGreen, EHitType::Start);
		Button(186.0, FooterY, 132.0, FooterH, TEXT("WARP TO WINDOW"), bCanWarp, AccentCyan, EHitType::Warp);
		Button(322.0, FooterY, 108.0, FooterH, TEXT("ABORT AUTO"), bAutoActive, AccentRed, EHitType::Abort);
		Button(434.0, FooterY, 76.0, FooterH, TEXT("REPLAN"), true, AccentCyan, EHitType::Replan);
		LabelRight(520.0, FooterY + 7.0, 370.0, 14.0,
			TEXT("click a row to select  |  PIN up to 2 arcs  |  wheel scroll  |  [F3] close"),
			8, false, TextFaint);
	}
	// =====================================================================
	// TRACK page
	// =====================================================================
	else if (ActivePage == EPage::Track)
	{
		// Status block.
		Fill(PadX, 80.0, InnerW, 194.0, PanelBgAlt);
		Stroke(PadX, 80.0, InnerW, 194.0, SoftBorder, 1.0);
		LabelLeft(16.0, 85.0, 240.0, 17.0, TEXT("AUTO TRANSFER STATUS"), 11, true, PlanTextMain);
		const bool bActive = PC->IsAutoTransferActive();
		Fill(PanelW - 140.0, 85.0, 124.0, 19.0,
			bActive ? FLinearColor(0.06f, 0.22f, 0.13f, 0.96f) : FLinearColor(0.05f, 0.07f, 0.10f, 0.96f));
		Stroke(PanelW - 140.0, 85.0, 124.0, 19.0, bActive ? AccentGreen : SoftBorder, 1.0);
		LabelCenter(PanelW - 140.0, 87.5, 124.0, 15.0, bActive ? TEXT("ACTIVE") : TEXT("IDLE"), 9, true,
			bActive ? AccentGreen : PlanTextDim);

		const FString AutoStatus = PC->GetAutoTransferStatus();
		LabelLeft(16.0, 108.0, InnerW - 12.0, 18.0, AutoStatus, 12, true, bActive ? AccentGreen : PlanTextMain);
		const FString Detail = PC->GetTransferPlannerTrackDetail();
		TArray<FString> DetailLines;
		Detail.ParseIntoArrayLines(DetailLines, true);
		for (int32 LineIndex = 0; LineIndex < DetailLines.Num() && LineIndex < 7; ++LineIndex)
		{
			LabelLeft(16.0, 133.0 + LineIndex * 18.0, InnerW - 12.0, 16.0, DetailLines[LineIndex], 9, false,
				LineIndex == 0 ? PlanTextMain : PlanTextDim);
		}

		// Progress block.
		Fill(PadX, 282.0, InnerW, 106.0, PanelBgAlt);
		Stroke(PadX, 282.0, InnerW, 106.0, SoftBorder, 1.0);
		LabelLeft(16.0, 287.0, 260.0, 16.0, TEXT("MISSION PROGRESS"), 10, true, PlanTextMain);
		const double Progress = FMath::Clamp(static_cast<double>(PC->GetTransferPlannerTrackProgress()), 0.0, 1.0);
		LabelRight(PanelW - 320.0, 287.0, 304.0, 16.0,
			FString::Printf(TEXT("%.0f%% of departure-to-arrival timeline"), Progress * 100.0), 9, false, PlanTextDim);
		const double PBarX = 16.0;
		const double PBarY = 314.0;
		const double PBarW = InnerW - 12.0;
		const double PBarH = 14.0;
		Fill(PBarX, PBarY, PBarW, PBarH, FLinearColor(0.04f, 0.065f, 0.095f, 0.98f));
		if (bActive)
		{
			Fill(PBarX + 1.0, PBarY + 1.0, (PBarW - 2.0) * Progress, PBarH - 2.0,
				Progress > 0.99 ? AccentYellow : FLinearColor(0.24f, 0.78f, 0.56f, 0.96f));
		}
		Stroke(PBarX, PBarY, PBarW, PBarH, SoftBorder, 1.0);
		LabelLeft(PBarX, PBarY + 18.0, 200.0, 14.0, TEXT("DEPARTURE"), 8, true, PlanTextDim);
		LabelCenter(PBarX, PBarY + 18.0, PBarW, 14.0,
			bActive ? (Progress > 0.99 ? TEXT("ARRIVAL WINDOW") : TEXT("COAST / BURN")) : TEXT("NO ACTIVE TRANSFER"),
			8, true, bActive ? AccentGreen : TextFaint);
		LabelRight(PBarX + PBarW - 200.0, PBarY + 18.0, 200.0, 14.0, TEXT("ARRIVAL + CAPTURE"), 8, true, PlanTextDim);
		if (bActive && Selected && PC->GetTransferPlannerSelectedKey() == Selected->Key)
		{
			LabelLeft(16.0, 359.0, InnerW - 12.0, 15.0,
				FString::Printf(TEXT("Flying planner selection: %s"), *Selected->Label), 9, false, AccentGreen);
		}
		else if (bActive)
		{
			LabelLeft(16.0, 359.0, InnerW - 12.0, 15.0,
				TEXT("Automatic transfer was started from the default planner or [7] without a pinned selection."), 9, false, PlanTextDim);
		}
		else
		{
			LabelLeft(16.0, 359.0, InnerW - 12.0, 15.0,
				TEXT("Open the PLAN tab, select an executable candidate, and press START TRANSFER (or [7] for the recommendation)."), 9, false, PlanTextDim);
		}

		// Selected candidate block.
		Fill(PadX, 396.0, InnerW, 174.0, PanelBgAlt);
		Stroke(PadX, 396.0, InnerW, 174.0, SoftBorder, 1.0);
		LabelLeft(16.0, 401.0, 300.0, 16.0, TEXT("SELECTED CANDIDATE"), 10, true, PlanTextMain);
		if (!Selected)
		{
			LabelCenter(PadX, 468.0, InnerW, 18.0, TEXT("No candidate selected on the PLAN tab."), 10, false, PlanTextDim);
		}
		else
		{
			const FCosmTransferCandidate& C = *Selected;
			FLinearColor StatusColor;
			const FString Status = StatusText(C, StatusColor);
			LabelLeft(16.0, 421.0, 610.0, 17.0,
				FString::Printf(TEXT("%s  |  %s  |  %s"), *KindText(C.Kind), *C.CaptureModeLabel, *Status),
				11, true, PlanTextMain);
			LabelRight(620.0, 423.0, 266.0, 14.0, RowTags(C, PC->GetTransferCandidatePinIndex(C.Key)), 8, true,
				RowTagColor(C, PC->GetTransferCandidatePinIndex(C.Key)));
			LabelLeft(16.0, 440.0, InnerW - 12.0, 15.0, C.RouteSummary, 9, false, PlanTextDim);
			LabelLeft(16.0, 457.0, InnerW - 12.0, 15.0,
				FString::Printf(TEXT("DV  %.2f = depart %.2f + capture %.2f + circularize %.2f km/s   |   margin %+.1f%%   |   %d burns"),
					C.TotalDeltaVMps / 1000.0, C.DepartureDeltaVMps / 1000.0,
					C.CaptureDeltaVMps / 1000.0, C.CircularizeDeltaVMps / 1000.0,
					C.MarginFraction * 100.0, C.BurnCount),
				9, false, PlanTextMain);
			LabelLeft(16.0, 474.0, InnerW - 12.0, 15.0,
				FString::Printf(TEXT("DEPARTURE  T+%s   |   TOF  %s   |   ARRIVAL  %s   |   target SOI %.0f km"),
					*FormatCompactDuration(C.TimeToWindowSec), *FormatCompactDuration(C.TransferDurationSec),
					*ArrivalOrbitText(C), C.TargetSOIRadiusM / 1000.0),
				9, false, PlanTextDim);
			const FString KeyLine = FString::Printf(TEXT("SOURCE  %s   |   KEY  %s"), *C.Source, *C.Key);
			LabelLeft(16.0, 492.0, InnerW - 12.0, 14.0, KeyLine, 8, false, TextFaint);
			const FString Note = !C.bExecutable
				? FString(TEXT("PREVIEW ONLY: not executable by the automatic transfer yet."))
				: (C.Warnings.IsEmpty()
					? (C.CaptureMode == ECosmTransferCaptureMode::DirectCircular
						? FString(TEXT("Executable: single direct circular insertion burn at the target; later legs replan on arrival."))
						: (C.CaptureMode == ECosmTransferCaptureMode::EllipseOnly
							? FString(TEXT("Executable: captures into the arrival ellipse and stops without circularizing."))
							: FString(TEXT("Executable: the executor flies this first-leg window and replans later legs on arrival."))))
					: FString::Printf(TEXT("! %s"), *C.Warnings[0]));
			LabelLeft(16.0, 512.0, InnerW - 12.0, 15.0, Note, 9, false,
				!C.bExecutable || C.Warnings.Num() > 0 ? AccentOrange : AccentGreen);
			if (C.Warnings.Num() > 1)
			{
				LabelLeft(16.0, 531.0, InnerW - 12.0, 15.0,
					FString::Printf(TEXT("! %s"), *C.Warnings[1]), 9, false, AccentOrange);
			}
		}

		// Footer buttons.
		const bool bCanWarp = Selected && !bActive && Selected->LegPlans.Num() > 0 && Selected->LegPlans[0].bValid;
		Button(PadX, FooterY, 172.0, FooterH, TEXT("ABORT AUTO TRANSFER"), bActive, AccentRed, EHitType::Abort);
		Button(186.0, FooterY, 132.0, FooterH, TEXT("WARP TO WINDOW"), bCanWarp, AccentCyan, EHitType::Warp);
		Button(322.0, FooterY, 112.0, FooterH, TEXT("BACK TO PLAN"), true, AccentGreen, EHitType::BackToPlan);
		Button(438.0, FooterY, 76.0, FooterH, TEXT("REPLAN"), true, AccentCyan, EHitType::Replan);
		LabelRight(524.0, FooterY + 7.0, 366.0, 14.0,
			TEXT("[7] start recommended  |  live telemetry from auto transfer  |  [F3] close"),
			8, false, TextFaint);
	}
	// =====================================================================
	// PORKCHOP page
	// =====================================================================
	else
	{
		const CosmPorkchop::FGrid& PorkGrid = PC->GetPorkchopGrid();
		const FString PorkObjective = PorkGrid.ObjectiveLabel.IsEmpty()
			? CosmPorkchop::DefaultObjectiveLabel() : PorkGrid.ObjectiveLabel;
		LabelLeft(PadX + 2.0, InfoRowY, InnerW - 4.0, 16.0,
			FString::Printf(TEXT("PORKCHOP  %s  ->  %s   |   METRIC: %s"),
				*PC->GetTransferPlannerVesselSummary().Left(34), *PC->GetTransferPlannerTargetName(), *PorkObjective),
			9, true, PlanTextMain);
		const double PorkChartX = 12.0;
		const double PorkChartY = 104.0;
		const double PorkChartW = InnerW - 96.0;
		const double PorkChartH = 380.0;
		Fill(PorkChartX, PorkChartY, PorkChartW, PorkChartH, FLinearColor(0.018f, 0.032f, 0.052f, 0.98f));
		Stroke(PorkChartX, PorkChartY, PorkChartW, PorkChartH, SoftBorder, 1.0);
		if (PorkGrid.bValid)
		{
			LabelLeft(PadX + 2.0, InfoRowY + 19.0, InnerW - 4.0, 15.0,
				FString::Printf(TEXT("BEST %.0f m/s @ dep T+%.1f d  TOF %.1f d   |   %dx%d grid, %d valid cells, %.1f ms%s"),
					PorkGrid.BestTotalDeltaVMps, (PorkGrid.BestDepartureSec - PorkGrid.NowSec) / 86400.0,
					PorkGrid.BestTofSec / 86400.0, PorkGrid.DepartureSamples, PorkGrid.TofSamples,
					PorkGrid.ValidCells, PorkGrid.ComputeMs, PorkGrid.bCancelled ? TEXT("   [PARTIAL - CANCELLED/TIMEOUT]") : TEXT("")),
				9, true, PorkGrid.bCancelled ? AccentYellow : AccentGreen);
			double MinTotal = TNumericLimits<double>::Max();
			double MaxTotal = -TNumericLimits<double>::Max();
			for (const CosmPorkchop::FCell& C : PorkGrid.Cells)
			{
				if (C.bValid)
				{
					MinTotal = FMath::Min(MinTotal, C.TotalDeltaVMps);
					MaxTotal = FMath::Max(MaxTotal, C.TotalDeltaVMps);
				}
			}
			const double TotalSpan = FMath::Max(MaxTotal - MinTotal, 1.0);
			const double CellW = PorkChartW / FMath::Max(PorkGrid.DepartureSamples, 1);
			const double CellH = PorkChartH / FMath::Max(PorkGrid.TofSamples, 1);
			auto CellColor = [](double Ratio)
			{
				const FLinearColor Blue(0.10f, 0.30f, 0.86f, 1.0f);
				const FLinearColor Teal(0.14f, 0.74f, 0.62f, 1.0f);
				const FLinearColor Yellow(0.96f, 0.82f, 0.26f, 1.0f);
				const FLinearColor Red(0.94f, 0.30f, 0.24f, 1.0f);
				const double R = FMath::Clamp(Ratio, 0.0, 1.0);
				if (R < 0.33) { return FMath::Lerp(Blue, Teal, static_cast<float>(R / 0.33)); }
				if (R < 0.66) { return FMath::Lerp(Teal, Yellow, static_cast<float>((R - 0.33) / 0.33)); }
				return FMath::Lerp(Yellow, Red, static_cast<float>((R - 0.66) / 0.34));
			};
			int32 DetailDep = (PorkchopSelectedDep >= 0 && PorkchopSelectedDep < PorkGrid.DepartureSamples) ? PorkchopSelectedDep : PorkGrid.BestDepIndex;
			int32 DetailTof = (PorkchopSelectedTof >= 0 && PorkchopSelectedTof < PorkGrid.TofSamples) ? PorkchopSelectedTof : PorkGrid.BestTofIndex;
			for (int32 DepIndex = 0; DepIndex < PorkGrid.DepartureSamples; ++DepIndex)
			{
				for (int32 TofIndex = 0; TofIndex < PorkGrid.TofSamples; ++TofIndex)
				{
					const CosmPorkchop::FCell* C = PorkGrid.CellAt(DepIndex, TofIndex);
					const double Cx = PorkChartX + DepIndex * CellW;
					const double Cy = PorkChartY + PorkChartH - (TofIndex + 1) * CellH;
					if (C && C->bValid)
					{
						const double Ratio = (C->TotalDeltaVMps - MinTotal) / TotalSpan;
						Fill(Cx + 0.5, Cy + 0.5, FMath::Max(CellW - 1.0, 1.0), FMath::Max(CellH - 1.0, 1.0), CellColor(Ratio));
					}
					else
					{
						Fill(Cx + 0.5, Cy + 0.5, FMath::Max(CellW - 1.0, 1.0), FMath::Max(CellH - 1.0, 1.0), FLinearColor(0.035f, 0.045f, 0.060f, 0.95f));
					}
					if (DepIndex == DetailDep && TofIndex == DetailTof)
					{
						Stroke(Cx + 1.0, Cy + 1.0, CellW - 2.0, CellH - 2.0, FLinearColor::White, 1.5);
					}
					AddHit(Cx, Cy, CellW, CellH, EHitType::PorkchopCell, FString::Printf(TEXT("%d|%d"), DepIndex, TofIndex));
				}
			}
			// Legend bar.
			const double LegendX = PorkChartX + PorkChartW + 14.0;
			Fill(LegendX, PorkChartY + 26.0, 16.0, 180.0, FLinearColor(0.03f, 0.04f, 0.06f, 0.98f));
			for (int32 Band = 0; Band < 12; ++Band)
			{
				const double Ratio = 1.0 - (Band + 0.5) / 12.0;
				Fill(LegendX, PorkChartY + 26.0 + Band * 15.0, 16.0, 15.0, CellColor(Ratio));
			}
			Stroke(LegendX, PorkChartY + 26.0, 16.0, 180.0, SoftBorder, 1.0);
			LabelLeft(LegendX - 8.0, PorkChartY + 8.0, 78.0, 14.0, TEXT("TOTAL dV"), 8, true, PlanTextDim);
			LabelLeft(LegendX + 22.0, PorkChartY + 24.0, 60.0, 13.0, FString::Printf(TEXT("%.0f"), MaxTotal), 8, true, PlanTextMain);
			LabelLeft(LegendX + 22.0, PorkChartY + 190.0, 60.0, 13.0, FString::Printf(TEXT("%.0f"), MinTotal), 8, true, PlanTextMain);
			LabelLeft(LegendX - 4.0, PorkChartY + 214.0, 76.0, 13.0, TEXT("m/s"), 8, false, PlanTextDim);
			LabelLeft(LegendX - 4.0, PorkChartY + 236.0, 80.0, 13.0, TEXT("X: depart"), 7, false, TextFaint);
			LabelLeft(LegendX - 4.0, PorkChartY + 250.0, 80.0, 13.0, TEXT("Y: TOF up"), 7, false, TextFaint);
			// Axis labels.
			LabelLeft(PorkChartX + 4.0, PorkChartY + PorkChartH + 8.0, 260.0, 14.0,
				FString::Printf(TEXT("DEPART  T+%.0f d  ->  T+%.0f d"), (PorkGrid.DepartureStartSec - PorkGrid.NowSec) / 86400.0,
					(PorkGrid.DepartureEndSec - PorkGrid.NowSec) / 86400.0), 8, false, PlanTextDim);
			LabelRight(PorkChartX + PorkChartW - 4.0, PorkChartY + PorkChartH + 8.0, 220.0, 14.0,
				FString::Printf(TEXT("TOF  %.0f d  ->  %.0f d"), PorkGrid.TofStartSec / 86400.0, PorkGrid.TofEndSec / 86400.0),
				8, false, PlanTextDim);
			if (const CosmPorkchop::FCell* Detail = PorkGrid.CellAt(DetailDep, DetailTof))
			{
				const double DetailY = PorkChartY + PorkChartH + 28.0;
				Fill(PadX, DetailY, InnerW, 74.0, PanelBgAlt);
				Stroke(PadX, DetailY, InnerW, 74.0, SoftBorder, 1.0);
				if (Detail->bValid)
				{
					LabelLeft(16.0, DetailY + 5.0, InnerW - 12.0, 16.0,
						FString::Printf(TEXT("%s CELL  dep %d  tof %d   |   depart T+%.2f d   TOF %.2f d   arrive T+%.2f d"),
							(DetailDep == PorkGrid.BestDepIndex && DetailTof == PorkGrid.BestTofIndex) ? TEXT("BEST") : TEXT("SELECTED"),
							DetailDep, DetailTof, (Detail->DepartureSec - PorkGrid.NowSec) / 86400.0,
							Detail->TofSec / 86400.0, (Detail->ArrivalSec - PorkGrid.NowSec) / 86400.0),
						10, true, PlanTextMain);
					LabelLeft(16.0, DetailY + 25.0, InnerW - 12.0, 15.0,
						FString::Printf(TEXT("DEPART dV %.0f m/s (v_inf %.0f)   +   ARRIVE dV %.0f m/s (v_inf %.0f)   =   TOTAL %.0f m/s"),
							Detail->DepartureDeltaVMps, Detail->DepartureVInfMps, Detail->ArrivalDeltaVMps,
							Detail->ArrivalVInfMps, Detail->TotalDeltaVMps), 9, false, PlanTextMain);
					LabelLeft(16.0, DetailY + 43.0, InnerW - 12.0, 15.0, PorkGrid.ModelAssumption, 8, false, TextFaint);
					LabelLeft(16.0, DetailY + 57.0, InnerW - 12.0, 15.0,
						TEXT("Click any cell to inspect its departure/arrival window; the white frame marks the selected or best cell."),
						8, false, TextFaint);
				}
				else
				{
					LabelLeft(16.0, DetailY + 24.0, InnerW - 12.0, 16.0,
						TEXT("Selected cell has no valid Lambert solution (impact/escape constraint)."), 9, false, AccentOrange);
				}
			}
		}
		else
		{
			LabelCenter(PadX, PorkChartY + 150.0, PorkChartW, 20.0,
				PorkGrid.Error.IsEmpty() ? FString(TEXT("PORKCHOPGRID: no grid computed")) : PorkGrid.Error,
				11, true, AccentOrange);
			LabelCenter(PadX, PorkChartY + 176.0, PorkChartW, 18.0,
				TEXT("PORKCHOPGRID requires a sibling target (same parent body) and a bound origin parking orbit."),
				9, false, PlanTextDim);
			if (!PorkGrid.ModelAssumption.IsEmpty())
			{
				LabelCenter(PadX, PorkChartY + 200.0, PorkChartW, 18.0, PorkGrid.ModelAssumption, 8, false, TextFaint);
			}
		}
		Button(PadX, FooterY, 132.0, FooterH, TEXT("RECOMPUTE"), true, AccentOrange, EHitType::PorkchopRecompute);
		Button(152.0, FooterY, 120.0, FooterH, TEXT("BACK TO PLAN"), true, AccentGreen, EHitType::BackToPlan);
		Button(282.0, FooterY, 116.0, FooterH, TEXT("EXPORT JSON"), true, AccentCyan, EHitType::ExportPlan);
		LabelRight(410.0, FooterY + 7.0, 480.0, 14.0,
			FString::Printf(TEXT("timeout %.0f ms, cancellable | export -> Saved/Telemetry/Plans | [F3] close"), PC->GetPorkchopOptions().MaxComputeMs),
			8, false, TextFaint);
	}

	VisibleRowKeys = VisibleKeys;
	return LayerId + 3;
}

FReply SCosmTransferPlannerPanel::OnMouseButtonDown(
	const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	const FVector2D LocalPos = AllottedGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
	for (int32 Index = HitRegions.Num() - 1; Index >= 0; --Index)
	{
		if (HitRegions[Index].Rect.IsInside(LocalPos))
		{
			const FHitRegion Hit = HitRegions[Index];
			HandleHit(Hit);
			return FReply::Handled();
		}
	}
	if (LocalPos.X >= 0.0 && LocalPos.Y >= 0.0 && LocalPos.X <= PanelW && LocalPos.Y <= PanelH)
	{
		// Drag the window by its header band (tabs/buttons above were already
		// handled by the hit-region loop, so those still click normally).
		if (Host && LocalPos.Y <= 48.0)
		{
			bDraggingWindow = true;
			DragOffset = MouseEvent.GetScreenSpacePosition()
				- AllottedGeometry.LocalToAbsolute(FVector2D::ZeroVector);
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
		// Click inside the panel background: swallow it so the map does not
		// treat it as a world click.
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SCosmTransferPlannerPanel::OnMouseMove(
	const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent)
{
	const FVector2D LocalPos = AllottedGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
	if (bDraggingWindow && Host)
	{
		Host->SetPanelPosition(MouseEvent.GetScreenSpacePosition() - DragOffset);
		return FReply::Handled();
	}
	LastMouseLocal = LocalPos;
	bMouseInside = LocalPos.X >= 0.0 && LocalPos.Y >= 0.0 && LocalPos.X <= PanelW && LocalPos.Y <= PanelH;
	UpdateHoverFromPoint(LocalPos);
	if (bMouseInside)
	{
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	return FReply::Unhandled();
}

FReply SCosmTransferPlannerPanel::OnMouseButtonUp(
	const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent)
{
	if (bDraggingWindow)
	{
		bDraggingWindow = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

FReply SCosmTransferPlannerPanel::OnMouseWheel(
	const FGeometry& AllottedGeometry, const FPointerEvent& MouseEvent)
{
	const FVector2D LocalPos = AllottedGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
	if (!ListRect.IsInside(LocalPos))
	{
		return FReply::Unhandled();
	}
	const float Delta = MouseEvent.GetWheelDelta();
	if (FMath::IsNearlyZero(Delta))
	{
		return FReply::Unhandled();
	}
	const int32 MaxScroll = FMath::Max(0, VisibleRowKeys.Num() - VisibleRows);
	ScrollOffset = FMath::Clamp(ScrollOffset + (Delta > 0.0f ? -2 : 2), 0, MaxScroll);
	Invalidate(EInvalidateWidgetReason::Paint);
	return FReply::Handled();
}

void SCosmTransferPlannerPanel::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	(void)MouseEvent;
	bMouseInside = false;
	LastMouseLocal = FVector2D(-1.0, -1.0);
	ClearHover();
	Invalidate(EInvalidateWidgetReason::Paint);
}

// ---------------------------------------------------------------------------
// SCosmTransferPlanner
// ---------------------------------------------------------------------------

void SCosmTransferPlanner::Construct(const FArguments& InArgs)
{
	const TWeakObjectPtr<ACosmPlayerController> Controller = InArgs._Controller;
	ChildSlot
	[
		SNew(SConstraintCanvas)
		.Visibility(EVisibility::SelfHitTestInvisible)

		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(0.0f, 0.0f))
		.Offset(TAttribute<FMargin>::CreateLambda([this]()
		{
			return FMargin(PanelPos.X, PanelPos.Y, 0.0f, 0.0f);
		}))
		.Alignment(FVector2D(0.0f, 0.0f))
		.AutoSize(true)
		[
			SNew(SBox)
			.WidthOverride(900.0f)
			.HeightOverride(620.0f)
			[
				SAssignNew(Panel, SCosmTransferPlannerPanel)
				.Controller(Controller)
				.Host(this)
			]
		]
	];
	SetVisibility(EVisibility::Collapsed);
}

void SCosmTransferPlanner::SetPanelPosition(const FVector2D& Pos)
{
	FVector2D ViewportSize(1600.0, 900.0);
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->GetViewportSize(ViewportSize);
	}
	PanelPos = FVector2D(
		FMath::Clamp(Pos.X, -(PanelW - 120.0), FMath::Max(0.0, ViewportSize.X - 120.0)),
		FMath::Clamp(Pos.Y, 0.0, FMath::Max(0.0, ViewportSize.Y - 48.0)));
	bPanelPositionInitialized = true;
	Invalidate(EInvalidateWidgetReason::Layout);
}

void SCosmTransferPlanner::Tick(
	const FGeometry& AllottedGeometry,
	const double InCurrentTime,
	const float InDeltaTime)
{
	(void)AllottedGeometry;
	(void)InCurrentTime;
	(void)InDeltaTime;
	if (IsShown() && Panel.IsValid())
	{
		// Live state (orbit, clock, auto-transfer phase, hover) changes outside
		// Slate; repainting each tick keeps the table and map markers current.
		Panel->Invalidate(EInvalidateWidgetReason::Paint);
	}
}

void SCosmTransferPlanner::Show()
{
	if (!bPanelPositionInitialized)
	{
		FVector2D ViewportSize(1600.0, 900.0);
		if (GEngine && GEngine->GameViewport)
		{
			GEngine->GameViewport->GetViewportSize(ViewportSize);
		}
		SetPanelPosition(FVector2D(
			FMath::Max(18.0, ViewportSize.X - PanelW - 18.0), 104.0));
	}
	// The planner host fills the viewport; keep it hit-test invisible so clicks
	// outside the 900x620 panel still reach the F2 hub, visualization windows
	// and the map. Only SCosmTransferPlannerPanel consumes mouse input.
	SetVisibility(EVisibility::SelfHitTestInvisible);
}

void SCosmTransferPlanner::Hide()
{
	SetVisibility(EVisibility::Collapsed);
}

void SCosmTransferPlanner::Toggle()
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

bool SCosmTransferPlanner::IsShown() const
{
	return GetVisibility() != EVisibility::Collapsed;
}

bool SCosmTransferPlanner::IsCursorOverPanel() const
{
	if (!IsShown() || !Panel.IsValid() || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	const FVector2D CursorPos = FSlateApplication::Get().GetCursorPos();
	return Panel->GetCachedGeometry().IsUnderLocation(CursorPos);
}
