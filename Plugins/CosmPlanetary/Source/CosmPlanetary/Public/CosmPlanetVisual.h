#pragma once

#include "CoreMinimal.h"
#include "CosmPlanetTypes.h"

class UMaterialInterface;
class UCosmPlanetGeography;

/**
 * Presentation helpers shared by the near terrain and the whole-planet shell.
 *
 * Keeping tint sampling here guarantees that the low-res shell seen from space
 * and the high-res chunks seen up close use exactly the same biome matrix.
 * Materials resolve through a data seam: planet asset -> engine vertex-color
 * material -> default; a content pass can drop a real terrain material into
 * UPlanetDefinition::TerrainMaterial without touching code.
 */
namespace CosmPlanetVisual
{
	/** Result of the surface shading lookup. */
	struct FCosmSurfaceColor
	{
		FLinearColor Color = FLinearColor(0.5f, 0.5f, 0.5f, 1.0f);
		bool bWater = false;

		/** PlanetGen-style blend weights for a future texture material. */
		float GrassWeight = 0.0f;
		float RockWeight = 0.0f;
		float SnowWeight = 0.0f;
		float WaterWeight = 0.0f;
	};

	/** Biome vertex tint at a surface point (planet-local unit direction). */
	COSMPLANETARY_API FLinearColor SampleBiomeTint(
		const UPlanetDefinition& Planet,
		const FVector& UnitDir,
		double AltitudeAboveSeaM,
		const UCosmPlanetGeography* Geography = nullptr);

	/**
	 * Full surface color: ocean (flat below sea level), beach band, steep-slope
	 * rock and altitude snow, on top of the biome tint. Slope is
	 * 1 - dot(normal, radial); pass 0 for the low-res shell.
	 */
	COSMPLANETARY_API FCosmSurfaceColor ResolveSurfaceColor(
		const UPlanetDefinition& Planet,
		const FVector& UnitDir,
		double AltitudeAboveSeaM,
		double Slope,
		const UCosmPlanetGeography* Geography = nullptr);

	/** Lit vertex-color material for terrain and planet shells. */
	COSMPLANETARY_API UMaterialInterface* ResolveSurfaceMaterial(const UPlanetDefinition* Planet);

	/** Unlit vertex-color material for sun spheres / bright map bodies. */
	COSMPLANETARY_API UMaterialInterface* ResolveUnlitVertexColorMaterial();
}
