#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmTypes.h"
#include "CosmOriginSubsystem.generated.h"

/**
 * Floating origin manager: owns the mapping between double universe space
 * (meters) and float UE world space (centimeters).
 *
 * Two cooperating mechanisms:
 *
 * 1. FRAME DRAG (continuous, every frame): the focus actor's SOI body moves
 *    on rails (planets orbit their star). If we did nothing, a pawn standing
 *    on the surface would see the ground slide underneath it. Instead the
 *    uni<->world mapping is dragged along with the SOI body each frame, so
 *    the effective world frame is PLANET-FIXED: co-moving objects keep their
 *    world coordinates, and orbital motion appears as what it physically is
 *    - motion RELATIVE to the body.
 *
 * 2. WORLD ORIGIN REBASING (occasional): when the focus actor travels more
 *    than RebaseThresholdMeters from the UE world origin, we call
 *    SetWorldOrigin() so float coordinates stay small near the camera.
 *
 * The combination gives jitter-free precision from surface to orbit to
 * interplanetary space, with no loading boundaries anywhere.
 */
UCLASS()
class COSMCORE_API UCosmOriginSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem

	//~ Begin FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	//~ End FTickableGameObject

	/** Run after orbit positions and the frame anchor are resolved, before
	 *  those positions are mapped to world-space actor transforms. */
	void TickAfterOrbit(float DeltaTime);
	void SetOrbitDriven(bool bInOrbitDriven) { bOrbitDriven = bInOrbitDriven; }

	/** Universe point (m) that currently maps to UE world (0,0,0). */
	FVector GetUniverseOriginM() const { return UniverseOriginM; }

	/** Uni(m, double) -> UE world(cm, safe near origin). */
	FVector ToWorldCm(const FVector& UniM) const;

	/** UE world(cm) -> Uni(m, double). Valid anywhere. */
	FVector ToUniverseM(const FVector& WorldCm) const;

	UFUNCTION(BlueprintCallable, Category = "Cosm|Origin")
	void SetFocusActor(AActor* InFocus) { FocusActor = InFocus; }

	UFUNCTION(BlueprintPure, Category = "Cosm|Origin")
	AActor* GetFocusActor() const { return FocusActor.Get(); }

	/**
	 * Feed the on-rails universe position of the focus' SOI body every tick
	 * (UCosmOrbitSubsystem does this). Invalid (unset) = inertial frame.
	 */
	void SetFrameBodyUniM(const FVector& BodyUniM);

	/** Handle-aware variant. When the anchor body changes, the inter-body
	 *  separation is not fed into the one-frame frame-drag delta; otherwise
	 *  an SOI transition drags the whole world by the distance between the
	 *  old and new body and can visibly break planet rendering. */
	void SetFrameBody(const FCosmBodyHandle& Handle, const FVector& BodyUniM);

	/** Force the mapping so that UniAnchorM sits at world (0,0,0). World setup only. */
	void InitializeOriginAt(const FVector& UniAnchorM);

	/**
	 * Move the active world frame so NewUniverseOriginM maps to UE world zero,
	 * applying the change through the engine's world-origin shift so every
	 * registered actor/component (planet, PQS chunks, lights, vessels) moves
	 * together. Used by the VAB, which pins the local workspace to a rotating
	 * body-fixed pad without letting the rest of the scene drift by kilometres.
	 */
	bool RebaseWorldToUniverseOrigin(const FVector& NewUniverseOriginM);

	/**
	 * Pause automatic world-origin rebasing. The system map renders its own
	 * scaled scene while the real vessel keeps moving; a rebase teleports the
	 * map's debug primitives between their draw and their render, which shows
	 * up as ghost orbit lines. The map disables rebasing for its lifetime and
	 * re-enables it on close.
	 */
	void SetRebaseEnabled(bool bEnabled) { bRebaseEnabled = bEnabled; }
	bool IsRebaseEnabled() const { return bRebaseEnabled; }

	/** Pause the SOI body's frame drag (used by the ground VAB). */
	void SetFrameDragEnabled(bool bEnabled) { bFrameDragEnabled = bEnabled; }
	bool IsFrameDragEnabled() const { return bFrameDragEnabled; }

	/** Current clearance above the local surface (m), supplied by the
	 *  controller. Rebasing is suppressed near the ground so a threshold
	 *  crossing cannot shift the world during final descent/touchdown. */
	void SetSurfaceClearanceM(double InClearanceM)
	{
		SurfaceClearanceM = FMath::Max(InClearanceM, 0.0);
	}

	/** QA counters: how many times the world origin has moved, and the last
	 *  frame's SOI-body drag. Used by the landing/origin probe. */
	int32 GetRebaseCount() const { return RebaseCount; }
	FVector GetLastRebaseDeltaM() const { return LastRebaseDeltaM; }
	double GetLastFrameDragM() const { return LastFrameDragM; }

private:
	bool ApplyRebase(const FIntVector& NewOriginWorldCm);

	FVector UniverseOriginM = FVector::ZeroVector;
	TWeakObjectPtr<AActor> FocusActor;

	bool bFrameBodyValid = false;
	bool bRebaseEnabled = true;
	bool bFrameDragEnabled = true;
	FVector FrameBodyUniM = FVector::ZeroVector;
	FVector LastFrameBodyUniM = FVector::ZeroVector;
	FCosmBodyHandle FrameBodyHandle;

	/** Rebase when the focus drifts this far (m) from the current world origin.
	 *  50 km keeps float centimetre precision well under a millimetre at the
	 *  focus (LWC handles the rest) and, importantly, avoids a rebase during
	 *  the final descent/touchdown where a one-frame actor/mapping mismatch is
	 *  visible as a camera/terrain jolt. */
	static constexpr double RebaseThresholdMeters = 50000.0;

	int32 RebaseCount = 0;
	FVector LastRebaseDeltaM = FVector::ZeroVector;
	double LastFrameDragM = 0.0;
	double SurfaceClearanceM = 1.0e9;
	bool bOrbitDriven = false;
	bool bOriginLog = false;
	double OriginLogTime = -1000.0;
};
