#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmChaosVesselBody.generated.h"

class UBoxComponent;
class UPhysicalMaterial;
class UVesselDefinition;

/** One contact hit reported by the Chaos body, in world centimetres. */
struct FCosmChaosBodyHit
{
	FVector PointWorldCm = FVector::ZeroVector;
	FVector NormalWorld = FVector::UpVector;
	FVector NormalImpulse = FVector::ZeroVector;
	FVector PreStepVelCmS = FVector::ZeroVector;
	FVector PreStepAngVelRadS = FVector::ZeroVector;
	int32 PartIndex = INDEX_NONE;
};

/** Local shape of one active part in the compound body (actor-local cm). */
struct FCosmChaosShapeInfo
{
	FTransform LocalTransform = FTransform::Identity;
	FVector ExtentCm = FVector(1.0, 1.0, 1.0);
	double VolumeLiters = 0.;
	/** Share of the owning part's mass carried by this shape (1 for single-shape parts). */
	double MassShare = 1.0;
	int32 PartIndex = INDEX_NONE;
};

/**
 * Chaos rigid-body compound for a vessel: one simulated root body with a welded
 * collision shape per active part (matching the part collision proxies/visuals).
 * Ground and launch pad collide as static/kinematic Chaos geometry.
 */
UCLASS()
class COSMVESSEL_API ACosmChaosVesselBody : public AActor
{
	GENERATED_BODY()

public:
	ACosmChaosVesselBody();

	void BuildCompound(
		const UVesselDefinition& Definition, int32 CurrentStage,
		double MassKg, const FVector& CenterOfMassLocalM,
		const FVector& WorldLocCm, const FQuat& WorldRot,
		const FVector& WorldVelCmS, const FVector& WorldAngVelRadS,
		const TArray<double>& PartMassKg);
	/** Update total mass and centre of mass after propellant burn or ablation. */
	void UpdateMassProperties(double MassKg, const FVector& CenterOfMassLocalM,
		const TArray<double>& PartMassKg);

	void SetBodyTransformWorld(const FVector& WorldLocCm, const FQuat& WorldRot);
	void SetBodyVelocities(const FVector& WorldVelCmS, const FVector& WorldAngVelRadS);
	void SetSimulating(bool bEnable);
	bool IsBodySimulating() const;

	FVector GetBodyLocationCm() const;
	FQuat GetBodyRotation() const;
	FVector GetBodyLinearVelocityCmS() const;
	FVector GetBodyAngularVelocityRadS() const;
	FVector GetCenterOfMassWorldCm() const;

	void AddAccelerationCmS2(const FVector& AccelCmS2);
	void AddForceAtWorldCm(const FVector& ForceKgCmS2, const FVector& WorldPointCm);
	void AddAngularAccelerationRadS2(const FVector& AngAccelRadS2);

	void SetPreStepKinematics(const FVector& VelCmS, const FVector& AngVelRadS)
	{
		PreStepVelCmS = VelCmS;
		PreStepAngVelRadS = AngVelRadS;
	}
	const TArray<FCosmChaosBodyHit>& GetPendingHits() const { return PendingHits; }
	void ClearPendingHits() { PendingHits.Reset(); }
	int32 GetShapeCount() const { return ShapeCount; }
	const TArray<FCosmChaosShapeInfo>& GetShapeInfos() const { return ShapeInfos; }
	double GetBuiltMassKg() const { return BuiltMassKg; }
	FVector GetBuiltCenterOfMassLocalCm() const { return BuiltCenterOfMassLocalCm; }
	/** Actual simulated Chaos body mass in kg (from the welded part shapes). */
	double GetBodyMassKg() const;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	UFUNCTION()
	void HandleComponentHit(UPrimitiveComponent* HitComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, FVector NormalImpulse, const FHitResult& Hit);

	UPROPERTY(Transient)
	TObjectPtr<UBoxComponent> Core;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UPrimitiveComponent>> PartShapes;

	/** Per-shape contact material; its density encodes that part's current mass. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UPhysicalMaterial>> PartShapeMaterials;

	TArray<FCosmChaosShapeInfo> ShapeInfos;

	UPROPERTY(Transient)
	TObjectPtr<UPhysicalMaterial> ContactMaterial;

	TArray<FCosmChaosBodyHit> PendingHits;
	FVector PreStepVelCmS = FVector::ZeroVector;
	FVector PreStepAngVelRadS = FVector::ZeroVector;
	FVector BuiltCenterOfMassLocalCm = FVector::ZeroVector;
	FVector ShapeCenterOfMassLocalCm = FVector::ZeroVector;
	double BuiltMassKg = 0.0;
	int32 ShapeCount = 0;
};
