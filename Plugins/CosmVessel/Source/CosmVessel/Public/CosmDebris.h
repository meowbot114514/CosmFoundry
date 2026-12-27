#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmOrbitalTypes.h"
#include "CosmDebris.generated.h"

class UStaticMesh;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class AVessel;

/**
 * A detached part/stage. It carries a full universe-space state (double
 * meters), not a world-space Chaos body, so it survives floating-origin
 * rebases and can coast or reenter independently of the parent vessel.
 */
UCLASS()
class COSMVESSEL_API ACosmDebris : public AActor
{
	GENERATED_BODY()

public:
	ACosmDebris();

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** Read-only state, for the monitor and tests. */
	FVector GetUniversePosM() const { return UniPosM; }
	FVector GetUniverseVelMps() const { return UniVelMps; }
	double GetMassKg() const { return MassKg; }
	double GetTemperatureK() const { return TemperatureK; }
	void SetTemperatureK(double ValueK) { TemperatureK = ValueK; }
	FVector GetSpinRad() const { return SpinWorldRad; }
	void SetSpinRad(const FVector& Spin) { SpinWorldRad = Spin; }
	FCosmBodyHandle GetBodyHandle() const { return BodyHandle; }
	FQuat GetUniverseAttitude() const { return UniAttitude; }
	double GetCapsuleRadiusM() const { return CapsuleRadiusM; }
	double GetCapsuleHalfLengthM() const { return CapsuleHalfLengthM; }
	double GetInertiaKgM2() const { return InertiaKgM2; }
	/** Number of rigid-body collision impulses applied to this piece. */
	int32 GetCollisionCount() const { return CollisionCount; }
	double GetAgeSec() const { return Age; }

	/** Rigid-body collision response: impulse at a universe-space point (N*s). */
	void ApplyCollisionImpulse(const FVector& ImpulseWorldNs, const FVector& ContactPointUniM);
	/** Position correction from a collision solver (universe metres). */
	void TranslateUniverse(const FVector& DeltaUniM);
	/** Replay an impulse through the actor fields for tests/diagnostics. */
	bool IsDebrisActive() const { return bDebrisActive; }

	/** Ignore the just-separated vessel and sibling pieces until their initial overlap clears. */
	void SetSeparationGrace(double GraceSec, const AVessel* InIgnoreVessel, int32 InGroup);
	bool IsCollisionIgnoredWith(const AVessel& Vessel) const;
	bool IsCollisionIgnoredWith(const ACosmDebris& Other) const;
	/** Push the latest universe state to the actor transform immediately. */
	void SyncVisualTransform();

	void InitDebris(
		const FCosmBodyHandle& InBody,
		const FTransform& WorldTransform,
		const FVector& InUniPosM,
		const FVector& InUniVelMps,
		UStaticMesh* InMesh,
		UMaterialInterface* InMaterial,
		const FVector& InWorldScale,
		double InMassKg,
		const UInstancedStaticMeshComponent* SourceInstances = nullptr);

private:
	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> MeshComp;

	FCosmBodyHandle BodyHandle;
	FVector UniPosM = FVector::ZeroVector;
	FVector UniVelMps = FVector::ZeroVector;
	FVector SpinWorldRad = FVector::ZeroVector;
	FQuat UniAttitude = FQuat::Identity;
	double MassKg = 100.0;
	double TemperatureK = 300.0;
	double InertiaKgM2 = 100.0;
	double CapsuleRadiusM = 0.5;
	double CapsuleHalfLengthM = 0.0;
	double Age = 0.0;
	double SurfaceAge = 0.0;
	int32 CollisionCount = 0;
	bool bTouchedSurface = false;
	bool bDebrisActive = false;
	/** Separation collision grace (measured against Age). */
	double CollisionGraceUntilAgeSec = 0.0;
	TWeakObjectPtr<const AVessel> IgnoreVessel;
	int32 SeparationGroup = 0;
};
