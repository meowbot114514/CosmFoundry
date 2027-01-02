#include "SCosmRcsControls.h"

#include "CosmFlightControlSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

void SCosmRcsControls::Construct(const FArguments& Args)
{
	Vessel = Args._Vessel;
	TSharedRef<SHorizontalBox> Buttons = SNew(SHorizontalBox);
	auto Pulse = [&](const TCHAR* Label, const FVector& Axis)
	{
		Buttons->AddSlot().FillWidth(1).Padding(1)[SNew(SButton).IsFocusable(false).ContentPadding(FMargin(2))
			.Text(FText::FromString(Label)).OnClicked_Lambda([this, Axis]()
			{
				AVessel* Ship = Vessel.Get(nullptr);
				if (Ship && !Ship->HasElectricalPower())
				{
					Message = FText::FromString(TEXT("RCS unavailable. Check hull and electrical power."));
					return FReply::Handled();
				}
				if (Ship && !Ship->IsRcsEnabled())
				{
					Message = FText::FromString(TEXT("RCS is off. Press R or click RCS ON in the flight HUD."));
					return FReply::Handled();
				}
				if (Ship && Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Ship).OwnsFlightControls())
				{
					Message = FText::FromString(TEXT("Stop automatic control to command an RCS pulse"));
					return FReply::Handled();
				}
				const bool bAccepted = Ship && Ship->RequestRcsPulse(Axis, 0.25, bBalance);
				Message = bAccepted ? FText::GetEmpty() : FText::FromString(TEXT("No fueled jets for this axis"));
				return FReply::Handled();
			})];
	};
	Pulse(TEXT("+X"), FVector::ForwardVector); Pulse(TEXT("−X"), -FVector::ForwardVector);
	Pulse(TEXT("+Y"), FVector::RightVector); Pulse(TEXT("−Y"), -FVector::RightVector);
	Pulse(TEXT("+Z"), FVector::UpVector); Pulse(TEXT("−Z"), -FVector::UpVector);
	ChildSlot[SNew(SExpandableArea).InitiallyCollapsed(true).HeaderPadding(FMargin(3, 2))
		.HeaderContent()[SNew(STextBlock).Text(FText::FromString(TEXT("RCS · TRANSLATION + ATTITUDE")))]
		.BodyContent()[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return bBalance ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bBalance = State == ECheckBoxState::Checked; })
				[SNew(STextBlock).Text(FText::FromString(TEXT("Balance about wet mass center")))]]
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(TEXT("A/D roll · Arrows steer · 0.25 s translation")))]
			+ SVerticalBox::Slot().AutoHeight()[Buttons]
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
			{
				const AVessel* Ship = Vessel.Get(nullptr);
				if (!Message.IsEmpty() || !Ship) { return Message; }
				const FCosmRcsSolution& Last = Ship->GetLastRcsOutput();
				return FText::FromString(FString::Printf(TEXT("Last pulse  %.0f N   %.1f N·m"), Last.ForceLocalN.Size(), Last.TorqueLocalNm.Size()));
			})]]];
}
