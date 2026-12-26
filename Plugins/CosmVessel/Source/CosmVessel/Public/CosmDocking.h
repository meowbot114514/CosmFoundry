#pragma once

#include "CoreMinimal.h"
#include "CosmDocking.generated.h"

class UVesselDefinition;
class AVessel;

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
	/** Unique latch episode, preserved across save/load. Older connections have no ID. */
	UPROPERTY() FGuid CaptureId;
	/** Signed propellant actually transferred over this connection in kg, host to guest. */
	UPROPERTY() double NetFuelToGuestKg = 0.0;
};

namespace CosmDocking
{
	/** Find two free matching ports. Preferred IDs are part indices, not offsets
	 * in the filtered list. Separation is target minus ship, in inertial metres. */
	COSMVESSEL_API bool SelectFreePair(const AVessel& Ship, const AVessel& Target, const FVector& Separation,
		FCosmDockingPort& A, FCosmDockingPort& B, int32 PreferredShip = INDEX_NONE, int32 PreferredTarget = INDEX_NONE);
	/** Validate a forest of single-level stations with one joint per physical port. */
	COSMVESSEL_API bool ValidateTopology(const TArray<FCosmDockingJoint>& Joints, FString& Error);
	COSMVESSEL_API bool ReadPort(const UVesselDefinition* Design, int32 FirstStage, int32 PartIndex, FCosmDockingPort& Out);
	COSMVESSEL_API bool ValidJoint(const FCosmDockingJoint& Joint, const UVesselDefinition* Host, int32 HostStage,
		const UVesselDefinition* Guest, int32 GuestStage);
}
