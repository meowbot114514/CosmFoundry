#include "SCosmAircraftControls.h"

#include "CosmVesselActor.h"
#include "Input/Reply.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	enum EFA18DPanelAction : int32
	{
		ActionGear = 0, ActionFlaps, ActionBrake, ActionHook, ActionCanopy, ActionLadder, ActionWingFold
	};
}

TSharedRef<SWidget> SCosmAircraftControls::AddButton(const TCHAR* Label, int32 Action)
{
	return SNew(SButton)
		.IsFocusable(false)
		.ContentPadding(FMargin(4.0f, 2.0f))
		.OnClicked_Lambda([this, Action]()
		{
			if (AVessel* Ship = Vessel.Get(nullptr))
			{
				switch (Action)
				{
				case ActionGear: Ship->ToggleAircraftLandingGear(); break;
				case ActionFlaps: Ship->CycleAircraftFlaps(); break;
				case ActionBrake: Ship->ToggleAircraftSpeedBrake(); break;
				case ActionHook: Ship->ToggleAircraftArrestingHook(); break;
				case ActionCanopy: Ship->ToggleAircraftCanopy(); break;
				case ActionLadder: Ship->ToggleAircraftBoardingLadder(); break;
				case ActionWingFold: Ship->ToggleAircraftWingFold(); break;
				default: break;
				}
			}
			return FReply::Handled();
		})
		[
			SNew(STextBlock)
			.Text(FText::FromString(Label))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 7))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.86f, 0.93f, 1.0f, 1.0f)))
		];
}

void SCosmAircraftControls::Construct(const FArguments& Args)
{
	Vessel = Args._Vessel;
	TSharedRef<SHorizontalBox> Row1 = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[AddButton(TEXT("GEAR [G]"), ActionGear)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[AddButton(TEXT("FLAPS [F]"), ActionFlaps)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[AddButton(TEXT("BRAKE [J]"), ActionBrake)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[AddButton(TEXT("HOOK [H]"), ActionHook)];
	TSharedRef<SHorizontalBox> Row2 = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[AddButton(TEXT("CANOPY [U]"), ActionCanopy)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[AddButton(TEXT("LADDER [N]"), ActionLadder)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(1.0f)[AddButton(TEXT("WINGS [Y]"), ActionWingFold)];

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		.Padding(FMargin(0.0f, 0.0f, 0.0f, 3.0f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT("F/A-18D SYSTEMS")))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
			.ColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.62f, 0.18f, 1.0f)))
		]
		+ SVerticalBox::Slot().AutoHeight()[Row1]
		+ SVerticalBox::Slot().AutoHeight()[Row2]
		+ SVerticalBox::Slot().AutoHeight()
		.Padding(FMargin(0.0f, 3.0f, 0.0f, 0.0f))
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 7))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.72f, 0.84f, 0.95f, 1.0f)))
			.Text_Lambda([this]()
			{
				const AVessel* Ship = Vessel.Get(nullptr);
				return FText::FromString(Ship ? Ship->GetAircraftSystemSummary() : FString());
			})
		]
	];
}
