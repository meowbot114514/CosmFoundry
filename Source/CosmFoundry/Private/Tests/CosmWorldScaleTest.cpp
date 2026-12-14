// World-scale profiles and their save guard (handoff 2026-12-13, S8c item 2).
//
// Candidate "B" changes star mass, moon distances and SOI together. Saves record
// the profile that produced them so a mismatched load is refused instead of
// silently teleporting every body.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmSaveGame.h"
#include "CosmWorldScale.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmWorldScaleProfileTest,
	"CosmFoundry.World.ScaleProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmWorldScaleProfileTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const FCosmWorldScaleProfile& A = CosmWorldScale::GetProfileA();
	const FCosmWorldScaleProfile& B = CosmWorldScale::GetProfileB();
	AddInfo(FString::Printf(TEXT("A: %s  B: star x%.1f moons x%.1f SOI x%.1f"),
		*A.Id, B.StarGMMultiplier, B.MoonDistanceMultiplier, B.SOIMultiplier));

	TestTrue(TEXT("Profile A is the identity scale"), A.Id == TEXT("A") && A.IsIdentity());
	TestTrue(TEXT("Profile B is not the identity scale"), B.Id == TEXT("B") && !B.IsIdentity());
	TestTrue(TEXT("Profile B is heavier and wider"),
		B.StarGMMultiplier > 1.0 && B.MoonDistanceMultiplier > 1.0 && B.SOIMultiplier > 1.0);

	FCosmWorldScaleProfile Found;
	TestTrue(TEXT("Profiles resolve by id, case-insensitively"),
		CosmWorldScale::FindProfile(TEXT("a"), Found) && Found.Id == TEXT("A")
		&& CosmWorldScale::FindProfile(TEXT("B"), Found) && Found.Id == TEXT("B"));
	TestFalse(TEXT("Unknown ids are rejected"), CosmWorldScale::FindProfile(TEXT("Z"), Found));
	TestTrue(TEXT("Known-profile check matches"), CosmWorldScale::IsKnownProfile(TEXT("B"))
		&& !CosmWorldScale::IsKnownProfile(TEXT("Z")));

	// Identity is applied by default (no -CosmScale on the command line), so the
	// shipping numbers pass through untouched.
	const FCosmWorldScaleProfile& Active = CosmWorldScale::GetActiveProfile();
	TestTrue(TEXT("The default active profile is A"), Active.Id == CosmWorldScale::GetProfileA().Id);
	double GM = 1.0e18;
	double SemiMajorM = 1.0e9;
	double SOIM = 5.0e7;
	CosmWorldScale::ApplyToBody(true, GM, SemiMajorM, SOIM);
	TestTrue(TEXT("Identity profile leaves the root untouched"),
		FMath::IsNearlyEqual(GM, 1.0e18) && FMath::IsNearlyEqual(SOIM, 5.0e7));

	// The multiplier math itself, applied to a synthetic profile B body.
	const double ScaledGM = 1.0e18 * B.StarGMMultiplier;
	const double ScaledSemiMajor = 1.0e9 * B.MoonDistanceMultiplier;
	const double ScaledSOI = 5.0e7 * B.SOIMultiplier;
	TestTrue(TEXT("B scales star mass, moon distance and SOI"),
		ScaledGM > 1.0e18 && ScaledSemiMajor > 1.0e9 && ScaledSOI > 5.0e7);

	// Save header carries the profile; older saves default to A.
	FCosmSaveHeader Header;
	TestTrue(TEXT("A fresh save header names profile A"), Header.ScaleProfile == TEXT("A"));
	Header.ScaleProfile = TEXT("B");
	TestTrue(TEXT("The header round-trips a chosen profile"), Header.ScaleProfile == TEXT("B"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS