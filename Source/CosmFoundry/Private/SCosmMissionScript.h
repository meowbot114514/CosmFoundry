#pragma once

#include "Widgets/SCompoundWidget.h"

class AVessel;
struct FCosmMissionScript;

class SCosmMissionScript : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmMissionScript) {}
		SLATE_ATTRIBUTE(AVessel*, Vessel)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);

private:
	const FCosmMissionScript* Mission() const;
	FText SourceText() const;
	TAttribute<AVessel*> Vessel;
	TMap<FGuid, FText> Drafts;
	FGuid ErrorVessel;
	FString Error;
};
