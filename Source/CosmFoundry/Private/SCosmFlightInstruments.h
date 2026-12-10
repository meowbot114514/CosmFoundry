#pragma once

#include "Widgets/SCompoundWidget.h"

class AVessel;
class SBox;
class SExpandableArea;
class UCosmFlightRecorderSubsystem;
struct FCosmFlightLog;

/** Instrument selection belongs to the local player. Recordings belong to vessels. */
class SCosmFlightInstruments : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmFlightInstruments) {}
		SLATE_ATTRIBUTE(AVessel*, Vessel)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	virtual void Tick(const FGeometry& Geometry, double Now, float DeltaTime) override;

private:
	const FCosmFlightLog* CurrentLog() const;
	UCosmFlightRecorderSubsystem* Recorder() const;
	TSharedRef<SWidget> FieldMenu();
	void Refresh();
	void StepHistory(int32 Delta);

	TAttribute<AVessel*> Vessel;
	TSharedPtr<SExpandableArea> Area;
	TSharedPtr<SBox> FieldList;
	TWeakObjectPtr<AVessel> PreviousVessel;
	int32 Fields = 0;
	TOptional<double> HistoryEpoch;
	FText Readout;
	FText Message;
	double NextRefreshSec = 0.0;
};
