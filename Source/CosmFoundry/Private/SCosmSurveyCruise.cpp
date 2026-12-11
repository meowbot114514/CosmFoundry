#include "SCosmSurveyCruise.h"

#include "CosmSurfaceFlyer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

void SCosmSurveyCruise::Construct(const FArguments& Args)
{
	Aircraft = Args._Aircraft;
	TSharedRef<SVerticalBox> Controls = SNew(SVerticalBox);
	auto AddValue = [&](const TCHAR* Label, double FCosmSurveyCruise::* Field, double Min, double Max)
	{
		Controls->AddSlot().AutoHeight().Padding(1)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(Label))]
			+ SHorizontalBox::Slot().FillWidth(1)[SNew(SSpinBox<double>).MinValue(Min).MaxValue(Max)
				.MaxFractionalDigits(1).Value_Lambda([this, Field]() { return Targets.*Field; })
				.OnValueChanged_Lambda([this, Field](double Value) { Targets.*Field = Value; })]];
	};
	AddValue(TEXT("Heading (deg)"), &FCosmSurveyCruise::HeadingDeg, 0.0, 360.0);
	AddValue(TEXT("Height AGL (m)"), &FCosmSurveyCruise::ClearanceM, 2.0, 100000.0);
	AddValue(TEXT("Ground speed (m/s)"), &FCosmSurveyCruise::GroundSpeedMps, 5.0, 2000.0);
	Controls->AddSlot().AutoHeight()[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).IsFocusable(false)
			.Text_Lambda([this]()
			{
				const ACosmSurfaceFlyer* Ship = Aircraft.Get(nullptr);
				return FText::FromString(Ship && Ship->GetCruise() ? TEXT("UPDATE HOLD") : TEXT("HOLD"));
			})
			.OnClicked_Lambda([this]() { if (auto* Ship = Aircraft.Get(nullptr)) { Ship->SetCruise(Targets); } return FReply::Handled(); })]
		+ SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).IsFocusable(false).Text(FText::FromString(TEXT("MANUAL")))
			.OnClicked_Lambda([this]() { if (auto* Ship = Aircraft.Get(nullptr)) { Ship->CancelCruise(); } return FReply::Handled(); })]];
	ChildSlot[SNew(SExpandableArea).InitiallyCollapsed(true).HeaderPadding(FMargin(3, 2))
		.OnAreaExpansionChanged_Lambda([this](bool bExpanded)
		{
			if (ACosmSurfaceFlyer* Ship = Aircraft.Get(nullptr); bExpanded && Ship) { Targets = Ship->GetCurrentCruiseTargets(); }
		})
		.HeaderContent()[SNew(STextBlock).Text(FText::FromString(TEXT("SURVEY CRUISE")))]
		.BodyContent()[Controls]];
}
