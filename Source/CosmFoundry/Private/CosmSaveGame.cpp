#include "CosmSaveGame.h"

#include "Misc/App.h"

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
