#pragma once

#include "Widgets/SCompoundWidget.h"

class AVessel;
class SCosmRcsControls : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmRcsControls) {}
		SLATE_ATTRIBUTE(AVessel*, Vessel)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);

private:
	TAttribute<AVessel*> Vessel;
	bool bBalance = true;
	FText Message;
};
