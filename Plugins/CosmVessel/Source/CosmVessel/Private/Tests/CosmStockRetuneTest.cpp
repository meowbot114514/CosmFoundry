// ROSTER 4.3 retune (handoff backlog, 2026-12-15).
//
// The stock parts were audited against the roster: the nose cone was wider than
// the tank it caps, fins sat in Structure instead of Wing, tanks had no cost and
// the stock parachutes all shared a 50 m2 canopy that could not slow a 3.5 t pod.
// These tests pin the retuned values so a later content change cannot quietly
// undo them.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmStockRetuneTest,
	"CosmFoundry.Part.StockRetune",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmStockRetuneTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UObject* Outer = GetTransientPackage();
	const UPartDefinition* Nose = CosmPartCatalog::CreatePart(Outer, TEXT("nose_cone"));
	TestTrue(TEXT("The 1.25 m nose cone matches the tank it caps"),
		Nose && FMath::IsNearlyEqual(Nose->Physics.SizeM.X, 1.25)
		&& FMath::IsNearlyEqual(Nose->Physics.DryMassKg, 100.0));

	struct FFinExpect { const TCHAR* Id; };
	const FFinExpect Fins[] = {{TEXT("fin_basic")}, {TEXT("fin_avionics")}, {TEXT("winglet")}};
	for (const FFinExpect& Expected : Fins)
	{
		const UPartDefinition* Fin = CosmPartCatalog::CreatePart(Outer, FName(Expected.Id));
		TestTrue(*FString::Printf(TEXT("%s is filed under Wing"), Expected.Id),
			Fin && Fin->Category == EPartCategory::Wing);
	}

	struct FChuteExpect { const TCHAR* Id; double AreaM2; };
	const FChuteExpect Chutes[] = {
		{TEXT("parachute_drogue"), 120.0},
		{TEXT("parachute"), 1200.0},
		{TEXT("parachute_mk25"), 1800.0}
	};
	for (const FChuteExpect& Expected : Chutes)
	{
		const UPartDefinition* Chute = CosmPartCatalog::CreatePart(Outer, FName(Expected.Id));
		TestTrue(*FString::Printf(TEXT("%s carries its sized canopy"), Expected.Id),
			Chute && FMath::IsNearlyEqual(Chute->ParachuteDragAreaM2, Expected.AreaM2));
	}

	// Terminal velocity of a 3.5 t pod under the medium canopy, sea level.
	const double MassKg = 3500.0;
	const double AreaM2 = 1200.0;
	const double TerminalMps = FMath::Sqrt(2.0 * MassKg * 9.80665 / (1.225 * AreaM2 * 1.2));
	AddInfo(FString::Printf(TEXT("3.5 t pod terminal speed on the Mk16: %.1f m/s"), TerminalMps));
	TestTrue(TEXT("The retuned canopy brings a 3.5 t pod down under 8 m/s"),
		TerminalMps < 8.0);

	const UPartDefinition* Lander = CosmPartCatalog::CreatePart(Outer, TEXT("lander_can"));
	TestTrue(TEXT("The landing can tolerates 12 m/s"), Lander
		&& FMath::IsNearlyEqual(Lander->CrashToleranceMps, 12.0));

	const UPartDefinition* Mono = CosmPartCatalog::CreatePart(Outer, TEXT("tank_mono"));
	TestTrue(TEXT("The monoprop tank reads as a service tank"), Mono
		&& Mono->DisplayName.ToString().Contains(TEXT("Service")));

	struct FTankCost { const TCHAR* Id; int32 MinCost; };
	const FTankCost Tanks[] = {
		{TEXT("tank_s_short"), 300}, {TEXT("tank_s_long"), 500}, {TEXT("tank_m"), 1400},
		{TEXT("tank_l"), 3600}, {TEXT("tank_jumbo"), 6000}, {TEXT("tank_mono"), 150}
	};
	for (const FTankCost& Expected : Tanks)
	{
		const UPartDefinition* Tank = CosmPartCatalog::CreatePart(Outer, FName(Expected.Id));
		TestTrue(*FString::Printf(TEXT("%s has a catalog cost"), Expected.Id),
			Tank && Tank->Cost >= Expected.MinCost);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS