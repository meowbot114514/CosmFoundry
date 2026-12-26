#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDockingGuardTest, "CosmFoundry.Flight.VesselApproach.DockingGuard", GameplayFlags)
bool FCosmDockingGuardTest::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("switching off RCS with matching ports already in reach"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto& World = *Ship.GetWorld();
		auto* Target = World.SpawnActor<AVessel>();
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("Target"), Target) || !GetHomeBody(*this, World, Home)) { return true; }
		for (AVessel* Hull : {&Ship, Target})
		{
			auto* Craft = CosmVesselAssembler::CreateSignalSatellite(Hull);
			auto& Mount = Craft->Parts.AddDefaulted_GetRef();
			Mount.Part = CosmPartCatalog::CreatePart(Craft, TEXT("docking_s"));
			Mount.RelTransform = FTransform(FQuat::Identity, FVector(0.0, 0.0, 140.0), Mount.Part->GetVisualScaleM());
			Hull->ApplyCraftDefinition(Craft);
		}
		TArray<FCosmDockingPort> Ports;
		Ship.GetDockingPorts(Ports);
		if (!TestEqual(TEXT("One exposed port"), Ports.Num(), 1)) { return true; }
		const FVector P(Home.SurfaceRadiusM + 220000.0, 0.0, 0.0);
		const FVector V(0.0, FMath::Sqrt(Home.GM / P.X), 0.0);
		Ship.SetActorRotation(FQuat::Identity);
		Ship.SetBodyRelativeState(Home.Handle, P - 2.0 * Ports[0].PositionLocalM, V);
		Ship.SetRcsEnabled(true);
		if (!TestTrue(TEXT("Passive orbit"), Target->ForceRailsStateAround(Home.Handle, Home.UniPosM + P, V))) { return true; }
		Target->SetActorRotation(FQuat(FVector::ForwardVector, UE_DOUBLE_PI));
		auto* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
		FString Error;
		if (!TestTrue(TEXT("Start final approach"), Flight->StartRendezvous(Ship, Target, true, Error)))
		{
			AddError(Error);
			return true;
		}
		// The ordinary approach and save/load stages are covered by VesselApproach.Docking.
		Flight->EditState(&Ship).Rendezvous->Phase = ECosmRendezvousPhase::Closing;
		Ship.SetRcsEnabled(false);
		return true;
	});
	Scenario->AddStep(TEXT("restarting with a misaligned port"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto* Flight = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		auto& Task = Flight->EditState(&Ship).Rendezvous;
		if (!Task || Task->IsRunning()) { return false; }
		TestTrue(TEXT("Pilot cutoff prevents a same-frame latch"), !Ship.IsDocked()
			&& Task->Phase == ECosmRendezvousPhase::Failed && Task->Status.Contains(TEXT("RCS switched off")));
		auto* Target = Task->Target.Get();
		if (!TestNotNull(TEXT("Target still free"), Target)) { return true; }
		// 6.5 degrees is inside the closing corridor but outside latch tolerance.
		Target->SetActorRotation(FQuat(FVector::ForwardVector, UE_DOUBLE_PI + FMath::DegreesToRadians(6.5)));
		Ship.SetRcsEnabled(true);
		FString Error;
		if (!TestTrue(TEXT("Start retry"), Flight->StartRendezvous(Ship, Target, true, Error)))
		{
			AddError(Error);
			return true;
		}
		Task->Phase = ECosmRendezvousPhase::Closing;
		return true;
	});
	Scenario->AddStep(TEXT("allowing a transient alignment rejection"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto& Task = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->EditState(&Ship).Rendezvous;
		if (!Task || !Task->IsRunning()) { AddError(TEXT("First rejection must not end the approach")); return true; }
		if (!Task->FirstLatchRejectionSec) { return false; }
		// Exercise the deadline without advancing the universe or fighting SAS.
		Task->FirstLatchRejectionSec = Ship.GetStateUniverseTimeSec() - 3.0;
		TestTrue(TEXT("Arm a pulse before abort"), Ship.RequestRcsPulse(FVector::UpVector, 0.18, true));
		return true;
	});
	Scenario->AddStep(TEXT("stopping after a persistent refusal"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const auto& Task = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).Rendezvous;
		if (!Task || Task->IsRunning()) { return false; }
		TestTrue(TEXT("The latch error reaches the pilot"), Task->Phase == ECosmRendezvousPhase::Failed
			&& Task->Status.Contains(TEXT("latch timed out")) && Task->Status.Contains(TEXT("aligned")));
		TestTrue(TEXT("Abort releases controls without connecting"), !Ship.IsDocked() && Ship.GetThrottle() == 0.0
			&& Ship.GetRcsRemainingSec() == 0.0 && Ship.GetAutomationCommand().GuidanceDirection.IsNearlyZero());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
