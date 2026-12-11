#include "SCosmRendezvousControls.h"

#include "CosmFlightControlSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SExpandableArea.h"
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
					.OnClicked_Lambda([this]() { if (auto* Ship = Vessel.Get(nullptr)) { Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->CancelRendezvous(*Ship); } Message.Reset(); return FReply::Handled(); })]
				+ SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).Text(FText::FromString(TEXT("UNDOCK"))).IsFocusable(false)
					.IsEnabled_Lambda([this]() { const auto* Ship = Vessel.Get(nullptr); return Ship && Ship->IsDocked(); })
					.OnClicked_Lambda([this]() { if (auto* Ship = Vessel.Get(nullptr); Ship && Ship->Undock()) { MessageOwner = Ship->GetPersistentId(); Message = TEXT("Ports released"); } return FReply::Handled(); })]]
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
