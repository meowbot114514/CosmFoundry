#include "SCosmRendezvousControls.h"

#include "CosmCommandAuthority.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmMonitorSubsystem.h"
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
			.ToolTipText(FText::FromString(bDock
				? TEXT("Rendezvous, match velocity and dock. Requires RCS and a passive target with a compatible port.")
				: TEXT("Match velocity and hold nearby without docking.")))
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
	ChildSlot[SNew(SExpandableArea).InitiallyCollapsed(!FParse::Param(FCommandLine::Get(), TEXT("CosmDockDemo"))).HeaderPadding(FMargin(3, 2))
		.HeaderContent()[SNew(STextBlock).Text(FText::FromString(TEXT("RENDEZVOUS & DOCKING")))]
		.BodyContent()[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
			{
				const AVessel* Other = Target.Get(nullptr);
				return FText::FromString(Other ? FString::Printf(TEXT("Target  %s"), *Other->GetName()) : TEXT("Select a vessel on the map and set it as the target"));
			})]
			+ SVerticalBox::Slot().AutoHeight()[BuildDockingMission()]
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

TSharedRef<SWidget> SCosmRendezvousControls::BuildDockingMission()
{
	using CosmObjectives::EStatus;
	using CosmObjectives::FTask;
	// Reloading a custom mission catalog can remove D01 or change its index.
	auto FindMission = [this](UCosmMonitorSubsystem*& Monitor)
	{
		AVessel* Ship = Vessel.Get(nullptr);
		UWorld* World = IsValid(Ship) ? Ship->GetWorld() : nullptr;
		Monitor = World ? World->GetSubsystem<UCosmMonitorSubsystem>() : nullptr;
		return Monitor ? Monitor->Runtime.Tasks.IndexOfByPredicate([](const FTask& Task)
		{
			return Task.bDockingPair && Task.Id == TEXT("d01");
		}) : INDEX_NONE;
	};
	auto ReadMission = [FindMission]() -> const FTask*
	{
		UCosmMonitorSubsystem* Monitor = nullptr;
		const int32 Index = FindMission(Monitor);
		return Index == INDEX_NONE ? nullptr : &Monitor->Runtime.Tasks[Index];
	};

	return SNew(SVerticalBox)
		.Visibility_Lambda([ReadMission]() { return ReadMission() ? EVisibility::Visible : EVisibility::Collapsed; })
		+ SVerticalBox::Slot().AutoHeight().Padding(1, 3)[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SButton)
				.IsFocusable(false).ContentPadding(FMargin(5, 3))
				.ToolTipText_Lambda([ReadMission]()
				{
					const FTask* Task = ReadMission();
					return FText::FromString(Task && Task->Status == EStatus::Running
						? TEXT("Cancel tracking. Use STOP APPROACH to stop guidance.")
						: TEXT("Track docking with the selected target. Start guidance separately below."));
				})
				.OnClicked_Lambda([this, FindMission]()
				{
					UCosmMonitorSubsystem* Monitor = nullptr;
					const int32 Index = FindMission(Monitor);
					if (Index == INDEX_NONE) { return FReply::Handled(); }
					const bool bStarting = Monitor->Runtime.Tasks[Index].Status != EStatus::Running;
					Monitor->Run(Index);
					Message.Reset();
					if (bStarting && Monitor->Runtime.Tasks[Index].Status != EStatus::Running)
					{
						if (const AVessel* Ship = Vessel.Get(nullptr))
						{
							MessageOwner = Ship->GetPersistentId();
							Message = Monitor->Message;
						}
					}
					return FReply::Handled();
				})
				[SNew(STextBlock).Text_Lambda([ReadMission]()
				{
					const FTask* Task = ReadMission();
					if (!Task) { return FText::GetEmpty(); }
					if (Task->Status == EStatus::Running) { return FText::FromString(TEXT("CANCEL D01")); }
					return FText::FromString(Task->Status == EStatus::Ready ? TEXT("START D01") : TEXT("RETRY D01"));
				})]]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(6, 0, 0, 0)
			[SNew(STextBlock).AutoWrapText(true).Text_Lambda([ReadMission]()
			{
				const FTask* Task = ReadMission();
				if (!Task) { return FText::GetEmpty(); }
				if (Task->Status == EStatus::Ready) { return FText::FromString(Task->Title); }
				return FText::FromString(Task->StateName() + TEXT("  ") + Task->Detail());
			})]]
		+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).AutoWrapText(true)
			.Visibility_Lambda([ReadMission]()
			{
				const FTask* Task = ReadMission();
				return Task && Task->Status == EStatus::Running ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text_Lambda([ReadMission]()
			{
				const FTask* Task = ReadMission();
				if (!Task) { return FText::GetEmpty(); }
				const auto& Metrics = Task->PairMetrics;
				FString Summary = Task->PairLabel.IsEmpty() ? FString(TEXT("D01 pair")) : Task->PairLabel;
				if (Metrics.FindRef(TEXT("docked")) > 0.0)
				{
					Summary += TEXT("  |  DOCKED");
					if (Task->Steps.IsValidIndex(Task->Index) && Task->Steps[Task->Index].Hold > 0.)
					{
						Summary += TEXT("\nHold connection until the countdown ends");
					}
					if (const double* Kg = Metrics.Find(TEXT("transferred_fuel_kg")))
					{
						Summary += FString::Printf(TEXT("  |  Net fuel %.1f kg"), *Kg);
					}
				}
				else if (const double* Clearance = Metrics.Find(TEXT("undocked_distance_m")))
				{
					Summary += FString::Printf(TEXT("  |  Ports %.1f m apart"), *Clearance);
				}
				else
				{
					if (const double* Range = Metrics.Find(TEXT("target_distance_m")))
					{
						Summary += *Range >= 1000.0 ? FString::Printf(TEXT("  |  %.2f km"), *Range / 1000.0)
							: FString::Printf(TEXT("  |  %.1f m"), *Range);
					}
					if (const double* Speed = Metrics.Find(TEXT("relative_speed_mps")))
					{
						Summary += FString::Printf(TEXT("  |  Rel %.2f m/s"), *Speed);
					}
					if (const double* Gap = Metrics.Find(TEXT("port_distance_m")); Gap && *Gap <= 2000.0)
					{
						Summary += FString::Printf(TEXT("\nPort gap %.2f m"), *Gap);
						if (const double* PortSpeed = Metrics.Find(TEXT("closing_speed_mps")))
						{
							Summary += FString::Printf(TEXT("  |  Port speed %.2f m/s"), *PortSpeed);
						}
						if (const double* Angle = Metrics.Find(TEXT("port_alignment_deg")))
						{
							Summary += FString::Printf(TEXT("  |  Alignment %.1f deg"), *Angle);
						}
					}
				}
				return FText::FromString(Summary);
			})];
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
