#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmOrbitalTypes.h"
#include "CosmVesselRecord.h"
#include "CosmVesselSimulationSubsystem.generated.h"

class AVessel;
class ACosmVesselSwarmRenderer;
class APawn;

/**
 * Owns the data-only vessel swarm.  Only records within the player's
 * presentation radius are promoted to AVessel actors; the rest are propagated
 * analytically and rendered as map points.
 */
UCLASS()
class COSMVESSEL_API UCosmVesselSimulationSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return true; }

	FName AddRecord(
		UVesselDefinition* Definition,
		const FOrbitalElements& Elements,
		const FCosmBodyHandle& Body,
		const TArray<FCosmAntennaSpec>& Antennas,
		bool bStress,
		bool bDeepSpace);

	void ClearStressRecords();
	void UpdateOrbits(double UniverseTimeSec, bool bForce = false);
	void PromoteNearby(APawn* Viewer, double RadiusM, int32 MaxActive);
	void UpdateNearFieldRenderer(const FVector& ViewerUniM, double RadiusM);
	/** The scaled system map has no physical observer position for flight LOD. */
	void SetMapViewer(APawn* InMapViewer);

	const TArray<FCosmVesselRecord>& GetRecords() const { return Records; }
	int32 Num() const { return Records.Num(); }
	/** Changes when a record is added, removed, promoted, demoted or assigned a new orbit. */
	uint64 GetOrbitRevision() const { return OrbitRevision; }
	FCosmVesselRecord* FindRecord(FName Id);
	const FCosmVesselRecord* FindRecord(FName Id) const;
	/** Force a data record into a full AVessel (map inspection/spectate). */
	AVessel* PromoteRecord(FName Id);
	/** Return a controlled/promoted vessel to its data-only record. */
	bool DemoteRecord(FName Id);
	bool DemoteVessel(AVessel* Vessel);
	/** Gameplay may retain a promoted vessel while its per-actor flight state is in use. */
	TDelegate<bool(AVessel&)> ShouldRetainActor;

	/** Set to 0 to disable automatic orbit ticking (tests). */
	void SetOrbitUpdateInterval(double Seconds)
	{
		OrbitUpdateIntervalSec = FMath::Max(Seconds, 0.0);
	}

private:
	static bool SolveRecord(
		FCosmVesselRecord& Record,
		const FCosmBodyInfo& Body,
		double UniverseTimeSec, const UCosmOrbitSubsystem& Orbit);
	AVessel* ActivateRecord(FCosmVesselRecord& Record);
	bool CanDemote(AVessel& Vessel) const;
	void DeactivateRecord(FCosmVesselRecord& Record);
	void CollectCountMetrics(UWorld* World, double NowReal);

	UPROPERTY()
	TArray<FCosmVesselRecord> Records;
	// Index only, never keep pointers across array reallocations or swap removals.
	TMap<FName, int32> RecordById;
	UPROPERTY()
	TWeakObjectPtr<ACosmVesselSwarmRenderer> SwarmRenderer;
	TWeakObjectPtr<APawn> MapViewer;
	// The representative visual is selected once per layout revision. Do not retain assets on clear.
	uint64 ProxyRevision = MAX_uint64;
	TWeakObjectPtr<UPartDefinition> ProxyPart;
	TSet<FName> TinyProxyIds;
	TArray<FTransform> DetailedTransforms;
	TArray<FTransform> TinyTransforms;
	TMap<uint32, FCosmBodyInfo> CachedBodies;
	double LastOrbitUpdateSec = -1.0;
	double LastPromotionSec = -1.0;
	double LastCountMetricsSec = -1.0;
	double OrbitUpdateIntervalSec = 0.25;
	int32 NextId = 1;
	uint64 OrbitRevision = 0;
};
