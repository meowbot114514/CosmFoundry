#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmOrbitalTypes.h"
#include "CosmDebris.generated.h"

class UStaticMesh;
class UInstancedStaticMeshComponent;
class UMaterialInterface;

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

	/** Read-only state, for the monitor and tests. */
	FVector GetUniversePosM() const { return UniPosM; }
	FVector GetUniverseVelMps() const { return UniVelMps; }
	double GetMassKg() const { return MassKg; }
	FVector GetSpinRad() const { return SpinWorldRad; }
	void SetSpinRad(const FVector& Spin) { SpinWorldRad = Spin; }
	FCosmBodyHandle GetBodyHandle() const { return BodyHandle; }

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
	double MassKg = 100.0;
	double Age = 0.0;
	double SurfaceAge = 0.0;
	bool bTouchedSurface = false;
};
