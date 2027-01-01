#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmColonySubsystem.h"
#include "CosmSignalLinkActor.h"
#include "CosmCommandAuthority.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmSaveSubsystem.h"
#include "CosmSignalSubsystem.h"
#include "CosmVesselAssembler.h"
#include "Misc/OutputDeviceNull.h"
#include "Misc/ScopeExit.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSignalCommandAuthority,
	"CosmFoundry.Baseline.SignalCommandAuthority", GameplayFlags)

bool FCosmSignalCommandAuthority::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("losing and reacquiring control of a real uncrewed satellite"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmSignalSubsystem* Signal = World.GetSubsystem<UCosmSignalSubsystem>();
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("Signal graph"), Signal) || !GetHomeBody(*this, World, Home))
		{
			return true;
		}
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		Ship.ApplyCraftDefinition(CosmVesselAssembler::CreateSignalSatellite(&Ship, false));
		const double RadiusM = FMath::Max(Home.SurfaceRadiusM, Home.VisualRadiusM);
		const FVector NearSideM(RadiusM + 200000.0, 0.0, 0.0);
		Ship.SetBodyRelativeState(Home.Handle, NearSideM, FVector::ZeroVector);
		Signal->SetCareerMode(true);
		Signal->RegisterGroundStationOnBody(TEXT("TestBase"), Home.Handle, FVector(RadiusM + 50.0, 0.0, 0.0),
			UCosmSignalSubsystem::MakeDefaultGroundAntennas(true));
		TestTrue(TEXT("The powered relay has two-way coverage"), CosmCommandAuthority::CanCommand(Ship));
		TestTrue(TEXT("Telemetry identifies the actual actor"), Signal->GetVesselStatus(Ship.GetFName()).bConnected);

		const FCosmVesselSystemsState Charged = Ship.CaptureSystemsState();
		FCosmVesselSystemsState Empty = Charged;
		Empty.ChargeEC = 0.0;
		Empty.bPowerUnavailable = true;
		Ship.RestoreSystemsState(Empty);
		Signal->Recalculate();
		TestFalse(TEXT("An empty bus drops the probe uplink"), CosmCommandAuthority::CanCommand(Ship));
		TestFalse(TEXT("An empty bus also stops data return"), Signal->GetVesselStatus(Ship.GetFName()).bConnected);
		Ship.RestoreSystemsState(Charged);
		Signal->Recalculate();
		TestTrue(TEXT("Recharging restores commands"), CosmCommandAuthority::CanCommand(Ship));

		auto* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
		FString Error;
		TestTrue(TEXT("Upload before loss of signal"),
			Flight->StartMissionScript(Ship, TEXT("WAIT 0.05\nRECORD ON\nRECORD OFF"), Error));
		Ship.SetBodyRelativeState(Home.Handle, -NearSideM, FVector::ZeroVector);
		Signal->Recalculate();
		TestFalse(TEXT("The planet blocks remote commands"), CosmCommandAuthority::CanCommand(Ship));
		TestTrue(TEXT("A local crew retains authority"), Signal->CanCommand(Ship, true));
		return true;
	});
	Scenario->AddStep(TEXT("finishing an uploaded program while no new orders can arrive"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto* Signal = World.GetSubsystem<UCosmSignalSubsystem>();
		auto* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
		const auto& Mission = Flight->ReadState(&Ship).Mission;
		if (Mission && Mission->IsRunning()) { return false; }
		TestTrue(TEXT("The already uploaded script ran to completion"),
			Mission && Mission->Phase == ECosmMissionPhase::Complete);
		FString Error;
		TestFalse(TEXT("No new script may be uploaded offline"),
			Flight->StartMissionScript(Ship, TEXT("WAIT 1"), Error));
		Signal->SetCareerMode(false);
		TestTrue(TEXT("Sandbox remains controllable with no route"), CosmCommandAuthority::CanCommand(Ship));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSignalNetworkPersistenceTest,
	"CosmFoundry.Baseline.SignalNetworkPersistence", GameplayFlags)

bool FCosmSignalNetworkPersistenceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("saving and restoring registered ground stations and relay flags"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmSignalSubsystem* Signal = World.GetSubsystem<UCosmSignalSubsystem>();
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("Signal graph"), Signal) || !GetHomeBody(*this, World, Home))
		{
			return true;
		}
		Signal->SetAutoGroundStations(false);
		Signal->ClearGroundStations();
		const TArray<FCosmAntennaSpec> Antennas = UCosmSignalSubsystem::MakeDefaultGroundAntennas(true);
		const double RadiusM = FMath::Max(Home.SurfaceRadiusM, Home.VisualRadiusM);
		const FVector LocalOffset(RadiusM + 50.0, 250.0, -125.0);
		const FVector FixedPosition = Home.UniPosM + FVector(RadiusM + 1.0e6, 0.0, 0.0);
		Signal->RegisterGroundStationOnBody(
			TEXT("Saved_Radar"), Home.Handle, LocalOffset, Antennas, 2.0, 3);
		Signal->RegisterGroundStation(TEXT("Saved_Fixed"), FixedPosition, Antennas);
		Signal->SetBodyRainRate(Home.Name, 12.5);
		Signal->SetAutoWeather(true);
		FCosmSignalModelOptions ModelOptions;
		ModelOptions.bHalfDuplexRelays = true;
		ModelOptions.bRetransmission = true;
		ModelOptions.ProtocolOverhead = 0.2;
		Signal->SetModelOptions(ModelOptions);
		Signal->Recalculate();

		const FCosmSignalNetworkState Captured = Signal->CaptureNetworkState();
		TestTrue(TEXT("Captured network is valid and disables auto DSN"),
			Captured.bValid && !Captured.bAutoGroundStations);
		TestTrue(TEXT("Captured network keeps the rain rate"),
			FMath::IsNearlyEqual(Captured.BodyRainRates.FindRef(Home.Name), 12.5, 1.0e-9));
		TestTrue(TEXT("Captured network keeps auto weather and model options"),
			Captured.bAutoWeather && Captured.Model.bHalfDuplexRelays
			&& Captured.Model.bRetransmission
			&& FMath::IsNearlyEqual(Captured.Model.ProtocolOverhead, 0.2, 1.0e-9));
		TestEqual(TEXT("Both ground stations are captured"), Captured.GroundStations.Num(), 2);
		const FCosmSignalStationRecord* Radar = Captured.GroundStations.FindByPredicate(
			[](const FCosmSignalStationRecord& Record) { return Record.Id == FName(TEXT("Saved_Radar")); });
		const FCosmSignalStationRecord* Fixed = Captured.GroundStations.FindByPredicate(
			[](const FCosmSignalStationRecord& Record) { return Record.Id == FName(TEXT("Saved_Fixed")); });
		if (TestNotNull(TEXT("Body-anchored radar is captured"), Radar))
		{
			TestEqual(TEXT("Body-anchored station stores its body name"), Radar->BodyName, Home.Name);
			TestTrue(TEXT("Body-anchored station stores a local offset"),
				Radar->PositionM.Equals(LocalOffset, 1.0e-6));
			TestEqual(TEXT("Station antenna hardware is captured"), Radar->Antennas.Num(), Antennas.Num());
			TestTrue(TEXT("Station relay capability is captured"), Radar->bRelay);
			TestTrue(TEXT("Station power budget is captured"),
				FMath::IsNearlyEqual(Radar->PowerDemandUnits, 2.0, 1.0e-9)
				&& Radar->PowerPriority == 3);
		}
		if (TestNotNull(TEXT("Fixed station is captured"), Fixed))
		{
			TestTrue(TEXT("Fixed station stores no body"), Fixed->BodyName.IsNone());
			TestTrue(TEXT("Fixed station stores its universe position"),
				Fixed->PositionM.Equals(FixedPosition, 1.0e-3));
		}

		Signal->ClearGroundStations();
		Signal->Recalculate();
		TestFalse(TEXT("Clearing removes the registered stations"),
			Signal->GetTerminals().ContainsByPredicate([](const FCosmSignalTerminal& Terminal)
			{
				return Terminal.bGroundStation;
			}));

		Signal->RestoreNetworkState(Captured);
		TestFalse(TEXT("Restore keeps the saved auto-DSN mode"), Signal->IsAutoGroundStations());
		TestTrue(TEXT("Restore keeps the saved rain rate"),
			FMath::IsNearlyEqual(Signal->GetBodyRainRate(Home.Name), 12.5, 1.0e-9));
		TestTrue(TEXT("Restore keeps auto weather and model options"),
			Signal->IsAutoWeather() && Signal->GetModelOptions().bHalfDuplexRelays
			&& Signal->GetModelOptions().bRetransmission
			&& FMath::IsNearlyEqual(Signal->GetModelOptions().ProtocolOverhead, 0.2, 1.0e-9));
		const TArray<FCosmSignalTerminal>& Restored = Signal->GetTerminals();
		const FCosmSignalTerminal* RestoredRadar = Restored.FindByPredicate(
			[](const FCosmSignalTerminal& Terminal) { return Terminal.Id == FName(TEXT("Saved_Radar")); });
		const FCosmSignalTerminal* RestoredFixed = Restored.FindByPredicate(
			[](const FCosmSignalTerminal& Terminal) { return Terminal.Id == FName(TEXT("Saved_Fixed")); });
		if (TestNotNull(TEXT("Body-anchored station is restored"), RestoredRadar))
		{
			FCosmBodyInfo Body;
			const bool bHasBody = World.GetSubsystem<UCosmOrbitSubsystem>()
				&& World.GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Home.Handle, Body);
			TestTrue(TEXT("Restored body-anchored station follows its body"),
				bHasBody && RestoredRadar->PositionM.Equals(Body.UniPosM + LocalOffset, 1.0));
			TestEqual(TEXT("Restored station keeps its antennas"),
				RestoredRadar->Antennas.Num(), Antennas.Num());
			TestTrue(TEXT("Restored station stays a ground station and relay"),
				RestoredRadar->bGroundStation && RestoredRadar->bRelay && RestoredRadar->CanRelay());
			TestTrue(TEXT("Restored station keeps its power budget"),
				FMath::IsNearlyEqual(RestoredRadar->PowerDemandUnits, 2.0, 1.0e-9)
				&& RestoredRadar->PowerPriority == 3);
		}
		if (TestNotNull(TEXT("Fixed station is restored"), RestoredFixed))
		{
			TestTrue(TEXT("Fixed station keeps its universe position"),
				RestoredFixed->PositionM.Equals(FixedPosition, 1.0e-3));
		}
		TestTrue(TEXT("Status text lists both restored stations"),
			Signal->GetStatusText().Contains(TEXT("2 ground station")));

		// Runtime traffic report: two equal flows share one 1000 bit/s hop.
		{
			auto MakeFlow = [](FName Id)
			{
				FCosmSignalFlow Flow;
				Flow.Id = Id;
				Flow.Route.bConnected = true;
				Flow.Route.Path = { Id, FName(TEXT("Relay")), FName(TEXT("Ground")) };
				FCosmSignalLink First;
				First.bValid = true;
				First.DataRateBps = 1000.0;
				FCosmSignalLink Second;
				Second.bValid = true;
				Second.DataRateBps = 1000.0;
				Flow.Route.Links = { First, Second };
				Flow.Route.DataRateBps = 1000.0;
				Flow.Route.MinMarginDb = 10.0;
				return Flow;
			};
			TArray<FCosmSignalFlow> Flows;
			Flows.Add(MakeFlow(TEXT("FlowA")));
			Flows.Add(MakeFlow(TEXT("FlowB")));
			Signal->ReportTrafficFlows(Flows);
			TestEqual(TEXT("HUD traffic cache lists both flows"),
				Signal->GetTrafficAllocations().Num(), 2);
			if (Signal->GetTrafficAllocations().Num() == 2)
			{
				TestTrue(TEXT("Reported flows share the common relay hop equally"),
					FMath::IsNearlyEqual(Signal->GetTrafficAllocations()[0].GrantedBps, 500.0, 1.0e-6)
					&& FMath::IsNearlyEqual(Signal->GetTrafficAllocations()[1].GrantedBps, 500.0, 1.0e-6));
			}
			Signal->ClearTrafficFlows();
			TestTrue(TEXT("Clearing the traffic report empties both caches"),
				Signal->GetTrafficFlows().IsEmpty() && Signal->GetTrafficAllocations().IsEmpty());
		}

		// Full world save/load: stations must survive the real save pipeline
		// instead of only the subsystem snapshot round-trip above.
		UCosmSaveSubsystem* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		if (!TestNotNull(TEXT("Save subsystem"), Saves))
		{
			return true;
		}
		const FString Slot = TEXT("CosmSignalNet_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		ON_SCOPE_EXIT
		{
			Saves->DeleteSlot(Slot);
		};
		FString Error;
		const bool bSavedWorld = Saves->SaveSlot(Slot, Error);
		if (!TestTrue(FString::Printf(TEXT("Write world save with signal stations (%s)"), *Error), bSavedWorld))
		{
			return true;
		}
		Signal->ClearGroundStations();
		Signal->SetAutoGroundStations(true);
		Signal->Recalculate();
		const bool bLoadedWorld = Saves->LoadSlot(Slot, Error);
		if (!TestTrue(FString::Printf(TEXT("Load saved world with signal stations (%s)"), *Error), bLoadedWorld))
		{
			return true;
		}
		Signal = World.GetSubsystem<UCosmSignalSubsystem>();
		if (!TestNotNull(TEXT("Signal graph after load"), Signal))
		{
			return true;
		}
		TestFalse(TEXT("Loaded world keeps the saved auto-DSN mode"), Signal->IsAutoGroundStations());
		TestTrue(TEXT("Loaded world keeps the saved rain rate"),
			FMath::IsNearlyEqual(Signal->GetBodyRainRate(Home.Name), 12.5, 1.0e-9));
		TestTrue(TEXT("Loaded world keeps auto weather and model options"),
			Signal->IsAutoWeather() && Signal->GetModelOptions().bHalfDuplexRelays
			&& Signal->GetModelOptions().bRetransmission
			&& FMath::IsNearlyEqual(Signal->GetModelOptions().ProtocolOverhead, 0.2, 1.0e-9));
		const FCosmSignalTerminal* LoadedRadar = Signal->GetTerminals().FindByPredicate(
			[](const FCosmSignalTerminal& Terminal) { return Terminal.Id == FName(TEXT("Saved_Radar")); });
		const FCosmSignalTerminal* LoadedFixed = Signal->GetTerminals().FindByPredicate(
			[](const FCosmSignalTerminal& Terminal) { return Terminal.Id == FName(TEXT("Saved_Fixed")); });
		if (TestNotNull(TEXT("Saved body-anchored station survives world load"), LoadedRadar))
		{
			FCosmBodyInfo Body;
			const bool bHasBody = World.GetSubsystem<UCosmOrbitSubsystem>()
				&& World.GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Home.Handle, Body);
			TestTrue(TEXT("Loaded body station is rebuilt at its body-local offset"),
				bHasBody && LoadedRadar->PositionM.Equals(Body.UniPosM + LocalOffset, 1.0));
			TestTrue(TEXT("Loaded station keeps its relay capability"),
				LoadedRadar->bGroundStation && LoadedRadar->CanRelay());
			TestTrue(TEXT("Loaded station keeps its power budget"),
				FMath::IsNearlyEqual(LoadedRadar->PowerDemandUnits, 2.0, 1.0e-9)
				&& LoadedRadar->PowerPriority == 3);
		}
		if (TestNotNull(TEXT("Saved fixed station survives world load"), LoadedFixed))
		{
			TestTrue(TEXT("Loaded fixed station keeps its universe position"),
				LoadedFixed->PositionM.Equals(FixedPosition, 1.0e-3));
		}

		// Restore the sandbox defaults for later steps/tests in the same world.
		Signal->ClearGroundStations();
		Signal->SetAutoGroundStations(true);
		Signal->Recalculate();
		return true;
	});
	AddCommand(Scenario);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSignalGroundPowerTest,
	"CosmFoundry.Baseline.SignalGroundPower", GameplayFlags)

bool FCosmSignalGroundPowerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	auto StationId = MakeShared<FName>();
	auto UpdateBefore = MakeShared<int32>(0);
	Scenario->AddStep(TEXT("placing radar stations on powered colony districts"),
		[this, StationId, UpdateBefore](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmSignalSubsystem* Signal = World.GetSubsystem<UCosmSignalSubsystem>();
		UCosmSignalPowerSubsystem* Power = World.GetSubsystem<UCosmSignalPowerSubsystem>();
		UCosmColonySubsystem* Colony = World.GetSubsystem<UCosmColonySubsystem>();
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("Signal graph"), Signal)
			|| !TestNotNull(TEXT("Signal power bridge"), Power)
			|| !TestNotNull(TEXT("Colony subsystem"), Colony)
			|| !GetHomeBody(*this, World, Home))
		{
			return true;
		}
		FOutputDeviceNull Output;
		Controller.ProcessConsoleExec(TEXT("CosmSignalRadarDemo"), Output, Controller.GetPawn());
		if (!TestTrue(TEXT("Radar demo registers three ground stations"),
			Signal->GetGroundStations().Num() >= 3))
		{
			return true;
		}
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Controlled vessel"), Ship))
		{
			return true;
		}
		Ship->AttachSignalTestAntenna();
		const FCosmSignalTerminal* Station = Signal->GetGroundStations().FindByPredicate(
			[](const FCosmSignalTerminal& Terminal) { return Terminal.Id.ToString().StartsWith(TEXT("RADAR_")); });
		if (!TestNotNull(TEXT("A radar station exists"), Station))
		{
			return true;
		}
		*StationId = Station->Id;
		const FVector LocalOffset = Station->PositionM - Home.UniPosM;
		const double Radius = FMath::Max(Home.SurfaceRadiusM, Home.VisualRadiusM);
		Ship->SetBodyRelativeState(Home.Handle,
			LocalOffset.GetSafeNormal() * (Radius + 500000.0), FVector::ZeroVector);
		Signal->Recalculate();
		Power->RefreshPower();
		TestEqual(TEXT("The bridge manages all three colony stations"),
			Power->GetManagedStationCount(), 3);
		int32 Powered = 0;
		for (const FCosmSignalTerminal& Ground : Signal->GetGroundStations())
		{
			Powered += Ground.bPowered ? 1 : 0;
		}
		TestEqual(TEXT("Seeded colony power keeps every radar station online"),
			Powered, Signal->GetGroundStations().Num());
		TestTrue(TEXT("The vessel above a powered radar station has a route"),
			Signal->GetVesselStatus(Ship->GetFName()).bConnected);

		if (FCosmBodyColonyState* BodyState = Colony->FindBodyState(Home.Name))
		{
			int32 Drained = 0;
			for (TPair<FCosmTileId, FCosmTileState>& Pair : BodyState->Tiles)
			{
				if (!Pair.Value.ColonyId.IsNone())
				{
					Pair.Value.Inventory.FindOrAdd(TEXT("Power")) = 0.0;
					++Drained;
				}
			}
			TestTrue(TEXT("Drained every claimed colony grid"), Drained >= 3);
		}
		*UpdateBefore = Power->GetPowerUpdateCount();
		return true;
	});
	Scenario->AddStep(TEXT("draining colony power cuts the stations and the route"),
		[this, StationId, UpdateBefore](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmSignalSubsystem* Signal = World.GetSubsystem<UCosmSignalSubsystem>();
		UCosmSignalPowerSubsystem* Power = World.GetSubsystem<UCosmSignalPowerSubsystem>();
		UCosmColonySubsystem* Colony = World.GetSubsystem<UCosmColonySubsystem>();
		FCosmBodyInfo Home;
		if (!Signal || !Power || !Colony || !GetHomeBody(*this, World, Home))
		{
			return true;
		}
		if (Power->GetPowerUpdateCount() <= *UpdateBefore)
		{
			return false;
		}
		int32 Powered = 0;
		for (const FCosmSignalTerminal& Ground : Signal->GetGroundStations())
		{
			Powered += Ground.bPowered ? 1 : 0;
		}
		TestEqual(TEXT("Drained colony grids leave no powered radar station"), Powered, 0);
		TestFalse(TEXT("A vessel over an unpowered station loses its route"),
			Signal->GetVesselStatus(CastChecked<AVessel>(Controller.GetPawn())->GetFName()).bConnected);
		TestTrue(TEXT("The drained station is the selected radar"),
			Signal->GetGroundStations().ContainsByPredicate([StationId](const FCosmSignalTerminal& Ground)
			{
				return Ground.Id == *StationId && !Ground.bPowered;
			}));
		if (FCosmBodyColonyState* BodyState = Colony->FindBodyState(Home.Name))
		{
			for (TPair<FCosmTileId, FCosmTileState>& Pair : BodyState->Tiles)
			{
				if (!Pair.Value.ColonyId.IsNone())
				{
					Pair.Value.Inventory.FindOrAdd(TEXT("Power")) = 500.0;
				}
			}
		}
		*UpdateBefore = Power->GetPowerUpdateCount();
		return true;
	});
	Scenario->AddStep(TEXT("restoring colony power restores the station and the route"),
		[this, UpdateBefore](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmSignalSubsystem* Signal = World.GetSubsystem<UCosmSignalSubsystem>();
		UCosmSignalPowerSubsystem* Power = World.GetSubsystem<UCosmSignalPowerSubsystem>();
		if (!Signal || !Power)
		{
			return true;
		}
		if (Power->GetPowerUpdateCount() <= *UpdateBefore)
		{
			return false;
		}
		int32 Unpowered = 0;
		for (const FCosmSignalTerminal& Ground : Signal->GetGroundStations())
		{
			Unpowered += Ground.bPowered ? 0 : 1;
		}
		TestEqual(TEXT("Restored colony grids power every radar station again"), Unpowered, 0);
		TestTrue(TEXT("Restored power brings the vessel route back"),
			Signal->GetVesselStatus(CastChecked<AVessel>(Controller.GetPawn())->GetFName()).bConnected);
		return true;
	});
	Scenario->AddStep(TEXT("shedding station loads on a tight district power budget"),
		[this, StationId](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmSignalSubsystem* Signal = World.GetSubsystem<UCosmSignalSubsystem>();
		UCosmSignalPowerSubsystem* Power = World.GetSubsystem<UCosmSignalPowerSubsystem>();
		UCosmColonySubsystem* Colony = World.GetSubsystem<UCosmColonySubsystem>();
		FCosmBodyInfo Home;
		if (!Signal || !Power || !Colony || !GetHomeBody(*this, World, Home))
		{
			return true;
		}
		FName BodyName;
		FVector LocalOffset = FVector::ZeroVector;
		if (!TestTrue(TEXT("The selected radar has a body anchor"),
			Signal->GetGroundStationBodyAnchor(*StationId, BodyName, LocalOffset)))
		{
			return true;
		}
		const TArray<FCosmAntennaSpec> Antennas = UCosmSignalSubsystem::MakeDefaultGroundAntennas(true);
		// Share the radar's district with a higher-priority station and lower
		// the radar's priority: a 1.5 unit district can only feed one of them.
		Signal->RegisterGroundStationOnBody(
			TEXT("Budget_Low"), Home.Handle, LocalOffset, Antennas, 1.0, -1);
		Signal->SetGroundStationPowerBudget(*StationId, 1.0, -2);
		if (FCosmBodyColonyState* BodyState = Colony->FindBodyState(Home.Name))
		{
			for (TPair<FCosmTileId, FCosmTileState>& Pair : BodyState->Tiles)
			{
				if (!Pair.Value.ColonyId.IsNone())
				{
					Pair.Value.Inventory.FindOrAdd(TEXT("Power")) = 1.5;
				}
			}
		}
		Power->RefreshPower();
		const auto IsPowered = [Signal](FName Id)
		{
			const FCosmSignalTerminal* Station = Signal->GetGroundStations().FindByPredicate(
				[Id](const FCosmSignalTerminal& Entry) { return Entry.Id == Id; });
			return Station && Station->bPowered;
		};
		TestFalse(TEXT("The lower-priority radar is shed on a 1.5 unit budget"),
			IsPowered(*StationId));
		TestTrue(TEXT("The higher-priority shared station receives the budget"),
			IsPowered(TEXT("Budget_Low")));

		Signal->SetGroundStationPowerBudget(*StationId, 1.0, 1);
		Power->RefreshPower();
		TestTrue(TEXT("Raising the radar priority restores it"),
			IsPowered(*StationId));
		TestFalse(TEXT("The lower-priority shared station is now shed"),
			IsPowered(TEXT("Budget_Low")));

		Signal->ClearGroundStations();
		Signal->SetAutoGroundStations(true);
		Signal->Recalculate();
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
