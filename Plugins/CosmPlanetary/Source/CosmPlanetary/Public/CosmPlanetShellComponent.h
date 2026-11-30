#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "CosmPlanetShellComponent.generated.h"

class ACosmPlanetActor;
class UCosmGlobalSurfaceMap;

/**
 * Low-resolution whole-planet shell used for the "seen from space" view.
 *
 * The shell is built FROM the complete global surface map (which is generated
 * first); it does not sample the geography independently. This keeps orbit
 * landmarks, biome colors and heights consistent with the surface tile map.
 */
UCLASS(ClassGroup = (Cosm), meta = (BlueprintSpawnableComponent))
class COSMPLANETARY_API UCosmPlanetShellComponent : public UProceduralMeshComponent
{
	GENERATED_BODY()

public:
	UCosmPlanetShellComponent(const FObjectInitializer& ObjectInitializer);

	/** Build the shell from the already-generated complete surface map. */
	void BuildShell(ACosmPlanetActor* InPlanet, UCosmGlobalSurfaceMap* InSurfaceMap = nullptr);

	/** Quads per cube-face edge. Home worlds use 384; others 64. */
	UPROPERTY(EditAnywhere, Category = "Shell", meta = (ClampMin = "4", ClampMax = "512"))
	int32 FaceResolution = 64;

	/**
	 * Push the shell inward (m) so the high-res near terrain always renders on
	 * top. The shell stays visible at all altitudes to fill the planet's far
	 * side beyond the streamed terrain cap.
	 */
	UPROPERTY(EditAnywhere, Category = "Shell")
	double ShellInsetMeters = 30000.0;

protected:
	UPROPERTY(Transient)
	TWeakObjectPtr<ACosmPlanetActor> PlanetActor;

	UPROPERTY(Transient)
	TObjectPtr<UCosmGlobalSurfaceMap> SurfaceMap;
};
