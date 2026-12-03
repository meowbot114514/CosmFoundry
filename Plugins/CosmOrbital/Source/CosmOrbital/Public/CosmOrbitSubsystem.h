#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmTypes.h"
#include "CosmOrbitalTypes.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.generated.h"

DECLARE_MULTICAST_DELEGATE(FCosmEphemerisUpdated);

struct FCosmSimulationStep;

/**
 * Registry + solver for all celestial bodies (SOI / patched conics).
 *
 * - Bodies are ON RAILS: their positions are analytic functions of universe
 *   time, so time warp of any factor is free and exact.
 * - Gravity at a point comes from the deepest body whose SOI sphere contains
 *   it (monodirectional, KSP-style). Full n-body can be added later as an
 *   alternative solver without changing any consumer.
 * - Every tick, the published ephemeris feeds the focus body's origin frame.
 */
UCLASS()
class COSMORBITAL_API UCosmOrbitSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem

	UFUNCTION(BlueprintCallable, Category = "Cosm|Orbit")
	FCosmBodyHandle RegisterBody(const FCosmBodySpec& Spec);

	UFUNCTION(BlueprintCallable, Category = "Cosm|Orbit")
	void ClearAllBodies();

	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	bool GetBodyPosition(const FCosmBodyHandle& Handle, FVector& OutUniM) const;

	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	bool GetBodyInfo(const FCosmBodyHandle& Handle, FCosmBodyInfo& OutInfo) const;

	/** Sample at the caller's state epoch without changing the published snapshot. */
	bool GetBodyInfoAtTime(const FCosmBodyHandle& Handle, double UniverseTimeSec, FCosmBodyInfo& OutInfo) const;

	FCosmEphemerisUpdated& OnEphemerisUpdated() { return EphemerisUpdated; }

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

	/** Deepest body whose SOI contains UniPosM; root (star) is the fallback. */
	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	FCosmBodyHandle FindSOIBody(const FVector& UniPosM) const;

	/** Evaluate SOI spheres at the same epoch as UniPosM. */
	FCosmBodyHandle FindSOIBodyAtTime(const FVector& UniPosM, double UniverseTimeSec) const;

	/** Gravitational acceleration (m/s^2) at a universe point, from its SOI body. */
	UFUNCTION(BlueprintPure, Category = "Cosm|Orbit")
	FVector CalcGravityMps2(const FVector& UniPosM) const;

	/** Force a position resolve (world setup before the first tick). */
	void UpdatePositionsNow();

private:
	struct FCosmBodyRecord
	{
		FCosmBodyInfo Info;
		FOrbitalElements Elements;
	};

	void ResolveAllPositions(double UniverseTimeSec);
	void AdvanceEphemeris(const FCosmSimulationStep& Step);
	FVector ResolveBodyUniM(const FCosmBodyRecord& Rec, double UniverseTimeSec) const;
	void ResolveBodyState(
		const FCosmBodyRecord& Rec,
		double UniverseTimeSec,
		FVector& OutPosM,
		FVector& OutVelMps) const;
	const FCosmBodyRecord* FindRecord(const FCosmBodyHandle& Handle) const;
	FCosmBodyHandle FindSOIBodyInternal(const FVector& UniPosM, TOptional<double> UniverseTimeSec) const;
	void FeedFrameAnchor();

	TMap<int32, FCosmBodyRecord> Bodies;
	FCosmEphemerisUpdated EphemerisUpdated;

	FCosmBodyHandle RootHandle;
	int32 NextHandleId = 1;
};
