#pragma once

#include "CoreMinimal.h"
#include "CosmTypes.generated.h"

/**
 * CosmCore: shared universe-scale foundations.
 *
 * UNITS & COORDINATES (read this before touching anything):
 *  - Universe coordinates ("Uni") are in METERS, double precision, in an inertial
 *    frame fixed to the star-system barycenter. UE5 FVector is double, so we use
 *    FVector directly, but always name uni-space variables clearly (e.g. FocusUniM).
 *  - UE world coordinates are CENTIMETERS, float-safe only within ~20km of the
 *    world origin. UCosmOriginSubsystem owns the mapping between the two spaces
 *    and rebases the UE world origin when the focus actor drifts too far.
 *
 * EXTENSION CONTRACT:
 *  - Other Cosm* plugins may depend ONLY on CosmCore types + subsystems.
 *  - Cross-system communication goes through UCosmosEventBusSubsystem, never
 *    through direct references, so systems can be swapped or disabled per-feature.
 */

/** Handle to a registered celestial body (UCosmOrbitSubsystem). 0 = invalid/root. */
USTRUCT(BlueprintType)
struct FCosmBodyHandle
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cosm")
	int32 Handle = 0;

	bool IsValid() const { return Handle != 0; }
	bool operator==(const FCosmBodyHandle& Other) const { return Handle == Other.Handle; }
};

/** Generic event payload published through the event bus. */
USTRUCT(BlueprintType)
struct FCosmosEvent
{
	GENERATED_BODY()

	/** Convenience name, usually identical to the channel this was published on. */
	UPROPERTY(BlueprintReadWrite, Category = "Cosm")
	FName EventName;

	UPROPERTY(BlueprintReadWrite, Category = "Cosm")
	FVector LocationUniM = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Cosm")
	double DoubleValue = 0.0;

	UPROPERTY(BlueprintReadWrite, Category = "Cosm")
	int32 IntValue = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Cosm")
	FCosmBodyHandle Body;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FCosmosEventSignature, const FCosmosEvent&, Event);

/** Well-known event channels (FName literals, used by systems and content alike). */
namespace ECosmEventChannels
{
	inline static const FName TimeWarpChanged = FName(TEXT("Cosm.Time.WarpChanged"));
	inline static const FName VesselModeChanged = FName(TEXT("Cosm.Vessel.ModeChanged"));
	inline static const FName BuildingPlaced = FName(TEXT("Cosm.Colony.BuildingPlaced"));
}
