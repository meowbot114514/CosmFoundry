#include "CosmPlanetLab.h"

#if !UE_BUILD_SHIPPING
#include "CosmPlanetLabDocument.h"
#include "CosmPlanetPreview.h"
#include "CosmPlanetVisual.h"
#include "Async/Async.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace CosmPlanetLab
{
	static const FLinearColor Panel(0.013f, 0.025f, 0.04f);
	static const FLinearColor Tile(0.026f, 0.053f, 0.080f);
	static const FLinearColor Ink(0.83f, 0.91f, 0.97f);
	static const FLinearColor Muted(0.38f, 0.55f, 0.68f);
	static const FLinearColor Mint(0.16f, 0.88f, 0.71f);
	static const FLinearColor Amber(1.f, 0.58f, 0.19f);
	static const TCHAR* LayerNames[] = {TEXT("Surface"), TEXT("Height"), TEXT("Slope"), TEXT("Plates"),
		TEXT("Heat"), TEXT("Moisture"), TEXT("Biome"), TEXT("Rain"), TEXT("Rivers"), TEXT("Biomass")};

	using FRecipe = FCosmPlanetRecipe;
	using FPass = ECosmLabPass;
	using FLayer = ECosmLabLayer;

	static TSharedRef<SWidget> Label(const FString& S, int32 Size = 10, FLinearColor Color = Ink, bool Bold = false)
	{
		return SNew(STextBlock).Text(FText::FromString(S)).ColorAndOpacity(Color)
			.Font(FCoreStyle::GetDefaultFontStyle(Bold ? "Bold" : "Regular", Size));
	}

	static TSharedRef<SWidget> Box(TSharedRef<SWidget> Contents, FLinearColor Color, FMargin Padding)
	{
		return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(Color).Padding(Padding)[Contents];
	}

	class SCosmPlanetLab : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCosmPlanetLab) {}
		SLATE_END_ARGS()

		void Construct(const FArguments&, APlayerController* PC, const FString& Path);
		virtual ~SCosmPlanetLab() override { if (Job.IsValid()) { Job.Wait(); } }
		virtual bool SupportsKeyboardFocus() const override { return true; }
		virtual void Tick(const FGeometry& Geometry, double Time, float Delta) override;
		virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent& E) override;
		virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& E) override;
		virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent& E) override;
		virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent& E) override;
		virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent& E) override;
		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Clip,
			FSlateWindowElementList& Out, int32 LayerId, const FWidgetStyle& Style, bool ParentEnabled) const override;

	private:
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<ACameraActor> Camera;
		TWeakObjectPtr<UProceduralMeshComponent> Mesh;
		FCosmPlanetLabDocument Doc;
		FString System, PresetName = TEXT("Study01"), Status;
		FString Notice, Readout, Summary, Legend;
		FButtonStyle ButtonStyle;
		TSharedPtr<SBox> Inspector, Stage;
		TSharedPtr<SVerticalBox> Parameters;
		TSharedPtr<FCosmPlanetPreview> Front, Back;
		TFuture<void> Job;
		TOptional<FRecipe> Before, Reference;
		bool bCompare = false, bFlat = false, bInspector = true;
		bool bDragging = false, bMoved = false, bQuickDrag = false;
		bool bSmoke = false;
		int32 SmokeStep = 0;
		double SmokeAt = 0;
		double ConfirmUntil = 0;
		double LastStart = 0, Due = 0;
		uint64 Revision = 0;
		TOptional<FPass> Pending;
		FLayer Layer = FLayer::Natural;
		double HalfSpanM = 0;
		double OrbitReliefScale = 8.0;
		double Longitude = 170, Latitude = 13, Zoom = 1;
		double LocalYaw = -70, LocalPitch = 35;
		FVector Pick = FVector::ForwardVector;
		FVector Sun = FCosmPlanetPreview::Direction(34, -153);
		FVector2D Down = FVector2D::ZeroVector;
		FVector2D LastSize = FVector2D::ZeroVector;

		void Open(FName Name);
		void BuildUI();
		void BuildControls();
		TSharedRef<SWidget> Control(const FCosmPlanetParameter& P);
		TSharedRef<SWidget> Button(const FString& Caption, TFunction<void()> Action,
			TFunction<bool()> Active = {}, const FString& Hint = {});
		void Schedule(FPass Pass, double Delay = 0);
		void BeginEdit();
		void UpdateValue(const FCosmPlanetParameter& P, double V);
		void FinishEdit();
		void Changed();
		void MoveHistory(bool bUndo);
		void SetView(double SpanM);
		void PointAt(const FVector& D);
		void MoveCamera();
		void Present();
		void Preset(bool bSave);
		TSharedRef<SWidget> Presets();
		void Publish(bool bApply);
		void Screenshot(const FString& Suffix);
		void RunSmoke(double Now);
	};

	void SCosmPlanetLab::Construct(const FArguments&, APlayerController* PC, const FString& Path)
	{
		Controller = PC;
		System = Path;
		bSmoke = FParse::Param(FCommandLine::Get(), TEXT("CosmPlanetLabSmoke"));
		UWorld* World = PC->GetWorld();
		Camera = World->SpawnActor<ACameraActor>();
		auto* Lens = Camera->GetCameraComponent();
		Lens->bConstrainAspectRatio = false;
		Lens->SetFieldOfView(48.f);
		Lens->PostProcessSettings.bOverride_AutoExposureMethod = true;
		Lens->PostProcessSettings.AutoExposureMethod = AEM_Manual;
		Lens->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		Lens->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
		Lens->PostProcessSettings.bOverride_AutoExposureBias = true;
		Lens->PostProcessSettings.AutoExposureBias = 0;
		Lens->PostProcessSettings.bOverride_MotionBlurAmount = true;
		Lens->PostProcessSettings.MotionBlurAmount = 0;
		PC->SetViewTarget(Camera.Get());
		AActor* Holder = World->SpawnActor<AActor>();
		Mesh = NewObject<UProceduralMeshComponent>(Holder);
		Holder->SetRootComponent(Mesh.Get());
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCastShadow(false);
		Mesh->RegisterComponent();
		Mesh->SetMaterial(0, CosmPlanetVisual::ResolveUnlitVertexColorMaterial());

		ButtonStyle = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
		const FSlateBrush White = *FCoreStyle::Get().GetBrush("WhiteBrush");
		ButtonStyle.SetNormal(White).SetHovered(White).SetPressed(White)
			.SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0, 1, 0, 0));
		FString Name = TEXT("Foundry-1");
		FParse::Value(FCommandLine::Get(), TEXT("CosmLabBody="), Name);
		Open(FName(*Name));
	}

	void SCosmPlanetLab::Open(FName Name)
	{
		FString Error;
		if (!Doc.Open(System, Name, Error))
		{
			Notice = Error;
			if (!Doc.Source.IsValid()) { ChildSlot[Box(Label(Error, 14, Amber), Panel, FMargin(36))]; }
			return;
		}
		Front.Reset();
		Mesh->ClearAllMeshSections();
		Readout.Empty();
		Summary.Empty();
		Notice.Empty();
		Before.Reset();
		Reference.Reset();
		bCompare = bFlat = false;
		Layer = FLayer::Natural;
		Pick = FCosmPlanetPreview::Direction(16, -116);
		HalfSpanM = 0;
		Zoom = 1;
		Latitude = 16;
		Longitude = -116;
		Sun = FVector(-1, -0.32, 0.64).GetSafeNormal();
		BuildUI();
		MoveCamera();
		Schedule(FPass::Fine);
	}

	TSharedRef<SWidget> SCosmPlanetLab::Button(const FString& Caption, TFunction<void()> Action,
		TFunction<bool()> Active, const FString& Hint)
	{
		return SNew(SButton).ButtonStyle(&ButtonStyle).IsFocusable(false).ContentPadding(FMargin(8, 6))
			.HAlign(HAlign_Center).VAlign(VAlign_Center)
			.ToolTipText(FText::FromString(Hint.IsEmpty() ? Caption : Hint))
			.ButtonColorAndOpacity_Lambda([Active]()
			{
				return Active && Active() ? FLinearColor(0.025f, 0.23f, 0.22f) : Tile;
			})
			.OnClicked_Lambda([Action]() { Action(); return FReply::Handled(); })
			[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.ColorAndOpacity_Lambda([Active]() { return FSlateColor(Active && Active() ? Mint : Ink); })
				.Text(FText::FromString(Caption))];
	}

	void SCosmPlanetLab::BeginEdit()
	{
		if (!Before.IsSet()) { Before = Doc.Draft; }
	}

	void SCosmPlanetLab::UpdateValue(const FCosmPlanetParameter& P, double V)
	{
		// Canonical hundredths prevent round-trip drift when a slider uses a decimal step.
		const double Snapped = FMath::RoundToDouble(V / P.Step) * P.Step;
		const double Next = FMath::Clamp(FMath::RoundToDouble(Snapped * 100.0) / 100.0, P.Min, P.Max);
		if (!FMath::IsFinite(Next) || FMath::IsNearlyEqual(Doc.Draft.*P.Field, Next)) { return; }
		const bool Single = !Before.IsSet();
		BeginEdit();
		if (P.Field == &FRecipe::NoiseSeed)
		{
			for (const auto& S : FRecipe::Parameters())
			{
				if (Doc.Locks.Contains(S.Key)) { Doc.Draft.*S.Field = Doc.Draft.Resolve(Doc.Draft.*S.Field); }
			}
		}
		Doc.Draft.*P.Field = Next;
		bCompare = false;
		if (Single) { FinishEdit(); }
		else { Schedule(FPass::Quick); }
	}

	void SCosmPlanetLab::FinishEdit()
	{
		if (!Before.IsSet()) { return; }
		Doc.Commit(Before.GetValue());
		Before.Reset();
		Changed();
	}

	void SCosmPlanetLab::Changed()
	{
		bCompare = false;
		Notice.Empty();
		Schedule(FPass::Fine, 0.08);
	}

	void SCosmPlanetLab::MoveHistory(bool bUndo)
	{
		if (Doc.Travel(bUndo)) { Changed(); }
	}

	TSharedRef<SWidget> SCosmPlanetLab::Control(const FCosmPlanetParameter& P)
	{
		const bool Seed = FCString::Strcmp(P.Group, TEXT("Seeds")) == 0;
		const double Units = P.Field == &FRecipe::OceanFraction ? 100.0 : 1.0;
		auto Row = SNew(SHorizontalBox);
		Row->AddSlot().VAlign(VAlign_Center)[Label(Units > 1 ? TEXT("Ocean cover (%)") : P.Label, 9, Ink)];
		Row->AddSlot().AutoWidth()[SNew(SBox).WidthOverride(Seed ? 96.f : 78.f)
			[SNew(SSpinBox<double>).MinValue(P.Min * Units).MaxValue(P.Max * Units).Delta(P.Step * Units)
				.MinFractionalDigits(0).MaxFractionalDigits(P.Step * Units < 1 ? 2 : 0).Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
				.Value_Lambda([this, &P, Units]() { return Doc.Draft.*P.Field * Units; })
				.OnBeginSliderMovement_Lambda([this]() { BeginEdit(); })
				.OnEndSliderMovement_Lambda([this](double) { FinishEdit(); })
				.OnValueChanged_Lambda([this, &P, Units](double V) { UpdateValue(P, V / Units); })
				.OnValueCommitted_Lambda([this, &P, Units](double V, ETextCommit::Type) { UpdateValue(P, V / Units); FinishEdit(); })]];
		if (Seed)
		{
			if (P.Field != &FRecipe::NoiseSeed)
			{
				Row->AddSlot().AutoWidth().Padding(2, 0)[Button(TEXT("L"), [this, &P]()
				{
					if (!Doc.Locks.Remove(P.Key)) { Doc.Locks.Add(P.Key); }
				}, [this, &P]() { return Doc.Locks.Contains(P.Key); }, TEXT("Lock this layer on master reroll"))];
			}
			Row->AddSlot().AutoWidth()[Button(TEXT("R"), [this, &P]() { Doc.Reroll(&P); Changed(); }, {}, TEXT("Reroll seed"))];
			return Row;
		}
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Row]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SSlider).SliderBarColor(FLinearColor(0.09f, 0.17f, 0.22f))
				.SliderHandleColor(Mint).MinValue(P.Min).MaxValue(P.Max).StepSize(P.Step)
				.Value_Lambda([this, &P]() { return float(Doc.Draft.*P.Field); })
				.OnMouseCaptureBegin_Lambda([this]() { BeginEdit(); })
				.OnMouseCaptureEnd_Lambda([this]() { FinishEdit(); })
				.OnValueChanged_Lambda([this, &P](float V) { UpdateValue(P, V); })];
	}

	void SCosmPlanetLab::BuildControls()
	{
		Parameters->ClearChildren();
		FString Last;
		TSharedPtr<SVerticalBox> Group;
		for (const auto& P : FRecipe::Parameters())
		{
			if (!P.Supports(Doc.Draft)) { continue; }
			if (Last != P.Group)
			{
				Last = P.Group;
				Group = SNew(SVerticalBox);
				const bool Expand = Last == TEXT("Continents") || Last == TEXT("Landforms")
					|| Last == TEXT("Highlands") || Last == TEXT("Impacts");
				Parameters->AddSlot().AutoHeight().Padding(0, 2)
				[SNew(SExpandableArea).InitiallyCollapsed(!Expand).HeaderPadding(FMargin(7, 6))
					.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Tile)
					.BodyBorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BodyBorderBackgroundColor(Panel)
					.HeaderContent()[Label(Last.ToUpper(), 9, Mint, true)].BodyContent()[Group.ToSharedRef()]];
				if (Last == TEXT("Seeds"))
				{
					Group->AddSlot().AutoHeight().Padding(4)[Label(TEXT("0 inherits master    L lock    R reroll"), 9, Muted)];
				}
			}
			Group->AddSlot().AutoHeight().Padding(5, 4)[Control(P)];
		}
	}

	void SCosmPlanetLab::BuildUI()
	{
		auto Header = SNew(SHorizontalBox);
		Header->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 18, 0)[Label(TEXT("PLANET  /  LAB"), 13, Mint, true)];
		for (const FName Name : {FName(TEXT("Foundry-1")), FName(TEXT("Dustmoon"))})
		{
			Header->AddSlot().AutoWidth().Padding(2)[Button(Name.ToString(), [this, Name]()
			{
				if (Doc.Body == Name) { return; }
				if (Doc.Draft.CacheKey() != Doc.Source->Recipe.CacheKey()
					&& !Doc.SavePreset(FPaths::ProjectSavedDir() / TEXT("PlanetLab/Presets") / (Doc.Body.ToString() + TEXT("-last.json"))))
				{
					Notice = TEXT("Cannot preserve draft. Switch cancelled."); return;
				}
				Open(Name);
			}, [this, Name]() { return Doc.Body == Name; })];
		}
		Header->AddSlot().AutoWidth().Padding(14,2,2,2)[Button(TEXT("Undo"), [this]() { MoveHistory(true); })];
		Header->AddSlot().AutoWidth().Padding(2)[Button(TEXT("Redo"), [this]() { MoveHistory(false); })];
		Header->AddSlot().AutoWidth().Padding(2)[Button(TEXT("Reset"), [this]()
		{
			const auto Old = Doc.Draft;
			Doc.Draft = Doc.Source->Recipe;
			Doc.Commit(Old);
			Changed();
		})];
		Header->AddSlot().FillWidth(1).VAlign(VAlign_Center).HAlign(HAlign_Center)
			[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9)).ColorAndOpacity(Mint)
				.Text_Lambda([this]() { return FText::FromString(Status); })];
		Header->AddSlot().AutoWidth().Padding(2)[Button(TEXT("Pin A"), [this]()
		{
			Reference = Doc.Draft;
			bCompare = false;
			Schedule(FPass::Fine);
			Notice = TEXT("Reference A pinned to current draft");
		})];
		Header->AddSlot().AutoWidth().Padding(2)[Button(TEXT("A / B"), [this]()
		{
			if (!Reference.IsSet()) { Reference = Doc.Source->Recipe; }
			bCompare = !bCompare;
			Schedule(FPass::Fine);
		}, [this]() { return bCompare; }, TEXT("Toggle pinned reference and draft at the same viewpoint"))];
		Header->AddSlot().AutoWidth().Padding(2)[Button(TEXT("Full analysis"), [this]()
		{
			bCompare = false;
			Schedule(FPass::Full);
		}, [this]() { return Front && Front->Pass == FPass::Full && Front->Revision == Revision; })];
		Header->AddSlot().AutoWidth().Padding(2)[Button(TEXT("Info"), [this]() { bInspector = !bInspector; },
			[this]() { return bInspector; })];

		auto Left = SNew(SVerticalBox);
		Left->AddSlot().AutoHeight().Padding(2, 6)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().VAlign(VAlign_Center)[SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10)).ColorAndOpacity(Ink)
				.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("SEED   %d"), int32(Doc.Draft.NoiseSeed))); })]
			+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Reroll"), [this]() { Doc.Reroll(); Changed(); })]];
		Parameters = SNew(SVerticalBox);
		BuildControls();
		Left->AddSlot().FillHeight(1)[SNew(SScrollBox) + SScrollBox::Slot()[Parameters.ToSharedRef()]];
		Left->AddSlot().AutoHeight().Padding(0, 10, 0, 4)[Label(TEXT("LOCAL PRESET"), 9, Muted, true)];
		Left->AddSlot().AutoHeight()[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()[SNew(SEditableTextBox).Text_Lambda([this]() { return FText::FromString(PresetName); })
				.OnTextChanged_Lambda([this](const FText& Text) { PresetName = Text.ToString(); })]
			+ SHorizontalBox::Slot().AutoWidth()[SNew(SComboButton).HasDownArrow(true)
				.ToolTipText(FText::FromString(TEXT("Browse local presets")))
				.OnGetMenuContent(this, &SCosmPlanetLab::Presets)]
			+ SHorizontalBox::Slot().AutoWidth().Padding(3,0)[Button(TEXT("Load"), [this]() { Preset(false); })]
			+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Save"), [this]() { Preset(true); })]];
		Left->AddSlot().AutoHeight().Padding(0, 6)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().Padding(0,0,3,0)[Button(TEXT("Export system"), [this]() { Publish(false); })]
			+ SHorizontalBox::Slot()[Button(TEXT("Apply to game"), [this]() { Publish(true); },
				[this]() { return ConfirmUntil > FPlatformTime::Seconds(); }, TEXT("Verify, back up and replace source JSON. Requires full analysis."))]];

		auto Right = SNew(SVerticalBox);
		auto Title = [&](const TCHAR* Name)
		{
			Right->AddSlot().AutoHeight().Padding(0, 12, 0, 7)[Label(Name, 9, Mint, true)];
		};
		auto TextBlock = [&](FString* Value)
		{
			Right->AddSlot().AutoHeight().Padding(0,2)[SNew(STextBlock).AutoWrapText(true).LineHeightPercentage(1.22f)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10)).ColorAndOpacity(Ink)
				.Text_Lambda([Value]() { return FText::FromString(*Value); })];
		};
		Title(TEXT("GLOBAL SAMPLE"));
		TextBlock(&Summary);
		Right->AddSlot().AutoHeight().Padding(0,6)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().Padding(0,0,3,0)[Button(TEXT("Steepest"), [this]()
			{
				if (Front) { PointAt(Front->Stats.Steepest); }
			})]
			+ SHorizontalBox::Slot()[SNew(SBox).Visibility(Doc.Draft.IsMoon() ? EVisibility::Collapsed : EVisibility::Visible)
			[Button(TEXT("Launch site"), [this]()
			{
				if (Front && Front->Stats.Sites > 0) { PointAt(Front->Stats.Launch); }
				else { Notice = TEXT("No site. Run full analysis on Foundry-1."); }
			})]]];
		Title(TEXT("SURFACE PROBE"));
		auto Coord = [this](bool Lat)
		{
			return SNew(SSpinBox<double>).MinValue(Lat ? -90.0 : -180.0).MaxValue(Lat ? 90.0 : 180.0)
				.MaxFractionalDigits(4).Delta(0.01).Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.Value_Lambda([this, Lat]() { return Lat ? Pick.Rotation().Pitch : Pick.Rotation().Yaw; })
				.OnValueCommitted_Lambda([this, Lat](double Value, ETextCommit::Type)
				{
					PointAt(FCosmPlanetPreview::Direction(Lat ? Value : Pick.Rotation().Pitch, Lat ? Pick.Rotation().Yaw : Value));
				});
		};
		Right->AddSlot().AutoHeight()[Label(TEXT("Latitude (deg)       Longitude (deg)"), 9, Muted)];
		Right->AddSlot().AutoHeight().Padding(0, 4)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().Padding(0,0,3,0)[Coord(true)]
			+ SHorizontalBox::Slot()[Coord(false)]];
		TextBlock(&Readout);
		Title(TEXT("FIELD OF VIEW"));
		auto Views = SNew(SHorizontalBox);
		for (int32 Span : {0, 12000, 1000})
		{
			Views->AddSlot().Padding(1)[Button(Span == 0 ? TEXT("Orbit") : (Span == 12000 ? TEXT("24 km") : TEXT("2 km")),
				[this, Span]() { SetView(Span); }, [this, Span]() { return HalfSpanM == Span; })];
		}
		Right->AddSlot().AutoHeight()[Views];
		Title(TEXT("ORBIT RELIEF"));
		auto ReliefViews = SNew(SHorizontalBox);
		for (double Scale : {1.0, 4.0, 8.0, 16.0})
		{
			ReliefViews->AddSlot().Padding(1)[Button(FString::Printf(TEXT("x%.0f"), Scale),
				[this, Scale]() { OrbitReliefScale = Scale; Schedule(FPass::Fine); },
				[this, Scale]() { return FMath::IsNearlyEqual(OrbitReliefScale, Scale); })];
		}
		Right->AddSlot().AutoHeight()[ReliefViews];
		Title(TEXT("LIGHTING"));
		Right->AddSlot().AutoHeight()[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().Padding(0,0,3,0)[Button(TEXT("Relight"), [this]()
			{
				Sun = HalfSpanM > 0 ? (Pick + (FVector::UpVector ^ Pick)).GetSafeNormal()
					: FCosmPlanetPreview::Direction(Latitude + 18, Longitude + 28);
				bFlat = false;
				Schedule(FPass::Fine);
			})]
			+ SHorizontalBox::Slot()[Button(TEXT("Unlit"), [this]() { bFlat = !bFlat; Schedule(FPass::Fine); },
				[this]() { return bFlat; })]];
		Title(TEXT("MAP KEY"));
		TextBlock(&Legend);

		auto Layers = SNew(SHorizontalBox);
		for (int32 I = 0; I < UE_ARRAY_COUNT(LayerNames); ++I)
		{
			const auto Kind = FLayer(I);
			if (Doc.Draft.IsMoon() && (Kind == FLayer::Water || Kind == FLayer::Heat
				|| Kind == FLayer::Rainfall || Kind == FLayer::Hydrology || Kind == FLayer::Biomass)) { continue; }
			Layers->AddSlot().AutoWidth().Padding(2)[Button(Doc.Draft.IsMoon() && Kind == FLayer::Structure
				? TEXT("Maria") : LayerNames[I], [this, Kind]() { Layer = Kind; Schedule(FPass::Fine); },
				[this, Kind]() { return Layer == Kind; })];
		}
		Layers->AddSlot().AutoWidth().Padding(12, 2, 2, 2)[Button(TEXT("Capture"), [this]() { Screenshot(FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"))); })];
		ChildSlot[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Box(Header, Panel, FMargin(8))]
			+ SVerticalBox::Slot().FillHeight(1).Padding(0,1)[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(290)[Box(Left, Panel, FMargin(12, 6))]]
				+ SHorizontalBox::Slot().FillWidth(1)[SAssignNew(Stage, SBox)
					.VAlign(VAlign_Bottom).HAlign(HAlign_Center).Padding(10)
					[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
						.AutoWrapText(true).ColorAndOpacity_Lambda([this]() { return FSlateColor(Notice.IsEmpty() ? Muted : Amber); })
						.Text_Lambda([this]() { return FText::FromString(Notice.IsEmpty()
							? TEXT("Drag to orbit     /     Scroll to zoom     /     Click to probe") : Notice); })]]
				+ SHorizontalBox::Slot().AutoWidth()[SAssignNew(Inspector, SBox).WidthOverride(246)
					.Visibility_Lambda([this]() { return bInspector ? EVisibility::Visible : EVisibility::Collapsed; })
					[Box(SNew(SScrollBox) + SScrollBox::Slot()[Right], Panel, FMargin(13, 4))]]]
			+ SVerticalBox::Slot().AutoHeight()[Box(SNew(SBox).HAlign(HAlign_Center)[Layers], Panel, FMargin(7))]];
	}

	void SCosmPlanetLab::Schedule(FPass Pass, double Delay)
	{
		// One worker runs at a time. Let completed frames through while the
		// same slider is moving, even when input outpaces mesh generation.
		// Release, view changes and body switches invalidate that entire drag.
		if (Pass != FPass::Quick || !bQuickDrag) { ++Revision; }
		bQuickDrag = Pass == FPass::Quick;
		ConfirmUntil = 0;
		Pending = Pass;
		Due = FPlatformTime::Seconds() + Delay;
		if (Pass == FPass::Quick) { Due = FMath::Max(LastStart + 0.12, Due); }
		Status = TEXT("UPDATING...");
	}

	void SCosmPlanetLab::Tick(const FGeometry& Geometry, double Time, float Delta)
	{
		SCompoundWidget::Tick(Geometry, Time, Delta);
		if (!Controller.IsValid() || !Doc.Source.IsValid() || !Mesh.IsValid()) { return; }
		if (LastSize != Geometry.GetLocalSize())
		{
			LastSize = Geometry.GetLocalSize();
			MoveCamera();
		}
		const double Now = FPlatformTime::Seconds();
		if (Job.IsValid())
		{
			if (!Job.IsReady()) { return; }
			Job.Consume();
			if (Back->Revision == Revision)
			{
				if (Back->bValid) { Front = Back; Present(); }
				else { Status = TEXT("INVALID  /  Last good view retained"); }
			}
			Back.Reset();
		}
		if (Pending.IsSet() && Due <= Now)
		{
			LastStart = Now;
			Back = MakeShared<FCosmPlanetPreview>();
			Back->Pass = Pending.GetValue();
			Back->Revision = Revision;
			Back->Sun = Sun;
			Back->Anchor = Pick;
			Back->HalfSpanM = HalfSpanM;
			Back->ReliefExaggeration = HalfSpanM > 0.0 ? 1.0 : OrbitReliefScale;
			Back->Layer = Layer;
			Back->bFlatLight = bFlat;
			Pending.Reset();
			Back->Prepare(Doc.Source.Get(), bCompare ? Reference.GetValue() : Doc.Draft, Front.Get());
			// Game thread retains the job (including all strong object refs) until completion.
			Job = Async(EAsyncExecution::ThreadPool, [Frame = Back.Get()]() { Frame->Generate(); });
		}
		if (bSmoke && Front && Front->Revision == Revision && Now > SmokeAt) { RunSmoke(Now); }
	}

	void SCosmPlanetLab::Present()
	{
		const auto& F = *Front;
		Mesh->CreateMeshSection_LinearColor(0, F.Vertices, F.Triangles, {}, {}, F.Colors, {}, false);
		const auto& S = F.Stats;
		const TCHAR* Quality = F.Pass == FPass::Quick ? TEXT("QUICK") : F.Pass == FPass::Fine ? TEXT("FINE") : TEXT("FULL");
		Status = FString::Printf(TEXT("%s    /    %s    /    %.0f ms"), bCompare ? TEXT("A   PINNED") : TEXT("B   DRAFT"), Quality, F.ElapsedMs);
		if (F.Pass == FPass::Quick)
		{
			Summary = TEXT("Release to analyze");
			Readout = TEXT("Preview in progress");
			return;
		}
		const double Error = FMath::Abs(S.Ocean - F.Planet->OceanFraction);
		Summary = FString::Printf(TEXT("Ocean     %.2f%%    %s\nRelief    %+.0f to %+.0f m\n\nLand slopes\nUnder 5 deg      %.1f%%\n5 to 15 deg       %.1f%%\n15 to 30 deg     %.1f%%\nOver 30 deg      %.1f%%\nPeak slope        %.1f deg"),
			S.Ocean * 100, F.Planet->bHasOcean && Error > 0.01 ? TEXT("Off target") : TEXT(""), S.LowM, S.HighM,
			S.SlopeBins[0], S.SlopeBins[1], S.SlopeBins[2], S.SlopeBins[3], S.MaxSlopeDeg);
		if (F.Planet->bHasOcean)
		{
			Summary += F.Pass == FPass::Full ? FString::Printf(TEXT("\nLaunch candidates    %d"), S.Sites)
				: TEXT("\nFull analysis checks sites");
		}
		if (!Doc.Draft.IsMoon() && S.ForestFraction + S.WetlandFraction + S.RiverFraction > 0.0)
		{
			Summary += FString::Printf(TEXT("\nForest %.1f%%   Wetland %.1f%%   Rivers %.1f%%"),
				S.ForestFraction * 100.0, S.WetlandFraction * 100.0, S.RiverFraction * 100.0);
		}
		Readout = F.Probe(Pick);
		const TCHAR* Keys[] = {TEXT("Natural surface and coast"), TEXT("Blue depths, green lowlands, gold peaks"),
			TEXT("Green 0 to red 30+ deg"), Doc.Draft.IsMoon() ? TEXT("Dark basalt plains") : TEXT("Hue identifies a plate"),
			TEXT("Blue -40 C to red 40 C"), TEXT("Ochre dry to blue humid"), TEXT("Stock biome tints"),
			TEXT("Ochre dry to blue rainy (orographic + wind belts)"), TEXT("Grey flow, blue rivers and lakes"),
			TEXT("Barren to grass, forest and wetland biomass")};
		Legend = Keys[int32(Layer)];
		UE_LOG(LogTemp, Display, TEXT("PlanetLab: %s %s %s span=%.0f ocean=%.4f range=%.1f..%.1f sites=%d"),
			*Doc.Body.ToString(), *Status, LayerNames[int32(Layer)], HalfSpanM, S.Ocean, S.LowM, S.HighM, S.Sites);
	}

	TSharedRef<SWidget> SCosmPlanetLab::Presets()
	{
		auto Menu = SNew(SVerticalBox);
		const FString Dir = FPaths::ProjectSavedDir() / TEXT("PlanetLab/Presets");
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.json")), true, false);
		Files.Sort();
		if (Files.IsEmpty()) { Menu->AddSlot().AutoHeight()[Label(TEXT("No saved presets"), 10, Muted)]; }
		for (const FString& Path : Files)
		{
			const FString Name = FPaths::GetBaseFilename(Path);
			Menu->AddSlot().AutoHeight().Padding(2)[Button(Name, [this, Name]()
			{
				PresetName = Name;
				Preset(false);
				FSlateApplication::Get().DismissAllMenus();
			})];
		}
		return SNew(SBox).WidthOverride(220).MaxDesiredHeight(300)
			[Box(SNew(SScrollBox) + SScrollBox::Slot()[Menu], Panel, FMargin(6))];
	}

	void SCosmPlanetLab::Preset(bool bSave)
	{
		const FString File = PresetName.TrimStartAndEnd();
		if (File.IsEmpty() || File.Len() > 64 || File != FPaths::MakeValidFileName(File) || File.Contains(TEXT("..")))
		{
			Notice = TEXT("Use a short file name without a path"); return;
		}
		const FString Path = FPaths::ProjectSavedDir() / TEXT("PlanetLab/Presets") / (File + TEXT(".json"));
		if (bSave)
		{
			Notice = Doc.SavePreset(Path) ? TEXT("Saved to PlanetLab/Presets/") + File + TEXT(".json") : TEXT("Cannot save preset");
		}
		else if (Doc.LoadPreset(Path, Notice)) { Changed(); Notice = TEXT("Preset loaded"); }
	}

	void SCosmPlanetLab::Publish(bool bApply)
	{
		const double Now = FPlatformTime::Seconds();
		if (bApply && (!Front || Front->Revision != Revision || Front->Pass != FPass::Full || bCompare))
		{
			Notice = TEXT("Run Full analysis on the current draft first"); return;
		}
		if (bApply && ConfirmUntil < Now)
		{
			ConfirmUntil = Now + 8.0;
			Notice = Front->Planet->bHasOcean && Front->Stats.Sites == 0
				? TEXT("No launch candidate! Click Apply again within 8s to override and replace source.")
				: TEXT("Existing saves may move underground or into water. Click Apply again within 8s to replace source.");
			return;
		}
		ConfirmUntil = 0;
		const FString File = Doc.Body.ToString() + TEXT("-System.json");
		if (Doc.WriteSystem(FPaths::ProjectSavedDir() / TEXT("PlanetLab/Exports") / File, bApply, Notice))
		{
			Notice = bApply ? TEXT("Applied. Original in Saved/PlanetLab/Backups. Restart game.")
				: TEXT("Exported to PlanetLab/Exports/") + File;
		}
	}

	void SCosmPlanetLab::SetView(double SpanM)
	{
		HalfSpanM = SpanM;
		Zoom = 1;
		MoveCamera();
		Schedule(FPass::Fine);
	}

	void SCosmPlanetLab::PointAt(const FVector& D)
	{
		Pick = D.GetSafeNormal();
		Latitude = Pick.Rotation().Pitch;
		Longitude = Pick.Rotation().Yaw;
		MoveCamera();
		if (Front) { Readout = Front->Probe(Pick); }
		if (HalfSpanM > 0) { Schedule(FPass::Fine); }
	}

	void SCosmPlanetLab::MoveCamera()
	{
		if (!Camera.IsValid()) { return; }
		const bool Local = HalfSpanM > 0;
		const FVector Axis = Local ? FCosmPlanetPreview::Direction(LocalPitch, LocalYaw)
			: FCosmPlanetPreview::Direction(Latitude, Longitude);
		const double Aspect = LastSize.Y > 0 ? LastSize.X / LastSize.Y : 1.78;
		const double Distance = FMath::Max(Local ? 180.0 : 1040.0,
			(Local ? 1850.0 : 2720.0) * FMath::Max(1.6, Aspect) / Zoom);
		Camera->SetActorLocationAndRotation(Axis * Distance, (-Axis).Rotation());
	}

	FReply SCosmPlanetLab::OnMouseButtonDown(const FGeometry&, const FPointerEvent& E)
	{
		if (!Stage || !Stage->GetCachedGeometry().IsUnderLocation(E.GetScreenSpacePosition())
			|| E.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
		Down = E.GetScreenSpacePosition();
		bDragging = true;
		bMoved = false;
		return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this));
	}

	FReply SCosmPlanetLab::OnMouseMove(const FGeometry&, const FPointerEvent& E)
	{
		if (!bDragging || !HasMouseCapture()) { return FReply::Unhandled(); }
		bMoved |= FVector2D::Distance(Down, E.GetScreenSpacePosition()) > 3.0;
		if (bMoved)
		{
			double& Yaw = HalfSpanM > 0 ? LocalYaw : Longitude;
			double& Pitch = HalfSpanM > 0 ? LocalPitch : Latitude;
			Yaw += E.GetCursorDelta().X * 0.24 / Zoom;
			Pitch = FMath::Clamp(Pitch + E.GetCursorDelta().Y * 0.24 / Zoom, HalfSpanM > 0 ? 4.0 : -89.5, 89.5);
			MoveCamera();
		}
		return FReply::Handled();
	}

	FReply SCosmPlanetLab::OnMouseButtonUp(const FGeometry&, const FPointerEvent& E)
	{
		if (!bDragging || E.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
		bDragging = false;
		FVector O, D;
		if (!bMoved && Controller.IsValid() && Front && Controller->DeprojectMousePositionToWorld(O, D))
		{
			if (HalfSpanM == 0)
			{
				const double B = O | D;
				const double Disc = B * B - O.SizeSquared() + 1.e6;
				if (Disc >= 0 && B < 0)
				{
					Pick = (O + D * (-B - FMath::Sqrt(Disc))).GetSafeNormal();
					Readout = Front->Probe(Pick);
				}
			}
			else if (D.Z < -0.001)
			{
				const FVector V = O - D * (O.Z / D.Z);
				const FVector East = FRotator(0, Pick.Rotation().Yaw + 90.0, 0).Vector();
				if (FMath::Max(FMath::Abs(V.X), FMath::Abs(V.Y)) < 1000)
				{
					PointAt(Pick + (East * V.X + (Pick ^ East) * V.Y) * (HalfSpanM / (1000 * Front->Planet->RadiusMeters)));
				}
			}
		}
		return FReply::Handled().ReleaseMouseCapture();
	}

	FReply SCosmPlanetLab::OnMouseWheel(const FGeometry&, const FPointerEvent& E)
	{
		if (!Stage || !Stage->GetCachedGeometry().IsUnderLocation(E.GetScreenSpacePosition())) { return FReply::Unhandled(); }
		Zoom = FMath::Clamp(Zoom * FMath::Pow(1.18, E.GetWheelDelta()), 0.75, HalfSpanM > 0 ? 14.0 : 4.0);
		MoveCamera();
		return FReply::Handled();
	}

	FReply SCosmPlanetLab::OnKeyDown(const FGeometry&, const FKeyEvent& E)
	{
		if (!Doc.Source.IsValid()) { return FReply::Unhandled(); }
		if (E.IsControlDown() && E.GetKey() == EKeys::Z) { MoveHistory(true); }
		else if (E.IsControlDown() && E.GetKey() == EKeys::Y) { MoveHistory(false); }
		else if (E.IsControlDown() && E.GetKey() == EKeys::S) { Preset(true); }
		else if (E.GetKey() == EKeys::F) { PointAt(Pick); }
		else { return FReply::Unhandled(); }
		return FReply::Handled();
	}

	int32 SCosmPlanetLab::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip,
		FSlateWindowElementList& Out, int32 Id, const FWidgetStyle& Style, bool Enabled) const
	{
		Id = SCompoundWidget::OnPaint(Args, Geo, Clip, Out, Id, Style, Enabled);
		if (!Front || !Controller.IsValid() || !Camera.IsValid()) { return Id; }
		FVector2D XY;
		const bool Globe = HalfSpanM <= 0;
		if (Globe && (Pick | Camera->GetActorLocation()) < 1000) { return Id; }
		if (!Controller->ProjectWorldLocationToScreen(Globe ? Pick * 1000 : FVector::ZeroVector, XY)) { return Id; }
		int32 W, H;
		Controller->GetViewportSize(W, H);
		if (W == 0 || H == 0) { return Id; }
		XY *= FVector2D(Geo.GetLocalSize().X / W, Geo.GetLocalSize().Y / H);
		if (!Stage->GetCachedGeometry().IsUnderLocation(Geo.LocalToAbsolute(XY))) { return Id; }
		TArray<FVector2D> Marks;
		for (int32 I = 0; I <= 24; ++I)
		{
			const double T = I * UE_DOUBLE_PI / 12;
			Marks.Add(XY + 7 * FVector2D(FMath::Cos(T), FMath::Sin(T)));
		}
		FSlateDrawElement::MakeLines(Out, ++Id, Geo.ToPaintGeometry(), Marks, ESlateDrawEffect::None, FLinearColor::Black, true, 3);
		FSlateDrawElement::MakeLines(Out, ++Id, Geo.ToPaintGeometry(), Marks, ESlateDrawEffect::None, Amber, true, 1.5f);
		return Id;
	}

	void SCosmPlanetLab::Screenshot(const FString& Suffix)
	{
		const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots/PlanetLab"));
		IFileManager::Get().MakeDirectory(*Dir, true);
		FScreenshotRequest::RequestScreenshot(Dir / (Doc.Body.ToString() + TEXT("-") + Suffix + TEXT(".png")), true, false);
	}

	void SCosmPlanetLab::RunSmoke(double Now)
	{
		SmokeAt = Now + 1.5;
		switch (SmokeStep++)
		{
		case 0: Schedule(FPass::Full); break;
		case 1: Screenshot(TEXT("orbit")); break;
		case 2:
			if (Front->Stats.Sites) { PointAt(Front->Stats.Launch); }
			// Exercise the same drag callbacks as a slider, with several edits
			// in a single capture. A late preview must never replace the release.
			BeginEdit();
			for (const auto& P : FRecipe::Parameters())
			{
				if (P.Field == &FRecipe::OceanFraction)
				{
					UpdateValue(P, 0.60);
					UpdateValue(P, 0.55);
				}
			}
			break;
		case 3:
			if (Front->Pass != FPass::Quick || !FMath::IsNearlyEqual(Front->Planet->OceanFraction, 0.55))
			{
				UE_LOG(LogTemp, Error, TEXT("PlanetLab: quick preview validation failed"));
				FPlatformMisc::RequestExitWithStatus(false, 1);
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("PlanetLab: quick drag preview at 55%%"));
			for (const auto& P : FRecipe::Parameters())
			{
				if (P.Field == &FRecipe::OceanFraction)
				{
					UpdateValue(P, 0.49);
				}
			}
			FinishEdit();
			Layer = FLayer::Height; Schedule(FPass::Fine); break;
		case 4:
			if (Doc.Undo.Num() != 1 || FMath::Abs(Front->Stats.Ocean - 0.49) > 0.02)
			{
				UE_LOG(LogTemp, Error, TEXT("PlanetLab: drag validation failed"));
				FPlatformMisc::RequestExitWithStatus(false, 1);
				return;
			}
			Screenshot(TEXT("height")); break;
		case 5:
			MoveHistory(true);
			Layer = FLayer::Natural;
			PointAt(Front->Stats.Steepest);
			Sun = (Pick + (FVector::UpVector ^ Pick)).GetSafeNormal();
			SetView(12000); break;
		case 6: Screenshot(TEXT("region")); break;
		case 7: Open(TEXT("Dustmoon")); Schedule(FPass::Full); break;
		case 8: Screenshot(TEXT("orbit")); break;
		case 9:
			PointAt(Front->Stats.Steepest);
			Sun = (Pick + (FVector::UpVector ^ Pick)).GetSafeNormal();
			SetView(1000); break;
		case 10: Screenshot(TEXT("local")); break;
		case 11: Open(TEXT("Foundry-1")); Layer = FLayer::Biome; Schedule(FPass::Full); break;
		case 12: Screenshot(TEXT("biomes")); break;
		case 13:
			Layer = FLayer::Natural;
			PointAt(Front->Stats.Sites ? Front->Stats.Launch : Front->Stats.Steepest);
			Sun = (Pick + (FVector::UpVector ^ Pick)).GetSafeNormal();
			SetView(1000); break;
		case 14: Screenshot(TEXT("local")); break;
		default:
			UE_LOG(LogTemp, Display, TEXT("PlanetLab: smoke finished"));
			FPlatformMisc::RequestExit(false);
		}
	}

	void Start(UWorld& World, const FString& Path)
	{
		auto* Player = World.GetFirstPlayerController();
		auto* View = World.GetGameViewport();
		if (!Player || !View) { return; }
		Player->bShowMouseCursor = true;
		auto Tool = SNew(SCosmPlanetLab, Player, Path);
		View->AddViewportWidgetContent(Tool, 150);
		FInputModeUIOnly Input;
		Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Input.SetWidgetToFocus(Tool);
		Player->SetInputMode(Input);
	}
}
#endif
