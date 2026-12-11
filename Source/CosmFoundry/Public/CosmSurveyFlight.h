#pragma once

#include "CoreMinimal.h"
#include "CosmSurveyFlight.generated.h"

/** Survey aircraft targets in the landing tile. Heading is clockwise from local north. */
USTRUCT()
struct FCosmSurveyCruise
{
	GENERATED_BODY()

	UPROPERTY() double HeadingDeg = 0.0;
	UPROPERTY() double ClearanceM = 100.0;
	UPROPERTY() double GroundSpeedMps = 75.0;

	bool IsValid() const
	{
		return FMath::IsFinite(HeadingDeg) && FMath::IsFinite(ClearanceM) && FMath::IsFinite(GroundSpeedMps)
			&& ClearanceM >= 2.0 && ClearanceM <= 100000.0 && GroundSpeedMps >= 5.0 && GroundSpeedMps <= 2000.0;
	}
};

/** Persisted only when piloting the survey aircraft. Position is tile east/north/up in metres. */
USTRUCT()
struct FCosmSurveyFlight
{
	GENERATED_BODY()

	UPROPERTY() FVector TilePositionM = FVector::ZeroVector;
	UPROPERTY() FQuat TileAttitude = FQuat::Identity;
	UPROPERTY() double ManualSpeedMps = 40.0;
	UPROPERTY() double TrackDeg = 0.0;
	UPROPERTY() double GroundSpeedMps = 0.0;
	UPROPERTY() TOptional<FCosmSurveyCruise> Cruise;

	bool IsValid() const
	{
		return !TilePositionM.ContainsNaN() && !TileAttitude.ContainsNaN() && TileAttitude.IsNormalized()
			&& FMath::IsFinite(ManualSpeedMps) && ManualSpeedMps >= 5.0 && ManualSpeedMps <= 2000.0
			&& FMath::IsFinite(TrackDeg) && FMath::IsFinite(GroundSpeedMps) && GroundSpeedMps >= 0.0
			&& GroundSpeedMps <= 2000.001 && (!Cruise || Cruise->IsValid());
	}
};
