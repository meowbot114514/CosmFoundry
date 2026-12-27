#include "CosmAeroInfoWindow.h"
#include "CosmFlightAeroRecorder.h"
#include "CosmPlayerController.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace CosmAeroInfo
{
static const FLinearColor Back(.010f,.024f,.042f), Panel(.020f,.055f,.085f), Line(.06f,.16f,.22f);
static const FLinearColor Ink(.86f,.94f,1.f), Dim(.42f,.62f,.74f), Mint(.11f,.96f,.69f);
static const FLinearColor Blue(.09f,.71f,1.f), Gold(1.f,.64f,.16f), Rose(1.f,.31f,.37f);

class SAeroInfoWindow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAeroInfoWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&, TWeakObjectPtr<ACosmPlayerController> InController, TFunction<void()> InClose)
	{
		Controller = InController;
		CloseAction = InClose;
		SetVisibility(EVisibility::SelfHitTestInvisible);
		auto Button = [this](TFunction<FString()> Label, TFunction<void()> Act)
		{
			return SNew(SButton).HAlign(HAlign_Center).VAlign(VAlign_Center)
				.ButtonColorAndOpacity(FSlateColor(FLinearColor(.035f,.18f,.25f)))
				.ContentPadding(FMargin(8, 2))
				.OnClicked_Lambda([Act]() { Act(); return FReply::Handled(); })
				[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
					.ColorAndOpacity(Ink).Text_Lambda([Label]() { return FText::FromString(Label()); })];
		};
		ChildSlot
		[
			SNew(SOverlay)
			+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0, 8, 10, 0))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
				[
					Button([this]() { return FString(RecordEnabled() ? TEXT("REC ON") : TEXT("REC OFF")); },
						[this]() { SetRecordEnabled(!RecordEnabled()); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					Button([]() { return FString(TEXT("CLOSE")); }, [this]() { if (CloseAction) { CloseAction(); } })
				]
			]
		];
	}

	virtual void Tick(const FGeometry& Geo, double Now, float Dt) override
	{
		SCompoundWidget::Tick(Geo, Now, Dt);
		if (Now < NextPollWall) { return; }
		NextPollWall = Now + 0.08;
		ACosmPlayerController* PC = Controller.Get();
		AVessel* Vessel = PC ? Cast<AVessel>(PC->GetVizVessel()) : nullptr;
		if (Vessel)
		{
			FCosmFlightAeroSample S;
			if (UCosmFlightAeroRecorder::BuildSample(*Vessel, S))
			{
				if (!bHasSample) { HistoryStart = S.UniverseTimeSec; MachSeries.Reset(); QSeries.Reset(); AoaSeries.Reset(); }
				Sample = S;
				bHasSample = true;
				Push(MachSeries, S.UniverseTimeSec - HistoryStart, S.Mach);
				Push(QSeries, S.UniverseTimeSec - HistoryStart, S.DynamicPressurePa * 0.001);
				Push(AoaSeries, S.UniverseTimeSec - HistoryStart, S.AoaDeg);
			}
		}
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle&, bool) const override
	{
		using V = FVector2D;
		auto Box = [&](double X, double Y, double W, double H, FLinearColor Color)
		{
			FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(V(W, H), FSlateLayoutTransform(V(X, Y))),
				FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, Color);
		};
		auto Text = [&](double X, double Y, const FString& S, FLinearColor Color, int Size = 9)
		{
			FSlateDrawElement::MakeText(Out, Layer + 4, Geo.ToPaintGeometry(V(1, 1), FSlateLayoutTransform(V(X, Y))), S,
				FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), Size), ESlateDrawEffect::None, Color);
		};
		const double W = 440.0, H = 372.0;
		Box(0, 0, W, H, Back);
		Box(0, 0, W, 30, Panel);
		Text(14, 8, TEXT("AERO INFO  /  FLIGHT"), Mint, 13);
		Text(196, 12, TEXT("[O]  toggle"), Dim, 8);
		// Recorder status line.
		const UCosmFlightAeroRecorder* Recorder = Controller.IsValid() && Controller->GetWorld()
			? Controller->GetWorld()->GetSubsystem<UCosmFlightAeroRecorder>() : nullptr;
		const bool bRec = RecordEnabled();
		FString FileName = Recorder && !Recorder->GetOutputPath().IsEmpty()
			? FPaths::GetCleanFilename(Recorder->GetOutputPath()) : FString(TEXT("(not started)"));
		Text(14, 38, FString::Printf(TEXT("RECORDER  %s   %s   rows %lld"), bRec ? TEXT("ON") : TEXT("OFF"),
			*FileName.Left(34), Recorder ? Recorder->GetRowsWritten() : int64(0)), bRec ? Mint : Dim, 8);

		if (!bHasSample)
		{
			Box(0, 62, W, 2, Line);
			Text(14, 86, TEXT("NO CONTROLLED VESSEL"), Ink, 11);
			Text(14, 108, TEXT("Board a vessel in flight to see live aerodynamic data."), Dim, 9);
			return Layer + 6;
		}
		Box(0, 62, W, 2, Line);
		const FCosmFlightAeroSample& S = Sample;
		const double Mb = S.MassKg > 0.0 ? S.MassKg : 1.0;
		Text(14, 70, FString::Printf(TEXT("%s   STAGE %d   ALT %.3f km"), *S.Body.Left(18), S.Stage + 1, S.AltitudeM * 0.001), Ink, 10);
		Text(14, 88, FString::Printf(TEXT("SPEED %8.2f m/s    MACH %.3f    q %.3f kPa"), S.SpeedMps, S.Mach, S.DynamicPressurePa * 0.001), Ink);
		Text(14, 104, FString::Printf(TEXT("AIR %.5g kg/m3   %.1f K   a %.1f m/s"), S.DensityKgM3, S.TemperatureK, S.SoundSpeedMps), Ink);
		Text(14, 120, FString::Printf(TEXT("AoA %+6.2f deg   SLIP %+6.2f deg   12g %s"), S.AoaDeg, S.SlipDeg,
			S.bLimited ? TEXT("LIMITED") : TEXT("ok")), S.bLimited ? Rose : Ink);
		Text(14, 136, FString::Printf(TEXT("DRAG %.2f kN   LIFT %.2f kN   LOAD %.2f kN"), S.DragN * 0.001, S.LiftN * 0.001, S.LoadN * 0.001), Ink);
		Text(14, 152, FString::Printf(TEXT("Cd %+.4f   Cl %+.4f   Cm %+.4f   (A %.3g m2, D %.3g m)"), S.Cd, S.Cl, S.Cm, S.RefAreaM2, S.RefDiameterM), Mint);
		Text(14, 168, FString::Printf(TEXT("MASS %.0f kg   FUEL %.0f kg   THR %.1f kN   THRUST %.2f MN"), Mb, S.FuelKg,
			S.Throttle * 100.0, S.ThrustN * 1.0e-6), Ink);

		// Live strip charts (last 240 samples). Geometric scale only.
		auto Chart = [&](double X, double Y, double CW, double CH, const TArray<FVector2D>& Series,
			const TCHAR* Label, FLinearColor Color, TFunctionRef<FString(double)> FormatValue)
		{
			Box(X, Y, CW, CH, Panel);
			double Lo = 0.0, Hi = 0.0;
			if (!Series.IsEmpty())
			{
				Lo = Series[0].Y; Hi = Lo;
				for (const FVector2D& P : Series) { Lo = FMath::Min(Lo, P.Y); Hi = FMath::Max(Hi, P.Y); }
			}
			const double Span = FMath::Max(Hi - Lo, 1.0e-6);
			FString CurText;
			if (!Series.IsEmpty())
			{
				CurText = FormatValue(Series.Last().Y);
			}
			Text(X + 6, Y + 4, FString::Printf(TEXT("%s  %s"), Label, *CurText), Color, 8);
			Text(X + 6, Y + CH - 14, FString::Printf(TEXT("hi %.3g   lo %.3g"), Hi, Lo), Dim, 7);
			if (Series.Num() >= 2)
			{
				TArray<V> Pts;
				Pts.Reserve(Series.Num());
				const double X0 = Series[0].X, X1 = Series.Last().X;
				const double XSpan = FMath::Max(X1 - X0, 1.0e-6);
				for (const FVector2D& P : Series)
				{
					const double U = (P.X - X0) / XSpan;
					const double Vv = (P.Y - Lo) / Span;
					Pts.Add(V(X + 8 + U * (CW - 16), Y + CH - 18 - Vv * (CH - 44)));
				}
				FSlateDrawElement::MakeLines(Out, Layer + 2, Geo.ToPaintGeometry(), Pts, ESlateDrawEffect::None, Color, true, 1.4f);
			}
		};
		Chart(14, 196, 134, 94, MachSeries, TEXT("MACH"), Blue, [](double V) { return FString::Printf(TEXT("%.3f"), V); });
		Chart(153, 196, 134, 94, QSeries, TEXT("q kPa"), Gold, [](double V) { return FString::Printf(TEXT("%.2f"), V); });
		Chart(292, 196, 134, 94, AoaSeries, TEXT("AoA deg"), Mint, [](double V) { return FString::Printf(TEXT("%+.2f"), V); });
		Text(14, 300, FString::Printf(TEXT("VESSEL  %s   GUID %s"), *S.VesselName.Left(24), *S.VesselGuid.Left(8)), Dim, 8);
		Text(14, 314, FString::Printf(TEXT("t %.3f s   (live samples at ~12 Hz wall; recording at cosm.AeroRecordHz = 10 sim Hz)"), S.UniverseTimeSec), Dim, 8);
		return Layer + 6;
	}

private:
	TWeakObjectPtr<ACosmPlayerController> Controller;
	TFunction<void()> CloseAction;
	FCosmFlightAeroSample Sample;
	bool bHasSample = false;
	double HistoryStart = 0.0;
	double NextPollWall = 0.0;
	TArray<FVector2D> MachSeries, QSeries, AoaSeries;
	static constexpr int32 MaxPoints = 240;

	static bool RecordEnabled()
	{
		const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.AeroRecord"));
		return !CVar || CVar->GetInt() != 0;
	}
	static void SetRecordEnabled(bool bEnabled)
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.AeroRecord")))
		{
			CVar->Set(bEnabled ? 1 : 0, ECVF_SetByConsole);
		}
	}
	static void Push(TArray<FVector2D>& Series, double X, double Y)
	{
		Series.Emplace(X, Y);
		if (Series.Num() > MaxPoints) { Series.RemoveAt(0, Series.Num() - MaxPoints); }
	}
};

TSharedRef<SWidget> Create(TWeakObjectPtr<ACosmPlayerController> Controller, TFunction<void()> OnClose)
{
	return SNew(SOverlay)
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0, 64, 22, 0))
		[
			SNew(SBox).WidthOverride(440).HeightOverride(372)
			[
				SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"))).BorderBackgroundColor(Back)
				.Padding(0)[SNew(SAeroInfoWindow, Controller, OnClose)]
			]
		];
}
}
