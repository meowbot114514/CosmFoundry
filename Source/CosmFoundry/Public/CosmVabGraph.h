#pragma once

#include "CoreMinimal.h"
#include "CosmVabTypes.h"

/**
 * Pure editor-graph helpers shared by the VAB subsystem and automation tests.
 *
 * The VAB stores parts as a flat array. Parent links are explicit for parts
 * placed by the player, but catalog/legacy definitions only store transforms.
 * These helpers reconstruct a contact graph, pick the primary connected
 * assembly and derive the release sequence without touching the world.
 */
namespace CosmVabGraph
{
	/** Maximum node-to-node gap treated as a structural connection (cm). */
	constexpr double DefaultContactToleranceCm = 160.0;

	/** Craft-local attachment node (centimeters). */
	FVector GetNodeLocal(const FCosmVabPart& Part, bool bTop);

	/** Craft-local part center (centimeters). */
	FVector GetPartCenterLocal(const FCosmVabPart& Part);

	/** Largest horizontal radius of the part (centimeters). */
	double GetPartRadiusCm(const FCosmVabPart& Part);

	/** True when two parts touch through an axial or radial node. */
	bool PartsTouch(
		const FCosmVabPart& A, const FCosmVabPart& B,
		double ToleranceCm = DefaultContactToleranceCm);

	/**
	 * Rebuild Parent/ParentAttach for a transform-only definition. Parts that
	 * already carry a valid parent chain are left alone. The tree is rooted at
	 * a command part when possible so deleting a lower tank removes the stack
	 * below it rather than the whole craft.
	 */
	void InferParentLinks(
		TArray<FCosmVabPart>& Parts,
		double ToleranceCm = DefaultContactToleranceCm);

	/**
	 * Connected component that owns the craft. Prefers the component with a
	 * command part, then the largest component. OutRoot receives an index in
	 * that component (INDEX_NONE for an empty craft).
	 */
	TArray<bool> ComputeConnectedParts(
		const TArray<FCosmVabPart>& Parts, int32& OutRoot);

	/** True for decouplers, fairings and parachutes. */
	bool IsReleaseEvent(const FCosmVabPart& Part);
	ECosmVabReleaseType GetReleaseType(const FCosmVabPart& Part);
	FString GetReleaseTypeLabel(ECosmVabReleaseType Type);

	/**
	 * Fill in missing release orders in a stable order: existing valid orders
	 * first, then by propulsion stage and finally bottom-to-top. An optional
	 * connectivity mask removes detached release events from the sequence.
	 */
	void NormalizeReleaseOrders(
		TArray<FCosmVabPart>& Parts, const TArray<bool>* Connected = nullptr);

	/**
	 * Assign propulsion Stage groups and per-event ActionStage from the
	 * release order. Decoupler groups follow their decoupler; fairings and
	 * parachutes stay attached to the surviving upper stack but get an action
	 * stage equal to the number of decouplers that precede them.
	 */
	void ApplyReleaseOrder(
		TArray<FCosmVabPart>& Parts, const TArray<bool>* Connected = nullptr);

	/** Build the UI rows for the current release order. */
	TArray<FCosmVabReleaseEvent> BuildReleaseEvents(
		const TArray<FCosmVabPart>& Parts,
		const TArray<bool>* Connected = nullptr);

	/** Move one event to a slot in the ordered event list and reapply stages. */
	bool MoveReleaseEvent(
		TArray<FCosmVabPart>& Parts, int32 SourcePart, int32 TargetSlot,
		const TArray<bool>* Connected = nullptr);
}