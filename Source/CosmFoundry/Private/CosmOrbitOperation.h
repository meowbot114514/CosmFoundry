#pragma once

#include "CoreMinimal.h"

enum class ECosmOrbitOperation : uint8
{
	CircularizeAtApoapsis,
	CircularizeAtPeriapsis,
	SetApoapsis,
	SetPeriapsis,
	SetInclination
};
