#pragma once

#include "CoreMinimal.h"

/**
 * Temporary development cheats shared by the game module and the CosmVessel
 * plugin (which cannot depend on the game module's session subsystem).
 */
namespace CosmCheats
{
	/** When true, surface rockets and space vessels refill fuel every tick. */
	extern COSMCORE_API bool bInfiniteFuel;
}
