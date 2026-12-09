#include "CosmColonyScreen.h"

#include "CosmColonyState.h"
#include "CosmColonySubsystem.h"
#include "CosmColonyViewPawn.h"
#include "CosmBuildManager.h"
#include "CosmConstructionSite.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOrbitalTypes.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmTileRuleset.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "CosmPlayerController.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	const FLinearColor ColonyPanelBg(0.012f, 0.024f, 0.042f, 0.94f);
	const FLinearColor ColonyHeaderBg(0.008f, 0.016f, 0.028f, 0.96f);
	const FLinearColor ColonyTextMain(0.84f, 0.92f, 1.0f, 1.0f);
	const FLinearColor ColonyTextDim(0.55f, 0.70f, 0.84f, 1.0f);
	const FLinearColor ColonyAccentCyan(0.20f, 0.86f, 1.0f, 1.0f);
	const FLinearColor ColonyAccentOrange(1.0f, 0.60f, 0.22f, 1.0f);

	FString TerrainLabel(ECosmTileTerrain Terrain)
	{
		switch (Terrain)
		{
		case ECosmTileTerrain::Ocean: return TEXT("Ocean");
		case ECosmTileTerrain::Coast: return TEXT("Coast");
		case ECosmTileTerrain::Ice: return TEXT("Ice");
		default: return TEXT("Land");
		}
	}
}

void SCosmColonyScreen::Construct(const FArguments& InArgs)
{
	Controller = InArgs._Controller;

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
	const FSlateFontInfo TitleFont = FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 13);
	const FSlateFontInfo SectionFont = FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9);
	const FSlateFontInfo BodyFont = FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9);

	auto ButtonLabel = [BodyFont](const TCHAR* Text)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(Text))
			.Font(BodyFont)
			.ColorAndOpacity(FSlateColor(FLinearColor(0.82f, 0.93f, 1.0f, 1.0f)));
	};

	// Build the planet switcher once. Labels are dynamic so district counts and
	// the current-body highlight stay live without rebuilding the widget tree.
	TSharedPtr<SVerticalBox> PlanetList = SNew(SVerticalBox);
	if (const ACosmPlayerController* PC = Controller.Get())
	{
		if (UWorld* World = PC->GetWorld())
		{
			if (UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>())
			{
				TArray<FCosmBodyInfo> Bodies;
				Orbit->GetAllBodies(Bodies);
				Bodies.Sort([](const FCosmBodyInfo& A, const FCosmBodyInfo& B)
				{
					return A.Name.ToString() < B.Name.ToString();
				});
				for (const FCosmBodyInfo& Body : Bodies)
				{
					const ACosmPlanetActor* Candidate =
						UCosmPlanetSceneSubsystem::FindPlanet(World, Body.Handle);
					const UPlanetDefinition* Definition = Candidate
						? Candidate->GetPlanetDefinition() : nullptr;
					if (!Definition || !Definition->bColonizable)
					{
						continue;
					}
					PlanetChoices.Add(Body);
					PlanetList->AddSlot()
					.AutoHeight()
					.Padding(0.0f, 1.0f)
					[
						SNew(SBox)
						.HeightOverride(22.0f)
						[
							SNew(SButton)
							.OnClicked_Lambda([this, Handle = Body.Handle]()
							{
								OnSelectPlanet(Handle);
								return FReply::Handled();
							})
							[
								SNew(STextBlock)
								.Font(BodyFont)
								.Text_Lambda([this, Body]()
								{
									return FText::FromString(PlanetButtonLabel(Body));
								})
								.ColorAndOpacity_Lambda([this, Handle = Body.Handle]()
								{
									const ACosmColonyViewPawn* View = GetViewPawn();
									const bool bCurrent =
										View && View->GetBodyHandle().Handle == Handle.Handle;
									return FSlateColor(bCurrent ? ColonyAccentCyan : ColonyTextMain);
								})
							]
						]
					];
				}
			}
		}
	}

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(18.0f, 10.0f, 18.0f, 0.0f)
		[
			SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(ColonyHeaderBg)
			.Padding(12.0f, 8.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("COLONY VIEW")))
					.Font(TitleFont)
					.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.Padding(14.0f, 0.0f, 0.0f, 0.0f)
				[
					SAssignNew(PlanetText, STextBlock)
					.Font(BodyFont)
					.ColorAndOpacity(FSlateColor(ColonyTextDim))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.OnClicked_Lambda([this]()
					{
						OnClose();
						return FReply::Handled();
					})
					[ ButtonLabel(TEXT("BACK / CLOSE  [Q]")) ]
				]
			]
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(18.0f, 68.0f, 0.0f, 18.0f)
		[
			SNew(SBox)
			.WidthOverride(238.0f)
			[
				SNew(SBorder)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(ColonyPanelBg)
				.Padding(10.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBox)
						.HeightOverride(14.0f)
						[
							SNew(STextBlock)
							.Text(FText::FromString(TEXT("PLANETS")))
							.Font(SectionFont)
							.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f, 0.0f, 6.0f)
					[
						SNew(SBox)
						.HeightOverride(28.0f)
						[
							SNew(STextBlock)
							.Text(FText::FromString(TEXT("Click a planet to switch the view")))
							.Font(BodyFont)
							.ColorAndOpacity(FSlateColor(ColonyTextDim))
							.AutoWrapText(true)
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						PlanetList.ToSharedRef()
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 10.0f, 0.0f, 4.0f)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("LOOK BUTTON")))
						.Font(SectionFont)
						.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						[
							SNew(SButton)
							.ButtonColorAndOpacity_Lambda([this]()
							{
								const ACosmPlayerController* PC = Controller.Get();
								return FSlateColor(PC && PC->IsLeftMouseLook()
									? FLinearColor(0.08f, 0.45f, 0.78f, 1.0f)
									: FLinearColor(0.06f, 0.14f, 0.23f, 0.95f));
							})
							.OnClicked_Lambda([this]()
							{
								if (ACosmPlayerController* PC = Controller.Get())
								{
									PC->CosmLookButton(1);
								}
								return FReply::Handled();
							})
							[ ButtonLabel(TEXT("LOOK LMB")) ]
						]
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.Padding(6.0f, 0.0f, 0.0f, 0.0f)
						[
							SNew(SButton)
							.ButtonColorAndOpacity_Lambda([this]()
							{
								const ACosmPlayerController* PC = Controller.Get();
								return FSlateColor(PC && !PC->IsLeftMouseLook()
									? FLinearColor(0.08f, 0.45f, 0.78f, 1.0f)
									: FLinearColor(0.06f, 0.14f, 0.23f, 0.95f));
							})
							.OnClicked_Lambda([this]()
							{
								if (ACosmPlayerController* PC = Controller.Get())
								{
									PC->CosmLookButton(0);
								}
								return FReply::Handled();
							})
							[ ButtonLabel(TEXT("LOOK RMB")) ]
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 12.0f, 0.0f, 4.0f)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("BUILDING MARKERS")))
						.Font(SectionFont)
						.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT(
							"white command 路 orange mine\n"
							"magenta research 路 yellow production\n"
							"cyan transport 路 green launch\n"
							"blue hangar 路 red radar")))
						.Font(BodyFont)
						.ColorAndOpacity(FSlateColor(ColonyTextDim))
						.AutoWrapText(true)
					]
				]
			]
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Fill)
		.Padding(0.0f, 68.0f, 18.0f, 18.0f)
		[
			SNew(SBox)
			.WidthOverride(370.0f)
			[
				SNew(SBorder)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(ColonyPanelBg)
				.Padding(12.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						SAssignNew(AimButton, SButton)
						.IsEnabled_Lambda([this]()
						{
							const ACosmColonyViewPawn* View = GetViewPawn();
							return View && View->HasSelectedColony();
						})
						.OnClicked_Lambda([this]()
						{
							OnFocusSelectedColony();
							return FReply::Handled();
						})
						[ ButtonLabel(TEXT("AIM AT COLONY")) ]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						SAssignNew(BackButton, SButton)
						.IsEnabled_Lambda([this]()
						{
							const ACosmColonyViewPawn* View = GetViewPawn();
							return View && View->IsDistrictFocus();
						})
						.OnClicked_Lambda([this]()
						{
							OnPlanetView();
							return FReply::Handled();
						})
						[ ButtonLabel(TEXT("BACK TO TILES")) ]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						MakeBuildingCatalog()
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("DISTRICT")))
						.Font(SectionFont)
						.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 8.0f)
					[
						SAssignNew(TileText, STextBlock)
						.Font(BodyFont)
						.ColorAndOpacity(FSlateColor(ColonyTextMain))
						.AutoWrapText(true)
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("COLONY")))
						.Font(SectionFont)
						.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 8.0f)
					[
						SAssignNew(ColonyText, STextBlock)
						.Font(BodyFont)
						.ColorAndOpacity(FSlateColor(ColonyTextMain))
						.AutoWrapText(true)
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("ROUTE")))
						.Font(SectionFont)
						.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 8.0f)
					[
						SAssignNew(RouteText, STextBlock)
						.Font(BodyFont)
						.ColorAndOpacity(FSlateColor(ColonyTextMain))
						.AutoWrapText(true)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							SNew(SButton)
							.OnClicked_Lambda([this]()
							{
								OnClaim();
								return FReply::Handled();
							})
							[ ButtonLabel(TEXT("CLAIM TILE")) ]
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(6.0f, 0.0f, 0.0f, 0.0f)
						[
							SNew(SButton)
							.OnClicked_Lambda([this]()
							{
								OnRouteToggle();
								return FReply::Handled();
							})
							[ ButtonLabel(TEXT("ROUTE MODE")) ]
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 6.0f, 0.0f, 0.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							SNew(SButton)
							.OnClicked_Lambda([this]()
							{
								OnRouteConfirm();
								return FReply::Handled();
							})
							[ ButtonLabel(TEXT("CONFIRM ROUTE")) ]
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(6.0f, 0.0f, 0.0f, 0.0f)
						[
							SNew(SButton)
							.OnClicked_Lambda([this]()
							{
								OnRouteClear();
								return FReply::Handled();
							})
							[ ButtonLabel(TEXT("CLEAR")) ]
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 0.0f)
					[
						SAssignNew(StatusText, STextBlock)
						.Font(BodyFont)
						.ColorAndOpacity(FSlateColor(ColonyAccentOrange))
						.AutoWrapText(true)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 12.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(FText::FromString(
							TEXT("LMB select / route  路  drag orbit  路  wheel zoom\n")
							TEXT("Route: click claimed start, then adjacent districts\n")
							TEXT("Q back / close  路  Esc close")))
						.Font(BodyFont)
						.ColorAndOpacity(FSlateColor(ColonyTextDim))
						.AutoWrapText(true)
					]
				]
			]
		]
	];

	SetVisibility(EVisibility::SelfHitTestInvisible);
	RefreshPanel();
}

ACosmColonyViewPawn* SCosmColonyScreen::GetViewPawn() const
{
	const ACosmPlayerController* PC = Controller.Get();
	return PC ? PC->GetColonyViewPawn() : nullptr;
}

void SCosmColonyScreen::Tick(
	const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	(void)AllottedGeometry;
	(void)InDeltaTime;
	RefreshPanel();
}

FReply SCosmColonyScreen::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	(void)Geometry;
	if (Event.GetKey() == EKeys::Q)
	{
		// Q backs out of a district close-up first, then closes the screen.
		if (ACosmColonyViewPawn* View = GetViewPawn())
		{
			if (View->IsDistrictFocus())
			{
				View->FocusPlanetOverview();
				return FReply::Handled();
			}
		}
		OnClose();
		return FReply::Handled();
	}
	if (Event.GetKey() == EKeys::Escape)
	{
		if (ACosmColonyViewPawn* View = GetViewPawn())
		{
			if (View->IsPlacingBuilding())
			{
				View->CancelBuildingPlacement();
				return FReply::Handled();
			}
		}
		OnClose();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SCosmColonyScreen::RefreshPanel()
{
	ACosmColonyViewPawn* View = GetViewPawn();
	if (!View)
	{
		return;
	}
	ACosmPlanetActor* Planet = View->GetPlanet();
	UCosmColonySubsystem* Colony = View->GetColony();
	if (!Planet || !Colony)
	{
		return;
	}

	if (PlanetText.IsValid())
	{
		const UPlanetDefinition* Definition = Planet->GetPlanetDefinition();
		PlanetText->SetText(FText::FromString(Definition
			? FString::Printf(TEXT("%s  路  %.0f km view"),
				*Definition->DisplayName.ToString(), View->GetDistanceM() / 1000.0)
			: TEXT("Unknown planet")));
	}

	FString TileDesc = TEXT("Click the planet to select a district.");
	FCosmTileAttributes Attributes;
	if (View->GetSelectedTile().IsValid()
		&& Colony->GetTileAttributes(Planet, View->GetSelectedTile().CellIndex, Attributes))
	{
		TileDesc = FString::Printf(
			TEXT("H%d  路  %s  路  %s\n")
			TEXT("Temp %.1f C   Moisture %.2f\n")
			TEXT("Buildable %.2f   Habitability %.2f\n")
			TEXT("Height %.0f m   Relief %.0f m"),
			Attributes.Id.CellIndex,
			*TerrainLabel(Attributes.Terrain),
			*Attributes.BiomeId.ToString(),
			Attributes.TempC, Attributes.Moisture,
			Attributes.BuildableFraction, Attributes.Habitability,
			Attributes.MeanHeightM, Attributes.ReliefM);
		if (Attributes.Deposits.IsEmpty())
		{
			TileDesc += TEXT("\nDeposits: none");
		}
		else
		{
			TileDesc += TEXT("\nDeposits:");
			for (const FCosmResourceDeposit& Deposit : Attributes.Deposits)
			{
				TileDesc += FString::Printf(TEXT("\n  %s  %.0f  (grade %.0f%%)"),
					*Deposit.ResourceId.ToString(), Deposit.ReserveUnits,
					Deposit.Grade * 100.0);
			}
		}

		if (const FCosmTileState* Tile = Colony->GetTileState(
			Planet, Attributes.Id.CellIndex))
		{
			TArray<FName> StockKeys;
			Tile->Inventory.GetKeys(StockKeys);
			StockKeys.Sort([](const FName& A, const FName& B)
			{
				return A.ToString() < B.ToString();
			});
			TileDesc += TEXT("\nStock:");
			if (StockKeys.IsEmpty())
			{
				TileDesc += TEXT(" empty");
			}
			else
			{
				for (FName Key : StockKeys)
				{
					const double Capacity = Colony->GetTileStorageCapacity(
						Planet, Attributes.Id.CellIndex, Key);
					TileDesc += FString::Printf(TEXT("\n  %s  %.0f / %.0f"),
						*Key.ToString(), Tile->Inventory.FindRef(Key), Capacity);
				}
			}

			if (const ACosmPlayerController* PC = Controller.Get())
			{
				if (const UWorld* World = PC->GetWorld())
				{
					if (const UCosmBuildManager* Build =
						World->GetSubsystem<UCosmBuildManager>())
					{
						TArray<FString> Names;
						for (const ACosmConstructionSite* Site : Build->GetPlacedBuildings())
						{
							if (IsValid(Site) && Site->BuildingDef
								&& Site->GetTileId() == Attributes.Id)
							{
								Names.Add(Site->BuildingDef->DisplayName.ToString());
							}
						}
						if (!Names.IsEmpty())
						{
							Names.Sort();
							TileDesc += TEXT("\nBuildings: ");
							TileDesc += FString::Join(Names, TEXT(", "));
						}
					}
				}
			}
		}
	}

	FString ColonyDesc = TEXT("No colony on this body.");
	if (const FCosmBodyColonyState* Body = Colony->FindBodyState(Colony->GetBodyName(Planet)))
	{
		const FCosmColonySummary Summary = Colony->GetBodySummary(Colony->GetBodyName(Planet));
		ColonyDesc = FString::Printf(
			TEXT("Colonies %d   Districts %d   Surveyed %d   Buildings %d"),
			Summary.ColonyCount, Summary.DistrictCount,
			Summary.SurveyedCount, Summary.BuildingCount);
		if (!Body->Colonies.IsEmpty())
		{
			const UCosmTileRuleset* Ruleset = Colony->GetRulesetForPlanet(Planet);
			const double Interval = Ruleset ? Ruleset->SurveyIntervalSec : 0.0;
			ColonyDesc += FString::Printf(
				TEXT("\nNext survey %.0f%%  路  %s"),
				Interval > 0.0
					? FMath::Clamp(
						Body->Colonies[0].SurveyProgressSec / Interval, 0.0, 1.0) * 100.0
					: 100.0,
				(Ruleset && Ruleset->bAutoSurveyAdjacent && Interval > 0.0)
					? TEXT("auto survey on") : TEXT("auto survey off"));
		}

		TArray<FName> StockKeys;
		Summary.Inventory.GetKeys(StockKeys);
		StockKeys.Sort([](const FName& A, const FName& B)
		{
			return A.ToString() < B.ToString();
		});
		if (!StockKeys.IsEmpty())
		{
			ColonyDesc += TEXT("\nNetwork stock:");
			for (FName Key : StockKeys)
			{
				ColonyDesc += FString::Printf(
					TEXT("  %s %.0f"), *Key.ToString(), Summary.Inventory.FindRef(Key));
			}
		}
		ColonyDesc += FString::Printf(
			TEXT("\nStarved %d   In transit %.0f"),
			Summary.StarvedBuildings, Summary.InTransitUnits);
		if (View->GetSelectedTile().IsValid())
		{
			if (const FCosmTileState* Tile = Colony->GetTileState(
				Planet, View->GetSelectedTile().CellIndex))
			{
				if (!Tile->ColonyId.IsNone())
				{
					ColonyDesc += FString::Printf(
						TEXT("\nSelected: %s"), *Tile->ColonyId.ToString());
				}
				else
				{
					ColonyDesc += Tile->bSurveyed
						? TEXT("\nSelected: surveyed wilderness")
						: TEXT("\nSelected: unsurveyed wilderness");
				}
			}
			else
			{
				ColonyDesc += TEXT("\nSelected: unsurveyed wilderness");
			}
		}
	}

	FString RouteDesc = View->IsRouteMode()
		? FString::Printf(TEXT("MODE ACTIVE  路  path %d"), View->GetRoutePath().Num())
		: TEXT("Idle  路  press ROUTE MODE to design");
	if (const FCosmBodyColonyState* Body = Colony->FindBodyState(Colony->GetBodyName(Planet)))
	{
		RouteDesc += FString::Printf(TEXT("\nRoutes on body: %d"), Body->Routes.Num());
		if (!Body->Routes.IsEmpty())
		{
			const FCosmRoute& Route = Body->Routes[0];
			RouteDesc += FString::Printf(
				TEXT("   cap %.0f/s   latency %.0fs"),
				Route.CapacityPerSec, Route.LatencySec);
		}
		if (!Body->Shipments.IsEmpty())
		{
			double InTransit = 0.0;
			for (const FCosmShipment& Shipment : Body->Shipments)
			{
				InTransit += Shipment.Amount;
			}
			RouteDesc += FString::Printf(TEXT("\nIn transit: %.0f"), InTransit);
		}
	}

	if (TileText.IsValid())
	{
		TileText->SetText(FText::FromString(TileDesc));
	}
	if (ColonyText.IsValid())
	{
		ColonyText->SetText(FText::FromString(ColonyDesc));
	}
	if (RouteText.IsValid())
	{
		RouteText->SetText(FText::FromString(RouteDesc));
	}
	if (StatusText.IsValid())
	{
		StatusText->SetText(FText::FromString(View->GetStatus()));
	}
}

FString SCosmColonyScreen::PlanetButtonLabel(const FCosmBodyInfo& Body) const
{
	FString Label = Body.Name.ToString();
	if (const ACosmPlayerController* PC = Controller.Get())
	{
		if (const UWorld* World = PC->GetWorld())
		{
			if (const UCosmColonySubsystem* Colony =
				World->GetSubsystem<UCosmColonySubsystem>())
			{
				const FCosmColonySummary Summary =
					Colony->GetBodySummary(FName(*Body.Name.ToString()));
				Label += Summary.HasColony()
					? FString::Printf(TEXT("   %dD / %dC"),
						Summary.DistrictCount, Summary.ColonyCount)
					: FString(TEXT("   -"));
			}
		}
	}
	return Label;
}

bool SCosmColonyScreen::TrySelectPlanetAtScreen(const FVector2D& ScreenPos)
{
	// Keep in sync with the left panel layout above: panel top 68, padding 10,
	// title 14, hint block 36 => list starts at 128; each row is 24 px.
	constexpr double ListLeft = 18.0;
	constexpr double ListRight = 256.0;
	constexpr double ListTop = 128.0;
	constexpr double RowHeight = 24.0;
	if (ScreenPos.X < ListLeft || ScreenPos.X > ListRight || ScreenPos.Y < ListTop)
	{
		return false;
	}
	const int32 Index = FMath::FloorToInt((ScreenPos.Y - ListTop) / RowHeight);
	if (!PlanetChoices.IsValidIndex(Index))
	{
		return false;
	}
	OnSelectPlanet(PlanetChoices[Index].Handle);
	return true;
}

void SCosmColonyScreen::OnSelectPlanet(FCosmBodyHandle Body)
{
	ACosmPlayerController* PC = Controller.Get();
	UE_LOG(LogTemp, Verbose, TEXT("CosmColonyScreen: select planet handle=%d"), Body.Handle);
	if (!PC)
	{
		return;
	}
	if (!PC->SwitchColonyPlanet(Body))
	{
		UE_LOG(LogTemp, Verbose, TEXT("CosmColonyScreen: switch failed handle=%d"), Body.Handle);
		if (ACosmColonyViewPawn* View = GetViewPawn())
		{
			View->SetStatus(TEXT("Could not switch to that planet"));
		}
	}
}

void SCosmColonyScreen::OnClaim()
{
	ACosmColonyViewPawn* View = GetViewPawn();
	if (!View || !View->GetPlanet() || !View->GetColony())
	{
		return;
	}
	const FCosmTileId Tile = View->GetSelectedTile();
	if (!Tile.IsValid())
	{
		View->SetStatus(TEXT("Select a district first"));
		return;
	}
	ACosmPlanetActor* Planet = View->GetPlanet();
	UCosmColonySubsystem* Colony = View->GetColony();
	FCosmBodyColonyState* Body = Colony->FindBodyState(Colony->GetBodyName(Planet));
	if (!Body || Body->Colonies.IsEmpty())
	{
		View->SetStatus(TEXT("No colony on this body"));
		return;
	}
	for (const FCosmColony& Candidate : Body->Colonies)
	{
		FString Error;
		if (Colony->ClaimTile(Planet, Tile.CellIndex, Candidate.ColonyId, Error))
		{
			View->SetStatus(FString::Printf(
				TEXT("Claimed H%d for %s"), Tile.CellIndex, *Candidate.ColonyId.ToString()));
			View->RebuildOverlay();
			return;
		}
	}
	View->SetStatus(TEXT("No adjacent colony can claim this district"));
}

void SCosmColonyScreen::OnRouteToggle()
{
	if (ACosmColonyViewPawn* View = GetViewPawn())
	{
		View->SetRouteMode(!View->IsRouteMode());
	}
}

void SCosmColonyScreen::OnRouteConfirm()
{
	if (ACosmColonyViewPawn* View = GetViewPawn())
	{
		FString Error;
		if (!View->ConfirmRoute(Error))
		{
			View->SetStatus(Error);
		}
	}
}

void SCosmColonyScreen::OnRouteClear()
{
	if (ACosmColonyViewPawn* View = GetViewPawn())
	{
		View->ClearRoutePath();
	}
}

void SCosmColonyScreen::OnFocusSelectedColony()
{
	if (ACosmColonyViewPawn* View = GetViewPawn())
	{
		const bool bFocused = View->FocusSelectedColony();
		UE_LOG(LogTemp, Display, TEXT("CosmColonyScreen: aim-at-colony clicked -> %s"),
			bFocused ? TEXT("ok") : TEXT("failed"));
	}
	else
	{
		UE_LOG(LogTemp, Display, TEXT("CosmColonyScreen: aim-at-colony clicked with no view"));
	}
}

void SCosmColonyScreen::OnPlanetView()
{
	if (ACosmColonyViewPawn* View = GetViewPawn())
	{
		View->FocusPlanetOverview();
		UE_LOG(LogTemp, Display, TEXT("CosmColonyScreen: planet overview requested"));
	}
}

void SCosmColonyScreen::OnBeginBuildingPlacement(FName BuildingId)
{
	ACosmColonyViewPawn* View = GetViewPawn();
	if (!View)
	{
		return;
	}
	if (!View->BeginBuildingPlacement(BuildingId))
	{
		UE_LOG(LogTemp, Display,
			TEXT("CosmColonyScreen: placement '%s' rejected"),
			*BuildingId.ToString());
	}
}

TSharedRef<SWidget> SCosmColonyScreen::MakeBuildingCatalog()
{
	struct FEntry
	{
		FName Id;
		const TCHAR* Label;
	};
	static const FEntry Entries[] =
	{
		{ TEXT("CommandCenter"), TEXT("CMD") },
		{ TEXT("Solar"), TEXT("SOLAR") },
		{ TEXT("WaterExtractor"), TEXT("WATER") },
		{ TEXT("MetalMine"), TEXT("MINE") },
		{ TEXT("ConcretePlant"), TEXT("CONCRETE") },
		{ TEXT("ResearchLab"), TEXT("LAB") },
		{ TEXT("ProductionZone"), TEXT("PRODUCTION") },
		{ TEXT("TransportLauncher"), TEXT("DEPOT") },
		{ TEXT("Hangar"), TEXT("HANGAR") },
		{ TEXT("LaunchPad"), TEXT("PAD") },
		{ TEXT("RadarStation"), TEXT("RADAR") }
	};

	TSharedRef<SUniformGridPanel> Grid =
		SNew(SUniformGridPanel).SlotPadding(FMargin(2.0f));
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Entries); ++Index)
	{
		const FName Id = Entries[Index].Id;
		TSharedPtr<SButton> Button;
		Grid->AddSlot(Index % 3, Index / 3)
		[
			SAssignNew(Button, SButton)
			.IsEnabled_Lambda([this]()
			{
				const ACosmColonyViewPawn* View = GetViewPawn();
				return View && View->IsDistrictFocus()
					&& !View->IsPlacingBuilding();
			})
			.OnClicked_Lambda([this, Id]()
			{
				OnBeginBuildingPlacement(Id);
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(FText::FromString(Entries[Index].Label))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 7))
				.ColorAndOpacity(FSlateColor(ColonyTextMain))
			]
		];
		BuildingButtons.Add(Id, Button);
	}

	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
	Box->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT("BUILD 路 DISTRICT")))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
			.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
		];
	Box->AddSlot()
		.AutoHeight()
		[
			Grid
		];
	Box->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT(
				"AIM AT COLONY first 路 click ground to place 路 Esc cancel")))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 7))
			.ColorAndOpacity(FSlateColor(ColonyTextDim))
			.AutoWrapText(true)
		];
	return Box;
}

bool SCosmColonyScreen::TryHandlePanelClickAtScreen(const FVector2D& LocalMouse)
{
	const FVector2D Cursor = FSlateApplication::Get().GetCursorPos();
	auto Hit = [&Cursor, &LocalMouse](const TSharedPtr<SButton>& Button)
	{
		return Button.IsValid() && Button->IsEnabled()
			&& (Button->GetCachedGeometry().IsUnderLocation(Cursor)
				|| Button->GetCachedGeometry().IsUnderLocation(LocalMouse));
	};
	if (Hit(AimButton))
	{
		OnFocusSelectedColony();
		return true;
	}
	if (Hit(BackButton))
	{
		OnPlanetView();
		return true;
	}
	return TryBeginBuildingAtPanelPos(LocalMouse);
}

bool SCosmColonyScreen::TryBeginBuildingAtPanelPos(const FVector2D& ScreenPos)
{
	const FVector2D Cursor = FSlateApplication::Get().GetCursorPos();
	for (const TPair<FName, TSharedPtr<SButton>>& Pair : BuildingButtons)
	{
		if (!Pair.Value.IsValid() || !Pair.Value->IsEnabled())
		{
			continue;
		}
		const FGeometry& Geometry = Pair.Value->GetCachedGeometry();
		if (Geometry.IsUnderLocation(Cursor)
			|| Geometry.IsUnderLocation(ScreenPos))
		{
			OnBeginBuildingPlacement(Pair.Key);
			return true;
		}
	}
	UE_LOG(LogTemp, Verbose,
		TEXT("CosmColonyBuild: catalog miss at %.0f,%.0f / %.0f,%.0f (buttons=%d)"),
		Cursor.X, Cursor.Y, ScreenPos.X, ScreenPos.Y, BuildingButtons.Num());
	return false;
}

void SCosmColonyScreen::OnClose()
{
	if (ACosmPlayerController* PC = Controller.Get())
	{
		PC->CloseColonyScreen();
	}
}
