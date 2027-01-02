#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Camera/CameraActor.h"
#include "Materials/MaterialInterface.h"
#include "Camera/CameraComponent.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif
#include "CosmFlightControlSubsystem.h"
#include "CosmFlightRecorderSubsystem.h"
#include "CosmKepler.h"
#include "CosmLocalMapActor.h"
#include "CosmOrbitOperation.h"
#include "CosmSaveSubsystem.h"
#include "CosmSurfaceFlyer.h"

#include "CosmTimeSubsystem.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "EngineUtils.h"
#include "InputKeyEventArgs.h"
#include "Misc/ScopeExit.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRenderedRcs, "CosmFoundry.Rendered.RcsJets",
	GameplayFlags | EAutomationTestFlags::NonNullRHI)
bool FCosmRenderedRcs::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	auto Frame = MakeShared<int32>(0);
	Scenario->AddStep(TEXT("frame a coasting satellite"), [this](ACosmPlayerController& PC)
	{
		auto& Ship = *CastChecked<AVessel>(PC.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Ship.GetWorld(), Home)) { return true; }
		Ship.ApplyCraftDefinition(CosmVesselAssembler::CreateSignalSatellite(&Ship));
		const double R = Home.SurfaceRadiusM + 220000.0;
		if (!TestTrue(TEXT("Park satellite"), Ship.ForceRailsStateAround(Home.Handle,
			Home.UniPosM + FVector(R, 0, 0), FVector(0, FMath::Sqrt(Home.GM / R), 0)))) { return true; }
		Ship.ToggleManual();
		Ship.SetSasMode(0);
		Ship.SetRcsEnabled(true);
		auto* Camera = PC.GetWorld()->SpawnActor<ACameraActor>();
		if (!TestNotNull(TEXT("RCS inspection camera"), Camera)) { return true; }
		Camera->AttachToComponent(Ship.BodyMesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
		const FVector Offset(740.0, 350.0, 270.0);
		Camera->SetActorRelativeLocation(Offset + FVector(0.0, 0.0, -70.0));
		Camera->SetActorRelativeRotation((-Offset).Rotation());
		Camera->GetCameraComponent()->SetFieldOfView(54.f);
		PC.SetViewTarget(Camera);
#if WITH_EDITOR
		if (!TestNotNull(TEXT("RCS plume material"), LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Cosm/Materials/Flight/M_Cosm_RcsJet.M_Cosm_RcsJet")))) { return true; }
		FAssetCompilingManager::Get().FinishAllCompilation();
#endif
		return true;
	});
	Scenario->AddStep(TEXT("capture opposing jets and a translation pulse"), [this, Frame](ACosmPlayerController& PC)
	{
		auto& Ship = *CastChecked<AVessel>(PC.GetPawn());
		if (FScreenshotRequest::IsScreenshotRequested()) { return false; }
		switch (++*Frame)
		{
		case 40: PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Pressed, 1.f)); break;
		case 44:
			TestTrue(TEXT("Firing while rolling"), Ship.GetLastRcsStepFraction() > 0.0);
			FScreenshotRequest::RequestScreenshot(TEXT("RcsRoll"), false, false);
			break;
		case 48: PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Released, 0.f)); break;
		case 90: TestTrue(TEXT("Translation pulse"), Ship.RequestRcsPulse(FVector::UpVector, 0.5, true)); break;
		case 100:
			TestTrue(TEXT("Firing during translation"), Ship.GetLastRcsStepFraction() > 0.0);
			FScreenshotRequest::RequestScreenshot(TEXT("RcsTranslate"), false, false);
			break;
		case 125:
			Ship.SetRcsEnabled(false);
			if (auto* Camera = Cast<ACameraActor>(PC.GetViewTarget()))
			{
				PC.SetViewTarget(&Ship);
				Camera->Destroy();
			}
			return true;
		}
		return false;
	}, 90.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRcsPilotTurn, "CosmFoundry.Flight.RcsPilotTurn", GameplayFlags)
bool FCosmRcsPilotTurn::RunTest(const FString& Parameters)
{
	auto Fuel = MakeShared<double>(0.0);
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("roll a probe with the RCS master on"), [this, Fuel](ACosmPlayerController& PC)
	{
		auto& Ship = *CastChecked<AVessel>(PC.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Ship.GetWorld(), Home)) { return true; }
		Ship.ApplyCraftDefinition(CosmVesselAssembler::CreateSignalSatellite(&Ship));
		const double Radius = Home.SurfaceRadiusM + 220000.0;
		if (!TestTrue(TEXT("Park probe"), Ship.ForceRailsStateAround(Home.Handle,
			Home.UniPosM + FVector(Radius, 0, 0), FVector(0, FMath::Sqrt(Home.GM / Radius), 0)))) { return true; }
		Ship.ToggleManual();
		Ship.SetSasMode(0);
		Ship.SetRcsEnabled(true);
		*Fuel = Ship.GetFuelKg();
		PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Pressed, 1.0f));
		return true;
	});
	Scenario->AddStep(TEXT("check actual jet torque, flow and plume batches"), [this, Fuel](ACosmPlayerController& PC)
	{
		auto& Ship = *CastChecked<AVessel>(PC.GetPawn());
		if (Ship.GetLastRcsStepFraction() <= 0.0) { return false; }
		PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::A, IE_Released, 0.0f));
		TestTrue(TEXT("Pilot roll produces RCS moment"), FMath::Abs(Ship.GetLastRcsOutput().TorqueLocalNm.X) > 0.01);
		TestTrue(TEXT("Rotation spends fuel without translation input"), Ship.GetFuelKg() < *Fuel && !Ship.HasRcsTranslationInput());
		TInlineComponentArray<UInstancedStaticMeshComponent*> Meshes(&Ship);
		int32 Count = 0;
		for (auto* Mesh : Meshes)
		{
			if (!Mesh->ComponentHasTag(TEXT("Cosm.RCS.Outer"))) { continue; }
			Count += Mesh->GetInstanceCount();
			TestTrue(TEXT("RCS exhaust cannot collide"), Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
			for (int32 I = 0; I < Mesh->GetInstanceCount(); ++I)
			{
				FTransform Pose;
				if (!TestTrue(TEXT("Read jet instance"), Mesh->GetInstanceTransform(I, Pose))) { continue; }
				bool bOpposesForce = false;
				for (const auto& Row : Ship.GetStepForceRecords())
				{
					if (Row.Source == CosmStructure::ECosmLoadSource::Rcs &&
						(Row.ForceLocalN.GetSafeNormal() | Pose.GetRotation().GetAxisZ()) < -0.999)
					{
						bOpposesForce = true;
					}
				}
				TestTrue(TEXT("Stream points opposite a firing jet"), bOpposesForce);
			}
		}
		TestTrue(TEXT("Opposing nozzle streams visible with throttle closed"), Count >= 2);
		Ship.SetRcsEnabled(false);
		for (auto* Mesh : Meshes)
		{
			if (Mesh->ComponentHasTag(TEXT("Cosm.RCS.Outer"))) { TestEqual(TEXT("Cutoff clears streams"), Mesh->GetInstanceCount(), 0); }
		}
		return true;
	}, 4.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRcsTranslation, "CosmFoundry.Flight.RcsTranslation", GameplayFlags)
bool FCosmRcsTranslation::RunTest(const FString& Parameters)
{
	const TSharedRef<double> Fuel = MakeShared<double>(0.0);
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("commanding a pulse from a six-way RCS probe"), [this, Fuel](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Ship.GetWorld(), Home)) { return true; }
		Ship.ApplyCraftDefinition(CosmVesselAssembler::CreateSignalSatellite(&Ship));
		TArray<FCosmRcsJet> Jets;
		CosmRcs::BuildJets(*Ship.GetVesselDefinition(), 0, Jets);
		TestTrue(TEXT("The satellite's two RCS blocks have metre-scale opposed lever arms"),
			Jets.ContainsByPredicate([](const FCosmRcsJet& J) { return J.PositionM.Equals(FVector(0, 1.0, -1.1), 1.e-6); })
			&& Jets.ContainsByPredicate([](const FCosmRcsJet& J) { return J.PositionM.Equals(FVector(0, -1.0, -1.1), 1.e-6); }));
		const double R = Home.SurfaceRadiusM + 220000.0;
		if (!TestTrue(TEXT("Park the engine-less probe"), Ship.ForceRailsStateAround(Home.Handle, Home.UniPosM + FVector(R, 0, 0),
			FVector(0, FMath::Sqrt(Home.GM / R), 0)))) { return true; }
		Ship.SetActorRotation(FQuat::Identity);
		Ship.SetSasMode(0);
		*Fuel = Ship.GetFuelKg();
		TestTrue(TEXT("RCS block accepts a normal-axis translation"), Ship.RequestRcsPulse(FVector::UpVector, 0.5, true));
		TestFalse(TEXT("RCS leaves analytic rails even without a main engine"), Ship.IsOnRails());
		return true;
	});
	Scenario->AddStep(TEXT("resuming the unfinished RCS impulse"), [this, Fuel](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetFuelKg() >= *Fuel) { return false; }
		const double Remaining = Ship.GetRcsRemainingSec();
		TestTrue(TEXT("Only part of the pulse has elapsed"), Remaining > 0.0 && Remaining < 0.5);
		const FString Slot = TEXT("qa-rcs-") + FGuid::NewGuid().ToString();
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!TestTrue(TEXT("Save with RCS firing"), Saves->SaveSlot(Slot, Error))) { AddError(Error); return true; }
		Ship.StopRcs();
		if (!TestTrue(TEXT("Restore RCS controls"), Saves->LoadSlot(Slot, Error))) { AddError(Error); return true; }
		TestEqual(TEXT("Restore precisely the remaining impulse time"), CastChecked<AVessel>(Controller.GetPawn())->GetRcsRemainingSec(), Remaining);
		return true;
	});
	Scenario->AddStep(TEXT("measuring physical translation with the main engine off"), [this, Fuel](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetRcsRemainingSec() > 0.0) { return false; }
		FVector Position, Velocity;
		if (TestTrue(TEXT("Read actual body-relative velocity"), Ship.GetBodyRelativeState(Ship.GetVelocityReferenceBody(), Position, Velocity)))
		{
			TestTrue(TEXT("Probe gained velocity out of its original orbital plane"), Velocity.Z > 0.25);
		}
		TestEqual(TEXT("RCS did not open main-engine throttle"), Ship.GetThrottle(), 0.0);
		TestTrue(TEXT("RCS debited propellant once"), Ship.GetFuelKg() < *Fuel && Ship.GetFuelKg() >= *Fuel - 0.6);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRcsControls, "CosmFoundry.Flight.RcsControls", GameplayFlags)
bool FCosmRcsControls::RunTest(const FString& Parameters)
{
	struct FState
	{
		FCosmBodyHandle Body;
		double FuelBefore = 0.0;
		double HoldStartSec = 0.0;
		double ReleaseSec = 0.0;
		FVector HoldStartVel = FVector::ZeroVector;
		FVector HoldEndVel = FVector::ZeroVector;
		FVector ReleaseVel = FVector::ZeroVector;
		FVector LaterVel = FVector::ZeroVector;
		int32 FramesLeft = 0;
		bool bSawUpInput = false;
		bool bSawFiringStatus = false;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);

	Scenario->AddStep(TEXT("the RCS master switch gates authority, pulses and held translation"),
		[this, State](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Ship.GetWorld(), Home)) { return true; }
		Ship.ApplyCraftDefinition(CosmVesselAssembler::CreateSignalSatellite(&Ship));
		const double R = Home.SurfaceRadiusM + 220000.0;
		if (!TestTrue(TEXT("Park the RCS probe on rails"), Ship.ForceRailsStateAround(Home.Handle,
			Home.UniPosM + FVector(R, 0, 0), FVector(0, FMath::Sqrt(Home.GM / R), 0)))) { return true; }
		State->Body = Home.Handle;
		Ship.SetActorRotation(FQuat::Identity);
		Ship.SetSasMode(0);

		TestTrue(TEXT("A fresh hull has RCS armed by default"), Ship.IsRcsEnabled());
		TestTrue(TEXT("Armed RCS has translation authority"), Ship.GetRcsAuthority(FVector::UpVector) > 1.0e-5);
		TestTrue(TEXT("Default steering state keeps older saves RCS-armed"),
			FCosmVesselSteeringState().bRcsEnabled);

		InvokeAction(*this, Controller, TEXT("ToggleRCS"));
		TestFalse(TEXT("The RCS control action switches RCS off"), Ship.IsRcsEnabled());
		TestEqual(TEXT("Switched-off RCS exports no translation authority"),
			Ship.GetRcsAuthority(FVector::UpVector), 0.0);
		TestFalse(TEXT("Switched-off RCS rejects timed pulses"),
			Ship.RequestRcsPulse(FVector::UpVector, 0.5, true));
		TestFalse(TEXT("Switched-off RCS rejects held translation"),
			Ship.SetRcsTranslationInput(FVector::UpVector, true));
		TestFalse(TEXT("No held command is stored while disabled"), Ship.HasRcsTranslationInput());
		TestTrue(TEXT("Switching RCS off leaves the analytic orbit untouched"), Ship.IsOnRails());

		InvokeAction(*this, Controller, TEXT("ToggleRCS"));
		TestTrue(TEXT("The RCS control action re-arms the breaker"), Ship.IsRcsEnabled());
		TestTrue(TEXT("Re-armed RCS restores authority"), Ship.GetRcsAuthority(FVector::UpVector) > 1.0e-5);
		State->FuelBefore = Ship.GetFuelKg();

		// Physical R key goes through the normal player input path (processed next tick).
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Pressed, 1.0f));
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Released, 0.0f));
		State->FramesLeft = 3;
		return true;
	});

	Scenario->AddStep(TEXT("the R key toggles RCS without triggering another R action"),
		[this, State](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (--State->FramesLeft > 0) { return false; }
		TestFalse(TEXT("R switches RCS off in normal flight"), Ship.IsRcsEnabled());
		TestTrue(TEXT("R toggling RCS leaves the analytic orbit untouched"), Ship.IsOnRails());
		InvokeAction(*this, Controller, TEXT("ToggleRCS"));
		TestTrue(TEXT("RCS is armed again before the translation test"), Ship.IsRcsEnabled());
		State->FramesLeft = 0;
		return true;
	});

	Scenario->AddStep(TEXT("holding H commands local +X forward translation"),
		[this, State](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (State->FramesLeft == 0)
		{
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::H, IE_Pressed, 1.0f));
			State->FramesLeft = 3;
			return false;
		}
		if (--State->FramesLeft > 0) { return false; }
		TestTrue(TEXT("H key feeds a forward (+X) translation command"),
			Ship.GetRcsTranslationInput().Equals(FVector::ForwardVector, 1.0e-4));
		TestFalse(TEXT("Held translation leaves analytic rails"), Ship.IsOnRails());
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::H, IE_Released, 0.0f));
		State->FramesLeft = 3;
		return true;
	});

	Scenario->AddStep(TEXT("releasing H clears the held command"),
		[this, State](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (--State->FramesLeft > 0) { return false; }
		TestTrue(TEXT("Releasing H stops the held translation command"),
			Ship.GetRcsTranslationInput().IsNearlyZero(1.0e-6) && !Ship.HasRcsTranslationInput());
		State->FramesLeft = 0;
		return true;
	});

	Scenario->AddStep(TEXT("holding K fires continuous upward RCS translation"),
		[this, State](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (State->FramesLeft == 0)
		{
			FVector Pos;
			if (!TestTrue(TEXT("Read starting body-relative state"),
				Ship.GetBodyRelativeState(State->Body, Pos, State->HoldStartVel))) { return true; }
			State->HoldStartSec = Ship.GetStateUniverseTimeSec();
			State->FramesLeft = 1;
			State->bSawUpInput = false;
			State->bSawFiringStatus = false;
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::K, IE_Pressed, 1.0f));
			return false;
		}
		State->bSawUpInput |= Ship.GetRcsTranslationInput().Equals(FVector::UpVector, 1.0e-4);
		State->bSawFiringStatus |= Ship.IsRcsTranslating();
		if (Ship.GetStateUniverseTimeSec() - State->HoldStartSec < 0.45) { return false; }
		TestTrue(TEXT("K key continuously commands local +Z translation"), State->bSawUpInput);
		TestTrue(TEXT("Held translation actually fires the RCS jets"), State->bSawFiringStatus);
		TestEqual(TEXT("Held translation does not consume the timed-pulse clock"), Ship.GetRcsRemainingSec(), 0.0);
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::K, IE_Released, 0.0f));
		FVector Pos;
		TestTrue(TEXT("Read velocity after the held burn"),
			Ship.GetBodyRelativeState(State->Body, Pos, State->HoldEndVel));
		TestTrue(TEXT("Holding K accelerated the probe along local +Z"), State->HoldEndVel.Z - State->HoldStartVel.Z > 0.15);
		TestTrue(TEXT("Held translation draws RCS propellant"), Ship.GetFuelKg() < State->FuelBefore);
		State->FramesLeft = 3;
		return true;
	});

	Scenario->AddStep(TEXT("releasing K stops thrust immediately"),
		[this, State](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (--State->FramesLeft > 0) { return false; }
		TestTrue(TEXT("Released translation input is zero"), Ship.GetRcsTranslationInput().IsNearlyZero(1.0e-6));
		TestFalse(TEXT("No RCS force is applied after release"), Ship.IsRcsTranslating());
		FVector Pos;
		TestTrue(TEXT("Read velocity after release"), Ship.GetBodyRelativeState(State->Body, Pos, State->ReleaseVel));
		State->ReleaseSec = Ship.GetStateUniverseTimeSec();
		return true;
	});

	Scenario->AddStep(TEXT("no residual RCS acceleration while coasting"),
		[this, State](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetStateUniverseTimeSec() - State->ReleaseSec < 0.25) { return false; }
		FVector Pos;
		TestTrue(TEXT("Read coast velocity"), Ship.GetBodyRelativeState(State->Body, Pos, State->LaterVel));
		TestTrue(TEXT("Released RCS stops accelerating along the commanded axis"),
			FMath::Abs(State->LaterVel.Z - State->ReleaseVel.Z) < 0.02);
		TestEqual(TEXT("Coast step has zero RCS power fraction"), Ship.GetLastRcsStepFraction(), 0.0);
		return true;
	});

	Scenario->AddStep(TEXT("save and load preserve the RCS switch state"),
		[this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		InvokeAction(*this, Controller, TEXT("ToggleRCS"));
		TestFalse(TEXT("RCS switched off before saving"), Ship.IsRcsEnabled());
		const FString Slot = TEXT("qa-rcs-switch-") + FGuid::NewGuid().ToString();
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		FString Error;
		const bool bSaved = Saves->SaveSlot(Slot, Error);
		const bool bLoaded = bSaved && Saves->LoadSlot(Slot, Error);
		Saves->DeleteSlot(Slot);
		if (!TestTrue(TEXT("Save and restore a vessel with RCS switched off"), bLoaded))
		{
			AddError(Error);
			return true;
		}
		auto& Restored = *CastChecked<AVessel>(Controller.GetPawn());
		TestFalse(TEXT("Restored vessel keeps RCS switched off"), Restored.IsRcsEnabled());
		TestEqual(TEXT("Restored RCS-off vessel reports no authority"),
			Restored.GetRcsAuthority(FVector::UpVector), 0.0);
		InvokeAction(*this, Controller, TEXT("ToggleRCS"));
		TestTrue(TEXT("Restored vessel can re-arm RCS"), Restored.IsRcsEnabled());
		return true;
	});

	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMapRemoteAttitude, "CosmFoundry.Flight.MapRemoteAttitude", GameplayFlags)
bool FCosmMapRemoteAttitude::RunTest(const FString& Parameters)
{
	struct FState
	{
		TWeakObjectPtr<AVessel> Ship;
		double StartRealSec = 0.0;
		bool bStarted = false;
	};
	const TSharedPtr<FState> State = MakeShared<FState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("park a manual vessel in orbit and open the system map"),
		[this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		const double R = Home.SurfaceRadiusM + 220000.0;
		const FVector Pos(R, 0.0, 0.0);
		const FVector Vel(0.0, FMath::Sqrt(Home.GM / R), 0.0);
		Ship.CutThrottle();
		Ship.StopRcs();
		Ship.SetAutomationCommand({});
		Ship.SetLandedSleep(false);
		Ship.SetActorRotation(FQuat::Identity);
		Ship.SetBodyRelativeState(Home.Handle, Pos, Vel);
		if (!Ship.IsManualControlOverride() || Ship.IsOnRails())
		{
			if (!Ship.IsOnRails()) { Ship.ToggleManual(); }
			if (Ship.IsOnRails()) { Ship.ToggleManual(); }
		}
		TestTrue(TEXT("Vessel keeps manual override before opening the map"),
			!Ship.IsOnRails() && Ship.IsManualControlOverride());
		Ship.SetBodyRelativeState(Home.Handle, Pos, Vel);
		// HUD dual speed: orbital speed is the body-relative inertial velocity;
		// surface speed subtracts the planet's spin at the vessel position.
		const FVector TestSpin(0.0, 0.0, 0.0001);
		Ship.SetBodyAngularVelocityRadPerSec(TestSpin);
		const double OrbitalSpeedMps = Ship.GetOrbitalSpeedMps();
		const double ExpectedSurfaceMps = (Vel - FVector::CrossProduct(TestSpin, Pos)).Size();
		const double SurfaceSpeedMps = Ship.GetSurfaceSpeedMps();
		AddInfo(FString::Printf(TEXT("HUD speed check: orbital=%.2f surface=%.2f expectedSurface=%.2f m/s"),
			OrbitalSpeedMps, SurfaceSpeedMps, ExpectedSurfaceMps));
		TestTrue(TEXT("Orbital HUD speed equals the body-relative inertial speed"),
			FMath::IsNearlyEqual(OrbitalSpeedMps, Vel.Size(), 1.0e-6));
		TestTrue(TEXT("Surface HUD speed subtracts body spin at the vessel position"),
			FMath::IsNearlyEqual(SurfaceSpeedMps, ExpectedSurfaceMps, 1.0e-6));
		TestTrue(TEXT("Surface and orbital speed differ on a rotating body"),
			FMath::Abs(OrbitalSpeedMps - SurfaceSpeedMps) > 1.0);
		Ship.SetBodyAngularVelocityRadPerSec(FVector::ZeroVector);
		State->Ship = &Ship;
		TestFalse(TEXT("Vessel is in manual flight before opening the map"), Ship.IsOnRails());
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		TestTrue(TEXT("System map is open"), Controller.IsMapMode());
		return true;
	});
	Scenario->AddStep(TEXT("SAS stability keeps damping attitude while the map owns the pawn"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = State->Ship.Get();
		if (!Ship) { return true; }
		if (!State->bStarted)
		{
			auto Steering = Ship->CaptureSteeringState();
			Steering.SasMode = static_cast<uint8>(ECosmVesselSasMode::Stability);
			Steering.SasHoldRotation = Ship->GetPhysicsAttitude().Rotator();
			Steering.ManualAngularVelocityLocalRad = FVector(0.0, 0.25, 0.0);
			Ship->RestoreSteeringState(Steering);
			State->StartRealSec = FPlatformTime::Seconds();
			State->bStarted = true;
			return false;
		}
		const double Elapsed = FPlatformTime::Seconds() - State->StartRealSec;
		const bool bMapStillOpen = Controller.IsMapMode();
		if (Elapsed < 0.8 && bMapStillOpen) { return false; }
		TestTrue(TEXT("Map stays open during the remote attitude check"), bMapStillOpen);
		const double RateRad = Ship->GetAngularVelocityLocalRad().Size();
		TestTrue(FString::Printf(TEXT("Map mode SAS still damps residual rate (%.3f rad/s)"), RateRad),
			RateRad < 0.05);
		InvokeAction(*this, Controller, TEXT("ToggleOrbitMap"));
		TestFalse(TEXT("Map closes cleanly after the remote attitude check"), Controller.IsMapMode());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmScriptResume, "CosmFoundry.Flight.ScriptResume", GameplayFlags)
bool FCosmScriptResume::RunTest(const FString& Parameters)
{
	const auto Source = FString(TEXT("# Survey pass\nRECORD ON\nSTAGE\nWAIT 3\nRECORD OFF"));
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("submitting the mission on a staged ship"), [this, Source](ACosmPlayerController& Controller)
	{
		AVessel& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		Ship.ApplyCraftDefinition(CosmVesselAssembler::CreateDemoRocket(&Ship));
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 200.0f);
		auto* Control = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		FString Error;
		TestFalse(TEXT("Compile all lines before applying a command"), Control->StartMissionScript(Ship, TEXT("STAGE\nTRANSFER MissingBody"), Error));
		TestTrue(TEXT("Script diagnostic identifies the line"), Error.Contains(TEXT("Line 2")));
		TestEqual(TEXT("Rejected script has made no stage change"), Ship.GetCurrentStage(), 0);
		TestTrue(TEXT("Compiled mission accepted"), Control->StartMissionScript(Ship, Source, Error));
		return true;
	});
	Scenario->AddStep(TEXT("saving a script after its irreversible stage step"), [this](ACosmPlayerController& Controller)
	{
		auto* Ship = CastChecked<AVessel>(Controller.GetPawn());
		auto* Control = Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		const FCosmMissionScript* M = &Control->ReadState(Ship).Mission.GetValue();
		if (!TestTrue(TEXT("Script runs without failure"), M->Phase != ECosmMissionPhase::Failed)) { AddError(M->Describe()); return true; }
		if (M->Phase != ECosmMissionPhase::Waiting) { return false; }
		TestEqual(TEXT("The first separation already occurred"), Ship->GetCurrentStage(), 1);
		const double WakeSec = M->ResumeTimeSec;
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const FString Slot = TEXT("qa-script-") + FGuid::NewGuid().ToString();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!TestTrue(TEXT("Save script and active recorder"), Saves->SaveSlot(Slot, Error))) { AddError(Error); return true; }
		Controller.CosmNodeClear();
		TestTrue(TEXT("Player CLEAR stops the script"), Control->ReadState(Ship).Mission->Phase == ECosmMissionPhase::Cancelled);
		if (!TestTrue(TEXT("Load the waiting script"), Saves->LoadSlot(Slot, Error))) { AddError(Error); return true; }
		Ship = CastChecked<AVessel>(Controller.GetPawn());
		const auto& Restored = Control->ReadState(Ship).Mission;
		if (TestTrue(TEXT("Reader rebuilt script and restored step"), Restored && Restored->Phase == ECosmMissionPhase::Waiting && Restored->Index == 2))
		{
			TestEqual(TEXT("Wait ends at original deadline"), Restored->ResumeTimeSec, WakeSec);
			TestEqual(TEXT("Each source command was rebound"), Restored->Steps.Num(), 4);
		}
		return true;
	});
	Scenario->AddStep(TEXT("completing the remaining commands without staging twice"), [this](ACosmPlayerController& Controller)
	{
		auto* Ship = CastChecked<AVessel>(Controller.GetPawn());
		const auto& M = Ship->GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Ship).Mission;
		if (!M || M->IsRunning()) { return false; }
		TestTrue(TEXT("Mission reached completion"), M->Phase == ECosmMissionPhase::Complete && M->Index == 4);
		TestEqual(TEXT("Save and resume never replay an acknowledged separation"), Ship->GetCurrentStage(), 1);
		const auto* Log = Ship->GetWorld()->GetSubsystem<UCosmFlightRecorderSubsystem>()->Find(Ship->GetPersistentId());
		TestTrue(TEXT("Recorded while waiting, stopped at the last instruction"), Log && !Log->bRecording && Log->Samples.Num() >= 2);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPlannedOrbitOperations, "CosmFoundry.Flight.PlannedOrbitOperations", GameplayFlags)
bool FCosmPlannedOrbitOperations::RunTest(const FString& Parameters)
{
	const TSharedRef<double> Fuel = MakeShared<double>(0.0);
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("building a chain of named orbit maneuvers"), [this, Fuel](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Body;
		if (!GetHomeBody(*this, World, Body)) { return true; }
		FOrbitalElements Base;
		const double PeM = Body.SurfaceRadiusM + 200000.0, ApM = Body.SurfaceRadiusM + 230000.0;
		Base.SemiMajorAxisM = 0.5 * (PeM + ApM);
		Base.Eccentricity = (ApM - PeM) / (PeM + ApM);
		Base.InclinationDeg = 18.0;
		Base.ArgPeriapsisDeg = 23.0;
		const double Now = World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
		Base.EpochTimeSec = Now + 25.0;
		CosmKepler::FOrbitalState Initial;
		if (!TestTrue(TEXT("Place the ship upstream of periapsis"), CosmKepler::SolveState(Base, Body.GM, Now, Initial)
			&& Ship.ForceRailsStateAround(Body.Handle, Body.UniPosM + Initial.PosM, Initial.VelMps))) { return true; }
		auto& Flight = *World.GetSubsystem<UCosmFlightControlSubsystem>();
		FString Result;
		auto Add = [&](ECosmOrbitOperation Op, double Value)
		{
			const bool bOk = Flight.QueueOrbitOperation(Ship, Op, Value, Result);
			return TestTrue(FString::Printf(TEXT("Add maneuver (%s)"), *Result), bOk);
		};
		auto Apsis = [&](bool bAp)
		{
			const FOrbitalElements& E = Flight.ReadState(&Ship).ActiveManeuverNode.ResultElements;
			return E.SemiMajorAxisM * (1.0 + (bAp ? E.Eccentricity : -E.Eccentricity)) - Body.SurfaceRadiusM;
		};
		if (!Add(ECosmOrbitOperation::SetApoapsis, 260000.0)) { return true; }
		TestEqual(TEXT("Planned apoapsis altitude"), Apsis(true), 260000.0, 0.25);
		TestEqual(TEXT("Original periapsis maintained"), Apsis(false), 200000.0, 0.25);
		if (!Add(ECosmOrbitOperation::SetPeriapsis, 220000.0)) { return true; }
		TestEqual(TEXT("Follow-up raises periapsis"), Apsis(false), 220000.0, 0.25);
		if (!Add(ECosmOrbitOperation::SetInclination, 32.0)) { return true; }
		TestEqual(TEXT("Equatorial plane change"), Flight.ReadState(&Ship).ActiveManeuverNode.ResultElements.InclinationDeg, 32.0, 0.001);
		TestEqual(TEXT("Plane change retains apoapsis"), Apsis(true), 260000.0, 0.25);
		TestFalse(TEXT("Invalid inclination leaves the working plan intact"), Flight.QueueOrbitOperation(Ship, ECosmOrbitOperation::SetInclination, -1.0, Result));
		if (!Add(ECosmOrbitOperation::CircularizeAtPeriapsis, 0.0)) { return true; }
		TestEqual(TEXT("Circularization at periapsis"), Apsis(true), 220000.0, 0.25);
		TestEqual(TEXT("Four maneuvers share one queue"), Flight.ReadState(&Ship).ManeuverNodeChain.Num(), 3);
		Controller.CosmNodeClear();
		if (!Add(ECosmOrbitOperation::CircularizeAtApoapsis, 0.0)) { return true; }
		TestEqual(TEXT("Circularization at apoapsis"), Apsis(false), 230000.0, 0.25);
		Controller.CosmNodeClear();
		if (!Add(ECosmOrbitOperation::SetApoapsis, 260000.0)) { return true; }
		*Fuel = Ship.GetFuelKg();
		Controller.CosmNodeAutoBurn();
		TestTrue(TEXT("Existing EXEC arms the planned node"), Flight.ReadState(&Ship).bNodeBurnActive);
		return true;
	});
	Scenario->AddStep(TEXT("observing the orbit obtained through finite thrust"), [this, Fuel](ACosmPlayerController& Controller)
	{
		AVessel& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).bNodeBurnActive) { return false; }
		FCosmBodyInfo Body;
		FOrbitalElements Achieved;
		FCosmBodyHandle Parent;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Body) || !TestTrue(TEXT("Burn finishes on a physical orbit"), Ship.GetOrbitElements(Achieved, Parent))) { return true; }
		TestEqual(TEXT("Achieved apoapsis with finite burn (within 3 km)"), Achieved.SemiMajorAxisM * (1.0 + Achieved.Eccentricity) - Body.SurfaceRadiusM, 260000.0, 3000.0);
		TestTrue(TEXT("Executing the plan consumed the ship's propellant"), Ship.GetFuelKg() < *Fuel);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSurveyCruiseHold, "CosmFoundry.Flight.SurveyCruiseHold", GameplayFlags)
bool FCosmSurveyCruiseHold::RunTest(const FString& Parameters)
{
	struct FTrack
	{
		TWeakObjectPtr<UWorld> InitialWorld;
		FCosmSurveyFlight Saved;
		double SampleStartSec = -1.0;
		FVector StartM = FVector::ZeroVector;
	};
	const TSharedRef<FTrack> Track = MakeShared<FTrack>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("entering a survey site"), [](ACosmPlayerController& Controller)
	{
		Controller.CosmOrbitBody(HomeBodyName.ToString(), 15.0f);
		Controller.CosmEntry();
		return true;
	});
	Scenario->AddStep(TEXT("taking control of the survey aircraft"), [this, Track](ACosmPlayerController& Controller)
	{
		if (!Cast<AVessel>(Controller.GetPawn())) { return false; }
		Controller.CosmFlyer();
		auto* Aircraft = Cast<ACosmSurfaceFlyer>(Controller.GetPawn());
		if (!TestNotNull(TEXT("Surface aircraft command boards the aircraft"), Aircraft)) { return true; }
		Controller.CosmFlyerAlt(0.08f);
		Controller.ConsoleCommand(TEXT("CosmSurveyHold 5 85 20"));
		TestTrue(TEXT("Pilot's cruise command accepted"), Aircraft->GetCruise().IsSet());
		Track->InitialWorld = Controller.GetWorld();
		return true;
	});
	Scenario->AddStep(TEXT("measuring established ground track and saving in cruise"), [this, Track](ACosmPlayerController& Controller)
	{
		auto* Aircraft = CastChecked<ACosmSurfaceFlyer>(Controller.GetPawn());
		TActorIterator<ACosmLocalMapActor> Maps(Controller.GetWorld());
		if (!Maps) { return false; }
		const FCosmSurveyFlight Flight = Aircraft->CaptureFlight(**Maps);
		const FVector& P = Flight.TilePositionM;
		const double AglM = P.Z - Maps->GetGroundZLocal(P.X, P.Y);
		if (FMath::Abs(FMath::FindDeltaAngleDegrees(Flight.TrackDeg, 5.0)) > 0.05 ||
			FMath::Abs(Flight.GroundSpeedMps - 20.0) > 0.01 || FMath::Abs(AglM - 85.0) > 0.2) { return false; }
		const double Now = Controller.GetWorld()->GetTimeSeconds();
		if (Track->SampleStartSec < 0.0) { Track->SampleStartSec = Now; Track->StartM = P; return false; }
		const double Elapsed = Now - Track->SampleStartSec;
		if (Elapsed < 0.5) { return false; }
		const FVector Displacement = P - Track->StartM;
		TestEqual(TEXT("Measured horizontal speed on the tile"), Displacement.Size2D() / Elapsed, 20.0, 0.15);
		TestEqual(TEXT("Measured track clockwise from north"), FMath::RadiansToDegrees(FMath::Atan2(Displacement.X, Displacement.Y)), 5.0, 0.1);
		Controller.ConsoleCommand(TEXT("CosmSurveyHold 300 0 -8"));
		TestTrue(TEXT("Rejected targets preserve the established hold"), Aircraft->GetCruise() && Aircraft->GetCruise()->HeadingDeg == 5.0);
		Track->Saved = Flight;
		const FString Slot = TEXT("qa-survey-") + FGuid::NewGuid().ToString();
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
		FString Error;
		if (!TestTrue(TEXT("Save aircraft in flight"), Saves->SaveSlot(Slot, Error))
			|| !TestTrue(TEXT("Restore survey in place"), Saves->LoadSlot(Slot, Error))) { AddError(Error); }
		return true;
	});
	Scenario->AddStep(TEXT("resuming the same cruise in the same planetary scene"), [this, Track](ACosmPlayerController& Controller)
	{
		auto* Aircraft = Cast<ACosmSurfaceFlyer>(Controller.GetPawn());
		TActorIterator<ACosmLocalMapActor> Maps(Controller.GetWorld());
		if (!Aircraft || !Maps || Controller.GetWorld() != Track->InitialWorld.Get()) { return false; }
		const FCosmSurveyFlight Resumed = Aircraft->CaptureFlight(**Maps);
		if (!TestTrue(TEXT("Shared world resumes survey hold"), Resumed.Cruise.IsSet())) { return true; }
		TestEqual(TEXT("Cruise target restored"), Resumed.Cruise->ClearanceM, 85.0);
		TestTrue(TEXT("Resumes at the saved tile position"), Resumed.TilePositionM.Equals(Track->Saved.TilePositionM, 3.0));
		TestEqual(TEXT("Resumes at achieved cruise speed"), Resumed.GroundSpeedMps, 20.0, 0.01);
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
		return true;
	});
	Scenario->AddStep(TEXT("manual input takes over the aircraft"), [this](ACosmPlayerController& Controller)
	{
		auto* Aircraft = CastChecked<ACosmSurfaceFlyer>(Controller.GetPawn());
		if (Aircraft->GetCruise()) { return false; }
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
		TestTrue(TEXT("Manual takeover retains aircraft control"), Aircraft->IsPlayerControlled());
		AVessel* OriginalShip = Controller.GetSurveyShip();
		Controller.CosmRocket();
		TestTrue(TEXT("Returning from survey keeps the source vessel"), OriginalShip && Controller.GetPawn() == OriginalShip);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmInterplanetaryWindow, "CosmFoundry.Flight.InterplanetaryWindow", GameplayFlags)
bool FCosmInterplanetaryWindow::RunTest(const FString& Parameters)
{
	auto InitialFuel = MakeShared<double>(0.0);
	auto PlannedEpoch = MakeShared<double>(0.0);
	auto Destination = MakeShared<FCosmBodyInfo>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("planning and arming a sibling transfer to Ceria"), [this, InitialFuel, PlannedEpoch, Destination](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const auto& Orbit = *Ship.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
		TArray<FCosmBodyInfo> Bodies;
		Orbit.GetAllBodies(Bodies);
		const auto* Target = Bodies.FindByPredicate([](const FCosmBodyInfo& Body) { return Body.Name == TEXT("Ceria"); });
		if (!TestNotNull(TEXT("Ceria exists"), Target)) { return true; }
		*Destination = *Target;
		auto* Craft = NewObject<UVesselDefinition>(&Ship);
		auto Mount = [Craft](FName Id, const FVector& PosM)
		{
			auto& Instance = Craft->Parts.AddDefaulted_GetRef();
			Instance.Part = CosmPartCatalog::CreatePart(Craft, Id);
			Instance.RelTransform = FTransform(FQuat::Identity, PosM * 100.0, Instance.Part->Physics.SizeM);
		};
		Mount(TEXT("probe_octo"), FVector(0, 0, 2.1));
		Mount(TEXT("tank_s_long"), FVector::ZeroVector);
		Mount(TEXT("tank_s_long"), FVector(0, 0, -3.6));
		Mount(TEXT("engine_terrier"), FVector(0.65, 0, -6.0));
		Mount(TEXT("engine_terrier"), FVector(-0.65, 0, -6.0));
		// A Ceria transfer coasts for about 2.4 days before the departure burn.
		// Under strict actuator authority the reaction wheel needs the bus alive,
		// and a bare probe core carries only 100 EC against a 0.004 EC/s standby
		// draw, so this craft carries the solar array and battery a real
		// interplanetary probe would. Without them the bus dies in coast and the
		// node burn can never align, which is correct behaviour rather than a
		// flight-control fault.
		Mount(TEXT("solar_l"), FVector(1.0, 0, 2.0));
		Mount(TEXT("battery_l"), FVector(-1.0, 0, 2.0));
		Ship.ApplyCraftDefinition(Craft);
		FCosmTransferPlan Preview;
		for (int32 I = 0; I < Bodies.Num(); ++I)
		{
			Controller.CosmTransfer();
			if (Controller.GetActiveTransferPlan(Preview) && Preview.TargetBody == Target->Handle) { break; }
		}
		if (!TestTrue(TEXT("Player preview searched a sibling window"), Controller.GetActiveTransferPlan(Preview) && Preview.bOptimizedWindow)) { return true; }
		const auto& Flight = *Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		FOrbitalElements Transfer;
		CosmKepler::FOrbitalState Arrival;
		if (!TestTrue(TEXT("Inspect the selected transfer arc"),
			CosmKepler::StateToElements(Preview.DepartureRelM, Preview.DepartureRelVelMps, Preview.CenterGM, Preview.DepartureTimeSec, Transfer)
			&& CosmKepler::SolveState(Transfer, Preview.CenterGM, Preview.ArrivalTimeSec, Arrival))) { return true; }
		TestTrue(TEXT("Arc actually meets Ceria at the displayed arrival epoch"), FVector::Dist(Arrival.PosM, Preview.ArrivalRelM) < Target->SOIRadiusM * 0.002);
		Controller.CosmAutoTransfer();
		const auto& State = Flight.ReadState(&Ship);
		if (!TestTrue(TEXT("Automatic transfer armed a real finite escape burn"), State.bNodeBurnActive && State.bNodeBurnWaiting && State.ActiveTransferPlan.bOptimizedWindow)) { return true; }
		TestEqual(TEXT("Burn is scheduled at the optimized window"), State.ActiveManeuverNode.NodeTimeSec, State.ActiveTransferPlan.DepartureTimeSec, 0.5);
		TestEqual(TEXT("Displayed escape cost includes the actual parking impulse"), State.ActiveManeuverNode.DeltaVMps.Size(),
			State.ActiveTransferPlan.DepartureDeltaVMps, 0.1);
		*InitialFuel = Ship.GetFuelKg();
		*PlannedEpoch = State.NodeBurnIgnitionTime;
		return true;
	});
	Scenario->AddStep(TEXT("reaching the selected interplanetary departure and measuring delivered impulse"), [this, InitialFuel, PlannedEpoch](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetFuelKg() >= *InitialFuel - 1.0) { return false; }
		TestTrue(TEXT("Ignition follows the planned coast"), Ship.GetStateUniverseTimeSec() >= *PlannedEpoch - 0.5);
		TestTrue(TEXT("Real engine accelerates the vessel"), Ship.GetEngineDeltaVMps().Size() > 0.01);
		return true;
	}, 180.0);
	Scenario->AddStep(TEXT("following the optimized sibling transfer to capture"), [this, Destination, InitialFuel](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const auto& State = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship);
		if (State.bAutoTransferActive) { return false; }
		FOrbitalElements Orbit;
		FCosmBodyHandle Frame;
		const bool bInOrbit = Ship.GetOrbitElements(Orbit, Frame) && Frame == Destination->Handle
			&& Orbit.SemiMajorAxisM > 0.0 && Orbit.Eccentricity < 1.0;
		if (TestTrue(FString::Printf(TEXT("Ceria capture after finite escape and arrival burns (%s, %.1f kg remaining)"),
			*State.AutoTransferStatus, Ship.GetFuelKg()), bInOrbit))
		{
			TestEqual(TEXT("Every leg of the automatic route finished"), State.ActiveRouteStep, State.ActiveRoute.Num());
			const double Pe = Orbit.SemiMajorAxisM * (1.0 - Orbit.Eccentricity);
			const double Ap = Orbit.SemiMajorAxisM * (1.0 + Orbit.Eccentricity);
			TestTrue(TEXT("Capture orbit clears the surface and stays inside the target SOI"),
				Pe > Destination->SurfaceRadiusM && Ap < Destination->SOIRadiusM);
			TestTrue(TEXT("Transfer spent real propellant"), Ship.GetFuelKg() < *InitialFuel && Ship.GetFuelKg() > 0.0);
		}
		return true;
	}, 420.0);
	AddCommand(Scenario);
	return true;
}

#endif
