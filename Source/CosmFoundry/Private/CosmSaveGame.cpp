#include "CosmSaveGame.h"

#include "Misc/App.h"

bool UCosmSaveGame::ValidateBaseAndCrew(FString& OutError) const
{
	if (Header.Schema < 6) { return true; }
	TSet<FGuid> Fleet;
	for (const auto& Ship : Vessels) { Fleet.Add(Ship.PersistentId); }
	if ((BaseVesselId.IsValid() && !Fleet.Contains(BaseVesselId))
		|| (!LaunchSiteDir.IsZero() && !LaunchSiteDir.IsNormalized())
		|| BaseStage < 0 || BaseStage > 4)
	{
		OutError = TEXT("Invalid base vessel or launch site in save");
		return false;
	}
	for (const auto& Freight : Transport.Flights)
	{
		if (!Career.bEnabled || !Career.bIndustrial || Freight.VesselId == BaseVesselId || !Fleet.Contains(Freight.VesselId)
			|| Career.FlightCrew.FindRef(Freight.VesselId) != Freight.Crew)
		{
			OutError = TEXT("Freight must belong to a live vessel with a matching crew roster");
			return false;
		}
	}
	if (!Career.bEnabled) { return true; }
	if (!BaseVesselId.IsValid() || Career.BaseShip != BaseVesselId
		|| !LaunchSiteDir.Equals(Career.HangarDir, 1.e-5)
		|| (Career.FlightId.IsValid() && (!Fleet.Contains(Career.FlightId) || Career.FlightId == BaseVesselId)))
	{
		OutError = TEXT("Career base or active flight is missing from the saved fleet");
		return false;
	}
	// Delivered observations remain valid after recovery. Only the live roster needs a ship.
	for (const auto& Assignment : Career.FlightCrew)
	{
		if (!Fleet.Contains(Assignment.Key) || Assignment.Key == BaseVesselId)
		{
			OutError = TEXT("Crew assigned to an unknown vessel");
			return false;
		}
	}
	return true;
}

bool UCosmSaveGame::ValidateHeader(
	const FCosmSaveHeader& InHeader, FString& OutError)
{
	if (InHeader.Format != TEXT("cosmfoundry.save"))
	{
		OutError = FString::Printf(
			TEXT("Not a CosmFoundry save (format=%s)"), *InHeader.Format);
		return false;
	}
	if (InHeader.Schema <= 0)
	{
		OutError = TEXT("Save schema is missing or invalid");
		return false;
	}
	if (InHeader.Schema > CurrentSchema)
	{
		OutError = FString::Printf(
			TEXT("Save schema %d is newer than supported schema %d"),
			InHeader.Schema, CurrentSchema);
		return false;
	}
	if (!FMath::IsFinite(InHeader.UniverseTimeSec)
		|| InHeader.UniverseTimeSec < 0.0)
	{
		OutError = TEXT("Save universe time is invalid");
		return false;
	}
	return true;
}
