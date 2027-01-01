#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "CosmDockingPractice.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmMonitorSubsystem.h"

#include "CosmVabSubsystem.h"
#include "CosmAscentTask.h"
#include "CosmTimeSubsystem.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FCosmDockRouteTest, "CosmFoundry.Flight.VesselApproach.ContinuousD01",
	CosmGameplayTest::GameplayFlags)

void FCosmDockRouteTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Case : {TEXT("LaunchPair"), TEXT("OrbitPair"), TEXT("NearPair")})
	{
		Names.Add(Case);
		Commands.Add(Case);
	}
}

bool FCosmDockRouteTest::RunTest(const FString& Parameters)
{
	using namespace CosmObjectives;
	struct FRoute
	{
		int32 Index = INDEX_NONE;
		int32 LastPhase = -1;
		int32 LastStep = -1;
		FGuid Target;
		TWeakObjectPtr<AVessel> First;
		double PadRadius = 0., Takeoff = 0., Window = 0.;
		bool bWarped = false;
		bool bFar = true;
		double Start = 0., LastReport = -100., Latched = -1.;
		bool bClosing = false, bTransferred = false, bReleased = false;
	};
	auto Route = MakeShared<FRoute>();
	auto* Scenario = new CosmGameplayTest::FGameplayScenario(*this);
	const bool bLaunch = Parameters == TEXT("LaunchPair");
	Route->bFar = Parameters != TEXT("NearPair");
	if (bLaunch)
	{
		auto* East = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Ascent.DueEast"));
		if (!TestNotNull(TEXT("Eastward launch control"), East)) { delete Scenario; return false; }
		const int32 Old = East->GetInt();
		Scenario->SetCleanup([East, Old] { East->Set(Old, ECVF_SetByConsole); });
		East->Set(1, ECVF_SetByConsole);
	}
	for (int32 Launch = 0; bLaunch && Launch < 2; ++Launch)
	{
		Scenario->AddStep(TEXT("roll out a fresh D01"), [this, Route](ACosmPlayerController& PC)
		{
			auto* Vab = PC.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
			if (!TestTrue(TEXT("Load flight hardware"), Vab && Vab->EnterVab(&PC)
				&& Vab->LoadCatalogCraft(TEXT("cosmfoundry.base:d01_dock")) && !Vab->HasErrors())) { return true; }
			Vab->StartLaunch();
			Route->bWarped = false;
			return true;
		});
		Scenario->AddStep(TEXT("launch after pad settlement"), [this, Route](ACosmPlayerController& PC)
		{
			auto* Ship = CastChecked<AVessel>(PC.GetPawn());
			FVector P, V;
			if (!Ship->HasGroundContact() || !Ship->GetBodyRelativeState(Ship->GetVelocityReferenceBody(), P, V)
				|| (V - (Ship->GetBodyAngularVelocityRadPerSec() ^ P)).Size() >= 1.) { return false; }
			Route->PadRadius = P.Size();
			Route->Takeoff = Ship->GetStateUniverseTimeSec();
			FString Error;
			if (!PC.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->StartAscent(*Ship, Error)) { AddError(Error); }
			return true;
		});
		Scenario->AddStep(TEXT("reach parking orbit"), [this, Launch, Route](ACosmPlayerController& PC)
		{
			auto* Ship = CastChecked<AVessel>(PC.GetPawn());
			const auto& Ascent = PC.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Ship).Ascent;
			if (!TestTrue(TEXT("Ascent program present"), Ascent.IsSet())) { return true; }
			if (!Route->bWarped && Ship->GetManualRelPosM().Size() > Route->PadRadius + 5.)
			{
				Route->bWarped = true;
				PC.CosmWarp(3);
			}
			if (Ascent->IsRunning()) { return false; }
			PC.CosmWarp(0);
			if (!TestTrue(*Ascent->Reason, Ascent->Phase == ECosmAscentPhase::Orbit)) { return true; }
			UE_LOG(LogTemp, Display, TEXT("D01 launch %d %s t=%.2f fuel=%.2f"), Launch+1, *Ship->GetName(), Ship->GetStateUniverseTimeSec(), Ship->GetFuelKg());
			if (!Launch)
			{
				Route->First = Ship;
				if (!Ship->IsOnRails()) { Ship->ToggleManual(); }
				FOrbitalElements Orbit;
				FCosmBodyHandle Body;
				FCosmBodyInfo Home;
				FVector P, V;
				if (!TestTrue(TEXT("First ship on a parking orbit"), Ship->IsOnRails() && Ship->GetOrbitElements(Orbit, Body)
					&& PC.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Body, Home)
					&& Ship->GetBodyRelativeState(Body, P, V))) { return true; }
				const double Rate = FMath::Sqrt(Home.GM / FMath::Pow(Orbit.SemiMajorAxisM, 3.));
				const double Spin = Ship->GetBodyAngularVelocityRadPerSec() | (P ^ V).GetSafeNormal();
				Route->Window = Route->Takeoff + UE_DOUBLE_TWO_PI / (Rate - Spin) + 6.;
				UE_LOG(LogTemp, Display, TEXT("D01 next launch window %.2f rate %.8f spin %.8f"), Route->Window, Rate, Spin);
			}
			return true;
		}, 240.);
		if (!Launch)
		{
			Scenario->AddStep(TEXT("wait for the launch site to return under the first orbit"), [Route](ACosmPlayerController& PC)
			{
				auto* Clock = PC.GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
				const double Left = Route->Window - Clock->GetUniverseTime();
				Clock->SetWarpRate(FMath::Clamp(Left * 10., 1., 1000.));
				if (Left > .05) { return false; }
				PC.CosmWarp(0);
				return true;
			}, 180.);
		}
	}
	Scenario->AddStep(TEXT("start continuous D01"), [this, Route, bLaunch](ACosmPlayerController& PC)
	{
		FString Error;
		if (bLaunch)
		{
			auto* Ship = CastChecked<AVessel>(PC.GetPawn());
			if (!TestTrue(TEXT("Independent target"), Route->First.IsValid() && Route->First.Get() != Ship)) { return true; }
			Ship->SetRcsEnabled(true);
			PC.SetNavigationVesselTarget(Route->First.Get());
			auto* Objectives = PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
			const int32 Id = Objectives->Runtime.Tasks.IndexOfByPredicate([](const FTask& T) { return T.Id == TEXT("d01"); });
			if (!TestTrue(TEXT("Stock D01"), Id != INDEX_NONE)) { return true; }
			Objectives->Run(Id);
			if (!TestTrue(*Objectives->Message, Objectives->Runtime.Tasks[Id].Status == EStatus::Running)) { return true; }
			if (!PC.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->StartRendezvous(*Ship, Route->First.Get(), true, Error))
			{ AddError(Error); return true; }
		}
		else if (!CosmDockingPractice::Start(PC, Route->bFar, Error)) { AddError(Error); return true; }
		auto* Host = CastChecked<AVessel>(PC.GetPawn());
		auto* Guest = PC.GetNavigationVesselTarget();
		if (!TestNotNull(TEXT("Navigation target"), Guest)) { return true; }
		Route->Target = Guest->GetPersistentId();
		Route->Start = Host->GetStateUniverseTimeSec();
		auto* Monitor = PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>();
		Route->Index = Monitor->Runtime.Tasks.IndexOfByPredicate([](const FTask& T) { return T.Id == TEXT("d01"); });
		TestTrue(TEXT("Active pair"), Route->Index != INDEX_NONE);
		FVector A, B, VA, VB;
		const auto Body = Host->GetVelocityReferenceBody();
		if (Route->bFar) { TestTrue(TEXT("Separate orbits well outside docking range"), Host->GetBodyRelativeState(Body, A, VA)
			&& Guest->GetBodyRelativeState(Body, B, VB) && FVector::Dist(A, B) > (bLaunch ? 2000. : 15000.) && (bLaunch || B.Size() - A.Size() > 3000.)); }
		return true;
	});
	Scenario->AddStep(TEXT("burn, match, approach, latch, resupply and separate"), [this, Route](ACosmPlayerController& PC)
	{
		auto* Host = CastChecked<AVessel>(PC.GetPawn());
		const auto& Mission = PC.GetWorld()->GetSubsystem<UCosmMonitorSubsystem>()->Runtime.Tasks[Route->Index];
		const auto& Guide = PC.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Host).Rendezvous;
		if (Mission.Status == EStatus::Failed) { AddError(Mission.Reason); return true; }
		if (Guide && Guide->Phase == ECosmRendezvousPhase::Failed) { AddError(Guide->Status); return true; }
		const int32 Phase = Guide ? int32(Guide->Phase) : -1;
		const double Age = Host->GetStateUniverseTimeSec() - Route->Start;
		const auto& Metrics = Mission.PairMetrics;
		if (Route->LastPhase != Phase || Route->LastStep != Mission.Index || Age - Route->LastReport > 100.)
		{
			UE_LOG(LogTemp, Display, TEXT("D01 route t=%.2f phase=%d step=%d range=%.2f gap=%.3f angle=%.2f speed=%.3f fuel=%.2f"),
				Age, Phase, Mission.Index, Metrics.FindRef(TEXT("target_distance_m")), Metrics.FindRef(TEXT("port_distance_m")),
				Metrics.FindRef(TEXT("port_alignment_deg")), Metrics.FindRef(TEXT("closing_speed_mps")), Host->GetCurrentStageFuelKg());
			Route->LastReport = Age;
			Route->LastPhase = Phase;
			Route->LastStep = Mission.Index;
		}
		if (Guide && Guide->Phase == ECosmRendezvousPhase::Closing) { Route->bClosing = true; }
		if (Host->IsDocked() && Route->Latched < 0.) { Route->Latched = Age; }
		if (Mission.Index == 3 && !Route->bTransferred)
		{
			auto* Guest = Host->GetDockGuest(Mission.DockHostPort);
			if (!TestTrue(TEXT("Latched the selected vessel"), Guest && Guest->GetPersistentId() == Route->Target)) { return true; }
			TestTrue(TEXT("Propulsive approach with final alignment"), Route->bClosing && (!Route->bFar || Host->GetEngineDeltaVMps().Size() > .1));
			TestTrue(TEXT("Continuous 30 s hold"), Route->Latched >= 0. && Age - Route->Latched >= 29.95);
			const double Total = Guest->GetFuelKg() + Host->GetFuelKg();
			TestEqual(TEXT("Receive 100 kg"), Guest->TransferFuelTo(*Host, 1, 1, 100.), 100., .001);
			TestEqual(TEXT("Fuel conserved"), Guest->GetFuelKg() + Host->GetFuelKg(), Total, .001);
			Route->bTransferred = true;
		}
		if (Mission.Index == 4 && !Route->bReleased)
		{
			TestTrue(TEXT("Net fuel credited"), Metrics.FindRef(TEXT("transferred_fuel_kg")) >= 100.);
			TestTrue(TEXT("Release on command"), Host->Undock());
			Route->bReleased = true;
		}
		if (Mission.Status != EStatus::Complete) { return false; }
		TestTrue(TEXT("Original ports clear"), Route->bTransferred && Route->bReleased && !Host->IsDocked()
			&& Metrics.FindRef(TEXT("undocked_distance_m")) >= 20.);
		return true;
	}, 210.);
	AddCommand(Scenario);
	return true;
}
#endif
