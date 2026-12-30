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
 *  - UE world coordinates are CENTIMETERS in double (UE5 large world coordinates:
 *    FVector/FTransform are double). Float32 remains for GPU vertex data, which
 *    must stay relative to a local origin (PQS chunk centre, primitive origin).
 *    UCosmOriginSubsystem owns the mapping between the two spaces and rebases
 *    the UE world origin when the focus actor drifts too far.
 *
 * Domain plugins share these reference frames. The game module binds domain
 * state to the actors and input in a particular world.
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

/** A planet sample at a stated epoch. Body-relative vectors use inertial
 * axes and metres, which remain stable when the UE world origin moves. */
struct FCosmSurfaceSample
{
	FCosmBodyHandle Body;
	double UniverseTimeSec = 0.0;
	FVector BodyRelativeM = FVector::ZeroVector;
	double DatumRadiusM = 0.0;
	double TerrainHeightM = 0.0;
	double SeaLevelM = 0.0;
	bool bHasOcean = false;

	/** Raw terrain is never replaced by water, a deck, or a clearance guard. */
	FVector BodyFixedDir = FVector::ZeroVector;
	FQuat BodyToInertial = FQuat::Identity;
	FVector AngularVelocityRad = FVector::ZeroVector;
	TOptional<double> DeckHeightM;
	TOptional<double> ClearanceGuardM;

	double GetNaturalHeightM() const { return bHasOcean ? FMath::Max(TerrainHeightM, SeaLevelM) : TerrainHeightM; }
	double GetFloorHeightM() const { return DeckHeightM ? FMath::Max(*DeckHeightM, GetNaturalHeightM()) : GetNaturalHeightM(); }
	FVector GetSurfaceVelocityMps() const
	{
		return FVector::CrossProduct(AngularVelocityRad, GetRadialUp() * (DatumRadiusM + GetFloorHeightM()));
	}
	FVector GetRadialUp() const { return BodyRelativeM.GetSafeNormal(); }
	double GetSurfaceHeightM() const { return ClearanceGuardM ? FMath::Max(*ClearanceGuardM, GetFloorHeightM()) : GetFloorHeightM(); }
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
