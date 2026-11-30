#pragma once

#include "CoreMinimal.h"
#include "CosmOrbitalTypes.h"
#include "CosmPlanetTypes.h"

/**
 * One body in a system definition ("design time" form).
 *
 * Parents are referenced by NAME so a whole system can live in a data file;
 * the GameMode resolves names to handles while registering with
 * UCosmOrbitSubsystem (registration order does not have to be parent-first).
 */
struct FCosmSystemBodyDef
{
	FName Name;
	FName ParentName;
	FOrbitalElements Elements;
	double GMOverride = 0.0;
	double SOIRadiusOverrideM = 0.0;
	FColor MapColor = FColor::White;
	double VisualRadiusM = 0.0;
	/** Stellar photosphere temperature (K). 0 = derive from MapColor. */
	double TemperatureK = 0.0;
	/** Bolometric luminosity in solar units; scales the key light. */
	double LuminositySolar = 1.0;
	UPlanetDefinition* PlanetDefinition = nullptr;
};

namespace CosmSystemLoader
{
	/**
	 * Load a system from JSON (Config/CosmSystem.json).
	 *
	 * This is the data seam for "a complete planetary system": bodies,
	 * Keplerian elements, physical parameters, noise stack and biome matrix
	 * all come from the file, not from C++. The content phase can replace
	 * this loader with /Content DataAssets while the GameMode registration
	 * path stays identical.
	 *
	 * Everything created here is transient (outer = the GameMode). Planet
	 * definitions are appended to OutPlanets, which the caller must own as a
	 * UPROPERTY so they (and their noise stacks / biomes) stay GC-visible.
	 *
	 * On failure OutError explains why and nothing is registered.
	 */
	bool LoadSystem(
		UObject* Outer,
		const FString& FilePath,
		TArray<FCosmSystemBodyDef>& OutBodies,
		FName& OutHomeBodyName,
		TArray<TObjectPtr<UPlanetDefinition>>& OutPlanets,
		FString& OutError);
}
