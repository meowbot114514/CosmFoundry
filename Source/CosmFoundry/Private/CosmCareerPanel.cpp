#include "CosmCareerPanel.h"

#include "CosmCareerSubsystem.h"
#include "CosmColonySubsystem.h"
#include "CosmPlayerController.h"
#include "CosmVesselActor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace CosmProgramPanel
{
	const FName BaseBody(TEXT("Foundry-1"));
	FString Readout(const UCosmCareerSubsystem& Program)
	{
		const auto& State = Program.GetState();
		const auto* Colony = Program.GetWorld()->GetSubsystem<UCosmColonySubsystem>();
		if (!Colony) { return {}; }
		if (Program.HasIndustrialLaunch())
		{
			const auto* Tile = Colony->FindBodyState(BaseBody);
			const auto* Pad = Tile ? Tile->Tiles.Find(State.Home) : nullptr;
			return FString::Printf(TEXT("Parts %.0f    Precision %.1f    Propellant %.2f t    Lunar kits %.2f"),
				Colony->GetTileAvailableStock(BaseBody, State.Home, TEXT("Parts")),
				Colony->GetTileAvailableStock(BaseBody, State.Home, TEXT("PrecisionParts")),
				Colony->GetTileAvailableStock(BaseBody, State.Home, TEXT("Propellant")),
				State.bLocalDeepSpaceLaunch ? State.LaunchedLunarPrecision : (Pad ? Pad->ProjectLunarPrecision : 0.));
		}
		return FString::Printf(TEXT("Kits %d    Research %.0f (+%.0f)    Water %.0f    Parts %.0f"),
			State.Kits, Colony->GetTileAvailableStock(BaseBody, State.Home, TEXT("Research")), State.MissionCredit,
			Colony->GetTileAvailableStock(BaseBody, State.Home, TEXT("Water")),
			Colony->GetTileAvailableStock(BaseBody, State.Home, TEXT("Parts")));
	}
}

FString UCosmCareerSubsystem::GetObjective() const
{
	using Stage = ECosmCareerStage;
	switch (State.Stage)
	{
	case Stage::Atmosphere:
		return TEXT("01   Sounding flight\nB   Hangar   /   LAUNCH   /   Hold W to climb past 10 km. The stock instrument transmits automatically.");
	case Stage::OrbitalResearch:
		return TEXT("02   Analyze atmospheric data\nThe home laboratory produces Research. Spend 20 to unlock orbital surveying.");
	case Stage::Survey:
		return TEXT("03   Orbital survey\nLaunch a new science flight. Use 0 for ascent guidance. Keep periapsis above the atmosphere and transmit an ore scan.");
	case Stage::ExpeditionResearch:
		return TEXT("04   Design a landing package\nSpend 40 Research to unlock the expedition and remote freight.");
	case Stage::Expedition:
	{
		const FRotator Site = State.Survey.SiteDir.Rotation();
		return FString::Printf(TEXT("05   Settle district H%d\nLaunch a crew pod. Select SURVEY SITE in landing guidance (%.4f N, %.4f E). Deploy after safe contact."),
			State.Survey.District.CellIndex, Site.Pitch, Site.Yaw);
	}
	case Stage::ManualFreight:
		return TEXT("06   Prove the cargo route\nDispatch the first 20 Metal from the new mine. Check jobs and stock in the colony view.");
	case Stage::AutomaticFreight:
		return TEXT("07   Automate delivery\nEnable scheduled departures after the first cargo unloads.");
	case Stage::Manufacturing:
		return TEXT("08   Establish production\nAutomatic deliveries feed the factory. Monitor power and workers in the colony view.");
	case Stage::Relaunch:
		return TEXT("09   Local launch\nOpen B and launch using local Parts. Rise 100 m above the pad.");
	case Stage::Complete:
		if (!HasIndustrialLaunch()) { return TEXT("Program complete   /   Local supply chain online"); }
		if (!State.Settlements.Contains(TEXT("Dustmoon"))) { return TEXT("10   Beyond home   /   B > Destination > Dustmoon. Land a crew with cargo at a surveyed rare mineral deposit."); }
		if (!State.FirstLunarSupply.IsValid()) { return TEXT("11   Return minerals   /   Load the landed craft and fly to the home district."); }
		return State.bLocalDeepSpaceLaunch ? TEXT("Foundry-1 / Dustmoon supply chain online") :
			TEXT("12   Supply deep space   /   Manufacture precision parts, fund a project and launch.");
	default:
		return {};
	}
}

FString UCosmCareerSubsystem::GetActionLabel() const
{
	using Stage = ECosmCareerStage;
	switch (State.Stage)
	{
	case Stage::OrbitalResearch: return TEXT("Unlock survey");
	case Stage::ExpeditionResearch: return TEXT("Unlock expedition");
	case Stage::ManualFreight: return TEXT("Dispatch 20 Metal");
	case Stage::AutomaticFreight: return TEXT("Enable auto freight");
	case Stage::Expedition: if (bReadyToDeploy) { return TEXT("Deploy outpost"); } break;
	default: break;
	}
	if (HasIndustrialLaunch()) { return TransportAction(); }
	if (State.Stage == Stage::Complete || State.Stage == Stage::Manufacturing) { return {}; }
	if (State.FlightId.IsValid())
	{
		if (State.Stage == Stage::Atmosphere || State.Stage == Stage::Survey)
		{
			const auto& Data = State.Stage == Stage::Survey ? State.Survey : State.Atmosphere;
			if (Data.Transfer.IsInFlight() || Data.Received()) { return {}; }
			if (Data.Transfer.IsStarted()) { return TEXT("Release flight and discard data"); }
		}
		return TEXT("Release flight");
	}
	return !RequiresParts() && State.Kits == 0 ? TEXT("Buy kit   /   30 Research") : FString();
}

TSharedRef<SWidget> MakeCosmCareerPanel(UGameInstance& Instance)
{
	TWeakObjectPtr<UCosmCareerSubsystem> Program = Instance.GetSubsystem<UCosmCareerSubsystem>();
	const auto Text = [](auto GetString)
	{
		return [GetString]() { return FText::FromString(GetString()); };
	};
	return SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Top)
		.Padding(FMargin(0.f, 46.f, 0.f, 0.f))
		.Visibility_Lambda([Program]()
		{
			const UWorld* World = Program.IsValid() && Program->IsEnabled() ? Program->GetWorld() : nullptr;
			const auto* PC = World ? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
			return PC && !PC->IsVabMode() && !PC->IsColonyScreenOpen() && !PC->IsMapMode()
				? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
		})
		[
			SNew(SBox).WidthOverride(372.f).Visibility(EVisibility::SelfHitTestInvisible)
			[
				SNew(SBorder)
				.Visibility(EVisibility::SelfHitTestInvisible)
				.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
				.BorderBackgroundColor(FLinearColor(0.012f, 0.032f, 0.06f, 0.92f))
				.Padding(FMargin(14, 10))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).AutoWrapText(true)
						.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
						.Text_Lambda(Text([Program]() { return Program.IsValid() ? Program->GetObjective() : FString(); }))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.40f, 0.85f, 1.f)))
						.Text_Lambda(Text([Program]() { return Program.IsValid() && Program->GetWorld() ? CosmProgramPanel::Readout(*Program.Get()) : FString(); }))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
					[
						SNew(STextBlock).AutoWrapText(true)
						.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
						.ColorAndOpacity(FSlateColor(FLinearColor(1.f, 0.74f, 0.37f)))
						.Text_Lambda(Text([Program]() { return Program.IsValid() ? Program->GetStatus() : FString(); }))
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
					[
						SNew(SButton)
						.IsFocusable(false)
						.Visibility_Lambda([Program]() { return Program.IsValid() && !Program->GetActionLabel().IsEmpty()
							? EVisibility::Visible : EVisibility::Collapsed; })
						.Text_Lambda(Text([Program]() { return Program.IsValid() ? Program->GetActionLabel() : FString(); }))
						.OnClicked_Lambda([Program]()
						{
							if (Program.IsValid()) { Program->TakeAction(); }
							return FReply::Handled();
						})
					]
				]
			]
		];
}
