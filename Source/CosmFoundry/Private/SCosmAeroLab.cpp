#include "CosmAeroLab.h"
#include "CosmAeroCfd.h"
#include "CosmAeroView.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselTypes.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SCanvas.h"
#include "Widgets/Text/STextBlock.h"
#include "UObject/StrongObjectPtr.h"

namespace CosmAeroLab
{
static const FLinearColor Back(.006f,.014f,.027f), Panel(.013f,.032f,.056f), Grid(.035f,.083f,.12f);
static const FLinearColor Ink(.85f,.94f,1.f), Dim(.36f,.56f,.69f), Mint(.11f,.96f,.69f);
static const FLinearColor Blue(.09f,.71f,1.f), Gold(1.f,.64f,.16f), Rose(1.f,.31f,.37f);
constexpr int32 PageSize = 10;

/** Blue -> cyan -> green -> yellow -> red/white heat scale used by the CFD reference view. */
static FLinearColor CfdHeat(double T)
{
	T = FMath::Clamp(T, 0.0, 1.0);
	static const FLinearColor Stops[] = {
		FLinearColor(.018f,.035f,.16f), FLinearColor(.03f,.27f,.72f), FLinearColor(.02f,.72f,.86f),
		FLinearColor(.16f,.86f,.52f), FLinearColor(.98f,.86f,.22f), FLinearColor(.98f,.36f,.13f),
		FLinearColor(1.f,.96f,.88f)
	};
	const double Scaled = T * 6.0;
	const int32 I = FMath::Min(5, FMath::FloorToInt(Scaled));
	const float U = float(Scaled - I);
	const FLinearColor& A = Stops[I];
	const FLinearColor& B = Stops[I + 1];
	return FLinearColor(A.R + (B.R - A.R) * U, A.G + (B.G - A.G) * U, A.B + (B.B - A.B) * U, 1.f);
}

class STunnel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STunnel) {}
	SLATE_END_ARGS()
	struct FInit
	{
		TArray<FCosmBodyInfo> Bodies;
		FString Title;
		TSharedPtr<FBaseline> Pin;
		bool bStandalone = false;
		TFunction<void()> Close;
	};

	void Construct(const FArguments&, UVesselDefinition* Source, TSharedRef<FInit> Init)
	{
		SetVisibility(EVisibility::Visible);
		Pin = Init->Pin.ToSharedRef();
		bStandalone = Init->bStandalone;
		CloseAction = Init->Close;
		Craft.Reset(Source);
		Title = Init->Title.Left(24);
		Bodies = MoveTemp(Init->Bodies);
		Bodies.RemoveAll([](const FCosmBodyInfo& B){ return !B.bHasSurface; });
		if (Bodies.IsEmpty()) { Bodies.AddDefaulted(); }
		BodyIndex = FMath::Max(0, Bodies.IndexOfByPredicate([](const auto& B){ return B.Name == TEXT("Foundry-1"); }));
		HomeIndex = BodyIndex;
		for (const auto& Inst : Source->Parts) { LastStage = FMath::Max(LastStage, int32(Inst.Stage)); }
		TSharedRef<SCanvas> Canvas = SNew(SCanvas).Visibility(EVisibility::SelfHitTestInvisible);
		ChildSlot[Canvas];
		auto Button = [&](int X,int Y,int W,TFunction<FString()> Label,TFunction<void()> Act, FName ButtonTag = NAME_None,
			TSharedPtr<SWidget>* Out = nullptr)
		{
			TSharedRef<SButton> Btn = SNew(SButton).Tag(ButtonTag).HAlign(HAlign_Center).VAlign(VAlign_Center)
				.ButtonColorAndOpacity(FSlateColor(FLinearColor(.035f,.18f,.25f)))
				.OnClicked_Lambda([Act](){ Act(); return FReply::Handled(); })
				[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"),10))
				.ColorAndOpacity(Ink).Text_Lambda([Label](){return FText::FromString(Label());})];
			if (Out) { *Out = Btn; }
			Canvas->AddSlot().Position(FVector2D(X,Y)).Size(FVector2D(W,30))[Btn];
		};
		Button(300,14,82,[this](){return FString(bSolid?TEXT("2D MAP"):TEXT("3D VIEW"));},
			[this](){ToggleView();},TEXT("LabView"));
		Button(388,14,86,[this](){return FString(bCfdMode?TEXT("EXIT CFD"):TEXT("CFD VIEW"));},
			[this](){ToggleCfd();},TEXT("LabCfd"));
		Button(480,14,96,[this](){return FString(Pin->Label.IsEmpty()?TEXT("PIN RUN"):TEXT("UNPIN"));},
			[this](){Hold();},TEXT("LabHold"));
		Button(582,14,108,[this](){return FString(bResponse?TEXT("SWEEPS"):TEXT("RELEASE 5s"));},
			[this](){Release();},TEXT("LabRelease"));
		Button(696,14,134,[this](){return FString(Reference.IsValid()
			? (bStandalone ? TEXT("STOCK CRAFT") : TEXT("VAB DESIGN")) : TEXT("TEST ADAPTERS"));},
			[this](){ SwitchArticle(); },TEXT("LabAdapters"));
		Button(836,14,76,[]{return FString(TEXT("RESET"));},[this](){Input = {}; BodyIndex = HomeIndex; bSpeed = false; bCfdPinned = false; Refresh();});
		Button(918,14,112,[]{return FString(TEXT("EXPORT CSV"));},[this](){Export();},TEXT("LabExport"));
		Button(1036,14,140,[this](){return FString(bStandalone ? TEXT("EXIT") : TEXT("BACK TO VAB"));},
			[this](){if (CloseAction) { CloseAction(); }},TEXT("LabClose"));
		Button(36,104,212,[this](){return Bodies[BodyIndex].Name.ToString().Left(21) + TEXT("    >");},
			[this](){BodyIndex = (BodyIndex+1)%Bodies.Num(); Refresh();});
		auto Field = [&](int Row, double* Target, double Low, double High, double Step)
		{
			Canvas->AddSlot().Position(FVector2D(143,147+Row*38)).Size(FVector2D(105,28))
			[SNew(SSpinBox<double>).MinValue(Low).MaxValue(High).Delta(Step)
				.MaxFractionalDigits(3).Value_Lambda([Target](){return *Target;})
				.OnValueChanged_Lambda([this,Target,Low,High](double Value)
				{
					if (!FMath::IsFinite(Value)) { return; }
					Value = FMath::Clamp(Value,Low,High);
					if (Value != *Target) { *Target = Value; bDirty = true; }
				})];
		};
		Field(0,&Input.AltitudeKm,0,1000,.1);
		Button(36,184,99,[this](){return FString(bSpeed ? TEXT("m/s   <>") : TEXT("Mach   <>"));},
			[this]()
			{
				if (bDirty) { Refresh(); }
				if (!bSpeed) { Airspeed = Tunnel.Result.SpeedMps; }
				bSpeed = !bSpeed;
				Refresh();
			});
		Canvas->AddSlot().Position(FVector2D(143,185)).Size(FVector2D(105,28))
		[SNew(SSpinBox<double>).MinValue(0.).MaxValue_Lambda([this](){return bSpeed ? 30000. : 100.;})
			.Delta(.01).MaxFractionalDigits(3).Value_Lambda([this](){return bSpeed ? Airspeed : Input.Mach;})
			.OnValueChanged_Lambda([this](double Value)
			{
				if (!FMath::IsFinite(Value)) { return; }
				(bSpeed ? Airspeed : Input.Mach) = FMath::Clamp(Value,0.,bSpeed ? 30000. : 100.);
				bDirty = true;
			})];
		Field(2,&Input.Alpha,-180,180,.5);
		Field(3,&Input.Beta,-90,90,.5);
		Field(4,&Input.Roll,-180,180,1);
		Field(5,&Input.Fuel,0,100,1);
		Button(36,378,212,[this](){return FString::Printf(TEXT("STAGE    %d / %d     >"),Input.Stage+1,LastStage+1);},
			[this](){Input.Stage = (Input.Stage+1)%(LastStage+1); Refresh();});
		Button(36,418,212,[this](){return FString(Input.bLimit ? TEXT("FLIGHT    /    12 g") : TEXT("RAW    /    NO CAP"));},
			[this](){Input.bLimit = !Input.bLimit; Refresh();});
		Button(1045,76,58,[]{return FString(TEXT("<"));},[this](){Page = FMath::Max(0,Page-1); Selected = INDEX_NONE; Invalidate(EInvalidateWidgetReason::Paint);},NAME_None,&PagePrevButton);
		Button(1110,76,58,[]{return FString(TEXT(">"));},[this](){if ((Page+1)*PageSize < Tunnel.Parts.Num()) { ++Page; Selected = INDEX_NONE; Invalidate(EInvalidateWidgetReason::Paint); }},NAME_None,&PageNextButton);
		Refresh();
	}

	virtual void Tick(const FGeometry& Geo, double Now, float Dt) override
	{
		SCompoundWidget::Tick(Geo,Now,Dt);
		if (bDirty) { Refresh(); }
		if (bSolid && View)
		{
			View->Capture();
			Phase = FMath::Fmod(Now*.38,1.);
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
	virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event) override
	{
		if (!HasMouseCapture() || !bSolid) { return FReply::Unhandled(); }
		const FVector2D Here = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		const FVector2D Delta = Here-LastDrag;
		View->Orbit(Delta.Y*.6,Delta.X*.5);
		LastDrag=Here;
		return FReply::Handled();
	}
	virtual FReply OnMouseButtonUp(const FGeometry&,const FPointerEvent&) override
	{
		return HasMouseCapture() ? FReply::Handled().ReleaseMouseCapture() : FReply::Unhandled();
	}
	virtual FReply OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event) override
	{
		if (Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Handled(); }
		if (bDirty) { Refresh(); }
		const FVector2D P = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		if (bCfdMode)
		{
			if (P.X >= 755 && P.X < 1175 && P.Y >= 140 && P.Y < 420)
			{
				const int32 Row = FMath::FloorToInt((P.Y-140.)/28.);
				if (CfdSets.IsValidIndex(Row))
				{
					CfdIndex = Row;
					bCfdPinned = true;
					Invalidate(EInvalidateWidgetReason::Paint);
				}
			}
			return FReply::Handled();
		}
		if (bSolid && P.X>=285 && P.X<=725 && P.Y>=148 && P.Y<=368)
		{
			LastDrag=P;
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
		if (P.X >= 755 && P.X < 1175 && P.Y >= 140 && P.Y < 420)
		{
			const int32 Rank = Page*PageSize + FMath::FloorToInt((P.Y-140.)/28.);
			const auto& Rows = Frame == INDEX_NONE ? Tunnel.Order : Sample.Order;
			if (Rows.IsValidIndex(Rank))
			{
				Selected = Selected == Rows[Rank] ? INDEX_NONE : Rows[Rank];
				Invalidate(EInvalidateWidgetReason::Paint);
			}
		}
		if (P.Y >= 520 && P.Y <= 638)
		{
			for (int I=0; I<3; ++I)
			{
				const auto& Curve = bResponse ? Trace.Alpha : (I == 0 ? Tunnel.Drag : Tunnel.Lift);
				const double Fraction = (P.X-96.-390.*I)/284.;
				if (Curve.IsEmpty() || Fraction<0. || Fraction>1.) { continue; }
				if (bResponse)
				{
					Seek(Fraction*5.);
					break;
				}
				const double Value = FMath::Lerp(Curve[0].X,Curve.Last().X,Fraction);
				if (I == 0) { bSpeed = false; Input.Mach = Value; }
				else { Input.Alpha = Value; }
				Refresh();
				break;
			}
		}
		return FReply::Handled();
	}
	virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override { return FReply::Handled(); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
		int32, const FWidgetStyle&, bool) const override;
private:
	bool bStandalone = false;
	TFunction<void()> CloseAction;
	TStrongObjectPtr<UVesselDefinition> Craft, Reference;
	TArray<FCosmBodyInfo> Bodies;
	FString Title, Status;
	int32 Selected = INDEX_NONE;
	int32 BodyIndex = 0, HomeIndex = 0, Page = 0, LastStage = 0;
	bool bDirty = false, bSpeed = false;
	double Airspeed = 0.;
	FTunnel Tunnel;
	FSettings Input;
	TSharedPtr<FBaseline> Pin;
	TUniquePtr<FArticleView> View;
	FResponse Trace;
	FTunnel Sample;
	int32 Frame = INDEX_NONE;

	void Seek(double Seconds)
	{
		if (!bResponse || Trace.Alpha.IsEmpty()) { return; }
		Frame = FMath::Clamp(FMath::RoundToInt(Seconds*120.),0,Trace.Alpha.Num()-1);
		Sample = Tunnel;
		Sample.ReadSample(Trace,Frame,Input);
		Selected = INDEX_NONE;
		Page = 0;
		if (bSolid) { View->SetPose(Trace.Attitude[Frame]); }
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void ResetPose()
	{
		Frame = INDEX_NONE;
		if (View && View->Ready()) { View->SetPose(FQuat::Identity); }
	}
	bool bSolid = false, bResponse = false, bCfdMode = false, bCfdPinned = false, bCfdLoaded = false;
	int32 CfdIndex = INDEX_NONE;
	TArray<FCfdDataset> CfdSets;
	TSharedPtr<SWidget> PagePrevButton, PageNextButton;
	double Phase = 0.;
	FVector2D LastDrag = FVector2D::ZeroVector;

	UVesselDefinition& Article() const { return *(Reference.IsValid() ? Reference.Get() : Craft.Get()); }

	void EnsureCfd()
	{
		if (bCfdLoaded) { return; }
		bCfdLoaded = true;
		CfdSets = LoadCfdDatasets();
		if (!CfdSets.IsEmpty()) { CfdIndex = SelectCfdNearestMach(CfdSets, Input.Mach); }
	}
	void SelectCfdNearest()
	{
		if (!CfdSets.IsEmpty()) { CfdIndex = SelectCfdNearestMach(CfdSets, Input.Mach); }
	}
	void ToggleCfd()
	{
		if (bDirty) { Refresh(); }
		if (!bCfdMode)
		{
			bCfdMode = true;
			bSolid = false;
			bCfdPinned = false;
			EnsureCfd();
			SelectCfdNearest();
		}
		else { bCfdMode = false; }
		if (PagePrevButton.IsValid()) { PagePrevButton->SetVisibility(bCfdMode ? EVisibility::Collapsed : EVisibility::Visible); }
		if (PageNextButton.IsValid()) { PageNextButton->SetVisibility(bCfdMode ? EVisibility::Collapsed : EVisibility::Visible); }
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void ToggleView()
	{
		if (bDirty) { Refresh(); }
		if (bCfdMode) { bCfdMode = false; bSolid = false; }
		bSolid = !bSolid;
		if (bSolid)
		{
			if (!View) { View = MakeUnique<FArticleView>(); }
			View->Build(Article(),Tunnel);
			if (Frame != INDEX_NONE && View->Ready()) { View->SetPose(Trace.Attitude[Frame]); }
			if (!View->Ready()) { bSolid = false; Status = TEXT("3D needs 1 to 512 parts"); }
		}
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void Hold()
	{
		if (bDirty) { Refresh(); }
		if (!Pin->Label.IsEmpty()) { *Pin = FBaseline{}; }
		else if (!Tunnel.Drag.IsEmpty())
		{
			Pin->Label = FString::Printf(TEXT("%s  S%d   M%.2f   %.1f deg   %.0f%% fuel   D %.2f m   %s"),
				Reference.IsValid()?TEXT("Adapters"):*Title.Left(16),Input.Stage+1,Input.Mach,Input.Alpha,Input.Fuel,
				Tunnel.Diameter,Input.bLimit?TEXT("12g"):TEXT("RAW"));
			Pin->Drag = Tunnel.Drag;
			Pin->Lift = Tunnel.Lift;
			Pin->Pitch = Tunnel.Pitch;
			Pin->Response = Trace;
		}
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void Release()
	{
		if (bDirty) { Refresh(); }
		if (bResponse) { bResponse=false; ResetPose(); Selected=INDEX_NONE; }
		else if (Tunnel.Parts.Num()>512) { Status = TEXT("Release supports up to 512 parts"); }
		else
		{
			Trace = Tunnel.Release(Article(),Input);
			bResponse = !Trace.Alpha.IsEmpty();
			Status = bResponse ? FString() : FString(TEXT("Release requires air flow"));
		}
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void SwitchArticle()
	{
		if (Reference.IsValid()) { Reference.Reset(); }
		else
		{
			Reference.Reset(MakeReducerStack());
			if (!Reference.IsValid()) { Status = TEXT("Missing stock parts"); return; }
		}
		Input.Stage = 0;
		LastStage = 0;
		for (const auto& Inst : (Reference.IsValid() ? Reference.Get() : Craft.Get())->Parts)
		{
			LastStage = FMath::Max(LastStage, int32(Inst.Stage));
		}
		Tunnel = FTunnel{};
		Refresh();
	}

	void Refresh()
	{
		if (bSpeed)
		{
			const double Sound = Bodies[BodyIndex].SampleAir(Input.AltitudeKm * 1000.).SoundSpeedMps;
			Input.Mach = Sound > 0. ? Airspeed / Sound : 0.;
		}
		const bool bNewGeometry = Tunnel.CachedStage != Input.Stage;
		Tunnel.Evaluate(Article(), Bodies[BodyIndex], Input);
		ResetPose();
		Trace = {};
		bResponse = false;
		if (bSolid && bNewGeometry)
		{
			View->Build(Article(),Tunnel);
			if (!View->Ready()) { bSolid=false; }
		}
		Page = 0;
		Selected = INDEX_NONE;
		bDirty = false;
		Status.Reset();
		if (bCfdMode)
		{
			EnsureCfd();
			if (!bCfdPinned) { SelectCfdNearest(); }
		}
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	void Export()
	{
		if (bDirty) { Refresh(); }
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("AeroLab");
		IFileManager::Get().MakeDirectory(*Folder,true);
		const FString Name = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S-%s")) + TEXT(".csv");
		FString Data = Tunnel.Csv(Bodies[BodyIndex],Input);
		if (!Trace.Alpha.IsEmpty())
		{
			Data += TEXT("\ntime_s,alpha_deg,beta_deg,rate_deg_s\n");
			for (int32 I=0; I<Trace.Alpha.Num(); ++I)
			{
				Data += FString::Printf(TEXT("%.9g,%.9g,%.9g,%.9g\n"),Trace.Alpha[I].X,Trace.Alpha[I].Y,Trace.Slip[I].Y,Trace.Rate[I].Y);
			}
		}
		Status = FFileHelper::SaveStringToFile(Data, *(Folder / Name),
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ? TEXT("Saved/AeroLab/") + Name : TEXT("Export failed");
		Invalidate(EInvalidateWidgetReason::Paint);
	}
};

static TSharedRef<SWidget> CreateView(UVesselDefinition& Craft, const TArray<FCosmBodyInfo>& Bodies, const FString& Title,
	TSharedRef<FBaseline> Pin, bool bStandalone, TFunction<void()> Close)
{
	TSharedRef<STunnel::FInit> Init = MakeShared<STunnel::FInit>();
	Init->Bodies = Bodies;
	Init->Title = Title;
	Init->Pin = Pin;
	Init->bStandalone = bStandalone;
	Init->Close = Close;
	return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"))).BorderBackgroundColor(Back)
	.Padding(0)[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
		[SNew(SBox).WidthOverride(1200).HeightOverride(680)
			[SNew(STunnel, &Craft, Init).Tag(TEXT("LabPlots"))]]];
}

TSharedRef<SWidget> Create(UCosmVabSubsystem& Vab, UVesselDefinition& Craft, TSharedRef<FBaseline> Pin)
{
	TArray<FCosmBodyInfo> Bodies;
	if (const UWorld* World = Vab.GetWorld())
	{
		if (const UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>())
		{
			Orbit->GetAllBodies(Bodies);
		}
	}
	TWeakObjectPtr<UCosmVabSubsystem> WeakVab(&Vab);
	TFunction<void()> Close = [WeakVab]() { if (WeakVab.IsValid()) { WeakVab->CloseAeroLab(); } };
	return CreateView(Craft, Bodies, Vab.GetCraftName(), Pin, false, Close);
}

TSharedRef<SWidget> CreateStandalone(UVesselDefinition& Craft, const TArray<FCosmBodyInfo>& Bodies,
	const FString& Title, TSharedRef<FBaseline> Pin, TFunction<void()> OnClose)
{
	return CreateView(Craft, Bodies, Title, Pin, true, OnClose);
}

int32 STunnel::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip,
	FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool Enabled) const
{
	using V = FVector2D;
	auto Box = [&](double X,double Y,double W,double H,FLinearColor Color)
	{
		FSlateDrawElement::MakeBox(Out,Layer,Geo.ToPaintGeometry(V(W,H),FSlateLayoutTransform(V(X,Y))),
			FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None,Color);
	};
	auto Text = [&](double X,double Y,const FString& S,FLinearColor Color,int Size = 10)
	{
		FSlateDrawElement::MakeText(Out,Layer+4,Geo.ToPaintGeometry(V(1,1),FSlateLayoutTransform(V(X,Y))),S,
			FCoreStyle::GetDefaultFontStyle(TEXT("Bold"),Size),ESlateDrawEffect::None,Color);
	};
	auto Line = [&](TArray<V> Points,FLinearColor Color,float Width = 1.f,int Depth = 1)
	{
		FSlateDrawElement::MakeLines(Out,Layer+Depth,Geo.ToPaintGeometry(),Points,ESlateDrawEffect::None,Color,true,Width);
	};
	const auto& T = Frame == INDEX_NONE ? Tunnel : Sample;
	const auto& R = T.Result;
	const bool bFlow = R.DynamicPressurePa > 0. && !T.Parts.IsEmpty();
	Box(0,0,1200,680,Back);
	Text(24,13,TEXT("AERO LAB"),Mint,17);
	Text(157,21,Reference.IsValid() ? FString(TEXT("Reducer stack")) : Title.Left(15),Ink,10);
	if (!Pin->Label.IsEmpty()) { Text(30,45,TEXT("PIN   /   ")+Pin->Label,Rose,9); }
	Text(685,45,Status,Dim,9);
	Box(20,62,244,404,Panel);
	Box(274,62,462,404,Panel);
	Box(746,62,434,404,Panel);
	Text(36,77,TEXT("01    FLOW CONDITIONS"),Blue);
	const TCHAR* Labels[] = {TEXT("Altitude  km"),TEXT(""),bResponse?TEXT("Initial AoA"):TEXT("AoA  deg"),bResponse?TEXT("Initial slip"):TEXT("Slip  deg"),TEXT("Roll  deg"),TEXT("Fuel  %")};
	for (int I=0;I<6;++I) Text(36,152+38*I,Labels[I],Ink);
	const FCfdDataset* Cfd = bCfdMode && CfdSets.IsValidIndex(CfdIndex) ? &CfdSets[CfdIndex] : nullptr;
	if (bCfdMode)
	{
		Text(290,77,TEXT("02    CFD REFERENCE    /    SU2 RANS SST"),Blue);
		if (!Cfd)
		{
			Text(290,130,CfdSets.IsEmpty() ? TEXT("NO CFD DATASETS") : TEXT("NO DATASET SELECTED"),Rose,11);
			Text(290,156,TEXT("Run Tools/AeroCfd/export_cfd_view.py to write *.cfd.json"),Dim,9);
			Text(290,174,TEXT("Reference fields are canonical SU2 RANS results, not current vessel loads."),Dim,9);
		}
		else
		{
			Text(290,104,FString::Printf(TEXT("%s   /   M %.2f   /   AoA %.1f deg   /   Re %.3g"),
				*Cfd->Title.Left(28),Cfd->Mach,Cfd->AlphaDeg,Cfd->Reynolds),Ink,9);
			Text(290,124,FString::Printf(TEXT("%s   /   %d cells   /   %d iter   /   CD %.3f   /   Cp %.2f .. %.2f"),
				*Cfd->Solver.Left(24),Cfd->MeshCells,Cfd->Iterations,Cfd->FinalCd,Cfd->CpMin,Cfd->CpMax),Dim,8);
		}
	}
	else
	{
	Text(290,77,bSolid?TEXT("02    3D   /   DRAG"):TEXT("02    LOAD MAP"),Blue);
	Text(431,78,TEXT("CM"),Gold,9);
	Text(471,78,TEXT("CP*"),Blue,9);
	Text(512,78,TEXT("PART FORCE"),Mint,9);
	Text(624,78,T.Parts.IsEmpty() ? TEXT("NO PARTS") : T.Air.DensityKgM3<=0 ? TEXT("VACUUM") :
		T.bLimited ? TEXT("12 g LIMIT") : bResponse ? TEXT("RELEASE") : TEXT("STEADY"),T.bLimited ? Rose : Ink,9);
	Text(290,104,FString::Printf(TEXT("%.1f m/s    M %.2f    %.2f kPa    %.4g kg/m3    %.0f K"),
		bSpeed ? Airspeed : R.SpeedMps,R.Mach,R.DynamicPressurePa*.001,T.Air.DensityKgM3,T.Air.TemperatureK),Ink);
	Text(290,126,FString::Printf(TEXT("%.0f kg    S %.3g m2    D %.3g m    CM z %+.2f m"),T.Mass,T.Area,T.Diameter,T.Center.Z),Dim,9);
	if (Frame != INDEX_NONE)
	{
		Text(292,374,FString::Printf(TEXT("t %.2f s     AoA %+.1f     Slip %+.1f     Rate %.1f deg/s"),
			Trace.Alpha[Frame].X,Trace.Alpha[Frame].Y,Trace.Slip[Frame].Y,Trace.Rate[Frame].Y),Mint,9);
	}
	else Text(292,374,T.PitchMargin.IsSet() ? FString::Printf(TEXT("Pitch margin  %+.2f D   /   +/-2 deg, zero slip, raw"),T.PitchMargin.GetValue())
		: FString(TEXT("Pitch margin unavailable")),Dim,9);
	Text(292,397,FString::Printf(TEXT("Drag %.3g kN      Lift %.3g kN      My' %+.3g kNm"),
		R.DragN*.001,R.LiftN*.001,(R.TorqueLocalNm | T.PitchAxis)*.001),Ink);
	Text(292,424,bFlow ? FString::Printf(TEXT("Cd %.4f       Cl %+.4f       Cm %+.4f"),T.Coeff.Cd,T.Coeff.Cl,T.Coeff.Cm)
		: FString(TEXT("No dynamic pressure   /   coefficients unavailable")),Mint,11);
	}

	if (!bCfdMode)
	{
	if (bSolid && View)
	{
		Out.PushClip(FSlateClippingZone(Geo.ToPaintGeometry(V(440,220),FSlateLayoutTransform(V(285,148)))));
		FSlateDrawElement::MakeBox(Out,Layer+1,Geo.ToPaintGeometry(V(440,220),FSlateLayoutTransform(V(285,148))),
			&View->Brush,ESlateDrawEffect::NoBlending,FLinearColor::White);
		const V Wind = -View->Vector(T.Direction).GetSafeNormal();
		if (bFlow && !Wind.IsNearlyZero())
		{
			// Geometric guides, not a pressure solution. Deflect lanes around the projected
			// assembly by the maximum local normal clearance at each streamwise sample.
			const V Origin(505,258), Across(-Wind.Y,Wind.X);
			struct FSection { double X,Y,Radius,Half; };
			TArray<FSection> Sections;
			for (const auto& P : T.Parts)
			{
				const V C = View->Position(P.RelPosM)-Origin;
				double Radius=0., Half=0.;
				for (int Axis=0; Axis<3; ++Axis)
				{
					FVector Unit=FVector::ZeroVector;
					Unit[Axis]=P.DimsM[Axis]*.5;
					const V Edge=View->Position(P.Orientation.RotateVector(Unit)+P.RelPosM)-Origin-C;
					Radius+=FMath::Abs(Edge|Across);
					Half+=FMath::Abs(Edge|Wind);
				}
				Sections.Add({C|Wind,C|Across,Radius,Half});
			}
			for (double Side : {-1.,1.})
			{
				TArray<V> Lanes[5];
				for (int Step=-64;Step<=64;++Step)
				{
					const double X=4.*Step;
					double Offset=0.;
					for (const auto& S : Sections)
					{
						const double Gap=FMath::Max(0.,FMath::Abs(X-S.X)-S.Half);
						const double W=FMath::Max(35.,S.Radius*1.6);
						Offset=FMath::Max(Offset,(S.Radius+Side*S.Y+2.)*FMath::Exp(-FMath::Square(Gap/W)));
					}
					// Lanes narrow smoothly but retain positive separation even broadside.
					const double Spacing = 21./(1.+Offset*.018);
					for (int J=0;J<5;++J)
					{
						const double Y=7.+Offset+J*Spacing;
						Lanes[J].Add(Origin+Wind*X+Across*(Side*Y));
					}
				}
				for (auto& Lane : Lanes)
				{
					const auto Raw = Lane;
					for (int K=3;K<Lane.Num()-3;++K)
					{
						Lane[K]=(Raw[K]*4.+(Raw[K-1]+Raw[K+1])*3.+(Raw[K-2]+Raw[K+2])*2.+Raw[K-3]+Raw[K+3])/16.;
					}
					Line(Lane,FLinearColor(.04f,.43f,.65f,.48f),1.f,2);
					for (int J=0;J<4;++J)
					{
						const int K=J*32+FMath::FloorToInt(Phase*32.);
						Line({Lane[K],Lane[K+1]},Blue,2.f,2);
					}
				}
			}
		}
		const double Peak=T.Order.IsEmpty()?0.:T.Forces[T.Order[0]].Size();
		if (Peak>0.)
		{
			for (int J=Page*PageSize;J<FMath::Min((Page+1)*PageSize,T.Order.Num());++J)
			{
				const int I=T.Order[J];
				if (Selected!=INDEX_NONE && I!=Selected) { continue; }
				const V D=View->Vector(T.Forces[I]);
				if (D.IsNearlyZero()) { continue; }
				const V A=View->Position(T.Points[I]), U=D.GetSafeNormal(), N(-U.Y,U.X);
				const V B=A+U*(8.+32.*FMath::Sqrt(D.Size()/Peak));
				Line({A,B,B-U*6.+N*3.,B,B-U*6.-N*3.},Selected==I?Rose:Mint,2.f,3);
			}
			const V CP=View->Position(R.CenterOfPressureLocalM);
			Line({CP+V(0,-7),CP+V(7,0),CP+V(0,7),CP+V(-7,0),CP+V(0,-7)},Blue,2.f,3);
		}
		const V CM=View->Position(T.Center);
		Line({CM-V(6,0),CM+V(6,0)},Gold,3,3);
		Line({CM-V(0,6),CM+V(0,6)},Gold,3,3);
		Text(295,153,TEXT("FLOW GUIDE   /   DRAG TO ORBIT"),Dim,8);
		Out.PopClip();
	}
	else
	{
	// Orthographic projection of each oriented physics envelope onto the pitch plane.
	const V Origin(503,266);
	for (int I=-5;I<=5;++I) Line({Origin+V(I*36,-110),Origin+V(I*36,110)},Grid);
	for (int I=-3;I<=3;++I) Line({Origin+V(-207,I*36),Origin+V(207,I*36)},Grid);
	auto Project = [&](const FVector& P){return V(P.Z,-(P | T.Normal));};
	FBox2D Bounds(ForceInit);
	TArray<FBox2D> Hulls;
	for (const auto& P : T.Parts)
	{
		FBox2D Hull(ForceInit);
		for (int I=0;I<8;++I)
		{
			const FVector Corner(I&1?.5:-.5,I&2?.5:-.5,I&4?.5:-.5);
			Hull += Project(P.RelPosM + P.Orientation.RotateVector(Corner * P.DimsM));
		}
		Bounds += Hull;
		Hulls.Add(Hull);
	}
	if (bFlow)
	{
		const V Wind = -Project(T.Direction).GetSafeNormal();
		const V Tip = V(334,190)+Wind*23., N(-Wind.Y,Wind.X);
		Line({Tip-Wind*46.,Tip,Tip-Wind*6.+N*3.,Tip,Tip-Wind*6.-N*3.},Blue,2.f);
		Text(314,156,TEXT("FLOW"),Blue,8);
	}
	if (Bounds.bIsValid)
	{
		const double Scale = FMath::Min(316./FMath::Max(.01,Bounds.GetSize().X),132./FMath::Max(.01,Bounds.GetSize().Y));
		auto Map = [&](V P){return Origin + (P-Bounds.GetCenter())*Scale;};
		auto Outline = [&](int I,FLinearColor Tint,float Width,int Depth)
		{
			const auto& P = T.Parts[I];
			const V A=Map(Hulls[I].Min), B=Map(Hulls[I].Max);
			const V Axis = Project(P.Orientation.GetAxisZ());
			if (P.TopDiameterM<=0. || Axis.SizeSquared()<1.e-6)
			{
				Line({A,V(B.X,A.Y),B,V(A.X,B.Y),A},Tint,Width,Depth);
				return;
			}
			const V Radial = V(-Axis.Y,Axis.X).GetSafeNormal() * (.5*Scale);
			const V Low = Map(Project(P.RelPosM)-Axis*(.5*P.DimsM.Z));
			const V High = Map(Project(P.RelPosM)+Axis*(.5*P.DimsM.Z));
			Line({Low+Radial*P.DimsM.X,High+Radial*P.TopDiameterM,High-Radial*P.TopDiameterM,
				Low-Radial*P.DimsM.X,Low+Radial*P.DimsM.X},Tint,Width,Depth);
		};
		const double Peak = T.Forces[T.Order[0]].Size();
		for (int I=0;I<Hulls.Num();++I)
		{
			const FLinearColor Color = FLinearColor::LerpUsingHSV(Dim,Gold,Peak>0 ? T.Forces[I].Size()/Peak : 0.);
			Outline(I,Color,1.6f,1);
		}
		for (int J=Page*PageSize;J<FMath::Min((Page+1)*PageSize,T.Order.Num());++J)
		{
			const int I = T.Order[J];
			if (Selected != INDEX_NONE && I != Selected) { continue; }
			if (I == Selected)
			{
				Outline(I,Rose,3.f,2);
			}
			const V D = Project(T.Forces[I]);
			if (D.Size() <= 1.e-7) continue;
			const V A=Map(Project(T.Points[I])), U=D.GetSafeNormal(), Side(-U.Y,U.X);
			const V B=A+U*(8.+32.*FMath::Sqrt(D.Size()/Peak));
			Line({A,B,B-U*6.+Side*3.,B,B-U*6.-Side*3.},Mint,1.7f,2);
		}
		const V CM=Map(Project(T.Center));
		Line({CM-V(6,0),CM+V(6,0)},Gold,3,3);
		Line({CM-V(0,6),CM+V(0,6)},Gold,3,3);
		if (Peak>0.)
		{
			const V CP=Map(Project(R.CenterOfPressureLocalM));
			Line({CP+V(0,-8),CP+V(8,0),CP+V(0,8),CP+V(-8,0),CP+V(0,-8)},Blue,2,3);
		}
	}
	}
	}
	else if (Cfd)
	{
		// Offline SU2 CFD reference map: Mach heat map + contours + surface Cp ring.
		const double XMin = Cfd->Field.XMin, XMax = Cfd->Field.XMax, YMin = Cfd->Field.YMin, YMax = Cfd->Field.YMax;
		const double MX = 300., MY = 150., MW = 270., MH = 240.;
		auto MapPt = [&](double XOverD, double YOverD)
		{
			return V(MX + (XOverD - XMin) / FMath::Max(1.e-9, XMax - XMin) * MW,
				MY + (1.0 - (YOverD - YMin) / FMath::Max(1.e-9, YMax - YMin)) * MH);
		};
		Box(MX, MY, MW, MH, FLinearColor(.004f,.008f,.014f));
		if (Cfd->Field.IsValid())
		{
			const int32 Nx = Cfd->Field.Nx, Ny = Cfd->Field.Ny;
			const int32 RowStep = 1;
			const double CellW = MW / double(Nx - 1);
			const double CellH = MH / double(Ny - 1);
			const double MMax = FMath::Max(.05, Cfd->FieldMachMax);
			for (int32 J = 0; J < Ny - 1; J += RowStep)
			{
				const int32 J1 = FMath::Min(J + RowStep, Ny - 1);
				int32 RunStart = -1, RunLevel = -1;
				auto Flush = [&](int32 EndI)
				{
					if (RunStart >= 0 && EndI > RunStart)
					{
						Box(MX + RunStart * CellW, MY + MH - J1 * CellH,
							(EndI - RunStart) * CellW + .6, (J1 - J) * CellH + .6,
							CfdHeat((RunLevel + .5) / 36.0));
					}
					RunStart = -1;
					RunLevel = -1;
				};
				for (int32 I = 0; I < Nx - 1; ++I)
				{
					const double M = Cfd->Field.Mach[J * Nx + I];
					if (!FMath::IsFinite(M)) { Flush(I); continue; }
					const int32 Level = FMath::Clamp(FMath::FloorToInt(M / MMax * 36.0), 0, 35);
					if (RunStart < 0) { RunStart = I; RunLevel = Level; }
					else if (Level != RunLevel) { Flush(I); RunStart = I; RunLevel = Level; }
				}
				Flush(Nx - 1);
			}
		}
		for (const FCfdContour& C : Cfd->Contours)
		{
			const FLinearColor Color = C.bMajor ? Mint : FLinearColor(.88f,.95f,1.f,.40f);
			const float Width = C.bMajor ? 2.2f : 1.f;
			for (const TArray<V>& Poly : C.Polylines)
			{
				TArray<V> Screen;
				Screen.Reserve(Poly.Num());
				for (const V& Pt : Poly) { Screen.Add(MapPt(Pt.X, Pt.Y)); }
				if (Screen.Num() >= 2) { Line(MoveTemp(Screen), Color, Width, 3); }
			}
		}
		// Surface Cp ring (colored by Cp) and a thin cylinder outline.
		const double CpSpan = FMath::Max(1.e-6, Cfd->CpMax - Cfd->CpMin);
		for (int32 I = 0; I < Cfd->Surface.Num(); ++I)
		{
			const auto& A = Cfd->Surface[I];
			const auto& B = Cfd->Surface[(I + 1) % Cfd->Surface.Num()];
			const V PA = MapPt(A.XOverD, A.YOverD);
			const V PB = MapPt(B.XOverD, B.YOverD);
			if ((PA - PB).SizeSquared() > 400.0) { continue; }
			Line({PA, PB}, CfdHeat((A.Cp - Cfd->CpMin) / CpSpan), 3.2f, 4);
		}
		Line({V(MX,MY),V(MX+MW,MY),V(MX+MW,MY+MH),V(MX,MY+MH),V(MX,MY)}, Dim, 1.f, 5);
		Box(MX + 4, MY + 4, 78, 14, Panel);
		Text(MX + 8, MY + 6, TEXT("MACH FIELD"), Ink, 8);
		Box(MX + MW - 70, MY + MH - 18, 66, 14, Panel);
		Text(MX + MW - 64, MY + MH - 16, TEXT("FLOW  ->"), Blue, 8);
		// Legends for field Mach and surface Cp.
		const double BarX = 582.;
		Text(BarX, 150, TEXT("MACH FIELD"), Ink, 9);
		for (int32 K = 0; K < 16; ++K)
		{
			Box(BarX, 166 + (15 - K) * 6, 16, 6.5, CfdHeat((K + .5) / 16.0));
		}
		Line({V(BarX,166),V(BarX+16,166),V(BarX+16,262),V(BarX,262),V(BarX,166)}, Dim, 1.f);
		Text(BarX + 22, 164, FString::Printf(TEXT("%.2f"), Cfd->FieldMachMax), Ink, 8);
		Text(BarX + 22, 250, TEXT("0.00"), Dim, 8);
		Text(BarX, 270, FString::Printf(TEXT("range %.2f .. %.2f"), Cfd->FieldMachMin, Cfd->FieldMachMax), Dim, 7);
		Text(BarX, 286, TEXT("SURFACE Cp"), Ink, 9);
		for (int32 K = 0; K < 16; ++K)
		{
			Box(BarX, 304 + (15 - K) * 5, 16, 5.5, CfdHeat((K + .5) / 16.0));
		}
		Line({V(BarX,304),V(BarX+16,304),V(BarX+16,384),V(BarX,384),V(BarX,304)}, Dim, 1.f);
		Text(BarX + 22, 302, FString::Printf(TEXT("%+.2f"), Cfd->CpMax), Ink, 8);
		Text(BarX + 22, 372, FString::Printf(TEXT("%+.2f"), Cfd->CpMin), Dim, 8);
		const FString Note = Cfd->Notes.IsEmpty() ? Cfd->Provenance : Cfd->Notes;
		Text(290, 396, FString::Printf(TEXT("CASE %s  /  %s"), *Cfd->Case, *Cfd->Scheme.Left(42)), Ink, 8);
		Text(290, 412, Note.Len() > 78 ? Note.Left(75) + TEXT("...") : Note, Gold, 8);
		Text(290, 428, FString::Printf(TEXT("OFFLINE SU2 REFERENCE / %s / NOT CURRENT VESSEL"), bCfdPinned ? TEXT("PINNED") : TEXT("NEAREST MACH")), Dim, 8);
		Text(290, 444, TEXT("Field = Mach contour map; thick ring = surface Cp. Click a dataset row to pin."), Dim, 8);
	}

	if (!bCfdMode)
	{
	Text(760,81,FString::Printf(TEXT("03    PART LOADS    /    %d - %d of %d"),T.Order.IsEmpty()?0:Page*PageSize+1,
		FMath::Min((Page+1)*PageSize,T.Order.Num()),T.Order.Num()),Blue);
	Text(760,118,TEXT("PART"),Dim,9);
	Text(920,118,TEXT("OPEN"),Dim,9);
	Text(986,118,TEXT("FORCE kN"),Dim,9);
	Text(1086,118,TEXT("My' kNm"),Dim,9);
	for (int J=Page*PageSize;J<FMath::Min((Page+1)*PageSize,T.Order.Num());++J)
	{
		const int I=T.Order[J], Y=144+(J%PageSize)*28;
		const auto& P=T.Parts[I];
		const FVector Moment=FVector::CrossProduct(T.Points[I]-T.Center,T.Forces[I]);
		if (I == Selected) { Box(754,Y-4,418,26,Grid); }
		Text(760,Y,FString::Printf(TEXT("%d  %s"),P.DefinitionIndex+1,*T.Ids[I].ToString().Left(13)),I == Selected ? Rose : Ink,9);
		Text(920,Y,FString::Printf(TEXT("%.0f%%"),100.*P.Exposure(T.Direction)),Dim);
		Text(986,Y,FString::Printf(TEXT("%.4g"),T.Forces[I].Size()*.001),Mint);
		Text(1086,Y,FString::Printf(TEXT("%+.3g"),(Moment | T.PitchAxis)*.001),Gold);
	}
	Text(760,418,T.Parts.IsValidIndex(Selected)
		? FString::Printf(TEXT("#%d   %s    /    Stage %d"),T.Parts[Selected].DefinitionIndex+1,*T.Ids[Selected].ToString().Left(25),T.Parts[Selected].Stage+1)
		: FString(TEXT("* CP = force-weighted location    /    click a part to isolate")),Dim,9);
	Text(760,435,TEXT("Open = directional exposure    /    projected forces"),Dim,9);
	}
	else
	{
		Text(760,81,TEXT("03    CFD DATASETS"),Blue);
		Text(760,118,TEXT("CASE"),Dim,9);
		Text(930,118,TEXT("MACH"),Dim,9);
		Text(990,118,TEXT("CELLS"),Dim,9);
		Text(1056,118,TEXT("ITER"),Dim,9);
		Text(1118,118,TEXT("CD"),Dim,9);
		for (int32 J = 0; J < FMath::Min(PageSize, CfdSets.Num()); ++J)
		{
			const auto& D = CfdSets[J];
			const int32 Y = 144 + J * 28;
			if (J == CfdIndex) { Box(754, Y - 4, 418, 26, Grid); }
			Text(760, Y, D.Case.Left(20), J == CfdIndex ? Gold : Ink, 9);
			Text(930, Y, FString::Printf(TEXT("%.2f"), D.Mach), J == CfdIndex ? Gold : Dim, 9);
			Text(990, Y, FString::Printf(TEXT("%d"), D.MeshCells), Dim, 9);
			Text(1056, Y, FString::Printf(TEXT("%d"), D.Iterations), Dim, 9);
			Text(1118, Y, FString::Printf(TEXT("%.3f"), D.FinalCd), Mint, 9);
		}
		Text(760, 418, Cfd ? FString::Printf(TEXT("Cp %+.2f .. %+.2f   field Mach %.2f .. %.2f"),
			Cfd->CpMin, Cfd->CpMax, Cfd->FieldMachMin, Cfd->FieldMachMax) : FString(TEXT("No CFD dataset loaded")), Dim, 9);
		Text(760, 435, Cfd ? FString::Printf(TEXT("Source %s  /  %s"), *FPaths::GetCleanFilename(Cfd->SourceFile), *Cfd->Solver.Left(18)) : FString(), Dim, 8);
		Text(760, 452, Cfd ? (bCfdPinned ? FString(TEXT("Pinned dataset / click a row to switch / Mach auto-match paused"))
			: FString::Printf(TEXT("Nearest Mach to %.2f / click a row to pin"), Input.Mach)) : FString(TEXT("Run Tools/AeroCfd/export_cfd_view.py")), Dim, 8);
	}

	auto Plot = [&](int X, const TCHAR* Label, const TArray<V>& Data, const TArray<V>& Prior, double Cursor, FLinearColor Tint, const TCHAR* Hint = nullptr)
	{
		Box(X,476,380,184,Panel);
		Text(X+16,490,Label,Tint,11);
		Text(X+238,492, Hint ? Hint : (bResponse ? (Trace.bStopped ? TEXT("STEP LIMIT") : TEXT("CLICK TIME   /   s")) : TEXT("CLICK TO SAMPLE")),Dim,8);
		if (Data.Num()<2) { Text(X+115,562,TEXT("NO FLOW DATA"),Dim); return; }
		double Lo=0., Hi=0.;
		for (const V& P : Data) { Lo=FMath::Min(Lo,P.Y); Hi=FMath::Max(Hi,P.Y); }
		for (const V& P : Prior) { Lo=FMath::Min(Lo,P.Y); Hi=FMath::Max(Hi,P.Y); }
		if (Hi-Lo<1.e-7) { Lo=-.01; Hi=.01; }
		const double Start=Data[0].X, End=bCfdMode?Data.Last().X:(bResponse?5.:Data.Last().X);
		auto Px=[&](double A){return X+76.+284.*(A-Start)/(End-Start);};
		auto Py=[&](double A){return 526.+98.*(Hi-A)/(Hi-Lo);};
		for (int I=0;I<=4;++I)
		{
			const double A=FMath::Lerp(Start,End,I*.25);
			Line({V(Px(A),526),V(Px(A),624)},Grid);
			Text(Px(A)-10,632,FString::Printf(TEXT("%.3g"),A),Dim,8);
		}
		Text(X+10,518,FString::Printf(TEXT("%.3g"),Hi),Dim,9);
		Text(X+10,616,FString::Printf(TEXT("%.3g"),Lo),Dim,9);
		Line({V(X+76,Py(0)),V(X+360,Py(0))},Dim);
		if (!bCfdMode && bResponse && Frame!=INDEX_NONE) { Cursor=Trace.Alpha[Frame].X; }
		if (Cursor>=Start && Cursor<=End) Line({V(Px(Cursor),526),V(Px(Cursor),624)},Gold,1.4f);
		if (Prior.Num()>1)
		{
			TArray<V> Ghost;
			for (const V& P : Prior) { Ghost.Emplace(Px(P.X),Py(P.Y)); }
			Line(MoveTemp(Ghost),Rose,1.6f,2);
		}
		TArray<V> Curve;
		for (const V& P : Data) Curve.Emplace(Px(P.X),Py(P.Y));
		Line(MoveTemp(Curve),Tint,2.f,2);
	};
	if (bCfdMode)
	{
		TArray<V> CpCurve, CutCurve, ConvCurve;
		if (Cfd)
		{
			for (const auto& S : Cfd->Surface) { CpCurve.Emplace(S.ThetaDeg, S.Cp); }
			CutCurve = Cfd->Cutline;
			ConvCurve = Cfd->Convergence;
		}
		const TArray<V> Empty;
		Plot(20,TEXT("SURFACE Cp / THETA deg"),CpCurve,Empty,-1.,Blue,TEXT("SU2 SURFACE"));
		Plot(410,TEXT("MACH / X/D  CUT Y/D 0.75"),CutCurve,Empty,-1.,Mint,TEXT("HORIZONTAL CUT"));
		Plot(800,TEXT("CD / ITERATION"),ConvCurve,Empty,-1.,Gold,TEXT("CONVERGENCE"));
	}
	else if (bResponse)
	{
		Plot(20,TEXT("AoA    /    deg"),Trace.Alpha,Pin->Response.Alpha,-1.,Blue);
		Plot(410,TEXT("SLIP    /    deg"),Trace.Slip,Pin->Response.Slip,-1.,Mint);
		Plot(800,TEXT("RATE    /    deg/s"),Trace.Rate,Pin->Response.Rate,-1.,Gold);
	}
	else
	{
		Plot(20,TEXT("Cd    /    MACH"),T.Drag,Pin->Drag,Input.Mach,Blue);
		Plot(410,TEXT("Cl    /    AoA  deg"),T.Lift,Pin->Lift,Input.Alpha,Mint);
		Plot(800,TEXT("Cm    /    AoA  deg"),T.Pitch,Pin->Pitch,Input.Alpha,Gold);
	}
	return SCompoundWidget::OnPaint(Args,Geo,Clip,Out,Layer+5,Style,Enabled);
}
}
