#include "SCosmRendezvousControls.h"

#include "CosmCommandAuthority.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

void SCosmRendezvousControls::Construct(const FArguments& Args)
{
	Vessel = Args._Vessel;
	Target = Args._Target;
	TSharedRef<SHorizontalBox> Starts = SNew(SHorizontalBox);
	auto AddStart = [&](const TCHAR* Label, bool bDock)
	{
		Starts->AddSlot().FillWidth(1).Padding(1)[SNew(SButton).Text(FText::FromString(Label)).IsFocusable(false)
			.OnClicked_Lambda([this, bDock]()
			{
				if (AVessel* Ship = Vessel.Get(nullptr))
				{
					Message.Reset();
					MessageOwner = Ship->GetPersistentId();
					Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->StartRendezvous(*Ship, Target.Get(nullptr), bDock, Message);
				}
				return FReply::Handled();
			})];
	};
	AddStart(TEXT("RENDEZVOUS"), false);
	AddStart(TEXT("AUTO DOCK"), true);
	ChildSlot[SNew(SExpandableArea).InitiallyCollapsed(true).HeaderPadding(FMargin(3, 2))
		.HeaderContent()[SNew(STextBlock).Text(FText::FromString(TEXT("RENDEZVOUS & DOCKING")))]
		.BodyContent()[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
			{
				const AVessel* Other = Target.Get(nullptr);
				return FText::FromString(Other ? FString::Printf(TEXT("Target  %s"), *Other->GetName()) : TEXT("Select a vessel on the map and set it as the target"));
			})]
			+ SVerticalBox::Slot().AutoHeight()[Starts]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).Text(FText::FromString(TEXT("STOP APPROACH"))).IsFocusable(false)
					.OnClicked_Lambda([this]()
					{
						if (AVessel* Ship = VesselForCommand())
						{
							Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->CancelRendezvous(*Ship);
							Message.Reset();
						}
						return FReply::Handled();
					})]
				+ SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).Text(FText::FromString(TEXT("UNDOCK"))).IsFocusable(false)
					.IsEnabled_Lambda([this]() { const auto* Ship = Vessel.Get(nullptr); return Ship && Ship->IsDocked(); })
					.OnClicked_Lambda([this]()
					{
						if (!VesselForCommand()) { return FReply::Handled(); }
						if (auto* Guest = SelectedGuest(); Guest && Guest->Undock())
						{
							MessageOwner = Vessel.Get(nullptr)->GetPersistentId();
							Message = TEXT("Selected port released");
							GuestId.Invalidate();
						}
						return FReply::Handled();
					})]]
			+ SVerticalBox::Slot().AutoHeight()[BuildTransferPanel()]
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
			{
				AVessel* Ship = Vessel.Get(nullptr);
				if (!Ship) { return FText::GetEmpty(); }
				if (MessageOwner == Ship->GetPersistentId() && !Message.IsEmpty()) { return FText::FromString(Message); }
				const auto& Task = Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Ship).Rendezvous;
				if (!Task) { return FText::GetEmpty(); }
				if (!Task->IsRunning()) { return FText::FromString(Task->Status); }
				static const TCHAR* const PhaseLabels[] = {TEXT("Departure maneuver"), TEXT("Coasting to encounter"),
					TEXT("Matching orbital velocity"), TEXT("Relative approach"), TEXT("Final port approach")};
				return FText::FromString(PhaseLabels[int32(Task->Phase)]);
			})]]];
}

AVessel* SCosmRendezvousControls::VesselForCommand()
{
	AVessel* Ship = Vessel.Get(nullptr);
	if (Ship && !CosmCommandAuthority::CanCommand(*Ship))
	{
		MessageOwner = Ship->GetPersistentId();
		Message = TEXT("No command link");
		return nullptr;
	}
	return Ship;
}

AVessel* SCosmRendezvousControls::SelectedGuest() const
{
	const AVessel* Ship = Vessel.Get(nullptr);
	if (!Ship || !Ship->IsDocked()) { return nullptr; }
	const auto Links = Ship->GetDockingJoints();
	if (Links.IsEmpty()) { return nullptr; }
	const auto* Selected = Links.FindByPredicate([this](const auto& Link) { return Link.GuestId == GuestId; });
	return Ship->GetDockGuest(Selected ? Selected->HostPort : Links.Last().HostPort);
}

FReply SCosmRendezvousControls::Transfer(bool bReceive, bool bFuel)
{
	auto* Ship = VesselForCommand();
	if (!Ship) { return FReply::Handled(); }
	auto* Other = SelectedGuest();
	auto& Source = bReceive && Other ? *Other : *Ship;
	auto& Destination = !bReceive && Other ? *Other : *Ship;
	const int32 Active = Ship->GetCurrentStage();
	int32 OtherStage = Other ? Other->GetCurrentStage() : INDEX_NONE;
	if (!Other)
	{
		const auto& Stages = Ship->GetStats().StageFuelCapacityKg;
		for (int32 I = Active + 1; I < Stages.Num(); ++I)
		{
			if (Stages[I] > 0.0) { OtherStage = I; break; }
		}
	}
	const double Moved = bFuel
		? Source.TransferFuelTo(Destination, bReceive ? OtherStage : Active, bReceive ? Active : OtherStage, 100.0)
		: Source.TransferChargeTo(Destination, 10.0);
	MessageOwner = Ship->GetPersistentId();
	Message = Moved > 0.0 ? FString::Printf(TEXT("Transferred %.2f %s"), Moved, bFuel ? TEXT("kg") : TEXT("EC"))
		: TEXT("No transfer. Check the source, destination capacity and hull condition.");
	return FReply::Handled();
}

TSharedRef<SWidget> SCosmRendezvousControls::BuildTransferPanel()
{
	auto Row = [this](bool bFuel)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).IsFocusable(false).ContentPadding(FMargin(2))
				.Text(FText::FromString(bFuel ? TEXT("TAKE 100 kg") : TEXT("TAKE 10 EC")))
				.OnClicked_Lambda([this, bFuel]() { return Transfer(true, bFuel); })]
			+ SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).IsFocusable(false).ContentPadding(FMargin(2))
				.Text(FText::FromString(bFuel ? TEXT("SEND 100 kg") : TEXT("SEND 10 EC")))
				.OnClicked_Lambda([this, bFuel]() { return Transfer(false, bFuel); })];
	};
	auto WhenDocked = [this]() { return SelectedGuest() ? EVisibility::Visible : EVisibility::Collapsed; };
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(1, 4)[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
		{
			const auto* Ship = Vessel.Get(nullptr);
			if (!Ship) { return FText::GetEmpty(); }
			const auto& Bus = Ship->GetElectricalBus();
			FString Summary = FString::Printf(TEXT("Active stage %.1f kg | %.1f / %.1f EC\nSolar +%.3f   Load -%.3f EC/s"),
				Ship->GetCurrentStageFuelKg(), Bus.ChargeEC, Bus.CapacityEC, Bus.GenerationECPerSec, Bus.DrawECPerSec);
			if (!Ship->CanOperateAfterDamage()) { Summary += TEXT("\nCommand or power unavailable"); }
			else if (!Ship->HasElectricalPower()) { Summary += TEXT("\nNo power. Restore sunlight or transfer charge."); }
			if (const auto* Guest = SelectedGuest())
			{
				Summary += FString::Printf(TEXT("\n%s | %.1f kg | %.1f EC"), *Guest->GetName(), Guest->GetCurrentStageFuelKg(), Guest->GetChargeEC());
			}
			else { Summary += TEXT("\nTransfer with the next tank stage"); }
			return FText::FromString(Summary);
		})]
		+ SVerticalBox::Slot().AutoHeight()[SNew(SButton).Visibility_Lambda(WhenDocked).IsFocusable(false)
			.Text(FText::FromString(TEXT("NEXT DOCKED VESSEL")))
			.OnClicked_Lambda([this]()
			{
				if (const auto* Current = SelectedGuest())
				{
					const auto Links = Vessel.Get(nullptr)->GetDockingJoints();
					const int32 I = Links.IndexOfByPredicate([Current](const auto& Link) { return Link.GuestId == Current->GetPersistentId(); });
					if (I != INDEX_NONE) { GuestId = Links[(I + 1) % Links.Num()].GuestId; }
					Message.Reset();
				}
				return FReply::Handled();
			})]
		+ SVerticalBox::Slot().AutoHeight()[Row(true)]
		+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).Visibility_Lambda(WhenDocked)[Row(false)]];
}
