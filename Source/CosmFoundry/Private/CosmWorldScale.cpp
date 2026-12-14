#include "CosmWorldScale.h"

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	FCosmWorldScaleProfile MakeProfileA()
	{
		FCosmWorldScaleProfile Profile;
		Profile.Id = TEXT("A");
		Profile.Description = TEXT("Shipping defaults (1x star mass, current moon distances).");
		return Profile;
	}

	FCosmWorldScaleProfile MakeProfileB()
	{
		FCosmWorldScaleProfile Profile;
		Profile.Id = TEXT("B");
		Profile.Description = TEXT("Candidate real-scale: heavier star, wider moons, larger SOI.");
		Profile.StarGMMultiplier = 2.0;
		Profile.MoonDistanceMultiplier = 3.0;
		Profile.SOIMultiplier = 1.5;
		return Profile;
	}
}

const FCosmWorldScaleProfile& CosmWorldScale::GetProfileA()
{
	static const FCosmWorldScaleProfile Profile = MakeProfileA();
	return Profile;
}

const FCosmWorldScaleProfile& CosmWorldScale::GetProfileB()
{
	static const FCosmWorldScaleProfile Profile = MakeProfileB();
	return Profile;
}

bool CosmWorldScale::FindProfile(const FString& Id, FCosmWorldScaleProfile& OutProfile)
{
	if (Id.Equals(GetProfileA().Id, ESearchCase::IgnoreCase))
	{
		OutProfile = GetProfileA();
		return true;
	}
	if (Id.Equals(GetProfileB().Id, ESearchCase::IgnoreCase))
	{
		OutProfile = GetProfileB();
		return true;
	}
	return false;
}

bool CosmWorldScale::IsKnownProfile(const FString& Id)
{
	FCosmWorldScaleProfile Ignored;
	return FindProfile(Id, Ignored);
}

const FCosmWorldScaleProfile& CosmWorldScale::GetActiveProfile()
{
	static FString CachedId;
	static FCosmWorldScaleProfile Cached = GetProfileA();
	static bool bResolved = false;
	if (bResolved)
	{
		return Cached;
	}
	bResolved = true;
	FString Requested;
	if (FParse::Value(FCommandLine::Get(), TEXT("CosmScale="), Requested))
	{
		FCosmWorldScaleProfile Found;
		if (FindProfile(Requested, Found))
		{
			CachedId = Requested;
			Cached = Found;
		}
	}
	return Cached;
}

void CosmWorldScale::ApplyToBody(bool bIsRoot, double& InOutGM, double& InOutSemiMajorAxisM,
	double& InOutSOIRadiusM)
{
	const FCosmWorldScaleProfile& Profile = GetActiveProfile();
	if (Profile.IsIdentity())
	{
		return;
	}
	if (bIsRoot)
	{
		InOutGM *= Profile.StarGMMultiplier;
	}
	else
	{
		InOutSemiMajorAxisM *= Profile.MoonDistanceMultiplier;
	}
	if (InOutSOIRadiusM > 0.0)
	{
		InOutSOIRadiusM *= Profile.SOIMultiplier;
	}
}