#include "CosmPlanetPainter.h"

#if !UE_BUILD_SHIPPING
#include "CosmPlanetLabDocument.h"
#include "CosmPlanetSeedFit.h"
#include "CosmPlanetVisual.h"
#include "CosmTerrainSampler.h"
#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "DesktopPlatformModule.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "IDesktopPlatform.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealClient.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"

#include <atomic>

namespace CosmPlanetPainterDetail
{
	static const FLinearColor Panel(0.013f, 0.025f, 0.04f);
	static const FLinearColor Tile(0.026f, 0.053f, 0.080f);
	static const FLinearColor Ink(0.83f, 0.91f, 0.97f);
	static const FLinearColor Muted(0.38f, 0.55f, 0.68f);
	static const FLinearColor Mint(0.16f, 0.88f, 0.71f);
	static const FLinearColor Amber(1.f, 0.58f, 0.19f);

	using FKind = ECosmPainterKind;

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

	static void WriteMapPixels(UTexture2D* Texture, const TArray<FColor>& Pixels, int32 Width, int32 Height)
	{
		if (!Texture || !Texture->GetPlatformData() || Texture->GetPlatformData()->Mips.IsEmpty()
			|| Pixels.Num() != Width * Height)
		{
			return;
		}
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		uint8* Bytes = static_cast<uint8*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
		if (Bytes)
		{
			for (int32 I = 0; I < Pixels.Num(); ++I)
			{
				const FColor& C = Pixels[I];
				Bytes[I * 4 + 0] = C.B;
				Bytes[I * 4 + 1] = C.G;
				Bytes[I * 4 + 2] = C.R;
				Bytes[I * 4 + 3] = 255;
			}
			Mip.BulkData.Unlock();
		}
		Texture->UpdateResource();
	}

	static UTexture2D* CreateMapTexture(int32 Width, int32 Height)
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8);
		if (Texture)
		{
			Texture->SRGB = true;
			Texture->Filter = TF_Bilinear;
			Texture->AddressX = TA_Clamp;
			Texture->AddressY = TA_Clamp;
			Texture->NeverStream = true;
			Texture->VirtualTextureStreaming = false;
			TArray<FColor> Blank;
			Blank.Init(FColor(16, 22, 30, 255), Width * Height);
			WriteMapPixels(Texture, Blank, Width, Height);
		}
		return Texture;
	}

	static FColor TargetColor(uint8 Label, FKind Kind)
	{
		if (Label == 1)
		{
			return Kind == FKind::Moon ? FColor(58, 60, 68, 255) : FColor(62, 142, 84, 255);
		}
		if (Label == 2)
		{
			return Kind == FKind::Moon ? FColor(176, 172, 160, 255) : FColor(28, 74, 132, 255);
		}
		if (Label == 3)
		{
			return Kind == FKind::Moon ? FColor(126, 84, 156, 255) : FColor(198, 126, 54, 255);
		}
		return FColor(16, 22, 30, 255);
	}

	static void BuildTargetPixels(const FCosmPainterTarget& Target, FKind Kind, TArray<FColor>& Out)
	{
		Out.SetNumUninitialized(Target.Width * Target.Height);
		for (int32 Y = 0; Y < Target.Height; ++Y)
		{
			for (int32 X = 0; X < Target.Width; ++X)
			{
				const uint8 Label = Target.Labels.IsValidIndex(Y * Target.Width + X)
					? Target.Labels[Y * Target.Width + X] : 0;
				FColor C = TargetColor(Label, Kind);
				// 30 degree longitude lines and 15 degree latitude lines.
				if (X % 30 == 0 || Y % 15 == 0)
				{
					C.R = uint8(C.R * 3 / 4);
					C.G = uint8(C.G * 3 / 4);
					C.B = uint8(C.B * 3 / 4);
				}
				C.A = 255;
				Out[Y * Target.Width + X] = C;
			}
		}
	}

	class SCosmPainterCanvas : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCosmPainterCanvas) {}
		SLATE_END_ARGS()

		void Construct(const FArguments&) { ChildSlot[SNullWidget::NullWidget]; }
		virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(860.0, 430.0); }

		void SetTexture(UTexture2D* InTexture)
		{
			Texture.Reset(InTexture);
			Brush.SetResourceObject(InTexture);
			Brush.ImageSize = FVector2D(360.0, 180.0);
			Brush.DrawAs = ESlateBrushDrawType::Image;
			Brush.Tiling = ESlateBrushTileType::NoTile;
		}

		TFunction<void()> OnBeginStroke;
		TFunction<void(const FVector&)> OnStrokeDir;
		TFunction<void()> OnEndStroke;

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
			bool bParentEnabled) const override
		{
			LayerId = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
			// Backdrop even before the first texture upload.
			FSlateDrawElement::MakeBox(OutDrawElements, ++LayerId, AllottedGeometry.ToPaintGeometry(),
				FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, FLinearColor(0.02f, 0.03f, 0.045f));
			if (Texture.IsValid())
			{
				FSlateDrawElement::MakeBox(OutDrawElements, ++LayerId, AllottedGeometry.ToPaintGeometry(),
					&Brush, ESlateDrawEffect::None, FLinearColor::White);
			}
			return LayerId;
		}

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
			{
				return FReply::Unhandled();
			}
			bPainting = true;
			if (OnBeginStroke) { OnBeginStroke(); }
			EmitDirection(MyGeometry, MouseEvent.GetScreenSpacePosition());
			return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this));
		}

		virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (!bPainting || !HasMouseCapture())
			{
				return FReply::Unhandled();
			}
			EmitDirection(MyGeometry, MouseEvent.GetScreenSpacePosition());
			return FReply::Handled();
		}

		virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& MouseEvent) override
		{
			if (!bPainting || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
			{
				return FReply::Unhandled();
			}
			bPainting = false;
			if (OnEndStroke) { OnEndStroke(); }
			return FReply::Handled().ReleaseMouseCapture();
		}

	private:
		void EmitDirection(const FGeometry& MyGeometry, const FVector2D& ScreenPosition)
		{
			const FVector2D Local = MyGeometry.AbsoluteToLocal(ScreenPosition);
			const FVector2D Size = MyGeometry.GetLocalSize();
			if (Size.X <= 1.0 || Size.Y <= 1.0)
			{
				return;
			}
			const double U = FMath::Clamp(Local.X / Size.X, 0.0, 0.999999);
			const double V = FMath::Clamp(Local.Y / Size.Y, 0.0, 0.999999);
			const double Lat = 90.0 - V * 180.0;
			const double Lon = U * 360.0 - 180.0;
			if (OnStrokeDir) { OnStrokeDir(FRotator(Lat, Lon, 0.0).Vector()); }
		}

		TStrongObjectPtr<UTexture2D> Texture;
		FSlateBrush Brush;
		bool bPainting = false;
	};

	struct FGeneratedMapJob
	{
		int32 CandidateIndex = INDEX_NONE;
		uint64 Revision = 0;
		int32 Width = 360;
		int32 Height = 180;
		TStrongObjectPtr<UPlanetDefinition> Planet;
		TStrongObjectPtr<UCosmNoiseTerrainSampler> Sampler;
		TArray<FColor> Pixels;
		TFuture<void> Future;

		void Prepare(UPlanetDefinition* Source, const FCosmPlanetRecipe& Recipe, int32 InWidth, int32 InHeight, int32 InIndex)
		{
			Width = InWidth;
			Height = InHeight;
			CandidateIndex = InIndex;
			Planet.Reset(DuplicateObject<UPlanetDefinition>(Source, GetTransientPackage()));
			Planet->Shape = NewObject<UCosmNoiseStackDef>(Planet.Get());
			Recipe.Apply(*Planet);
			auto* Geo = NewObject<UCosmPlanetGeography>(Planet.Get());
			Geo->InitializeForPlanet(*Planet, false);
			Geo->EnsureEcologyField(192);
			Sampler.Reset(CreateNoiseTerrainSamplerForPlanet(Planet.Get(), Planet.Get(), Geo));
		}

		void Generate()
		{
			if (!Planet.IsValid() || !Sampler.IsValid())
			{
				return;
			}
			Pixels.SetNumUninitialized(Width * Height);
			ParallelFor(Height, [this](int32 Y)
			{
				const double Lat = 90.0 - (double(Y) + 0.5) * 180.0 / double(Height);
				for (int32 X = 0; X < Width; ++X)
				{
					const double Lon = -180.0 + (double(X) + 0.5) * 360.0 / double(Width);
					const FVector Dir = FRotator(Lat, Lon, 0.0).Vector();
					const double HeightM = Sampler->GetHeightMeters(Dir);
					const double Alt = HeightM - Planet->SeaLevelMeters;
					double Slope = 0.0;
					double ReliefShade = 1.0;
					if (!(Planet->bHasOcean && Alt < 0.0))
					{
						const FVector Normal = CosmPlanetVisual::TerrainNormal(*Sampler, Dir);
						Slope = FMath::Clamp(1.0 - FVector::DotProduct(Normal, Dir), 0.0, 1.0);
						// Directional hillshade: without it the generated map only
						// shows color ramps and hides where mountains/craters rise.
						const FVector Light = FVector(0.45, -0.55, 0.70).GetSafeNormal();
						ReliefShade = FMath::Clamp(0.48 + 0.78 * FMath::Max(0.0, FVector::DotProduct(Normal, Light)), 0.55, 1.32);
					}
					const CosmPlanetVisual::FCosmSurfaceColor Color = CosmPlanetVisual::ResolveSurfaceColor(
						*Planet, Dir, Alt, Slope, Sampler->Geography.Get());
					FLinearColor BaseColor = Color.Color;
					if (!(Planet->bHasOcean && Alt < 0.0))
					{
						BaseColor = CosmPlanetVisual::HabitatTint(*Planet, Sampler->Geography.Get(),
							Dir, Alt, Slope, BaseColor);
					}
					FLinearColor Shaded = BaseColor * static_cast<float>(ReliefShade);
					FColor Pixel = Shaded.ToFColor(true);
					Pixel.A = 255;
					Pixels[Y * Width + X] = Pixel;
				}
			});
		}
	};
}

namespace CosmPlanetPainter
{
	using namespace CosmPlanetPainterDetail;

	class SCosmPlanetPainter : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCosmPlanetPainter) {}
		SLATE_END_ARGS()

		void Construct(const FArguments&, APlayerController* PC, const FString& Path);
		virtual ~SCosmPlanetPainter() override;
		virtual bool SupportsKeyboardFocus() const override { return true; }
		virtual void Tick(const FGeometry& Geometry, double Time, float Delta) override;
		virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent& E) override;

	private:
		struct FSearchProgress
		{
			std::atomic<int32> Done{ 0 };
			std::atomic<int32> Total{ 0 };
		};

		struct FSearchJob
		{
			FKind Kind = FKind::Earth;
			FCosmPlanetRecipe Base;
			FCosmPainterTarget Target;
			FCosmPainterFitOptions Options;
			FCosmPainterFitWorkers Workers;
			TSharedPtr<FSearchProgress> Progress;
			TSharedPtr<FCosmPainterFitResult> Result;
			TFuture<void> Future;
		};

		struct FReliefSearchJob
		{
			int32 BaseIndex = INDEX_NONE;
			FKind Kind = FKind::Earth;
			FCosmPlanetRecipe Base;
			FCosmPainterTarget Target;
			FCosmPainterReliefOptions Options;
			FCosmPainterFitWorkers Workers;
			TSharedPtr<FSearchProgress> Progress;
			TSharedPtr<FCosmPainterReliefResult> Result;
			TFuture<void> Future;
		};

		TWeakObjectPtr<APlayerController> Controller;
		FCosmPlanetLabDocument Doc;
		FCosmPainterTarget Target;
		FKind Mode = FKind::Earth;
		FString System, PresetName = TEXT("Painter01"), Notice, FitText, FitSummary, ResultText, TargetText, ViewHint;
		FButtonStyle ButtonStyle;
		TSharedPtr<SCosmPainterCanvas> Canvas;
		TSharedPtr<SVerticalBox> CandidateList;
		TSharedPtr<SVerticalBox> ReliefList;
		TStrongObjectPtr<UTexture2D> TargetTexture, ResultTexture;
		TArray<FColor> TargetPixels, ResultPixels;
		TArray<uint8> PendingUndo;
		TArray<TArray<uint8>> UndoStack;
		TArray<FCosmPainterCandidate> Candidates;
		TArray<FCosmPainterReliefCandidate> ReliefCandidates;
		TSharedPtr<FSearchJob> Search;
		TSharedPtr<FReliefSearchJob> ReliefSearch;
		TSharedPtr<FGeneratedMapJob> MapJob;
		FCosmPlanetRecipe FitBase;
		FCosmPlanetRecipe CurrentBaseRecipe;
		FKind FitKind = FKind::Earth;
		int32 SelectedCandidate = INDEX_NONE;
		int32 SelectedRelief = INDEX_NONE;
		int32 CandidateCount = 1500;
		int32 SearchSalt = 0;
		uint8 BrushLabel = 1;
		bool bErase = false;
		uint64 RecipeRevision = 0;
		bool bResultView = false;
		bool bResultMapReady = false;
		bool bResultStale = false;
		bool bTargetDirty = false;
		bool bStrokeActive = false;
		bool bStrokeHasLast = false;
		FVector StrokeLastDir = FVector::ForwardVector;
		double BrushRadiusDeg = 12.0;
		bool bSmoke = false;
		int32 SmokeStep = 0;
		double SmokeAt = 0.0;
		FString PendingImportPath;
		FString SmokeImportPath;
		int32 SmokeCandidates = 96;
		bool bSmokeImported = false;

		void Open(FName Name);
		void BuildUI();
		TSharedRef<SWidget> Button(const FString& Caption, TFunction<void()> Action,
			TFunction<bool()> Active = {}, const FString& Hint = {});
		void ImportImage();
		bool ImportImageFile(const FString& Path);
		void RefreshTarget();
		void RefreshCandidateList();
		void RefreshReliefList();
		void UpdateResultText();
		void UpdateViewHint();
		void ShowTargetView();
		void ShowResultView();
		void StrokeBegin();
		void StrokeDir(const FVector& Dir);
		void StrokeEnd();
		void PushUndo();
		void Undo();
		void ClearTarget();
		void InvalidateFit();
		void StartFit();
		void SelectCandidate(int32 Index);
		void StartReliefFit(int32 BaseIndex);
		void SelectRelief(int32 Index);
		void StartResultMap();
		void SavePreset();
		void PollJobs();
		void RunSmoke(double Now);
		void Screenshot(const FString& Suffix);
	};

	void SCosmPlanetPainter::Construct(const FArguments&, APlayerController* PC, const FString& Path)
	{
		Controller = PC;
		System = Path;
		bSmoke = FParse::Param(FCommandLine::Get(), TEXT("CosmPlanetPainterSmoke"));
		FParse::Value(FCommandLine::Get(), TEXT("CosmPainterImport="), PendingImportPath);
		SmokeImportPath = PendingImportPath;
		FParse::Value(FCommandLine::Get(), TEXT("CosmPainterSmokeCandidates="), SmokeCandidates);
		SmokeCandidates = FMath::Clamp(SmokeCandidates, 64, 5000);
		ButtonStyle = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
		const FSlateBrush White = *FCoreStyle::Get().GetBrush("WhiteBrush");
		ButtonStyle.SetNormal(White).SetHovered(White).SetPressed(White)
			.SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0, 1, 0, 0));

		Target.Reset(360, 180);
		TargetTexture.Reset(CreateMapTexture(Target.Width, Target.Height));
		ResultTexture.Reset(CreateMapTexture(Target.Width, Target.Height));
		FString Name = TEXT("Foundry-1");
		FParse::Value(FCommandLine::Get(), TEXT("CosmLabBody="), Name);
		Open(FName(*Name));
		if (bSmoke) { SmokeAt = FPlatformTime::Seconds() + 1.5; }
	}

	SCosmPlanetPainter::~SCosmPlanetPainter()
	{
		if (Search.IsValid() && Search->Future.IsValid())
		{
			Search->Future.Wait();
			Search->Future.Consume();
		}
		Search.Reset();
		if (ReliefSearch.IsValid() && ReliefSearch->Future.IsValid())
		{
			ReliefSearch->Future.Wait();
			ReliefSearch->Future.Consume();
		}
		ReliefSearch.Reset();
		if (MapJob.IsValid() && MapJob->Future.IsValid())
		{
			MapJob->Future.Wait();
			MapJob->Future.Consume();
		}
		MapJob.Reset();
	}

	TSharedRef<SWidget> SCosmPlanetPainter::Button(const FString& Caption, TFunction<void()> Action,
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

	void SCosmPlanetPainter::Open(FName Name)
	{
		if (Search.IsValid() && Search->Future.IsValid())
		{
			Search->Future.Wait();
			Search->Future.Consume();
		}
		Search.Reset();
		if (ReliefSearch.IsValid() && ReliefSearch->Future.IsValid())
		{
			ReliefSearch->Future.Wait();
			ReliefSearch->Future.Consume();
		}
		ReliefSearch.Reset();
		if (MapJob.IsValid() && MapJob->Future.IsValid())
		{
			MapJob->Future.Wait();
			MapJob->Future.Consume();
		}
		MapJob.Reset();

		FString Error;
		if (!Doc.Open(System, Name, Error))
		{
			Notice = Error;
			if (!Doc.Source.IsValid())
			{
				ChildSlot[Box(Label(Error, 14, Amber), Panel, FMargin(36))];
			}
			return;
		}
		Mode = Doc.Draft.IsMoon() ? FKind::Moon : FKind::Earth;
		Target.Reset(360, 180);
		UndoStack.Reset();
		PendingUndo.Reset();
		BrushLabel = 1;
		bErase = false;
		BrushRadiusDeg = 12.0;
		CandidateCount = 1500;
		SearchSalt = 0;
		Candidates.Reset();
		ReliefCandidates.Reset();
		SelectedCandidate = INDEX_NONE;
		SelectedRelief = INDEX_NONE;
		FitBase = Doc.Draft;
		CurrentBaseRecipe = Doc.Draft;
		FitKind = Mode;
		Notice.Empty();
		FitText.Empty();
		FitSummary.Empty();
		ResultText.Empty();
		bResultView = false;
		bResultMapReady = false;
		bResultStale = false;
		bTargetDirty = false;
		bStrokeActive = false;
		bStrokeHasLast = false;
		SmokeStep = 0;
		PresetName = Mode == FKind::Moon ? TEXT("MoonPainter") : TEXT("Painter01");
		BuildUI();
		RefreshTarget();
		RefreshCandidateList();
		RefreshReliefList();
		ShowTargetView();
		if (!PendingImportPath.IsEmpty())
		{
			const FString ImportPath = PendingImportPath;
			PendingImportPath.Empty();
			const bool bOk = ImportImageFile(ImportPath);
			if (bSmoke)
			{
				bSmokeImported = bOk;
				if (!bOk)
				{
					UE_LOG(LogTemp, Error, TEXT("PlanetPainter: smoke import failed: %s"), *Notice);
					SmokeStep = 99;
					FPlatformMisc::RequestExitWithStatus(false, 1);
				}
			}
		}
	}

	void SCosmPlanetPainter::BuildUI()
	{
		const bool bMoon = Mode == FKind::Moon;
		auto Header = SNew(SHorizontalBox);
		Header->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 18, 0)
			[Label(TEXT("PLANET  /  PAINTER"), 13, Mint, true)];
		for (const FName Name : { FName(TEXT("Foundry-1")), FName(TEXT("Dustmoon")) })
		{
			Header->AddSlot().AutoWidth().Padding(2)[Button(Name.ToString(), [this, Name]()
			{
				if (Doc.Body == Name || Search.IsValid()) { return; }
				Open(Name);
			}, [this, Name]() { return Doc.Body == Name; })];
		}
		Header->AddSlot().FillWidth(1).VAlign(VAlign_Center).HAlign(HAlign_Center)
			[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9)).ColorAndOpacity(Mint)
				.Text_Lambda([this]() { return FText::FromString(FitText); })];
		Header->AddSlot().AutoWidth().Padding(2)[Button(TEXT("Fit seed"), [this]() { StartFit(); },
			[this]() { return Search.IsValid(); }, TEXT("Search seeds matching the painted target"))];
		Header->AddSlot().AutoWidth().Padding(2)[Button(TEXT("Save preset"), [this]() { SavePreset(); },
			{}, TEXT("Save the selected fitted recipe to PlanetLab/Presets"))];

		auto Left = SNew(SVerticalBox);
		Left->AddSlot().AutoHeight().Padding(0, 4, 0, 6)[Label(TEXT("TARGET"), 9, Mint, true)];
		Left->AddSlot().AutoHeight().Padding(0, 2)[SNew(STextBlock).AutoWrapText(true).LineHeightPercentage(1.22f)
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10)).ColorAndOpacity(Ink)
			.Text_Lambda([this]() { return FText::FromString(TargetText); })];
		Left->AddSlot().AutoHeight().Padding(0, 12, 0, 6)[Label(TEXT("BRUSH"), 9, Mint, true)];
		Left->AddSlot().AutoHeight()[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().Padding(0, 0, 2, 0)[Button(bMoon ? TEXT("Maria") : TEXT("Land"),
				[this]() { bErase = false; BrushLabel = 1; ShowTargetView(); },
				[this]() { return !bErase && BrushLabel == 1; })]
			+ SHorizontalBox::Slot().Padding(2, 0)[Button(bMoon ? TEXT("Highland") : TEXT("Ocean"),
				[this]() { bErase = false; BrushLabel = 2; ShowTargetView(); },
				[this]() { return !bErase && BrushLabel == 2; })]
			+ SHorizontalBox::Slot().Padding(2, 0)[Button(bMoon ? TEXT("Crater") : TEXT("Mountain"),
				[this]() { bErase = false; BrushLabel = 3; ShowTargetView(); },
				[this]() { return !bErase && BrushLabel == 3; })]
			+ SHorizontalBox::Slot().Padding(2, 0, 0, 0)[Button(TEXT("Erase"),
				[this]() { bErase = true; ShowTargetView(); },
				[this]() { return bErase; })]];
		Left->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Label(TEXT("Radius (deg)"), 9, Muted)]
			+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)[SNew(SBox).WidthOverride(88)
				[SNew(SSpinBox<double>).MinValue(1.0).MaxValue(90.0).Delta(1.0)
					.MinFractionalDigits(0).MaxFractionalDigits(1)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
					.Value_Lambda([this]() { return BrushRadiusDeg; })
					.OnValueChanged_Lambda([this](double Value) { BrushRadiusDeg = FMath::Clamp(Value, 1.0, 90.0); })]]];
		Left->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[Button(TEXT("Import image..."), [this]() { ImportImage(); },
			{}, TEXT("Import an equirectangular map (PNG/JPG/BMP/TGA). Blue = Ocean/Maria; Earth: orange/brown or light gray/white = Mountain; Moon: purple/red/orange = Crater; other opaque colours = Land/Highland; transparent or black = unpainted."))];
		Left->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().Padding(0, 0, 3, 0)[Button(TEXT("Undo"), [this]() { Undo(); },
				{}, TEXT("Undo the last stroke"))]
			+ SHorizontalBox::Slot().Padding(0, 0, 3, 0)[Button(TEXT("Clear"), [this]() { ClearTarget(); },
				{}, TEXT("Clear the target map"))]
			+ SHorizontalBox::Slot()[Button(TEXT("Reset"), [this]()
			{
				if (Search.IsValid() || ReliefSearch.IsValid()) { Notice = TEXT("Waiting for the current fit to finish..."); return; }
				Open(Doc.Body);
			}, {}, TEXT("Reset canvas and fit results"))]];
		Left->AddSlot().AutoHeight().Padding(0, 14, 0, 6)[Label(TEXT("PARAMETERS"), 9, Mint, true)];
		Left->AddSlot().AutoHeight()[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Label(TEXT("Candidates"), 9, Muted)]
			+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)[SNew(SBox).WidthOverride(88)
				[SNew(SSpinBox<int32>).MinValue(64).MaxValue(5000).Delta(64)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
					.Value_Lambda([this]() { return CandidateCount; })
					.OnValueChanged_Lambda([this](int32 Value) { CandidateCount = FMath::Clamp(Value, 64, 5000); })]]];
		Left->AddSlot().AutoHeight().Padding(0, 5, 0, 0)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Label(TEXT("Search salt"), 9, Muted)]
			+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)[SNew(SBox).WidthOverride(88)
				[SNew(SSpinBox<int32>).MinValue(0).MaxValue(999999999).Delta(1)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
					.Value_Lambda([this]() { return SearchSalt; })
					.OnValueChanged_Lambda([this](int32 Value) { SearchSalt = FMath::Clamp(Value, 0, 999999999); })]]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)[Label(TEXT("0 = auto"), 9, Muted)]];
		Left->AddSlot().AutoHeight().Padding(0, 14, 0, 6)[Label(TEXT("HOW TO USE"), 9, Mint, true)];
		const FString Help = bMoon
			? TEXT("1. Paint Maria and Highland, or click Import image... with a 2:1 equirectangular map (dark blue-gray/blue = Maria, purple/red/orange = Crater, other opaque colours = Highland, transparent/black = unpainted). Optional: paint Crater inside highland; keep some plain Highland around it. Unpainted cells are ignored.\n\n"
				"2. The painted Maria share sets each candidate's Maria threshold.\n\n"
				"3. Click Fit seed. Coast / maria seeds are scored first, then Ranges / basins, Hills / craters and Fine relief seeds are fitted for the Crater target.\n\n"
				"4. Pick candidates, inspect Generated map, then Save preset and load it in Planet Lab.")
			: TEXT("1. Paint Land and Ocean, or click Import image... with a 2:1 equirectangular map (blue = Ocean, orange/brown or light gray/white = Mountain, other opaque colours = Land, transparent/black = unpainted). Optional: paint Mountain inside land; keep some plain Land around it. Unpainted cells are ignored.\n\n"
				"2. The painted Ocean share sets the planet's ocean cover for the fit.\n\n"
				"3. Click Fit seed. Foundation and Coast seeds are scored first, then Ranges / basins and Hills / craters seeds are fitted for the Mountain target.\n\n"
				"4. Pick candidates, inspect Generated map, then Save preset and load it in Planet Lab.");
		Left->AddSlot().AutoHeight().Padding(0, 2)[SNew(STextBlock).AutoWrapText(true).LineHeightPercentage(1.22f)
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9)).ColorAndOpacity(Muted)
			.Text(FText::FromString(Help))];

		TSharedRef<SCosmPainterCanvas> NewCanvas = SNew(SCosmPainterCanvas);
		NewCanvas->OnBeginStroke = [this]() { StrokeBegin(); };
		NewCanvas->OnStrokeDir = [this](const FVector& Dir) { StrokeDir(Dir); };
		NewCanvas->OnEndStroke = [this]() { StrokeEnd(); };
		Canvas = NewCanvas;

		auto Center = SNew(SVerticalBox);
		Center->AddSlot().AutoHeight().Padding(0, 0, 0, 6)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label(TEXT("MAP  /  TARGET & GENERATED"), 9, Mint, true)]
			+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Target"), [this]() { ShowTargetView(); },
				[this]() { return !bResultView; }, TEXT("Show the painted target map"))]
			+ SHorizontalBox::Slot().AutoWidth().Padding(3, 0, 0, 0)[Button(TEXT("Generated"), [this]() { ShowResultView(); },
				[this]() { return bResultView; }, TEXT("Show the generated map for the selected seed candidate"))]];
		Center->AddSlot().FillHeight(1).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)[NewCanvas]];
		Center->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[SNew(STextBlock)
			.AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular", 9)).ColorAndOpacity(Muted)
			.Text_Lambda([this]() { return FText::FromString(ViewHint); })];

		auto Right = SNew(SVerticalBox);
		Right->AddSlot().AutoHeight().Padding(0, 4, 0, 6)[Label(TEXT("FIT RESULT"), 9, Mint, true)];
		Right->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).LineHeightPercentage(1.2f)
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10)).ColorAndOpacity(Ink)
			.Text_Lambda([this]() { return FText::FromString(ResultText.IsEmpty()
				? TEXT("Paint a target, then click Fit seed.") : ResultText); })];
		Right->AddSlot().AutoHeight().Padding(0, 8, 0, 4)[Label(TEXT("CANDIDATES"), 9, Mint, true)];
		Right->AddSlot().AutoHeight()[SNew(SBox).MaxDesiredHeight(220)
			[SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(CandidateList, SVerticalBox)]]];
		Right->AddSlot().AutoHeight().Padding(0, 10, 0, 4)[Label(TEXT("RELIEF CANDIDATES"), 9, Mint, true)];
		Right->AddSlot().AutoHeight()[SNew(SBox).MaxDesiredHeight(150)
			[SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(ReliefList, SVerticalBox)]]];
		Right->AddSlot().AutoHeight().Padding(0, 12, 0, 4)[Label(TEXT("LOCAL PRESET"), 9, Mint, true)];
		Right->AddSlot().AutoHeight()[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[SNew(SEditableTextBox)
				.Text_Lambda([this]() { return FText::FromString(PresetName); })
				.OnTextChanged_Lambda([this](const FText& Text) { PresetName = Text.ToString(); })]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)[Button(TEXT("Save"), [this]() { SavePreset(); })]];

		ChildSlot[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Box(Header, Panel, FMargin(8))]
			+ SVerticalBox::Slot().FillHeight(1).Padding(0, 1)[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(270)
					[Box(SNew(SScrollBox) + SScrollBox::Slot()[Left], Panel, FMargin(12, 6))]]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(8, 0)[Center]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(320)
					[Box(SNew(SScrollBox) + SScrollBox::Slot()[Right], Panel, FMargin(12, 4))]]]
			+ SVerticalBox::Slot().AutoHeight()[Box(SNew(STextBlock).AutoWrapText(true)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.ColorAndOpacity_Lambda([this]() { return FSlateColor(Notice.IsEmpty() ? Muted : Amber); })
				.Text_Lambda([this]() { return FText::FromString(Notice.IsEmpty()
					? TEXT("Development tool: painted targets fit v2 seeds and save a normal Planet Lab preset. Unpainted cells are ignored.") : Notice); }),
				Panel, FMargin(10, 5))]];
	}

	void SCosmPlanetPainter::RefreshTarget()
	{
		if (Target.Labels.Num() != Target.Width * Target.Height)
		{
			Target.Reset();
		}
		BuildTargetPixels(Target, Mode, TargetPixels);
		WriteMapPixels(TargetTexture.Get(), TargetPixels, Target.Width, Target.Height);
		if (Canvas.IsValid() && !bResultView)
		{
			Canvas->SetTexture(TargetTexture.Get());
		}
		const FCosmPainterTargetStats Stats = MeasurePainterTarget(Target, 4096);
		if (Mode == FKind::Moon)
		{
			TargetText = FString::Printf(TEXT("Maria          %.1f%%\nHighland       %.1f%%\nCrater         %.1f%%\nUnpainted      %.1f%%\n\nPainted maria share  %.0f%%"),
				Stats.PrimaryFraction * 100.0, Stats.SecondaryFraction * 100.0, Stats.ReliefFraction * 100.0,
				Stats.UnpaintedFraction * 100.0, Stats.PrimaryShareOfPainted * 100.0);
		}
		else
		{
			TargetText = FString::Printf(TEXT("Land           %.1f%%\nOcean          %.1f%%\nMountain       %.1f%%\nUnpainted      %.1f%%\n\nOcean cover from paint  %.0f%%"),
				Stats.PrimaryFraction * 100.0, Stats.SecondaryFraction * 100.0, Stats.ReliefFraction * 100.0,
				Stats.UnpaintedFraction * 100.0, Stats.SuggestedOceanFraction * 100.0);
		}
	}

	void SCosmPlanetPainter::RefreshCandidateList()
	{
		if (!CandidateList.IsValid())
		{
			return;
		}
		CandidateList->ClearChildren();
		if (Candidates.IsEmpty())
		{
			CandidateList->AddSlot().AutoHeight().Padding(2)[Label(TEXT("No candidates yet"), 9, Muted)];
			return;
		}
		for (int32 I = 0; I < Candidates.Num(); ++I)
		{
			const FCosmPainterCandidate C = Candidates[I];
			const FString Caption = Mode == FKind::Moon
				? FString::Printf(TEXT("#%d  %.1f%%   Coast %d  Maria %.2f"), I + 1, C.Score * 100.0, C.CoastSeed, C.Maria)
				: FString::Printf(TEXT("#%d  %.1f%%   L %d  C %d"), I + 1, C.Score * 100.0, C.LandSeed, C.CoastSeed);
			CandidateList->AddSlot().AutoHeight().Padding(0, 1)[Button(Caption,
				[this, I]() { SelectCandidate(I); },
				[this, I]() { return SelectedCandidate == I; },
				TEXT("Apply this seed candidate to the draft and preview its generated map"))];
		}
	}

	void SCosmPlanetPainter::RefreshReliefList()
	{
		if (!ReliefList.IsValid())
		{
			return;
		}
		ReliefList->ClearChildren();
		if (ReliefSearch.IsValid())
		{
			ReliefList->AddSlot().AutoHeight().Padding(2)[Label(TEXT("Fitting relief seeds..."), 9, Muted)];
			return;
		}
		if (ReliefCandidates.IsEmpty())
		{
			const bool bHasRelief = Target.Labels.Contains(3);
			const FString Hint = bHasRelief
				? TEXT("Select a base candidate to fit relief seeds")
				: (Mode == FKind::Moon
					? TEXT("Optional: paint Crater inside Highland")
					: TEXT("Optional: paint Mountain inside Land"));
			ReliefList->AddSlot().AutoHeight().Padding(2)[SNew(STextBlock).AutoWrapText(true)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9)).ColorAndOpacity(Muted)
				.Text(FText::FromString(Hint))];
			return;
		}
		for (int32 I = 0; I < ReliefCandidates.Num(); ++I)
		{
			const FCosmPainterReliefCandidate C = ReliefCandidates[I];
			const FString Caption = Mode == FKind::Moon
				? FString::Printf(TEXT("#%d %.1f%% R%d H%d D%d"), I + 1, C.Score * 100.0,
					C.RangeSeed, C.HillSeed, C.DetailSeed)
				: FString::Printf(TEXT("#%d %.1f%% R%d H%d"), I + 1, C.Score * 100.0,
					C.RangeSeed, C.HillSeed);
			ReliefList->AddSlot().AutoHeight().Padding(0, 1)[Button(Caption,
				[this, I]() { SelectRelief(I); },
				[this, I]() { return SelectedRelief == I; },
				TEXT("Apply these relief seeds and preview the generated map"))];
		}
	}

	void SCosmPlanetPainter::UpdateResultText()
	{
		if (!Candidates.IsValidIndex(SelectedCandidate))
		{
			ResultText.Empty();
			return;
		}
		const FCosmPainterCandidate& C = Candidates[SelectedCandidate];
		if (FitKind == FKind::Moon)
		{
			ResultText = FString::Printf(
				TEXT("Base match       %.1f%%  (raw %.1f%%)\n\nCoast / maria seed   %d\nMaria                %.2f"),
				C.Score * 100.0, C.Accuracy * 100.0, C.CoastSeed, C.Maria);
		}
		else
		{
			ResultText = FString::Printf(
				TEXT("Base match       %.1f%%  (raw %.1f%%)\n\nFoundation seed   %d\nCoast / maria     %d\nOcean cover       %.0f%%"),
				C.Score * 100.0, C.Accuracy * 100.0, C.LandSeed, C.CoastSeed, C.OceanFraction * 100.0);
		}
		if (ReliefCandidates.IsValidIndex(SelectedRelief))
		{
			const FCosmPainterReliefCandidate& RC = ReliefCandidates[SelectedRelief];
			ResultText += FString::Printf(TEXT("\n\nRelief match     %.1f%%  (raw %.1f%%)\nRanges / basins  %d\nHills / craters  %d"),
				RC.Score * 100.0, RC.Accuracy * 100.0, RC.RangeSeed, RC.HillSeed);
			if (FitKind == FKind::Moon)
			{
				ResultText += FString::Printf(TEXT("\nFine relief      %d"), RC.DetailSeed);
			}
		}
		else if (ReliefSearch.IsValid())
		{
			ResultText += TEXT("\n\nFitting relief seeds...");
		}
	}

	void SCosmPlanetPainter::UpdateViewHint()
	{
		if (Search.IsValid())
		{
			ViewHint = TEXT("Searching candidates in the background...");
		}
		else if (ReliefSearch.IsValid())
		{
			ViewHint = TEXT("Fitting relief seeds for the selected base candidate...");
		}
		else if (bResultView)
		{
			ViewHint = TEXT("Generated map preview for the selected candidate. Select Target to keep painting.");
		}
		else
		{
			ViewHint = FString::Printf(TEXT("Left drag to paint on the target. Brush radius %.0f deg. Unpainted cells are ignored."), BrushRadiusDeg);
		}
	}

	void SCosmPlanetPainter::ShowTargetView()
	{
		bResultView = false;
		if (Canvas.IsValid())
		{
			Canvas->SetTexture(TargetTexture.Get());
		}
		UpdateViewHint();
	}

	void SCosmPlanetPainter::ShowResultView()
	{
		if (!bResultMapReady)
		{
			if (SelectedCandidate >= 0) { Notice = TEXT("Generating map preview..."); }
			return;
		}
		bResultView = true;
		if (Canvas.IsValid())
		{
			Canvas->SetTexture(ResultTexture.Get());
		}
		UpdateViewHint();
	}

	void SCosmPlanetPainter::PushUndo()
	{
		if (Target.Labels.Num() != Target.Width * Target.Height)
		{
			return;
		}
		UndoStack.Add(Target.Labels);
		if (UndoStack.Num() > 24)
		{
			UndoStack.RemoveAt(0);
		}
	}

	void SCosmPlanetPainter::Undo()
	{
		if (Search.IsValid() || ReliefSearch.IsValid() || bResultView || UndoStack.IsEmpty())
		{
			return;
		}
		InvalidateFit();
		Target.Labels = MoveTemp(UndoStack.Last());
		UndoStack.Pop();
		RefreshTarget();
		RefreshReliefList();
	}

	void SCosmPlanetPainter::ClearTarget()
	{
		if (Search.IsValid() || ReliefSearch.IsValid())
		{
			return;
		}
		PushUndo();
		InvalidateFit();
		Target.Clear();
		RefreshTarget();
		RefreshReliefList();
		ShowTargetView();
	}

	void SCosmPlanetPainter::ImportImage()
	{
		if (Search.IsValid() || ReliefSearch.IsValid())
		{
			Notice = TEXT("Waiting for the current fit to finish...");
			return;
		}
		IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
		if (!Desktop)
		{
			Notice = TEXT("File dialog is unavailable");
			return;
		}
		const FString DefaultDir = FPaths::ConvertRelativePathToFull(
			FPaths::ProjectSavedDir() / TEXT("PlanetLab/Imports"));
		IFileManager::Get().MakeDirectory(*DefaultDir, true);
		const void* ParentHandle = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(SharedThis(this));
		TArray<FString> Files;
		const bool bPicked = Desktop->OpenFileDialog(ParentHandle,
			TEXT("Import planet map (equirectangular 2:1)"), DefaultDir, FString(),
			TEXT("Images (*.png;*.jpg;*.jpeg;*.bmp;*.tga)|*.png;*.jpg;*.jpeg;*.bmp;*.tga|All files (*.*)|*.*"),
			0, Files);
		if (bPicked && !Files.IsEmpty())
		{
			ImportImageFile(Files[0]);
		}
	}

	bool SCosmPlanetPainter::ImportImageFile(const FString& Path)
	{
		if (Search.IsValid() || ReliefSearch.IsValid())
		{
			Notice = TEXT("Waiting for the current fit to finish...");
			return false;
		}
		FCosmPainterTarget Imported;
		FString Error;
		if (!ImportPainterImageFile(Path, Mode, Imported, Error))
		{
			Notice = FString::Printf(TEXT("Import failed: %s"), *Error);
			UE_LOG(LogTemp, Display, TEXT("PlanetPainter: import %s failed: %s"), *Path, *Error);
			return false;
		}
		PushUndo();
		InvalidateFit();
		Target = MoveTemp(Imported);
		bTargetDirty = false;
		RefreshTarget();
		RefreshReliefList();
		ShowTargetView();
		const FCosmPainterTargetStats Stats = MeasurePainterTarget(Target, 4096);
		Notice = FString::Printf(TEXT("Imported %s  (Land/Maria %.0f%%, Ocean/Highland %.0f%%, Mountain/Crater %.0f%%, unpainted %.0f%%)"),
			*FPaths::GetCleanFilename(Path), Stats.PrimaryFraction * 100.0, Stats.SecondaryFraction * 100.0,
			Stats.ReliefFraction * 100.0, Stats.UnpaintedFraction * 100.0);
		UE_LOG(LogTemp, Display, TEXT("PlanetPainter: imported %s primary=%.3f secondary=%.3f relief=%.3f unpainted=%.3f"),
			*Path, Stats.PrimaryFraction, Stats.SecondaryFraction, Stats.ReliefFraction, Stats.UnpaintedFraction);
		return true;
	}

	void SCosmPlanetPainter::InvalidateFit()
	{
		if (Search.IsValid())
		{
			return;
		}
		Candidates.Reset();
		ReliefCandidates.Reset();
		SelectedCandidate = INDEX_NONE;
		SelectedRelief = INDEX_NONE;
		bResultMapReady = false;
		bResultStale = false;
		bResultView = false;
		ResultText.Empty();
		FitText.Empty();
		FitSummary.Empty();
		Notice.Empty();
		if (Doc.Source.IsValid())
		{
			Doc.Draft = Doc.Source->Recipe;
			CurrentBaseRecipe = Doc.Draft;
		}
		++RecipeRevision;
		RefreshCandidateList();
		RefreshReliefList();
		if (Canvas.IsValid())
		{
			Canvas->SetTexture(TargetTexture.Get());
		}
		UpdateViewHint();
	}

	void SCosmPlanetPainter::StrokeBegin()
	{
		if (Search.IsValid() || ReliefSearch.IsValid() || bResultView)
		{
			bStrokeActive = false;
			return;
		}
		PushUndo();
		InvalidateFit();
		bStrokeActive = true;
		bStrokeHasLast = false;
	}

	void SCosmPlanetPainter::StrokeDir(const FVector& Dir)
	{
		if (!bStrokeActive || Search.IsValid() || ReliefSearch.IsValid() || bResultView)
		{
			return;
		}
		const uint8 PaintLabel = bErase ? 0 : (BrushLabel == 1 ? 1 : (BrushLabel == 2 ? 2 : 3));
		if (bStrokeHasLast)
		{
			const double Dot = FMath::Clamp(FVector::DotProduct(StrokeLastDir, Dir), -1.0, 1.0);
			const double AngleDeg = FMath::RadiansToDegrees(FMath::Acos(Dot));
			const double StepDeg = FMath::Max(1.5, BrushRadiusDeg * 0.45);
			const int32 Steps = FMath::Clamp(FMath::CeilToInt32(AngleDeg / StepDeg), 1, 48);
			for (int32 I = 1; I <= Steps; ++I)
			{
				const double T = double(I) / double(Steps);
				const FVector Stamp = FMath::Lerp(StrokeLastDir, Dir, T).GetSafeNormal();
				Target.Paint(Stamp, BrushRadiusDeg, PaintLabel);
			}
		}
		else
		{
			Target.Paint(Dir, BrushRadiusDeg, PaintLabel);
			bStrokeHasLast = true;
		}
		StrokeLastDir = Dir;
		bTargetDirty = true;
	}

	void SCosmPlanetPainter::StrokeEnd()
	{
		bStrokeActive = false;
		bStrokeHasLast = false;
		bTargetDirty = true;
		RefreshReliefList();
	}

	void SCosmPlanetPainter::StartFit()
	{
		if (Search.IsValid())
		{
			return;
		}
		if (ReliefSearch.IsValid())
		{
			Notice = TEXT("Waiting for the current relief fit to finish...");
			return;
		}
		const FCosmPainterTargetStats Stats = MeasurePainterTarget(Target, 4096);
		const bool bEnough = Mode == FKind::Moon
			? (Stats.Primary >= 16 && Stats.Secondary + Stats.Relief >= 16)
			: (Stats.Primary + Stats.Relief >= 16 && Stats.Secondary >= 16);
		if (!bEnough)
		{
			Notice = Mode == FKind::Moon
				? TEXT("Paint both Maria and Highland before fitting")
				: TEXT("Paint both Land and Ocean before fitting");
			return;
		}
		InvalidateFit();
		Notice.Empty();
		auto Job = MakeShared<FSearchJob>();
		Job->Kind = Mode;
		Job->Base = Doc.Draft;
		Job->Target = Target;
		Job->Options.CandidateCount = CandidateCount;
		Job->Options.SampleCount = 4096;
		Job->Options.SearchSeed = SearchSalt;
		Job->Options.KeepTop = 8;
		Job->Progress = MakeShared<FSearchProgress>();
		Job->Result = MakeShared<FCosmPainterFitResult>();
		if (Mode == FKind::Earth)
		{
			AllocatePainterFitWorkers(Job->Workers, DefaultPainterFitWorkerCount());
		}
		Job->Progress->Total.store(CandidateCount + 1);
		Search = Job;
		FitText = FString::Printf(TEXT("FITTING  0 / %d"), CandidateCount + 1);
		UpdateViewHint();
		Job->Future = Async(EAsyncExecution::ThreadPool, [Job]()
		{
			const double Start = FPlatformTime::Seconds();
			FCosmPainterFitResult R = FitPainterSeeds(Job->Base, Job->Kind, Job->Target, Job->Options, &Job->Workers,
				[Job](int32 Done, int32 Total)
				{
					Job->Progress->Done.store(Done);
					Job->Progress->Total.store(Total);
				});
			R.ElapsedMs = 1000.0 * (FPlatformTime::Seconds() - Start);
			*Job->Result = MoveTemp(R);
		});
	}

	void SCosmPlanetPainter::SelectCandidate(int32 Index)
	{
		if (!Candidates.IsValidIndex(Index))
		{
			return;
		}
		if (ReliefSearch.IsValid())
		{
			Notice = TEXT("Fitting relief seeds for the current candidate...");
			return;
		}
		SelectedCandidate = Index;
		SelectedRelief = INDEX_NONE;
		ReliefCandidates.Reset();
		const FCosmPainterCandidate& C = Candidates[Index];
		CurrentBaseRecipe = ApplyPainterCandidate(FitBase, FitKind, C);
		Doc.Draft = CurrentBaseRecipe;
		++RecipeRevision;
		Notice.Empty();
		bResultMapReady = false;
		bResultStale = false;
		bResultView = false;
		bTargetDirty = false;
		UpdateResultText();
		RefreshReliefList();
		if (MeasurePainterTarget(Target, 4096).Relief > 0)
		{
			StartReliefFit(Index);
		}
		else
		{
			bResultStale = true;
			UpdateViewHint();
		}
		ShowTargetView();
	}

	void SCosmPlanetPainter::StartReliefFit(int32 BaseIndex)
	{
		if (!Candidates.IsValidIndex(BaseIndex) || ReliefSearch.IsValid())
		{
			return;
		}
		auto Job = MakeShared<FReliefSearchJob>();
		Job->BaseIndex = BaseIndex;
		Job->Kind = FitKind;
		Job->Base = CurrentBaseRecipe;
		Job->Target = Target;
		Job->Options.CandidateCount = FMath::Clamp(CandidateCount / 2, 64, 2000);
		Job->Options.SampleCount = 4096;
		Job->Options.SearchSeed = SearchSalt;
		Job->Options.KeepTop = 8;
		Job->Options.RadiusMeters = Doc.Source.IsValid() ? Doc.Source->RadiusMeters : 2000000.0;
		Job->Options.SeaLevelMeters = CurrentBaseRecipe.SeaLevel;
		Job->Options.BaseTemperatureC = CurrentBaseRecipe.BaseTemperature;
		Job->Progress = MakeShared<FSearchProgress>();
		Job->Result = MakeShared<FCosmPainterReliefResult>();
		AllocatePainterFitWorkers(Job->Workers, DefaultPainterFitWorkerCount());
		Job->Progress->Total.store(Job->Options.CandidateCount + 1);
		ReliefSearch = Job;
		Notice.Empty();
		RefreshReliefList();
		UpdateResultText();
		UpdateViewHint();
		Job->Future = Async(EAsyncExecution::ThreadPool, [Job]()
		{
			const double Start = FPlatformTime::Seconds();
			FCosmPainterReliefResult R = FitPainterRelief(Job->Base, Job->Kind, Job->Target, Job->Options, &Job->Workers,
				[Job](int32 Done, int32 Total)
				{
					Job->Progress->Done.store(Done);
					Job->Progress->Total.store(Total);
				});
			R.ElapsedMs = 1000.0 * (FPlatformTime::Seconds() - Start);
			*Job->Result = MoveTemp(R);
		});
	}

	void SCosmPlanetPainter::SelectRelief(int32 Index)
	{
		if (ReliefSearch.IsValid() || !ReliefCandidates.IsValidIndex(Index)
			|| !Candidates.IsValidIndex(SelectedCandidate))
		{
			return;
		}
		SelectedRelief = Index;
		Doc.Draft = ApplyPainterRelief(CurrentBaseRecipe, FitKind, ReliefCandidates[Index]);
		++RecipeRevision;
		UpdateResultText();
		bResultMapReady = false;
		bResultStale = true;
		bTargetDirty = false;
		ShowTargetView();
	}

	void SCosmPlanetPainter::StartResultMap()
	{
		if (!Doc.Source.IsValid() || SelectedCandidate == INDEX_NONE)
		{
			return;
		}
		bResultStale = false;
		auto Job = MakeShared<FGeneratedMapJob>();
		Job->Prepare(Doc.Source.Get(), Doc.Draft, Target.Width, Target.Height, SelectedCandidate);
		Job->Revision = RecipeRevision;
		MapJob = Job;
		Job->Future = Async(EAsyncExecution::ThreadPool, [Job]() { Job->Generate(); });
	}

	void SCosmPlanetPainter::SavePreset()
	{
		if (SelectedCandidate == INDEX_NONE || !Doc.Source.IsValid())
		{
			Notice = TEXT("Fit and select a candidate first");
			return;
		}
		const FString File = PresetName.TrimStartAndEnd();
		if (File.IsEmpty() || File.Len() > 64 || File != FPaths::MakeValidFileName(File) || File.Contains(TEXT("..")))
		{
			Notice = TEXT("Use a short file name without a path");
			return;
		}
		const FString Path = FPaths::ProjectSavedDir() / TEXT("PlanetLab/Presets") / (File + TEXT(".json"));
		Notice = Doc.SavePreset(Path)
			? TEXT("Saved to PlanetLab/Presets/") + File + TEXT(".json  (load it in Planet Lab)")
			: TEXT("Cannot save preset");
		UE_LOG(LogTemp, Display, TEXT("PlanetPainter: save preset %s ok=%d"), *File, Notice.StartsWith(TEXT("Saved")) ? 1 : 0);
	}

	void SCosmPlanetPainter::PollJobs()
	{
		if (Search.IsValid())
		{
			if (Search->Future.IsReady())
			{
				Search->Future.Consume();
				TSharedPtr<FSearchJob> Done = Search;
				Search.Reset();
				const FCosmPainterFitResult& R = *Done->Result;
				if (R.bValid && !R.Candidates.IsEmpty())
				{
					FitBase = Done->Base;
					FitKind = Done->Kind;
					Candidates = R.Candidates;
					SelectedCandidate = INDEX_NONE;
					SelectedRelief = INDEX_NONE;
					ReliefCandidates.Reset();
					bResultMapReady = false;
					bResultStale = false;
					FitSummary = FString::Printf(TEXT("FITTED  %d candidates   %.1f s"), R.Evaluated, R.ElapsedMs / 1000.0);
					FitText = FitSummary;
					Notice.Empty();
					RefreshCandidateList();
					RefreshReliefList();
					SelectCandidate(0);
				}
				else
				{
					Candidates.Reset();
					SelectedCandidate = INDEX_NONE;
					FitText = TEXT("FIT FAILED");
					FitSummary.Empty();
					Notice = R.Error.IsEmpty() ? TEXT("No usable seed candidate") : R.Error;
					RefreshCandidateList();
					RefreshReliefList();
				}
				UpdateViewHint();
			}
			else
			{
				const int32 Done = Search->Progress->Done.load();
				const int32 Total = FMath::Max(1, Search->Progress->Total.load());
				FitText = FString::Printf(TEXT("FITTING  %d / %d"), Done, Total);
			}
		}

		if (ReliefSearch.IsValid())
		{
			if (ReliefSearch->Future.IsReady())
			{
				ReliefSearch->Future.Consume();
				TSharedPtr<FReliefSearchJob> Done = ReliefSearch;
				ReliefSearch.Reset();
				if (Done->BaseIndex == SelectedCandidate && Done->Kind == FitKind
					&& Candidates.IsValidIndex(SelectedCandidate))
				{
					const FCosmPainterReliefResult& RR = *Done->Result;
					if (RR.bValid && !RR.Candidates.IsEmpty())
					{
						ReliefCandidates = RR.Candidates;
						SelectedRelief = INDEX_NONE;
						RefreshReliefList();
						SelectRelief(0);
						FitText = FString::Printf(TEXT("%s  + %d relief  %.2f s"), *FitSummary, RR.Evaluated, RR.ElapsedMs / 1000.0);
					}
					else
					{
						ReliefCandidates.Reset();
						SelectedRelief = INDEX_NONE;
						RefreshReliefList();
						if (!RR.Error.IsEmpty()) { Notice = RR.Error; }
						UpdateResultText();
						bResultStale = true;
						FitText = FitSummary;
					}
				}
				UpdateViewHint();
			}
			else
			{
				const int32 Done = ReliefSearch->Progress->Done.load();
				const int32 Total = FMath::Max(1, ReliefSearch->Progress->Total.load());
				FitText = FString::Printf(TEXT("FITTING RELIEF  %d / %d"), Done, Total);
			}
		}

		if (MapJob.IsValid() && MapJob->Future.IsReady())
		{
			MapJob->Future.Consume();
			TSharedPtr<FGeneratedMapJob> Done = MapJob;
			MapJob.Reset();
			if (Done->Revision == RecipeRevision && SelectedCandidate >= 0
				&& Done->Pixels.Num() == Target.Width * Target.Height)
			{
				ResultPixels = MoveTemp(Done->Pixels);
				WriteMapPixels(ResultTexture.Get(), ResultPixels, Target.Width, Target.Height);
				bResultMapReady = true;
				if (Candidates.IsValidIndex(SelectedCandidate))
				{
					bResultView = true;
					if (Canvas.IsValid()) { Canvas->SetTexture(ResultTexture.Get()); }
					UpdateViewHint();
				}
			}
		}
		if (!Search.IsValid() && !ReliefSearch.IsValid() && bResultStale
			&& SelectedCandidate >= 0 && !MapJob.IsValid())
		{
			StartResultMap();
		}
	}

	void SCosmPlanetPainter::Screenshot(const FString& Suffix)
	{
		const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots/PlanetLab"));
		IFileManager::Get().MakeDirectory(*Dir, true);
		FScreenshotRequest::RequestScreenshot(Dir / (Doc.Body.ToString() + TEXT("-") + Suffix + TEXT(".png")), true, false);
	}

	void SCosmPlanetPainter::RunSmoke(double Now)
	{
		if (SmokeStep == 0)
		{
			if (SmokeImportPath.IsEmpty())
			{
				Target.Clear();
				// Smoke target: secondary class fills the world, two primary blobs,
				// plus relief marks inside the first blob / highland.
				for (uint8& L : Target.Labels) { L = 2; }
				Target.Paint(FRotator(8.0, -24.0, 0.0).Vector(), 36.0, 1);
				Target.Paint(FRotator(-24.0, 118.0, 0.0).Vector(), 24.0, 1);
				if (Mode == FKind::Moon)
				{
					Target.Paint(FRotator(42.0, 60.0, 0.0).Vector(), 14.0, 3);
					Target.Paint(FRotator(-42.0, -80.0, 0.0).Vector(), 10.0, 3);
				}
				else
				{
					Target.Paint(FRotator(10.0, -18.0, 0.0).Vector(), 13.0, 3);
					Target.Paint(FRotator(-22.0, 120.0, 0.0).Vector(), 8.0, 3);
				}
			}
			else if (!bSmokeImported)
			{
				UE_LOG(LogTemp, Error, TEXT("PlanetPainter: smoke import target missing: %s"), *SmokeImportPath);
				SmokeStep = 99;
				FPlatformMisc::RequestExitWithStatus(false, 1);
				return;
			}
			CandidateCount = SmokeCandidates;
			RefreshTarget();
			ShowTargetView();
			StartFit();
			SmokeStep = 1;
			SmokeAt = Now + 0.5;
			return;
		}
		if (SmokeStep == 1)
		{
			if (Search.IsValid() || ReliefSearch.IsValid())
			{
				return;
			}
			if (Candidates.IsEmpty())
			{
				UE_LOG(LogTemp, Error, TEXT("PlanetPainter: smoke fit failed: %s"), *Notice);
				FPlatformMisc::RequestExitWithStatus(false, 1);
				SmokeStep = 99;
				return;
			}
			if (ReliefCandidates.IsEmpty())
			{
				UE_LOG(LogTemp, Error, TEXT("PlanetPainter: smoke relief fit failed: %s"), *Notice);
				FPlatformMisc::RequestExitWithStatus(false, 1);
				SmokeStep = 99;
				return;
			}
			if (!bResultMapReady || MapJob.IsValid())
			{
				return;
			}
			UE_LOG(LogTemp, Display,
				TEXT("PlanetPainter: smoke fit ok base=%.4f relief=%.4f candidates=%d reliefCandidates=%d seed1=%d seed2=%d relief1=%d relief2=%d"),
				Candidates[0].Score, ReliefCandidates[0].Score, Candidates.Num(), ReliefCandidates.Num(),
				Candidates[0].LandSeed, Candidates[0].CoastSeed,
				ReliefCandidates[0].RangeSeed, ReliefCandidates[0].HillSeed);
			SmokeStep = 2;
			SmokeAt = Now + 0.8;
			return;
		}
		if (SmokeStep == 2)
		{
			PresetName = TEXT("PainterSmoke");
			SavePreset();
			Screenshot(TEXT("painter-smoke"));
			SmokeStep = 3;
			SmokeAt = Now + 1.2;
			return;
		}
		if (SmokeStep == 3)
		{
			UE_LOG(LogTemp, Display, TEXT("PlanetPainter: smoke finished"));
			SmokeStep = 4;
			FPlatformMisc::RequestExit(false);
		}
	}

	void SCosmPlanetPainter::Tick(const FGeometry& Geometry, double Time, float Delta)
	{
		SCompoundWidget::Tick(Geometry, Time, Delta);
		if (!Doc.Source.IsValid())
		{
			return;
		}
		PollJobs();
		if (bTargetDirty && !bResultView)
		{
			bTargetDirty = false;
			RefreshTarget();
		}
		if (bSmoke && SmokeStep < 4 && FPlatformTime::Seconds() > SmokeAt)
		{
			RunSmoke(FPlatformTime::Seconds());
		}
	}

	FReply SCosmPlanetPainter::OnKeyDown(const FGeometry&, const FKeyEvent& E)
	{
		if (!Doc.Source.IsValid())
		{
			return FReply::Unhandled();
		}
		if (E.IsControlDown() && E.GetKey() == EKeys::Z)
		{
			Undo();
			return FReply::Handled();
		}
		if (E.IsControlDown() && E.GetKey() == EKeys::S)
		{
			SavePreset();
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	void Start(UWorld& World, const FString& Path)
	{
		auto* Player = World.GetFirstPlayerController();
		auto* View = World.GetGameViewport();
		if (!Player || !View)
		{
			return;
		}
		Player->bShowMouseCursor = true;
		auto Tool = SNew(SCosmPlanetPainter, Player, Path);
		View->AddViewportWidgetContent(Tool, 150);
		FInputModeUIOnly Input;
		Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Input.SetWidgetToFocus(Tool);
		Player->SetInputMode(Input);
	}
}
#endif
