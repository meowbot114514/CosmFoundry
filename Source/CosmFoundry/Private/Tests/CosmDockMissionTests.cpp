#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "CosmFlightControlSubsystem.h"
#include "CosmMonitorSubsystem.h"
#include "CosmInterbodyFlight.h"
#include "CosmSaveSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselTypes.h"
#include "Misc/ScopeExit.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDockObjectiveRules, "CosmFoundry.Monitor.DockingRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmDockObjectiveRules::RunTest(const FString&)
{
	using namespace CosmObjectives;
	FRuntime Runtime;
	FString Error;
	if (!TestTrue(TEXT("D01 catalog"), Runtime.Load(Examples(), Error))) { return false; }
	const int32 Index = Runtime.Tasks.IndexOfByPredicate([](const FTask& T) { return T.Id == TEXT("d01"); });
	if (!TestTrue(TEXT("D01 registered"), Index != INDEX_NONE)) { return false; }
	const FGuid Host = FGuid::NewGuid(), Guest = FGuid::NewGuid();
	TestFalse(TEXT("Missing pair"), Runtime.Start(Index, 0.0));
	TestFalse(TEXT("Self docking"), Runtime.Start(Index, 0.0, Host, Host));
	if (!TestTrue(TEXT("Track a pair"), Runtime.Start(Index, 0.0, Host, Guest))) { return false; }
	auto& Task = Runtime.Tasks[Index];
	TMap<FString,double> Unrelated;
	Unrelated.Add(TEXT("docked"), 1.0);
	Unrelated.Add(TEXT("target_distance_m"), 20.0);
	Runtime.Tick(0.1, Unrelated);
	TestEqual(TEXT("The active pawn cannot impersonate the mission pair"), Task.Index, 0);
	Task.PairMetrics = Unrelated;
	Task.PairMetrics.Add(TEXT("target_distance_m"), 84.6);
	Task.PairMetrics.Add(TEXT("port_distance_m"), 20.0);
	Task.PairMetrics.Add(TEXT("closing_speed_mps"), 0.0);
	Runtime.Tick(1.0, {});
	Runtime.Tick(2.0, {});
	Task.PairMetrics.Add(TEXT("docked"), 0.0);
	Runtime.Tick(3.0, Unrelated);
	TestTrue(TEXT("Unrelated dock cannot begin the hold"), Task.Index == 2 && Task.HeldSince < 0.0);
	Task.PairMetrics.Add(TEXT("docked"), 1.0);
	Runtime.Tick(4.0, {});
	auto Records = Runtime.Snapshot(14.0);
	Runtime.Resume(Records, 100.0);
	TestTrue(TEXT("Reload binds the same IDs"), Task.DockHostId == Host && Task.DockGuestId == Guest);
	Task.PairMetrics.Add(TEXT("docked"), 1.0);
	Runtime.Tick(119.9, {});
	TestEqual(TEXT("No premature hold credit"), Task.Index, 2);
	Runtime.Tick(120.0, {});
	TestEqual(TEXT("Resume remaining 20 seconds"), Task.Index, 3);
	Records[0].DockGuestId = Host;
	Runtime.Resume(Records, 121.0);
	TestTrue(TEXT("Corrupt binding reset"), Task.Status == EStatus::Ready);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmOrbitalDockMission, "CosmFoundry.Flight.VesselApproach.D01", GameplayFlags)
bool FCosmOrbitalDockMission::RunTest(const FString&)
{
	using namespace CosmObjectives;
	auto* Scenario = new FGameplayScenario(*this);
	auto Id = MakeShared<FGuid>();
	auto Index = MakeShared<int32>(INDEX_NONE);
	Scenario->AddStep(TEXT("assemble the stock D01 once for two orbital fixtures"), [this](ACosmPlayerController& PC)
	{
		auto* Vab = PC.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("Enter VAB"), Vab->EnterVab(&PC))
			|| !TestTrue(TEXT("Load D01"), Vab->LoadCatalogCraft(TEXT("cosmfoundry.base:d01_dock")))) { return true; }
		Vab->StartLaunch();
		return true;
	});
	Scenario->AddStep(TEXT("bind the target and fly a port approach"), [this, Id, Index](ACosmPlayerController& PC)
	{
		auto& Ship = *CastChecked<AVessel>(PC.GetPawn());
		UWorld& World = *PC.GetWorld();
		auto* Monitor = World.GetSubsystem<UCosmMonitorSubsystem>();
		*Index = Monitor->Runtime.Tasks.IndexOfByPredicate([](const FTask& T) { return T.Id == TEXT("d01"); });
		if (!TestTrue(TEXT("D01 available"), *Index != INDEX_NONE)) { return true; }
		auto* Guest = World.SpawnActor<AVessel>();
		FCosmBodyInfo Body;
		if (!TestNotNull(TEXT("Target"), Guest) || !GetHomeBody(*this, World, Body)) { return true; }
		// D01DockCraft covers the ascent. Start this test with two flight
		// copies of its retained stage, each still using the original root.
		auto* Craft = NewObject<UVesselDefinition>(Guest);
		Craft->Parts = Ship.GetVesselDefinition()->Parts;
		Guest->ApplyCraftDefinition(Craft);
		Ship.RestoreStageFuelState(1, {0.0, 5000.0});
		Guest->RestoreStageFuelState(1, {0.0, 5000.0});
		TArray<FCosmDockingPort> Ports;
		Ship.GetDockingPorts(Ports);
		if (!TestEqual(TEXT("One exposed D01 port"), Ports.Num(), 1)) { return true; }
		const double Z = Ports[0].PositionLocalM.Z;
		TestTrue(TEXT("The roots remain over 50 m apart at capture"), 2.0 * Z > 50.0);
		const FVector P(Body.SurfaceRadiusM + 220000.0, 0.0, 0.0);
		const FVector V(0.0, FMath::Sqrt(Body.GM / P.X), 0.0);
		Ship.SetBodyRelativeState(Body.Handle, P - FVector::UpVector * (2.0 * Z + 75.0), V);
		Ship.AlignToLaunchPad(FVector::UpVector, FVector::ForwardVector);
		Ship.SetRcsEnabled(true);
		Guest->ForceRailsStateAround(Body.Handle, Body.UniPosM + P, V);
		Guest->SetActorRotation(FQuat(FVector::ForwardVector, UE_DOUBLE_PI));
		*Id = Guest->GetPersistentId();
		PC.SetNavigationVesselTarget(Guest);
		Monitor->Run(*Index);
		if (!TestTrue(*Monitor->Message, Monitor->Runtime.Tasks[*Index].Status == EStatus::Running)) { return true; }
		FString Error;
		if (!World.GetSubsystem<UCosmFlightControlSubsystem>()->StartRendezvous(Ship, Guest, true, Error)) { AddError(Error); }
		return true;
	});
	Scenario->AddStep(TEXT("save during the continuous hold"), [this, Id, Index](ACosmPlayerController& PC)
	{
		auto* Monitor = PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
		const auto& T = Monitor->Runtime.Tasks[*Index];
		if (T.Status == EStatus::Failed) { AddError(T.Reason); return true; }
		const auto& Approach = PC.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(CastChecked<AVessel>(PC.GetPawn())).Rendezvous;
		if (Approach && Approach->Phase == ECosmRendezvousPhase::Failed) { AddError(Approach->Status); return true; }
		const auto& Metrics = T.PairMetrics;
		const auto* Pilot = CastChecked<AVessel>(PC.GetPawn());
		const double Age = Pilot->GetStateUniverseTimeSec() - T.Since;
		if (Age > 400.0)
		{
			UE_LOG(LogTemp, Display, TEXT("D01 phase=%d step=%d age=%.2f range=%.3f gap=%.3f align=%.3f speed=%.3f portSpeed=%.3f omega=%s rcs=%s"),
				Approach ? int32(Approach->Phase) : -1, T.Index, Age, Metrics.FindRef(TEXT("target_distance_m")),
				Metrics.FindRef(TEXT("port_distance_m")), Metrics.FindRef(TEXT("port_alignment_deg")),
				Metrics.FindRef(TEXT("relative_speed_mps")), Metrics.FindRef(TEXT("closing_speed_mps")),
				*Pilot->GetAngularVelocityLocalRad().ToString(), *Pilot->GetLastRcsOutput().ForceLocalN.ToString());
		}
		if (Age > 400.0) { AddError(TEXT("D01 did not converge within 400 simulated seconds")); return true; }
		if (T.Index != 2 || T.HeldSince < 0.0 || T.Progress < 0.45) { return false; }
		TestTrue(TEXT("Correct connection before save"), T.DockGuestId == *Id && T.DockCaptureId.IsValid());
		auto* Host = CastChecked<AVessel>(PC.GetPawn());
		auto* Carrier = Host->GetDockGuest(T.DockHostPort);
		if (!TestNotNull(TEXT("Carrier"), Carrier)) { return true; }
		const FVector EmptyCenter = Host->GetCenterOfMassLocalM();
		FCosmInterbodyLoad Load;
		Load.FlightId = FGuid::NewGuid();
		Load.From = {10, 2};
		Load.FromBody = TEXT("Foundry-1");
		Load.ToBody = TEXT("Dustmoon");
		Load.Design = TEXT("D01");
		Load.Cargo.Add(TEXT("Metal"), 2.);
		Load.PayloadKg = UCosmInterbodySubsystem::MassKg(Load);
		CosmInterbodyFlight::Record(*Carrier, Load);
		const FVector LoadedCenter = Host->GetCenterOfMassLocalM();
		TestFalse(TEXT("Guest cargo moves host COM"), EmptyCenter.Equals(LoadedCenter, 1.e-5));
		// Sandbox slots intentionally reject career manifests. Keep the transport
		// snapshot separate and restore it onto the reloaded pair.
		auto* Lines = PC.GetWorld()->GetSubsystem<UCosmInterbodySubsystem>();
		const auto Snapshot = Lines->GetState();
		const int32 PortIndex = T.DockHostPort;
		CosmInterbodyFlight::Abandon(*Carrier);
		TestTrue(TEXT("Unloading restores original COM"), EmptyCenter.Equals(Host->GetCenterOfMassLocalM(), 1.e-5));
		const FString Slot = TEXT("qa-d01-") + FGuid::NewGuid().ToString();
		auto* Saves = PC.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!Saves->SaveSlot(Slot, Error) || !Saves->LoadSlot(Slot, Error)) { AddError(Error); return true; }
		auto* RestoredCarrier = CastChecked<AVessel>(PC.GetPawn())->GetDockGuest(PortIndex);
		if (!TestNotNull(TEXT("Restored carrier"), RestoredCarrier)) { return true; }
		CosmInterbodyFlight::RestorePayload(*RestoredCarrier, 0, &Snapshot);
		if (!Lines->Restore(Snapshot, Error)) { AddError(Error); return true; }
		TestTrue(TEXT("Loaded host COM survives restore"), LoadedCenter.Equals(
			CastChecked<AVessel>(PC.GetPawn())->GetCenterOfMassLocalM(), 1.e-5));
		return true;
	});
	Scenario->AddStep(TEXT("transfer only the net amount across this interface"), [this, Id, Index](ACosmPlayerController& PC)
	{
		const auto& T = PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>()->Runtime.Tasks[*Index];
		if (T.Status != EStatus::Running) { AddError(T.Detail()); return true; }
		if (T.Index < 3) { return false; }
		auto& Host = *CastChecked<AVessel>(PC.GetPawn());
		auto* Guest = Host.GetDockGuest(T.DockHostPort);
		if (!TestTrue(TEXT("Correct restored link"), Guest && Guest->GetPersistentId() == *Id)) { return true; }
		TestEqual(TEXT("Supply"), Guest->TransferFuelTo(Host, 1, 1, 80.0), 80.0, 0.001);
		TestEqual(TEXT("Return"), Host.TransferFuelTo(*Guest, 1, 1, 25.0), 25.0, 0.001);
		const auto* Load = PC.GetWorld()->GetSubsystem<UCosmInterbodySubsystem>()->FindFlight(*Id);
		if (TestNotNull(TEXT("Restored manifest"), Load))
		{
			TestEqual(TEXT("Transferred out"), Load->ExportedKg, 80.);
			TestEqual(TEXT("Transferred in"), Load->ImportedKg, 25.);
		}
		return true;
	});
	Scenario->AddStep(TEXT("reject repeated transfers of the same fuel"), [this, Index](ACosmPlayerController& PC)
	{
		const auto& T = PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>()->Runtime.Tasks[*Index];
		const double Net = T.PairMetrics.FindRef(TEXT("transferred_fuel_kg"));
		if (Net <= 0.0) { return false; }
		TestEqual(TEXT("Net delivery, not total traffic"), Net, 55.0, 0.001);
		TestEqual(TEXT("No early release credit"), T.Index, 3);
		auto& Host = *CastChecked<AVessel>(PC.GetPawn());
		auto* Guest = Host.GetDockGuest(T.DockHostPort);
		if (TestNotNull(TEXT("Guest remains docked"), Guest))
		{
			TestEqual(TEXT("Finish delivery"), Guest->TransferFuelTo(Host, 1, 1, 45.0), 45.0, 0.001);
		}
		return true;
	});
	Scenario->AddStep(TEXT("release the qualified pair"), [this, Index](ACosmPlayerController& PC)
	{
		const auto& T = PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>()->Runtime.Tasks[*Index];
		if (T.Index < 4) { return false; }
		TestTrue(TEXT("Actual undock"), CastChecked<AVessel>(PC.GetPawn())->Undock());
		return true;
	});
	Scenario->AddStep(TEXT("coast clear under the release impulse"), [this, Index](ACosmPlayerController& PC)
	{
		const auto& T = PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>()->Runtime.Tasks[*Index];
		if (T.Status == EStatus::Running) { return false; }
		TestTrue(*T.Detail(), T.Status == EStatus::Complete && T.PairMetrics.FindRef(TEXT("undocked_distance_m")) >= 20.0);
		return true;
	});
	AddCommand(Scenario);
	return true;
}
#endif
