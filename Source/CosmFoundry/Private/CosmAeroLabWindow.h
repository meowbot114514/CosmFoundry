#pragma once

#include "CoreMinimal.h"

class UWorld;

namespace CosmAeroLab
{
	/**
	 * Developer standalone Aero Lab window (-CosmAeroLab). Hosts the same Slate tunnel
	 * view used inside the VAB with the stock Foundry Launch Vehicle and the bodies
	 * loaded from the system definition, without building a flight world or VAB.
	 */
	void StartStandalone(UWorld& World, const FString& SystemPath);
}
