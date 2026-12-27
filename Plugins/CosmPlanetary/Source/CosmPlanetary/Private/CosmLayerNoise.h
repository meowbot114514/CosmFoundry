#pragma once

#include "CoreMinimal.h"

// Compact support at simplex faces for v2 height fields. Legacy stacks retain their kernel.
namespace CosmLayerNoise
{
	double Sample(double X, double Y, double Z, int32 Seed);
	double Fractal(const FVector& P, int32 Octaves, double Lacunarity, double Gain, int32 Seed);
}
