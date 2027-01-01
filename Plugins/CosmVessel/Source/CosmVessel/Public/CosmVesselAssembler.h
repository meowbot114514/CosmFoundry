#pragma once

#include "CoreMinimal.h"
#include "CosmVesselTypes.h"

class AActor;
class USceneComponent;
class UStaticMeshComponent;
class UStaticMesh;

/**
 * Runtime vessel assembly helpers.
 *
 * The design data model is UVesselDefinition (parts + transforms + stages).
 * These helpers build stock demo craft from primitive shapes for the
 * framework milestone, aggregate mass/thrust/delta-v, and spawn the visual
 * part hierarchy on any actor. A content VAB can later author the same asset
 * type without changing flight code.
 */
namespace CosmVesselAssembler
{
	/** Engine visual lookup by definition index. Large craft share a component. */
	struct FEngineVisual
	{
		TWeakObjectPtr<UStaticMeshComponent> Mesh;
		int32 InstanceIndex = INDEX_NONE;
	};

	/** Use the same custom mesh or stock primitive for an independently detached part. */
	UStaticMesh* GetPartMesh(const UPartDefinition& Part);
	/** Two-stage launch vehicle (booster + upper stage + command pod). */
	COSMVESSEL_API UVesselDefinition* CreateDemoRocket(UObject* Outer);

	/** Structured VAB recipe -> UVesselDefinition. */
	COSMVESSEL_API UVesselDefinition* CreateConfiguredRocket(
		UObject* Outer,
		const FCosmVabConfig& Config);

	/** Reference two-stage rocket assembled entirely from the part catalog. */
	COSMVESSEL_API UVesselDefinition* CreateCatalogRocket(
		UObject* Outer,
		const FCosmVabConfig& Config);

	/** Atmospheric survey aircraft (wings + twin jets + fuselage). */
	COSMVESSEL_API UVesselDefinition* CreateDemoAircraft(UObject* Outer);

	/** Small deep-space signal satellite used by the system-wide stress test. */
	COSMVESSEL_API UVesselDefinition* CreateSignalSatellite(
		UObject* Outer, bool bOpticalTerminal = true);

	/** Aggregate mass/thrust/delta-v for the parts at or above MinStage. */
	COSMVESSEL_API FCosmVesselStats ComputeStats(
		const UVesselDefinition& Definition,
		int32 MinStage);

	/**
	 * Lowest point of the active stack below the flight root (meters).
	 * Uses the physics collision proxy, so a visual swap cannot move it.
	 */
	COSMVESSEL_API double ComputeLowestPartBottomM(
		const UVesselDefinition& Definition,
		int32 MinStage);

	/** Ground contact clearance from the flight root (meters, >= 0.5). */
	COSMVESSEL_API double ComputeGroundContactClearanceM(
		const UVesselDefinition& Definition,
		int32 MinStage);

	/** Build decoupler links from a craft definition, sorted by decoupler
	 *  stage. ChildPartIndices point into Definition.Parts. */
	COSMVESSEL_API TArray<FCosmDecouplerLink> BuildDecouplerLinks(
		const UVesselDefinition& Definition);

	/** Resolve just the release being fired. Same-stage decouplers release one stage together. */
	COSMVESSEL_API bool FindStageDecouplerLink(
		const UVesselDefinition& Definition, int32 Stage, FCosmDecouplerLink& OutLink);

	/** Clone selected parts into a new definition with stage numbers rebased
	 *  so the lowest child stage becomes 0. */
	COSMVESSEL_API UVesselDefinition* BuildSubVesselDefinition(
		const UVesselDefinition& Source,
		const TArray<int32>& PartIndices,
		UObject* Outer,
		int32& OutMinStage);

	/**
	 * Spawn part visuals attached to AttachRoot. Large designs use instanced batches
	 * of like parts within a stage. OutMeshes and OutStages are parallel.
	 */
	COSMVESSEL_API void BuildPartVisuals(
		AActor* Owner,
		USceneComponent* AttachRoot,
		const UVesselDefinition& Definition,
		int32 MinStage,
		TArray<UStaticMeshComponent*>& OutMeshes,
		TArray<int32>& OutStages,
		TArray<int32>* OutPartIndices = nullptr,
		TMap<int32, FEngineVisual>* OutEngineVisuals = nullptr);

	/**
	 * Destroy a part visual component and any detail children attached to it.
	 * Base components remain in OutMeshes/PartMeshes (one per part); details
	 * hang under their base so flex and transform updates move them together.
	 */
	COSMVESSEL_API void DestroyPartVisualTree(UStaticMeshComponent* Root);

	/** Destroy released components, preserving the surviving meshes and their order. */
	COSMVESSEL_API void RemoveReleasedVisuals(int32 MinStage,
		TArray<TObjectPtr<UStaticMeshComponent>>& Meshes, TArray<int32>& Stages,
		TArray<int32>* PartIndices = nullptr);
}
