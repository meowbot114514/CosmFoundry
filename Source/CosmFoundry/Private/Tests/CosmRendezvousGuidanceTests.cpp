#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmContentCatalog.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmSaveGame.h"
#include "CosmSaveSubsystem.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselSimulationSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeExit.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmModFlightHardware, "CosmFoundry.Mods.FlightHardware", GameplayFlags)
bool FCosmModFlightHardware::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("using a package-defined side port on a custom hull"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		UPartDefinition* Part = UCosmContentCatalog::Get(Controller)->ResolvePart(TEXT("example.flightpack:service_port"));
		if (!TestNotNull(TEXT("Fixture service port loaded from the package"), Part)) { return true; }
		auto* Craft = NewObject<UVesselDefinition>(&Ship);
		auto& Mount = Craft->Parts.AddDefaulted_GetRef();
		Mount.Part = Part;
		Mount.RelTransform = FTransform(FQuat(FVector::UpVector, UE_DOUBLE_HALF_PI), FVector(0, 200, 0), Part->Physics.SizeM);
		TArray<FCosmRcsJet> Jets;
		CosmRcs::BuildJets(*Craft, 0, Jets);
		FCosmDockingPort Port;
		if (!TestEqual(TEXT("Two individually defined RCS nozzles"), Jets.Num(), 2)
			|| !TestTrue(TEXT("Port belongs to the mounted part"), CosmDocking::ReadPort(Craft, 0, 0, Port))) { return true; }
		TestTrue(TEXT("Mount rotates the actual 350 N thrust axis"), Jets[0].ForceN.Equals(FVector(-350, 0, 0), 0.001));
		TestEqual(TEXT("Per-nozzle consumption uses the mod's specific impulse"), Jets[0].FuelKgPerSec, 350.0 / (190.0 * 9.80665), 1.e-8);
		TestTrue(TEXT("Side port pose composes with mounted rotation"), Port.Size == TEXT("service") && Port.NormalLocal.Equals(FVector::RightVector, 1.e-8)
			&& Port.PositionLocalM.Equals(FVector(0, 2.4, 0), 1.e-8));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

namespace
{
	void EquipServiceCraft(AVessel& Ship, FName PortSize, bool bEngine, bool bUnfueledRcs = false)
	{
		UVesselDefinition* Craft = CosmVesselAssembler::CreateSignalSatellite(&Ship);
		auto Add = [&](FName Id, const FVector& PositionM)
		{
			auto& Mount = Craft->Parts.AddDefaulted_GetRef();
			Mount.Part = CosmPartCatalog::CreatePart(Craft, Id);
			Mount.RelTransform = FTransform(FQuat::Identity, PositionM * 100.0, Mount.Part->Physics.SizeM);
		};
		Add(PortSize, FVector(0, 0, 1.4));
		if (bEngine) { Add(TEXT("tank_s_short"), FVector(0, 0, -1.2)); Add(TEXT("engine_spark"), FVector(0, 0, -2.0)); }
		if (bUnfueledRcs)
		{
			for (auto& Mount : Craft->Parts)
			{
				if (Mount.Part->RcsThrustN > 0.0) { Mount.Stage = 1; }
			}
		}
		Ship.ApplyCraftDefinition(Craft);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDockingFlight, "CosmFoundry.Flight.VesselApproach.Docking", GameplayFlags)
bool FCosmDockingFlight::RunTest(const FString& Parameters)
{
	auto OtherId = MakeShared<FGuid>();
	auto Mass = MakeShared<double>(0.0);
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("selecting the target vessel and starting a real port approach"), [this, OtherId, Mass](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		UWorld& World = *Ship.GetWorld();
		AVessel* Target = World.SpawnActor<AVessel>();
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("Second hull"), Target) || !GetHomeBody(*this, World, Home)) { return true; }
		EquipServiceCraft(Ship, TEXT("docking_s"), false);
		EquipServiceCraft(*Target, TEXT("docking_m"), false);
		const double R = Home.SurfaceRadiusM + 220000.0;
		const FVector P(R, 0, 0), V(0, FMath::Sqrt(Home.GM / R), 0);
		Ship.SetBodyRelativeState(Home.Handle, P + FVector(4.0, 0.0, -28.0), V);
		Ship.SetActorRotation(FQuat(FVector::RightVector, FMath::DegreesToRadians(12.0)));
		Target->ForceRailsStateAround(Home.Handle, Home.UniPosM + P, V);
		Target->SetActorRotation(FQuat(FVector::ForwardVector, UE_DOUBLE_PI));
		auto* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
		Controller.SetNavigationVesselTarget(Target);
		FString Error;
		TestFalse(TEXT("Different port sizes cannot mate"), Flight->StartRendezvous(Ship, Controller.GetNavigationVesselTarget(), true, Error));
		EquipServiceCraft(*Target, TEXT("docking_s"), false);
		*OtherId = Target->GetPersistentId();
		*Mass = Ship.GetWetMassKg() + Target->GetWetMassKg();
		TestFalse(TEXT("Ports out of range cannot latch"), Ship.TryDock(*Target, Ship.GetVesselDefinition()->Parts.Num() - 1, Target->GetVesselDefinition()->Parts.Num() - 1, Error));
		if (!TestTrue(TEXT("Acquire selected same-size port"), Flight->StartRendezvous(Ship, Controller.GetNavigationVesselTarget(), true, Error))) { AddError(Error); }
		return true;
	});
	Scenario->AddStep(TEXT("restoring an active dual-vessel approach"), [this, OtherId](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetLastRcsOutput().ForceLocalN.IsNearlyZero()) { return false; }
		const FString Slot = TEXT("qa-dock-approach-") + FGuid::NewGuid().ToString();
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!TestTrue(TEXT("Save active approach"), Saves->SaveSlot(Slot, Error))
			|| !TestTrue(TEXT("Load active approach"), Saves->LoadSlot(Slot, Error))) { AddError(Error); return true; }
		const auto& Task = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(CastChecked<AVessel>(Controller.GetPawn())).Rendezvous;
		TestTrue(TEXT("Target remapped by persistent ship GUID"), Task && Task->Target.IsValid() && Task->Target->GetPersistentId() == *OtherId);
		return true;
	});
	Scenario->AddStep(TEXT("latching the ports, restoring their connection and undocking"), [this, Mass](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const auto& Task = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).Rendezvous;
		if (!Task || Task->IsRunning()) { return false; }
		if (!TestTrue(FString::Printf(TEXT("Actual ports latched (%s)"), *Task->Status), Task->Phase == ECosmRendezvousPhase::Complete && Ship.IsDocked())) { return true; }
		TestTrue(TEXT("Combined wet mass accounts for both hulls and expended RCS"), Ship.GetWetMassKg() <= *Mass && Ship.GetWetMassKg() > *Mass - 25.0);
		const FString Slot = TEXT("qa-coupled-") + FGuid::NewGuid().ToString();
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		AVessel* DockedGuest = Task->Target.Get();
		if (!TestNotNull(TEXT("Docked guest before saving"), DockedGuest)) { return true; }
		auto* Origin = Ship.GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
		const FCosmDockingJoint Joint = Ship.GetDockingJoint().GetValue();
		auto BoardFreeGuest = [&]()
		{
			if (!TestTrue(TEXT("Release the guest to board it before opening a view"), Ship.Undock(false))) { return false; }
			Controller.CosmNextVessel();
			return TestTrue(TEXT("The player starts in the free guest vessel"), Controller.GetPawn() == DockedGuest);
		};
		if (!BoardFreeGuest()) { return true; }
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		if (!TestTrue(TEXT("The map camera now owns possession"), Controller.IsMapMode())
			|| !TestTrue(TEXT("The vessels dock while the player is in the map"), Ship.RestoreDockingJoint(*DockedGuest, Joint))) { return true; }
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		if (!TestTrue(TEXT("Closing the map returns control and origin focus to the dock host"),
			Controller.GetPawn() == &Ship && Origin->GetFocusActor() == &Ship)) { return true; }

		if (!BoardFreeGuest()) { return true; }
		Controller.CosmColonyScreen();
		if (!TestTrue(TEXT("The colony view now owns possession"), Controller.IsColonyScreenOpen())
			|| !TestTrue(TEXT("The vessels dock while the player is in the colony view"), Ship.RestoreDockingJoint(*DockedGuest, Joint))) { return true; }
		Controller.CosmColonyScreen();
		TestTrue(TEXT("Closing the colony view returns control and origin focus to the dock host"),
			Controller.GetPawn() == &Ship && Origin->GetFocusActor() == &Ship);

		Origin->SetFocusActor(DockedGuest);
		const bool bSaved = Saves->SaveSlot(Slot, Error);
		Origin->SetFocusActor(&Ship);
		if (!TestTrue(TEXT("Save coupled hulls even with focus on the guest"), bSaved)) { AddError(Error); return true; }
		UCosmSaveGame* Snapshot = Cast<UCosmSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
		if (!TestNotNull(TEXT("Docking save snapshot"), Snapshot)) { return true; }
		const FGuid HostId = Ship.GetPersistentId();
		const FGuid GuestId = DockedGuest->GetPersistentId();
		for (FCosmVesselSave& Saved : Snapshot->Vessels)
		{
			TestEqual(TEXT("Saving always records the host as controlled"), Saved.bControlled, Saved.PersistentId == HostId);
			Saved.bControlled = Saved.PersistentId == GuestId;
		}
		if (!TestTrue(TEXT("Write an older guest-controlled snapshot"), UGameplayStatics::SaveGameToSlot(Snapshot, Slot, 0))) { return true; }
		Ship.Undock();
		if (!TestTrue(TEXT("Restore the physical connection"), Saves->LoadSlot(Slot, Error))) { AddError(Error); return true; }
		auto& Host = *CastChecked<AVessel>(Controller.GetPawn());
		TestEqual(TEXT("Reading an old guest-controlled snapshot redirects to the host"), Host.GetPersistentId(), HostId);
		auto* Guest = Host.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Host).Rendezvous->Target.Get();
		if (!TestTrue(TEXT("Connection uses restored hull identity"), Guest && Guest->GetDockHost() == &Host)) { return true; }
		FVector P1, V1, P2, V2;
		const auto Frame = Host.GetVelocityReferenceBody();
		Host.GetBodyRelativeState(Frame, P1, V1);
		if (!TestTrue(TEXT("Release both ports"), Host.Undock())) { return true; }
		Host.GetBodyRelativeState(Frame, P1, V1);
		Guest->GetBodyRelativeState(Frame, P2, V2);
		TestFalse(TEXT("Both ships are independently controllable"), Host.IsDocked() || Guest->IsDocked());
		TestEqual(TEXT("Opposed separation impulse"), (V2 - V1).Size(), 0.5, 0.08);
		return true;
	}, 100.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmStationAssembly, "CosmFoundry.Flight.VesselApproach.StationAssembly", GameplayFlags)
bool FCosmStationAssembly::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("connecting two independent modules and transferring supplies"), [this](ACosmPlayerController& Controller)
	{
		auto& Host = *CastChecked<AVessel>(Controller.GetPawn());
		UWorld& World = *Host.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		const FVector P(Home.SurfaceRadiusM + 210000.0, 0, 0);
		const FVector V(0, FMath::Sqrt(Home.GM / P.X), 0);
		const FQuat Flip(FVector::ForwardVector, UE_DOUBLE_PI);
		auto* Station = CosmVesselAssembler::CreateSignalSatellite(&Host);
		const int32 Top = Station->Parts.Num();
		for (double Side : {1.0, -1.0})
		{
			auto& Mount = Station->Parts.AddDefaulted_GetRef();
			Mount.Part = CosmPartCatalog::CreatePart(Station, TEXT("docking_s"));
			Mount.RelTransform = FTransform(Side > 0.0 ? FQuat::Identity : Flip, FVector(0, 0, Side * 400.0), Mount.Part->Physics.SizeM);
		}
		Host.ApplyCraftDefinition(Station);
		Host.SetBodyRelativeState(Home.Handle, P, V);
		Host.SetActorRotation(FQuat::Identity);
		Host.RestoreStageFuelState(0, {100.0});
		auto Systems = Host.CaptureSystemsState();
		Systems.ChargeEC = 0.0;
		Host.RestoreSystemsState(Systems);
		TestFalse(TEXT("An empty battery cannot supply the RCS jets"), Host.RequestRcsPulse(FVector::RightVector, 1.0, true));
		FString Error;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			auto* Guest = World.SpawnActor<AVessel>();
			if (!TestNotNull(TEXT("Docking module"), Guest)) { return true; }
			EquipServiceCraft(*Guest, TEXT("docking_s"), false);
			Guest->SetActorRotation(Index == 0 ? Flip : FQuat::Identity);
			Guest->SetBodyRelativeState(Home.Handle, P + FVector(0, 0, Index == 0 ? 5.7 : -5.7), V);
			TestEqual(TEXT("Separate hulls cannot exchange supplies"), Guest->TransferFuelTo(Host, 0, 0, 20.0), 0.0);
			const int32 Port = Guest->GetVesselDefinition()->Parts.Num() - 1;
			if (!TestTrue(TEXT("A free port accepts a module"), Host.TryDock(*Guest, Top + Index, Port, Error))) { AddError(Error); return true; }
		}
		auto* Donor = Host.GetDockGuest(Top);
		if (!TestNotNull(TEXT("First port retains its module"), Donor)) { return true; }
		TArray<FCosmDockingPort> Free;
		Host.GetDockingPorts(Free);
		TestTrue(TEXT("Both occupied ports are hidden from guidance"), Free.IsEmpty());
		const double MassKg = Host.GetWetMassKg();
		TestEqual(TEXT("Transfer limited to the receiving tank space"), Donor->TransferFuelTo(Host, 0, 0, 450.0), 400.0, 0.001);
		TestEqual(TEXT("Station mass conserved"), Host.GetWetMassKg(), MassKg, 0.001);
		TestEqual(TEXT("Transfer charge over the hard connection"), Donor->TransferChargeTo(Host, 15.0), 15.0);
		TestTrue(TEXT("Receiver powered"), Host.HasElectricalPower());
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const FString Slot = TEXT("qa-station-") + FGuid::NewGuid().ToString();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		if (!TestTrue(TEXT("Save station"), Saves->SaveSlot(Slot, Error))
			|| !TestTrue(TEXT("Restore station"), Saves->LoadSlot(Slot, Error))) { AddError(Error); return true; }
		auto& Restored = *CastChecked<AVessel>(Controller.GetPawn());
		TestEqual(TEXT("Both physical connections survived"), Restored.GetDockingJoints().Num(), 2);
		TestEqual(TEXT("Charge survived"), Restored.GetChargeEC(), 15.0, 0.001);
		TestEqual(TEXT("All wet mass survived"), Restored.GetWetMassKg(), MassKg, 0.001);
		TestTrue(TEXT("Release a specific port"), Restored.UndockPort(Top));
		TestTrue(TEXT("Other module remains attached"), !Restored.GetDockGuest(Top) && Restored.GetDockGuest(Top + 1));
		Restored.UndockAll();
		TestFalse(TEXT("No connections remain"), Restored.IsDocked());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLostDockTarget, "CosmFoundry.Flight.VesselApproach.TargetLost", GameplayFlags)
bool FCosmLostDockTarget::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("protecting a promoted target during an active approach"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		UWorld& World = *Ship.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		auto* Swarm = World.GetSubsystem<UCosmVesselSimulationSubsystem>();
		FOrbitalElements Orbit;
		Orbit.SemiMajorAxisM = Home.SurfaceRadiusM + 220000.0;
		Orbit.EpochTimeSec = Ship.GetStateUniverseTimeSec();
		const FName Record = Swarm->AddRecord(CosmVesselAssembler::CreateSignalSatellite(&World), Orbit, Home.Handle, {}, true, false);
		auto* Target = Swarm->PromoteRecord(Record);
		if (!TestNotNull(TEXT("Promote target vessel from its orbital record"), Target)) { return true; }
		EquipServiceCraft(Ship, TEXT("docking_s"), false);
		EquipServiceCraft(*Target, TEXT("docking_s"), false);
		const FVector P(Orbit.SemiMajorAxisM, 0, 0), V(0, FMath::Sqrt(Home.GM / Orbit.SemiMajorAxisM), 0);
		Target->ForceRailsStateAround(Home.Handle, Home.UniPosM + P, V);
		Ship.SetBodyRelativeState(Home.Handle, P + FVector(0, 0, -70), V);
		auto* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
		FString Error;
		if (!TestTrue(TEXT("Approach the promoted vessel"), Flight->StartRendezvous(Ship, Target, true, Error))) { AddError(Error); return true; }
		TestFalse(TEXT("Fleet LOD retains an otherwise idle target in use"), Swarm->DemoteRecord(Record));
		Flight->CancelRendezvous(Ship);
		if (!TestTrue(TEXT("Start passive-target setup script"), Flight->StartMissionScript(*Target, TEXT("WAIT 60"), Error))) { return true; }
		TestFalse(TEXT("Docking respects the target's own active flight program"), Flight->StartRendezvous(Ship, Target, true, Error));
		Flight->CancelMissionScript(*Target);
		if (!TestTrue(TEXT("Arm close approach to promoted vessel"), Flight->StartRendezvous(Ship, Target, true, Error))) { AddError(Error); return true; }
		Target->Destroy();
		return true;
	});
	Scenario->AddStep(TEXT("observing the loss of the target on the next simulation step"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const auto& Task = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).Rendezvous;
		if (!Task || Task->IsRunning()) { return false; }
		TestTrue(TEXT("Reason identifies lost target"), Task->Phase == ECosmRendezvousPhase::Failed && Task->Status.Contains(TEXT("Target lost")));
		TestTrue(TEXT("Target loss releases thrust and RCS"), Ship.GetThrottle() == 0.0 && Ship.GetRcsRemainingSec() == 0.0);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmTwoOrbitRendezvous, "CosmFoundry.Flight.VesselApproach.TwoOrbits", GameplayFlags)
bool FCosmTwoOrbitRendezvous::RunTest(const FString& Parameters)
{
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	auto Fuel = MakeShared<double>(0.0);
	Scenario->AddStep(TEXT("starting rendezvous between separate parking orbits"), [this, Fuel](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		UWorld& World = *Ship.GetWorld();
		auto* Target = World.SpawnActor<AVessel>();
		FCosmBodyInfo Home;
		if (!Target || !GetHomeBody(*this, World, Home)) { return true; }
		EquipServiceCraft(Ship, TEXT("docking_s"), true, /*bUnfueledRcs=*/true);
		TestTrue(TEXT("Hardware is installed but only the main engine has fuel"),
			Ship.HasRcs() && Ship.GetCurrentStageFuelKg() > 0.0
			&& Ship.GetRcsAuthority(FVector::ForwardVector) == 0.0);
		const double R = Home.SurfaceRadiusM + 220000.0;
		Ship.ForceRailsStateAround(Home.Handle, Home.UniPosM + FVector(R, 0, 0), FVector(0, FMath::Sqrt(Home.GM / R), 0));
		const double Outer = R + 3500.0;
		const FQuat Phase(FVector::UpVector, 0.008);
		Target->ForceRailsStateAround(Home.Handle, Home.UniPosM + Phase.RotateVector(FVector(Outer, 0, 0)), Phase.RotateVector(FVector(0, FMath::Sqrt(Home.GM / Outer), 0)));
		Controller.SetNavigationVesselTarget(Target);
		*Fuel = Ship.GetFuelKg();
		FString Error;
		if (!TestTrue(TEXT("Accept two-orbit approach"), World.GetSubsystem<UCosmFlightControlSubsystem>()->StartRendezvous(Ship, Controller.GetNavigationVesselTarget(), false, Error))) { AddError(Error); }
		return true;
	});
	Scenario->AddStep(TEXT("measuring station keeping after the departure and arrival burns"), [this, Fuel](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const auto& Task = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).Rendezvous;
		if (!Task || Task->IsRunning()) { return false; }
		if (!TestTrue(FString::Printf(TEXT("Rendezvous completed (%s)"), *Task->Status), Task->Phase == ECosmRendezvousPhase::Complete)) { return true; }
		FVector A, Va, B, Vb;
		if (!TestTrue(TEXT("Measure both hulls at a single epoch"), Ship.GetBodyRelativeState(Task->Body, A, Va) && Task->Target.IsValid()
			&& Task->Target->SampleFlightState(Task->Body, Ship.GetStateUniverseTimeSec(), B, Vb))) { return true; }
		TestTrue(TEXT("From different orbits to a safe nearby holding position"), FVector::Dist(A, B) < 100.0);
		TestTrue(TEXT("Measured relative velocity below 0.5 m/s"), FVector::Dist(Va, Vb) < 0.5);
		TestTrue(TEXT("Real propulsion supplied the rendezvous"), Ship.GetFuelKg() < *Fuel && Ship.GetEngineDeltaVMps().Size() > 0.1);
		return true;
	}, 150.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselDockedStackControl, "CosmFoundry.Flight.DockedStackControl", GameplayFlags)
bool FCosmVesselDockedStackControl::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		TWeakObjectPtr<AVessel> Guest;
		int32 Phase = 0;
		double PhaseStartSec = 0.0;
		double HostFuelBefore = 0.0;
		double GuestFuelBefore = 0.0;
		double FuelTotalBefore = 0.0;
		FVector EngineDeltaBefore = FVector::ZeroVector;
	};
	TSharedRef<FState> State = MakeShared<FState>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("dock two nose-to-nose service craft and compare auto and manual engine vectors"),
		[this, State](ACosmPlayerController& PC) -> bool
	{
		AVessel& Host = *CastChecked<AVessel>(PC.GetPawn());
		UWorld& World = *PC.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		if (!State->Guest.IsValid())
		{
			EquipServiceCraft(Host, TEXT("docking_s"), true);
			const double R = Home.SurfaceRadiusM + 220000.0;
			const FVector P(R, 0.0, 0.0);
			const FVector V(0.0, FMath::Sqrt(Home.GM / R), 0.0);
			Host.SetBodyRelativeState(Home.Handle, P, V);
			Host.SetActorRotation(FQuat::Identity);
			Host.SetSasMode(0);
			Host.SetAutomationCommand({});
			Host.CutThrottle();
			Host.StopRcs();
			Host.SetRcsEnabled(false);
			if (!Host.IsManualControlOverride()) { Host.ToggleManual(); }
			AVessel* Guest = World.SpawnActor<AVessel>();
			if (!TestNotNull(TEXT("Guest spawn"), Guest)) { return true; }
			EquipServiceCraft(*Guest, TEXT("docking_s"), true);
			const FQuat Flip(FVector::ForwardVector, UE_DOUBLE_PI);
			Guest->SetActorRotation(Flip);
			TArray<FCosmDockingPort> HostPorts;
			TArray<FCosmDockingPort> GuestPorts;
			Host.GetDockingPorts(HostPorts);
			Guest->GetDockingPorts(GuestPorts);
			if (!TestEqual(TEXT("Host has one free docking port"), HostPorts.Num(), 1)
				|| !TestEqual(TEXT("Guest has one free docking port"), GuestPorts.Num(), 1)) { return true; }
			const FVector GuestOffset = HostPorts[0].PositionLocalM - Flip.RotateVector(GuestPorts[0].PositionLocalM);
			Guest->SetBodyRelativeState(Home.Handle, P + GuestOffset, V);
			Guest->SetActorRotation(Flip);
			FString Error;
			const bool bDocked = Host.TryDock(*Guest, HostPorts[0].PartIndex, GuestPorts[0].PartIndex, Error);
			if (!TestTrue(FString::Printf(TEXT("Dock nose-to-nose: %s"), *Error), bDocked)) { return true; }
			State->Guest = Guest;
			Guest->SetHullEngineEnabled(true);
			Host.SetHullEngineEnabled(true);

			Host.SetEngineControlMode(ECosmEngineControlMode::Auto);
			const TArray<FCosmEngineGroupSummary> AutoGroups = Host.GetEngineGroupSummaries();
			if (!TestEqual(TEXT("Two engine groups for the docked pair"), AutoGroups.Num(), 2)) { return true; }
			TestTrue(TEXT("Host group points forward and is selected by Auto"), AutoGroups[0].bHost && AutoGroups[0].Weight > 0.99);
			TestTrue(TEXT("Inverted guest group is skipped by Auto"), !AutoGroups[1].bHost && AutoGroups[1].Weight < 0.01);
			TestTrue(TEXT("Stack thrust equals the forward host engine"), Host.GetStackThrustN() > 0.9 * Host.MaxThrustN);
			TestTrue(TEXT("Stack thrust axis is forward"), Host.GetStackThrustAxisLocal().Z > 0.99);

			Host.SetEngineControlMode(ECosmEngineControlMode::Manual);
			const TArray<FCosmEngineGroupSummary> ManualGroups = Host.GetEngineGroupSummaries();
			TestTrue(TEXT("Manual mode fires both enabled hull groups"),
				ManualGroups.Num() == 2 && ManualGroups[1].Weight > 0.99);
			TestTrue(TEXT("Opposed nose-to-nose vectors cancel when both groups are enabled"),
				Host.GetStackThrustN() < 0.15 * Host.MaxThrustN);
			Guest->SetHullEngineEnabled(false);
			TestTrue(TEXT("Disabling the guest restores the host thrust in manual mode"),
				Host.GetStackThrustN() > 0.9 * Host.MaxThrustN);
			Guest->SetHullEngineEnabled(true);

			Host.SetEngineControlMode(ECosmEngineControlMode::Auto);
			Host.SetPilotThrottle(1.0);
			State->PhaseStartSec = Host.GetStateUniverseTimeSec();
			State->HostFuelBefore = Host.GetCurrentStageFuelKg();
			State->GuestFuelBefore = Guest->GetCurrentStageFuelKg();
			State->EngineDeltaBefore = Host.GetEngineDeltaVMps();
			State->Phase = 1;
			return false;
		}

		AVessel* Guest = State->Guest.Get();
		if (!TestNotNull(TEXT("Docked guest survives"), Guest)) { return true; }
		if (State->Phase == 1)
		{
			if (Host.GetStateUniverseTimeSec() - State->PhaseStartSec < 0.4) { return false; }
			TestTrue(TEXT("Auto engine burns host fuel"), Host.GetCurrentStageFuelKg() < State->HostFuelBefore - 0.1);
			TestTrue(TEXT("Auto engine leaves the inverted guest tank untouched"),
				FMath::IsNearlyEqual(Guest->GetCurrentStageFuelKg(), State->GuestFuelBefore, 0.01));
			TestTrue(TEXT("Forward vector thrust accelerates along host +Z"),
				Host.GetEngineDeltaVMps().Z - State->EngineDeltaBefore.Z > 0.05);
			Host.CutThrottle();
			Host.SetPilotThrottle(0.0);
			if (!TestFalse(TEXT("Fuel auto transfer defaults to manual"), Host.IsDockedFuelAutoTransfer())
				|| !TestFalse(TEXT("Power auto transfer defaults to manual"), Host.IsDockedPowerAutoTransfer())) { return true; }
			Host.RestoreStageFuelState(0, {100.0});
			Guest->RestoreStageFuelState(0, {1000.0});
			FCosmVesselSystemsState HostSystems = Host.CaptureSystemsState();
			FCosmVesselSystemsState GuestSystems = Guest->CaptureSystemsState();
			HostSystems.ChargeEC = 20.0;
			GuestSystems.ChargeEC = 180.0;
			Host.RestoreSystemsState(HostSystems);
			Guest->RestoreSystemsState(GuestSystems);
			State->HostFuelBefore = Host.GetCurrentStageFuelKg();
			State->GuestFuelBefore = Guest->GetCurrentStageFuelKg();
			State->FuelTotalBefore = Host.GetCurrentStageFuelKg() + Guest->GetCurrentStageFuelKg();
			State->PhaseStartSec = Host.GetStateUniverseTimeSec();
			State->Phase = 2;
			return false;
		}
		if (State->Phase == 2)
		{
			if (Host.GetStateUniverseTimeSec() - State->PhaseStartSec < 0.2) { return false; }
			TestTrue(TEXT("Manual mode leaves fuel untouched"),
				FMath::IsNearlyEqual(Host.GetCurrentStageFuelKg(), State->HostFuelBefore, 0.01)
					&& FMath::IsNearlyEqual(Guest->GetCurrentStageFuelKg(), State->GuestFuelBefore, 0.01));
			TestTrue(TEXT("Manual mode leaves charge untouched"),
				FMath::IsNearlyEqual(Host.GetChargeEC(), 20.0, 0.05)
					&& FMath::IsNearlyEqual(Guest->GetChargeEC(), 180.0, 0.05));
			Host.SetDockedFuelAutoTransfer(true);
			Host.SetDockedPowerAutoTransfer(true);
			State->PhaseStartSec = Host.GetStateUniverseTimeSec();
			State->Phase = 3;
			return false;
		}
		if (Host.GetStateUniverseTimeSec() - State->PhaseStartSec < 0.2) { return false; }
		const double HostFuelCap = Host.GetCurrentStageFuelCapacityKg();
		const double GuestFuelCap = Guest->GetCurrentStageFuelCapacityKg();
		TestTrue(TEXT("Auto fuel equalizes the current-stage fill fraction"), HostFuelCap > 0.0 && GuestFuelCap > 0.0
			&& FMath::Abs(Host.GetCurrentStageFuelKg() / HostFuelCap - Guest->GetCurrentStageFuelKg() / GuestFuelCap) < 1.e-3);
		TestTrue(TEXT("Auto fuel preserves total fuel"),
			FMath::IsNearlyEqual(Host.GetCurrentStageFuelKg() + Guest->GetCurrentStageFuelKg(), State->FuelTotalBefore, 0.01));
		const double HostChargeCap = Host.GetChargeCapacityEC();
		const double GuestChargeCap = Guest->GetChargeCapacityEC();
		TestTrue(TEXT("Auto power equalizes the charge fraction"), HostChargeCap > 0.0 && GuestChargeCap > 0.0
			&& FMath::Abs(Host.GetChargeEC() / HostChargeCap - Guest->GetChargeEC() / GuestChargeCap) < 1.e-3);
		return true;
	}, 30.0);
	AddCommand(Scenario);
	return true;
}

#endif
