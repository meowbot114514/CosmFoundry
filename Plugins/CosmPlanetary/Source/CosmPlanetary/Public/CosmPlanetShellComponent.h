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

	/** Screen-space tier: 0 = original surface, 1/2/3/4 = progressively coarser. */
	int32 GetActiveShellLod() const { return ActiveTier; }
	int32 GetActiveShellTriangles() const { return IsVisible() ? TierTriangles[ActiveTier] : 0; }
	void RefreshScreenLod();

	/**
	 * Uniform radial offset (m) for every shell vertex. A per-vertex datum clamp
	 * flattened all terrain below the inset into a sphere and destroyed relief;
	 * a uniform offset keeps relative height differences intact while keeping
	 * an atmosphere body's lowest shell vertex above the SkyAtmosphere datum.
	 */
	static double ComputeShellOffsetMeters(
		double MinRenderedHeightM, bool bHasAtmosphere, double InsetMeters);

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

private:
	void PrepareScreenLods(bool bGeometryDetail);
	int32 TierTriangles[5] = {};
	int32 ActiveTier = 0;
	/** Effective inset that was applied uniformly to this build (m). */
	double AppliedInsetMeters = ShellInsetMeters;

protected:
	UPROPERTY(Transient)
	TWeakObjectPtr<ACosmPlanetActor> PlanetActor;

	UPROPERTY(Transient)
	TObjectPtr<UCosmGlobalSurfaceMap> SurfaceMap;
};
