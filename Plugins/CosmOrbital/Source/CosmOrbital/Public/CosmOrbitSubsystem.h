#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmTypes.h"
#include "CosmOrbitalTypes.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.generated.h"

/** Internal registry record (file-scope USTRUCT so the GC-visible TMap works). */
USTRUCT()
struct FCosmBodyRecord
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FName Name;

	UPROPERTY(Transient)
	FCosmBodyHandle Handle;

	UPROPERTY(Transient)
	FCosmBodyHandle Parent;

	UPROPERTY(Transient)
	FOrbitalElements Elements;

	/** Standard gravitational parameter, m^3/s^2. */
	double GM = 0.0;
	double SOIRadiusM = 0.0;
	double SurfaceRadiusM = 0.0;
	double VisualRadiusM = 0.0;

	UPROPERTY(Transient)
	TObjectPtr<UPlanetDefinition> PlanetDef = nullptr;

	UPROPERTY(Transient)
	TWeakObjectPtr<AActor> Actor = nullptr;

	FColor MapColor = FColor::White;

	FVector CachedUniM = FVector::ZeroVector;
	FVector CachedUniVelMps = FVector::ZeroVector;
};

/**
 * Registry + solver for all celestial bodies (SOI / patched conics).
 *
 * - Bodies are ON RAILS: their positions are analytic functions of universe
 *   time, so time warp of any factor is free and exact.
 * - Gravity at a point comes from the deepest body whose SOI sphere contains
 *   it (monodirectional, KSP-style). Full n-body can be added later as an
 *   alternative solver without changing any consumer.
 * - Every tick, positions are pushed to the registered surface actors, and
 *   the origin subsystem's frame anchor is fed the focus' SOI body position
 *   (see UCosmOriginSubsystem: planet-fixed world frame).
 */
UCLASS()
class COSMORBITAL_API UCosmOrbitSubsystem : public UTickableWorldSubsystem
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

	UFUNCTION(BlueprintCallable, Category = "Cosm|Orbit")
	FCosmBodyHandle RegisterBody(const FCosmBodySpec& Spec);

	UFUNCTION(BlueprintCallable, Category = "Cosm|Orbit")
	void ClearAllBodies();

	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	bool GetBodyPosition(const FCosmBodyHandle& Handle, FVector& OutUniM) const;

	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	bool GetBodyInfo(const FCosmBodyHandle& Handle, FCosmBodyInfo& OutInfo) const;

	/** Snapshot of all registered bodies (map view / UI). */
	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	void GetAllBodies(TArray<FCosmBodyInfo>& OutInfos) const;

	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	FCosmBodyHandle GetRootBodyHandle() const { return RootHandle; }

	/** Keplerian elements of a body's orbit around its parent. */
	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	bool GetBodyElements(const FCosmBodyHandle& Handle, FOrbitalElements& OutElements) const;

	/** Restore a body's parent-relative conic by stable name (save/load). */
	UFUNCTION(BlueprintCallable, Category = "Cosm|Orbit")
	bool SetBodyElementsByName(const FName& BodyName, const FOrbitalElements& Elements);

	/** Surface/visual actor registered for this body (may be null: star/comet). */
	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	AActor* GetBodyActor(const FCosmBodyHandle& Handle) const;

	/** Deepest body whose SOI contains UniPosM; root (star) is the fallback. */
	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	FCosmBodyHandle FindSOIBody(const FVector& UniPosM) const;

	/** Gravitational acceleration (m/s^2) at a universe point, from its SOI body. */
	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	FVector CalcGravityMps2(const FVector& UniPosM) const;

	/** Force a position resolve (world setup before the first tick). */
	void UpdatePositionsNow();

private:
	void ResolveAllPositions(double UniverseTimeSec);
	FVector ResolveBodyUniM(const FCosmBodyRecord& Rec, double UniverseTimeSec) const;
	void ResolveBodyState(
		const FCosmBodyRecord& Rec,
		double UniverseTimeSec,
		FVector& OutPosM,
		FVector& OutVelMps) const;
	const FCosmBodyRecord* FindRecord(const FCosmBodyHandle& Handle) const;
	void PushToActors();
	void FeedFrameAnchor();

	UPROPERTY(Transient)
	TMap<int32, FCosmBodyRecord> Bodies;

	FCosmBodyHandle RootHandle;
	int32 NextHandleId = 1;
};
