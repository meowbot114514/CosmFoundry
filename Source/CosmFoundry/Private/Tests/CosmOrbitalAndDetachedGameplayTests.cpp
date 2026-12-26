// Gameplay-level regression tests for:
//  - separated stages staying physical rigid bodies near the player,
//  - AUTO BURN from the map view arming rails + warp on the first click,
//  - patched-conic SOI transitions matching the map's exact crossing prediction.

#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmFlightControlSubsystem.h"
#include "CosmFlightSurface.h"
#include "CosmKepler.h"
#include "CosmMapOrbitMath.h"
#include "CosmManeuverNode.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"
#include "EngineUtils.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmDetachedStageRigidBodyTest,
	"CosmFoundry.Flight.DetachedStageRigidBody",
	GameplayFlags)

bool FCosmDetachedStageRigidBodyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	struct FDetachedState
	{
		TWeakObjectPtr<AVessel> Ship;
		TWeakObjectPtr<AVessel> Child;
		FCosmBodyHandle Home;
		double StartSec = 0.0;
		double BeforeRailsSec = 0.0;
		FVector BeforeRailsPosRelM = FVector::ZeroVector;
		FVector BeforeRailsVelRelM = FVector::ZeroVector;
		int32 Frames = 0;
	};
	const TSharedRef<FDetachedState> State = MakeShared<FDetachedState>();

	Scenario->AddStep(TEXT("release a stage from a manual orbit near the player"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("vessel, orbit, time and home body"),
			Ship && Orbit && Time && GetHomeBody(*this, World, Home)))
		{
			return true;
		}
		Controller.CosmWarp(0);
		Ship->SetLandedSleep(false);
		Ship->CutThrottle();
		Ship->StopRcs();
		Ship->SetSasMode(0);
		Ship->SetAutomationCommand({});
		const double RadiusM = Home.SurfaceRadiusM + FMath::Max(Home.AtmosphereTopM + 60000.0, 120000.0);
		const FVector RelPosM(RadiusM, 0.0, 0.0);
		const FVector RelVelMps(0.0, FMath::Sqrt(Home.GM / RadiusM) * 0.97, 15.0);
		Ship->SetBodyRelativeState(Home.Handle, RelPosM, RelVelMps);
		if (!TestTrue(TEXT("Vessel is in manual flight before staging"), !Ship->IsOnRails()))
		{
			return true;
		}
		TSet<AVessel*> Existing;
		for (TActorIterator<AVessel> It(&World); It; ++It) { Existing.Add(*It); }
		Ship->StageVessel();
		AVessel* Child = nullptr;
		for (TActorIterator<AVessel> It(&World); It; ++It)
		{
			if (!Existing.Contains(*It)) { Child = *It; break; }
		}
		if (!TestNotNull(TEXT("Staging spawned a released stage vessel"), Child))
		{
			return true;
		}
		State->Ship = Ship;
		State->Child = Child;
		State->Home = Home.Handle;
		State->StartSec = Ship->GetStateUniverseTimeSec();
		State->Frames = 0;
		TestFalse(TEXT("Released stage does not collapse to rails immediately"), Child->IsOnRails());
		TestTrue(TEXT("Released stage is marked as a detached rigid body"), Child->IsDetachedRigidBody());
		TestTrue(TEXT("Released stage has mass and parts"), Child->GetWetMassKg() > 10.0 && Child->GetStats().PartCount > 0);
		const FVector RelativeVel = Child->GetUniverseVelMps() - Ship->GetUniverseVelMps();
		TestTrue(*FString::Printf(TEXT("Separation gives the child relative velocity (%.2f m/s)"), RelativeVel.Size()),
			RelativeVel.Size() > 0.5);
		return true;
	});

	Scenario->AddStep(TEXT("the detached stage is simulated as a rigid body while near the player"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = State->Ship.Get();
		AVessel* Child = State->Child.Get();
		if (!TestTrue(TEXT("Ship and child still exist"), Ship && Child))
		{
			return true;
		}
		++State->Frames;
		if (State->Frames < 50)
		{
			TestFalse(TEXT("Detached stage stays off rails during the physics window"), Child->IsOnRails());
			return false;
		}
		TestFalse(TEXT("Detached stage remains off rails after 50 frames"), Child->IsOnRails());
		TestTrue(TEXT("Detached stage keeps its rigid-body flag"), Child->IsDetachedRigidBody());
		TestTrue(TEXT("Detached stage state clock advances"),
			Child->GetStateUniverseTimeSec() > State->StartSec + 0.1);
		TestTrue(TEXT("Detached stage state stays finite"),
			!Child->GetUniversePosMeters().ContainsNaN() && !Child->GetUniverseVelMps().ContainsNaN());
		TestTrue(TEXT("Detached stage separates under physics"),
			FVector::Dist(Child->GetUniversePosMeters(), Ship->GetUniversePosMeters()) > 0.5);
		TestTrue(TEXT("Detached stage state is integrated around the home body"),
			Child->GetVelocityReferenceBody() == State->Home);
		AddInfo(FString::Printf(TEXT("Detached physics: frames=%d childSpeed=%.2f m/s mass=%.0f kg"),
			State->Frames, Child->GetManualLinearVelocityMps().Size(), Child->GetWetMassKg()));

		// Snapshot the child so the rails handoff can be checked for continuity.
		State->BeforeRailsSec = Child->GetStateUniverseTimeSec();
		State->BeforeRailsPosRelM = Child->GetManualRelPosM();
		State->BeforeRailsVelRelM = Child->GetManualLinearVelocityMps();

		// Move the player 50 km away: the stage leaves the 5 km physics window.
		Ship->SetBodyRelativeState(State->Home,
			Ship->GetManualRelPosM() + FVector(50000.0, 0.0, 0.0),
			Ship->GetManualLinearVelocityMps());
		return true;
	});

	Scenario->AddStep(TEXT("leaving physics range hands the stage back to rails without a state jump"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Child = State->Child.Get();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		if (!TestTrue(TEXT("Child and orbit subsystem exist"), Child && Orbit))
		{
			return true;
		}
		if (!Child->IsOnRails())
		{
			if (State->Frames++ > 120)
			{
				AddError(TEXT("Detached stage never returned to rails outside physics range"));
				return true;
			}
			return false;
		}
		TestFalse(TEXT("Handoff clears the detached rigid-body flag"), Child->IsDetachedRigidBody());
		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		TestTrue(TEXT("Rails elements exist after handoff"),
			Child->GetOrbitElements(Elements, Parent) && Parent == State->Home);
		TestTrue(TEXT("Handoff elements keep the pre-handoff state epoch"),
			FMath::IsNearlyEqual(Elements.EpochTimeSec, State->BeforeRailsSec, 1.0e-6));
		FCosmBodyInfo HomeInfo;
		CosmKepler::FOrbitalState AtEpoch, AtNow;
		FVector RelPos, RelVel;
		const double StateSec = Child->GetStateUniverseTimeSec();
		const bool bRef = Orbit->GetBodyInfoAtTime(State->Home, StateSec, HomeInfo)
			&& Child->GetBodyRelativeState(State->Home, RelPos, RelVel)
			&& CosmKepler::SolveState(Elements, HomeInfo.GM, State->BeforeRailsSec, AtEpoch)
			&& CosmKepler::SolveState(Elements, HomeInfo.GM, StateSec, AtNow);
		TestTrue(TEXT("Rails state is solvable"), bRef);
		if (bRef)
		{
			TestTrue(*FString::Printf(TEXT("Handoff keeps position continuous (%.4f m)"),
				FVector::Dist(AtEpoch.PosM, State->BeforeRailsPosRelM)),
				FVector::Dist(AtEpoch.PosM, State->BeforeRailsPosRelM) < 1.0e-2);
			TestTrue(*FString::Printf(TEXT("Handoff keeps velocity continuous (%.5f m/s)"),
				FVector::Dist(AtEpoch.VelMps, State->BeforeRailsVelRelM)),
				FVector::Dist(AtEpoch.VelMps, State->BeforeRailsVelRelM) < 1.0e-4);
			TestTrue(TEXT("Rails state follows the conic at the current epoch"),
				FVector::Dist(AtNow.PosM, RelPos) < 1.0 && FVector::Dist(AtNow.VelMps, RelVel) < 1.0e-2);
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmMapAutoBurnTest,
	"CosmFoundry.Flight.MapAutoBurn",
	GameplayFlags)

bool FCosmMapAutoBurnTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	struct FMapBurnState
	{
		TWeakObjectPtr<AVessel> Ship;
		double StartFuelKg = 0.0;
		bool bInjectedSas = false;
		bool bCheckedSas = false;
		bool bSawWaiting = false;
		bool bSawWarp = false;
		int32 Frames = 0;
	};
	const TSharedRef<FMapBurnState> State = MakeShared<FMapBurnState>();

	Scenario->AddStep(TEXT("arm AUTO BURN from the map with auto warp enabled"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!TestTrue(TEXT("vessel, orbit and time"), Ship && Orbit && Time))
		{
			return true;
		}
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		if (!TestTrue(TEXT("Parking orbit is on rails"), Ship->IsOnRails()))
		{
			return true;
		}
		Controller.CosmNode();
		Controller.CosmNodeAdjust(0, 150.0f);
		FCosmManeuverNode Node;
		if (!TestTrue(TEXT("150 m/s prograde node exists"), Controller.GetActiveManeuverNode(Node) && Node.bValid))
		{
			return true;
		}
		double BurnSec = 0.0, LeadSec = 0.0;
		if (!TestTrue(TEXT("Node burn timing resolves"),
			UCosmFlightControlSubsystem::GetNodeBurnTiming(*Ship, Node, BurnSec, LeadSec)))
		{
			return true;
		}
		// Jump the clock to 12 s before ignition so the auto-warp window is short
		// but bNodeBurnWaiting is armed (the path the map button exercises).
		Time->SetUniverseTime(Node.NodeTimeSec - LeadSec - 12.0);
		Orbit->UpdatePositionsNow();
		Ship->SetActorRotation(FRotationMatrix::MakeFromZ(Node.DeltaVMps.GetSafeNormal()).Rotator());
		State->Ship = Ship;
		State->StartFuelKg = Ship->GetFuelKg();

		Controller.SetNodeAutoWarp(true);
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		if (!TestTrue(TEXT("Map opens for the node burn"), Controller.IsMapMode()))
		{
			return true;
		}
		Controller.CosmNodeAutoBurn();

		UCosmFlightControlSubsystem* Control = World.GetSubsystem<UCosmFlightControlSubsystem>();
		FCosmVesselFlightState& Flight = Control->EditState(Ship);
		TestFalse(TEXT("AUTO BURN closes the map"), Controller.IsMapMode());
		TestTrue(TEXT("Node burn is armed after the first click"), Flight.bNodeBurnActive);
		TestTrue(TEXT("First click keeps the burn waiting for ignition"), Flight.bNodeBurnWaiting);
		TestTrue(TEXT("Closing the map does not leave the vessel in manual flight"), Ship->IsOnRails());
		TestTrue(TEXT("Auto warp engages on the first click from the map"), Flight.bWarpToTargetActive);
		TestEqual(TEXT("Auto burn starts in Node SAS"), static_cast<int32>(Ship->GetSasMode()), 8);
		AddInfo(FString::Printf(TEXT("MapAutoBurn armed: waiting=%d rails=%d warpTarget=%d ignitionAhead=%.1f lead=%.1f"),
			Flight.bNodeBurnWaiting ? 1 : 0, Ship->IsOnRails() ? 1 : 0,
			Flight.bWarpToTargetActive ? 1 : 0,
			Flight.NodeBurnIgnitionTime - Time->GetUniverseTime(), LeadSec));
		return true;
	});

	Scenario->AddStep(TEXT("warp reaches ignition, guidance re-asserts Node SAS after a stray change, and the burn completes"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = State->Ship.Get();
		UCosmFlightControlSubsystem* Control = World.GetSubsystem<UCosmFlightControlSubsystem>();
		if (!TestTrue(TEXT("Ship and flight control exist"), Ship && Control))
		{
			return true;
		}
		FCosmVesselFlightState& Flight = Control->EditState(Ship);
		FCosmManeuverNode Node;
		const bool bNodeActive = Controller.GetActiveManeuverNode(Node);
		++State->Frames;
		if (!State->bInjectedSas)
		{
			if (Flight.bNodeBurnWaiting)
			{
				State->bSawWaiting = true;
				TestTrue(TEXT("Waiting burn stays on rails"), Ship->IsOnRails());
				if (State->Frames > 1200) { AddError(TEXT("Auto warp never reached node ignition")); return true; }
				return false;
			}
			if (Flight.bNodeBurnActive && State->Frames > 2)
			{
				State->bSawWarp = true;
				Ship->SetSasMode(9);
				State->bInjectedSas = true;
				return false;
			}
			if (!Flight.bNodeBurnActive && !bNodeActive)
			{
				AddError(TEXT("Node burn finished before the SAS guidance check could run"));
				return true;
			}
			return false;
		}
		if (!State->bCheckedSas)
		{
			if (State->Frames > 2)
			{
				State->bCheckedSas = true;
				TestEqual(TEXT("Guidance re-asserts Node SAS while aligning/burning"),
					static_cast<int32>(Ship->GetSasMode()), 8);
			}
			else
			{
				return false;
			}
		}
		if (Flight.bNodeBurnActive || bNodeActive)
		{
			if (State->Frames > 2400)
			{
				AddError(TEXT("Map auto burn never completed"));
				return true;
			}
			return false;
		}
		TestTrue(TEXT("Waiting/warp actually ran before ignition"), State->bSawWaiting && State->bSawWarp);
		TestTrue(TEXT("Auto burn consumed propellant"), Ship->GetFuelKg() < State->StartFuelKg - 0.01);
		TestTrue(TEXT("Ship state stays finite"),
			!Ship->GetUniversePosMeters().ContainsNaN() && !Ship->GetUniverseVelMps().ContainsNaN());
		TestEqual(TEXT("Throttle cut after burn"), Ship->GetThrottle(), 0.0);
		AddInfo(FString::Printf(TEXT("MapAutoBurn complete: frames=%d fuelUsed=%.1f kg"),
			State->Frames, State->StartFuelKg - Ship->GetFuelKg()));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSoiFlybyPredictionTest,
	"CosmFoundry.Flight.SoiFlybyPrediction",
	GameplayFlags)

bool FCosmSoiFlybyPredictionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	struct FFlybyState
	{
		TWeakObjectPtr<AVessel> Ship;
		FCosmBodyHandle Home;
		FCosmBodyHandle Moon;
		double StartSec = 0.0;
		double MidSec = 0.0;
		double FinalSec = 0.0;
		double MoonGm = 0.0;
		double MoonSoiM = 0.0;
		FVector MidPredPosHomeRelM = FVector::ZeroVector;
		FVector MidPredVelHomeRelM = FVector::ZeroVector;
		FVector FinalPredPosHomeRelM = FVector::ZeroVector;
		FVector FinalPredVelHomeRelM = FVector::ZeroVector;
		double EntrySec = 0.0;
		double ExitSec = 0.0;
	};
	const TSharedRef<FFlybyState> State = MakeShared<FFlybyState>();

	Scenario->AddStep(TEXT("place a hyperbolic Dustmoon flyby on the vessel's Foundry-1 rails and compute the analytic patched-conic reference"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("vessel, orbit, time and home body"),
			Ship && Orbit && Time && GetHomeBody(*this, World, Home)))
		{
			return true;
		}
		TArray<FCosmBodyInfo> Bodies;
		Orbit->GetAllBodies(Bodies);
		const FCosmBodyInfo* MoonPtr = Bodies.FindByPredicate([](const FCosmBodyInfo& B) { return B.Name == TEXT("Dustmoon"); });
		if (!TestNotNull(TEXT("Dustmoon is registered"), MoonPtr))
		{
			return true;
		}
		Controller.CosmWarp(0);
		const double Now = Time->GetUniverseTime();
		Orbit->UpdatePositionsNow();
		FCosmBodyInfo HomeNow, MoonNow;
		FOrbitalElements HomeElements, MoonElements;
		if (!TestTrue(TEXT("home and moon ephemeris at now"),
			Orbit->GetBodyInfoAtTime(Home.Handle, Now, HomeNow)
			&& Orbit->GetBodyInfoAtTime(MoonPtr->Handle, Now, MoonNow)
			&& Orbit->GetBodyElements(MoonPtr->Handle, MoonElements)))
		{
			return true;
		}
		const double HomeGm = HomeNow.GM;
		const double MoonGm = MoonNow.GM;
		const double RSoi = MoonNow.SOIRadiusM;
		// Construct an inbound hyperbola relative to Dustmoon with rp = surface +
		// 120 km and v_inf = 550 m/s, evaluated 5 km outside the SOI boundary.
		const double RPeri = MoonNow.SurfaceRadiusM + 120000.0;
		const double VInf = 550.0;
		const double Ecc = 1.0 + RPeri * VInf * VInf / MoonGm;
		const double H = FMath::Sqrt(MoonGm * RPeri * (1.0 + Ecc));
		const double R0 = RSoi + 5000.0;
		const double Speed0 = FMath::Sqrt(VInf * VInf + 2.0 * MoonGm / R0);
		const double VTan = H / R0;
		const double VRad = -FMath::Sqrt(FMath::Max(Speed0 * Speed0 - VTan * VTan, 0.0));
		const FVector MoonRadial = (MoonNow.UniPosM - HomeNow.UniPosM).GetSafeNormal();
		const FVector MoonTangent = FVector::VectorPlaneProject(
			MoonNow.UniVelMps - HomeNow.UniVelMps, MoonRadial).GetSafeNormal();
		const double Alpha = FMath::DegreesToRadians(35.0);
		const FVector Dir0 = MoonRadial * FMath::Cos(Alpha) + MoonTangent * FMath::Sin(Alpha);
		const FVector Tan0 = (MoonTangent - Dir0 * FVector::DotProduct(MoonTangent, Dir0)).GetSafeNormal();
		const FVector RelPosMoonM = Dir0 * R0;
		const FVector RelVelMoonMps = Dir0 * VRad + Tan0 * VTan;
		const FVector VesselUniM = MoonNow.UniPosM + RelPosMoonM;
		const FVector VesselVelHomeRelMps = (MoonNow.UniVelMps + RelVelMoonMps) - HomeNow.UniVelMps;
		Ship->CutThrottle();
		Ship->SetSasMode(0);
		if (!TestTrue(TEXT("Vessel placed on rails around Foundry-1"),
			Ship->ForceRailsStateAround(Home.Handle, VesselUniM, VesselVelHomeRelMps)))
		{
			return true;
		}
		FOrbitalElements RailElements;
		FCosmBodyHandle RailParent;
		if (!TestTrue(TEXT("Home-centred rails elements exist"),
			Ship->GetOrbitElements(RailElements, RailParent) && RailParent == Home.Handle))
		{
			return true;
		}
		TestTrue(TEXT("Flyby starts outside Dustmoon's SOI in Foundry-1's SOI"),
			FVector::Dist(VesselUniM, MoonNow.UniPosM) > RSoi
			&& Orbit->FindSOIBodyAtTime(VesselUniM, Now) == Home.Handle);

		// Independent patched-conic reference in Foundry-1's frame:
		//  1) find the exact SOI entry epoch from the home conic + moon orbit,
		//  2) propagate the moon-relative hyperbola to the pass midpoint,
		//  3) find the SOI exit epoch, re-root around Foundry-1 and propagate on.
		auto HomeRelState = [&](double T, CosmKepler::FOrbitalState& Out)
		{
			return CosmKepler::SolveState(RailElements, HomeGm, T, Out);
		};
		auto MoonRelState = [&](double T, CosmKepler::FOrbitalState& Out)
		{
			return CosmKepler::SolveState(MoonElements, HomeGm, T, Out);
		};
		auto MoonDistanceAt = [&](double T, double& OutDist, FVector* OutMoonPos = nullptr) -> bool
		{
			CosmKepler::FOrbitalState VState, MState;
			if (!HomeRelState(T, VState) || !MoonRelState(T, MState)) { return false; }
			if (OutMoonPos) { *OutMoonPos = MState.PosM; }
			OutDist = FVector::Dist(VState.PosM, MState.PosM);
			return true;
		};
		double Lo = Now, Hi = Now + 120.0, Dist = R0;
		bool bBracketed = false;
		for (int32 I = 1; I <= 120; ++I)
		{
			const double T = Now + I;
			if (MoonDistanceAt(T, Dist) && Dist <= RSoi) { Hi = T; Lo = T - 1.0; bBracketed = true; break; }
		}
		if (!TestTrue(TEXT("Trajectory crosses into Dustmoon's SOI within 120 s"), bBracketed))
		{
			return true;
		}
		for (int32 I = 0; I < 50; ++I)
		{
			const double Mid = 0.5 * (Lo + Hi);
			MoonDistanceAt(Mid, Dist);
			if (Dist > RSoi) { Lo = Mid; } else { Hi = Mid; }
		}
		const double EntrySec = Hi;
		CosmKepler::FOrbitalState VEntry, MEntry;
		HomeRelState(EntrySec, VEntry);
		MoonRelState(EntrySec, MEntry);
		FOrbitalElements MoonRelElements;
		if (!TestTrue(TEXT("Entry state converts to a hyperbolic conic around Dustmoon"),
			CosmKepler::StateToElements(VEntry.PosM - MEntry.PosM, VEntry.VelMps - MEntry.VelMps,
				MoonGm, EntrySec, MoonRelElements)
			&& MoonRelElements.Eccentricity > 1.0))
		{
			return true;
		}
		// Exit epoch: first outbound crossing of the SOI radius.
		double ExitLo = EntrySec, ExitHi = -1.0;
		for (int32 I = 1; I <= 4000; ++I)
		{
			const double T = EntrySec + I * 2.0;
			CosmKepler::FOrbitalState Rel;
			if (!CosmKepler::SolveState(MoonRelElements, MoonGm, T, Rel)) { break; }
			if (Rel.PosM.Size() >= RSoi) { ExitHi = T; ExitLo = T - 2.0; break; }
		}
		if (!TestTrue(TEXT("Moon-relative hyperbola exits the SOI again"), ExitHi > ExitLo))
		{
			return true;
		}
		for (int32 I = 0; I < 50; ++I)
		{
			const double Mid = 0.5 * (ExitLo + ExitHi);
			CosmKepler::FOrbitalState Rel;
			if (!CosmKepler::SolveState(MoonRelElements, MoonGm, Mid, Rel)) { return true; }
			if (Rel.PosM.Size() < RSoi) { ExitLo = Mid; } else { ExitHi = Mid; }
		}
		const double ExitSec = ExitHi;
		const double MidSec = 0.5 * (EntrySec + ExitSec);
		const double FinalSec = ExitSec + 600.0;

		CosmKepler::FOrbitalState RelMid, MoonMid, RelExit, MoonExit;
		if (!TestTrue(TEXT("Reference states resolve"),
			CosmKepler::SolveState(MoonRelElements, MoonGm, MidSec, RelMid)
			&& MoonRelState(MidSec, MoonMid)
			&& CosmKepler::SolveState(MoonRelElements, MoonGm, ExitSec, RelExit)
			&& MoonRelState(ExitSec, MoonExit)))
		{
			return true;
		}
		FOrbitalElements AfterExit;
		if (!TestTrue(TEXT("Exit state re-roots into a Foundry-1 conic"),
			CosmKepler::StateToElements(
				MoonExit.PosM + RelExit.PosM,
				MoonExit.VelMps + RelExit.VelMps,
				HomeGm, ExitSec, AfterExit)))
		{
			return true;
		}
		CosmKepler::FOrbitalState FinalRef;
		if (!TestTrue(TEXT("Post-exit conic propagates to the verification epoch"),
			CosmKepler::SolveState(AfterExit, HomeGm, FinalSec, FinalRef)))
		{
			return true;
		}
		State->Ship = Ship;
		State->Home = Home.Handle;
		State->Moon = MoonPtr->Handle;
		State->StartSec = Now;
		State->MidSec = MidSec;
		State->FinalSec = FinalSec;
		State->EntrySec = EntrySec;
		State->ExitSec = ExitSec;
		State->MoonGm = MoonGm;
		State->MoonSoiM = RSoi;
		State->MidPredPosHomeRelM = MoonMid.PosM + RelMid.PosM;
		State->MidPredVelHomeRelM = MoonMid.VelMps + RelMid.VelMps;
		State->FinalPredPosHomeRelM = FinalRef.PosM;
		State->FinalPredVelHomeRelM = FinalRef.VelMps;
		AddInfo(FString::Printf(TEXT("SOI flyby: window %.1f s (entry %.1f, exit %.1f), mid T+%.1f, final T+%.1f"),
			ExitSec - EntrySec, EntrySec - Now, ExitSec - Now, MidSec - Now, FinalSec - Now));
		return true;
	});

	Scenario->AddStep(TEXT("inside Dustmoon's SOI the rails state matches the analytic flyby over many 60 s warp slices"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = State->Ship.Get();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!TestTrue(TEXT("Ship, orbit and time exist"), Ship && Orbit && Time))
		{
			return true;
		}
		Time->SetUniverseTime(State->MidSec);
		Orbit->UpdatePositionsNow();
		Ship->Tick(0.0f);
		TestTrue(TEXT("AdvanceRails reaches the target epoch"),
			FMath::IsNearlyEqual(Ship->GetStateUniverseTimeSec(), State->MidSec, 1.0e-6));
		TestTrue(TEXT("Vessel is re-rooted around Dustmoon inside the SOI"),
			Ship->GetVelocityReferenceBody() == State->Moon && Ship->IsOnRails());
		FVector RelPos, RelVel;
		if (TestTrue(TEXT("Home-relative state at mid-pass resolves"),
			Ship->GetBodyRelativeState(State->Home, RelPos, RelVel)))
		{
			const double PosError = FVector::Dist(RelPos, State->MidPredPosHomeRelM);
			const double VelError = FVector::Dist(RelVel, State->MidPredVelHomeRelM);
			AddInfo(FString::Printf(TEXT("SOI flyby mid-pass error: pos %.3f m, vel %.4f m/s"), PosError, VelError));
			TestTrue(*FString::Printf(TEXT("Mid-pass position matches the predicted flyby (%.1f m)"), PosError),
				PosError < 5.0);
			TestTrue(*FString::Printf(TEXT("Mid-pass velocity matches the predicted flyby (%.3f m/s)"), VelError),
				VelError < 0.02);
		}
		return true;
	});

	Scenario->AddStep(TEXT("after exiting Dustmoon's SOI the vessel follows the predicted Foundry-1 conic"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = State->Ship.Get();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		if (!TestTrue(TEXT("Ship, orbit and time exist"), Ship && Orbit && Time))
		{
			return true;
		}
		Time->SetUniverseTime(State->FinalSec);
		Orbit->UpdatePositionsNow();
		Ship->Tick(0.0f);
		TestTrue(TEXT("AdvanceRails reaches the post-exit epoch"),
			FMath::IsNearlyEqual(Ship->GetStateUniverseTimeSec(), State->FinalSec, 1.0e-6));
		TestTrue(TEXT("Vessel is back in Foundry-1's SOI after the flyby"),
			Ship->GetVelocityReferenceBody() == State->Home && Ship->IsOnRails());
		FVector RelPos, RelVel;
		if (TestTrue(TEXT("Home-relative state after the flyby resolves"),
			Ship->GetBodyRelativeState(State->Home, RelPos, RelVel)))
		{
			const double PosError = FVector::Dist(RelPos, State->FinalPredPosHomeRelM);
			const double VelError = FVector::Dist(RelVel, State->FinalPredVelHomeRelM);
			AddInfo(FString::Printf(TEXT("SOI flyby post-exit error: pos %.3f m, vel %.4f m/s"), PosError, VelError));
			TestTrue(*FString::Printf(TEXT("Post-exit position matches the predicted conic (%.1f m)"), PosError),
				PosError < 5.0);
			TestTrue(*FString::Printf(TEXT("Post-exit velocity matches the predicted conic (%.3f m/s)"), VelError),
				VelError < 0.02);
		}
		TestTrue(TEXT("State stays finite"), !RelPos.ContainsNaN() && !RelVel.ContainsNaN());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmDetachedStageGroundChaosTest,
	"CosmFoundry.Flight.DetachedStageGroundChaos",
	GameplayFlags)

bool FCosmDetachedStageGroundChaosTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	struct FGroundState
	{
		TWeakObjectPtr<AVessel> Ship;
		TWeakObjectPtr<AVessel> Child;
		FCosmBodyHandle Home;
		int32 Frames = 0;
	};
	const TSharedRef<FGroundState> State = MakeShared<FGroundState>();

	Scenario->AddStep(TEXT("release a stage 2 m above the equatorial launch pad"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("VAB subsystem exists"), Vab != nullptr)) { return true; }
		if (!Vab->HasHangar() && !Vab->PlaceSunlitEquatorBase())
		{
			return false;
		}
		FVector PadWorld, PadUp, PadForward;
		if (!TestTrue(TEXT("Base has a world-space pad"), Vab->GetBasePadWorld(PadWorld, PadUp, PadForward)))
		{
			return true;
		}
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		const FVector PadRelM = Origin->ToUniverseM(PadWorld) - Home.UniPosM;
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		FCosmSurfaceSample Contact;
		if (!TestTrue(TEXT("Pad footprint resolves"), Ship && Origin && Planet
			&& CosmFlightSurface::SampleContact(*Planet, Home.Handle, Ship->GetStateUniverseTimeSec(), PadRelM, Contact)))
		{
			return true;
		}
		Controller.CosmWarp(0);
		Ship->CutThrottle();
		Ship->StopRcs();
		Ship->SetSasMode(0);
		Ship->SetAutomationCommand({});
		const double RadiusM = Contact.DatumRadiusM + Contact.GetSurfaceHeightM()
			+ Ship->GetGroundContactClearanceM() + 2.0;
		Ship->SetLandedSleep(false);
		Ship->SetBodyRelativeState(Home.Handle, PadRelM.GetSafeNormal() * RadiusM, FVector::ZeroVector);
		Ship->AlignToLaunchPad(PadUp, PadForward);
		TSet<AVessel*> Existing;
		for (TActorIterator<AVessel> It(&World); It; ++It) { Existing.Add(*It); }
		Ship->StageVessel();
		AVessel* Child = nullptr;
		for (TActorIterator<AVessel> It(&World); It; ++It)
		{
			if (!Existing.Contains(*It)) { Child = *It; break; }
		}
		if (!TestNotNull(TEXT("Stage released above the pad"), Child)) { return true; }
		State->Ship = Ship;
		State->Child = Child;
		State->Home = Home.Handle;
		TestTrue(TEXT("Released stage starts as a detached rigid body"), Child->IsDetachedRigidBody() && !Child->IsOnRails());
		return true;
	});

	Scenario->AddStep(TEXT("the detached stage builds its Chaos compound and settles"), [this, State](ACosmPlayerController& Controller)
	{
		AVessel* Child = State->Child.Get();
		if (!TestTrue(TEXT("Detached child exists"), Child != nullptr)) { return true; }
		++State->Frames;
		if (!Child->IsChaosSurfaceActive())
		{
			if (State->Frames > 600)
			{
				AddError(FString::Printf(
					TEXT("Detached stage never built a Chaos body near the ground (groundContact=%d rails=%d gapRadius=%.1f)"),
					Child->HasGroundContact() ? 1 : 0, Child->IsOnRails() ? 1 : 0,
					Child->GetManualRelPosM().Size() - Child->GetGroundContactRadiusM()));
				return true;
			}
			return false;
		}
		TestTrue(TEXT("Detached stage owns a multi-shape Chaos compound"), Child->GetChaosSurfaceShapeCount() > 0);
		TestTrue(TEXT("Detached stage uses ground contact"), Child->HasGroundContact());
		AddInfo(FString::Printf(TEXT("Detached ground Chaos: frames=%d shapes=%d"),
			State->Frames, Child->GetChaosSurfaceShapeCount()));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
