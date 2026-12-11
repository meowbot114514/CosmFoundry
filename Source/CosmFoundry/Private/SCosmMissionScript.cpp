#include "SCosmMissionScript.h"

#include "CosmFlightControlSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

const FCosmMissionScript* SCosmMissionScript::Mission() const
{
	AVessel* Ship = Vessel.Get(nullptr);
	if (!IsValid(Ship)) { return nullptr; }
	const auto& State = Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Ship);
	return State.Mission ? &State.Mission.GetValue() : nullptr;
}

FText SCosmMissionScript::SourceText() const
{
	const AVessel* Ship = Vessel.Get(nullptr);
	if (!IsValid(Ship)) { return FText::GetEmpty(); }
	if (const FText* Draft = Drafts.Find(Ship->GetPersistentId())) { return *Draft; }
	const FCosmMissionScript* Saved = Mission();
	return Saved ? FText::FromString(Saved->Source) : FText::GetEmpty();
}

void SCosmMissionScript::Construct(const FArguments& Args)
{
	Vessel = Args._Vessel;
	ChildSlot[SNew(SExpandableArea).InitiallyCollapsed(true).HeaderPadding(FMargin(3, 2))
		.HeaderContent()[SNew(STextBlock).Text(FText::FromString(TEXT("MISSION SCRIPT")))]
		.BodyContent()[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).MinDesiredHeight(74).MaxDesiredHeight(160)
				[SNew(SMultiLineEditableTextBox).Text(this, &SCosmMissionScript::SourceText)
					.HintText(FText::FromString(TEXT("RECORD ON\nWAIT 10\nRECORD OFF")))
					.ToolTipText(FText::FromString(TEXT("One per line: WAIT seconds, RECORD ON/OFF, APOAPSIS km, PERIAPSIS km, INCLINATION deg, CIRCULARIZE AP/PE, TRANSFER body, STAGE")))
					.IsReadOnly_Lambda([this]() { const auto* M = Mission(); return M && M->IsRunning(); })
					.OnTextChanged_Lambda([this](const FText& Text)
					{
						if (AVessel* Ship = Vessel.Get(nullptr)) { Drafts.Add(Ship->GetPersistentId(), Text); }
						Error.Reset();
					})]]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).Text(FText::FromString(TEXT("RUN SCRIPT")))
					.IsFocusable(false).OnClicked_Lambda([this]()
					{
						if (AVessel* Ship = Vessel.Get(nullptr))
						{
							ErrorVessel = Ship->GetPersistentId();
							Error.Reset();
							Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->StartMissionScript(*Ship, SourceText().ToString(), Error);
						}
						return FReply::Handled();
					})]
				+ SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).Text(FText::FromString(TEXT("STOP SCRIPT")))
					.IsFocusable(false).OnClicked_Lambda([this]()
					{
						if (AVessel* Ship = Vessel.Get(nullptr)) { Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->CancelMissionScript(*Ship); }
						Error.Reset();
						return FReply::Handled();
					})]]
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
			{
				const AVessel* Ship = Vessel.Get(nullptr);
				if (Ship && ErrorVessel == Ship->GetPersistentId() && !Error.IsEmpty()) { return FText::FromString(Error); }
				const auto* M = Mission();
				return M ? FText::FromString(M->Describe()) : FText::GetEmpty();
			})]]];
}
