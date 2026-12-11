#pragma once

#include "Widgets/SCompoundWidget.h"

class AVessel;
enum class ECosmOrbitOperation : uint8;

class SCosmOrbitOperations : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmOrbitOperations) {}
		SLATE_ATTRIBUTE(AVessel*, Vessel)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);

private:
	TAttribute<AVessel*> Vessel;
	FText Status;
	double AltitudeKm = 200.0;
	double InclinationDeg = 0.0;
	FReply Plan(ECosmOrbitOperation Operation);
};
