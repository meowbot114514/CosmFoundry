#include "CosmColonyManagement.h"

#include "CosmBuildManager.h"
#include "CosmCareerSubsystem.h"
#include "CosmColonyScreen.h"
#include "CosmColonySubsystem.h"
#include "CosmColonyViewPawn.h"
#include "CosmConstructionSite.h"
#include "CosmHexGrid.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmInterbodySubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlayerController.h"
#include "CosmTimeSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace CosmManagement
{
	const FLinearColor Title(0.20f, 0.86f, 1.0f);
	const FLinearColor BodyText(0.8f, 0.89f, 0.98f);
	const FLinearColor Warning(1.0f, 0.63f, 0.28f);
	const FLinearColor Idle(0.05f, 0.13f, 0.22f);
	const FLinearColor Active(0.04f, 0.38f, 0.55f);

	FString Reason(ECosmBlockReason Value)
	{
		return Value == ECosmBlockReason::None ? FString() :
			TEXT("  ·  ") + StaticEnum<ECosmBlockReason>()->GetDisplayNameTextByValue(int64(Value)).ToString();
	}

	FString Units(const TMap<FName, double>& Amounts, double Scale = 1.0)
	{
		TArray<FName> Ids;
		Amounts.GetKeys(Ids);
		Ids.Sort(FNameLexicalLess());
		TArray<FString> Parts;
		for (FName Id : Ids)
		{
			Parts.Add(FString::Printf(TEXT("%g %s"), Scale * Amounts.FindRef(Id), *Id.ToString()));
		}
		return Parts.IsEmpty() ? TEXT("—") : FString::Join(Parts, TEXT(" + "));
	}

	FString ShortId(const FGuid& Id)
	{
		return Id.ToString(EGuidFormats::Digits).Left(6);
	}

	double BuildRemaining(const UCosmBuildManager* Manager, const FCosmBuildingStatusView& Site)
	{
		if (Site.ExpansionRemainingSec > 0 || Site.State != EConstructionState::Constructing || !Manager)
		{
			return Site.ExpansionRemainingSec;
		}
		for (const ACosmConstructionSite* Actor : Manager->GetPlacedBuildings())
		{
			if (IsValid(Actor) && Actor->BuildingDef && Actor->GetPersistentId() == Site.BuildingId)
			{
				return FMath::Max(0., Actor->BuildingDef->BuildTimeSec - Actor->GetBuildProgress());
			}
		}
		return 0.0;
	}

	FString SiteName(FName Body, FCosmTileId Tile)
	{
		return FString::Printf(TEXT("%s  H%d"), *Body.ToString(), Tile.CellIndex);
	}

	const FCosmResourceFlowView* FlowFor(const FCosmColonyDashboardView& Data, FName Id)
	{
		return Data.ResourceFlows.FindByPredicate([Id](const auto& Flow) { return Flow.ResourceId == Id; });
	}

	const TCHAR* AutoLabel(bool bVerified, bool bOn)
	{
		return bOn ? TEXT("ON") : bVerified ? TEXT("OFF") : TEXT("LOCKED");
	}

	const TCHAR* const Designations[] = { TEXT("City"), TEXT("Mining"), TEXT("Industry"), TEXT("Farming"),
		TEXT("Technology"), TEXT("Research"), TEXT("Supply"), TEXT("Aerospace") };

	const TCHAR* const Living[] = { TEXT("Critical"), TEXT("Basic"), TEXT("Stable"), TEXT("Comfortable"), TEXT("Prosperous") };

	TSharedRef<SWidget> Label(const FString& Value, FLinearColor Color, bool bHeading = false)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(Value))
			.Font(FCoreStyle::GetDefaultFontStyle(bHeading ? TEXT("Bold") : TEXT("Regular"), 9))
			.AutoWrapText(true)
			.ColorAndOpacity(Color);
	}
}

FCosmSupplyReadout FCosmSupplyReadout::From(const FCosmResourceFlowView& Flow, double Demand)
{
	FCosmSupplyReadout Result;
	Result.NetPerSec = Flow.ActualOutputPerSec - Flow.ActualConsumptionPerSec;
	Result.UnmetPerSec = FMath::Max(0.0, Flow.DemandPerSec - Flow.ActualConsumptionPerSec);
	Result.ProjectGap = FMath::Max(0.0, Demand);
	if (Result.NetPerSec < -UE_SMALL_NUMBER)
	{
		Result.RunwaySec = FMath::Max(0.0, Flow.Available) / -Result.NetPerSec;
	}
	return Result;
}

FCosmColonyManagement::FCosmColonyManagement(SCosmColonyScreen& InScreen)
	: Screen(InScreen), Dashboard(InScreen.CachedView)
{
	if (!Career()) { Page = EPage::Colony; }
}

ACosmColonyViewPawn* FCosmColonyManagement::View() const { return Screen.GetViewPawn(); }
UCosmColonySubsystem* FCosmColonyManagement::Economy() const { return View() ? View()->GetColony() : nullptr; }

UCosmCareerSubsystem* FCosmColonyManagement::Career() const
{
	auto* Instance = View() ? View()->GetGameInstance() : nullptr;
	auto* Program = Instance ? Instance->GetSubsystem<UCosmCareerSubsystem>() : nullptr;
	return Program && Program->IsEnabled() ? Program : nullptr;
}

double FCosmColonyManagement::NowSec() const
{
	const auto* Clock = View()->GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
	return Clock ? Clock->GetUniverseTime() : 0.0;
}

TSharedRef<SWidget> FCosmColonyManagement::MakeTabs()
{
	using namespace CosmManagement;
	const TCHAR* Pages[] = { TEXT("Overview"), TEXT("Economy"), TEXT("Colony"), TEXT("Transport") };
	auto Tabs = SNew(SHorizontalBox);
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Pages); ++Index)
	{
		const EPage Tab = static_cast<EPage>(Index);
		Tabs->AddSlot().FillWidth(1).Padding(1, 0)
		[
			SNew(SButton).ContentPadding(FMargin(3, 6)).HAlign(HAlign_Center)
			.ButtonColorAndOpacity_Lambda([this, Tab]() { return FSlateColor(Page == Tab ? Active : Idle); })
			.OnClicked_Lambda([this, Tab]() { Open(Tab); return FReply::Handled(); })
			[Label(Pages[Index], FLinearColor::White, true)]
		];
	}
	return Tabs;
}

TSharedRef<SWidget> FCosmColonyManagement::MakeLayerBar()
{
	using namespace CosmManagement;
	const TCHAR* Layers[] = { TEXT("Nature"), TEXT("District"), TEXT("Ore"), TEXT("Flow"), TEXT("Links") };
	auto Buttons = SNew(SHorizontalBox);
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Layers); ++Index)
	{
		const auto Layer = static_cast<ECosmColonyLayer>(Index);
		Buttons->AddSlot().FillWidth(1).Padding(1, 0)
		[
			SNew(SButton).ContentPadding(FMargin(1, 4)).HAlign(HAlign_Center)
			.ButtonColorAndOpacity_Lambda([this, Layer]()
			{
				return FSlateColor(View() && View()->GetLayer() == Layer ? Active : Idle);
			})
			.OnClicked_Lambda([this, Layer]()
			{
				if (auto* Pawn = View())
				{
					Pawn->SetLayer(Layer, Resource);
					if (Pawn->IsDistrictFocus()) { Pawn->FocusPlanetOverview(); }
					if (Layer == ECosmColonyLayer::Supply) { Open(EPage::Economy); }
					else if (Layer == ECosmColonyLayer::Logistics) { Open(EPage::Transport); }
					else { Open(EPage::Colony); }
				}
				return FReply::Handled();
			})
			[ SNew(STextBlock).Text(FText::FromString(Layers[Index]))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8)).ColorAndOpacity(BodyText) ]
		];
	}
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Buttons]
		+ SVerticalBox::Slot().AutoHeight().Padding(1, 5)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity(BodyText).AutoWrapText(true)
			.Text_Lambda([this]()
			{
				if (!View()) { return FText::GetEmpty(); }
				switch (View()->GetLayer())
				{
				case ECosmColonyLayer::Nature: return FText::FromString(TEXT("Surface terrain · orange selection"));
				case ECosmColonyLayer::Minerals: return FText::FromString(TEXT("Surveyed only · violet rare / copper metal / blue water"));
				case ECosmColonyLayer::Supply: return FText::FromString(Resource.ToString() + TEXT(" · red shortage / amber draw / green stock"));
				case ECosmColonyLayer::Logistics: return FText::FromString(TEXT("Cyan surface / violet freight · red delayed"));
				default: return FText::FromString(TEXT("Green claimed · cyan surveyed\nOrange selected · click to inspect"));
				}
			})
		];
}

TSharedRef<SWidget> FCosmColonyManagement::MakeContent()
{
	return SAssignNew(Scroll, SScrollBox)
		+ SScrollBox::Slot()[SAssignNew(Content, SVerticalBox)];
}

bool FCosmColonyManagement::IsCatalogVisible(FVector2D Cursor) const
{
	return Page == EPage::Colony && Scroll->GetCachedGeometry().IsUnderLocation(Cursor);
}

void FCosmColonyManagement::Text(const FString& Value, bool bWarning)
{
	using namespace CosmManagement;
	Content->AddSlot().AutoHeight().Padding(3, 3)[Label(Value, bWarning ? Warning : BodyText)];
}

void FCosmColonyManagement::Heading(const FString& Value)
{
	Content->AddSlot().AutoHeight().Padding(3, 9, 1, 3)
		[CosmManagement::Label(Value, CosmManagement::Title, true)];
}

void FCosmColonyManagement::Actions(TArray<FAction> Buttons, int32 Columns)
{
	using namespace CosmManagement;
	if (Buttons.IsEmpty()) { return; }
	auto Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(1.0f));
	for (int32 Index = 0; Index < Buttons.Num(); ++Index)
	{
		auto& Action = Buttons[Index];
		Grid->AddSlot(Index % Columns, Index / Columns)
		[
			SNew(SButton).ContentPadding(FMargin(5, 4))
			.ButtonColorAndOpacity(Action.bSelected ? Active : Idle)
			.OnClicked_Lambda([this, Run = MoveTemp(Action.Run), Body = Dashboard.BodyName, Tile = Dashboard.SelectedTile]()
			{
				// A click on an old page must never submit to a newly selected district.
				if (Economy() && Body == Economy()->GetBodyName(View()->GetPlanet()) && Tile == View()->GetSelectedTile())
				{
					bDirty = true;
					RefreshAge = 1.0f;
					Run();
				}
				return FReply::Handled();
			})
			[Label(Action.Label, FLinearColor::White)]
		];
	}
	Content->AddSlot().AutoHeight()[Grid];
}

void FCosmColonyManagement::Open(EPage Next)
{
	Page = Next;
	bResetScroll = true;
	bDirty = true;
	CancelPending.Invalidate();
}

void FCosmColonyManagement::ChooseDistrict(FName Body, FCosmTileId Tile)
{
	if (Body != Dashboard.BodyName)
	{
		const auto Layer = View()->GetLayer();
		const auto* Target = Screen.PlanetChoices.FindByPredicate([Body](const auto& Entry) { return Entry.Name == Body; });
		if (!Target) { return; }
		Screen.OnSelectPlanet(Target->Handle);
		if (View()) { View()->SetLayer(Layer, Resource); }
	}
	if (!Economy() || Economy()->GetBodyName(View()->GetPlanet()) != Body) { return; }
	if (auto* Grid = Economy()->GetGrid(View()->GetPlanet()))
	{
		if (View()->IsRouteMode()) { View()->SetRouteMode(false); }
		View()->SetSelectedTile(Tile);
		View()->SetViewDirection(Grid->GetCenterDir(Tile.CellIndex));
		Screen.RefreshPanel();
		bResetScroll = true;
	}
}

void FCosmColonyManagement::SelectResource(FName Id)
{
	Resource = Id;
	SuggestedProducer.Reset();
	// A new project can ask for a component before its first workshop exists.
	// Read its real recipe from the catalog without registering a building.
	if (Dashboard.bIndustrialEconomy)
	{
		FName Type;
		if (Id == TEXT("PrecisionParts")) { Type = TEXT("PrecisionFactory"); }
		else if (Id == TEXT("Parts")) { Type = TEXT("ProductionZone"); }
		else if (Id == TEXT("Propellant")) { Type = TEXT("PropellantPlant"); }
		else if (Id == TEXT("RareMinerals")) { Type = TEXT("RareMine"); }
		if (!Type.IsNone()) { SuggestedProducer.Reset(UCosmBuildManager::CreateStockBuilding(GetTransientPackage(), Type)); }
	}
	if (View()->GetLayer() == ECosmColonyLayer::Supply) { View()->SetLayer(View()->GetLayer(), Id); }
}

void FCosmColonyManagement::Report(const FString& Error, const FString& Success)
{
	if (auto* Pawn = View()) { Pawn->SetStatus(Error.IsEmpty() ? Success : Error); }
}

void FCosmColonyManagement::Tick(float DeltaSec)
{
	RefreshAge += DeltaSec;
	const bool bChanged = Dashboard.BodyName != LastBody || Dashboard.SelectedTile != LastTile;
	// Preserve the pressed widget until release even during high warp.
	if ((bResetScroll || bChanged || (bDirty && RefreshAge >= 0.25f) || RefreshAge >= 1.0f)
		&& !FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton))
	{
		Refresh();
	}
}

void FCosmColonyManagement::Refresh()
{
	if (!Economy() || !View()->GetPlanet()) { return; }
	Content->ClearChildren();
	Screen.BuildingButtons.Reset();
	LastBody = Dashboard.BodyName;
	LastTile = Dashboard.SelectedTile;
	bDirty = false;
	RefreshAge = 0.0f;
	if (bResetScroll) { Scroll->ScrollToStart(); bResetScroll = false; }

	Districts.Reset();
	if (Page == EPage::Overview || Page == EPage::Economy)
	{
		for (const auto& Choice : Screen.PlanetChoices)
		{
			const auto* Planet = Economy()->FindPlanetByName(Choice.Name);
			const auto* Body = Economy()->FindBodyState(Choice.Name);
			if (!Body || !Planet) { continue; }
			for (const auto& Colony : Body->Colonies)
			{
				for (const auto& Tile : Colony.Tiles)
				{
					FCosmColonyDashboardView Data;
					if (Economy()->GetColonyDashboardView(Planet, Tile.CellIndex, Data))
					{
						Districts.Add(MoveTemp(Data));
					}
				}
			}
		}
	}

	if (LastTile.IsValid())
	{
		Heading(CosmManagement::SiteName(LastBody, LastTile) + TEXT("  ·  ") +
			(Dashboard.SelectedColonyId.IsNone() ? TEXT("Wilderness") : Dashboard.SelectedColonyId.ToString()));
	}
	switch (Page)
	{
	case EPage::Overview: Overview(); break;
	case EPage::Economy: EconomicReport(); break;
	case EPage::Colony: ColonyDetails(); break;
	case EPage::Transport: Transport(); break;
	}
}

void FCosmColonyManagement::Goods(bool bCargoOnly)
{
	TArray<FAction> Buttons;
	for (const auto& Good : UCosmColonySubsystem::Commodities())
	{
		if (bCargoOnly && !Good.CanTransport()) { continue; }
		Buttons.Add({Good.Id.ToString(), [this, Id = Good.Id]() { SelectResource(Id); }, Good.Id == Resource});
	}
	Actions(MoveTemp(Buttons), 3);
}

void FCosmColonyManagement::AddWait(double EpochSec, const FString& Label)
{
	if (!Career() || !Career()->IsIndustrial() || !FMath::IsFinite(EpochSec) || EpochSec <= NowSec() || EpochSec >= MAX_dbl) { return; }
	Actions({ {FString::Printf(TEXT("Wait for %s  ·  %.1f s"), *Label, EpochSec - NowSec()), [this, EpochSec, Label]()
	{
		FString Error;
		if (auto* Program = Career())
		{
			Program->WaitUntil(EpochSec, Label, Error);
			Report(Error, TEXT("Waiting for ") + Label);
		}
	}} });
}

void FCosmColonyManagement::Agenda(UCosmCareerSubsystem& Program)
{
	using namespace CosmManagement;
	Heading(TEXT("WATCH  ·  NEXT SCHEDULED EVENTS"));
	// Q possesses a camera. Only read the original vessel here and restore
	// flight controls before asking the controller for a monitored node warp.
	auto* PC = Screen.Controller.Get();
	const auto* Flight = View()->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
	if (auto* Vessel = PC ? Cast<AVessel>(PC->GetPreColonyPawn()) : nullptr; Vessel && Flight)
	{
		const auto& State = Flight->ReadState(Vessel);
		const auto& Node = State.ManeuverNodeChain.IsValidIndex(State.SelectedManeuverStage)
			? State.ManeuverNodeChain[State.SelectedManeuverStage] : State.ActiveManeuverNode;
		if (Node.bValid && Node.NodeTimeSec > NowSec())
		{
			Actions({{FString::Printf(TEXT("Return to flight  ·  warp to maneuver in %.1f s"), Node.NodeTimeSec - NowSec()),
				[this, PC, Epoch = Node.NodeTimeSec]()
				{
					if (auto* Current = Career()) { Current->StopIndustrialWait(); }
					PC->CloseColonyScreen();
					FCosmManeuverNode Target;
					if (PC->GetSelectedManeuverNode(Target) && Target.NodeTimeSec == Epoch)
					{
						PC->WarpToManeuverNode();
					}
				}}});
		}
	}
	const uint8 Mask = Program.GetState().IndustrialNoticeMask;
	const TCHAR* Names[] = {TEXT("Builds"), TEXT("Arrivals"), TEXT("Windows")};
	TArray<FAction> Filters;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index)
	{
		const uint8 Bit = uint8(1 << Index);
		const bool bVisible = (Mask & Bit) != 0;
		Filters.Add({FString(bVisible ? TEXT("[x] ") : TEXT("[ ] ")) + Names[Index], [this, Bit]()
		{
			if (auto* Current = Career()) { Current->SetIndustrialNoticeMask(Current->GetState().IndustrialNoticeMask ^ Bit); }
		}, bVisible});
	}
	Actions(MoveTemp(Filters), 3);

	struct FEventGroup
	{
		FString Name;
		double EpochSec = MAX_dbl;
		int32 Count = 0;
	};
	FEventGroup Groups[3];
	const double Now = NowSec();
	auto Consider = [&](int32 Group, double EpochSec, const FString& Name)
	{
		if (!(Mask & (1 << Group)) || !FMath::IsFinite(EpochSec) || EpochSec <= Now || EpochSec == MAX_dbl) { return; }
		auto& Entry = Groups[Group];
		++Entry.Count;
		if (EpochSec < Entry.EpochSec)
		{
			Entry.Name = Name;
			Entry.EpochSec = EpochSec;
		}
	};
	const auto* Build = View()->GetWorld()->GetSubsystem<UCosmBuildManager>();
	for (const auto& Data : Districts)
	{
		if (!Data.bIndustrialEconomy) { continue; }
		for (const auto& Site : Data.DistrictBuildings)
		{
			const double Left = BuildRemaining(Build, Site);
			if (Left > 0.)
			{
				Consider(0, Now + Left, Site.DisplayName.ToString() + TEXT(" · ") + SiteName(Data.BodyName, Data.SelectedTile));
			}
		}
	}
	for (const auto& Pair : Economy()->GetBodyStates())
	{
		const auto& Body = Pair.Value;
		for (const auto& Batch : Body.FreightBatches)
		{
			Consider(1, Now + Batch.ArriveEconomySec - Body.EconomyTimeSec,
				Batch.ResourceId.ToString() + TEXT(" · ") + SiteName(Pair.Key, Batch.To));
		}
	}
	if (const auto* Lines = View()->GetWorld()->GetSubsystem<UCosmInterbodySubsystem>())
	{
		for (const auto& Trip : Lines->GetState().Trips)
		{
			Consider(1, Trip.ArriveSec > Now ? Trip.ArriveSec : Trip.RetrySec,
				TEXT("arrival · ") + SiteName(Trip.Load.ToBody, Trip.To));
		}
		for (const auto& Route : Lines->GetState().Routes)
		{
			if (Route.bEnabled)
			{
				Consider(2, Route.NextWindowSec, TEXT("window · ") + Route.Proof.FromBody.ToString()
					+ TEXT(" → ") + Route.Proof.ToBody.ToString());
			}
		}
	}
	int32 Future = 0;
	for (const auto& Group : Groups)
	{
		if (Group.Count > 0)
		{
			AddWait(Group.EpochSec, Group.Name);
			Future += Group.Count - 1;
		}
	}
	if (Future > 0) { Text(FString::Printf(TEXT("+ %d more scheduled"), Future)); }
	if (!Mask) { Text(TEXT("Routine reminders hidden. Life support alerts stay visible.")); }
}

void FCosmColonyManagement::Overview()
{
	using namespace CosmManagement;
	int32 Residents = 0, Settlements = 0, InTransit = 0;
	for (const auto& Body : Economy()->GetBodyStates())
	{
		Settlements += Body.Value.Colonies.Num();
		for (const auto& Colony : Body.Value.Colonies)
		{
			Residents += Colony.Population.ResidentPop;
			InTransit += Colony.Population.InTransitPop;
		}
	}
	if (const auto* Program = Career())
	{
		for (const auto& Crew : Program->GetState().FlightCrew) { InTransit += Crew.Value; }
		if (const auto* Lines = View()->GetWorld()->GetSubsystem<UCosmInterbodySubsystem>())
		{
			for (const auto& Trip : Lines->GetState().Trips) { InTransit += Trip.Passengers; }
		}
	}
	Text(FString::Printf(TEXT("%d residents   ·   %d travelling   ·   %d colonies"), Residents, InTransit, Settlements));

	if (auto* Program = Career())
	{
		Heading(TEXT("FLIGHT PROGRAM"));
		Text(Program->GetObjective());
		if (Program->IsIndustrial())
		{
			const FString Summary = Program->GetIndustrialSummary();
			if (Summary != Program->GetObjective()) { Text(Summary); }
			const auto& Project = Program->GetState().Project;
			if (Project.Id.IsValid())
			{
				const auto* Planet = Economy()->FindPlanetByName(TEXT("Foundry-1"));
				const auto* Pad = Planet ? Economy()->GetTileState(Planet, Project.Pad.CellIndex) : nullptr;
				if (Pad)
				{
					Text(TEXT("Project bin  ·  ") + Units(Pad->ProjectStock) + TEXT("\nRequired  ·  ") + Units(Project.Required));
					Text(FString::Printf(TEXT("Of these, %.2f precision kits use Dustmoon ore."), Pad->ProjectLunarPrecision));
				}
				TArray<FAction> Shortages;
				for (const auto& Good : UCosmColonySubsystem::Commodities())
				{
					const double Gap = Pad ? Pad->ProjectDemand.FindRef(Good.Id) : 0.0;
					if (Gap <= 0.0) { continue; }
					Shortages.Add({FString::Printf(TEXT("Trace %s  ·  %g missing"), *Good.Id.ToString(), Gap),
						[this, Id = Good.Id, Tile = Project.Pad]()
						{
							ChooseDistrict(TEXT("Foundry-1"), Tile);
							SelectResource(Id);
							bExpanded = true;
							Open(EPage::Economy);
						}});
				}
				Actions(MoveTemp(Shortages));
				Actions({{CancelPending == Project.Id ? TEXT("Confirm release of project stock") : TEXT("Cancel project…"),
					[this, Id = Project.Id]()
					{
						if (CancelPending != Id) { CancelPending = Id; return; }
						if (auto* Current = Career(); Current && Id == Current->GetState().Project.Id)
						{
							FString Error;
							Current->CancelProject(Error);
							Report(Error, TEXT("Project stock released"));
						}
						CancelPending.Invalidate();
					}}});
			}
			Agenda(*Program);
			const bool bResearch = Program->GetState().Stage == ECosmCareerStage::OrbitalResearch
				|| Program->GetState().Stage == ECosmCareerStage::ExpeditionResearch;
			const TCHAR* WaitAction = Project.Id.IsValid() ? TEXT("Wait for materials")
				: bResearch ? TEXT("Wait for research") : TEXT("Next event (all)");
			Actions({{Program->IsIndustrialWaiting() ? TEXT("Stop waiting") : WaitAction,
				[this]()
				{
					if (auto* Current = Career())
					{
						FString Error;
						if (Current->IsIndustrialWaiting()) { Current->StopIndustrialWait(); }
						else { Current->WaitForIndustry(Error); }
						Report(Error, Current->GetStatus());
					}
				}}, {TEXT("Open VAB  [B]"), [this]()
				{
					if (auto* PC = Screen.Controller.Get()) { PC->CosmVabEditor(); }
				}}}, 2);
			if (!Program->GetStatus().IsEmpty()) { Text(Program->GetStatus()); }
		}
	}
	Heading(TEXT("DISTRICTS  ·  SELECT TO INSPECT"));
	for (const auto& Data : Districts)
	{
		const FName Body = Data.BodyName;
		const auto Tile = Data.SelectedTile;
		Actions({{SiteName(Body, Tile) + TEXT("  ·  ") + Data.SelectedColonyId.ToString(),
			[this, Body, Tile]() { ChooseDistrict(Body, Tile); Open(EPage::Colony); },
			Body == LastBody && Tile == LastTile}});
		Text(FString::Printf(TEXT("Colony  %d / %d beds   ·   %d open jobs\nBuild %s   Jobs %s   Cargo %s   People %s"),
			Data.Population.ResidentPop, Data.HousingCapacity, FMath::Max(0, Data.TotalJobSlots - Data.AssignedWorkers),
			AutoLabel(Data.bConstructionVerified, Data.bConstructionDelegated),
			AutoLabel(Data.bJobsVerified, Data.bJobsDelegated), AutoLabel(Data.bFreightVerified, Data.bFreightDelegated),
			AutoLabel(Data.bMigrationVerified, Data.bMigrationDelegated)));
		TArray<FString> Alerts;
		if (Data.bLifeSupportShortage)
		{
			Alerts.Add(TEXT("Restore water, air and food before exporting or growing."));
		}
		for (const auto& Flow : Data.ResourceFlows)
		{
			const auto Reported = FCosmSupplyReadout::From(Flow, 0.0);
			if (Reported.IsShort()) { Alerts.Add(Flow.ResourceId.ToString() + TEXT(" short")); }
			else if (Reported.RunwaySec >= 0 && Reported.RunwaySec < 300)
			{
				Alerts.Add(FString::Printf(TEXT("%s %.0fs left"), *Flow.ResourceId.ToString(), Reported.RunwaySec));
			}
		}
		for (const auto& Site : Data.DistrictBuildings)
		{
			if (Site.BlockReason != ECosmBlockReason::None && Site.BlockReason != ECosmBlockReason::OutputFull)
			{
				Alerts.AddUnique(Site.DisplayName.ToString() + Reason(Site.BlockReason));
			}
		}
		if (!Alerts.IsEmpty())
		{
			Text(FString::Join(Alerts, TEXT("\n")), true);
			Actions({{TEXT("Inspect supply"), [this, Body, Tile]() { ChooseDistrict(Body, Tile); Open(EPage::Economy); }}});
		}
	}
	if (Districts.IsEmpty()) { Text(TEXT("No settlements yet. Select a planet and inspect its terrain under Colony.")); }
	Actions({{TEXT("Return to mission  [Q]"), [this]() { Screen.OnClose(); }}});
}

void FCosmColonyManagement::EconomicReport()
{
	using namespace CosmManagement;
	Goods(false);
	const auto* Good = UCosmColonySubsystem::Commodities().FindByPredicate([this](const auto& Item) { return Item.Id == Resource; });
	if (Good)
	{
		Heading(Resource.ToString() + TEXT("  ·  ") + Good->Unit.ToString() +
			(Good->CanTransport() ? FString::Printf(TEXT("   /   %g kg per unit"), Good->MassKg) : TEXT("   /   local only")));
	}

	const auto* Local = FlowFor(Dashboard, Resource);
	const auto* Tile = Economy()->GetTileState(View()->GetPlanet(), LastTile.CellIndex);
	const FCosmResourceFlowView Flow = Local ? *Local : FCosmResourceFlowView();
	const auto Readout = FCosmSupplyReadout::From(Flow, Tile ? Tile->ProjectDemand.FindRef(Resource) : 0.0);
	Text(FString::Printf(TEXT("Stock %.2f / %.2f   ·   Available %.2f\nReserved %.2f   ·   Surface inbound %.2f\n")
		TEXT("Per second   +%.3f made    −%.3f used\nDemand %.3f   ·   Unmet %.3f   ·   Net %+.3f"),
		Flow.OnHand, Flow.Capacity, Flow.Available, Flow.Held, Flow.InTransit, Flow.ActualOutputPerSec,
		Flow.ActualConsumptionPerSec, Flow.DemandPerSec, Readout.UnmetPerSec, Readout.NetPerSec), Readout.IsShort());
	if (const auto* Lines = View()->GetWorld()->GetSubsystem<UCosmInterbodySubsystem>())
	{
		double Remaining = 0.0;
		for (const auto& Trip : Lines->GetState().Trips)
		{
			if (Trip.Load.ToBody == LastBody && Trip.To == LastTile) { Remaining += Trip.Remaining.FindRef(Resource); }
		}
		if (Remaining > 0.0) { Text(FString::Printf(TEXT("Space freight inbound   %.2f"), Remaining)); }
	}
	if (Tile && LastBody == TEXT("Foundry-1") && (Resource == TEXT("PrecisionParts") || Resource == TEXT("RareMinerals")))
	{
		Text(FString::Printf(TEXT("Dustmoon origin  ·  %.2f ore in stock\n%.2f precision kits in stock  ·  %.2f in project"),
			Tile->LunarOre, Tile->LunarPrecision, Tile->ProjectLunarPrecision));
	}
	if (Tile && Tile->ProjectStock.Contains(Resource))
	{
		Text(FString::Printf(TEXT("Separate project bin   %.2f"), Tile->ProjectStock.FindRef(Resource)));
	}
	if (Readout.RunwaySec >= 0.0)
	{
		Text(FString::Printf(TEXT("%.1f s of available stock at current net draw"), Readout.RunwaySec), true);
	}
	if (Readout.ProjectGap > 0.0) { Text(FString::Printf(TEXT("Project still needs %g"), Readout.ProjectGap), true); }
	Actions({{bExpanded ? TEXT("Hide sources") : TEXT("Trace sources"), [this]() { bExpanded = !bExpanded; }},
		{TEXT("View transport"), [this]() { Open(EPage::Transport); }}}, 2);
	if (bExpanded)
	{
		Heading(TEXT("LOCAL RECIPES  ·  FULL STAFF / SECOND"));
		TArray<FName> Inputs;
		bool bHasSource = false;
		for (const auto& Site : Dashboard.DistrictBuildings)
		{
			const auto* Def = Economy()->GetBuildingDefinition(Site.DefinitionId);
			if (!Def) { continue; }
			const auto& Out = Def->GetEffectiveProduction(Site.ActiveMethodId);
			const auto& In = Def->GetEffectiveConsumption(Site.ActiveMethodId);
			if (!Out.Contains(Resource) && !In.Contains(Resource)) { continue; }
			if (Out.Contains(Resource))
			{
				bHasSource = true;
				for (const auto& Pair : In) { Inputs.AddUnique(Pair.Key); }
			}
			Text(FString::Printf(TEXT("%s × %d   ·   %d/%d jobs%s\n%s  →  %s"),
				*Site.DisplayName.ToString(), Site.Scale, Site.AssignedWorkers, Site.RequiredWorkers, *Reason(Site.BlockReason),
				*Units(In, Site.Scale), *Units(Out, Site.Scale)), Site.BlockReason != ECosmBlockReason::None);
		}
		if (!bHasSource)
		{
			Text(TEXT("No local producer. Build capacity or arrange imports."), true);
			if (SuggestedProducer.IsValid())
			{
				const auto& Recipe = SuggestedProducer->GetEffectiveConsumption(SuggestedProducer->DefaultMethodId);
				Text(TEXT("Planned  ·  ") + SuggestedProducer->DisplayName.ToString() + TEXT(" needs ") + Units(Recipe) + TEXT(" /s"));
				for (const auto& Pair : Recipe) { Inputs.AddUnique(Pair.Key); }
			}
		}
		if (Tile && Tile->ResidentDemandPerSec.FindRef(Resource) > 0)
		{
			Text(FString::Printf(TEXT("Residents use %.3f of %.3f requested /s"),
				Tile->ResidentConsumptionPerSec.FindRef(Resource), Tile->ResidentDemandPerSec.FindRef(Resource)));
		}
		Inputs.Sort(FNameLexicalLess());
		for (FName Id : Inputs)
		{
			const auto* Input = FlowFor(Dashboard, Id);
			Actions({{FString::Printf(TEXT("Trace %s   ·   %.2f available"), *Id.ToString(), Input ? Input->Available : 0.0),
				[this, Id]() { SelectResource(Id); }}});
		}
		Heading(TEXT("ALL DISTRICTS  ·  AVAILABLE / NET PER SECOND"));
		for (const auto& Data : Districts)
		{
			const auto* Other = FlowFor(Data, Resource);
			const auto* Body = Economy()->FindBodyState(Data.BodyName);
			const auto* District = Body ? Body->Tiles.Find(Data.SelectedTile) : nullptr;
			const auto Details = FCosmSupplyReadout::From(Other ? *Other : FCosmResourceFlowView(),
				District ? District->ProjectDemand.FindRef(Resource) : 0.0);
			Actions({{FString::Printf(TEXT("%s    %.2f  /  %+.3f   %s"), *SiteName(Data.BodyName, Data.SelectedTile),
				Other ? Other->Available : 0.0, Details.NetPerSec, Details.IsShort() ? TEXT("SHORT") : TEXT("")),
				[this, Id = Data.BodyName, Cell = Data.SelectedTile]() { ChooseDistrict(Id, Cell); },
				LastBody == Data.BodyName && LastTile == Data.SelectedTile}});
			if (Data.bIndustrialEconomy && Good && Good->CanTransport() && Other && Other->Available > 0.)
			{
				const double Exportable = Economy()->GetExportableStock(Data.BodyName, Data.SelectedTile, Resource);
				const bool bDepot = Economy()->HasStaffedDepot(Data.BodyName, Data.SelectedTile);
				Text(FString::Printf(TEXT("Exportable %.2f   ·   %s"), Exportable,
					bDepot ? TEXT("Depot staffed") : TEXT("Needs depot operator or relief shift")), !bDepot || Exportable <= 0.);
			}
		}
	}
	FacilitiesPanel();
}


void FCosmColonyManagement::FacilitiesPanel()
{
	using namespace CosmManagement;
	Heading(TEXT("INDUSTRY  ·  CHOOSE A FACILITY TYPE"));
	TArray<FName> Types;
	if (Dashboard.bIndustrialEconomy)
	{
		Types = {TEXT("Habitat"), TEXT("Farm"), TEXT("Solar"), TEXT("ResearchLab"), TEXT("Mine"),
			TEXT("WaterExtractor"), TEXT("ConcretePlant"), TEXT("ProductionZone"), TEXT("TransportLauncher"),
			TEXT("PrecisionFactory"), TEXT("RareMine"), TEXT("ConsumerFactory"), TEXT("PropellantPlant"),
			TEXT("AirRecycler"), TEXT("LaunchPad"), TEXT("Hangar")};
	}
	for (const auto& Data : Districts)
	{
		for (const auto& Site : Data.DistrictBuildings) { Types.AddUnique(Site.DefinitionId); }
	}
	TArray<FAction> Buttons;
	for (FName Id : Types)
	{
		Buttons.Add({Id.ToString(), [this, Id]()
		{
			Industry = Id;
			Facilities.Reset();
			Results.Reset();
			Quote.Reset();
			if (!Economy()->GetBuildingDefinition(Id) && Dashboard.bIndustrialEconomy)
			{
				Quote.Reset(UCosmBuildManager::CreateStockBuilding(GetTransientPackage(), Id));
			}
			for (const auto& Site : Dashboard.DistrictBuildings)
			{
				if (Site.DefinitionId == Id) { Facilities.Add(Site.BuildingId); }
			}
		}, Industry == Id});
	}
	Actions(MoveTemp(Buttons), 3);
	if (Industry.IsNone()) { return; }
	const auto* Definition = Economy()->GetBuildingDefinition(Industry);
	if (!Definition) { Definition = Quote.Get(); }
	if (!Definition) { return; }
	if (Dashboard.bIndustrialEconomy && Industry != TEXT("CommandCenter") && Industry != TEXT("RadarStation"))
	{
		double Duration = 0;
		const auto Cost = UCosmColonySubsystem::IndustryCost(*Definition, 0, Duration);
		Text(FString::Printf(TEXT("New %s   ·   %.0f s   ·   %d jobs\n%s\nFull rate  %s  →  %s /s"),
			*Definition->DisplayName.ToString(), Duration, Definition->GetEffectiveRequiredJobs(Definition->DefaultMethodId),
			*Units(Cost), *Units(Definition->GetEffectiveConsumption(Definition->DefaultMethodId)),
			*Units(Definition->GetEffectiveProduction(Definition->DefaultMethodId))));
		Actions({{FString::Printf(TEXT("Build in H%d"), LastTile.CellIndex), [this]()
		{
			FString Error;
			Economy()->StartIndustry(View()->GetPlanet(), LastTile.CellIndex, Industry, Error);
			Report(Error, TEXT("Construction queued"));
		}}});
	}
	TArray<FSite> Targets;
	TArray<FAction> Choices;
	TSet<FGuid> Matching;
	for (const auto& Data : Districts)
	{
		for (const auto& Site : Data.DistrictBuildings)
		{
			if (Site.DefinitionId != Industry) { continue; }
			const bool bChosen = Facilities.Contains(Site.BuildingId);
			Matching.Add(Site.BuildingId);
			if (bChosen) { Targets.Add({Data.BodyName, Data.SelectedTile, Site}); }
			Choices.Add({FString::Printf(TEXT("%s %s    #%s   ×%d   ·   priority %d"),
				bChosen ? TEXT("[x]") : TEXT("[ ]"), *SiteName(Data.BodyName, Data.SelectedTile),
				*ShortId(Site.BuildingId), Site.Scale, Site.Priority),
				[this, Id = Site.BuildingId]()
				{
					if (!Facilities.Remove(Id)) { Facilities.Add(Id); }
					Results.Reset();
				}, bChosen});
		}
	}
	if (Matching.IsEmpty()) { return; }
	Heading(TEXT("SELECT SITES  ·  ALL BODIES"));
	Actions({{TEXT("Select all"), [this, Matching]() { Facilities = Matching; Results.Reset(); }},
		{TEXT("Clear"), [this]() { Facilities.Reset(); Results.Reset(); }}}, 2);
	Actions(MoveTemp(Choices));
	if (Targets.IsEmpty()) { return; }
	TArray<FName> Methods;
	for (const auto& Target : Targets)
	{
		const auto& Site = Target.Building;
		FString Detail = FString::Printf(TEXT("%s  #%s   ·   %s%s\nJobs %d/%d  (tech %d/%d)"),
			*SiteName(Target.Body, Target.Tile), *ShortId(Site.BuildingId), *Site.ActiveMethodId.ToString(),
			*Reason(Site.BlockReason), Site.AssignedWorkers, Site.RequiredWorkers, Site.AssignedTechnicians, Site.RequiredTechnicians);
		if (Site.ExpansionRemainingSec > 0.0)
		{
			Detail += FString::Printf(TEXT("\nConstruction  %.1f s left"), Site.ExpansionRemainingSec);
		}
		else if (Dashboard.bIndustrialEconomy)
		{
			double Duration = 0;
			const auto Cost = UCosmColonySubsystem::IndustryCost(*Definition, Site.Scale, Duration);
			FString Issue;
			const bool bReady = Economy()->CanExpandBuilding(Target.Body, Site.BuildingId, Issue);
			Detail += FString::Printf(TEXT("\nExpand  %.0f s   ·   %s\n%s"), Duration, *Units(Cost),
				bReady ? TEXT("Ready to expand") : *Issue);
		}
		for (FName Id : Site.AvailableMethodIds)
		{
			if (Id == Site.ActiveMethodId) { continue; }
			FCosmMethodPreview Change;
			if (!Economy()->PreviewProductionMethod(Target.Body, Site.BuildingId, Id, Change)) { continue; }
			Methods.AddUnique(Id);
			Detail += FString::Printf(TEXT("\n→ %s   jobs %+d   tech %+d   power draw %+.2f/s%s\n%s  →  %s /s at full staff"),
				*Id.ToString(), Change.WorkerDelta, Change.TechnicianDelta, Change.PowerDelta, *Reason(Change.BlockReason),
				*Units(Definition->GetEffectiveConsumption(Id), Site.Scale),
				*Units(Definition->GetEffectiveProduction(Id), Site.Scale));
			if (Change.ResearchRequired > 0.)
			{
				Detail += FString::Printf(TEXT("\nCivilization research %.1f / %.1f  ·  %.1f still needed"),
					Change.ResearchAvailable, Change.ResearchRequired,
					FMath::Max(0., Change.ResearchRequired - Change.ResearchAvailable));
			}
		}
		Text(Detail, Site.BlockReason != ECosmBlockReason::None);
	}
	Heading(FString::Printf(TEXT("APPLY TO %d SELECTED"), Targets.Num()));
	if (Dashboard.bIndustrialEconomy)
	{
		Actions({{TEXT("Expand each by one level"), [this, Targets]() { Apply(Targets, NAME_None, true, 0); }}});
	}
	Actions({{TEXT("Priority −1"), [this, Targets]() { Apply(Targets, NAME_None, false, -1); }},
		{TEXT("Priority +1"), [this, Targets]() { Apply(Targets, NAME_None, false, 1); }}}, 2);
	for (FName Id : Methods)
	{
		Actions({{TEXT("Approve  ·  ") + Id.ToString(), [this, Targets, Id]() { Apply(Targets, Id, false, 0); }}});
	}
	for (const auto& Result : Results) { Text(Result); }
}

void FCosmColonyManagement::Apply(const TArray<FSite>& Targets, FName Method, bool bExpand, int32 Priority)
{
	using namespace CosmManagement;
	Results.Reset();
	int32 Accepted = 0;
	for (const auto& Target : Targets)
	{
		const auto& Site = Target.Building;
		FString Error;
		bool bOk;
		if (bExpand) { bOk = Economy()->ExpandBuilding(Target.Body, Site.BuildingId, Error); }
		else if (!Method.IsNone())
		{
			bOk = Economy()->SetBuildingProductionMethod(Target.Body, Site.BuildingId, Method, Error);
		}
		else
		{
			bOk = Economy()->SetBuildingJobPolicy(Target.Body, Site.BuildingId, Site.Priority + Priority,
				Site.LockedWorkers, Site.MaxWorkersCap, Error);
		}
		Accepted += bOk ? 1 : 0;
		Results.Add(FString::Printf(TEXT("%s  #%s  ·  %s"), *SiteName(Target.Body, Target.Tile),
			*ShortId(Site.BuildingId), bOk ? TEXT("OK") : *Error));
	}
	View()->SetStatus(FString::Printf(TEXT("%d of %d accepted. See site results below."), Accepted, Targets.Num()));
}

void FCosmColonyManagement::SetPolicy(const FCosmIndustrialPolicy& Policy)
{
	FString Error;
	Economy()->SetIndustrialPolicy(LastBody, Dashboard.SelectedColonyId, Policy, Error);
	Report(Error, TEXT("Colony policy updated"));
}

void FCosmColonyManagement::Delegation()
{
	using namespace CosmManagement;
	Heading(TEXT("DELEGATION  ·  LOCAL AUTHORITY"));
	TArray<FAction> Buttons;
	auto Add = [&](const TCHAR* Name, ECosmDelegationDomain Domain, bool bVerified, bool FCosmColonyDashboardView::* Flag)
	{
		Buttons.Add({FString::Printf(TEXT("%s   %s"), Name, AutoLabel(bVerified, Dashboard.*Flag)),
			[this, Domain, Flag]() { Screen.OnToggleDelegation(Domain, Flag); }, Dashboard.*Flag});
	};
	Add(TEXT("Build"), ECosmDelegationDomain::Construction, Dashboard.bConstructionVerified, &FCosmColonyDashboardView::bConstructionDelegated);
	Add(TEXT("Jobs"), ECosmDelegationDomain::Jobs, Dashboard.bJobsVerified, &FCosmColonyDashboardView::bJobsDelegated);
	Add(TEXT("Freight"), ECosmDelegationDomain::Freight, Dashboard.bFreightVerified, &FCosmColonyDashboardView::bFreightDelegated);
	if (Dashboard.bIndustrialEconomy)
	{
		Add(TEXT("Migration"), ECosmDelegationDomain::Migration, Dashboard.bMigrationVerified, &FCosmColonyDashboardView::bMigrationDelegated);
	}
	Actions(MoveTemp(Buttons), 2);
	Text(TEXT("Unlock by building, locking a job or completing a manual delivery. A new route needs its own proof."));
	if (Dashboard.bConstructionDelegated || !Dashboard.NextDelegatedBuildId.IsNone())
	{
		Text(TEXT("Next build  ") + Dashboard.NextDelegatedBuildId.ToString() + Reason(Dashboard.NextBuildBlockReason));
	}
}


void FCosmColonyManagement::ColonyDetails()
{
	using namespace CosmManagement;
	const auto* Tile = Economy()->GetTileState(View()->GetPlanet(), LastTile.CellIndex);
	if (!LastTile.IsValid()) { Text(TEXT("Click a district to inspect it.")); return; }
	if (Dashboard.SelectedColonyId.IsNone() || !Dashboard.bIndustrialEconomy)
	{
		Actions({{TEXT("Claim adjacent tile"), [this]() { Screen.OnClaim(); }},
			{TEXT("Design route"), [this]() { Open(EPage::Transport); }}}, 2);
	}
	if (!Dashboard.SelectedColonyId.IsNone() && !Dashboard.bIndustrialEconomy)
	{
		Content->AddSlot().AutoHeight()[Screen.MakeBuildingCatalog()];
	}
	FCosmTileAttributes Info;
	if (Economy()->GetTileAttributes(View()->GetPlanet(), LastTile.CellIndex, Info))
	{
		Text(FString::Printf(TEXT("%s · %s   %.1f °C   ·   moisture %.2f\nBuildable %.0f%%   ·   habitability %.0f%%\n")
			TEXT("Elevation %.0f m   ·   relief %.0f m"),
			*StaticEnum<ECosmTileTerrain>()->GetNameStringByValue(int64(Info.Terrain)), *Info.BiomeId.ToString(),
			Info.TempC, Info.Moisture, Info.BuildableFraction * 100, Info.Habitability * 100, Info.MeanHeightM, Info.ReliefM));
		if (Career() && !Career()->IsSurveyed(LastBody, LastTile))
		{
			Text(TEXT("Deposits hidden · orbital survey required"));
		}
		else
		{
			FString Deposits;
			for (const auto& Deposit : Info.Deposits)
			{
				const auto* Left = Tile ? Tile->DepositRemaining.Find(Deposit.ResourceId) : nullptr;
				Deposits += FString::Printf(TEXT("%s   %.0f left   ·   grade %.0f%%\n"), *Deposit.ResourceId.ToString(),
					Left ? *Left : Deposit.ReserveUnits, Deposit.Grade * 100.0);
			}
			Text(Deposits.IsEmpty() ? TEXT("No deposits") : Deposits.TrimEnd());
		}
	}
	if (!Tile || Dashboard.SelectedColonyId.IsNone()) { return; }

	const auto& Pop = Dashboard.Population;
	Heading(TEXT("PEOPLE  ·  COLONY TOTALS"));
	Text(FString::Printf(TEXT("%d residents  /  %d beds   ·   %d beds held\nEmployable %d   ·   %d free   ·   %d/%d jobs filled"),
		Pop.ResidentPop, Dashboard.HousingCapacity, Pop.ReservedArrivalBerths, Pop.EmployablePop,
		Dashboard.FreeWorkers, Dashboard.AssignedWorkers, Dashboard.TotalJobSlots));
	if (Dashboard.bIndustrialEconomy)
	{
		if (Dashboard.bLifeSupportShortage)
		{
			Text(TEXT("Emergency supply · restore air, water and food. Limit optional factories or request imports."), true);
		}
		Text(FString::Printf(TEXT("%s   ·   supply %.0f%%   ·   comfort %.0f%%\n%d technicians   ·   training %.0f%%\n")
			TEXT("%d minors   ·   %d recruited   ·   next recruit %.0f%%"),
			Living[FMath::Min<int32>(Pop.LivingStandard, 4)], Pop.SupplyScore * 100, Pop.ComfortScore * 100,
			Pop.Technicians, Pop.TrainingProgress * 100, Pop.MaturityEconomySec.Num(), Pop.Recruited,
			Pop.RecruitmentProgress * 100), Pop.LivingStandard == 0);
	}
	Heading(TEXT("POLICIES  ·  CLICK TO CHANGE"));
	const auto Role = int32(Dashboard.Designation);
	Actions({{FString::Printf(TEXT("Role   ·   %s"), Designations[FMath::Clamp(Role, 0, 7)]), [this, Role]()
	{
		FString Error;
		const int32 Count = Dashboard.bIndustrialEconomy ? UE_ARRAY_COUNT(Designations) : 3;
		Economy()->SetColonyDesignation(LastBody, Dashboard.SelectedColonyId,
			static_cast<ECosmColonyDesignation>((Role + 1) % Count), Error);
		Report(Error, TEXT("Development role updated"));
	}}, {TEXT("District   ·   ") + StaticEnum<ECosmDistrictSpecialization>()->GetNameStringByValue(int64(Dashboard.DistrictSpecialization)),
		[this]() { Screen.OnCycleSpecialization(); }}}, 2);
	if (Dashboard.bIndustrialEconomy)
	{
		TArray<FAction> Options;
		auto PolicyButton = [&](const TCHAR* Name, uint8 FCosmIndustrialPolicy::* Field, TArray<FString> Values)
		{
			const int32 Current = Dashboard.Industry.*Field;
			Options.Add({FString(Name) + TEXT("   ·   ") + Values[Current % Values.Num()],
				[this, Field, Count = Values.Num()]()
				{
					auto Next = Dashboard.Industry;
					Next.*Field = uint8((Next.*Field + 1) % Count);
					SetPolicy(Next);
				}});
		};
		PolicyButton(TEXT("Growth"), &FCosmIndustrialPolicy::Growth, {TEXT("Hold"), TEXT("Steady"), TEXT("Rapid"), TEXT("Priority")});
		PolicyButton(TEXT("Migration"), &FCosmIndustrialPolicy::Migration, {TEXT("Restrict"), TEXT("Natural"), TEXT("Recruit"), TEXT("Skilled")});
		PolicyButton(TEXT("Reserve"), &FCosmIndustrialPolicy::Reserve, {TEXT("Low"), TEXT("Standard"), TEXT("High"), TEXT("Strategic")});
		PolicyButton(TEXT("Education"), &FCosmIndustrialPolicy::Education, {TEXT("Basic"), TEXT("Standard"), TEXT("Focus")});
		Actions(MoveTemp(Options), 2);
	}
	Delegation();
	if (Dashboard.bIndustrialEconomy) { Content->AddSlot().AutoHeight()[Screen.MakeBuildingCatalog()]; }
	Heading(TEXT("JOBS  ·  DISTRICT FACILITIES"));
	for (const auto& Site : Dashboard.DistrictBuildings)
	{
		Text(FString::Printf(TEXT("%s ×%d   #%s   ·   %s%s\nJobs %d/%d  (tech %d/%d)   ·   locked %d   ·   cap %s"),
			*Site.DisplayName.ToString(), Site.Scale, *ShortId(Site.BuildingId), *Site.ActiveMethodId.ToString(),
			*Reason(Site.BlockReason), Site.AssignedWorkers, Site.RequiredWorkers, Site.AssignedTechnicians,
			Site.RequiredTechnicians, Site.LockedWorkers, Site.MaxWorkersCap < 0 ? TEXT("all") : *FString::FromInt(Site.MaxWorkersCap)),
			Site.BlockReason != ECosmBlockReason::None);
		const double Remaining = BuildRemaining(View()->GetWorld()->GetSubsystem<UCosmBuildManager>(), Site);
		if (Remaining > 0.0)
		{
			Text(FString::Printf(TEXT("%.1f s remaining"), Remaining));
			AddWait(NowSec() + Remaining, Site.DisplayName.ToString());
		}
		TArray<FAction> Controls;
		if (Dashboard.bIndustrialEconomy && Site.DefinitionId == TEXT("TransportLauncher")
			&& Site.LockedWorkers > 0 && Site.AssignedWorkers == 0 && Site.MaxWorkersCap != 0)
		{
			Text(TEXT("Regional dispatch can borrow an operator for 1 s, pausing their regular job."));
		}
		if (Site.RequiredWorkers > 0)
		{
			auto SubmitJobs = [this, Site](int32 Lock, int32 Cap)
			{
				FString Error;
				if (Economy()->SetBuildingJobPolicy(LastBody, Site.BuildingId, Site.Priority, Lock, Cap, Error) && Lock > 0)
				{
					Economy()->RecordDelegationVerification(LastBody, ECosmDelegationDomain::Jobs,
						Dashboard.SelectedColonyId, Site.BuildingId);
				}
				Report(Error, TEXT("Job assignment updated"));
			};
			const int32 Cap = Site.MaxWorkersCap < 0 ? Site.RequiredWorkers : FMath::Min(Site.RequiredWorkers, Site.MaxWorkersCap);
			Controls.Add({Site.LockedWorkers ? TEXT("Unlock") : TEXT("Lock"), [SubmitJobs, Site, Cap]()
			{
				SubmitJobs(Site.LockedWorkers ? 0 : Cap, Site.MaxWorkersCap);
			}});
			Controls.Add({TEXT("Cap −"), [SubmitJobs, Site, Cap]()
			{
				const int32 Next = FMath::Max(0, Cap - 1);
				SubmitJobs(FMath::Min(Site.LockedWorkers, Next), Next);
			}});
			Controls.Add({TEXT("Cap +"), [SubmitJobs, Site, Cap]()
			{
				SubmitJobs(Site.LockedWorkers, Cap + 1 >= Site.RequiredWorkers ? -1 : Cap + 1);
			}});
		}
		Controls.Add({TEXT("Manage"), [this, Id = Site.BuildingId, Def = Site.DefinitionId]()
		{
			Industry = Def;
			Quote.Reset();
			Facilities.Reset();
			Facilities.Add(Id);
			Results.Reset();
			Open(EPage::Economy);
		}});
		const int32 Columns = Controls.Num();
		Actions(MoveTemp(Controls), Columns);
	}
	Heading(TEXT("STOCK  ·  ON HAND / CAPACITY"));
	for (const auto& Flow : Dashboard.ResourceFlows)
	{
		Actions({{FString::Printf(TEXT("%s   %.2f / %.2f   ·   %.2f available"), *Flow.ResourceId.ToString(),
			Flow.OnHand, Flow.Capacity, Flow.Available), [this, Id = Flow.ResourceId]()
			{
				SelectResource(Id);
				Open(EPage::Economy);
			}}});
	}
}


void FCosmColonyManagement::Transport()
{
	using namespace CosmManagement;
	const auto* Body = Economy()->FindBodyState(LastBody);
	const auto* Tile = Body ? Body->Tiles.Find(LastTile) : nullptr;
	Goods(true);
	const double UnitKg = UCosmColonySubsystem::ResourceMassKg(Resource);
	if (UnitKg <= 0.0) { Text(TEXT("Select physical cargo. Power and research stay local."), true); }
	else if (Tile && Dashboard.bIndustrialEconomy)
	{
		static const TCHAR* Modes[] = {TEXT("Balance"), TEXT("Import first"), TEXT("Export first"), TEXT("Retain"), TEXT("Forbidden")};
		const auto Current = Dashboard.Industry.Trade.FindRef(Resource);
		const double Floor = Tile->LocalReserveFloors.FindRef(Resource);
		Text(FString::Printf(TEXT("%s  ·  %.1f kg per unit  ·  %.2f exportable\nLocal reserve floor %.2f"),
			*Resource.ToString(), UnitKg, Economy()->GetExportableStock(LastBody, LastTile, Resource), Floor));
		Actions({{TEXT("Trade   ·   ") + FString(Modes[FMath::Min<int32>(int32(Current), 4)]), [this, Current]()
		{
			auto Policy = Dashboard.Industry;
			Policy.Trade.Add(Resource, static_cast<ECosmTradePolicy>((int32(Current) + 1) % UE_ARRAY_COUNT(Modes)));
			SetPolicy(Policy);
		}}});
		auto SetFloor = [this](double Amount)
		{
			FString Error;
			Economy()->SetDistrictReserveFloor(View()->GetPlanet(), LastTile.CellIndex, Resource, Amount, Error);
			Report(Error, TEXT("District reserve updated"));
		};
		Actions({{TEXT("Floor −5"), [SetFloor, Floor]() { SetFloor(FMath::Max(0., Floor - 5.)); }},
			{TEXT("Floor +5"), [SetFloor, Floor]() { SetFloor(Floor + 5.); }},
			{TEXT("Clear floor"), [SetFloor]() { SetFloor(0.); }}}, 3);
	}

	if (Career() && Career()->IsIndustrial()) { SpaceRoutes(); }
	Heading(TEXT("REGIONAL FREIGHT  ·  ONE WAY"));
	if (Tile && !Tile->ColonyId.IsNone() && UnitKg > 0.0)
	{
		Text(FString::Printf(TEXT("From H%d  ·  20 %s per manual batch\n%.0f kg shared payload   ·   10 s trip   ·   20 s cycle"),
			LastTile.CellIndex, *Resource.ToString(), 20 * UnitKg));
		if (Dashboard.bIndustrialEconomy)
		{
			Text(TEXT("Both depots require staff and power. A locked depot can borrow an operator for 1 s, pausing mining or another regular job."));
		}
		for (const auto& Settlement : Body->Colonies)
		{
			for (const auto& To : Settlement.Tiles)
			{
				if (LastTile == To || Body->FreightLanes.ContainsByPredicate([&](const auto& Lane)
					{ return Lane.From == LastTile && Lane.To == To && Lane.ResourceId == Resource; })) { continue; }
				Actions({{FString::Printf(TEXT("New lane  →  H%d   ·   %s"), To.CellIndex, *Settlement.ColonyId.ToString()),
					[this, To]()
					{
						FGuid Id;
						FString Error;
						Economy()->CreateFreightLane(View()->GetPlanet(), LastTile, To, Resource, 20., 10., 20., 0., Id, Error);
						Report(Error, TEXT("Regional freight lane created"));
					}}});
			}
		}
	}
	if (!Body || Dashboard.DistrictCount < 2) { Text(TEXT("Settle another district to connect two depots.")); }
	for (const auto& Lane : Dashboard.FreightLanes)
	{
		const FGuid Id = Lane.LaneId;
		Text(FString::Printf(TEXT("H%d → H%d  ·  %g %s   ·   %.1f s\n%s   ·   %g in transit%s"),
			Lane.From.CellIndex, Lane.To.CellIndex, Lane.BatchSize, *Lane.ResourceId.ToString(), Lane.LatencySec,
			Lane.bVerified ? TEXT("Verified") : TEXT("Manual delivery required"), Lane.InTransitAmount,
			*Reason(Lane.LastBlockReason)), Lane.LastBlockReason != ECosmBlockReason::None);
		Actions({{TEXT("Send batch"), [this, Id]()
		{
			FGuid Batch;
			FString Error;
			ECosmBlockReason Block = ECosmBlockReason::None;
			Economy()->DispatchFreightBatch(LastBody, Id, true, Batch, Block, Error);
			Report(Error + CosmManagement::Reason(Block), TEXT("Sent batch #") + CosmManagement::ShortId(Batch));
		}}, {Lane.bAutoEnabled ? TEXT("Pause automatic") : TEXT("Enable automatic"),
			[this, Id, bEnable = !Lane.bAutoEnabled]()
			{
				FString Error;
				Economy()->SetFreightLaneAuto(LastBody, Id, bEnable, Error);
				Report(Error, bEnable ? TEXT("Automatic freight active") : TEXT("Future dispatches paused"));
			}, Lane.bAutoEnabled}}, 2);
	}
	if (Body)
	{
		for (const auto& Batch : Body->FreightBatches)
		{
			const double Eta = Batch.ArriveEconomySec - Body->EconomyTimeSec;
			Text(FString::Printf(TEXT("#%s  H%d → H%d  ·  %.2f %s  ·  %s"), *ShortId(Batch.BatchId),
				Batch.From.CellIndex, Batch.To.CellIndex, Batch.Amount, *Batch.ResourceId.ToString(),
				Eta > 0 ? *FString::Printf(TEXT("%.1f s"), Eta) : TEXT("Awaiting room")), Eta <= 0);
			AddWait(NowSec() + Eta, TEXT("freight #") + ShortId(Batch.BatchId));
		}
	}

	Heading(TEXT("SURFACE ROUTES"));
	Text(View()->IsRouteMode() ? FString::Printf(TEXT("Select adjacent districts. Path length %d"), View()->GetRoutePath().Num())
		: TEXT("Start on a claimed tile and follow adjacent tiles."));
	Actions({{View()->IsRouteMode() ? TEXT("End mode") : TEXT("Route mode"), [this]()
		{
			if (View()->IsDistrictFocus()) { View()->FocusPlanetOverview(); }
			Screen.OnRouteToggle();
		}}, {TEXT("Confirm route"), [this]() { Screen.OnRouteConfirm(); }},
		{TEXT("Clear"), [this]() { Screen.OnRouteClear(); }}}, 3);
	if (Body)
	{
		for (const auto& Route : Body->Routes)
		{
			Text(FString::Printf(TEXT("H%d ↔ H%d   ·   %.2f/s   ·   %.1f s  %s"), Route.From.CellIndex, Route.To.CellIndex,
				Route.CapacityPerSec, Route.LatencySec, Route.bEnabled ? TEXT("") : TEXT("Paused")));
		}
		for (const auto& Batch : Body->Shipments)
		{
			const double Eta = Batch.ArriveUniverseSec - Body->EconomyTimeSec;
			Text(FString::Printf(TEXT("H%d → H%d   ·   %.2f %s   ·   %.1f s"), Batch.From.CellIndex,
				Batch.To.CellIndex, Batch.Amount, *Batch.ResourceId.ToString(), FMath::Max(0., Eta)), Eta <= 0);
		}
	}
}

void FCosmColonyManagement::SpaceRoutes()
{
	using namespace CosmManagement;
	auto* Lines = View()->GetWorld()->GetSubsystem<UCosmInterbodySubsystem>();
	if (!Lines) { return; }
	const auto& State = Lines->GetState();
	Heading(TEXT("SPACE  ·  PASSENGERS & CARGO"));
	Text(TEXT("Fly and unload once per direction. Enable freight or migration at the origin for scheduled flights."));
	for (const auto& Route : State.Routes)
	{
		const auto& Proof = Route.Proof;
		const FGuid Id = Route.RouteId;
		Heading(SiteName(Proof.FromBody, Proof.From) + TEXT("  →  ") + SiteName(Proof.ToBody, Route.To));
		Text(FString::Printf(TEXT("#%s   ·   %s\n%.1f kg payload  ·  %d/%d seats   ·   %.1f s\n")
			TEXT("%.1f kg fuel used  ·  %s  ·  %d recovered\nVerified  %s\nDelivered  %s   ·   %d passengers"),
			*ShortId(Id), *Proof.Design, Proof.PayloadKg, Proof.Crew, Proof.Seats, Route.DurationSec,
			Route.UsedFuelKg, Proof.bReusable ? TEXT("Reusable") : TEXT("Expendable"), Route.RecoveredHulls,
			*Units(Proof.Cargo), *Units(Route.Delivered), Route.DeliveredCrew));
		Text(TEXT("Provisions  ") + Units(Proof.Provisions) + TEXT("\nHardware  ") + Units(Proof.BuildCost));
		Text(Route.Status, !Route.bEnabled);
		if (Route.NextDepartureSec > NowSec())
		{
			Text(FString::Printf(TEXT("Turnaround   %.1f s"), Route.NextDepartureSec - NowSec()));
		}
		if (Route.bInterplanetary && (Route.NextWindowSec <= NowSec() || Route.NextWindowSec == MAX_dbl))
		{
			Text(TEXT("No later window confirmed. Recheck at dispatch."));
		}
		AddWait(Route.NextWindowSec, TEXT("window #") + ShortId(Id));
		Actions({{TEXT("Dispatch"), [this, Lines, Id]()
		{
			FString Error;
			Lines->Dispatch(Id, Error);
			Report(Error, TEXT("Transport dispatched"));
		}}, {Route.bEnabled ? TEXT("Pause") : TEXT("Use design"), [this, Lines, Id, bEnable = !Route.bEnabled]()
		{
			FString Error;
			Lines->SetEnabled(Id, bEnable, Error);
			Report(Error, bEnable ? TEXT("Selected proof for future departures") : TEXT("Departures paused"));
		}, Route.bEnabled}, {TEXT("Origin"), [this, Body = Proof.FromBody, Tile = Proof.From]()
		{
			ChooseDistrict(Body, Tile);
			Open(EPage::Colony);
		}}}, 3);
	}
	for (const auto& Trip : State.Trips)
	{
		Text(FString::Printf(TEXT("#%s  %s → %s   ·   remaining %s\n%d passengers (%d tech)   ·   %s"),
			*ShortId(Trip.TripId), *Trip.Load.FromBody.ToString(), *Trip.Load.ToBody.ToString(),
			*Units(Trip.Remaining), Trip.Passengers, Trip.Technicians, *Trip.Status), Trip.ArriveSec <= NowSec());
		AddWait(Trip.ArriveSec > NowSec() ? Trip.ArriveSec : Trip.RetrySec, TEXT("arrival #") + ShortId(Trip.TripId));
	}
	for (const auto& Flight : State.Flights)
	{
		Text(FString::Printf(TEXT("In flight #%s   ·   %s → %s\n%s   ·   %d crew"), *ShortId(Flight.FlightId),
			*Flight.FromBody.ToString(), *Flight.ToBody.ToString(), *Units(Flight.Cargo), Flight.Crew));
	}
	for (int32 Index = State.Receipts.Num() - 1; Index >= FMath::Max(0, State.Receipts.Num() - 3); --Index)
	{
		const auto& Receipt = State.Receipts[Index];
		Text(FString::Printf(TEXT("Unloaded #%s   ·   %s → %s   ·   %s   ·   %d people"),
			*ShortId(Receipt.TripId), *Receipt.Load.FromBody.ToString(), *Receipt.Load.ToBody.ToString(),
			*Units(Receipt.Load.Cargo), Receipt.Load.Crew));
	}

	Heading(TEXT("NEXT PHYSICAL FLIGHT"));
	Text(State.LoadResource.IsNone() ? TEXT("Default cargo for destination") :
		FString::Printf(TEXT("Planned  %g %s"), State.LoadUnits, *State.LoadResource.ToString()));
	if (UCosmColonySubsystem::ResourceMassKg(Resource) > 0.0)
	{
		Actions({{TEXT("−1"), [this]() { LoadSize = FMath::Max(1, LoadSize - 1); }},
			{TEXT("+1"), [this]() { LoadSize = FMath::Min(10000, LoadSize + 1); }},
			{TEXT("+10"), [this]() { LoadSize = FMath::Min(10000, LoadSize + 10); }}}, 3);
		Actions({{FString::Printf(TEXT("Request %d %s   ·   %.1f kg"), LoadSize, *Resource.ToString(),
			LoadSize * UCosmColonySubsystem::ResourceMassKg(Resource)), [this, Lines]()
			{
				FString Error;
				Lines->SetLoad(Resource, LoadSize, Error);
				Report(Error, TEXT("Requested cargo for next flight"));
			}}});
	}
	Actions({{TEXT("Reset cargo"), [this, Lines]()
	{
		FString Error;
		Lines->SetLoad(NAME_None, 0, Error);
		Report(Error, TEXT("Using default destination cargo"));
	}}, {TEXT("Open VAB"), [this]() { if (auto* PC = Screen.Controller.Get()) { PC->CosmVabEditor(); } }}}, 2);
}
