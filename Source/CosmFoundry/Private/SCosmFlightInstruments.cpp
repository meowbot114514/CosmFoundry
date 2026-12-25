#include "SCosmFlightInstruments.h"

#include "CosmCommandAuthority.h"
#include "CosmFlightRecorderSubsystem.h"
#include "CosmSignalSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	enum EInstrument { Altitude, Speed, Vertical, Apsides, StageFuel, Throttle, Twr, DynamicPressure, Count };
	const TCHAR* const Labels[] = { TEXT("Altitude"), TEXT("Orbital / surface speed"), TEXT("Vertical speed"), TEXT("Apoapsis / periapsis"),
		TEXT("Stage / fuel"), TEXT("Throttle"), TEXT("Available TWR"), TEXT("Dynamic pressure") };
	static_assert(UE_ARRAY_COUNT(Labels) == Count);
	constexpr int32 AllFields = (1 << Count) - 1;
	constexpr const TCHAR* ConfigSection = TEXT("CosmFoundry.FlightInstruments");
}

UCosmFlightRecorderSubsystem* SCosmFlightInstruments::Recorder() const
{
	AVessel* Ship = Vessel.Get(nullptr);
	return IsValid(Ship) ? Ship->GetWorld()->GetSubsystem<UCosmFlightRecorderSubsystem>() : nullptr;
}

const FCosmFlightLog* SCosmFlightInstruments::CurrentLog() const
{
	const UCosmFlightRecorderSubsystem* Rec = Recorder();
	return Rec ? Rec->Find(Vessel.Get()->GetPersistentId()) : nullptr;
}

void SCosmFlightInstruments::Construct(const FArguments& Args)
{
	Vessel = Args._Vessel;
	Fields = (1 << Altitude) | (1 << Speed) | (1 << StageFuel);
	GConfig->GetInt(ConfigSection, TEXT("Fields"), Fields, GGameUserSettingsIni);
	Fields &= AllFields;
	TSharedRef<SHorizontalBox> Controls = SNew(SHorizontalBox);
	auto Button = [&Controls](TAttribute<FText> Label, TFunction<void()> Action)
	{
		Controls->AddSlot().AutoWidth().Padding(1)[SNew(SButton).IsFocusable(false).ContentPadding(FMargin(3, 2))
			.Text(Label).OnClicked_Lambda([Action]() { Action(); return FReply::Handled(); })];
	};
	Button(TAttribute<FText>::CreateLambda([this]()
	{
		const FCosmFlightLog* Log = CurrentLog();
		return FText::FromString(Log && Log->bRecording ? TEXT("STOP") : TEXT("REC"));
	}), [this]()
	{
		if (UCosmFlightRecorderSubsystem* Rec = Recorder())
		{
			if (!CosmCommandAuthority::CanCommand(*Vessel.Get()))
			{
				Message = FText::FromString(TEXT("No command link"));
				return;
			}
			const FCosmFlightLog* Log = CurrentLog();
			const bool bOk = Rec->SetRecording(*Vessel.Get(), !Log || !Log->bRecording);
			Message = bOk ? FText::GetEmpty() : FText::FromString(TEXT("Waiting for vessel state"));
			Refresh();
		}
	});
	Button(FText::FromString(TEXT("<")), [this]() { StepHistory(-1); });
	Button(FText::FromString(TEXT(">")), [this]() { StepHistory(1); });
	Button(FText::FromString(TEXT("LIVE")), [this]() { HistoryEpoch.Reset(); Refresh(); });
	Button(FText::FromString(TEXT("CSV")), [this]()
	{
		if (const UCosmFlightRecorderSubsystem* Rec = Recorder())
		{
			FString Result;
			const bool bOk = Rec->ExportCsv(Vessel.Get()->GetPersistentId(), Result);
			Message = FText::FromString(bOk ? TEXT("Saved/FlightRecorder/") + FPaths::GetCleanFilename(Result) : Result);
		}
	});
	Button(FText::FromString(TEXT("FIELDS")), [this]()
	{
		FieldList->SetVisibility(FieldList->GetVisibility().IsVisible() ? EVisibility::Collapsed : EVisibility::Visible);
	});
	ChildSlot[SAssignNew(Area, SExpandableArea).InitiallyCollapsed(true).HeaderPadding(FMargin(3, 2))
		.HeaderContent()[SNew(STextBlock).Text(FText::FromString(TEXT("FLIGHT INSTRUMENTS")))]
		.BodyContent()[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Controls]
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(FieldList, SBox).Visibility(EVisibility::Collapsed)[FieldMenu()]]
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]() { return Readout; })]
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]() { return Message; })]]];
}

TSharedRef<SWidget> SCosmFlightInstruments::FieldMenu()
{
	TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 Bit = 1 << Index;
		List->AddSlot().AutoHeight()[SNew(SCheckBox)
			.IsChecked_Lambda([this, Bit]() { return Fields & Bit ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, Bit](ECheckBoxState State)
			{
				if (State == ECheckBoxState::Checked) { Fields |= Bit; } else { Fields &= ~Bit; }
				GConfig->SetInt(ConfigSection, TEXT("Fields"), Fields, GGameUserSettingsIni);
				GConfig->Flush(false, GGameUserSettingsIni);
				Refresh();
			})[SNew(STextBlock).Text(FText::FromString(Labels[Index]))]];
	}
	return List;
}

void SCosmFlightInstruments::StepHistory(int32 Delta)
{
	const FCosmFlightLog* Log = CurrentLog();
	if (!Log || Log->Samples.IsEmpty()) { return; }
	int32 Index = Log->Samples.Num() - 1;
	if (HistoryEpoch.IsSet())
	{
		Index = FMath::Clamp(Log->FindSample(*HistoryEpoch) + Delta, 0, Log->Samples.Num() - 1);
	}
	HistoryEpoch = Log->Sample(Index).EpochSec;
	Refresh();
}

void SCosmFlightInstruments::Refresh()
{
	AVessel* Ship = Vessel.Get(nullptr);
	if (!IsValid(Ship)) { Readout = FText::GetEmpty(); return; }
	if (PreviousVessel.Get() != Ship)
	{
		PreviousVessel = Ship;
		HistoryEpoch.Reset();
		Message = FText::GetEmpty();
	}
	const FCosmFlightLog* Log = CurrentLog();
	FCosmFlightSample S;
	const bool bHistory = HistoryEpoch.IsSet() && Log && !Log->Samples.IsEmpty();
	if (bHistory)
	{
		S = Log->Sample(Log->FindSample(*HistoryEpoch));
	}
	else if (!UCosmFlightRecorderSubsystem::Measure(*Ship, S))
	{
		Readout = FText::FromString(TEXT("Waiting for vessel state"));
		return;
	}
	FString Text = FString::Printf(TEXT("%s   %s   UT %.1f s"), bHistory ? TEXT("HISTORY") : TEXT("LIVE"), *S.Body.ToString(), S.EpochSec);
	if (Log) { Text += FString::Printf(TEXT("   %d samples"), Log->Samples.Num()); }
	if (Fields & (1 << Altitude)) { Text += S.bHasSurface ? FString::Printf(TEXT("\nAltitude   %.2f km"), S.AltitudeM / 1000.0) : TEXT("\nAltitude   —"); }
	if (Fields & (1 << Speed))
	{
		const double OrbitalSpeedMps = bHistory
			? S.VelocityRelMps.Size() : Ship->GetOrbitalSpeedMps();
		const double SurfaceSpeedMps = bHistory
			? (S.VelocityRelMps - FVector::CrossProduct(
				Ship->GetBodyAngularVelocityRadPerSec(), S.PositionRelM)).Size()
			: Ship->GetSurfaceSpeedMps();
		Text += FString::Printf(TEXT("\nOrbital / surface speed   %.1f / %.1f m/s"),
			OrbitalSpeedMps, SurfaceSpeedMps);
	}
	if (Fields & (1 << Vertical)) { Text += FString::Printf(TEXT("\nVertical speed   %+.1f m/s"), S.VerticalSpeedMps()); }
	if (Fields & (1 << Apsides)) { Text += S.bBoundOrbit ? FString::Printf(TEXT("\nAp / Pe   %.2f / %.2f km"), S.ApoapsisM / 1000.0, S.PeriapsisM / 1000.0) : TEXT("\nAp / Pe   unbound"); }
	if (Fields & (1 << StageFuel)) { Text += FString::Printf(TEXT("\nStage %d   Fuel %.1f kg"), S.Stage, S.FuelKg); }
	if (Fields & (1 << Throttle)) { Text += FString::Printf(TEXT("\nThrottle   %.0f%%"), 100.0 * S.Throttle); }
	if (Fields & (1 << Twr)) { Text += FString::Printf(TEXT("\nAvailable TWR   %.2f"), S.AvailableTwr); }
	if (Fields & (1 << DynamicPressure)) { Text += FString::Printf(TEXT("\nDynamic pressure   %.2f kPa"), S.DynamicPressurePa / 1000.0); }
	if (!bHistory)
	{
		const auto* Signal = Ship->GetWorld()->GetSubsystem<UCosmSignalSubsystem>();
		if (Signal && Signal->IsCareerMode())
		{
			Text += FString::Printf(TEXT("\nRadio   %s"), *Signal->DescribeConnection(*Ship));
		}
	}
	Readout = FText::FromString(Text);
}

void SCosmFlightInstruments::Tick(const FGeometry& Geometry, double Now, float DeltaTime)
{
	SCompoundWidget::Tick(Geometry, Now, DeltaTime);
	if (Area->IsExpanded() && Now >= NextRefreshSec)
	{
		Refresh();
		NextRefreshSec = Now + 0.25;
	}
}
