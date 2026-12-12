#include "CosmCommandAuthority.h"

#include "CosmCareerSubsystem.h"
#include "CosmSignalSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

bool CosmCommandAuthority::CanCommand(const AVessel& Vessel)
{
	const UWorld* World = Vessel.GetWorld();
	const UCosmSignalSubsystem* Signal = World ? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	if (!Signal || !Signal->IsCareerMode())
	{
		return true;
	}

	UGameInstance* Game = World->GetGameInstance();
	const UCosmCareerSubsystem* Career = Game ? Game->GetSubsystem<UCosmCareerSubsystem>() : nullptr;
	return Signal->CanCommand(Vessel, Career && Career->HasCrew(Vessel));
}
