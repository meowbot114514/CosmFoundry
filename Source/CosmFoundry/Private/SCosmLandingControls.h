#pragma once

#include "Widgets/SCompoundWidget.h"

class AVessel;
class SCosmLandingControls : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmLandingControls) {}
		SLATE_ATTRIBUTE(AVessel*, Vessel)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);

private:
	void SelectCurrentSite();
	TAttribute<AVessel*> Vessel;
	double LatitudeDeg = 0.0;
	double LongitudeDeg = 0.0;
	FGuid MessageVessel;
	FString Message;
};
