#pragma once

#include "CoreMinimal.h"
#include "CosmDocking.generated.h"

class UVesselDefinition;

struct FCosmDockingPort
{
	int32 PartIndex = INDEX_NONE;
	FName Size;
	FVector PositionLocalM = FVector::ZeroVector;
	FVector NormalLocal = FVector::UpVector;
};

/** Rigid connection between two independent vessel identities. Both hulls retain their own parts and fuel. */
USTRUCT()
struct FCosmDockingJoint
{
	GENERATED_BODY()
	UPROPERTY() FGuid HostId;
	UPROPERTY() FGuid GuestId;
	UPROPERTY() int32 HostPort = INDEX_NONE;
	UPROPERTY() int32 GuestPort = INDEX_NONE;
	UPROPERTY() FVector GuestOffsetLocalM = FVector::ZeroVector;
	UPROPERTY() FQuat GuestRotationLocal = FQuat::Identity;
};

namespace CosmDocking
{
	/** Validate a forest of single-level stations with one joint per physical port. */
	COSMVESSEL_API bool ValidateTopology(const TArray<FCosmDockingJoint>& Joints, FString& Error);
	COSMVESSEL_API bool ReadPort(const UVesselDefinition* Design, int32 FirstStage, int32 PartIndex, FCosmDockingPort& Out);
	COSMVESSEL_API bool ValidJoint(const FCosmDockingJoint& Joint, const UVesselDefinition* Host, int32 HostStage,
		const UVesselDefinition* Guest, int32 GuestStage);
}
