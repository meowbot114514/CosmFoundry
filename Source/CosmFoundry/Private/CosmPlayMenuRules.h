#pragma once

#include "CosmPlayMenuSubsystem.h"
#include "Misc/Parse.h"

namespace CosmPlayMenu
{
	inline const TCHAR* QuickSlot = TEXT("quick");
	inline const TCHAR* LaunchSlot = TEXT("LaunchCheckpoint");

	inline bool AllowInteraction(const TCHAR* Args)
	{
		FString Command;
		return !FParse::Param(Args, TEXT("unattended")) && !FParse::Param(Args, TEXT("benchmark"))
			&& !FParse::Param(Args, TEXT("nullrhi")) && !FParse::Param(Args, TEXT("RenderOffscreen"))
			&& !FParse::Value(Args, TEXT("ExecCmds="), Command);
	}

	inline bool ShouldShowTitle(const TCHAR* Args)
	{
		FString Arg;
		return AllowInteraction(Args)
			&& !FParse::Param(Args, TEXT("CosmDemoBase")) && !FParse::Param(Args, TEXT("CosmCareer"))
			&& !FParse::Param(Args, TEXT("CosmSurface")) && !FParse::Param(Args, TEXT("CosmPlanetTour"))
			&& !FParse::Param(Args, TEXT("CosmCatalogCraft")) && !FParse::Param(Args, TEXT("CosmDropLanding"))
			&& !FParse::Value(Args, TEXT("CosmLoadSlot="), Arg) && !FParse::Value(Args, TEXT("CosmStartBody="), Arg)
			&& !FParse::Value(Args, TEXT("CosmSaveAfter="), Arg);
	}

	inline void SortSlots(TArray<FCosmMenuSlot>& Slots)
	{
		Slots.Sort([](const FCosmMenuSlot& A, const FCosmMenuSlot& B)
		{
			return A.ModifiedUtc == B.ModifiedUtc ? A.Name < B.Name : A.ModifiedUtc > B.ModifiedUtc;
		});
	}

	inline FString NextAutosave(const TArray<FCosmMenuSlot>& Slots)
	{
		const FCosmMenuSlot* Oldest = nullptr;
		for (int32 Index = 1; Index <= 3; ++Index)
		{
			const FString Name = FString::Printf(TEXT("Autosave-%d"), Index);
			const FCosmMenuSlot* Found = Slots.FindByPredicate([&](const FCosmMenuSlot& Slot) { return Slot.Name == Name; });
			if (!Found) { return Name; }
			if (!Oldest || Found->ModifiedUtc < Oldest->ModifiedUtc) { Oldest = Found; }
		}
		return Oldest->Name;
	}

	inline bool IsManagedSlot(const FString& Slot)
	{
		return Slot == LaunchSlot || Slot == QuickSlot || Slot.StartsWith(TEXT("Autosave-"));
	}
}
