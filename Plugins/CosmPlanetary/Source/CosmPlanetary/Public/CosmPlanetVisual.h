#pragma once

#include "CoreMinimal.h"
#include "CosmPlanetTypes.h"

class UMaterialInterface;
class UCosmTerrainSampler;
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
	/** Startup policy shared by the game thread, visual mesh and collision builder. */
	COSMPLANETARY_API bool UsesPqsWater(const UPlanetDefinition& Planet);

	COSMPLANETARY_API FLinearColor HabitatTint(const UPlanetDefinition& Planet, const UCosmPlanetGeography* Geography,
		FVector Dir, double AltitudeM, double Slope, FLinearColor Base);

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

		FLinearColor Weights() const { return FLinearColor(GrassWeight, RockWeight, SnowWeight, WaterWeight); }
	};

	/** Same 8 m finite difference on both meshes, in body-fixed coordinates. */
	COSMPLANETARY_API FVector TerrainNormal(const UCosmTerrainSampler& Sampler, const FVector& Up);
	COSMPLANETARY_API double ShellSlope(const UPlanetDefinition& Planet, const UCosmTerrainSampler& Sampler,
		const FVector& Up, bool bWater);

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

	/**
	 * Lit material for terrain and planet shells. Priority: WeightMaterial
	 * (RGBA weights) -> TerrainMaterial (tint) -> default PBR terrain material
	 * (tint + procedural detail) -> engine vertex-colour fallback.
	 * OutGeometryDetail is true when the caller should supply UV1..UV3 planet
	 * detail coordinates (only the default PBR material reads them).
	 */
	COSMPLANETARY_API UMaterialInterface* ResolveSurfaceMaterial(
		const UPlanetDefinition* Planet, bool* OutWeights = nullptr,
		bool* OutGeometryDetail = nullptr);

	/** Lit material for the legacy smooth ocean sphere; prefers the PBR ocean master. */
	COSMPLANETARY_API UMaterialInterface* ResolveOceanMaterial(
		const UPlanetDefinition* Planet, bool* OutWeights = nullptr);

	/** Unlit vertex-color material for sun spheres / bright map bodies. */
	COSMPLANETARY_API UMaterialInterface* ResolveUnlitVertexColorMaterial();
}
