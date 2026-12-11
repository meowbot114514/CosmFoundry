#pragma once

#include "Widgets/SCompoundWidget.h"

class AVessel;
class SCosmRendezvousControls : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmRendezvousControls) {}
		SLATE_ATTRIBUTE(AVessel*, Vessel)
		SLATE_ATTRIBUTE(AVessel*, Target)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);

private:
	TAttribute<AVessel*> Vessel, Target;
	FGuid MessageOwner;
	FString Message;
};
