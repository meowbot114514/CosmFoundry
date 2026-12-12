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

void UCosmSessionSubsystem::BeginFlightHandoff(const FCosmFlightHandoff& Snapshot, const FCosmLandingSite& Site,
	const UVesselDefinition* Craft)
{
	FlightHandoff = Snapshot;
	Landing = Site;
	SpaceTimeSec = Snapshot.EpochSec;
	bSurfaceMode = Snapshot.Mode == ECosmHandoffMode::EntryToSurface;
	HandoffCraft = Craft ? DuplicateObject<UVesselDefinition>(Craft, this, MakeUniqueObjectName(this, UVesselDefinition::StaticClass())) : nullptr;
	if (HandoffCraft)
	{
		TMap<UPartDefinition*, UPartDefinition*> CopiedParts;
		for (FCosmVesselPartInstance& Instance : HandoffCraft->Parts)
		{
			if (UPartDefinition* Source = Instance.Part; Source && !Source->IsIn(HandoffCraft))
			{
				UPartDefinition*& Copy = CopiedParts.FindOrAdd(Source);
				if (!Copy)
				{
					Copy = DuplicateObject<UPartDefinition>(Source, HandoffCraft,
						MakeUniqueObjectName(HandoffCraft, UPartDefinition::StaticClass()));
				}
				Instance.Part = Copy;
			}
		}
	}
}
