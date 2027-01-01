#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class AVessel;

/** In-flight F/A-18D systems panel: gear, flaps, speed brake, hook, canopy, ladder, wing fold. */
class SCosmAircraftControls : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmAircraftControls) {}
		SLATE_ATTRIBUTE(AVessel*, Vessel)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);

private:
	TAttribute<AVessel*> Vessel;
	TSharedRef<SWidget> AddButton(const TCHAR* Label, int32 Action);
};
