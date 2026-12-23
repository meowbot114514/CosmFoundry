#include "SCosmLandingControls.h"

#include "CosmCareerSubsystem.h"
#include "CosmCommandAuthority.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmFlightSurface.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

void SCosmLandingControls::SelectCurrentSite()
{
	AVessel* Ship = Vessel.Get(nullptr);
	FVector Position, Velocity;
	if (Ship && Ship->GetBodyRelativeState(Ship->GetVelocityReferenceBody(), Position, Velocity))
	{
		const FRotator Site = Position.Rotation();
		LatitudeDeg = Site.Pitch;
		LongitudeDeg = Site.Yaw;
	}
}

void SCosmLandingControls::Construct(const FArguments& Args)
{
	Vessel = Args._Vessel;
	TSharedRef<SVerticalBox> Controls = SNew(SVerticalBox);
	auto AddCoordinate = [&](const TCHAR* Label, double SCosmLandingControls::*Field, double Limit)
	{
		Controls->AddSlot().AutoHeight().Padding(1)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(Label))]
			+ SHorizontalBox::Slot().FillWidth(1)[SNew(SSpinBox<double>).MinValue(-Limit).MaxValue(Limit).Delta(0.0001)
				.MaxFractionalDigits(5).Value_Lambda([this, Field]() { return this->*Field; })
				.OnValueChanged_Lambda([this, Field](double Value) { this->*Field = Value; })]];
	};
	AddCoordinate(TEXT("Latitude (°N)"), &SCosmLandingControls::LatitudeDeg, 90.0);
	AddCoordinate(TEXT("Longitude (°E)"), &SCosmLandingControls::LongitudeDeg, 180.0);
	TSharedRef<SHorizontalBox> SiteRow = SNew(SHorizontalBox);
	TSharedRef<SHorizontalBox> AscentRow = SNew(SHorizontalBox);
	TSharedRef<SHorizontalBox> EntryRow = SNew(SHorizontalBox);
	TSharedRef<SHorizontalBox> LandRow = SNew(SHorizontalBox);
	auto Button = [&](SHorizontalBox& Row, const TCHAR* Label, TFunction<void(AVessel&)> Action)
	{
		Row.AddSlot().FillWidth(1).Padding(1)[SNew(SButton).IsFocusable(false).ContentPadding(FMargin(3, 2)).Text(FText::FromString(Label))
			.OnClicked_Lambda([this, Action]()
			{
				if (AVessel* Ship = Vessel.Get(nullptr))
				{
					MessageVessel = Ship->GetPersistentId();
					Message.Reset();
					Action(*Ship);
				}
				return FReply::Handled();
			})];
	};
	Button(*AscentRow, TEXT("ASCEND TO ORBIT"), [this](AVessel& Ship)
	{
		Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->StartAscent(Ship, Message);
	});
	Button(*AscentRow, TEXT("STOP ASCENT"), [this](AVessel& Ship)
	{
		if (!CosmCommandAuthority::CanCommand(Ship)) { Message = TEXT("No command link"); return; }
		Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->CancelAscent(Ship);
	});
	Button(*EntryRow, TEXT("DEORBIT"), [this](AVessel& Ship)
	{
		Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->StartDeorbit(Ship, Message);
	});
	Button(*EntryRow, TEXT("RECOVER CREW / DATA"), [this](AVessel& Ship)
	{
		Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->RecoverFlight(Ship, Message);
	});
	Button(*SiteRow, TEXT("CURRENT SITE"), [this](AVessel&) { SelectCurrentSite(); });
	Button(*SiteRow, TEXT("SURVEY SITE"), [this](AVessel& Ship)
	{
		const auto* Career = Ship.GetWorld()->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
		if (!Career || !Career->IsEnabled() || !Career->GetState().Survey.Received())
		{
			Message = TEXT("Receive the orbital survey before selecting its landing site");
			return;
		}
		FCosmBodyInfo Body;
		if (!Ship.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Ship.GetVelocityReferenceBody(), Body)
			|| Body.Name != TEXT("Foundry-1"))
		{
			Message = TEXT("This survey covers Foundry-1");
			return;
		}
		const FRotator Site = Career->GetState().Survey.SiteDir.Rotation();
		LatitudeDeg = Site.Pitch;
		LongitudeDeg = Site.Yaw;
		Message = TEXT("Survey coordinates loaded. Select LAND AT SITE to begin approach.");
	});
	Button(*SiteRow, TEXT("PREDICT COAST"), [this](AVessel& Ship)
	{
		CosmFlightSurface::FCoastContact Hit;
		if (!CosmFlightSurface::PredictCoast(Ship, Hit, Message)) { return; }
		const FRotator At = Hit.RelativeM.Rotation();
		Message = FString::Printf(TEXT("Unpowered, fixed attitude · %.4f° N  %.4f° E · T+%.1f s · %.1f m/s"),
			At.Pitch, At.Yaw, Hit.EpochSec - Ship.GetStateUniverseTimeSec(), Hit.VelocityMps.Size());
	});
	Button(*LandRow, TEXT("LAND AT SITE"), [this](AVessel& Ship)
	{
		Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->StartLanding(Ship, FRotator(LatitudeDeg, LongitudeDeg, 0.0).Vector(), Message);
	});
	Button(*LandRow, TEXT("STOP LANDING"), [this](AVessel& Ship)
	{
		if (!CosmCommandAuthority::CanCommand(Ship)) { Message = TEXT("No command link"); return; }
		Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->CancelLanding(Ship);
	});
	Controls->InsertSlot(0).AutoHeight()[AscentRow];
	Controls->InsertSlot(1).AutoHeight()[EntryRow];
	Controls->AddSlot().AutoHeight()[SiteRow];
	Controls->AddSlot().AutoHeight()[LandRow];
	Controls->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
	{
		AVessel* Ship = Vessel.Get(nullptr);
		if (!Ship) { return FText::GetEmpty(); }
		if (MessageVessel == Ship->GetPersistentId() && !Message.IsEmpty()) { return FText::FromString(Message); }
		const auto& State = Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Ship);
		if (State.Ascent)
		{
			if (State.Ascent->Phase == ECosmAscentPhase::Climb) { return FText::FromString(TEXT("Climbing - gravity turn, automatic staging")); }
			if (State.Ascent->Phase == ECosmAscentPhase::Insertion)
			{
				return FText::FromString(State.Ascent->Mode == ECosmAscentGuidanceMode::Coast
					? TEXT("Coasting to apoapsis") : TEXT("Circularizing at apoapsis"));
			}
			return FText::FromString(State.Ascent->Reason);
		}
		const auto& Task = State.Landing;
		if (!Task) { return FText::GetEmpty(); }
		if (Task->Phase == ECosmLandingPhase::Coast)
		{
			return FText::FromString(FString::Printf(TEXT("Coasting · braking in %.0f s"), FMath::Max(0.0, Task->ApproachTimeSec - Ship->GetStateUniverseTimeSec())));
		}
		if (Task->Phase == ECosmLandingPhase::Approach) { return FText::FromString(TEXT("Powered approach")); }
		if (Task->Phase == ECosmLandingPhase::Landed)
		{
			return FText::FromString(FString::Printf(TEXT("Touchdown · %.1f m from site · %.1f m/s"), Task->MissDistanceM, Task->ContactVelocityMps.Size()));
		}
		return FText::FromString(Task->Reason);
	})];
	ChildSlot[SNew(SExpandableArea).InitiallyCollapsed(true).HeaderPadding(FMargin(3, 2))
		.OnAreaExpansionChanged_Lambda([this](bool bOpen) { if (bOpen) { SelectCurrentSite(); } })
		.HeaderContent()[SNew(STextBlock).Text(FText::FromString(TEXT("ASCENT & LANDING")))].BodyContent()[Controls]];
}
