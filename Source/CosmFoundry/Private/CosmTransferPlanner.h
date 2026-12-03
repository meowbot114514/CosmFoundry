#pragma once

#include "CosmTransferPlan.h"

class AVessel;
class UCosmOrbitSubsystem;
struct FCosmBodyInfo;

namespace CosmTransferPlanner
{
	double WrapPositiveAngle(double Angle);
	FString FormatDuration(double Seconds);
	double ParkingRadiusForBody(const FCosmBodyInfo& Body);

	bool BuildRoute(const UCosmOrbitSubsystem& Orbit, FCosmBodyHandle Start, FCosmBodyHandle Target,
		TArray<FCosmTransferRouteStep>& OutRoute);
	bool BuildPlan(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmBodyHandle Target,
		FCosmTransferPlan& OutPlan);
	bool BuildLegPlan(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, const FCosmTransferRouteStep& Step,
		FCosmTransferPlan& OutPlan);
}
