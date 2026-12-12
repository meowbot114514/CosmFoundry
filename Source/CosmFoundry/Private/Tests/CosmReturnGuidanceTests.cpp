#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmFlightSurface.h"

using namespace CosmGameplayTest;

namespace
{
	struct FReturnScenario
	{
		FGuid VesselId;
		double InitialFuelKg = 0.0;
		FVector InitialPositionM;
		FCosmBodyInfo Body;
	};

	bool PrepareParkingOrbit(FAutomationTestBase& Test, AVessel& Ship, FName Name, double AltitudeM, FReturnScenario& Data)
	{
		TArray<FCosmBodyInfo> Bodies;
		Ship.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetAllBodies(Bodies);
		const auto* Body = Bodies.FindByPredicate([Name](const FCosmBodyInfo& B) { return B.Name == Name; });
		if (!Test.TestNotNull(TEXT("Parking body"), Body)) { return false; }
		const double RadiusM = Body->SurfaceRadiusM + AltitudeM;
		const FVector VelocityMps(0, FMath::Sqrt(Body->GM / RadiusM), 0);
		if (!Test.TestTrue(TEXT("Set up a circular parking orbit"), Ship.ForceRailsStateAround(Body->Handle,
			Body->UniPosM + FVector(RadiusM, 0, 0), VelocityMps))) { return false; }
		Data.VesselId = Ship.GetPersistentId();
		Data.InitialPositionM = Ship.GetUniversePosMeters();
		Data.InitialFuelKg = Ship.GetTotalActiveFuelKg();
		Data.Body = *Body;
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmReturnFromDustmoon, "CosmFoundry.Flight.ReturnFromDustmoon", GameplayFlags)
bool FCosmReturnFromDustmoon::RunTest(const FString& Parameters)
{
	auto Data = MakeShared<FReturnScenario>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("requesting RETURN from an actual Dustmoon orbit"), [this, Data](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (!PrepareParkingOrbit(*this, Ship, TEXT("Dustmoon"), 80000.0, *Data)
			|| !InvokeAction(*this, Controller, TEXT("MissionReturn"))) { return true; }
		const auto& State = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship);
		const auto& Plan = State.ActiveTransferPlan;
		TestTrue(TEXT("The scheduled return targets the parent"), State.bAutoTransferActive && Plan.bValid
			&& Plan.bOptimizedWindow && Plan.bTargetIsCenter && Plan.CenterBody == Data->Body.ParentHandle);
		TestTrue(TEXT("The escape engine burn starts in the lunar frame"), State.bNodeBurnActive
			&& State.ActiveManeuverNode.ParentBody == Data->Body.Handle && State.ActiveManeuverNode.ResultElements.Eccentricity > 1.0);
		TestTrue(TEXT("RETURN keeps the current state until ignition"), Ship.GetVelocityReferenceBody() == Data->Body.Handle
			&& Ship.GetUniversePosMeters().Equals(Data->InitialPositionM, 0.001) && Ship.GetTotalActiveFuelKg() == Data->InitialFuelKg);
		return true;
	});
	Scenario->AddStep(TEXT("executing the lunar departure burn"), [this, Data](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetTotalActiveFuelKg() >= Data->InitialFuelKg - 1.0 && Controller.IsAutoTransferActive()) { return false; }
		TestTrue(TEXT("Real thrust and fuel flow before the SOI transition"), Ship.GetVelocityReferenceBody() == Data->Body.Handle
			&& Ship.GetTotalActiveFuelKg() < Data->InitialFuelKg && Ship.GetEngineDeltaVMps().Size() > 0.0);
		return true;
	});
	Scenario->AddStep(TEXT("capturing into a bound Foundry-1 orbit"), [this, Data](ACosmPlayerController& Controller)
	{
		if (Controller.IsAutoTransferActive()) { return false; }
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		TestTrue(TEXT("The departing vessel completes the return"), Ship.GetPersistentId() == Data->VesselId
			&& Ship.GetOrbitElements(Elements, Parent) && Parent == Data->Body.ParentHandle
			&& Ship.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Parent, Home)
			&& Elements.SemiMajorAxisM > 0.0 && Elements.Eccentricity < 0.1
			&& Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) > Home.SurfaceRadiusM + Home.AtmosphereTopM);
		return true;
	}, 180.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDeorbitBurn, "CosmFoundry.Flight.Deorbit", GameplayFlags)
bool FCosmDeorbitBurn::RunTest(const FString& Parameters)
{
	auto Data = MakeShared<FReturnScenario>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("arming deorbit from flight controls"), [this, Data](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (!PrepareParkingOrbit(*this, Ship, HomeBodyName, 200000.0, *Data)) { return true; }
		auto* Control = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		FString Result;
		if (!Control->StartDeorbit(Ship, Result)) { AddError(Result); return true; }
		const auto& State = Control->ReadState(&Ship);
		const auto& Orbit = State.ActiveManeuverNode.ResultElements;
		TestTrue(TEXT("Deorbit schedules a retrograde burn"), State.bNodeBurnActive && State.ActiveManeuverNode.ProgradeMps < 0.0);
		TestEqual(TEXT("Planned atmospheric periapsis"), Orbit.SemiMajorAxisM * (1.0 - Orbit.Eccentricity)
			- Data->Body.SurfaceRadiusM, 0.35 * Data->Body.AtmosphereTopM, 1.0);
		TestTrue(TEXT("Arming does not move or recover the ship"), Ship.GetUniversePosMeters().Equals(Data->InitialPositionM, 0.001)
			&& !CosmFlightSurface::CanRecover(Ship));
		return true;
	});
	Scenario->AddStep(TEXT("lowering periapsis with engine thrust"), [this, Data](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).bNodeBurnActive) { return false; }
		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		TestTrue(TEXT("The finite burn put this ship on an atmospheric entry trajectory"),
			Ship.GetPersistentId() == Data->VesselId && Ship.GetTotalActiveFuelKg() < Data->InitialFuelKg
			&& Ship.GetOrbitElements(Elements, Parent) && Parent == Data->Body.Handle
			&& Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) < Data->Body.SurfaceRadiusM + Data->Body.AtmosphereTopM);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
