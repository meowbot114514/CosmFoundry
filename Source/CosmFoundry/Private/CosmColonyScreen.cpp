#include "CosmColonyScreen.h"

#include "CosmColonySubsystem.h"
#include "CosmCareerSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "CosmColonyViewPawn.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOrbitalTypes.h"
#include "CosmPlanetSceneSubsystem.h"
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
#include "Widgets/Layout/SScrollBox.h"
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

	const FCosmCareerState* GetProgramForDistrict(const ACosmColonyViewPawn* View)
	{
		const auto* Instance = View ? View->GetGameInstance() : nullptr;
		const auto* Program = Instance ? Instance->GetSubsystem<UCosmCareerSubsystem>() : nullptr;
		return Program && Program->IsEnabled() && View->GetColony() && View->GetPlanet()
			&& View->GetColony()->GetBodyName(View->GetPlanet()) == TEXT("Foundry-1") ? &Program->GetState() : nullptr;
	}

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

	const TCHAR* DelegationLabel(bool bVerified, bool bDelegated)
	{
		return !bVerified ? TEXT("LOCKED") : bDelegated ? TEXT("ON") : TEXT("OFF");
	}

	FString BlockReasonSuffix(ECosmBlockReason Reason)
	{
		return Reason == ECosmBlockReason::None ? FString() : FString::Printf(
			TEXT(" (%s)"), *StaticEnum<ECosmBlockReason>()
				->GetDisplayNameTextByValue(static_cast<int64>(Reason)).ToString());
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

	auto GovernanceButton = [this](const TSharedRef<SWidget>& Label, auto Action)
	{
		return SNew(SButton)
			.IsEnabled_Lambda([this]() { return !CachedView.SelectedColonyId.IsNone(); })
			.OnClicked_Lambda([Action]()
			{
				Action();
				return FReply::Handled();
			})
			[Label];
	};
	auto DelegationButton = [this, &GovernanceButton, BodyFont](
		TSharedPtr<STextBlock>& Label, ECosmDelegationDomain Domain, bool FCosmColonyDashboardView::* Delegated)
	{
		return GovernanceButton(
			(SAssignNew(Label, STextBlock).Font(BodyFont).ColorAndOpacity(FSlateColor(ColonyTextMain))),
			[this, Domain, Delegated]() { OnToggleDelegation(Domain, Delegated); });
	};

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
					TSharedPtr<STextBlock>& PlanetLabel = PlanetLabels.AddDefaulted_GetRef();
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
								SAssignNew(PlanetLabel, STextBlock)
								.Font(BodyFont)
								.Text(FText::FromName(Body.Name))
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
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SButton)
						.Visibility_Lambda([this]()
						{
							const auto* State = GetProgramForDistrict(GetViewPawn());
							return State && State->Survey.Received() ? EVisibility::Visible : EVisibility::Collapsed;
						})
						.OnClicked_Lambda([this]()
						{
							auto* View = GetViewPawn();
							const auto* State = GetProgramForDistrict(View);
							if (State && State->Survey.Received())
							{
								View->SetSelectedTile(State->Survey.District);
								View->SetViewDirection(State->Survey.SiteDir);
								const FRotator Site = State->Survey.SiteDir.Rotation();
								View->SetStatus(FString::Printf(TEXT("Survey H%d   %.4f N   %.4f E"),
									State->Survey.District.CellIndex, Site.Pitch, Site.Yaw));
								RefreshPanel();
							}
							return FReply::Handled();
						})
						[ ButtonLabel(TEXT("LOCATE SURVEY SITE")) ]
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
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							GovernanceButton(ButtonLabel(TEXT("CYCLE DESIGNATION")),
								[this]() { OnCycleDesignation(); })
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(6.0f, 0.0f, 0.0f, 0.0f)
						[
							GovernanceButton(ButtonLabel(TEXT("CYCLE SPEC")),
								[this]() { OnCycleSpecialization(); })
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							DelegationButton(AutoBuildText, ECosmDelegationDomain::Construction,
								&FCosmColonyDashboardView::bConstructionDelegated)
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(6.0f, 0.0f, 0.0f, 0.0f)
						[
							DelegationButton(AutoJobsText, ECosmDelegationDomain::Jobs,
								&FCosmColonyDashboardView::bJobsDelegated)
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(6.0f, 0.0f, 0.0f, 0.0f)
						[
							DelegationButton(AutoFreightText, ECosmDelegationDomain::Freight,
								&FCosmColonyDashboardView::bFreightDelegated)
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							GovernanceButton(ButtonLabel(TEXT("CYCLE METHOD")), [this]() { OnCycleMethod(); })
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(6.0f, 0.0f, 0.0f, 0.0f)
						[
							GovernanceButton(ButtonLabel(TEXT("LOCK JOBS")), [this]() { OnToggleJobLock(); })
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							GovernanceButton(ButtonLabel(TEXT("NEW FREIGHT")), [this]() { OnCreateFreightLane(); })
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(6.0f, 0.0f, 0.0f, 0.0f)
						[
							GovernanceButton(ButtonLabel(TEXT("SEND FREIGHT")), [this]() { OnDispatchFreight(); })
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(6.0f, 0.0f, 0.0f, 0.0f)
						[
							GovernanceButton(ButtonLabel(TEXT("AUTO LANE")), [this]() { OnToggleFreightLaneAuto(); })
						]
					]
					+ SVerticalBox::Slot().FillHeight(1.0f).Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							SNew(STextBlock)
							.Text(FText::FromString(TEXT("COLONY")))
							.Font(SectionFont)
							.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
						]
						+ SScrollBox::Slot().Padding(0.0f, 4.0f, 0.0f, 8.0f)
						[
							SAssignNew(ColonyText, STextBlock)
							.Font(BodyFont)
							.ColorAndOpacity(FSlateColor(ColonyTextMain))
							.AutoWrapText(true)
						]
						+ SScrollBox::Slot()
						[
							SNew(STextBlock)
							.Text(FText::FromString(TEXT("DISTRICT")))
							.Font(SectionFont)
							.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
						]
						+ SScrollBox::Slot().Padding(0.0f, 4.0f, 0.0f, 8.0f)
						[
							SAssignNew(TileText, STextBlock)
							.Font(BodyFont)
							.ColorAndOpacity(FSlateColor(ColonyTextMain))
							.AutoWrapText(true)
						]
						+ SScrollBox::Slot()
						[
							SNew(STextBlock)
							.Text(FText::FromString(TEXT("ROUTE")))
							.Font(SectionFont)
							.ColorAndOpacity(FSlateColor(ColonyAccentCyan))
						]
						+ SScrollBox::Slot().Padding(0.0f, 4.0f, 0.0f, 0.0f)
						[
							SAssignNew(RouteText, STextBlock)
							.Font(BodyFont)
							.ColorAndOpacity(FSlateColor(ColonyTextMain))
							.AutoWrapText(true)
						]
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
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	const ACosmColonyViewPawn* View = GetViewPawn();
	const UCosmColonySubsystem* Colony = View ? View->GetColony() : nullptr;
	if (View && Colony && (Colony->GetStateRevision() != LastObservedRevision
		|| View->GetPlanet() != LastObservedPlanet.Get()
		|| View->GetSelectedTile() != LastObservedTile
		|| View->GetDistanceM() != LastObservedDistanceM
		|| View->IsRouteMode() != LastRouteMode
		|| View->GetRoutePath().Num() != LastRoutePathCount
		|| View->GetStatus() != LastStatusText
		|| View->IsDistrictFocus() != LastDistrictFocus))
	{
		RefreshPanel();
	}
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
	const ACosmColonyViewPawn* View = GetViewPawn();
	ACosmPlanetActor* Planet = View ? View->GetPlanet() : nullptr;
	UCosmColonySubsystem* Colony = View ? View->GetColony() : nullptr;
	if (!Planet || !Colony)
	{
		return;
	}

	const uint64 Revision = Colony->GetStateRevision();
	const FName BodyName = Colony->GetBodyName(Planet);
	const FCosmTileId Tile = View->GetSelectedTile();
	const double DistanceM = View->GetDistanceM();
	const bool bDistrictFocus = View->IsDistrictFocus();
	const bool bRouteMode = View->IsRouteMode();
	const int32 RoutePathCount = View->GetRoutePath().Num();
	const bool bBodyChanged = Planet != LastObservedPlanet.Get() || BodyName != LastObservedBodyName;
	const bool bRevisionChanged = Revision != LastObservedRevision;
	const bool bDashboardChanged = bRevisionChanged || bBodyChanged || Tile != LastObservedTile;
	const bool bRouteChanged = bRouteMode != LastRouteMode || RoutePathCount != LastRoutePathCount;

	if (bBodyChanged || DistanceM != LastObservedDistanceM || bDistrictFocus != LastDistrictFocus)
	{
		const UPlanetDefinition* Definition = Planet->GetPlanetDefinition();
		PlanetText->SetText(FText::FromString(Definition
			? FString::Printf(TEXT("%s  ·  %.0f km view"),
				*Definition->DisplayName.ToString(), DistanceM / 1000.0)
			: TEXT("Unknown planet")));
	}
	if (View->GetStatus() != LastStatusText)
	{
		LastStatusText = View->GetStatus();
		StatusText->SetText(FText::FromString(LastStatusText));
	}

	LastObservedRevision = Revision;
	LastObservedPlanet = Planet;
	LastObservedBodyName = BodyName;
	LastObservedTile = Tile;
	LastObservedDistanceM = DistanceM;
	LastDistrictFocus = bDistrictFocus;
	LastRouteMode = bRouteMode;
	LastRoutePathCount = RoutePathCount;

	if (bDashboardChanged)
	{
		Colony->GetColonyDashboardView(Planet, Tile.CellIndex, CachedView);
		RefreshDashboardText(*Colony, *Planet);
	}
	if (bDashboardChanged || bRouteChanged)
	{
		RefreshRouteText(*Colony);
	}
	if (bRevisionChanged || bBodyChanged)
	{
		for (int32 Index = 0; Index < PlanetChoices.Num(); ++Index)
		{
			const FName Name = PlanetChoices[Index].Name;
			FString Label = Name.ToString();
			if (Name == CachedView.BodyName)
			{
				Label += CachedView.ColonyCount > 0
					? FString::Printf(TEXT("   %dD / %dC"), CachedView.DistrictCount, CachedView.ColonyCount)
					: TEXT("   -");
			}
			else
			{
				const FCosmColonySummary Summary = Colony->GetBodySummary(Name);
				Label += Summary.HasColony()
					? FString::Printf(TEXT("   %dD / %dC"), Summary.DistrictCount, Summary.ColonyCount)
					: TEXT("   -");
			}
			PlanetLabels[Index]->SetText(FText::FromString(Label));
		}
	}
}

void SCosmColonyScreen::RefreshDashboardText(UCosmColonySubsystem& Colony, const ACosmPlanetActor& Planet)
{
	const TCHAR* BuildState = DelegationLabel(CachedView.bConstructionVerified, CachedView.bConstructionDelegated);
	const TCHAR* JobsState = DelegationLabel(CachedView.bJobsVerified, CachedView.bJobsDelegated);
	const TCHAR* FreightState = DelegationLabel(CachedView.bFreightVerified, CachedView.bFreightDelegated);
	AutoBuildText->SetText(FText::FromString(FString::Printf(TEXT("AUTO BUILD [%s]"), BuildState)));
	AutoJobsText->SetText(FText::FromString(FString::Printf(TEXT("AUTO JOBS [%s]"), JobsState)));
	AutoFreightText->SetText(FText::FromString(FString::Printf(TEXT("AUTO FREIGHT [%s]"), FreightState)));

	FString ColonyDesc = FString::Printf(
		TEXT("Colonies %d   Districts %d   Surveyed %d   Buildings %d\n")
		TEXT("Starved %d   In transit %.0f"),
		CachedView.ColonyCount, CachedView.DistrictCount, CachedView.SurveyedCount,
		CachedView.BuildingCount, CachedView.StarvedBuildings, CachedView.TotalInTransitUnits);
	if (!CachedView.SelectedColonyId.IsNone())
	{
		int32 InTransit = CachedView.Population.InTransitPop;
		if (const auto* Program = GetProgramForDistrict(GetViewPawn());
			Program && CachedView.SelectedColonyId == Program->HomeColony)
		{
			for (const auto& Crew : Program->FlightCrew) { InTransit += Crew.Value; }
		}
		ColonyDesc += FString::Printf(
			TEXT("\n%s\nDesignation: %s\n")
			TEXT("Population %d res / %d emp / %d in transit   Housing %d\n")
			TEXT("Workers %d/%d   Free %d\n")
			TEXT("Auto build %s   Jobs %s   Freight %s"),
			*CachedView.SelectedColonyId.ToString(),
			*StaticEnum<ECosmColonyDesignation>()->GetDisplayNameTextByValue(
				static_cast<int64>(CachedView.Designation)).ToString(),
			CachedView.Population.ResidentPop, CachedView.Population.EmployablePop,
			InTransit, CachedView.HousingCapacity,
			CachedView.AssignedWorkers, CachedView.TotalJobSlots, CachedView.FreeWorkers,
			BuildState, JobsState, FreightState);
		if (!CachedView.NextDelegatedBuildId.IsNone() || CachedView.NextBuildBlockReason != ECosmBlockReason::None)
		{
			ColonyDesc += FString::Printf(TEXT("\nNext delegated build: %s%s"),
				CachedView.NextDelegatedBuildId.IsNone() ? TEXT("—") : *CachedView.NextDelegatedBuildId.ToString(),
				*BlockReasonSuffix(CachedView.NextBuildBlockReason));
		}
	}
	ColonyText->SetText(FText::FromString(ColonyDesc));

	FString TileDesc = TEXT("Click the planet to select a district.");
	FCosmTileAttributes Attributes;
	if (CachedView.SelectedTile.IsValid()
		&& Colony.GetTileAttributes(&Planet, CachedView.SelectedTile.CellIndex, Attributes))
	{
		TileDesc = FString::Printf(
			TEXT("H%d  ·  %s  ·  %s\n")
			TEXT("Temp %.1f C   Moisture %.2f\n")
			TEXT("Buildable %.2f   Habitability %.2f\n")
			TEXT("Height %.0f m   Relief %.0f m"),
			Attributes.Id.CellIndex,
			*TerrainLabel(Attributes.Terrain),
			*Attributes.BiomeId.ToString(),
			Attributes.TempC, Attributes.Moisture,
			Attributes.BuildableFraction, Attributes.Habitability,
			Attributes.MeanHeightM, Attributes.ReliefM);
		const auto* Instance = Planet.GetWorld()->GetGameInstance();
		const auto* Program = Instance ? Instance->GetSubsystem<UCosmCareerSubsystem>() : nullptr;
		if (Program && !Program->IsSurveyed(CachedView.BodyName, Attributes.Id))
		{
			TileDesc += TEXT("\nDeposits: orbital survey required");
		}
		else if (Attributes.Deposits.IsEmpty())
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

		if (!CachedView.SelectedColonyId.IsNone())
		{
			TileDesc += FString::Printf(TEXT("\nSpecialization: %s"),
				*StaticEnum<ECosmDistrictSpecialization>()->GetDisplayNameTextByValue(
					static_cast<int64>(CachedView.DistrictSpecialization)).ToString());
			for (const FCosmResourceFlowView& Flow : CachedView.ResourceFlows)
			{
				TileDesc += FString::Printf(TEXT("\n  %s: %.1f / %.1f (held %.1f, in %.2f/s, out %.2f/s)"),
					*Flow.ResourceId.ToString(), Flow.OnHand, Flow.Capacity,
					Flow.Held, Flow.DemandPerSec, Flow.ActualOutputPerSec);
			}
			for (const FCosmBuildingStatusView& Building : CachedView.DistrictBuildings)
			{
				TileDesc += FString::Printf(TEXT("\n  %s [%s]  Workers %d/%d%s"),
					*Building.DisplayName.ToString(), *Building.ActiveMethodId.ToString(),
					Building.AssignedWorkers, Building.RequiredWorkers,
					*BlockReasonSuffix(Building.BlockReason));
				if (Building.LockedWorkers > 0)
				{
					TileDesc += FString::Printf(TEXT("  Locked %d"), Building.LockedWorkers);
				}
			}
		}
		else
		{
			const FCosmTileState* Tile = Colony.GetTileState(&Planet, CachedView.SelectedTile.CellIndex);
			TileDesc += Tile && Tile->bSurveyed
				? TEXT("\nSurveyed wilderness") : TEXT("\nUnsurveyed wilderness");
		}
	}
	TileText->SetText(FText::FromString(TileDesc));
}

void SCosmColonyScreen::RefreshRouteText(const UCosmColonySubsystem& Colony)
{
	FString RouteDesc = LastRouteMode
		? FString::Printf(TEXT("MODE ACTIVE  ·  path %d"), LastRoutePathCount)
		: TEXT("Idle  ·  press ROUTE MODE to design");
	RouteDesc += FString::Printf(TEXT("\nSurface routes: %d"), CachedView.RouteCount);
	if (const FCosmBodyColonyState* Body = Colony.FindBodyState(CachedView.BodyName))
	{
		const FCosmRoute* Route = Body->Routes.FindByPredicate([](const FCosmRoute& Candidate)
		{
			return Candidate.bEnabled;
		});
		if (Route)
		{
			RouteDesc += FString::Printf(TEXT("   cap %.0f/s   latency %.0fs"), Route->CapacityPerSec, Route->LatencySec);
		}
	}
	for (const FCosmFreightLaneView& Lane : CachedView.FreightLanes)
	{
		RouteDesc += FString::Printf(TEXT("\n  %s H%d->H%d [%s / %s]  In transit %.1f%s"),
			*Lane.ResourceId.ToString(), Lane.From.CellIndex, Lane.To.CellIndex,
			Lane.bVerified ? TEXT("Verified") : TEXT("Unverified"),
			Lane.bAutoEnabled ? TEXT("Auto") : TEXT("Manual"),
			Lane.InTransitAmount, *BlockReasonSuffix(Lane.LastBlockReason));
	}
	RouteText->SetText(FText::FromString(RouteDesc));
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
	RefreshPanel();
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
		RefreshPanel();
		return;
	}
	ACosmPlanetActor* Planet = View->GetPlanet();
	UCosmColonySubsystem* Colony = View->GetColony();
	FCosmBodyColonyState* Body = Colony->FindBodyState(Colony->GetBodyName(Planet));
	if (!Body || Body->Colonies.IsEmpty())
	{
		View->SetStatus(TEXT("No colony on this body"));
		RefreshPanel();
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
			RefreshPanel();
			return;
		}
	}
	View->SetStatus(TEXT("No adjacent colony can claim this district"));
	RefreshPanel();
}

void SCosmColonyScreen::OnRouteToggle()
{
	if (ACosmColonyViewPawn* View = GetViewPawn())
	{
		View->SetRouteMode(!View->IsRouteMode());
		RefreshPanel();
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
		RefreshPanel();
	}
}

void SCosmColonyScreen::OnRouteClear()
{
	if (ACosmColonyViewPawn* View = GetViewPawn())
	{
		View->ClearRoutePath();
		RefreshPanel();
	}
}

void SCosmColonyScreen::OnCycleDesignation()
{
	ACosmColonyViewPawn* View = GetViewPawn();
	UCosmColonySubsystem* Colony = View ? View->GetColony() : nullptr;
	if (!Colony)
	{
		return;
	}

	RefreshPanel();
	ECosmColonyDesignation Next = ECosmColonyDesignation::None;
	switch (CachedView.Designation)
	{
	case ECosmColonyDesignation::None: Next = ECosmColonyDesignation::MiningOutpost; break;
	case ECosmColonyDesignation::MiningOutpost: Next = ECosmColonyDesignation::IndustrialColony; break;
	case ECosmColonyDesignation::IndustrialColony: break;
	}

	FString Error;
	Colony->SetColonyDesignation(CachedView.BodyName, CachedView.SelectedColonyId, Next, Error);
	View->SetStatus(Error);
	RefreshPanel();
}

void SCosmColonyScreen::OnCycleSpecialization()
{
	ACosmColonyViewPawn* View = GetViewPawn();
	UCosmColonySubsystem* Colony = View ? View->GetColony() : nullptr;
	if (!Colony)
	{
		return;
	}

	RefreshPanel();
	ECosmDistrictSpecialization Next = ECosmDistrictSpecialization::None;
	switch (CachedView.DistrictSpecialization)
	{
	case ECosmDistrictSpecialization::None: Next = ECosmDistrictSpecialization::Extraction; break;
	case ECosmDistrictSpecialization::Extraction: Next = ECosmDistrictSpecialization::Industry; break;
	case ECosmDistrictSpecialization::Industry: break;
	}

	FString Error;
	Colony->SetDistrictSpecialization(View->GetPlanet(), CachedView.SelectedTile.CellIndex, Next, Error);
	View->SetStatus(Error);
	RefreshPanel();
}

void SCosmColonyScreen::OnToggleDelegation(
	ECosmDelegationDomain Domain, bool FCosmColonyDashboardView::* Delegated)
{
	ACosmColonyViewPawn* View = GetViewPawn();
	UCosmColonySubsystem* Colony = View ? View->GetColony() : nullptr;
	if (!Colony)
	{
		return;
	}

	RefreshPanel();
	FString Error;
	Colony->SetColonyDelegation(CachedView.BodyName, CachedView.SelectedColonyId,
		Domain, !(CachedView.*Delegated), Error);
	View->SetStatus(Error);
	RefreshPanel();
}

void SCosmColonyScreen::OnCycleMethod()
{
	ACosmColonyViewPawn* View = GetViewPawn();
	UCosmColonySubsystem* Colony = View ? View->GetColony() : nullptr;
	if (!Colony)
	{
		return;
	}

	RefreshPanel();
	const FCosmBuildingStatusView* Building = CachedView.DistrictBuildings.FindByPredicate(
		[](const FCosmBuildingStatusView& Status) { return Status.AvailableMethodIds.Num() > 1; });
	if (!Building && !CachedView.DistrictBuildings.IsEmpty())
	{
		Building = &CachedView.DistrictBuildings[0];
	}

	FString Error;
	if (Building && !Building->AvailableMethodIds.IsEmpty())
	{
		const int32 Current = Building->AvailableMethodIds.IndexOfByKey(Building->ActiveMethodId);
		const int32 Next = (Current + 1) % Building->AvailableMethodIds.Num();
		Colony->SetBuildingProductionMethod(
			CachedView.BodyName, Building->BuildingId, Building->AvailableMethodIds[Next], Error);
	}
	else
	{
		Error = TEXT("No production method available in this district");
	}
	View->SetStatus(Error);
	RefreshPanel();
}

void SCosmColonyScreen::OnToggleJobLock()
{
	ACosmColonyViewPawn* View = GetViewPawn();
	UCosmColonySubsystem* Colony = View ? View->GetColony() : nullptr;
	if (!Colony)
	{
		return;
	}

	RefreshPanel();
	const FCosmBuildingStatusView* Building = CachedView.DistrictBuildings.FindByPredicate(
		[](const FCosmBuildingStatusView& Status) { return Status.RequiredWorkers > 0; });
	const FCosmBodyColonyState* Body = Colony->FindBodyState(CachedView.BodyName);
	FString Error;
	if (Building && Body)
	{
		const FCosmBuildingPolicy* Policy = Body->BuildingPolicies.Find(Building->BuildingId);
		const int32 Lock = Building->LockedWorkers > 0 ? 0 : Building->RequiredWorkers;
		if (Colony->SetBuildingJobPolicy(CachedView.BodyName, Building->BuildingId,
			Policy ? Policy->Priority : 0, Lock, Building->MaxWorkersCap, Error) && Lock > 0)
		{
			Colony->RecordDelegationVerification(CachedView.BodyName, ECosmDelegationDomain::Jobs,
				CachedView.SelectedColonyId, Building->BuildingId);
		}
	}
	else
	{
		Error = TEXT("No staffed building in this district");
	}
	View->SetStatus(Error);
	RefreshPanel();
}

void SCosmColonyScreen::OnCreateFreightLane()
{
	ACosmColonyViewPawn* View = GetViewPawn();
	UCosmColonySubsystem* Colony = View ? View->GetColony() : nullptr;
	if (!Colony)
	{
		return;
	}

	RefreshPanel();
	const FCosmTileId From = CachedView.SelectedTile;
	const FCosmBodyColonyState* Body = Colony->FindBodyState(CachedView.BodyName);
	const FCosmTileState* Source = Body ? Body->Tiles.Find(From) : nullptr;
	if (!Source || Source->ColonyId.IsNone())
	{
		View->SetStatus(TEXT("Select a claimed district to send freight from"));
		RefreshPanel();
		return;
	}

	FCosmTileId To;
	for (const TPair<FCosmTileId, FCosmTileState>& Tile : Body->Tiles)
	{
		if (Tile.Key != From && Tile.Key.Frequency == From.Frequency && !Tile.Value.ColonyId.IsNone()
			&& (!To.IsValid() || Tile.Key.CellIndex < To.CellIndex))
		{
			To = Tile.Key;
		}
	}

	const FName Metal = TEXT("Metal");
	FString Status;
	if (!To.IsValid())
	{
		Status = TEXT("Claim another district on this body to create a freight lane");
	}
	else if (Body->FreightLanes.ContainsByPredicate([&](const FCosmFreightLane& Lane)
	{
		return Lane.From == From && Lane.To == To && Lane.ResourceId == Metal;
	}))
	{
		Status = FString::Printf(TEXT("Metal freight lane H%d to H%d already exists"),
			From.CellIndex, To.CellIndex);
	}
	else
	{
		FGuid LaneId;
		if (Colony->CreateFreightLane(View->GetPlanet(), From, To, Metal,
			20.0, 10.0, 10.0, 15.0, LaneId, Status))
		{
			Status = FString::Printf(TEXT("Created Metal freight lane H%d to H%d"),
				From.CellIndex, To.CellIndex);
		}
	}
	View->SetStatus(Status);
	RefreshPanel();
}

const FCosmFreightLaneView* SCosmColonyScreen::FindSelectedFreightLane() const
{
	const FCosmFreightLaneView* Lane = CachedView.FreightLanes.FindByPredicate(
		[this](const FCosmFreightLaneView& Candidate) { return Candidate.From == CachedView.SelectedTile; });
	return Lane || CachedView.FreightLanes.IsEmpty() ? Lane : &CachedView.FreightLanes[0];
}

void SCosmColonyScreen::OnDispatchFreight()
{
	ACosmColonyViewPawn* View = GetViewPawn();
	UCosmColonySubsystem* Colony = View ? View->GetColony() : nullptr;
	if (!Colony)
	{
		return;
	}

	RefreshPanel();
	FString Status = TEXT("Create a freight lane first");
	if (const FCosmFreightLaneView* Lane = FindSelectedFreightLane())
	{
		FGuid BatchId;
		ECosmBlockReason Reason = ECosmBlockReason::None;
		if (Colony->DispatchFreightBatch(CachedView.BodyName, Lane->LaneId, true, BatchId, Reason, Status))
		{
			Status = FString::Printf(TEXT("Dispatched %.0f %s from H%d to H%d"), Lane->BatchSize,
				*Lane->ResourceId.ToString(), Lane->From.CellIndex, Lane->To.CellIndex);
		}
		else
		{
			Status += BlockReasonSuffix(Reason);
		}
	}
	View->SetStatus(Status);
	RefreshPanel();
}

void SCosmColonyScreen::OnToggleFreightLaneAuto()
{
	ACosmColonyViewPawn* View = GetViewPawn();
	UCosmColonySubsystem* Colony = View ? View->GetColony() : nullptr;
	if (!Colony)
	{
		return;
	}

	RefreshPanel();
	FString Status = TEXT("Create a freight lane first");
	if (const FCosmFreightLaneView* Lane = FindSelectedFreightLane())
	{
		const bool bEnable = !Lane->bAutoEnabled;
		if (Colony->SetFreightLaneAuto(CachedView.BodyName, Lane->LaneId, bEnable, Status))
		{
			Status = FString::Printf(TEXT("Automatic freight %s for H%d to H%d"),
				bEnable ? TEXT("enabled") : TEXT("disabled"), Lane->From.CellIndex, Lane->To.CellIndex);
		}
	}
	View->SetStatus(Status);
	RefreshPanel();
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
