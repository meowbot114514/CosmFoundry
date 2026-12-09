#pragma once

#include "CoreMinimal.h"
#include "CosmOrbitalTypes.h"
#include "CosmVesselTypes.h"
#include "CosmVesselRecord.generated.h"

class AVessel;
class UVesselDefinition;

/**
 * Data-only satellite/vessel record.  Full AVessel actors are promoted only
 * near the player; the swarm itself lives in flat arrays and is propagated
 * analytically.
 */
USTRUCT(BlueprintType)
struct COSMVESSEL_API FCosmVesselRecord
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	FName Id;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	TObjectPtr<UVesselDefinition> Definition = nullptr;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	FOrbitalElements Elements;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	FCosmBodyHandle Body;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	double EpochSec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	FVector PositionM = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	FVector VelocityMps = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	TArray<FCosmAntennaSpec> Antennas;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	bool bStress = false;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	bool bDeepSpace = false;

	/** AVessel presentation proxy; valid only for promoted near-field records. */
	TWeakObjectPtr<AVessel> ActiveActor;

	bool IsActive() const { return ActiveActor.IsValid(); }
};