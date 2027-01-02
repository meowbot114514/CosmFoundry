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
	TSharedRef<SWidget> BuildDockingMission();
	TSharedRef<SWidget> BuildTransferPanel();
	AVessel* SelectedGuest() const;
	AVessel* VesselForCommand();
	FReply Transfer(bool bReceive, bool bFuel, double Requested = -1.0);
	FGuid GuestId;
	TAttribute<AVessel*> Vessel, Target;
	FGuid MessageOwner;
	FString Message;
};
