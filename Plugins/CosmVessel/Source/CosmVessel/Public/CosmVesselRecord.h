#pragma once

#include "CoreMinimal.h"
#include "CosmOrbitalTypes.h"
#include "CosmVesselTypes.h"
#include "CosmVesselRecord.generated.h"

class AVessel;
class UVesselDefinition;

/** Runtime state that must survive AVessel <-> data-only transitions. */
USTRUCT(BlueprintType)
struct COSMVESSEL_API FCosmVesselRuntimeState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	int32 CurrentStage = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	TArray<double> StageFuelKg;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	double Throttle = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	uint8 SasMode = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	FRotator SasHoldRotation = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	FVector SasNodeDirection = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	bool bSasTargetValid = false;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	FVector ManualAngularVelocityLocalRad = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	bool bLandedSleep = false;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	bool bStrutsEnabled = false;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	bool bStructuralFailure = false;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	double HeatFluxWm2 = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	double HeatTempK = 300.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	FRotator ActorRotation = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	FVector GuidanceDirection = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|State")
	float GuidanceThrottleAxis = 0.0f;
};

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

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Record")
	FCosmVesselRuntimeState RuntimeState;

	/** AVessel presentation proxy; valid only for promoted near-field records. */
	TWeakObjectPtr<AVessel> ActiveActor;

	bool IsActive() const { return ActiveActor.IsValid(); }
};