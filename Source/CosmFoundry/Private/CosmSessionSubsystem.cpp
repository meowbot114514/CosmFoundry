#include "CosmSessionSubsystem.h"

void UCosmSessionSubsystem::ResetForNewGame()
{
	bSurfaceMode = false;
	SpaceTimeSec = 0.0;
	const auto* Defaults = GetDefault<UCosmSessionSubsystem>();
	StarLightColor = Defaults->StarLightColor;
	StarLightIntensity = Defaults->StarLightIntensity;
	StarTemperatureK = Defaults->StarTemperatureK;
	Landing = FCosmLandingSite{};
	FlightHandoff = FCosmFlightHandoff{};
	HandoffCraft = nullptr;
	bHasVabConfig = false;
	VabConfig = FCosmVabConfig{};
}
