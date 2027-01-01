#pragma once

#include "CoreMinimal.h"

class ACosmPlayerController;

// Start only from a fresh sandbox. No flight state is injected after the two
// parking orbits have been established.
namespace CosmDockingPractice
{
	bool Start(ACosmPlayerController& PC, bool bFar, FString& Error);
}
