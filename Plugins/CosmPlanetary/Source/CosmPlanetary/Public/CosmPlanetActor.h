#pragma once

#include "CoreMinimal.h"
#include "CosmTypes.h"
#include "GameFramework/Actor.h"
#include "CosmPlanetTypes.h"
#include "CosmTerrainSampler.h"
#include "CosmPlanetActor.generated.h"

class UCosmTerrainLODComponent;
class UCosmPlanetShellComponent;
class UCosmPlanetGeography;
class UCosmGlobalSurfaceMap;
class UProceduralMeshComponent;
class UInstancedStaticMeshComponent;
struct FCosmPlantField;

/**
 * Runtime representation of one celestial body's surface world.
 *
 * The universe-scale position (double, meters) is authoritative here; the UE
 * world transform is derived from it via UCosmOriginSubsystem and refreshed
 * by CosmOrbital every tick (bodies are on rails). The terrain quadtree
 * streams in/out around the focus actor automatically.
 */
UCLASS()
class COSMPLANETARY_API ACosmPlanetActor : public AActor
{
	GENERATED_BODY()

public:
	ACosmPlanetActor();
	virtual void Tick(float DeltaSeconds) override;
	UMaterialInterface* GetSurfaceLook(UMaterialInterface* Fallback) const;
	void BuildWeather();
	void UpdateVegetation();

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> SurfaceLook;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> WeatherLook;
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> WeatherShell;
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> PlantPatch;
	/** Each batch is a non-colliding species attached to the patch anchor. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> PlantBatches;
	TSharedPtr<FCosmPlantField> PlantField;
	void ResetPlantField();
	int32 GetVisiblePlantCount() const;
	int32 LastPlantCellsSampled = 0;
	int32 LastPlantCellsReused = 0;
	int32 WeatherTier = 0;

	UPROPERTY(VisibleAnywhere, Category = "Planet")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, Category = "Planet")
	TObjectPtr<UCosmTerrainLODComponent> Terrain;

	/** Low-res whole-sphere shell shown when the camera is far away. */
	UPROPERTY(VisibleAnywhere, Category = "Planet")
	TObjectPtr<UCosmPlanetShellComponent> FarShell;

	/** Smooth sea-level sphere used when SurfaceProfile.bUseOceanSphere is on. */
	UPROPERTY(VisibleAnywhere, Category = "Planet")
	TObjectPtr<UProceduralMeshComponent> OceanSphere;

	UPROPERTY(EditAnywhere, Category = "Planet")
	TObjectPtr<UPlanetDefinition> PlanetDefinition;

	/** Bind a definition (creates sampler, initializes terrain LOD). Idempotent. */
	void InitWithDefinition(UPlanetDefinition* InDef);

	/**
	 * Space gameplay uses whole-planet shells only: the seamless near terrain
	 * is paused and the shell stays visible at every distance. Surface gameplay
	 * happens in a separate local-map world, so the quadtree is no longer used.
	 */
	void SetFarShellOnly(bool bInFarShellOnly);
	bool IsFarShellOnly() const { return bFarShellOnly; }

	/** Enable/disable the near cube-sphere PQS (shell + high-detail tile still own far/near). */
	void SetNearTerrainSuppressed(bool bInSuppressed);

	/** Multi-planet LOD arbiter: only the nearest planet may stream PQS. */
	void SetArbiterDetailAllowed(bool bAllowed);
	bool IsNearTerrainSuppressed() const { return bNearTerrainSuppressed; }

	UFUNCTION(BlueprintPure, Category = "Planet")
	UPlanetDefinition* GetPlanetDefinition() const { return PlanetDefinition; }

	/** Terrain quadtree component, for diagnostics and tests. */
	UCosmTerrainLODComponent* GetTerrainLOD() const { return Terrain; }

	/** Terrain sampling interface; the seam where a voxel backend can plug in later. */
	UFUNCTION(BlueprintPure, Category = "Planet")
	UCosmTerrainSampler* GetSampler() const { return Sampler; }

	/** Planet-scale continents/oceans/climate model (shared with the surface world via the landing record). */
	UFUNCTION(BlueprintPure, Category = "Planet")
	UCosmPlanetGeography* GetGeography() const { return Geography; }

	/** Complete coarse surface map generated before the exterior shell. */
	UPROPERTY(Transient)
	TObjectPtr<UCosmGlobalSurfaceMap> SurfaceMap;

	UFUNCTION(BlueprintPure, Category = "Planet")
	UCosmGlobalSurfaceMap* GetSurfaceMap() const { return SurfaceMap; }

	/** Set the whole-planet shell resolution before InitWithDefinition. */
	void SetShellResolution(int32 Resolution);


	const FVector& GetUniversePosMeters() const { return UniversePosM; }

	/** Applies a centre from the scene's ephemeris binding. */
	void SetUniversePosMeters(const FVector& InUniM, bool bSyncCollision = true);

	/**
	 * Presentation-only map preview: show the existing whole-planet FarShell
	 * at an arbitrary map-space location/scale while the vessel world is
	 * hidden. The body keeps its real UniversePosM and spin; map close restores
	 * the real transform and visual state.
	 */
	void SetMapPreview(bool bEnabled, const FVector& InLocationCm, double InScale);
	bool IsMapPreviewActive() const { return bMapPreviewActive; }

	/**
	 * Body spin/tilt. Rotates the whole actor so GetActorQuat() stays the
	 * world<->planet-local mapping used by the VAB and colony placement.
	 * Lighting does not hang off this actor (ACosmosLightingRig owns it).
	 */
	void SetUniverseRotation(const FQuat& Rotation, bool bSyncCollision = true);

	/** Current visual spin (identity until the scene subsystem syncs). */
	FQuat GetUniverseRotation() const;

	/**
	 * Presentation-only frame lock used by the in-world VAB: the planet keeps
	 * its true orbit position, but the visual body stops spinning around the
	 * pinned pad so the near PQS terrain stays still under the shed.
	 */
	void SetVisualRotationFrozen(bool bFrozen, const FQuat& FrozenRotation = FQuat::Identity);
	bool IsVisualRotationFrozen() const { return bVisualRotationFrozen; }
	FQuat GetFrozenVisualRotation() const { return FrozenVisualRotation; }

	UFUNCTION(BlueprintPure, Category = "Planet")
	double GetRadiusMeters() const;

	/** Surface displacement (m) for a planet-local unit direction. */
	UFUNCTION(BlueprintPure, Category = "Planet")
	double GetHeightAtDirMeters(const FVector& LocalUnitDir) const;

	/** Game thread only. Shared by scene placement and arbitrary-epoch queries. */
	static bool IsRotationEnabled();
	static FQuat RotationAt(const UPlanetDefinition& Definition, double EpochSec);
	bool SampleFixedSurface(FCosmBodyHandle Body, double EpochSec, const FVector& BodyFixedM, FCosmSurfaceSample& Out) const;
	/** Natural floor normal in inertial axes. Fixed physical stencil, independent of render LOD. */
	FVector NaturalNormal(const FCosmSurfaceSample& Sample, double SpacingM = 1.0) const;
	bool SampleSurface(FCosmBodyHandle Body, double UniverseTimeSec, const FVector& BodyRelativeM,
		FCosmSurfaceSample& OutSample) const;

protected:
	virtual void BeginPlay() override;

	void UpdateVisualState();
	void BuildOceanSphere();

	UPROPERTY(Transient)
	TObjectPtr<UCosmTerrainSampler> Sampler;

	UPROPERTY(Transient)
	TObjectPtr<UCosmPlanetGeography> Geography;

	/** Smooth cube-sphere map used by the exterior shell when the planet asks
	 *  for high-resolution orbit views. The hex map stays authoritative for
	 *  cell names/map data. */
	UPROPERTY(Transient)
	TObjectPtr<UCosmGlobalSurfaceMap> SmoothSurfaceMap;

	FVector UniversePosM = FVector::ZeroVector;
	double LastVisualLogTime = -1000.0;
	bool bVisualRotationFrozen = false;
	FQuat FrozenVisualRotation = FQuat::Identity;
	bool bFarShellOnly = false;
	bool bNearTerrainSuppressed = false;
	bool bArbiterDetailAllowed = true;
	bool bPqsOnly = false;
	bool bMapPreviewActive = false;
	bool bMapPreviewWasFarShellOnly = false;
	/** Debounce shell <-> PQS handoff so one-frame coverage holes cannot flash. */
	double LastVisualStateTime = -1.0;
	double PqsCoverageStableSec = 0.0;
	double PqsCoverageLossSec = 0.0;
};
