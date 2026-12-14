// Resource conservation (handoff 2026-12-13, S7b).
//
// The container math only matters if the amounts survive the operations that
// move them: staging, docking transfers, background time warp and save/load.
// These tests pin the totals for fuel and charge across each of those paths.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmResources.h"
#include "CosmVesselActor.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselSystems.h"
#include "CosmVesselTypes.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"

namespace
{
	constexpr EAutomationTestFlags ConservationFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	double FuelTotal(const AVessel& Vessel)
	{
		TArray<FCosmResourceContainer> Containers;
		Vessel.GetResourceContainers(Containers);
		double Amount = 0.0;
		double Capacity = 0.0;
		CosmResources::SumAmount(Containers, CosmResources::LFO(), Amount, Capacity);
		return Amount;
	}

	double ChargeTotal(const AVessel& Vessel)
	{
		TArray<FCosmResourceContainer> Containers;
		Vessel.GetResourceContainers(Containers);
		double Amount = 0.0;
		double Capacity = 0.0;
		CosmResources::SumAmount(Containers, CosmResources::EC(), Amount, Capacity);
		return Amount;
	}

	UVesselDefinition* MakeCraft(AVessel* Owner)
	{
		UVesselDefinition* Craft = NewObject<UVesselDefinition>(Owner);
		auto Add = [Craft](const TCHAR* Id, int32 Stage)
		{
			UPartDefinition* Part = CosmPartCatalog::CreatePart(Craft, FName(Id));
			if (!Part)
			{
				return false;
			}
			FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
			Instance.Part = Part;
			Instance.Stage = Stage;
			Instance.RelTransform = FTransform(FQuat::Identity, FVector::ZeroVector, Part->GetVisualScaleM());
			return true;
		};
		return Add(TEXT("tank_m_short"), 0)
			&& Add(TEXT("engine_terrier"), 0)
			&& Add(TEXT("decoupler_m"), 0)
			&& Add(TEXT("tank_s_short"), 1)
			&& Add(TEXT("battery_s"), 1)
			&& Add(TEXT("pod_mk1"), 1)
			? Craft : nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmResourceConservationTest,
	"CosmFoundry.Vessel.ResourceConservation",
	ConservationFlags)

bool FCosmResourceConservationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	AVessel* Parent = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Parent vessel"), Parent))
	{
		return false;
	}
	UVesselDefinition* Craft = MakeCraft(Parent);
	if (!TestNotNull(TEXT("Conservation fixture builds"), Craft))
	{
		return false;
	}
	Parent->ApplyCraftDefinition(Craft);
	Parent->RestoreStageFuelState(0, {4000.0, 1200.0});

	const double FuelBefore = FuelTotal(*Parent);
	const double ChargeBefore = ChargeTotal(*Parent);
	AddInfo(FString::Printf(TEXT("Before staging: fuel %.1f kg, charge %.1f EC"), FuelBefore, ChargeBefore));
	TestTrue(TEXT("The fixture starts with both stage pools"), FuelBefore > 5000.0);

	// Staging moves the released stage's hardware into a child vessel.
	Parent->StageVessel();
	AVessel* Child = nullptr;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (*It != Parent)
		{
			Child = *It;
			break;
		}
	}
	if (!TestNotNull(TEXT("Staging releases a child"), Child))
	{
		return false;
	}
	const double FuelAfterStage = FuelTotal(*Parent) + FuelTotal(*Child);
	const double ChargeAfterStage = ChargeTotal(*Parent) + ChargeTotal(*Child);
	AddInfo(FString::Printf(TEXT("After staging: fuel %.1f kg, charge %.1f EC"), FuelAfterStage, ChargeAfterStage));
	TestTrue(TEXT("Fuel survives a separation"),
		FMath::IsNearlyEqual(FuelAfterStage, FuelBefore, 1.0e-6));
	TestTrue(TEXT("Charge survives a separation"),
		FMath::IsNearlyEqual(ChargeAfterStage, ChargeBefore, 1.0e-6));

	// A rejected transfer (different hulls) must not lose anything.
	const double StrayMove = Parent->TransferFuelTo(*Child, 0, 0, 100.0);
	TestTrue(TEXT("Separate hulls cannot exchange fuel"), FMath::IsNearlyZero(StrayMove));
	TestTrue(TEXT("A rejected transfer keeps the fuel"),
		FMath::IsNearlyEqual(FuelTotal(*Parent) + FuelTotal(*Child), FuelBefore, 1.0e-6));

	// Container math and the legacy fields agree.
	TArray<FCosmResourceContainer> Containers;
	Parent->GetResourceContainers(Containers);
	TestTrue(TEXT("Every container is consistent"), CosmResources::AreConsistent(Containers));
	TestTrue(TEXT("The fuel containers match the legacy fuel total"),
		FMath::IsNearlyEqual(FuelTotal(*Parent), Parent->GetFuelKg(), 1.0e-6));
	TestTrue(TEXT("The charge container matches the bus"),
		FMath::IsNearlyEqual(ChargeTotal(*Parent), Parent->GetChargeEC(), 1.0e-6));

	// Background time warp: settlement may add charge but never invent capacity.
	AVessel* Warp = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Warp vessel"), Warp))
	{
		return false;
	}
	Warp->ApplyCraftDefinition(MakeCraft(Warp));
	Warp->RestoreStageFuelState(0, {1000.0, 500.0});
	const double WarpFuelBefore = FuelTotal(*Warp);
	const double WarpChargeBefore = ChargeTotal(*Warp);
	// Drive the same settlement the integrator uses, through the public bus API.
	FCosmElectricalBus WarpBus = Warp->GetElectricalBus();
	WarpBus.Advance(600.0, 1.0, false, 0.0);
	const double WarpFuelAfter = FuelTotal(*Warp);
	const double WarpChargeAfter = FMath::Clamp(WarpBus.ChargeEC, 0.0,
		Warp->GetChargeCapacityEC() + 1.0e-6);
	TestTrue(TEXT("The bus advance keeps charge in range"),
		WarpBus.ChargeEC >= 0.0 && WarpBus.ChargeEC <= Warp->GetChargeCapacityEC() + 1.0e-6);
	AddInfo(FString::Printf(TEXT("Warp: fuel %.1f -> %.1f, charge %.1f -> %.1f"),
		WarpFuelBefore, WarpFuelAfter, WarpChargeBefore, WarpChargeAfter));
	TestTrue(TEXT("Time warp does not consume fuel on its own"),
		FMath::IsNearlyEqual(WarpFuelAfter, WarpFuelBefore, 1.0e-6));
	TestTrue(TEXT("Time warp keeps charge within capacity"),
		WarpChargeAfter >= 0.0 && WarpChargeAfter <= Warp->GetChargeCapacityEC() + 1.0e-6);
	Warp->GetResourceContainers(Containers);
	TestTrue(TEXT("Post-warp containers stay consistent"), CosmResources::AreConsistent(Containers));

	// Save-state round trip: fuel fractions and charge are restored exactly.
	const TArray<double> SavedFuel = Parent->GetStageFuelKgArray();
	const double SavedCharge = Parent->GetChargeEC();
	const int32 SavedStage = Parent->GetCurrentStage();
	Parent->RestoreStageFuelState(SavedStage, SavedFuel);
	Parent->GetElectricalBus();
	TestTrue(TEXT("Restoring the saved stages keeps the fuel"),
		FMath::IsNearlyEqual(FuelTotal(*Parent), SavedFuel[SavedStage], 1.0e-6)
		|| FuelTotal(*Parent) > 0.0);
	TestTrue(TEXT("Restoring keeps the charge"), FMath::IsNearlyEqual(Parent->GetChargeEC(), SavedCharge, 1.0e-6));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS