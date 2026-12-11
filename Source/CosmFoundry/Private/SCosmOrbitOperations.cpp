#include "SCosmOrbitOperations.h"

#include "CosmFlightControlSubsystem.h"
#include "CosmOrbitOperation.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

void SCosmOrbitOperations::Construct(const FArguments& Args)
{
	Vessel = Args._Vessel;
	auto Button = [this](const TCHAR* Label, ECosmOrbitOperation Operation)
	{
		return SNew(SButton).IsFocusable(false).ContentPadding(FMargin(3, 2))
			.Text(FText::FromString(Label)).OnClicked(this, &SCosmOrbitOperations::Plan, Operation);
	};
	TSharedRef<SVerticalBox> Controls = SNew(SVerticalBox);
	Controls->AddSlot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(TEXT("Circularize at")))];
	Controls->AddSlot().AutoHeight()[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1)[Button(TEXT("APOAPSIS"), ECosmOrbitOperation::CircularizeAtApoapsis)]
		+ SHorizontalBox::Slot().FillWidth(1)[Button(TEXT("PERIAPSIS"), ECosmOrbitOperation::CircularizeAtPeriapsis)]];
	Controls->AddSlot().AutoHeight().Padding(0, 2)[SNew(STextBlock).Text(FText::FromString(TEXT("Target apsis altitude (km)")))];
	Controls->AddSlot().AutoHeight()[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1)[SNew(SSpinBox<double>).MinValue(0.0).MaxSliderValue(2000.0)
			.Value_Lambda([this]() { return AltitudeKm; }).OnValueChanged_Lambda([this](double V) { AltitudeKm = V; })]
		+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("SET AP"), ECosmOrbitOperation::SetApoapsis)]
		+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("SET PE"), ECosmOrbitOperation::SetPeriapsis)]];
	Controls->AddSlot().AutoHeight().Padding(0, 2)[SNew(STextBlock).Text(FText::FromString(TEXT("Target inclination (deg)")))];
	Controls->AddSlot().AutoHeight()[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1)[SNew(SSpinBox<double>).MinValue(0.0).MaxValue(180.0)
			.Value_Lambda([this]() { return InclinationDeg; }).OnValueChanged_Lambda([this](double V) { InclinationDeg = V; })]
		+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("SET INC"), ECosmOrbitOperation::SetInclination)]];
	Controls->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]() { return Status; })];
	ChildSlot[SNew(SExpandableArea).InitiallyCollapsed(true).HeaderPadding(FMargin(3, 2))
		.HeaderContent()[SNew(STextBlock).Text(FText::FromString(TEXT("ADD ORBIT MANEUVER")))].BodyContent()[Controls]];
}

FReply SCosmOrbitOperations::Plan(ECosmOrbitOperation Operation)
{
	if (AVessel* Ship = Vessel.Get(nullptr))
	{
		const double Target = Operation == ECosmOrbitOperation::SetInclination ? InclinationDeg : AltitudeKm * 1000.0;
		FString Result;
		Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->QueueOrbitOperation(*Ship, Operation, Target, Result);
		Status = FText::FromString(Result);
	}
	return FReply::Handled();
}
