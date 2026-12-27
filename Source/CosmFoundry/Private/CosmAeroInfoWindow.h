#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWidget.h"

class ACosmPlayerController;

namespace CosmAeroInfo
{
	/**
	 * In-game floating flight aerodynamics information window (toggle with O or
	 * "CosmAeroInfo"). Shows the live aero state from the latest flight solve and the
	 * real-time recorder status; usable in any flight view (and while the standalone
	 * Aero Lab window runs separately).
	 */
	TSharedRef<SWidget> Create(TWeakObjectPtr<ACosmPlayerController> Controller, TFunction<void()> OnClose);
}
