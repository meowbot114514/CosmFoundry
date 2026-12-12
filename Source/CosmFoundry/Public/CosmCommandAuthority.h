#pragma once

#include "CoreMinimal.h"

class AVessel;

/** Only the pilot is transmitting a new command. The other sources run on board. */
enum class ECosmFlightCommandSource : uint8
{
	Pilot,
	Transfer,
	Script,
	Rendezvous,
	LunarMission
};

namespace CosmCommandAuthority
{
	/** Resolve a player-issued command. Running onboard tasks do not re-check the uplink. */
	COSMFOUNDRY_API bool CanCommand(const AVessel& Vessel);
}
