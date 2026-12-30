#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmTypes.h"
#include "CosmOriginSubsystem.generated.h"

/**
 * Floating origin manager: owns the mapping between double universe space
 * (meters) and UE world space (centimeters).
 *
 * UE 5.8 large-world-coordinate types (FVector, FTransform, Chaos::FReal) are
 * double, so the mapping itself stays double end to end. Float32 still bounds
 * GPU vertex data (chunk-local coordinates), a few engine fields, and the
 * int32-centimetre engine origin, which is why rebasing still exists.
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
 *    SetWorldOrigin() so world coordinates stay small for engine float
 *    fields, GPU-local vertex precision and the int32-centimetre origin.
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
	 *  those positions are mapped to world-space actor transforms.
	 *  EpochSec is the universe time the ephemeris was resolved at; when a
	 *  focus-universe provider is installed, anchor selection and rebasing use
	 *  the focus position at that epoch instead of the previous frame's actor
	 *  transform. Negative EpochSec keeps the legacy actor-transform fallback. */
	void TickAfterOrbit(double DeltaTime, double EpochSec = -1.0);
	void SetOrbitDriven(bool bInOrbitDriven) { bOrbitDriven = bInOrbitDriven; }

	/**
	 * Optional authoritative focus position for anchor selection and rebasing.
	 * The game module supplies one so a high-warp frame can recenter on the
	 * focus's current universe position rather than the actor transform that
	 * the previous frame published. Returns false to fall back to the actor.
	 */
	using FFocUniverseProvider = TFunction<bool(const AActor* Focus, double EpochSec, FVector& OutUniM)>;
	void SetFocusUniverseProvider(FFocUniverseProvider InProvider)
	{
		FocusUniverseProvider = MoveTemp(InProvider);
	}
	/** Focus universe position at EpochSec via the provider, or the actor
	 *  transform fallback. False when there is no focus actor. */
	bool ResolveFocusUniverseAt(double EpochSec, FVector& OutUniM) const;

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

	/**
	 * Handle-aware variant fed by the orbit subsystem every tick.
	 *
	 * BodyQuat is the body's rotation (body-local -> universe inertial axes,
	 * matching FCosmBodyRotation) and RotationLeverCapM is how far from the body
	 * centre the origin may co-rotate with it. Frame drag keeps the origin's
	 * body-fixed offset constant inside that lever arm, so a point resting on a
	 * spinning body keeps constant world coordinates instead of orbiting the
	 * origin and forcing a periodic rebase. Outside the lever arm (high orbits,
	 * SOI boundary, stars) the origin falls back to translation-only drag.
	 *
	 * World axes stay universe-inertial; only the origin translates along the
	 * body's spin. The near-surface Chaos bridge converts velocities, gravity
	 * and contact speeds with GetFrameCoRotOffsetUniverseM() to stay consistent
	 * with this rotating frame.
	 *
	 * When the anchor body changes or the input rotation jumps (for example
	 * when planet rotation is switched), the offsets are re-captured so the
	 * origin does not move on that frame.
	 */
	void SetFrameBody(const FCosmBodyHandle& Handle, const FVector& BodyUniM,
		const FQuat& BodyQuat = FQuat::Identity, double RotationLeverCapM = 0.0);

	/** Include the anchor body's spin in frame drag (default on). The VAB pauses
	 *  it while it freezes the planet's visual rotation. */
	void SetFrameRotationEnabled(bool bEnabled);
	bool IsFrameRotationEnabled() const { return bFrameRotationEnabled; }

	/** Universe-space offset from the anchor body centre to the origin that
	 *  rotates with the body's spin (R * C_rot), or zero when rotation drag is
	 *  inactive. The frame's rotation velocity is omega x this vector. */
	FVector GetFrameCoRotOffsetUniverseM() const;

	/** Rotation basis currently applied to the co-rotating offset (R). Consumers
	 *  comparing consecutive co-rotating offsets use the step from the previous
	 *  quat to this one to separate normal frame rotation from a re-capture. */
	FQuat GetFrameDragQuat() const { return FrameDragQuat; }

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
	/** SOI body currently driving frame drag. Diagnostic / verification hook. */
	FCosmBodyHandle GetFrameBodyHandle() const { return FrameBodyHandle; }

private:
	bool ApplyRebase(const FIntVector& NewOriginWorldCm);
	/** Re-express the current origin as BodyUniM + DragQuat * FrameRotOffsetBodyM
	 *  + FrameInertialOffsetM so the mapping stays exact after an external change. */
	void CaptureFrameOffsets();

	FVector UniverseOriginM = FVector::ZeroVector;
	TWeakObjectPtr<AActor> FocusActor;
	FFocUniverseProvider FocusUniverseProvider;

	bool bFrameBodyValid = false;
	bool bRebaseEnabled = true;
	bool bFrameDragEnabled = true;
	bool bFrameRotationEnabled = true;
	FVector FrameBodyUniM = FVector::ZeroVector;
	/** Latest body rotation from the orbit subsystem. */
	FQuat FrameBodyQuat = FQuat::Identity;
	/** Rotation basis currently applied to the co-rotating part of the offset. */
	FQuat FrameDragQuat = FQuat::Identity;
	/** Origin offset from the body centre, split into a body-fixed part inside
	 *  the lever arm and an inertial part outside it. */
	FVector FrameRotOffsetBodyM = FVector::ZeroVector;
	FVector FrameInertialOffsetM = FVector::ZeroVector;
	double FrameRotationCapM = 0.0;
	/** True on frames where frame drag actually moved the origin (enabled and
	 *  not disabled by cvars). Consumers must only apply frame-rotation terms
	 *  while this is true. */
	bool bFrameDragActive = false;
	FCosmBodyHandle FrameBodyHandle;

	/** Rebase when the focus drifts this far (m) from the current world origin.
	 *  50 km keeps the focus well inside the engine int32-centimetre origin and
	 *  keeps GPU-local vertex offsets small, while avoiding a rebase during the
	 *  final descent/touchdown where a one-frame actor/mapping mismatch is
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
