#pragma once

#include "CoreMinimal.h"

#include "CosmVesselTypes.h"

/**
 * Structural topology of an assembled vessel: which part hangs off which, the
 * joints between them, and the loads those joints carry.
 *
 * The runtime definition stores transforms only, so the graph is inferred from
 * contact geometry once per assembly. It is the single source of truth for
 * subtree cuts: staging keeps its stage grouping, while fracture and fairing
 * release detach whole branches instead of a single part.
 */
namespace CosmStructure
{
	/** One rigid joint between a parent part and the child hanging off it. */
	struct FCosmJoint
	{
		int32 ParentIndex = INDEX_NONE;
		int32 ChildIndex = INDEX_NONE;
		/** Joint position in the vessel's local frame (cm). */
		FVector LocalPointCm = FVector::ZeroVector;
	};

	struct COSMVESSEL_API FCosmGraph
	{
		/** One entry per non-root part. */
		TArray<FCosmJoint> Joints;
		/** Parent index per part; INDEX_NONE for roots. */
		TArray<int32> ParentOf;
		/** Child indices per part, ordered by index. */
		TArray<TArray<int32>> ChildrenOf;
		/** Parts with no parent: the command stack, plus any detached debris. */
		TArray<int32> Roots;

		bool IsValid() const { return ParentOf.Num() > 0; }
		bool HasPart(int32 Index) const { return ParentOf.IsValidIndex(Index); }
		int32 NumParts() const { return ParentOf.Num(); }

		/**
		 * Every part hanging off PartIndex, including PartIndex itself, in
		 * depth-first order. Returns the count written to OutIndices.
		 */
		int32 Subtree(int32 PartIndex, TArray<int32>& OutIndices) const;

		/** True when every part reaches a root without revisiting one. */
		bool IsForest() const;
	};

	/**
	 * Do two parts share a joint? Axial nodes first, then side-by-side radial
	 * contact, then overlapping stack sections. The tolerance is the gap that
	 * still counts as welded.
	 */
	COSMVESSEL_API bool PartsTouch(
		const FCosmVesselPartInstance& A, const FCosmVesselPartInstance& B,
		double ToleranceCm = 5.0);

	/** Infer the graph from geometry. Indices match the input array exactly. */
	COSMVESSEL_API FCosmGraph BuildGraph(
		TConstArrayView<FCosmVesselPartInstance> Parts, double ToleranceCm = 5.0);

	COSMVESSEL_API FCosmGraph BuildGraph(
		const UVesselDefinition& Definition, double ToleranceCm = 5.0);

	/** Sum of PartMassKg over the subtree rooted at PartIndex. */
	COSMVESSEL_API double SubtreeMassKg(
		const FCosmGraph& Graph, TConstArrayView<double> PartMassKg, int32 PartIndex);

	/**
	 * Static load carried by the joint above PartIndex: the subtree mass times
	 * the acceleration pushing it. Zero for roots, which carry no joint.
	 */
	COSMVESSEL_API double JointLoadN(
		const FCosmGraph& Graph, TConstArrayView<double> PartMassKg,
		int32 PartIndex, double AccelMps2);

	/** Half-length along the part's local Z, in centimetres. */
	COSMVESSEL_API double PartHalfLengthCm(const FCosmVesselPartInstance& Instance);

	/** Largest horizontal half-extent of the part, in centimetres. */
	COSMVESSEL_API double PartRadiusCm(const FCosmVesselPartInstance& Instance);
}
